#include "rhodes/mark_i_control_text.hpp"
#include "mark_i_editor.hpp"
#include "mark_i_controller.hpp"
#include "mark_i_ids.hpp"
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/audition_drag.hpp"
#include "rhodes/mark_i_keybed.hpp"
#include "rhodes/mark_i_knob_drag.hpp"
#include "rhodes/mark_i_presets.hpp"
#include "rhodes/mark_i_preset_search.hpp"
#include "rhodes/mark_i_settings.hpp"
#include "rhodes/mark_i_favorites.hpp"
#include "rhodes/mark_i_user_sound.hpp"

#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cfont.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/cview.h"
#include "vstgui/plugin-bindings/vst3editor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rhodes::mark_i_vst3 {
namespace {

using namespace VSTGUI;

inline constexpr CCoord kEditorWidth = 1040.0;
inline constexpr CCoord kEditorHeight = 560.0;

class MarkIPanelView final : public CView {
public:
    MarkIPanelView(const CRect& size, MarkIController* controller)
        : CView(size), controller_(controller) {
        layout_controls();
    }

    void draw(CDrawContext* ctx) override {
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect r = getViewSize();

        // 1. Vintage Black Tolex Body
        ctx->setFillColor(CColor(18, 19, 22, 255));
        ctx->drawRect(r, kDrawFilled);

        // 2. Top Chrome & Brushed Aluminum Nameplate Header
        const CRect header(0, 0, kEditorWidth, 68);
        ctx->setFillColor(CColor(28, 30, 35, 255));
        ctx->drawRect(header, kDrawFilled);
        ctx->setFrameColor(CColor(185, 152, 92, 255));
        ctx->setLineWidth(2.0);
        ctx->drawLine(CPoint(0, 68), CPoint(kEditorWidth, 68));

        // Brand title
        draw_text(ctx, CRect(24, 10, 420, 40), "FENDER RHODES  MARK I", 20.0,
                  CColor(242, 228, 196, 255), kLeftText, true);
        draw_text(ctx, CRect(24, 40, 420, 60), "73-KEY PHYSICAL MODELING STAGE & SUITCASE", 10.5,
                  CColor(168, 156, 134, 255), kLeftText, false);

        // Preset selector bar
        const CRect preset_box(470, 14, 900, 54);
        ctx->setFillColor(CColor(15, 16, 19, 255));
        ctx->drawRect(preset_box, kDrawFilled);
        ctx->setFrameColor(CColor(92, 82, 64, 255));
        ctx->setLineWidth(1.2);
        ctx->drawRect(preset_box, kDrawStroked);

        // Prev / Next preset buttons
        draw_button(ctx, prev_preset_rect_, "<", false);
        draw_button(ctx, next_preset_rect_, ">", false);
        draw_button(ctx, kBrowseButton, "BROWSE", browse_open_);
        draw_button(ctx, kVelocityButton, "VELOCITY", velocity_open_);

        const std::size_t pidx = current_preset_index();
        draw_text(ctx, CRect(512, 16, 858, 36), kMarkIPresets[pidx].name, 13.5,
                  CColor(248, 224, 168, 255), kCenterText, true);
        draw_text(ctx, CRect(512, 36, 858, 52), kMarkIPresets[pidx].category, 10.0,
                  CColor(150, 145, 135, 255), kCenterText, false);

        // Vibrato amber LED indicator
        const bool vib_on = param_value(MarkIParamId::VibratoOn) >= 0.5;
        ctx->setFillColor(vib_on ? CColor(255, 164, 42, 255) : CColor(65, 42, 24, 255));
        ctx->drawEllipse(CRect(930, 24, 946, 40), kDrawFilled);
        draw_text(ctx, CRect(952, 24, 1024, 42), "VIBRATO", 10.0,
                  CColor(186, 174, 152, 255), kLeftText, true);

        // 3. Section Panels (Voicing, Preamp/Cabinet, Suitcase Vibrato, Studio FX)
        draw_section(ctx, CRect(16, 80, 512, 226), "VOICING & MECHANICS");
        draw_section(ctx, CRect(524, 80, 1024, 226), "PREAMP & CABINET");
        draw_section(ctx, CRect(16, 236, 364, 382), "SUITCASE VIBRATO");
        draw_section(ctx, CRect(376, 236, 1024, 382), "STUDIO EFFECTS RACK");
        for (std::size_t i = 0; i < kEffectButtons.size(); ++i) {
            const auto mix = MarkIController::effect_mix_controls[i];
            const bool active = param_value(mix) > kMarkIEffectMixBypassThreshold;
            draw_button(ctx, kEffectButtons[i], active ? kEffectOnText[i] : kEffectOffText[i], active);
        }

        // 4. Draw all knobs
        for (const auto& k : knobs_) {
            draw_knob(ctx, k);
        }

        // 5. Cabinet 3-way switch & Vibrato toggle
        const int cab = static_cast<int>(std::lround(param_value(MarkIParamId::Cabinet) * 2.0));
        draw_button(ctx, cab_rects_[0], "DI", cab == 0);
        draw_button(ctx, cab_rects_[1], "SUITCASE", cab == 1);
        draw_button(ctx, cab_rects_[2], "TWIN", cab == 2);
        draw_button(ctx, vib_toggle_rect_, vib_on ? "VIB ON" : "VIB OFF", vib_on);

        // 6. Walnut trim rail above keyboard
        ctx->setFillColor(CColor(76, 44, 24, 255));
        ctx->drawRect(CRect(0, 392, kEditorWidth, 406), kDrawFilled);
        draw_text(ctx, CRect(467, 392, 712, 406), "CTRL-CLICK: RESET  ·  SHIFT-DRAG: FINE", 9.0,
                  CColor(224, 199, 158, 255), kCenterText, false);
        ctx->setFillColor(CColor(120, 24, 24, 255)); // Classic red keybed felt strip
        ctx->drawRect(CRect(0, 406, kEditorWidth, 412), kDrawFilled);

#if defined(__linux__)
        draw_button(ctx, kSaveUserButton, "SAVE USER", false);
        draw_button(ctx, kLoadUserButton, "LOAD USER", false);
        for (std::size_t i = 0; i < kUserSlots.size(); ++i) {
            const auto& slot = kUserSlots[i];
            draw_button(ctx, slot, mark_i_ui::kUserSoundSlotNames[i], user_slot_ == i);
            if (occupied_slots_[i]) {
                ctx->setFillColor(user_slot_ == i ? CColor(20, 22, 26, 255) : CColor(224, 224, 224, 255));
                ctx->drawRect(CRect(slot.right - 6, slot.top + 4, slot.right - 3, slot.top + 7), kDrawFilled);
            }
        }
        draw_text(ctx, CRect(329, 384, 456, 408), user_status_, 10.0,
                  CColor(224, 199, 158, 255), kLeftText, false);
#endif

        draw_button(ctx, kSustainButton, "SUSTAIN", sustain_latched_);

        // 7. Interactive 73-Key Keyboard (E1..E7)
        draw_keyboard(ctx);
        if (browse_open_) { draw_browser(ctx, pidx); }
        if (velocity_open_) { draw_velocity_panel(ctx); }

        setDirty(false);
    }

    void release_audition_sustain() {
        if (std::exchange(sustain_latched_, false) && controller_) {
            (void)controller_->send_audition_sustain(false);
        }
    }

    auto audition_note_callback() {
        return [this](int note, double velocity) {
            if (controller_) { controller_->send_audition_note(note, velocity); }
            invalid();
        };
    }

