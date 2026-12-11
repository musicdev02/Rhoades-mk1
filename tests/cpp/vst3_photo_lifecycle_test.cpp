// Linux native lifecycle regression. Only SDK hosting/public interfaces are
// linked; the editor and VSTGUI execute exclusively in the loaded real bundle.
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"

#include <X11/keysym.h>
#include <xcb/xcb.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <poll.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {
namespace sdk = Steinberg;
namespace vst = Steinberg::Vst;
namespace linux_api = Steinberg::Linux;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void require(bool success, std::string_view what) {
    if (!success) { throw std::runtime_error(std::string{what}); }
}
template<class T> auto xowned(T* p) {
    return std::unique_ptr<T, decltype(&std::free)>{p, &std::free};
}

enum class Stage { begin, perform, end };

// Stack-owned host outlives every plug-in interface. Registered handlers have
// strong references and generation numbers; snapshots permit unregistering or
// registering handlers from inside an event/timer callback, including nested
// pumping, without retaining a stale vector iterator or calling retired work.
class Host final : public vst::HostApplication, public sdk::IPlugFrame,
                   public linux_api::IRunLoop, public vst::IComponentHandler, public vst::IComponentHandler2 {
public:
    struct Event {
        std::uint64_t generation;
        sdk::IPtr<linux_api::IEventHandler> handler;
        int fd;
    };
    struct Timer {
        std::uint64_t generation;
        sdk::IPtr<linux_api::ITimerHandler> handler;
        std::chrono::milliseconds interval;
        Clock::time_point next;
    };
    std::vector<Event> events;
    std::vector<Timer> timers;
    std::function<void(Stage)> hook;
    bool refuse_close_timer = false;
    unsigned refused = 0, close_ticks = 0, redraw_ticks = 0;
    unsigned begins = 0, performs = 0, ends = 0, resize_requests = 0;
    bool accept_mark_i_preset = false;
    bool reject_mark_i_perform = false;
    std::optional<vst::ParamID> reject_mark_i_once;
    unsigned group_begins = 0, group_ends = 0;
    std::array<double, 22> last_mark_i_parameter{};
    static constexpr vst::ParamID mark_i_preset_id = 100;
    double last_mark_i_preset = -1.0;
    unsigned mark_i_preset_edits = 0;
    double last_mark_i_velocity = -1.0;
    unsigned mark_i_velocity_edits = 0;
    std::vector<Stage> order;

    sdk::tresult PLUGIN_API queryInterface(const sdk::TUID iid, void** object) override {
        if (!object) { return sdk::kInvalidArgument; }
        *object = nullptr;
        if (sdk::FUnknownPrivate::iidEqual(iid, sdk::IPlugFrame::iid)) {
            *object = static_cast<sdk::IPlugFrame*>(this);
        } else if (sdk::FUnknownPrivate::iidEqual(iid, linux_api::IRunLoop::iid)) {
            *object = static_cast<linux_api::IRunLoop*>(this);
        } else if (sdk::FUnknownPrivate::iidEqual(iid, vst::IComponentHandler::iid)) {
            *object = static_cast<vst::IComponentHandler*>(this);
        } else if (sdk::FUnknownPrivate::iidEqual(iid, vst::IComponentHandler2::iid)) {
            *object = static_cast<vst::IComponentHandler2*>(this);
        } else {
            return HostApplication::queryInterface(iid, object);
        }
        addRef();
        return sdk::kResultOk;
    }
    sdk::uint32 PLUGIN_API addRef() override { return ++references_; }
    sdk::uint32 PLUGIN_API release() override { return --references_; }
    sdk::tresult PLUGIN_API resizeView(sdk::IPlugView* view, sdk::ViewRect* size) override {
        ++resize_requests;
        return view && size ? view->onSize(size) : sdk::kInvalidArgument;
    }
    sdk::tresult PLUGIN_API registerEventHandler(linux_api::IEventHandler* h, int fd) override {
        if (!h || fd < 0) { return sdk::kInvalidArgument; }
        events.push_back({++generation_, sdk::IPtr<linux_api::IEventHandler>{h}, fd});
        return sdk::kResultOk;
    }
    sdk::tresult PLUGIN_API unregisterEventHandler(linux_api::IEventHandler* h) override {
        const auto old = events.size();
        std::erase_if(events, [h](const auto& e) { return e.handler.get() == h; });
        return events.size() < old ? sdk::kResultOk : sdk::kResultFalse;
    }
    sdk::tresult PLUGIN_API registerTimer(linux_api::ITimerHandler* h,
                                        linux_api::TimerInterval ms) override {
        if (!h || ms == 0 || ms > 60000) { return sdk::kInvalidArgument; }
        if (refuse_close_timer && ms == 1) { ++refused; return sdk::kResultFalse; }
        const auto interval = std::chrono::milliseconds{ms};
        timers.push_back({++generation_, sdk::IPtr<linux_api::ITimerHandler>{h},
                          interval, Clock::now() + interval});
        return sdk::kResultOk;
    }
    sdk::tresult PLUGIN_API unregisterTimer(linux_api::ITimerHandler* h) override {
        const auto old = timers.size();
        std::erase_if(timers, [h](const auto& t) { return t.handler.get() == h; });
        return timers.size() < old ? sdk::kResultOk : sdk::kResultFalse;
    }
    sdk::tresult PLUGIN_API beginEdit(vst::ParamID id) override {
        require(accepts(id), "unexpected edited parameter");
        ++begins; return callback(Stage::begin);
    }
    sdk::tresult PLUGIN_API performEdit(vst::ParamID id, vst::ParamValue value) override {
        require(accepts(id), "unexpected performed parameter");
        if (id < last_mark_i_parameter.size()) { last_mark_i_parameter[id] = value; }
        if (id == mark_i_preset_id) {
            ++mark_i_preset_edits;
            last_mark_i_preset = value;
        } else if (id == 6) {
            ++mark_i_velocity_edits;
            last_mark_i_velocity = value;
        }
        ++performs;
        if (reject_mark_i_once == id) {
            reject_mark_i_once.reset();
            return sdk::kResultFalse;
        }
        return reject_mark_i_perform ? sdk::kResultFalse : callback(Stage::perform);
    }
    sdk::tresult PLUGIN_API endEdit(vst::ParamID id) override {
        require(accepts(id), "unexpected ended parameter");
        ++ends; return callback(Stage::end);
    }
    sdk::tresult PLUGIN_API restartComponent(sdk::int32) override { return sdk::kResultOk; }
    sdk::tresult PLUGIN_API setDirty(sdk::TBool) override { return sdk::kResultOk; }
    sdk::tresult PLUGIN_API requestOpenEditor(sdk::FIDString) override { return sdk::kResultFalse; }
    sdk::tresult PLUGIN_API startGroupEdit() override { ++group_begins; return sdk::kResultOk; }
    sdk::tresult PLUGIN_API finishGroupEdit() override { ++group_ends; return sdk::kResultOk; }

    void pump(bool allow_timers = true) {
        const auto event_snapshot = events;
        for (const auto& e : event_snapshot) {
            if (std::none_of(events.begin(), events.end(), [&](const auto& live) {
                return live.generation == e.generation;
            })) { continue; }
            // XCB may already have buffered packets while servicing a reply.
            // Its registered native handler drains nonblocking queued events.
            e.handler->onFDIsSet(e.fd);
        }
        if (!allow_timers) { return; }
        const auto timer_snapshot = timers;
        for (const auto& t : timer_snapshot) {
            const auto live = std::find_if(timers.begin(), timers.end(), [&](const auto& entry) {
                return entry.generation == t.generation;
            });
            if (live == timers.end() || live->next > Clock::now()) { continue; }
            live->next = Clock::now() + live->interval;
            if (t.interval == 1ms) { ++close_ticks; }
            if (t.interval == 16ms) { ++redraw_ticks; }
            t.handler->onTimer();
        }
    }
    void until(const std::function<bool()>& done, std::string_view what) {
        const auto deadline = Clock::now() + 2s;
        while (!done()) {
            require(Clock::now() < deadline, what);
            pump();
            const auto result = ::poll(nullptr, 0, 2);
            require(result >= 0 || errno == EINTR, "poll failed");
        }
    }
    bool close_timer_registered() const {
        return std::any_of(timers.begin(), timers.end(), [](const auto& t) {
            return t.interval == 1ms;
        });
    }
    void reset_counts() { begins = performs = ends = 0; order.clear(); }
    sdk::uint32 reference_count() const { return references_; }
private:
    bool accepts(vst::ParamID id) const {
        return id == 0 || (accept_mark_i_preset && (id < 22 || id == mark_i_preset_id || id == 205 || id == 206));
    }
    sdk::tresult callback(Stage stage) {
        order.push_back(stage);
        if (hook) { hook(stage); }
        return sdk::kResultOk;
    }
    sdk::uint32 references_ = 1;
    std::uint64_t generation_ = 0;
};

class Fixture {
public:
    explicit Fixture(const char* bundle, bool mark_i = false) : mark_i_(mark_i) {
        try {
            connection_ = xcb_connect(nullptr, nullptr);
            require(connection_ && !xcb_connection_has_error(connection_),
                    "cannot open DISPLAY; use tools/run_xvfb_test.py");
            const auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection_));
            require(screens.rem > 0, "X11 screen unavailable");
            root_ = screens.data->root;
            parent_ = create_parent();
            std::string error;
            module_ = VST3::Hosting::Module::create(bundle, error);
            require(module_ != nullptr, "load bundle: " + error);
            module_->getFactory().setHostContext(static_cast<vst::IHostApplication*>(&host));
            for (const auto& info : module_->getFactory().classInfos()) {
                if (info.category() == kVstComponentControllerClass) {
                    require(!controller_, "multiple controller classes");
                    controller_ = module_->getFactory().createInstance<vst::IEditController>(info.ID());
                }
            }
            require(controller_ != nullptr, "controller factory instance");
            require(controller_->initialize(static_cast<vst::IHostApplication*>(&host)) == sdk::kResultOk,
                    "initialize real controller");
            initialized_ = true;
            require(controller_->setComponentHandler(&host) == sdk::kResultOk, "set component handler");
            view = sdk::owned(controller_->createView(vst::ViewType::kEditor));
            require(view != nullptr, "create real editor");
            require(view->setFrame(&host) == sdk::kResultOk, "set frame/runloop");
            attach();
            require(!host.events.empty(), "native editor did not register event handler");
            // Warm-up a complete mouse gesture and settle focus before arming any
            // removal hook. Probe coordinates are fixed in the native fixture.
            button(true, 1); host.until([&] { return host.begins == 1; }, "mouse press not dispatched");
            button(false, 1); host.until([&] { return host.ends == 1; }, "mouse release not dispatched");
            require(host.begins == host.ends && host.performs == 0, "warm-up gesture balance");
            host.reset_counts();
        } catch (...) {
            cleanup();
            throw;
        }
    }
    ~Fixture() { cleanup(); }
    enum class AuditionEnd { mouse_up, close, held, latched, latched_close };
    static constexpr sdk::int32 audition_block = 128;
    using AuditionTail = std::array<std::array<float, 2 * audition_block>, 32>;

    AuditionTail render_mark_i_keybed_audio(AuditionEnd end) {
        AuditionTail tail{};
        sdk::IPtr<vst::IComponent> component;
        for (const auto& info : module_->getFactory().classInfos()) {
            if (info.category() == kVstAudioEffectClass) {
                component = module_->getFactory().createInstance<vst::IComponent>(info.ID());
            }
        }
        sdk::FUnknownPtr<vst::IAudioProcessor> audio(component.get());
        sdk::FUnknownPtr<vst::IConnectionPoint> destination(component.get());
        sdk::FUnknownPtr<vst::IConnectionPoint> source(controller_.get());
        require(component && audio && destination && source, "get Mark I audio and message interfaces");
        require(component->initialize(static_cast<vst::IHostApplication*>(&host)) == sdk::kResultOk,
                "initialize loaded Mark I component");
        bool active = false, processing = false, connected = false;
        const auto cleanup_audio = [&] {
            if (connected) { (void)source->disconnect(destination); }
            if (processing) { (void)audio->setProcessing(false); }
            if (active) { (void)component->setActive(false); }
            (void)component->terminate();
        };
        try {
            constexpr auto frames = audition_block;
            vst::ProcessSetup setup{vst::kRealtime, vst::kSample32, frames, 48000.0};
            require(audio->setupProcessing(setup) == sdk::kResultOk, "prepare Mark I audition processor");
            active = component->setActive(true) == sdk::kResultOk;
            require(active, "activate audition processor");
            const auto start = audio->setProcessing(true);
            processing = start == sdk::kResultOk;
            require(processing || start == sdk::kNotImplemented, "start audition audio");
            connected = source->connect(destination) == sdk::kResultOk;
            require(connected, "connect editor messages to loaded processor");
            const auto render_block = [&](std::array<float, 2 * frames>& samples) {
                std::array<float*, 2> channels{samples.data(), samples.data() + frames};
                vst::AudioBusBuffers output{};
                output.numChannels = 2;
                output.channelBuffers32 = channels.data();
                vst::ProcessData data{};
                data.processMode = vst::kRealtime;
                data.symbolicSampleSize = vst::kSample32;
                data.numSamples = frames;
                data.numOutputs = 1;
                data.outputs = &output;
                require(audio->process(data) == sdk::kResultOk, "render Mark I audition audio");
                float result = 0.0F;
                for (auto* channel : channels) {
                    for (sdk::int32 i = 0; i < frames; ++i) {
                        require(std::isfinite(channel[i]), "non-finite audition output");
                        result = std::max(result, std::abs(channel[i]));
                    }
                }
                return result;
            };
            std::array<float, 2 * frames> scratch{};
            require(render_block(scratch) == 0.0F, "unexpected audio before native key press");
            const auto click_sustain = [&] {
                button(true, 1, false, 780, 395);
                button(false, 1, false, 780, 395);
            };
            if (end == AuditionEnd::latched || end == AuditionEnd::latched_close) {
                click_sustain();
                await_pixel(749, 390, {204, 142, 48});
            }
            button(true, 1, false, 24, 510);
            await_pixel(24, 510, {246, 192, 92});
            require(render_block(scratch) > 1e-4F, "native key press did not reach the audio processor");
            const auto release_mouse = [&] {
                button(false, 1, false, 24, 510);
                await_pixel(24, 510, {244, 240, 228});
            };
            if (end == AuditionEnd::mouse_up || end == AuditionEnd::latched) { release_mouse(); }
            if (end == AuditionEnd::close || end == AuditionEnd::latched_close) {
                require(view->removed() == sdk::kResultOk, "close editor during audible audition");
                require_closed("audible audition left a native child");
            }
            for (auto& block : tail) { (void)render_block(block); }
            if (end == AuditionEnd::held) { release_mouse(); }
            if (end == AuditionEnd::latched) {
                click_sustain();
                await_pixel(749, 390, {44, 46, 54});
            }
        } catch (...) {
            cleanup_audio();
            throw;
        }
        cleanup_audio();
        return tail;
    }
    void finish() {
        cleanup();
        require(host.events.empty() && host.timers.empty(), "native registrations survived unload");
        require(host.reference_count() == 1, "plug-in retained host ownership after unload");
    }
    void cleanup() {
        host.hook = {};
        if (sibling_) {
            if (sibling_->view) {
                (void)sibling_->view->removed();
                (void)sibling_->view->setFrame(nullptr);
                sibling_->view = nullptr;
            }
            if (sibling_->controller) {
                (void)sibling_->controller->setComponentHandler(nullptr);
                if (sibling_->initialized) { (void)sibling_->controller->terminate(); }
                sibling_->controller = nullptr;
            }
            if (connection_ && sibling_->parent) {
                xcb_destroy_window(connection_, sibling_->parent);
            }
            sibling_.reset();
        }
        if (view) { (void)view->removed(); (void)view->setFrame(nullptr); view = nullptr; }
        if (controller_) {
            (void)controller_->setComponentHandler(nullptr);
            if (initialized_) { (void)controller_->terminate(); }
            controller_ = nullptr;
        }
        if (module_) { module_->getFactory().setHostContext(nullptr); module_.reset(); }
        if (connection_) {
            if (parent_) { xcb_destroy_window(connection_, parent_); }
            xcb_disconnect(connection_);
            connection_ = nullptr;
            parent_ = XCB_WINDOW_NONE;
        }
    }
    void* parent_handle() const { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(parent_)); }
    void attach() {
        attach_editor(view.get(), parent_, child_);
    }
    void await_pixel(std::int16_t x, std::int16_t y, std::array<unsigned, 3> rgb, bool matches = true) {
        host.until([&] {
            const auto pixels = xowned(xcb_get_image_reply(connection_,
                xcb_get_image(connection_, XCB_IMAGE_FORMAT_Z_PIXMAP, child_, x, y, 1, 1, 0xffffffffU), nullptr));
            if (!pixels || xcb_get_image_data_length(pixels.get()) != 4) { return false; }
            const auto* raw = xcb_get_image_data(pixels.get());
            const bool lsb = xcb_get_setup(connection_)->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST;
            const std::array<unsigned, 3> observed{raw[lsb ? 2 : 1], raw[lsb ? 1 : 2], raw[lsb ? 0 : 3]};
            return (observed == rgb) == matches;
        }, (matches ? "expected native pixel not painted at " : "native pixel did not clear at ") +
               std::to_string(x) + "," + std::to_string(y));
    }
    void resize_mark_i(std::uint16_t width, std::uint16_t height) {
        require(mark_i_, "unexpected resize in photo fixture");
        std::array<std::uint32_t, 2> dimensions{width, height};
        check(xcb_configure_window_checked(connection_, parent_,
            XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, dimensions.data()), "resize editor parent");
        const unsigned requests = host.resize_requests;
        sdk::ViewRect next{0, 0, width, height};
        require(view->onSize(&next) == sdk::kResultOk, "Mark I host resize failed");
        require(host.resize_requests == requests, "Mark I onSize recursively requested host resize");
        sdk::ViewRect actual{};
        require(view->getSize(&actual) == sdk::kResultOk && actual.getWidth() == width &&
                actual.getHeight() == height, "Mark I reported incorrect resized bounds");
        mark_i_width_ = width;
        mark_i_height_ = height;
        await_photo(child_);
    }
    void open_sibling() {
        require(!sibling_, "sibling editor already exists");
        sibling_ = std::make_unique<Sibling>();
        sibling_->parent = create_parent();
        // The module's native run loop is a singleton. Both independent
        // controllers must share this exact module and host, not two Fixtures.
        for (const auto& info : module_->getFactory().classInfos()) {
            if (info.category() == kVstComponentControllerClass) {
                require(!sibling_->controller, "multiple sibling controller classes");
                sibling_->controller = module_->getFactory().createInstance<vst::IEditController>(info.ID());
            }
        }
        require(sibling_->controller != nullptr, "sibling controller factory instance");
        require(sibling_->controller->initialize(static_cast<vst::IHostApplication*>(&host))
                == sdk::kResultOk, "initialize sibling controller");
        sibling_->initialized = true;
        require(sibling_->controller->setComponentHandler(&host) == sdk::kResultOk,
                "set sibling component handler");
        sibling_->view = sdk::owned(sibling_->controller->createView(vst::ViewType::kEditor));
        require(sibling_->view != nullptr, "create sibling editor");
        require(sibling_->view->setFrame(&host) == sdk::kResultOk, "set sibling frame/runloop");
        attach_editor(sibling_->view.get(), sibling_->parent, sibling_->child);
    }
    void repaint_sibling() {
        require(sibling_ && exists(sibling_->child), "sibling child no longer exists");
        await_photo(sibling_->child);
    }
    void require_primary_closed_with_sibling() {
        require(sibling_ && exists(sibling_->child), "primary removal destroyed sibling child");
        require(!host.events.empty() && !host.timers.empty(),
                "primary removal retired sibling registrations");
        require(!host.close_timer_registered(), "primary removal retained a close timer");
        require_child_destroyed(child_, "primary child survived removal with sibling open");
    }
    void close_sibling() {
        require(sibling_ && sibling_->view->removed() == sdk::kResultOk,
                "sibling ordinary removal failed");
        require(host.events.empty() && host.timers.empty(),
                "last sibling removal retained native registrations");
        require_child_destroyed(sibling_->child, "sibling native child survived removal");
    }
    bool exists(xcb_window_t window) const {
        xcb_generic_error_t* error = nullptr;
        const auto geometry = xowned(xcb_get_geometry_reply(connection_,
            xcb_get_geometry(connection_, window), &error));
        const auto owned_error = xowned(error);
        require(!xcb_connection_has_error(connection_), "X11 connection error");
        return geometry != nullptr && !owned_error;
    }
    bool child_exists() const { return exists(child_); }
    bool parent_exists() const { return exists(parent_); }
    void require_closed(std::string_view what) {
        // Structural teardown must already be complete. The pinned X11 backend
        // retires its registrations and disconnects its own XCB connection;
        // server-side child destruction is unordered with this host connection.
        require(host.events.empty() && host.timers.empty(),
                "structural teardown retained native registrations");
        require_child_destroyed(child_, what);
    }
    void destroy_parent() {
        check(xcb_destroy_window_checked(connection_, parent_), "destroy parent after removal");
        parent_ = XCB_WINDOW_NONE;
    }
    vst::IEditController& mark_i_controller() { return *controller_; }
    void button(bool down, std::uint8_t detail, bool sibling = false,
                std::int16_t x = -1, std::int16_t y = -1, bool control = false, bool shift = false) {
        require(!sibling || sibling_, "sibling input without an editor");
        const auto window = sibling ? sibling_->child : child_;
        xcb_button_press_event_t event{};
        event.response_type = down ? XCB_BUTTON_PRESS : XCB_BUTTON_RELEASE;
        // Separate independent button presses beyond X11Frame's double-click
        // interval, without making the test wait in wall-clock time.
        timestamp_ += down ? 300 : 1;
        event.detail = detail; event.time = timestamp_;
        event.root = root_; event.event = window; event.same_screen = 1;
        event.event_x = x >= 0 ? x : (mark_i_ ? 62 : 213);
        event.event_y = y >= 0 ? y : (mark_i_ ? 156 : 305);
        event.root_x = event.event_x; event.root_y = event.event_y;
        event.state = (down ? 0 : XCB_BUTTON_MASK_1) | (control ? XCB_MOD_MASK_CONTROL : 0) |
                      (shift ? XCB_MOD_MASK_SHIFT : 0);
        send(event, down ? XCB_EVENT_MASK_BUTTON_PRESS : XCB_EVENT_MASK_BUTTON_RELEASE, window);
    }
    void drag_to(std::int16_t x, std::int16_t y, bool fine = false) {
        xcb_motion_notify_event_t event{};
        event.response_type = XCB_MOTION_NOTIFY;
        event.time = ++timestamp_;
        event.root = root_;
        event.event = child_;
        event.event_x = event.root_x = x;
        event.event_y = event.root_y = y;
        event.same_screen = 1;
        event.state = XCB_BUTTON_MASK_1 | (fine ? XCB_MOD_MASK_SHIFT : 0);
        send(event, XCB_EVENT_MASK_POINTER_MOTION, child_);
    }
    void right_key() { key(XK_Right); }
    void key(xcb_keysym_t symbol, bool shift = false) {
        const auto* setup = xcb_get_setup(connection_);
        const auto count = static_cast<std::uint8_t>(setup->max_keycode - setup->min_keycode + 1);
        const auto mapping = xowned(xcb_get_keyboard_mapping_reply(connection_,
            xcb_get_keyboard_mapping(connection_, setup->min_keycode, count), nullptr));
        require(mapping != nullptr, "read keyboard mapping");
        const auto* symbols = xcb_get_keyboard_mapping_keysyms(mapping.get());
        xcb_keycode_t code = 0;
        for (unsigned offset = 0; offset < count; ++offset) {
            if (symbols[offset * mapping->keysyms_per_keycode] == symbol) {
                code = static_cast<xcb_keycode_t>(setup->min_keycode + offset); break;
            }
        }
        require(code != 0, "fixture key missing");
        for (const bool down : {true, false}) {
            xcb_key_press_event_t event{};
            event.response_type = down ? XCB_KEY_PRESS : XCB_KEY_RELEASE;
            event.detail = code; event.time = ++timestamp_;
            event.root = root_; event.event = child_; event.same_screen = 1;
            event.state = shift ? XCB_MOD_MASK_SHIFT : 0;
            send(event, down ? XCB_EVENT_MASK_KEY_PRESS : XCB_EVENT_MASK_KEY_RELEASE);
        }
    }
    Host host;
    sdk::IPtr<sdk::IPlugView> view;