    CMouseEventResult onMouseDown(CPoint& where, const CButtonState& buttons) override {
        if (!buttons.isLeftButton() || controller_ == nullptr) {
            return kMouseEventNotHandled;
        }
        clear_knob_focus();
        if (browse_open_) {
            if (kCloseBrowser.pointInside(where) || !kBrowserPanel.pointInside(where)) {
                close_browser();
            } else if (kStyleButton.pointInside(where)) {
                style_open_ = !style_open_;
                style_cursor_ = style_;
                invalid();
            } else if (style_open_) {
                const auto count = static_cast<CCoord>(mark_i_ui::preset_styles().size());
                if (where.x >= kStyleButton.left && where.x < kStyleButton.right &&
                    where.y >= kStyleTop && where.y < kStyleTop + kStyleHeight * count) {
                    apply_style(static_cast<std::size_t>((where.y - kStyleTop) / kStyleHeight));
                } else {
                    style_open_ = false;
                    invalid();
                }
            } else if (kFavoritesFilter.pointInside(where)) {
                toggle_favorites_filter();
            } else if (const auto row = row_at(where.y);
                       where.x >= kBrowserRowsLeft && where.x < kBrowserRowsRight && row) {
                if (where.x >= kFavoriteColumn) { toggle_favorite(*row); }
                else { load_row(*row); }
            } else if (auto* owner = getFrame()) { owner->setFocusView(this); }
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        const SharedPointer<MarkIPanelView> mouse_keep_alive{this};
        if (!velocity_open_ && kBrowseButton.pointInside(where)) {
            open_browser();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }

        if (velocity_open_ && where.y < keyboard_rect_.top) {
            if (kCloseVelocity.pointInside(where) || !kVelocityPanel.pointInside(where)) {
                close_velocity();
            } else if (click_tuning(where)) {
            } else if (kVelocityGraph.pointInside(where)) {
                const SharedPointer<MarkIPanelView> keep_alive{this};
                const Steinberg::IPtr<MarkIController> owner{controller_};
                if (owner->beginEdit(kVelocityParam) != Steinberg::kResultOk) {
                    return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                if (!getFrame()) {
                    (void)owner->endEdit(kVelocityParam);
                    return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                dragging_velocity_ = true;
                set_velocity_from_y(where.y);
                return kMouseEventHandled;
            } else {
                for (std::size_t i = 0; i < kVelocityOptions.size(); ++i) {
                    if (kVelocityOptions[i].pointInside(where)) {
                        set_param_via_controller(MarkIParamId::VelocityCurve, static_cast<double>(i) * 0.5);
                        invalid();
                        break;
                    }
                }
            }
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (kVelocityButton.pointInside(where)) {
            open_velocity();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }

        if (kSustainButton.pointInside(where)) {
            const bool previous = sustain_latched_;
            sustain_latched_ = !previous;
            if (!controller_->send_audition_sustain(!previous)) { sustain_latched_ = previous; }
            invalid();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }

#if defined(__linux__)
        for (std::size_t i = 0; i < kUserSlots.size(); ++i) {
            if (!kUserSlots[i].pointInside(where)) { continue; }
            user_slot_ = i;
            occupied_slots_ = mark_i_ui::occupied_user_sound_slots();
            user_status_ = "";
            invalid();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (kSaveUserButton.pointInside(where) || kLoadUserButton.pointInside(where)) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            if (kSaveUserButton.pointInside(where)) {
                save_user_sound();
            } else {
                load_user_sound();
            }
            invalid();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
#endif

        // Preset navigation
        if (prev_preset_rect_.pointInside(where)) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            const std::size_t cur = current_preset_index();
            const std::size_t next = (cur == 0) ? (kMarkIPresetCount - 1) : (cur - 1);
            controller_->select_preset(next);
            invalid();
            return kMouseEventHandled;
        }
        if (next_preset_rect_.pointInside(where)) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            const std::size_t cur = current_preset_index();
            controller_->select_preset((cur + 1) % kMarkIPresetCount);
            invalid();
            return kMouseEventHandled;
        }
        // Cabinet buttons
        for (int i = 0; i < 3; ++i) {
            if (cab_rects_[static_cast<std::size_t>(i)].pointInside(where)) {
                set_param_via_controller(MarkIParamId::Cabinet, static_cast<double>(i) * 0.5);
                invalid();
                return kMouseEventHandled;
            }
        }
        // Vibrato toggle
        if (vib_toggle_rect_.pointInside(where)) {
            const bool cur = param_value(MarkIParamId::VibratoOn) >= 0.5;
            set_param_via_controller(MarkIParamId::VibratoOn, cur ? 0.0 : 1.0);
            invalid();
            return kMouseEventHandled;
        }
        for (std::size_t i = 0; i < kEffectButtons.size(); ++i) {
            if (kEffectButtons[i].pointInside(where)) {
                const SharedPointer<MarkIPanelView> keep_alive{this};
                controller_->toggle_effect_mix(MarkIController::effect_mix_controls[i]);
                invalid();
                return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
            }
        }
        // Knobs
        for (std::size_t i = 0; i < knobs_.size(); ++i) {
            if (knobs_[i].hit_rect.pointInside(where)) {
                focus_knob(static_cast<int>(i));
                if (buttons.isControlSet() || buttons.isAppleSet()) {
                    reset_knob(knobs_[i].param);
                    return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                const SharedPointer<MarkIPanelView> keep_alive{this};
                const Steinberg::IPtr<MarkIController> owner{controller_};
                const auto pid = static_cast<Steinberg::Vst::ParamID>(knobs_[i].param);
                if (owner->beginEdit(pid) != Steinberg::kResultOk) {
                    return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                if (!getFrame()) {
                    (void)owner->endEdit(pid);
                    return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                dragging_knob_ = static_cast<int>(i);
                knob_drag_.begin(where.y, owner->getParamNormalized(pid), buttons.isShiftSet());
                return kMouseEventHandled;
            }
        }
        // 73-Key Keyboard
        if (where.y >= keyboard_rect_.top && where.y <= keyboard_rect_.bottom) {
            const int note = hit_test_keyboard(where);
            if (note >= kMarkIMinMidi && note <= kMarkIMaxMidi) {
                const double vel = mark_i_mouse_velocity(
                    (where.y - keyboard_rect_.top) / keyboard_rect_.getHeight());
                const SharedPointer<MarkIPanelView> keep_alive{this};
                audition_drag_.begin(note, vel, audition_note_callback());
                return kMouseEventHandled;
            }
        }
        return kMouseEventNotHandled;
    }

    void onMouseWheelEvent(MouseWheelEvent& event) override {
        if (browse_open_ && !style_open_ && std::isfinite(event.deltaY) && event.deltaY != 0.0) {
            event.consumed = true;
            first_row_ = mark_i_ui::browser_scroll(first_row_, event.deltaY > 0.0 ? -3 : 3, matches_.size());
            selected_row_ = mark_i_ui::browser_clamp_selection(selected_row_, first_row_, matches_.size());
            invalid();
            return;
        }
        if (!controller_ || browse_open_ || velocity_open_ || dragging_knob_ >= 0 ||
            audition_drag_.active() || !std::isfinite(event.deltaY) || event.deltaY == 0.0) {
            return;
        }
        for (const auto& knob : knobs_) {
            if (!knob.hit_rect.pointInside(event.mousePosition)) { continue; }
            event.consumed = true;
            set_param_via_controller(knob.param, mark_i_ui::knob_scroll(param_value(knob.param),
                           event.deltaY, event.modifiers.has(ModifierKey::Shift)));
            return;
        }
    }

    void onKeyboardEvent(KeyboardEvent& event) override {
        if ((!browse_open_ && !velocity_open_ && focused_knob_ < 0) || event.type != EventType::KeyDown ||
            event.modifiers.has(ModifierKey::Control) || event.modifiers.has(ModifierKey::Alt) ||
            event.modifiers.has(ModifierKey::Super)) { return; }

        if (velocity_open_) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            if (event.virt == VirtualKey::Escape) {
                event.consumed = true;
                end_velocity_drag();
                close_velocity();
            } else {
                auto value = param_value(MarkIParamId::VelocityCurve);
                switch (event.virt) {
                    case VirtualKey::Up: value -= 0.02; break;
                    case VirtualKey::Down: value += 0.02; break;
                    case VirtualKey::Home: value = 0.5; break;
                    default: return;
                }
                if (dragging_velocity_) { return; }
                event.consumed = true;
                set_param_via_controller(MarkIParamId::VelocityCurve, std::clamp(value, 0.0, 1.0));
                invalid();
            }
            return;
        }
        if (!browse_open_) {
            if (dragging_knob_ >= 0 || focused_knob_ < 0) { return; }
            const SharedPointer<MarkIPanelView> keep_alive{this};
            const bool fine = event.modifiers.has(ModifierKey::Shift);
            const auto id = knobs_[static_cast<std::size_t>(focused_knob_)].param;
            switch (event.virt) {
                case VirtualKey::Up:
                case VirtualKey::Down:
                    event.consumed = true;
                    set_param_via_controller(id, mark_i_ui::knob_scroll(
                        param_value(id), event.virt == VirtualKey::Up ? 1.0 : -1.0, fine));
                    break;
                case VirtualKey::Home:
                    event.consumed = true;
                    reset_knob(id);
                    break;
                case VirtualKey::Tab: {
                    const int next = focused_knob_ + (fine ? -1 : 1);
                    if (next < 0 || static_cast<std::size_t>(next) >= knobs_.size()) {
                        clear_knob_focus();
                    } else {
                        event.consumed = true;
                        focus_knob(next);
                    }
                    break;
                }
                case VirtualKey::Escape:
                    event.consumed = true;
                    clear_knob_focus();
                    break;
                default:
                    break;
            }
            return;
        }
        if (event.virt == VirtualKey::F5) {
            event.consumed = true;
            if (!event.isRepeat) {
                style_open_ = !style_open_;
                style_cursor_ = style_;
                invalid();
            }
            return;
        }
        if (style_open_) {
            event.consumed = true;
            switch (event.virt) {
                case VirtualKey::Escape: style_open_ = false; break;
                case VirtualKey::Up: if (style_cursor_ > 0) { --style_cursor_; } break;
                case VirtualKey::Down:
                    if (style_cursor_ + 1 < mark_i_ui::preset_styles().size()) { ++style_cursor_; }
                    break;
                case VirtualKey::Return:
                case VirtualKey::Enter: apply_style(style_cursor_); return;
                default: return;
            }
            invalid();
            return;
        }
        switch (event.virt) {
            case VirtualKey::Escape:
                event.consumed = true;
                close_browser();
                return;
            case VirtualKey::Return:
            case VirtualKey::Enter:
                event.consumed = true;
                load_row(selected_row_);
                return;
            case VirtualKey::F3:
                if (!event.isRepeat) { toggle_favorite(selected_row_); }
                break;
            case VirtualKey::F4:
                if (!event.isRepeat) { toggle_favorites_filter(); }
                break;
            case VirtualKey::Up:
                if (selected_row_ > 0) { --selected_row_; }
                follow_selection();
                break;
            case VirtualKey::Down:
                if (selected_row_ + 1 < matches_.size()) { ++selected_row_; }
                follow_selection();
                break;
            case VirtualKey::Back:
                if (!query_.empty()) {
                    query_.pop_back();
                    update_matches();
                }
                break;
            default: {
                const auto character = event.virt == VirtualKey::Space ? U' ' : event.character;
                if (character < U' ' || character > U'~') { return; }
                if (query_.size() < 60) {
                    query_.push_back(static_cast<char>(character));
                    update_matches();
                }
                break;
            }
        }
        event.consumed = true;
        invalid();
    }

    CMouseEventResult onMouseMoved(CPoint& where, const CButtonState& buttons) override {
        if (!buttons.isLeftButton() || controller_ == nullptr) {
            return kMouseEventNotHandled;
        }
        if (dragging_velocity_) {
            set_velocity_from_y(where.y);
            return kMouseEventHandled;
        }
        if (dragging_knob_ >= 0) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            const Steinberg::IPtr<MarkIController> owner{controller_};
            const auto& k = knobs_[static_cast<std::size_t>(dragging_knob_)];
            const auto pid = static_cast<Steinberg::Vst::ParamID>(k.param);
            const bool fine = buttons.isShiftSet();
            const double target = knob_drag_.move(where.y, fine);
            const double previous = owner->getParamNormalized(pid);
            if (target != previous &&
                (owner->setParamNormalized(pid, target) != Steinberg::kResultOk ||
                 owner->performEdit(pid, target) != Steinberg::kResultOk)) {
                if (owner->getParamNormalized(pid) == target) {
                    (void)owner->setParamNormalized(pid, previous);
                }
                knob_drag_.begin(where.y, owner->getParamNormalized(pid), fine);
            }
            invalid();
            return kMouseEventHandled;
        }
        if (audition_drag_.active()) {
            const int note = keyboard_rect_.pointInside(where) ? hit_test_keyboard(where) : -1;
            const double vel = mark_i_mouse_velocity(
                (where.y - keyboard_rect_.top) / keyboard_rect_.getHeight());
            const SharedPointer<MarkIPanelView> keep_alive{this};
            audition_drag_.move(note, vel, audition_note_callback());
            return kMouseEventHandled;
        }
        return kMouseEventNotHandled;
    }

    CMouseEventResult onMouseUp(CPoint& /*where*/, const CButtonState& /*buttons*/) override {
        if (dragging_velocity_) {
            end_velocity_drag();
            return kMouseEventHandled;
        }
        if (dragging_knob_ >= 0 && controller_ != nullptr) {
            const auto pid = static_cast<Steinberg::Vst::ParamID>(
                knobs_[static_cast<std::size_t>(dragging_knob_)].param);
            dragging_knob_ = -1;
            controller_->endEdit(pid);
            return kMouseEventHandled;
        }
        if (audition_drag_.active()) {
            const SharedPointer<MarkIPanelView> keep_alive{this};
            audition_drag_.end(audition_note_callback());
            return kMouseEventHandled;
        }
        return kMouseEventNotHandled;
    }

    CMouseEventResult onMouseCancel() override {
        const SharedPointer<MarkIPanelView> keep_alive{this};
        end_velocity_drag();
        if (dragging_knob_ >= 0 && controller_ != nullptr) {
            const auto pid = static_cast<Steinberg::Vst::ParamID>(
                knobs_[static_cast<std::size_t>(dragging_knob_)].param);
            dragging_knob_ = -1;
            controller_->endEdit(pid);
        }
        audition_drag_.end(audition_note_callback());
        return kMouseEventHandled;
    }

    void looseFocus() override {
        if (focused_knob_ >= 0) {
            focused_knob_ = -1;
            setWantsFocus(false);
            invalid();
        }
        CView::looseFocus();
    }

private:
    static inline const std::array<CRect, 3> kEffectButtons{{
        {550, 243, 662, 266}, {670, 243, 782, 266}, {790, 243, 902, 266}
    }};
    static constexpr std::array<const char*, 3> kEffectOnText{"CHORUS ON", "PHASER ON", "REVERB ON"};
    static constexpr std::array<const char*, 3> kEffectOffText{"CHORUS OFF", "PHASER OFF", "REVERB OFF"};
    static inline const CRect kSustainButton{744, 385, 836, 406};
    bool sustain_latched_ = false;
    static inline const CRect kVelocityButton{358, 42, 453, 62};
    static inline const CRect kVelocityPanel{203, 78, 837, 400};
    static inline const CRect kCloseVelocity{749, 86, 825, 112};
    static inline const CRect kVelocityGraph{260, 135, 600, 330};
    static inline const std::array<CRect, 3> kVelocityOptions{{
        {647, 151, 806, 181}, {647, 193, 806, 223}, {647, 235, 806, 265}
    }};
    static constexpr auto kVelocityParam = static_cast<Steinberg::Vst::ParamID>(MarkIParamId::VelocityCurve);
    // Global tuning row under the graph: steppers around a value that resets on click.
    static inline const CRect kTuneDown{318, 362, 344, 388};
    static inline const CRect kTuneValue{348, 362, 464, 388};
    static inline const CRect kTuneUp{468, 362, 494, 388};
    static inline const CRect kBendDown{604, 362, 630, 388};
    static inline const CRect kBendValue{634, 362, 712, 388};
    static inline const CRect kBendUp{716, 362, 742, 388};

    [[nodiscard]] double setting_value(Steinberg::Vst::ParamID id, double fallback) const {
        return controller_ == nullptr ? fallback : controller_->getParamNormalized(id);
    }

    bool click_tuning(const CPoint& where) {
        const double cents = mark_i_tune_cents(setting_value(kParamTune, 0.5));
        const int bend = mark_i_bend_semitones(setting_value(kParamBendRange, kMarkIDefaultBendNormalized));
        if (kTuneDown.pointInside(where)) {
            set_param_id_via_controller(kParamTune, mark_i_tune_normalized(mark_i_ui::step_tune_cents(cents, -1)));
        } else if (kTuneUp.pointInside(where)) {
            set_param_id_via_controller(kParamTune, mark_i_tune_normalized(mark_i_ui::step_tune_cents(cents, 1)));
        } else if (kTuneValue.pointInside(where)) {
            set_param_id_via_controller(kParamTune, 0.5);
        } else if (kBendDown.pointInside(where)) {
            set_param_id_via_controller(kParamBendRange, mark_i_bend_normalized(bend - 1));
        } else if (kBendUp.pointInside(where)) {
            set_param_id_via_controller(kParamBendRange, mark_i_bend_normalized(bend + 1));
        } else if (kBendValue.pointInside(where)) {
            set_param_id_via_controller(kParamBendRange, kMarkIDefaultBendNormalized);
        } else {
            return false;
        }
        return true;
    }

    void draw_tuning(CDrawContext* ctx) const {
        const CColor gold(205, 173, 115, 255), light(242, 228, 196, 255), amber(247, 185, 81, 255);
        const double cents = mark_i_tune_cents(setting_value(kParamTune, 0.5));
        const int bend = mark_i_bend_semitones(setting_value(kParamBendRange, kMarkIDefaultBendNormalized));
        const auto value_box = [&](const CRect& r, const char* text, bool changed) {
            ctx->setFillColor(CColor(16, 19, 25, 255));
            ctx->drawRect(r, kDrawFilled);
            draw_text(ctx, r, text, 11.5, changed ? amber : light, kCenterText, true);
        };
        char tune_text[32]{};
        std::snprintf(tune_text, sizeof(tune_text), "A4 = %.1f Hz", mark_i_a4_hz(cents));
        char bend_text[16]{};
        std::snprintf(bend_text, sizeof(bend_text), "\u00B1%d st", bend);
        draw_text(ctx, CRect(217, 362, 314, 388), "MASTER TUNE", 10.5, gold, kLeftText, true);
        draw_button(ctx, kTuneDown, "-", false);
        value_box(kTuneValue, tune_text, cents != 0.0);
        draw_button(ctx, kTuneUp, "+", false);
        draw_text(ctx, CRect(512, 362, 600, 388), "BEND RANGE", 10.5, gold, kLeftText, true);
        draw_button(ctx, kBendDown, "-", false);
        value_box(kBendValue, bend_text, bend != kMarkIDefaultBendSemitones);
        draw_button(ctx, kBendUp, "+", false);
    }

    void focus_knob(int index) {
        focused_knob_ = index;
        setWantsFocus(true);
        if (auto* owner = getFrame()) { owner->setFocusView(this); }
        invalid();
    }

    void clear_knob_focus() {
        if (std::exchange(focused_knob_, -1) < 0) { return; }
        setWantsFocus(false);
        if (auto* owner = getFrame(); owner && owner->getFocusView() == this) {
            owner->setFocusView(nullptr);
        }
        invalid();
    }

    void open_velocity() {
        velocity_open_ = true;
        setWantsFocus(true);
        if (auto* owner = getFrame()) { owner->setFocusView(this); }
        invalid();
    }

    void close_velocity() {
        velocity_open_ = false;
        setWantsFocus(false);
        if (auto* owner = getFrame(); owner && owner->getFocusView() == this) {
            owner->setFocusView(nullptr);
        }
        invalid();
    }

    void end_velocity_drag() {
        if (!std::exchange(dragging_velocity_, false) || controller_ == nullptr) { return; }
        controller_->endEdit(kVelocityParam);
    }

    void set_velocity_from_y(CCoord y) {
        const double output = (kVelocityGraph.bottom - y) / kVelocityGraph.getHeight();
        const double curve = mark_i_velocity_curve_from_midpoint(output);
        const SharedPointer<MarkIPanelView> keep_alive{this};
        const Steinberg::IPtr<MarkIController> owner{controller_};
        const double previous = owner->getParamNormalized(kVelocityParam);
        if (owner->setParamNormalized(kVelocityParam, curve) == Steinberg::kResultOk &&
            owner->performEdit(kVelocityParam, curve) != Steinberg::kResultOk &&
            owner->getParamNormalized(kVelocityParam) == curve) {
            (void)owner->setParamNormalized(kVelocityParam, previous);
        }
        invalid();
    }

    void draw_velocity_panel(CDrawContext* ctx) const {
        const CColor light(242, 228, 196, 255), muted(183, 180, 170, 255), amber(247, 185, 81, 255);
        ctx->setFillColor(CColor(3, 4, 7, 190));
        ctx->drawRect(CRect(0, 68, kEditorWidth, 410), kDrawFilled);
        ctx->setFillColor(CColor(36, 38, 46, 255));
        ctx->drawRect(kVelocityPanel, kDrawFilled);
        draw_text(ctx, CRect(217, 86, 640, 112), "VELOCITY & TUNING", 14.0, light, kLeftText, true);
        draw_button(ctx, kCloseVelocity, "CLOSE", false);

        const auto graph = kVelocityGraph;
        const auto point = [&](double input, double output) {
            return CPoint(graph.left + graph.getWidth() * input, graph.bottom - graph.getHeight() * output);
        };
        ctx->setFillColor(CColor(16, 19, 25, 255));
        ctx->drawRect(graph, kDrawFilled);
        ctx->setFrameColor(CColor(58, 60, 68, 255));
        ctx->setLineWidth(1);
        for (double grid : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            ctx->drawLine(point(grid, 0), point(grid, 1));
            ctx->drawLine(point(0, grid), point(1, grid));
        }
        ctx->drawLine(point(0, 0), point(1, 1));
        const double curve = param_value(MarkIParamId::VelocityCurve);
        ctx->setFrameColor(amber);
        ctx->setLineWidth(2.4);
        CPoint previous = point(0, 0);
        for (int i = 1; i <= 48; ++i) {
            const double input = i / 48.0;
            const auto next = point(input, mark_i_velocity_response(input, curve));
            ctx->drawLine(previous, next);
            previous = next;
        }
        const double midpoint = mark_i_velocity_response(0.5, curve);
        const auto handle = point(0.5, midpoint);
        ctx->setFillColor(amber);
        ctx->drawEllipse(CRect(handle.x - 5, handle.y - 5, handle.x + 5, handle.y + 5), kDrawFilled);
        draw_text(ctx, CRect(260, 115, 600, 134), "Strike strength", 11.0, muted, kLeftText, false);
        draw_text(ctx, CRect(260, 332, 600, 354), "Incoming MIDI velocity", 11.0, muted, kCenterText, false);

        constexpr std::array<const char*, 3> labels{"SOFT TOUCH", "NATURAL", "FIRM TOUCH"};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            draw_button(ctx, kVelocityOptions[i], labels[i],
                        std::abs(curve - static_cast<double>(i) * 0.5) < 0.005);
        }
        char readout[64]{};
        std::snprintf(readout, sizeof(readout), "Midpoint: %.0f%%", midpoint * 100.0);
        draw_text(ctx, CRect(647, 277, 806, 304), readout, 12.0, light, kCenterText, true);
        draw_text(ctx, CRect(647, 306, 806, 324), "Drag the midpoint", 10.5, muted, kCenterText, false);
        draw_text(ctx, CRect(647, 324, 806, 342), "Up/Down · Home · Esc", 10.5, muted, kCenterText, false);
        draw_tuning(ctx);
    }

#if defined(__linux__)
    static inline const CRect kSaveUserButton{12, 385, 110, 406};
    static inline const CRect kLoadUserButton{116, 385, 214, 406};
    static inline const std::array<CRect, 4> kUserSlots{{
        {221, 385, 244, 406}, {248, 385, 271, 406}, {275, 385, 298, 406}, {302, 385, 325, 406}
    }};
    std::size_t user_slot_ = 0;
    std::array<bool, kUserSlots.size()> occupied_slots_ = mark_i_ui::occupied_user_sound_slots();
    const char* user_status_ = "";

    void save_user_sound() {
        mark_i_ui::UserSound sound;
        sound.factory_base = current_preset_index();
        for (const auto& control : kMarkIParamTable) {
            sound.params.set_normalized(control.id, param_value(control.id));
        }
        user_status_ = mark_i_ui::save_user_sound(mark_i_ui::user_sound_path(user_slot_), sound)
            ? "User sound saved" : "Save failed";
        occupied_slots_ = mark_i_ui::occupied_user_sound_slots();
    }

    void load_user_sound() {
        occupied_slots_ = mark_i_ui::occupied_user_sound_slots();
        const auto sound = mark_i_ui::load_user_sound(mark_i_ui::user_sound_path(user_slot_));
        if (!sound) { user_status_ = "No valid user sound"; return; }
        user_status_ = controller_->recall_user_sound(sound->factory_base, sound->params)
            ? "User sound loaded" : "Host refused recall";
    }
#endif

    static inline const CRect kBrowseButton{358, 16, 453, 40};
    static inline const CRect kBrowserPanel{203, 78, 837, 533};
    static inline const CRect kCloseBrowser{749, 86, 825, 112};
    static inline const CRect kFavoritesFilter{644, 86, 741, 112};
    static inline const CRect kStyleButton{493, 86, 638, 112};
    static constexpr CCoord kStyleTop = 116;
    static constexpr CCoord kStyleHeight = 20;
    static constexpr CCoord kFavoriteColumn = 792;
    static constexpr CCoord kBrowserRowsLeft = 217;
    static constexpr CCoord kBrowserRowsRight = 823;
    static constexpr CCoord kBrowserRowsTop = 154;
    static constexpr CCoord kBrowserRowHeight = 18;

    void update_matches() {
        matches_ = mark_i_ui::matching_presets(query_, mark_i_ui::preset_styles()[style_]);
        if (favorites_only_) {
            std::erase_if(matches_, [&](std::size_t index) { return !favorites_[index]; });
        }
        selected_row_ = 0;
        first_row_ = 0;
    }

    void follow_selection() {
        first_row_ = mark_i_ui::browser_first_row(first_row_, selected_row_, matches_.size());
    }

    std::optional<std::size_t> row_at(CCoord y) const {
        if (y < kBrowserRowsTop) { return std::nullopt; }
        const auto row = first_row_ + static_cast<std::size_t>((y - kBrowserRowsTop) / kBrowserRowHeight);
        if (row >= matches_.size() || row >= first_row_ + mark_i_ui::kBrowserVisibleRows) { return std::nullopt; }
        return row;
    }

    void open_browser() {
        browse_open_ = true;
        style_open_ = false;
        style_ = 0;
        favorites_only_ = false;
#if defined(__linux__)
        if (favorites_saved_) { favorites_ = mark_i_ui::load_favorites(mark_i_ui::favorites_path()); }
#endif
        query_.clear();
        update_matches();
        const auto active = std::find(matches_.begin(), matches_.end(), current_preset_index());
        if (active != matches_.end()) { selected_row_ = static_cast<std::size_t>(active - matches_.begin()); }
        follow_selection();
        setWantsFocus(true);
        if (auto* owner = getFrame()) { owner->setFocusView(this); }
        invalid();
    }

    void apply_style(std::size_t style) {
        style_ = style;
        style_open_ = false;
        update_matches();
        invalid();
    }

    void toggle_favorites_filter() {
        favorites_only_ = !favorites_only_;
        update_matches();
        invalid();
    }

    void toggle_favorite(std::size_t row) {
        if (row >= matches_.size()) { return; }
        const SharedPointer<MarkIPanelView> keep_alive{this};
        const auto index = matches_[row];
#if defined(__linux__)
        const auto file = mark_i_ui::favorites_path();
        if (favorites_saved_) { favorites_ = mark_i_ui::load_favorites(file); }
#endif
        favorites_.flip(index);
#if defined(__linux__)
        favorites_saved_ = mark_i_ui::save_favorites(file, favorites_);
#endif
        if (favorites_only_) {
            update_matches();
            if (!matches_.empty()) { selected_row_ = std::min(row, matches_.size() - 1); }
            follow_selection();
        }
        invalid();
    }

    void close_browser() {
        browse_open_ = false;
        setWantsFocus(false);
        if (auto* owner = getFrame(); owner && owner->getFocusView() == this) {
            owner->setFocusView(nullptr);
        }
        invalid();
    }

    void load_row(std::size_t row) {
        if (row >= matches_.size()) { return; }
        const auto index = matches_[row];
        close_browser();
        controller_->select_preset(index);
    }

    void draw_browser(CDrawContext* ctx, std::size_t active) const {
        const CColor title(242, 228, 196, 255);
        const CColor muted(183, 180, 170, 255);
        ctx->setFillColor(CColor(3, 4, 7, 190));
        ctx->drawRect(CRect(0, 68, kEditorWidth, kEditorHeight), kDrawFilled);
        ctx->setFillColor(CColor(36, 38, 46, 255));
        ctx->drawRect(kBrowserPanel, kDrawFilled);
        draw_text(ctx, CRect(217, 86, 555, 112), "FACTORY PRESETS", 14.0, title, kLeftText, true);
        draw_button(ctx, kCloseBrowser, "CLOSE", false);
        draw_button(ctx, kFavoritesFilter, "FAVORITES", favorites_only_);
        draw_button(ctx, kStyleButton, mark_i_ui::style_label(style_), style_open_ || style_ != 0);
        ctx->setFillColor(CColor(18, 20, 26, 255));
        ctx->drawRect(CRect(217, 117, 823, 145), kDrawFilled);
        const auto field = query_.empty() ? "Type a name, style, or sound keyword…" : query_;
        draw_text(ctx, CRect(227, 117, 813, 145), field.c_str(), 13.0, title, kLeftText, false);

        const auto last_row = std::min(matches_.size(), first_row_ + mark_i_ui::kBrowserVisibleRows);
        for (std::size_t row = first_row_; row < last_row; ++row) {
            const auto index = matches_[row];
            const CCoord y = kBrowserRowsTop + static_cast<CCoord>(row - first_row_) * kBrowserRowHeight;
            const auto& preset = kMarkIPresets[index];
            if (row == selected_row_) {
                ctx->setFillColor(CColor(87, 66, 38, 255));
                ctx->drawRect(CRect(kBrowserRowsLeft, y, kBrowserRowsRight, y + kBrowserRowHeight),
                              kDrawFilled);
            }
            if (active == index) {
                draw_text(ctx, CRect(225, y, 242, y + kBrowserRowHeight), "●", 10.0,
                          CColor(246, 192, 87, 255), kLeftText, true);
            }
            draw_text(ctx, CRect(246, y, 611, y + kBrowserRowHeight), preset.name, 12.0, title, kLeftText, true);
            draw_text(ctx, CRect(621, y, kFavoriteColumn, y + kBrowserRowHeight),
                      preset.category, 11.0, muted, kLeftText, false);
            draw_text(ctx, CRect(kFavoriteColumn, y, kBrowserRowsRight, y + kBrowserRowHeight),
                      favorites_[index] ? "★" : "☆", 13.0,
                      favorites_[index] ? CColor(246, 192, 87, 255) : muted, kCenterText, false);
        }
        if (matches_.size() > mark_i_ui::kBrowserVisibleRows) {
            const auto track = kBrowserRowHeight * static_cast<CCoord>(mark_i_ui::kBrowserVisibleRows);
            const auto total = static_cast<CCoord>(matches_.size());
            const auto top = kBrowserRowsTop + track * static_cast<CCoord>(first_row_) / total;
            ctx->setFillColor(CColor(56, 59, 66, 255));
            ctx->drawRect(CRect(819, kBrowserRowsTop, 822, kBrowserRowsTop + track), kDrawFilled);
            ctx->setFillColor(CColor(237, 184, 97, 255));
            ctx->drawRect(CRect(819, top, 822, top + track * static_cast<CCoord>(mark_i_ui::kBrowserVisibleRows) / total),
                          kDrawFilled);
        }
        if (matches_.empty()) {
            draw_text(ctx, CRect(226, 155, 815, 185),
                      favorites_only_ ? "No matching favorites" : "No matching presets",
                      13.0, muted, kLeftText, false);
        }
        if (selected_row_ < matches_.size()) {
            const auto& preset = kMarkIPresets[matches_[selected_row_]];
            ctx->setFillColor(CColor(18, 20, 26, 255));
            ctx->drawRect(CRect(217, 449, 823, 497), kDrawFilled);
            draw_text(ctx, CRect(227, 451, 813, 476), preset.description, 11.0, title, kLeftText, false);
            const auto rig = mark_i_ui::preset_rig_summary(preset.params);
            draw_text(ctx, CRect(227, 473, 813, 495), rig.c_str(), 11.0,
                      CColor(238, 184, 97, 255), kLeftText, false);
        }
        const auto footer = favorites_saved_
            ? std::to_string(matches_.size()) + " of " + std::to_string(kMarkIPresetCount) +
                  "  |  Enter: load  ·  F3: favorite  ·  F4: favorites  ·  F5: style  ·  Esc: close"
            : "Favorites could not be saved. Changes apply to this editor only.";
        draw_text(ctx, CRect(217, 503, 823, 530), footer.c_str(), 11.0, muted, kLeftText, false);
        if (style_open_) {
            const auto count = mark_i_ui::preset_styles().size();
            for (std::size_t i = 0; i < count; ++i) {
                const CCoord y = kStyleTop + static_cast<CCoord>(i) * kStyleHeight;
                draw_button(ctx, CRect(kStyleButton.left, y, kStyleButton.right, y + kStyleHeight),
                            mark_i_ui::style_label(i), i == style_cursor_);
            }
        }
    }

    struct KnobSpec {
        MarkIParamId param;
        const char* label;
        CPoint center;
        CRect hit_rect;
    };

    void layout_controls() {
        prev_preset_rect_ = CRect(476, 19, 506, 49);
        next_preset_rect_ = CRect(864, 19, 894, 49);

        auto add_knob = [&](MarkIParamId p, const char* lbl, CCoord cx, CCoord cy) {
            knobs_.push_back({p, lbl, CPoint(cx, cy), CRect(cx - 32, cy - 32, cx + 32, cy + 42)});
        };

        // Voicing & Mechanics (6 knobs)
        add_knob(MarkIParamId::Volume,      "VOLUME", 62,  156);
        add_knob(MarkIParamId::Bark,        "BARK",   142, 156);
        add_knob(MarkIParamId::Bell,        "BELL",   222, 156);
        add_knob(MarkIParamId::Hardness,    "HAMMER", 302, 156);
        add_knob(MarkIParamId::DamperNoise, "MECH",   382, 156);
        add_knob(MarkIParamId::Decay,       "DECAY",  462, 156);

        // Preamp & Cabinet (3 knobs + 3-way switch)
        add_knob(MarkIParamId::Bass,   "BASS",   574, 156);
        add_knob(MarkIParamId::Treble, "TREBLE", 654, 156);
        add_knob(MarkIParamId::Drive,  "DRIVE",  734, 156);
        cab_rects_[0] = CRect(800, 128, 862, 166);
        cab_rects_[1] = CRect(868, 128, 946, 166);
        cab_rects_[2] = CRect(952, 128, 1010, 166);

        // Suitcase Vibrato (toggle + 3 knobs)
        vib_toggle_rect_ = CRect(30, 294, 104, 332);
        add_knob(MarkIParamId::VibratoDepth,  "DEPTH",  156, 312);
        add_knob(MarkIParamId::VibratoSpeed,  "SPEED",  236, 312);
        add_knob(MarkIParamId::VibratoStereo, "STEREO", 316, 312);

        // Studio FX Rack (7 knobs)
        add_knob(MarkIParamId::ChorusMix,      "CHORUS",  426, 312);
        add_knob(MarkIParamId::ChorusRate,     "CH.RATE", 510, 312);
        add_knob(MarkIParamId::PhaserMix,      "PHASER",  594, 312);
        add_knob(MarkIParamId::PhaserRate,     "PH.RATE", 678, 312);
        add_knob(MarkIParamId::PhaserFeedback, "PH.FBK",  762, 312);
        add_knob(MarkIParamId::ReverbMix,      "REVERB",  860, 312);
        add_knob(MarkIParamId::ReverbDecay,    "RV.TIME", 950, 312);

        keyboard_rect_ = CRect(12, 412, kEditorWidth - 12, kEditorHeight - 10);
    }

    [[nodiscard]] double param_value(MarkIParamId id) const {
        if (controller_ == nullptr) { return kMarkIPresets[0].params.get_normalized(id); }
        return controller_->getParamNormalized(static_cast<Steinberg::Vst::ParamID>(id));
    }

    [[nodiscard]] std::size_t current_preset_index() const {
        if (controller_ == nullptr) { return 0; }
        const double v = controller_->getParamNormalized(kParamPreset);
        return std::min(static_cast<std::size_t>(std::lround(v * static_cast<double>(kMarkIPresetCount - 1))),
                        kMarkIPresetCount - 1);
    }

    void reset_knob(MarkIParamId id) {
        set_param_via_controller(id, kMarkIPresets[current_preset_index()].params.get_normalized(id));
    }

    void set_param_via_controller(MarkIParamId id, double target) {
        set_param_id_via_controller(static_cast<Steinberg::Vst::ParamID>(id), target);
    }

    void set_param_id_via_controller(Steinberg::Vst::ParamID parameter, double target) {
        const SharedPointer<MarkIPanelView> keep_alive{this};
        const Steinberg::IPtr<MarkIController> owner{controller_};
        const double previous = owner->getParamNormalized(parameter);
        if (previous == target || owner->beginEdit(parameter) != Steinberg::kResultOk) { return; }
        if (owner->setParamNormalized(parameter, target) == Steinberg::kResultOk &&
            owner->performEdit(parameter, target) != Steinberg::kResultOk &&
            owner->getParamNormalized(parameter) == target) {
            (void)owner->setParamNormalized(parameter, previous);
        }
        (void)owner->endEdit(parameter);
        invalid();
    }

    void draw_text(CDrawContext* ctx, const CRect& r, const char* text, CCoord size,
                   CColor color, CHoriTxtAlign align, bool bold) const {
        SharedPointer<CFontDesc> font = makeOwned<CFontDesc>("Sans", size, bold ? kBoldFace : kNormalFace);
        ctx->setFont(font);
        ctx->setFontColor(color);
        ctx->drawString(text, r, align, true);
    }

    void draw_section(CDrawContext* ctx, const CRect& r, const char* title) const {
        ctx->setFillColor(CColor(28, 30, 36, 255));
        ctx->drawRect(r, kDrawFilled);
        ctx->setFrameColor(CColor(68, 64, 58, 255));
        ctx->setLineWidth(1.0);
        ctx->drawRect(r, kDrawStroked);
        draw_text(ctx, CRect(r.left + 12, r.top + 6, r.right - 12, r.top + 24), title, 10.5,
                  CColor(204, 174, 114, 255), kLeftText, true);
    }

    void draw_button(CDrawContext* ctx, const CRect& r, const char* label, bool active) const {
        ctx->setFillColor(active ? CColor(204, 142, 48, 255) : CColor(44, 46, 54, 255));
        ctx->drawRect(r, kDrawFilled);
        ctx->setFrameColor(active ? CColor(250, 212, 134, 255) : CColor(96, 94, 88, 255));
        ctx->setLineWidth(1.0);
        ctx->drawRect(r, kDrawStroked);
        draw_text(ctx, r, label, 10.5,
                  active ? CColor(18, 16, 14, 255) : CColor(220, 216, 206, 255),
                  kCenterText, true);
    }

    void draw_knob(CDrawContext* ctx, const KnobSpec& k) const {
        const double v = param_value(k.param);
        const CCoord radius = 23.0;
        const CRect circle(k.center.x - radius, k.center.y - radius,
                           k.center.x + radius, k.center.y + radius);

        // Outer skirted bezel
        ctx->setFillColor(CColor(16, 17, 20, 255));
        ctx->drawEllipse(circle, kDrawFilled);
        const bool focused = focused_knob_ >= 0 &&
            &k == &knobs_[static_cast<std::size_t>(focused_knob_)];
        ctx->setFrameColor(focused ? CColor(248, 186, 72, 255) : CColor(124, 118, 106, 255));
        ctx->setLineWidth(1.5);
        ctx->drawEllipse(circle, kDrawStroked);

        // Value ring: dim full-range track, amber span from zero (or the
        // centre detent for cut/boost controls) to the current value.
        const auto stroke_arc = [&](double from, double to, CColor color) {
            const SharedPointer<CGraphicsPath> path = owned(ctx->createGraphicsPath());
            if (!path) { return; }
            const int segments = std::max(2, static_cast<int>(std::ceil((to - from) * 36.0)));
            for (int i = 0; i <= segments; ++i) {
                const double angle = mark_i_ui::knob_angle(from + (to - from) * i / segments);
                const CPoint point(k.center.x + std::cos(angle) * 19.5, k.center.y + std::sin(angle) * 19.5);
                if (i == 0) { path->beginSubpath(point); } else { path->addLine(point); }
            }
            ctx->setFrameColor(color);
            ctx->setLineWidth(3.0);
            ctx->setLineStyle(CLineStyle(CLineStyle::kLineCapRound, CLineStyle::kLineJoinRound));
            ctx->drawGraphicsPath(path, CDrawContext::kPathStroked);
            ctx->setLineStyle(kLineSolid);
        };
        stroke_arc(0.0, 1.0, CColor(44, 44, 50, 255));
        const auto [arc_from, arc_to] = mark_i_ui::knob_value_arc(k.param, v);
        if (arc_to - arc_from > 1e-3) { stroke_arc(arc_from, arc_to, CColor(248, 186, 72, 255)); }

        // Silver cap
        const CRect cap(k.center.x - 15.0, k.center.y - 15.0,
                        k.center.x + 15.0, k.center.y + 15.0);
        ctx->setFillColor(CColor(56, 58, 64, 255));
        ctx->drawEllipse(cap, kDrawFilled);

        // Pointer on the cap
        const double angle_rad = mark_i_ui::knob_angle(v);
        const CPoint p0(k.center.x + std::cos(angle_rad) * 4.0,
                        k.center.y + std::sin(angle_rad) * 4.0);
        const CPoint p1(k.center.x + std::cos(angle_rad) * 13.0,
                        k.center.y + std::sin(angle_rad) * 13.0);
        ctx->setFrameColor(CColor(248, 186, 72, 255));
        ctx->setLineWidth(2.4);
        ctx->drawLine(p0, p1);

        // Label & numeric readout
        draw_text(ctx, CRect(k.center.x - 36, k.center.y + 26, k.center.x + 36, k.center.y + 42),
                  k.label, 9.5, CColor(218, 212, 198, 255), kCenterText, true);

        char val_buf[24]{};
        mark_i_continuous_text(val_buf, sizeof(val_buf), k.param, v);
        draw_text(ctx, CRect(k.center.x - 34, k.center.y - 40, k.center.x + 34, k.center.y - 25),
                  val_buf, 9.0, CColor(170, 162, 146, 255), kCenterText, false);
    }

    void draw_keyboard(CDrawContext* ctx) const {
        // 73 keys from E1 (28) to E7 (100) contain exactly 43 white keys
        const CCoord kw = keyboard_rect_.getWidth() / static_cast<CCoord>(kMarkIWhiteKeys);
        const CCoord kh = keyboard_rect_.getHeight();

        // Draw white keys
        int w_idx = 0;
        for (int midi = kMarkIMinMidi; midi <= kMarkIMaxMidi; ++midi) {
            if (mark_i_black_key(midi)) { continue; }
            const CCoord x0 = keyboard_rect_.left + static_cast<CCoord>(w_idx) * kw;
            const CRect kr(x0, keyboard_rect_.top, x0 + kw - 1.0, keyboard_rect_.bottom);
            const bool active = (midi == audition_drag_.note());
            ctx->setFillColor(active ? CColor(246, 192, 92, 255) : CColor(244, 240, 228, 255));
            ctx->drawRect(kr, kDrawFilled);
            ctx->setFrameColor(CColor(50, 48, 44, 255));
            ctx->setLineWidth(1.0);
            ctx->drawRect(kr, kDrawStroked);
            ++w_idx;
        }

        // Draw black keys
        w_idx = 0;
        const CCoord bw = kw * kMarkIBlackKeyWidth;
        const CCoord bh = kh * kMarkIBlackKeyHeight;
        for (int midi = kMarkIMinMidi; midi <= kMarkIMaxMidi; ++midi) {
            if (!mark_i_black_key(midi)) {
                ++w_idx;
                continue;
            }
            const CCoord cx = keyboard_rect_.left + static_cast<CCoord>(w_idx) * kw;
            const CRect kr(cx - bw * 0.5, keyboard_rect_.top, cx + bw * 0.5, keyboard_rect_.top + bh);
            const bool active = (midi == audition_drag_.note());
            ctx->setFillColor(active ? CColor(222, 148, 48, 255) : CColor(26, 26, 30, 255));
            ctx->drawRect(kr, kDrawFilled);
            ctx->setFrameColor(CColor(12, 12, 14, 255));
            ctx->drawRect(kr, kDrawStroked);
        }
    }

    [[nodiscard]] int hit_test_keyboard(const CPoint& p) const {
        return mark_i_key_at((p.x - keyboard_rect_.left) / keyboard_rect_.getWidth(),
                             (p.y - keyboard_rect_.top) / keyboard_rect_.getHeight());
    }

    MarkIController* controller_ = nullptr;
    std::vector<KnobSpec> knobs_{};
    CRect prev_preset_rect_{};
    CRect next_preset_rect_{};
    std::array<CRect, 3> cab_rects_{};
    CRect vib_toggle_rect_{};
    CRect keyboard_rect_{};
    int dragging_knob_ = -1;
    int focused_knob_ = -1;
    mark_i_ui::KnobDrag knob_drag_;
    rhodes::AuditionDrag audition_drag_;
    bool browse_open_ = false;
    bool style_open_ = false;
    std::size_t style_ = 0, style_cursor_ = 0;
    bool favorites_only_ = false;
    bool favorites_saved_ = true;
    mark_i_ui::Favorites favorites_{};
    bool velocity_open_ = false;
    bool dragging_velocity_ = false;
    std::string query_;
    std::vector<std::size_t> matches_;
    std::size_t selected_row_ = 0;
    std::size_t first_row_ = 0;
};

class MarkIEditor final : public VST3Editor, public VST3EditorDelegate {
public:
    explicit MarkIEditor(MarkIController* owner)
        : VST3Editor(owner, "RhodesMarkIPanel", "rhodes-mark-i.uidesc"),
          mark_i_controller_(owner) {
        setDelegate(this);
        enableShowEditButton(false);
        enableTooltips(false);
    }

    ~MarkIEditor() override {
        close();
        setDelegate(nullptr);
    }

    Steinberg::tresult PLUGIN_API attached(void* parent, Steinberg::FIDString type) override {
        if (getFrame() != nullptr) { return Steinberg::kResultFalse; }
        const auto result = VST3Editor::attached(parent, type);
        if (result == Steinberg::kResultOk && getFrame() == nullptr) {
            (void)Steinberg::Vst::EditorView::removed();
            return Steinberg::kResultFalse;
        }
        return result;
    }

    Steinberg::tresult PLUGIN_API checkSizeConstraint(Steinberg::ViewRect* size) override {
        return constrain_size(size, getContentScaleFactor());
    }

    Steinberg::tresult PLUGIN_API onSize(Steinberg::ViewRect* size) override {
        if (size == nullptr) { return Steinberg::kInvalidArgument; }
        if (resizing_) { return Steinberg::kResultFalse; }
        auto constrained = *size;
        const auto result = checkSizeConstraint(&constrained);
        if (result != Steinberg::kResultOk) { return result; }
        if (constrained.right != size->right || constrained.bottom != size->bottom ||
            (sizeRequest && (std::floor(sizeRequest->x) != size->getWidth() ||
                             std::floor(sizeRequest->y) != size->getHeight()))) {
            return Steinberg::kResultFalse;
        }

        const auto old_zoom = zoomFactor;
        zoomFactor = size->getWidth() / (kEditorWidth * getContentScaleFactor());
        if (getFrame() != nullptr && getFrame()->hasChildren()) {
            resizing_ = true;
            const bool changed = getFrame()->setZoom(getAbsScaleFactor());
            resizing_ = false;
            if (!changed) {
                zoomFactor = old_zoom;
                return Steinberg::kResultFalse;
            }
        }
        return VST3Editor::onSize(size);
    }

    CView* createCustomView(UTF8StringPtr name, const UIAttributes&, const IUIDescription*,
                            VST3Editor*) override {
        if (name == nullptr || std::strcmp(name, "RhodesMarkIView") != 0) { return nullptr; }
        panel_ = new MarkIPanelView(CRect(0, 0, kEditorWidth, kEditorHeight), mark_i_controller_);
        return panel_;
    }

protected:
    bool beforeSizeChange(const CRect& next, const CRect& previous) override {
        // onSize reflects the host's decision. Do not request the same resize
        // back from the host while applying its native frame zoom.
        return resizing_ || VST3Editor::beforeSizeChange(next, previous);
    }

    bool PLUGIN_API open(void* parent, const PlatformType& platform) override {
        if (getFrame() != nullptr) { return false; }
        const bool opened = VST3Editor::open(parent, platform);
        if (!opened || getFrame() == nullptr || getFrame()->getPlatformFrame() == nullptr ||
            panel_ == nullptr) {
            close();
            return false;
        }
        return true;
    }

    void PLUGIN_API close() override {
        if (getFrame() == nullptr || closing_) { return; }
        closing_ = true;
        if (auto* panel = std::exchange(panel_, nullptr)) {
            const SharedPointer<MarkIPanelView> keep_alive{panel};
            (void)panel->onMouseCancel();
            panel->release_audition_sustain();
        }
        VST3Editor::close();
        closing_ = false;
    }

    void onViewRemoved(CFrame* owner, CView* view) override {
        if (view == panel_) { panel_ = nullptr; }
        VST3Editor::onViewRemoved(owner, view);
    }

private:
    static Steinberg::tresult constrain_size(Steinberg::ViewRect* size, double scale) {
        if (size == nullptr || !std::isfinite(scale) || scale <= 0.0) {
            return Steinberg::kInvalidArgument;
        }
        // 1040:560 reduces to 13:7. Quantize to integral native pixels.
        constexpr std::int64_t unit_width = 13, unit_height = 7;
        constexpr auto max_coordinate = std::numeric_limits<Steinberg::int32>::max();
        const double least = std::ceil(60.0 * scale);
        const double most = std::floor(120.0 * scale);
        if (least < 1 || most < least || most > max_coordinate / unit_width) {
            return Steinberg::kInvalidArgument;
        }
        const double requested = static_cast<double>(static_cast<std::int64_t>(size->right) - size->left);
        const auto units = static_cast<std::int64_t>(
            std::clamp(std::round(requested / unit_width), least, most));
        const auto right = static_cast<std::int64_t>(size->left) + unit_width * units;
        const auto bottom = static_cast<std::int64_t>(size->top) + unit_height * units;
        if (right > max_coordinate || bottom > max_coordinate) { return Steinberg::kInvalidArgument; }
        size->right = static_cast<Steinberg::int32>(right);
        size->bottom = static_cast<Steinberg::int32>(bottom);
        return Steinberg::kResultOk;
    }

    MarkIController* mark_i_controller_ = nullptr;
    MarkIPanelView* panel_ = nullptr;
    bool closing_ = false;
    bool resizing_ = false;
};

} // namespace

Steinberg::IPlugView* create_mark_i_editor(MarkIController* controller) {
    return new MarkIEditor(controller);
}

} // namespace rhodes::mark_i_vst3