private:
    struct Sibling {
        sdk::IPtr<vst::IEditController> controller;
        sdk::IPtr<sdk::IPlugView> view;
        xcb_window_t parent = XCB_WINDOW_NONE, child = XCB_WINDOW_NONE;
        bool initialized = false;
    };
    struct PhotoPatch {
        std::int16_t x, y;
        std::array<unsigned, 3> rgb;
    };
    // Independent 8x8 native patches in the supplied 1536x1152 photograph,
    // displayed at 1024x768: wall, dark lid, right wall, and floor. Rounded
    // RGB means were sampled from assets/reference/rhodes-suitcase-reference.webp
    // over the corresponding 12x12 source rectangles, not from plug-in geometry
    // or a captured editor. Tolerance permits native downsampling, while these
    // distinct gray levels reject an unpainted or uniformly colored drawable.
    static constexpr std::array<PhotoPatch, 4> photo_patches{{
        {80, 80, {167, 163, 159}}, {350, 250, {16, 18, 22}},
        {960, 180, {182, 180, 176}}, {140, 670, {190, 188, 186}}
    }};
    static constexpr std::array<PhotoPatch, 4> mark_i_patches{{
        {5, 6, {28, 30, 35}}, {5, 90, {18, 19, 22}},
        {720, 395, {76, 44, 24}}, {43, 526, {244, 240, 228}}
    }};
    using PatchSums = std::array<std::array<unsigned, 3>, photo_patches.size()>;
    const auto& patches() const { return mark_i_ ? mark_i_patches : photo_patches; }
    std::uint16_t width() const { return mark_i_ ? mark_i_width_ : 1024; }
    std::uint16_t height() const { return mark_i_ ? mark_i_height_ : 768; }
    xcb_window_t create_parent() {
        const auto parent = xcb_generate_id(connection_);
        check(xcb_create_window_checked(connection_, XCB_COPY_FROM_PARENT, parent, root_,
            0, 0, width(), height(), 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT,
            0, nullptr), "create native parent");
        check(xcb_map_window_checked(connection_, parent), "map native parent");
        return parent;
    }
    void attach_editor(sdk::IPlugView* editor, xcb_window_t parent, xcb_window_t& child) {
        const auto handle = reinterpret_cast<void*>(static_cast<std::uintptr_t>(parent));
        require(editor->attached(handle, sdk::kPlatformTypeX11EmbedWindowID) == sdk::kResultOk,
                "attach editor to real X11 parent");
        host.until([&] {
            const auto tree = xowned(xcb_query_tree_reply(connection_,
                xcb_query_tree(connection_, parent), nullptr));
            if (!tree || xcb_query_tree_children_length(tree.get()) != 1) { return false; }
            child = xcb_query_tree_children(tree.get())[0]; return true;
        }, "native child not created");
        require(exists(child), "attached native child is not usable");
        await_photo(child);
    }
    void require_child_destroyed(xcb_window_t child, std::string_view what) {
        // Observe only server geometry here: pumping retired work must not be
        // necessary to finish structural teardown, including with a live sibling.
        const auto deadline = Clock::now() + 2s;
        while (exists(child)) {
            require(Clock::now() < deadline, what);
            const auto result = ::poll(nullptr, 0, 2);
            require(result >= 0 || errno == EINTR, "close observation poll failed");
        }
    }
    PatchSums read_patches(xcb_window_t window) {
        std::array<xcb_get_image_cookie_t, photo_patches.size()> cookies{};
        for (std::size_t i = 0; i < photo_patches.size(); ++i) {
            const double scale = mark_i_ ? width() / 1040.0 : 1.0;
            cookies[i] = xcb_get_image(connection_, XCB_IMAGE_FORMAT_Z_PIXMAP, window,
                static_cast<std::int16_t>(patches()[i].x * scale),
                static_cast<std::int16_t>(patches()[i].y * scale), 8, 8, 0xffffffffU);
        }
        PatchSums sums{};
        const bool lsb = xcb_get_setup(connection_)->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST;
        for (std::size_t i = 0; i < cookies.size(); ++i) {
            xcb_generic_error_t* error = nullptr;
            const auto pixels = xowned(xcb_get_image_reply(connection_, cookies[i], &error));
            const auto owned_error = xowned(error);
            require(pixels && !owned_error && pixels->depth == 24 &&
                    xcb_get_image_data_length(pixels.get()) == 8 * 8 * 4,
                    "read 24-bit native photograph patch");
            const auto* bytes = xcb_get_image_data(pixels.get());
            for (unsigned pixel = 0; pixel < 8 * 8; ++pixel) {
                const auto* rgb = bytes + pixel * 4;
                sums[i][0] += rgb[lsb ? 2 : 1];
                sums[i][1] += rgb[lsb ? 1 : 2];
                sums[i][2] += rgb[lsb ? 0 : 3];
            }
        }
        return sums;
    }
    bool matches_photo(const PatchSums& sums) const {
        for (std::size_t i = 0; i < photo_patches.size(); ++i) {
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const int delta = static_cast<int>(sums[i][channel]) -
                    static_cast<int>(patches()[i].rgb[channel] * 64);
                if (std::abs(delta) > 8 * 64) { return false; }
            }
        }
        return true;
    }
    void await_photo(xcb_window_t window) {
        // XEmbed maps the child in response to its property event. Geometry
        // alone does not establish that XGetImage is legal yet.
        host.until([&] {
            const auto attributes = xowned(xcb_get_window_attributes_reply(connection_,
                xcb_get_window_attributes(connection_, window), nullptr));
            return attributes && attributes->map_state == XCB_MAP_STATE_VIEWABLE;
        }, "native photograph child did not become viewable");
        // Host and plug-in have separate X connections. Native Configure
        // requests may reach the server after the public onSize call returns.
        host.until([&] {
            const auto geometry = xowned(xcb_get_geometry_reply(connection_,
                xcb_get_geometry(connection_, window), nullptr));
            return geometry && geometry->width == width() && geometry->height == height() &&
                   geometry->depth == 24;
        }, "native editor child has unexpected geometry or depth");
        const auto attributes = xowned(xcb_get_window_attributes_reply(connection_,
            xcb_get_window_attributes(connection_, window), nullptr));
        require(attributes != nullptr, "read native photo visual");
        bool rgb_visual = false;
        const auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection_));
        for (auto depths = xcb_screen_allowed_depths_iterator(screens.data); depths.rem;
             xcb_depth_next(&depths)) {
            for (auto visuals = xcb_depth_visuals_iterator(depths.data); visuals.rem;
                 xcb_visualtype_next(&visuals)) {
                const auto& v = *visuals.data;
                if (v.visual_id == attributes->visual) {
                    rgb_visual = v._class == XCB_VISUAL_CLASS_TRUE_COLOR &&
                        v.red_mask == 0xff0000 && v.green_mask == 0x00ff00 && v.blue_mask == 0x0000ff;
                }
            }
        }
        require(rgb_visual, "native photo drawable must use a true-color RGB visual");
        // Finish pending paint on the plug-in's separate XCB connection before
        // this host connection clears the baseline. The pinned native event
        // handler ends with xcb_aux_sync; exclude timers so no new redraw can
        // follow that synchronization and race the clear below.
        host.pump(false);
        // Establish a known unpainted state, even if the X server recycled old
        // drawable pixels. An Expose must then produce the actual photo through
        // the plug-in's native redraw timer before removal can be armed.
        const auto gc = xcb_generate_id(connection_);
        const std::uint32_t black = 0;
        check(xcb_create_gc_checked(connection_, gc, window, XCB_GC_FOREGROUND, &black),
              "create native paint-observation GC");
        const xcb_rectangle_t rectangle{0, 0, width(), height()};
        check(xcb_poly_fill_rectangle_checked(connection_, window, gc, 1, &rectangle),
              "clear native paint-observation surface");
        check(xcb_free_gc_checked(connection_, gc), "free native paint-observation GC");
        const auto blank = read_patches(window);
        require(std::all_of(blank.begin(), blank.end(), [](const auto& channels) {
            return channels == std::array<unsigned, 3>{0, 0, 0};
        }), "native paint-observation surface was not unpainted");
        xcb_expose_event_t expose{};
        expose.response_type = XCB_EXPOSE; expose.window = window;
        expose.width = width(); expose.height = height();
        const auto before = host.redraw_ticks;
        send(expose, XCB_EVENT_MASK_EXPOSURE, window);
        host.until([&] {
            return host.redraw_ticks > before && matches_photo(read_patches(window));
        }, "native redraw did not paint the known photograph patches");
    }
    void check(xcb_void_cookie_t cookie, std::string_view what) {
        const auto error = xowned(xcb_request_check(connection_, cookie));
        require(!error && !xcb_connection_has_error(connection_), what);
    }
    template<class Packet> void send(const Packet& event, std::uint32_t mask,
                                    xcb_window_t window = XCB_WINDOW_NONE) {
        if (window == XCB_WINDOW_NONE) { window = child_; }
        // XSendEvent always reads 32 wire bytes; Expose's C struct is shorter.
        std::array<char, 32> packet{};
        static_assert(sizeof(Packet) <= 32);
        std::memcpy(packet.data(), &event, sizeof(Packet));
        check(xcb_send_event_checked(connection_, false, window, mask,
            packet.data()), "send native event");
        require(xcb_flush(connection_) > 0, "flush native input");
    }
    VST3::Hosting::Module::Ptr module_;
    sdk::IPtr<vst::IEditController> controller_;
    std::unique_ptr<Sibling> sibling_;
    xcb_connection_t* connection_ = nullptr;
    xcb_window_t root_ = XCB_WINDOW_NONE, parent_ = XCB_WINDOW_NONE, child_ = XCB_WINDOW_NONE;
    xcb_timestamp_t timestamp_ = 1000;
    bool initialized_ = false;
    bool mark_i_ = false;
    std::uint16_t mark_i_width_ = 1040, mark_i_height_ = 560;
};

void run(const char* bundle, std::string_view selector) {
    const std::vector<std::string_view> supported{"normal_close", "remove_begin", "remove_perform",
        "remove_end", "nested_pump", "timer_refused", "repeated_remove", "reopen",
        "parent_destroy_after_remove", "release_host_reference_after_remove", "focus_remove",
        "reopen_cycles", "sibling_survives", "mark_i", "mark_i_browse", "mark_i_resize",
        "mark_i_velocity", "mark_i_effect_switches", "mark_i_reopen_cycles"};
    require(std::find(supported.begin(), supported.end(), selector) != supported.end(),
            "unknown lifecycle selector");
    Fixture fixture{bundle, selector.starts_with("mark_i")};
    auto& host = fixture.host;
    if (selector == "mark_i_reopen_cycles") {
        const auto* public_view = fixture.view.get();
        for (unsigned cycle = 0; cycle < 10; ++cycle) {
            require(fixture.view->removed() == sdk::kResultOk, "Mark I cycle removal failed");
            fixture.require_closed("Mark I cycle removal left a native child");
            fixture.attach();
            fixture.await_pixel(555, 247, {204, 142, 48});
            require(fixture.view.get() == public_view, "Mark I cycle replaced the public view");
        }
        require(fixture.view->removed() == sdk::kResultOk, "final Mark I removal failed");
        fixture.require_closed("final Mark I removal left a native child");
        fixture.finish();
        return;
    }
    if (selector == "mark_i_effect_switches") {
        host.accept_mark_i_preset = true;
        const std::array<unsigned, 3> enabled{204, 142, 48}, disabled{44, 46, 54};
        auto click = [&](std::int16_t x, unsigned edits, std::int16_t y = 255) {
            fixture.button(true, 1, false, x, y);
            fixture.button(false, 1, false, x, y);
            host.until([&] { return host.ends == edits; }, "effect switch did not end its host gesture");
            require(host.begins == edits && host.performs == edits, "effect switch gesture is unbalanced");
        };
        fixture.await_pixel(555, 247, enabled);
        host.reject_mark_i_perform = true;
        click(605, 1);
        fixture.await_pixel(555, 247, enabled);
        host.reject_mark_i_perform = false;
        click(605, 2);
        require(host.last_mark_i_parameter[15] == 0.0, "chorus bypass did not write zero mix");
        fixture.await_pixel(555, 247, disabled);
        require(fixture.view->removed() == sdk::kResultOk, "close while chorus bypassed");
        fixture.require_closed("bypassed editor child remained mapped");
        fixture.attach();
        fixture.await_pixel(555, 247, disabled);
        click(605, 3);
        require(host.last_mark_i_parameter[15] == 0.14, "chorus did not restore its previous mix");
        fixture.await_pixel(555, 247, enabled);

        fixture.await_pixel(675, 247, disabled);
        click(720, 4);
        require(host.last_mark_i_parameter[17] == 0.35, "phaser did not use its initial audition mix");
        fixture.await_pixel(675, 247, enabled);
        click(845, 5);
        require(host.last_mark_i_parameter[20] == 0.0, "reverb bypass did not write zero mix");
        fixture.await_pixel(795, 247, disabled);
        click(845, 6);
        require(host.last_mark_i_parameter[20] == 0.24, "reverb did not restore its factory mix");

        // Factory recall clears prior wet levels. The next preset starts
        // with chorus off and must not inherit Suitcase's remembered 0.14.
        click(605, 7);
        click(879, 30, 35);
        require(host.last_mark_i_preset == 1.0 / 20.0, "next preset not loaded");
        click(605, 31);
        require(host.last_mark_i_parameter[15] == 0.18, "chorus inherited wet mix from prior preset");
        fixture.finish();
        return;
    }
    if (selector == "mark_i_velocity") {
        host.accept_mark_i_preset = true;
        const auto click = [&](std::int16_t x, std::int16_t y) {
            fixture.button(true, 1, false, x, y);
            fixture.button(false, 1, false, x, y);
            host.pump();
        };
        click(402, 52);
        fixture.await_pixel(210, 88, {36, 38, 46});
        click(725, 166);
        host.until([&] { return host.mark_i_velocity_edits == 1; }, "soft touch edit missing");
        require(host.last_mark_i_velocity == 0.0, "soft touch should set curve to zero");
        fixture.await_pixel(430, 203, {247, 185, 81});
        fixture.button(true, 1, false, 430, 250);
        host.until([&] { return host.mark_i_velocity_edits == 2; }, "graph press edit missing");
        require(host.last_mark_i_velocity > 0.7 && host.last_mark_i_velocity < 0.85,
                "graph press should move curve toward firm");
        fixture.drag_to(430, 233);
        host.until([&] { return host.mark_i_velocity_edits == 3; }, "graph drag edit missing");
        require(host.last_mark_i_velocity > 0.49 && host.last_mark_i_velocity < 0.52,
                "graph drag should bring curve near natural");
        fixture.button(false, 1, false, 430, 233);
        host.until([&] { return host.ends == 2; }, "graph drag did not end");
        fixture.key(XK_Down);
        host.until([&] { return host.mark_i_velocity_edits == 4; }, "keyboard curve edit missing");
        require(host.last_mark_i_velocity > 0.52 && host.last_mark_i_velocity < 0.54,
                "Down should move the curve toward firm");
        fixture.key(XK_Home);
        host.until([&] { return host.mark_i_velocity_edits == 5; }, "natural keyboard edit missing");
        require(host.last_mark_i_velocity == 0.5, "Home should restore the natural curve");
        require(host.begins == 4 && host.performs == 5 && host.ends == 4, "velocity edits not balanced");
        // Global tuning steppers: +0.5 Hz on A4, +1 bend semitone, then click
        // each value to reset. Each click is one balanced host edit.
        auto& tuning = fixture.mark_i_controller();
        constexpr vst::ParamID tune_id = 205, bend_id = 206;
        click(481, 375);
        const double cents = 1200.0 * std::log2(440.5 / 440.0);
        require(std::abs(tuning.getParamNormalized(tune_id) - (0.5 + cents / 200.0)) < 1e-12,
                "tune up did not raise A4 by 0.5 Hz");
        click(729, 375);
        require(tuning.getParamNormalized(bend_id) == 3.0 / 12.0, "bend up did not add a semitone");
        click(406, 375);
        require(tuning.getParamNormalized(tune_id) == 0.5, "clicking the tune value did not reset A440");
        click(673, 375);
        require(tuning.getParamNormalized(bend_id) == 2.0 / 12.0, "clicking the bend value did not reset it");
        require(host.begins == 8 && host.performs == 9 && host.ends == 8, "tuning edits not balanced");
        auto& controller = fixture.mark_i_controller();
        host.reset_counts();
        host.reject_mark_i_perform = true;
        click(725, 166);
        require(host.ends == 1 && controller.getParamNormalized(6) == 0.5,
                "refused touch preset changed velocity");
        click(430, 250);
        require(host.ends == 2 && controller.getParamNormalized(6) == 0.5,
                "refused graph edit changed velocity");
        fixture.key(XK_Escape);
        fixture.await_pixel(210, 88, {36, 38, 46}, false);
        require(controller.setParamNormalized(10, 0.5) == sdk::kResultOk, "set cabinet test baseline");
        click(980, 147);
        require(host.ends == 3 && controller.getParamNormalized(10) == 0.5,
                "refused cabinet switch changed the displayed cabinet");
        host.reject_mark_i_perform = false;
        click(980, 147);
        require(host.ends == 4 && controller.getParamNormalized(10) == 1.0,
                "cabinet switch did not recover from refusal");
        fixture.finish();
        return;
    }
    if (selector == "mark_i_resize") {
        require(fixture.view->canResize() == sdk::kResultTrue, "Mark I does not advertise resize");
        require(fixture.view->checkSizeConstraint(nullptr) == sdk::kInvalidArgument,
                "Mark I accepted a null constraint request");
        sdk::ViewRect small{5, 7, 200, 300}, large{0, 0, 3000, 3000}, wide{0, 0, 1246, 400};
        require(fixture.view->checkSizeConstraint(&small) == sdk::kResultOk &&
                small.getWidth() == 780 && small.getHeight() == 420, "Mark I minimum size");
        require(fixture.view->checkSizeConstraint(&large) == sdk::kResultOk &&
                large.getWidth() == 1560 && large.getHeight() == 840, "Mark I maximum size");
        require(fixture.view->checkSizeConstraint(&wide) == sdk::kResultOk &&
                wide.getWidth() == 1248 && wide.getHeight() == 672, "Mark I aspect ratio");
        sdk::ViewRect off_ratio{0, 0, 1248, 400};
        require(fixture.view->onSize(&off_ratio) != sdk::kResultOk, "Mark I accepted off-ratio resize");
        host.accept_mark_i_preset = true;
        auto click = [&](std::int16_t x, std::int16_t y, double zoom) {
            const auto px = static_cast<std::int16_t>(x * zoom);
            const auto py = static_cast<std::int16_t>(y * zoom);
            fixture.button(true, 1, false, px, py);
            fixture.button(false, 1, false, px, py);
            host.pump();
        };
        auto choose = [&](std::string_view search, double zoom, unsigned edit, double expected) {
            click(402, 28, zoom);
            for (const char c : search) { fixture.key(static_cast<xcb_keysym_t>(c)); }
            host.pump();
            click(350, 163, zoom);
            host.until([&] { return host.mark_i_preset_edits == edit; }, "resized search row did not load");
            require(host.last_mark_i_preset == expected, "resized search loaded wrong preset");
        };
        fixture.resize_mark_i(780, 420);
        choose("dirty twin", 0.75, 1, 7.0 / 20.0);
        fixture.resize_mark_i(1248, 672);
        choose("gospel warmth", 1.2, 2, 9.0 / 20.0);
        fixture.resize_mark_i(1040, 560);
        fixture.finish();
        return;
    }
    if (selector == "mark_i_browse") {
        host.accept_mark_i_preset = true;
        auto click = [&](std::int16_t x, std::int16_t y) {
            fixture.button(true, 1, false, x, y);
            fixture.button(false, 1, false, x, y);
            host.pump();
        };
        click(402, 28);
        fixture.await_pixel(210, 88, {36, 38, 46});
        fixture.await_pixel(218, 450, {18, 20, 26});
        fixture.key(XK_Down);
        fixture.await_pixel(218, 178, {87, 66, 38});
        require(host.mark_i_preset_edits == 0, "preview selected a host preset");
        for (const char c : std::string_view{"no preset zzz"}) { fixture.key(static_cast<xcb_keysym_t>(c)); }
        fixture.key(XK_Return);
        host.pump();
        require(host.mark_i_preset_edits == 0, "empty search changed the preset");
        fixture.key(XK_Escape);
        host.pump();
        click(402, 28);
        for (const char c : std::string_view{"dirty twin"}) { fixture.key(static_cast<xcb_keysym_t>(c)); }
        fixture.key(XK_Return);
        host.until([&] { return host.mark_i_preset_edits == 1; }, "search did not load a preset");
        require(host.last_mark_i_preset == 7.0 / 20.0, "search loaded the wrong factory preset");
        fixture.await_pixel(210, 88, {36, 38, 46}, false);
        require(host.begins == 23 && host.performs == 23 && host.ends == 23,
                "factory load did not balance preset and parameter edits");
        host.reset_counts();
        click(402, 28);
        for (const char c : std::string_view{"gospel warmth"}) { fixture.key(static_cast<xcb_keysym_t>(c)); }
        host.pump();
        click(350, 163);
        host.until([&] { return host.mark_i_preset_edits == 2; }, "search row click did not load a preset");
        require(host.last_mark_i_preset == 9.0 / 20.0, "search row click loaded the wrong preset");
        require(host.begins == 23 && host.performs == 23 && host.ends == 23,
                "mouse factory load did not balance edits");
        // 21 presets overflow the 16-row list: the keyboard keeps the selection
        // visible and row clicks map through the scrolled window.
        click(402, 28);
        for (int i = 0; i < 11; ++i) { fixture.key(XK_Down); }
        fixture.await_pixel(218, 430, {87, 66, 38});
        click(350, 163);
        host.until([&] { return host.mark_i_preset_edits == 3; }, "scrolled row click did not load a preset");
        require(host.last_mark_i_preset == 5.0 / 20.0, "scrolled row click loaded the wrong preset");
        // Seed the standalone-compatible file, then change it from the
        // real editor. The test uses its own XDG directory.
        char directory[] = "/tmp/rhodes-mark-i-favorites-XXXXXX";
        require(::mkdtemp(directory) != nullptr, "create isolated favorites directory");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() {
                std::error_code ec;
                std::filesystem::remove_all(directory, ec);
            }
        } cleanup{directory};
        require(::setenv("XDG_CONFIG_HOME", directory, 1) == 0, "select isolated favorites directory");
        const auto file = cleanup.directory / "fender-rhoades" / "favorites-v1";
        std::filesystem::create_directories(file.parent_path());
        { std::ofstream out{file}; out << "0000000100000000\n"; }
        click(402, 28);
        click(690, 98);
        fixture.key(XK_Return);
        host.until([&] { return host.mark_i_preset_edits == 4; }, "shared favorite did not load");
        require(host.last_mark_i_preset == 7.0 / 20.0, "favorites filter loaded the wrong row");

        click(402, 28);
        for (const char c : std::string_view{"gospel warmth"}) { fixture.key(static_cast<xcb_keysym_t>(c)); }
        host.pump();
        click(808, 163);
        std::string saved;
        { std::ifstream in{file}; std::getline(in, saved); }
        require(saved == "000000010100000000000", "starring a preset did not preserve shared favorites");
        require(host.mark_i_preset_edits == 4, "starring a preset loaded it");
        require(fixture.view->removed() == sdk::kResultOk, "favorite browser close failed");
        fixture.require_closed("favorite browser left a native child");
        fixture.attach();
        click(402, 28);
        fixture.key(XK_F4);
        host.pump();
        fixture.key(XK_Down);
        fixture.key(XK_Return);
        host.until([&] { return host.mark_i_preset_edits == 5; }, "saved favorite lost after reopening");
        require(host.last_mark_i_preset == 9.0 / 20.0, "reopened favorites list is wrong");
        click(402, 28);
        fixture.key(XK_F5);
        fixture.key(XK_Down);
        fixture.key(XK_Return);
        host.pump();
        require(host.mark_i_preset_edits == 5, "choosing a style loaded a preset");
        fixture.key(XK_Return);
        host.until([&] { return host.mark_i_preset_edits == 6; }, "style-filtered row did not load");
        require(host.last_mark_i_preset == 3.0 / 20.0, "style filter did not select Ballad");
        const auto user = cleanup.directory / "fender-rhoades" / "user-sound-v1";
        {
            std::ofstream out{user};
            out << "RhodesMarkI-UserSound-1\n7\n";
            for (int id = 0; id < 22; ++id) {
                out << (id == 10 ? "0.5" : id == 11 ? "0" : "0.37") << '\n';
            }
        }
        auto& controller = fixture.mark_i_controller();
        const auto previous_preset = controller.getParamNormalized(Host::mark_i_preset_id);
        const auto previous_volume = controller.getParamNormalized(0);
        const auto groups_before_user = host.group_ends;
        host.reset_counts();
        host.reject_mark_i_perform = true;
        click(160, 395);
        host.until([&] { return host.group_ends == groups_before_user + 1; }, "refused user recall did not close group");
        require(host.begins == 23 && host.ends == 23 && host.performs == 1 &&
                controller.getParamNormalized(Host::mark_i_preset_id) == previous_preset &&
                controller.getParamNormalized(0) == previous_volume, "refused user recall changed the editor");
        host.reject_mark_i_perform = false;
        host.reset_counts();
        click(160, 395);
        host.until([&] { return host.group_ends == groups_before_user + 2; }, "user recall did not close group");
        require(host.group_begins == groups_before_user + 2 && host.begins == 23 && host.performs == 23 && host.ends == 23 &&
                host.last_mark_i_preset == 7.0 / 20.0, "user recall did not publish the full grouped sound");
        for (vst::ParamID id = 0; id < 22; ++id) {
            const auto expected = id == 10 ? 0.5 : id == 11 ? 0.0 : 0.37;
            require(controller.getParamNormalized(id) == expected &&
                    host.last_mark_i_parameter[id] == expected, "user sound parameter was not recalled");
        }

        require(controller.setParamNormalized(0, 0.41) == sdk::kResultOk, "edit recalled volume");
        host.reset_counts();
        host.reject_mark_i_once = 2;
        click(160, 395);
        host.until([&] { return host.group_ends == groups_before_user + 3; }, "partial refusal did not close group");
        require(host.begins == 23 && host.ends == 23 && host.performs == 27 &&
                controller.getParamNormalized(0) == 0.41 && host.last_mark_i_parameter[0] == 0.41,
                "partial refusal did not send the previous sound back to the host");
        host.reset_counts();
        click(60, 395);
        std::ifstream saved_sound{user};
        std::string line;
        require(static_cast<bool>(std::getline(saved_sound, line)) && line == "RhodesMarkI-UserSound-1",
                "saved plug-in sound has wrong format");
        require(static_cast<bool>(std::getline(saved_sound, line)) && line == "7", "wrong saved factory base");
        require(static_cast<bool>(std::getline(saved_sound, line)) && std::stod(line) == 0.41,
                "saved plug-in sound did not capture edited volume");
        require(host.begins == 0 && host.performs == 0 && host.ends == 0, "saving touched host parameters");
        const auto groups_before_factory = host.group_ends;
        host.reset_counts();
        host.reject_mark_i_perform = true;
        click(878, 34);
        host.until([&] { return host.group_ends == groups_before_factory + 1; },
                   "refused factory preset did not close group");
        require(host.begins == 23 && host.ends == 23 && host.performs == 1 &&
                controller.getParamNormalized(Host::mark_i_preset_id) == 7.0 / 20.0 &&
                controller.getParamNormalized(0) == 0.41,
                "refused factory preset changed the editor");
        host.reject_mark_i_perform = false;
        const auto groups_before_slots = host.group_ends;
        click(259, 395);
        fixture.await_pixel(266, 390, {204, 142, 48});
        require(host.group_ends == groups_before_slots &&
                controller.getParamNormalized(0) == 0.41, "choosing a slot recalled a sound");
        require(controller.setParamNormalized(0, 0.29) == sdk::kResultOk, "edit second slot volume");
        click(60, 395);
        fixture.await_pixel(266, 390, {20, 22, 26});
        std::ifstream second{user.parent_path() / "user-sound-v1-slot-2"};
        std::string second_line;
        require(static_cast<bool>(std::getline(second, second_line)) &&
                second_line == "RhodesMarkI-UserSound-1", "second slot was not saved separately");
        click(233, 395);
        fixture.await_pixel(266, 390, {224, 224, 224});
        click(160, 395);
        host.until([&] { return host.group_ends == groups_before_slots + 1; },
                   "original user slot did not recall");
        require(controller.getParamNormalized(0) == 0.41, "second slot overwrote original user sound");
        click(259, 395);
        click(160, 395);
        host.until([&] { return host.group_ends == groups_before_slots + 2; },
                   "second user slot did not recall");
        require(controller.getParamNormalized(0) == 0.29, "second slot restored the wrong sound");
        fixture.finish();
        return;
    }
    if (selector == "mark_i") {
        const auto released = fixture.render_mark_i_keybed_audio(Fixture::AuditionEnd::mouse_up);
        const auto held = fixture.render_mark_i_keybed_audio(Fixture::AuditionEnd::held);
        require(released != held, "mouse-up did not change the rendered tail");
        const auto latched = fixture.render_mark_i_keybed_audio(Fixture::AuditionEnd::latched);
        require(released != latched, "mouse sustain latch did not affect the release");
        const auto latched_close = fixture.render_mark_i_keybed_audio(Fixture::AuditionEnd::latched_close);
        require(released == latched_close, "closing the editor did not release the latch");
        fixture.attach();
        const auto closed = fixture.render_mark_i_keybed_audio(Fixture::AuditionEnd::close);
        require(released == closed, "closing during audition did not render the mouse-up release");
        fixture.attach();
        constexpr std::int16_t key_a = 24, key_b = 47, key_y = 510, outside_y = 408;
        fixture.button(true, 1, false, key_a, key_y);
        fixture.await_pixel(key_a, key_y, {246, 192, 92});
        fixture.drag_to(key_b, key_y);
        fixture.await_pixel(key_a, key_y, {244, 240, 228});
        fixture.await_pixel(key_b, key_y, {246, 192, 92});
        fixture.drag_to(key_b, outside_y);
        fixture.await_pixel(key_b, key_y, {244, 240, 228});
        fixture.drag_to(key_b, key_y);
        fixture.await_pixel(key_b, key_y, {246, 192, 92});
        fixture.button(false, 1, false, key_b, key_y);
        fixture.await_pixel(key_b, key_y, {244, 240, 228});
        // Closing without a mouse-up must clear the gesture. A reopened
        // view must neither inherit the highlight nor ignore a fresh press.
        fixture.button(true, 1, false, key_a, key_y);
        fixture.await_pixel(key_a, key_y, {246, 192, 92});
        require(fixture.view->removed() == sdk::kResultOk,
                "Mark I editor removal during keybed drag failed");
        fixture.require_closed("Mark I keybed drag left a native child");
        fixture.attach();
        fixture.await_pixel(key_a, key_y, {244, 240, 228});
        fixture.button(true, 1, false, key_b, key_y);
        fixture.await_pixel(key_b, key_y, {246, 192, 92});
        fixture.button(false, 1, false, key_b, key_y);
        fixture.await_pixel(key_b, key_y, {244, 240, 228});
        auto& mark_controller = fixture.mark_i_controller();
        require(mark_controller.setParamNormalized(0, 0.26) == sdk::kResultOk &&
                mark_controller.setParamNormalized(1, 0.83) == sdk::kResultOk, "set modified factory values");
        const auto wheel = [&](std::uint8_t direction, bool fine, double expected) {
            host.reset_counts();
            fixture.button(true, direction, false, 62, 156, false, fine);
            host.until([&] { return host.ends == 1; }, "wheel gesture did not close");
            require(host.begins == 1 && host.performs == 1 && host.ends == 1 &&
                    std::abs(mark_controller.getParamNormalized(0) - expected) < 1e-12,
                    "wheel gesture did not update the knob by the expected step");
        };
        wheel(4, false, 0.28);
        wheel(5, true, 0.278);
        require(mark_controller.setParamNormalized(0, 0.26) == sdk::kResultOk, "restore test volume");
        host.reset_counts();
        host.reject_mark_i_perform = true;
        fixture.button(true, 1, false, 62, 156);
        host.until([&] { return host.begins == 1; }, "rejected drag did not start");
        fixture.drag_to(62, 142);
        host.until([&] { return host.performs == 1; }, "rejected drag target not delivered");
        require(mark_controller.getParamNormalized(0) == 0.26,
                "refused drag overwrote the displayed volume");
        host.reject_mark_i_perform = false;
        fixture.drag_to(62, 128);
        host.until([&] { return host.performs == 2; }, "drag did not recover after refusal");
        require(std::abs(mark_controller.getParamNormalized(0) - 0.36) < 1e-12,
                "drag did not resume from the last accepted volume");
        fixture.button(false, 1, false, 62, 128);
        host.until([&] { return host.ends == 1; }, "recovered drag did not end");
        require(mark_controller.setParamNormalized(0, 0.26) == sdk::kResultOk, "restore test volume");
        host.reset_counts();
        fixture.button(true, 1, false, 62, 156);
        fixture.button(false, 1, false, 62, 156);
        host.until([&] { return host.ends == 1; }, "knob focus click did not finish");
        host.reset_counts();
        fixture.key(XK_Up);
        host.until([&] { return host.ends == 1; }, "focused knob ignored Up");
        fixture.key(XK_Down, true);
        host.until([&] { return host.ends == 2; }, "focused knob ignored fine Down");
        require(std::abs(mark_controller.getParamNormalized(0) - 0.278) < 1e-12,
                "keyboard knob steps are incorrect");
        host.accept_mark_i_preset = true;
        fixture.key(XK_Tab);
        fixture.key(XK_Up);
        host.until([&] { return host.ends == 3; }, "next knob did not accept Up");
        require(std::abs(mark_controller.getParamNormalized(1) - 0.85) < 1e-12,
                "Tab did not move keyboard focus to Bark");
        fixture.key(XK_Escape);
        fixture.key(XK_Up);
        host.pump();
        require(host.ends == 3, "Escape did not release keyboard knob focus");
        require(mark_controller.setParamNormalized(0, 0.26) == sdk::kResultOk &&
                mark_controller.setParamNormalized(1, 0.83) == sdk::kResultOk, "restore knob fixture");
        host.reset_counts();
        const auto reset_volume = [&] {
            fixture.button(true, 1, false, 62, 156, true);
            fixture.button(false, 1, false, 62, 156, true);
            host.until([&] { return host.ends == 1; }, "knob reset did not close its edit gesture");
        };
        host.reject_mark_i_perform = true;
        reset_volume();
        require(mark_controller.getParamNormalized(0) == 0.26, "refused knob reset was not rolled back");
        host.reject_mark_i_perform = false;
        host.reset_counts();
        reset_volume();
        require(host.begins == 1 && host.performs == 1 && host.ends == 1 &&
                host.last_mark_i_parameter[0] == 0.75 && mark_controller.getParamNormalized(0) == 0.75 &&
                mark_controller.getParamNormalized(1) == 0.83 && host.mark_i_preset_edits == 0,
                "knob reset did not restore just the chosen factory value");
        host.reset_counts();
        require(mark_controller.setParamNormalized(0, 0.5) == sdk::kResultOk, "set volume before fine drag");
        fixture.button(true, 1, false, 62, 156);
        host.until([&] { return host.begins == 1; }, "fine drag did not start");
        fixture.drag_to(62, 142);
        host.until([&] { return host.performs == 1; }, "coarse motion did not dispatch");
        require(std::abs(host.last_mark_i_parameter[0] - 0.6) < 1e-12, "coarse drag scale changed");
        fixture.drag_to(62, 128, true);
        host.until([&] { return host.performs == 2; }, "fine motion did not dispatch");
        require(std::abs(host.last_mark_i_parameter[0] - 0.62) < 1e-12, "fine-motion toggle jumped");
        fixture.drag_to(62, 114);
        host.until([&] { return host.performs == 3; }, "coarse motion did not resume");
        require(std::abs(host.last_mark_i_parameter[0] - 0.72) < 1e-12, "coarse-motion toggle jumped");
        fixture.button(false, 1, false, 62, 114);
        host.until([&] { return host.ends == 1; }, "fine drag did not end as one gesture");
        host.reset_counts();
        for (int i = 0; i < 2; ++i) {
            fixture.button(true, 1);
            host.until([&] { return host.begins == 1; }, "Mark I volume press not dispatched");
            if (i == 0) {
                fixture.button(false, 1);
                host.until([&] { return host.ends == 1; }, "Mark I volume release not dispatched");
            }
            require(fixture.view->removed() == sdk::kResultOk, "Mark I editor removal failed");
            fixture.require_closed("Mark I editor child survived removal");
            require(host.begins == 1 && host.ends == 1 && host.performs == 0,
                    "Mark I gesture not balanced on release or close");
            if (i == 0) { fixture.attach(); host.reset_counts(); }
        }
        fixture.finish();
        return;
    }
    if (selector == "reopen_cycles") {
        const auto* public_view = fixture.view.get();
        for (unsigned cycle = 0; cycle < 10; ++cycle) {
            require(fixture.view->removed() == sdk::kResultOk, "cycle ordinary removal failed");
            fixture.require_closed("cycle removal left a native child");
            fixture.attach(); // Each reuse must finish an observed native photo paint.
            require(fixture.view.get() == public_view, "cycle replaced the public view");
            host.reset_counts();
            fixture.button(true, 4);
            host.until([&] { return host.ends == 1; }, "cycle reopened input not dispatched");
            require(host.begins == 1 && host.performs == 1 && host.ends == 1,
                    "cycle reopened gesture not balanced");
            require(host.order == std::vector<Stage>{Stage::begin, Stage::perform, Stage::end},
                    "cycle reopened gesture order");
        }
        require(fixture.view->removed() == sdk::kResultOk, "final cycle removal failed");
        fixture.require_closed("final cycle left a native child");
        require(host.begins == 1 && host.performs == 1 && host.ends == 1,
                "final cycle removal repeated gesture callbacks");
        fixture.finish();
        return;
    }
    if (selector == "sibling_survives") {
        require(host.events.size() == 1, "primary must register one shared native connection");
        const auto connection_generation = host.events.front().generation;
        fixture.open_sibling();
        require(host.events.size() == 1 && host.events.front().generation == connection_generation,
                "sibling did not reuse the same registered native connection");
        const auto redraw_count = [&] {
            return std::count_if(host.timers.begin(), host.timers.end(), [](const auto& timer) {
                return timer.interval == 16ms;
            });
        };
        require(redraw_count() == 2, "both native editors must register redraw timers");
        require(fixture.view->removed() == sdk::kResultOk, "primary removal with sibling failed");
        fixture.require_primary_closed_with_sibling();
        require(host.events.size() == 1 && host.events.front().generation == connection_generation,
                "primary removal replaced or retired the sibling connection");
        require(redraw_count() == 1, "primary removal did not retire exactly its redraw timer");
        fixture.repaint_sibling();
        host.reset_counts();
        fixture.button(true, 4, true);
        host.until([&] { return host.ends == 1; }, "surviving sibling input not dispatched");
        require(host.begins == 1 && host.performs == 1 && host.ends == 1,
                "surviving sibling gesture not balanced");
        require(host.order == std::vector<Stage>{Stage::begin, Stage::perform, Stage::end},
                "surviving sibling gesture order");
        fixture.close_sibling();
        require(host.begins == 1 && host.performs == 1 && host.ends == 1,
                "sibling removal repeated gesture callbacks");
        fixture.finish();
        return;
    }
    if (selector == "normal_close") {
        fixture.button(true, 1);
        host.until([&] { return host.begins == 1; }, "normal press not dispatched");
        require(fixture.view->removed() == sdk::kResultOk, "ordinary removed failed");
        fixture.require_closed("ordinary close left a native child");
        require(host.ends == 1 && host.performs == 0, "ordinary close gesture balance");
        require(!host.close_timer_registered(), "ordinary close scheduled deferred timer");
        fixture.finish();
        return;
    }
    const Stage trigger = selector == "remove_perform" ? Stage::perform :
                          selector == "remove_end" || selector == "focus_remove" ? Stage::end :
                          Stage::begin;
    bool hooked = false;
    if (selector == "focus_remove") {
        fixture.button(true, 1);
        host.until([&] { return host.begins == 1; }, "focus gesture not started");
    }
    host.hook = [&](Stage stage) {
        if (hooked || stage != trigger) { return; }
        hooked = true;
        host.refuse_close_timer = selector == "timer_refused";
        const auto result = fixture.view->removed();
        host.refuse_close_timer = false;
        require(result == (selector == "timer_refused" ? sdk::kResultFalse : sdk::kResultOk),
                "synchronous public removed returned unexpected result");
        require(fixture.child_exists() && fixture.parent_exists(),
                "native attachment destroyed while its callback is active");
        if (selector == "timer_refused") {
            require(host.refused == 1 && !host.close_timer_registered(),
                    "refused actual close timer was not observed or leaked registration");
            sdk::ViewRect rect;
            require(fixture.view->getSize(&rect) == sdk::kResultOk && rect.getWidth() == 1024,
                    "refused close left public view unusable");
            return;
        }
        require(host.close_timer_registered(), "successful removal did not register close timer");
        if (selector == "repeated_remove") {
            require(fixture.view->removed() == sdk::kResultOk, "repeated pending removal failed");
            require(std::count_if(host.timers.begin(), host.timers.end(), [](const auto& t) {
                return t.interval == 1ms;
            }) == 1, "repeated removal registered duplicate close timers");
        }
        if (selector == "reopen") {
            require(fixture.view->attached(fixture.parent_handle(), sdk::kPlatformTypeX11EmbedWindowID)
                    == sdk::kResultFalse, "attachment succeeded while close was pending");
        }
        if (selector == "nested_pump") {
            const auto before = host.close_ticks;
            host.until([&] { return host.close_ticks >= before + 2; }, "nested timer did not fire");
            require(fixture.child_exists() && host.close_timer_registered(),
                    "nested timer tore down active native callback");
        }
        if (selector == "parent_destroy_after_remove") { fixture.destroy_parent(); }
        if (selector == "release_host_reference_after_remove") { fixture.view = nullptr; }
    };
    if (selector == "remove_perform") { fixture.button(true, 4); }
    else if (selector == "remove_end") { fixture.right_key(); }
    else if (selector == "focus_remove") {
        require(fixture.view->onFocus(false) == sdk::kResultOk, "public focus-loss dispatch failed");
    } else { fixture.button(true, 1); }
    // Suppress timer dispatch until the native event callback has returned so
    // its continued native attachment and canceled interaction can be inspected.
    const auto dispatch_deadline = Clock::now() + 2s;
    while (!hooked) {
        require(Clock::now() < dispatch_deadline, "host removal hook was not reached");
        host.pump(false);
        (void)::poll(nullptr, 0, 2);
    }
    host.hook = {};
    require(host.begins == 1 && host.ends == 1, "removal did not balance exactly one accepted gesture");
    require(host.performs == (trigger == Stage::perform || selector == "remove_end" ? 1U : 0U),
            "unexpected perform count after canceled interaction");
    require(host.order.front() == Stage::begin && host.order.back() == Stage::end,
            "gesture ordering was not begin through end");
    if (selector == "timer_refused") {
        require(fixture.parent_exists() && fixture.child_exists(), "refusal lost native attachment");
        host.reset_counts();
        fixture.button(true, 4);
        host.until([&] { return host.ends == 1; }, "refused removal disabled fresh native input");
        require(host.begins == 1 && host.performs == 1,
                "fresh gesture after refused removal was not balanced");
        // Later ordinary close must still remove the same attached child. A
        // premature SDK parent clear would strand it and fail this assertion.
        require(fixture.view->removed() == sdk::kResultOk, "ordinary retry after timer refusal failed");
        fixture.require_closed("retry after timer refusal stranded native child");
        fixture.finish();
        return;
    }
    if (selector != "parent_destroy_after_remove") {
        require(fixture.child_exists(), "teardown happened before the safe timer turn");
    }
    if (fixture.view && selector != "parent_destroy_after_remove") {
        // Pending removal permanently disables interaction for this attachment.
        const auto completed_performs = host.performs;
        fixture.button(true, 4); fixture.right_key(); host.pump(false);
        require(host.begins == 1 && host.ends == 1, "pending editor accepted a new gesture");
        require(host.performs == completed_performs, "pending editor performed an unbracketed edit");
    }
    host.until([&] { return !host.close_timer_registered(); }, "deferred close timer did not retire");
    require(host.close_ticks > 0, "no actual UI timer turn completed removal");
    fixture.require_closed("safe timer failed to destroy native child");
    require(host.begins == 1 && host.ends == 1, "deferred teardown repeated gesture callbacks");
    if (selector == "reopen") {
        fixture.attach(); host.reset_counts(); fixture.button(true, 4);
        host.until([&] { return host.ends == 1; }, "reopened editor did not accept native input");
        require(host.begins == 1 && host.performs == 1, "reopened gesture not balanced");
        require(fixture.view->removed() == sdk::kResultOk, "reopened ordinary removal failed");
        fixture.require_closed("reopened child survived ordinary removal");
    }
    fixture.finish();
}

void watchdog(int) {
    constexpr char message[] = "FAIL native photo lifecycle: 20-second watchdog expired\n";
    const auto ignored = ::write(STDERR_FILENO, message, sizeof(message) - 1);
    (void)ignored; ::_exit(1);
}
} // namespace

int main(int argc, char** argv) {
    if (std::signal(SIGALRM, watchdog) == SIG_ERR) { return 1; }
    ::alarm(20);
    try {
        require(argc == 3, "usage: vst3_photo_lifecycle_test BUNDLE SELECTOR");
        run(argv[1], argv[2]);
        ::alarm(0);
        std::cout << "PASS native photo lifecycle " << argv[2] << '\n';
        return 0;
    } catch (const std::exception& error) {
        ::alarm(0);
        std::cerr << "FAIL native photo lifecycle: " << error.what() << '\n';
        return 1;
    }
}
