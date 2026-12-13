#include "rhodes/mark_i_control_text.hpp"
#include "rhodes/mark_i_engine.hpp"
#include "rhodes/mark_i_presets.hpp"
#include "audition_keys.hpp"
#include "note_sources.hpp"
#include "output_meter.hpp"
#include "rhodes/audition_drag.hpp"
#include "rhodes/mark_i_keybed.hpp"
#include "rhodes/mark_i_knob_drag.hpp"
#include "rhodes/mark_i_effect_switch.hpp"
#include "sustain_sources.hpp"
#include "rhodes/mark_i_preset_search.hpp"
#include "wav_writer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <numbers>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(__linux__) && defined(RHODES_STANDALONE_ALSA)
#include <alsa/asoundlib.h>
#endif

#if defined(__linux__) && defined(RHODES_STANDALONE_X11)
#include "panel_view.hpp"
#include "rhodes/mark_i_favorites.hpp"
#include "rhodes/mark_i_user_sound.hpp"
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#endif

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#endif

#if defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#endif

namespace {

using namespace rhodes;

// Expressive neo-soul / jazz Fender Rhodes demonstration sequence (10.5 seconds)
struct DemoEvent {
    double time_sec;
    int type; // 0 = note_on, 1 = note_off, 2 = sustain
    int note;
    double value;
};

std::vector<DemoEvent> build_demo_sequence() {
    std::vector<DemoEvent> ev;
    auto add_chord = [&](double t0, double dur, std::initializer_list<int> notes, double vel, double strum = 0.025) {
        double dt = 0.0;
        for (int n : notes) {
            ev.push_back({t0 + dt, 0, n, vel});
            ev.push_back({t0 + dur, 1, n, 0.0});
            dt += strum;
        }
    };
    // Bar 1: Soft warm Ebmaj9 -> gentle bell bloom
    ev.push_back({0.0, 2, 0, 1.0});
    add_chord(0.05, 1.9, {39, 51, 55, 58, 62, 65}, 0.42, 0.035);
    // Bar 2: Cmin9 with expressive forte bark accent
    ev.push_back({2.10, 2, 0, 0.0});
    ev.push_back({2.18, 2, 0, 1.0});
    add_chord(2.20, 1.8, {36, 48, 55, 58, 62, 63}, 0.88, 0.018);
    // Melodic tine bell motif
    ev.push_back({3.10, 0, 74, 0.72}); ev.push_back({3.45, 1, 74, 0.0});
    ev.push_back({3.50, 0, 72, 0.68}); ev.push_back({3.85, 1, 72, 0.0});
    ev.push_back({3.90, 0, 70, 0.82}); ev.push_back({4.25, 1, 70, 0.0});
    // Bar 3: Fm11 lush neo-soul voicing
    ev.push_back({4.35, 2, 0, 0.0});
    ev.push_back({4.42, 2, 0, 1.0});
    add_chord(4.45, 1.9, {41, 53, 56, 60, 63, 67}, 0.66, 0.028);
    // Bar 4: Bb13b9 forte bark -> resolving to Ebmaj9
    ev.push_back({6.45, 2, 0, 0.0});
    ev.push_back({6.52, 2, 0, 1.0});
    add_chord(6.55, 1.3, {34, 46, 56, 62, 64, 67}, 0.94, 0.015);
    ev.push_back({7.95, 2, 0, 0.0});
    ev.push_back({8.02, 2, 0, 1.0});
    add_chord(8.05, 2.2, {39, 51, 55, 58, 62, 65, 74}, 0.54, 0.032);
    ev.push_back({10.30, 2, 0, 0.0});

    std::sort(ev.begin(), ev.end(), [](const DemoEvent& a, const DemoEvent& b) {
        return a.time_sec < b.time_sec;
    });
    return ev;
}

bool render_demo_wav(const std::string& out_path, std::size_t preset_index) {
    constexpr std::uint32_t kSr = 48000;
    constexpr double kDurationSec = 11.0;
    const std::size_t total_frames = static_cast<std::size_t>(kDurationSec * kSr);

    MarkIEngine eng;
    if (!eng.prepare(static_cast<double>(kSr))) { return false; }
    eng.set_params(kMarkIPresets[std::min(preset_index, kMarkIPresetCount - 1)].params);

    const auto events = build_demo_sequence();
    std::size_t ev_idx = 0;

    std::vector<float> left(total_frames);
    std::vector<float> right(total_frames);

    for (std::size_t i = 0; i < total_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSr);
        while (ev_idx < events.size() && events[ev_idx].time_sec <= t) {
            const auto& e = events[ev_idx++];
            if (e.type == 0) { eng.note_on(e.note, e.value); }
            else if (e.type == 1) { eng.note_off(e.note); }
            else if (e.type == 2) { eng.set_sustain(e.value); }
        }
        const auto frame = eng.process_sample();
        left[i] = static_cast<float>(frame.left);
        right[i] = static_cast<float>(frame.right);
    }

    return rhodes::standalone::write_stereo_wav_16bit(out_path, left, right, kSr);
}

int run_headless_self_test() {
    MarkIEngine eng;
    if (!eng.prepare(48000.0)) {
        std::cerr << "Failed to prepare MarkIEngine\n";
        return 1;
    }
    for (std::size_t p = 0; p < kMarkIPresetCount; ++p) {
        eng.reset();
        eng.set_params(kMarkIPresets[p].params);
        eng.note_on(48, 0.78);
        eng.note_on(55, 0.72);
        eng.note_on(62, 0.80);
        double peak = 0.0;
        for (int i = 0; i < 2048; ++i) {
            const auto f = eng.process_sample();
            if (!std::isfinite(f.left) || !std::isfinite(f.right)) {
                std::cerr << "Non-finite output in preset " << p << "\n";
                return 1;
            }
            peak = std::max(peak, std::max(std::abs(f.left), std::abs(f.right)));
        }
        if (peak < 0.01 || peak > 1.0) {
            std::cerr << "Unexpected peak " << peak << " in preset " << p << "\n";
            return 1;
        }
    }
    std::cout << "Rhodes Mark I Standalone headless self-test PASSED ("
              << kMarkIPresetCount << " presets verified).\n";
    return 0;
}

// Thread-safe shared runtime state between GUI / MIDI / Audio threads
struct StandaloneHost {
    MarkIEngine engine{};
    rhodes::standalone::SustainSources sustain{};
    rhodes::standalone::NoteSources notes{};
    std::mutex mutex{};
    std::atomic<bool> running{true};
    std::atomic<float> peak_l{0.0F};
    std::atomic<float> peak_r{0.0F};
    std::size_t preset_index = 0;
    bool user_sound_active = false;
    std::array<double, kMarkIEffectMixControls.size()> remembered_effect_mix{};
    int octave_shift = 0;
    bool demo_playing = false;
    double demo_time = 0.0;
    std::size_t demo_ev_idx = 0;
    std::vector<DemoEvent> demo_events = build_demo_sequence();

    StandaloneHost() {
        (void)engine.prepare(48000.0);
        engine.set_params(kMarkIPresets[0].params);
    }

    void select_preset(std::size_t idx) {
        std::lock_guard<std::mutex> lock(mutex);
        preset_index = idx % kMarkIPresetCount;
        user_sound_active = false;
        remembered_effect_mix.fill(0.0);
        engine.set_params(kMarkIPresets[preset_index].params);
    }

    void toggle_effect(std::size_t index) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto id = kMarkIEffectMixControls[index];
        const auto current = engine.params().get_normalized(id);
        auto& remembered = remembered_effect_mix[index];
        const auto preset_mix = kMarkIPresets[preset_index].params.get_normalized(id);
        const auto next = mark_i_toggle_effect_mix(index, current, remembered, preset_mix);
        if (mark_i_effect_active(current)) { remembered = current; }
        engine.set_param(id, next);
    }

    // Called with the host mutex held, like other live engine changes.
    void update_sustain() { engine.set_sustain(sustain.amount()); }

    // Also used when the sequence ends naturally. The host mutex is held.
    void stop_demo_locked() {
        demo_playing = false;
        notes.release(engine, standalone::NoteSources::demo);
        sustain.demo = 0.0;
        update_sustain();
    }

    void toggle_demo() {
        std::lock_guard<std::mutex> lock(mutex);
        if (demo_playing) {
            stop_demo_locked();
        } else {
            demo_time = 0.0;
            demo_ev_idx = 0;
            demo_playing = true;
        }
    }

    void render_block(float* out_l, float* out_r, std::size_t frames, double sr) {
        std::lock_guard<std::mutex> lock(mutex);
        float pl = 0.0F;
        float pr = 0.0F;
        const double dt = 1.0 / sr;
        for (std::size_t i = 0; i < frames; ++i) {
            if (demo_playing) {
                while (demo_ev_idx < demo_events.size() &&
                       demo_events[demo_ev_idx].time_sec <= demo_time) {
                    const auto& e = demo_events[demo_ev_idx++];
                    if (e.type == 0 || e.type == 1) {
                        notes.update(engine, standalone::NoteSources::demo, e.note,
                                     e.type == 0 ? e.value : 0.0);
                    }
                    else if (e.type == 2) {
                        sustain.demo = e.value;
                        update_sustain();
                    }
                }
                demo_time += dt;
                if (demo_ev_idx >= demo_events.size() && demo_time > 11.2) {
                    stop_demo_locked();
                }
            }
            const auto f = engine.process_sample();
            out_l[i] = static_cast<float>(f.left);
            out_r[i] = static_cast<float>(f.right);
            pl = std::max(pl, std::abs(out_l[i]));
            pr = std::max(pr, std::abs(out_r[i]));
        }
        const double duration = static_cast<double>(frames) * dt;
        peak_l.store(standalone::follow_peak(peak_l.load(std::memory_order_relaxed), pl, duration),
                     std::memory_order_relaxed);
        peak_r.store(standalone::follow_peak(peak_r.load(std::memory_order_relaxed), pr, duration),
                     std::memory_order_relaxed);
    }
};

#if defined(__linux__) && defined(RHODES_STANDALONE_ALSA)
void linux_audio_thread(StandaloneHost* host) {
    constexpr unsigned int kSr = 48000;
    constexpr snd_pcm_uframes_t kPeriod = 256;
    snd_pcm_t* pcm = nullptr;
    bool has_hw = (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) >= 0);
    if (has_hw) {
        if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                               2, kSr, 1, 20000) < 0) {
            snd_pcm_close(pcm);
            pcm = nullptr;
            has_hw = false;
        }
    }

    std::array<float, kPeriod> buf_l{};
    std::array<float, kPeriod> buf_r{};
    std::array<std::int16_t, kPeriod * 2> interleaved{};

    while (host->running.load(std::memory_order_relaxed)) {
        host->render_block(buf_l.data(), buf_r.data(), kPeriod, static_cast<double>(kSr));
        if (has_hw && pcm != nullptr) {
            for (std::size_t i = 0; i < kPeriod; ++i) {
                interleaved[i * 2] = static_cast<std::int16_t>(
                    std::lround(std::clamp(buf_l[i], -1.0F, 1.0F) * 32767.0F));
                interleaved[i * 2 + 1] = static_cast<std::int16_t>(
                    std::lround(std::clamp(buf_r[i], -1.0F, 1.0F) * 32767.0F));
            }
            const snd_pcm_sframes_t written = snd_pcm_writei(pcm, interleaved.data(), kPeriod);
            if (written < 0) {
                snd_pcm_recover(pcm, static_cast<int>(written), 1);
            }
        } else {
            std::this_thread::sleep_for(std::chrono::microseconds(5333));
        }
    }

    if (pcm != nullptr) {
        snd_pcm_drain(pcm);
        snd_pcm_close(pcm);
    }
}

void linux_midi_thread(StandaloneHost* host) {
    snd_seq_t* seq = nullptr;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) {
        return;
    }
    snd_seq_set_client_name(seq, "Rhodes Mark I Standalone");
    const int port = snd_seq_create_simple_port(
        seq, "MIDI In",
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (port < 0) {
        snd_seq_close(seq);
        return;
    }

    while (host->running.load(std::memory_order_relaxed)) {
        snd_seq_event_t* ev = nullptr;
        while (snd_seq_event_input(seq, &ev) >= 0 && ev != nullptr) {
            std::lock_guard<std::mutex> lock(host->mutex);
            if (ev->type == SND_SEQ_EVENT_NOTEON) {
                if (ev->data.note.channel < 16) {
                    host->notes.update(host->engine, ev->data.note.channel, ev->data.note.note,
                                       static_cast<double>(ev->data.note.velocity) / 127.0);
                }
            } else if (ev->type == SND_SEQ_EVENT_NOTEOFF) {
                if (ev->data.note.channel < 16) {
                    host->notes.update(host->engine, ev->data.note.channel, ev->data.note.note, 0.0);
                }
            } else if (ev->type == SND_SEQ_EVENT_CONTROLLER) {
                const double val = static_cast<double>(ev->data.control.value) / 127.0;
                if (ev->data.control.param == 64) {
                    host->sustain.set_midi(ev->data.control.channel, val);
                    host->update_sustain();
                }
                else if (ev->data.control.param == 1) { host->engine.set_mod_wheel(val); }
                else if (ev->data.control.param == 11) { host->engine.set_expression(val); }
                else if (ev->data.control.param == 123 && ev->data.control.channel < 16) {
                    host->notes.release(host->engine, ev->data.control.channel);
                }
            } else if (ev->type == SND_SEQ_EVENT_PITCHBEND) {
                host->engine.set_pitch_bend(static_cast<double>(ev->data.control.value) / 8192.0);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    snd_seq_close(seq);
}
#endif

#if defined(__linux__) && defined(RHODES_STANDALONE_X11)
struct Rect {
    double x, y, w, h;
    [[nodiscard]] bool contains(double px, double py) const noexcept {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

int keysym_to_semitone(KeySym ks) noexcept {
    switch (ks) {
        case XK_z: return 0;  case XK_s: return 1;  case XK_x: return 2;  case XK_d: return 3;
        case XK_c: return 4;  case XK_v: return 5;  case XK_g: return 6;  case XK_b: return 7;
        case XK_h: return 8;  case XK_n: return 9;  case XK_j: return 10; case XK_m: return 11;
        case XK_q: return 12; case XK_2: return 13; case XK_w: return 14; case XK_3: return 15;
        case XK_e: return 16; case XK_r: return 17; case XK_5: return 18; case XK_t: return 19;
        case XK_6: return 20; case XK_y: return 21; case XK_7: return 22; case XK_u: return 23;
        case XK_i: return 24;
        default: return -1;
    }
}

int run_linux_x11_gui(StandaloneHost& host, bool smoke_test_exit) {
    Display* dpy = XOpenDisplay(nullptr);
    if (dpy == nullptr) {
        std::cerr << "No X11 display available. Use --render-demo or --headless-test.\n";
        return 1;
    }

    constexpr int kW = standalone::panel_width;
    constexpr int kH = standalone::panel_height;
    int window_width = kW;
    int window_height = kH;
    auto panel_view = standalone::PanelView::fit(window_width, window_height);
    const int screen = DefaultScreen(dpy);
    Window win = XCreateSimpleWindow(
        dpy, RootWindow(dpy, screen), 40, 40, kW, kH, 0,
        BlackPixel(dpy, screen), BlackPixel(dpy, screen));
    XStoreName(dpy, win, "Fender Rhodes Mark I — Standalone 73");
    XSelectInput(dpy, win,
        ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
        KeyPressMask | KeyReleaseMask | StructureNotifyMask | FocusChangeMask);

    Atom wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);
    XSizeHints size_hints{};
    size_hints.flags = PMinSize;
    size_hints.min_width = 780;
    size_hints.min_height = 420;
    XSetWMNormalHints(dpy, win, &size_hints);
    XMapWindow(dpy, win);

    cairo_surface_t* surface = cairo_xlib_surface_create(
        dpy, win, DefaultVisual(dpy, screen), kW, kH);
    cairo_t* cr = cairo_create(surface);

    struct Knob { MarkIParamId param; const char* label; double cx, cy; Rect hit; };
    std::vector<Knob> knobs;
    auto add_knob = [&](MarkIParamId p, const char* lbl, double cx, double cy) {
        knobs.push_back({p, lbl, cx, cy, {cx - 30, cy - 30, 60, 72}});
    };
    add_knob(MarkIParamId::Volume,      "VOLUME", 62,  156);
    add_knob(MarkIParamId::Bark,        "BARK",   142, 156);
    add_knob(MarkIParamId::Bell,        "BELL",   222, 156);
    add_knob(MarkIParamId::Hardness,    "HAMMER", 302, 156);
    add_knob(MarkIParamId::DamperNoise, "MECH",   382, 156);
    add_knob(MarkIParamId::Decay,       "DECAY",  462, 156);
    add_knob(MarkIParamId::Bass,        "BASS",   574, 156);
    add_knob(MarkIParamId::Treble,      "TREBLE", 654, 156);
    add_knob(MarkIParamId::Drive,       "DRIVE",  734, 156);
    add_knob(MarkIParamId::VibratoDepth,  "DEPTH",  156, 312);
    add_knob(MarkIParamId::VibratoSpeed,  "SPEED",  236, 312);
    add_knob(MarkIParamId::VibratoStereo, "STEREO", 316, 312);
    add_knob(MarkIParamId::ChorusMix,      "CHORUS",  426, 312);
    add_knob(MarkIParamId::ChorusRate,     "CH.RATE", 510, 312);
    add_knob(MarkIParamId::PhaserMix,      "PHASER",  594, 312);
    add_knob(MarkIParamId::PhaserRate,     "PH.RATE", 678, 312);
    add_knob(MarkIParamId::PhaserFeedback, "PH.FBK",  762, 312);
    add_knob(MarkIParamId::ReverbMix,      "REVERB",  860, 312);
    add_knob(MarkIParamId::ReverbDecay,    "RV.TIME", 950, 312);

    const Rect prev_btn{456, 18, 30, 32};
    const Rect next_btn{790, 18, 30, 32};
    const Rect demo_btn{832, 18, 92, 32};
    const Rect browse_btn{930, 18, 94, 32};
    const Rect touch_btn{358, 18, 82, 32};
    const Rect touch_panel{203, 78, 634, 322};
    const Rect close_touch{749, 86, 76, 26};
    const Rect touch_graph{235, 143, 570, 180};
    const std::array<Rect, 3> touch_choices{{{235, 344, 180, 36}, {430, 344, 180, 36},
                                              {625, 344, 180, 36}}};
    bool touch_open = false;
    bool touch_drag = false;
    const auto set_touch = [&](double curve) {
        std::lock_guard<std::mutex> lock(host.mutex);
        host.engine.set_param(MarkIParamId::VelocityCurve, curve);
    };
    const auto set_touch_from_y = [&](double y) {
        set_touch(mark_i_velocity_curve_from_midpoint((touch_graph.y + touch_graph.h - y) /
                                                     touch_graph.h));
    };
    const Rect sustain_button{16, 387, 84, 19};
    const Rect save_user_button{106, 387, 90, 19};
    const Rect load_user_button{201, 387, 90, 19};
    const std::array<Rect, 4> user_slots{{{300, 387, 23, 19}, {327, 387, 23, 19},
                                          {354, 387, 23, 19}, {381, 387, 23, 19}}};
    std::size_t user_slot = 0;
    auto occupied_slots = mark_i_ui::occupied_user_sound_slots();
    const auto select_user_slot = [&](double x, double y) {
        for (std::size_t i = 0; i < user_slots.size(); ++i) {
            if (user_slots[i].contains(x, y)) {
                user_slot = i;
                occupied_slots = mark_i_ui::occupied_user_sound_slots();
                return true;
            }
        }
        return false;
    };
    const char* user_sound_status = "";
    const auto save_user = [&] {
        mark_i_ui::UserSound snapshot;
        {
            std::lock_guard<std::mutex> lock(host.mutex);
            snapshot = {host.preset_index, host.engine.params()};
        }
        if (mark_i_ui::save_user_sound(mark_i_ui::user_sound_path(user_slot), snapshot)) {
            user_sound_status = "Saved";
        } else {
            user_sound_status = "Save failed";
        }
        occupied_slots = mark_i_ui::occupied_user_sound_slots();
    };
    const auto load_user = [&] {
        occupied_slots = mark_i_ui::occupied_user_sound_slots();
        const auto snapshot = mark_i_ui::load_user_sound(mark_i_ui::user_sound_path(user_slot));
        if (!snapshot) {
            user_sound_status = "Empty or invalid";
            return;
        }
        std::lock_guard<std::mutex> lock(host.mutex);
        host.preset_index = snapshot->factory_base;
        host.engine.set_params(snapshot->params);
        host.remembered_effect_mix.fill(0.0);
        host.user_sound_active = true;
        user_sound_status = "Loaded";
    };
    const Rect browse_panel{203, 78, 634, 455};
    const Rect close_browser{749, 86, 76, 26};
    const Rect filter_favorites{644, 86, 97, 26};
    const Rect style_button{493, 86, 145, 26};
    constexpr double style_top = 116.0, style_height = 20.0;
    const auto& styles = mark_i_ui::preset_styles();
    std::size_t style = 0, style_cursor = 0;
    bool style_open = false;
    const auto favorites_file = mark_i_ui::favorites_path();
    auto favorites = mark_i_ui::load_favorites(favorites_file);
    bool favorites_only = false;
    bool favorites_saved = true;
    constexpr double row_top = 154.0;
    constexpr double row_height = 18.0;
    bool browsing = false;
    std::string query;
    std::vector<std::size_t> matches;
    std::size_t selected_row = 0;

    auto update_matches = [&]() {
        matches = mark_i_ui::matching_presets(query, styles[style]);
        if (favorites_only) {
            std::erase_if(matches, [&](const std::size_t index) { return !favorites[index]; });
        }
        selected_row = 0;
    };
    auto toggle_favorite = [&](std::size_t row) {
        if (row >= matches.size()) { return; }
        const auto index = matches[row];
        if (favorites_saved) { favorites = mark_i_ui::load_favorites(favorites_file); }
        favorites.flip(index);
        favorites_saved = mark_i_ui::save_favorites(favorites_file, favorites);
        if (favorites_only) {
            const auto previous_row = selected_row;
            update_matches();
            if (!matches.empty()) { selected_row = std::min(previous_row, matches.size() - 1); }
        }
    };
    auto open_browser = [&]() {
        touch_open = false;
        touch_drag = false;
        browsing = true;
        style_open = false;
        style = 0;
        if (favorites_saved) { favorites = mark_i_ui::load_favorites(favorites_file); }
        favorites_only = false;
        query.clear();
        update_matches();
        const auto active = std::find(matches.begin(), matches.end(), host.preset_index);
        if (active != matches.end()) {
            selected_row = static_cast<std::size_t>(active - matches.begin());
        }
    };
    auto load_row = [&](std::size_t row) {
        if (row >= matches.size()) { return; }
        host.select_preset(matches[row]);
        browsing = false;
    };
    const std::array<Rect, 3> cab_btns{{{800, 128, 62, 38}, {868, 128, 78, 38}, {952, 128, 58, 38}}};
    const Rect vib_btn{30, 294, 74, 38};
    const std::array<Rect, 3> effect_btns{{{550, 243, 112, 23}, {670, 243, 112, 23},
                                            {790, 243, 112, 23}}};
    const Rect kb_rect{12, 412, kW - 24, kH - 422};

    int dragging_knob = -1;
    int focused_knob = -1;
    int hovered_knob = -1;
    bool help_open = false;
    std::array<float, 2> meter_hold{};
    std::array<int, 2> meter_hold_age{};
    std::array<bool, 2> meter_clip{};
    mark_i_ui::KnobDrag knob_drag;
    rhodes::AuditionDrag audition_drag;
    const auto play_mouse = [&](int note, double velocity) {
        host.notes.update(host.engine, standalone::NoteSources::mouse, note, velocity);
    };
    const auto mouse_velocity = [&](double y) {
        return mark_i_mouse_velocity((y - kb_rect.y) / kb_rect.h);
    };

    const auto hit_keyboard = [&](double px, double py) {
        return mark_i_key_at((px - kb_rect.x) / kb_rect.w, (py - kb_rect.y) / kb_rect.h);
    };

    auto draw_text = [&](double x, double y, const char* txt, double sz,
                         double r, double g, double b, bool bold = false) {
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                               bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, sz);
        cairo_set_source_rgb(cr, r, g, b);
        cairo_move_to(cr, x, y);
        cairo_show_text(cr, txt);
    };

    auto draw_ui = [&]() {
        MarkIParams params{};
        std::size_t pidx = 0;
        bool demo_playing = false;
        bool user_sound_active = false;
        double pedal = 0.0;
        bool pedal_latched = false;
        double vibrato_lamp = 0.0;
        std::array<bool, kMarkIKeyCount> held{};
        {
            std::lock_guard<std::mutex> lock(host.mutex);
            params = host.engine.params();
            pidx = host.preset_index;
            demo_playing = host.demo_playing;
            user_sound_active = host.user_sound_active;
            pedal = host.sustain.amount();
            pedal_latched = host.sustain.mouse_latch;
            if (params.vibrato_on) { vibrato_lamp = host.engine.vibrato_led_level(); }
            for (std::size_t i = 0; i < kMarkIKeyCount; ++i) {
                held[i] = host.engine.is_key_held(kMarkIMinMidi + static_cast<int>(i));
            }
        }

        cairo_set_source_rgb(cr, 0.035, 0.038, 0.049);
        cairo_paint(cr);
        cairo_save(cr);
        cairo_translate(cr, panel_view.left, panel_view.top);
        cairo_scale(cr, panel_view.scale, panel_view.scale);
        cairo_rectangle(cr, 0, 0, kW, kH);
        cairo_clip(cr);

        // Background
        cairo_set_source_rgb(cr, 0.07, 0.075, 0.088);
        cairo_rectangle(cr, 0, 0, kW, kH);
        cairo_fill(cr);

        // Header
        cairo_set_source_rgb(cr, 0.11, 0.12, 0.14);
        cairo_rectangle(cr, 0, 0, kW, 68);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 0.72, 0.59, 0.36);
        cairo_rectangle(cr, 0, 66, kW, 2);
        cairo_fill(cr);

        draw_text(22, 34, "FENDER RHODES  MARK I", 20.0, 0.95, 0.89, 0.76, true);
        draw_text(22, 54, "STANDALONE 73  |  QWERTY: Z-M / Q-I  |  SPACE: SUSTAIN  |  F1: HELP", 10.5, 0.65, 0.61, 0.53);

        // Preset box
        cairo_set_source_rgb(cr, 0.06, 0.065, 0.075);
        cairo_rectangle(cr, 452, 14, 372, 40);
        cairo_fill(cr);
        auto draw_btn = [&](const Rect& r, const char* lbl, bool active) {
            cairo_set_source_rgb(cr, active ? 0.80 : 0.17, active ? 0.56 : 0.18, active ? 0.19 : 0.21);
            cairo_rectangle(cr, r.x, r.y, r.w, r.h);
            cairo_fill(cr);
            draw_text(r.x + 8, r.y + r.h * 0.64, lbl, 11.0,
                      active ? 0.08 : 0.88, active ? 0.07 : 0.85, active ? 0.06 : 0.80, true);
        };
        draw_btn(prev_btn, "<", false);
        draw_btn(next_btn, ">", false);
        draw_btn(demo_btn, demo_playing ? "STOP DEMO" : "PLAY DEMO", demo_playing);
        draw_btn(browse_btn, "BROWSE", browsing);
        draw_btn(touch_btn, "TOUCH", touch_open);
        draw_text(496, 33, user_sound_active ? "User sound" : kMarkIPresets[pidx].name,
                  13.0, 0.97, 0.88, 0.66, true);
        draw_text(496, 48, user_sound_active ? kMarkIPresets[pidx].name : kMarkIPresets[pidx].category,
                  10.0, 0.60, 0.58, 0.54);

        // Section panels
        auto draw_panel = [&](double x, double y, double w, double h, const char* title) {
            cairo_set_source_rgb(cr, 0.11, 0.12, 0.14);
            cairo_rectangle(cr, x, y, w, h);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 0.27, 0.25, 0.23);
            cairo_set_line_width(cr, 1.0);
            cairo_rectangle(cr, x, y, w, h);
            cairo_stroke(cr);
            draw_text(x + 12, y + 18, title, 10.5, 0.80, 0.68, 0.45, true);
        };
        draw_panel(16, 80, 496, 146, "VOICING & MECHANICS");
        draw_panel(524, 80, 500, 146, "PREAMP & CABINET");
        draw_panel(16, 236, 348, 146, "SUITCASE VIBRATO");
        draw_panel(376, 236, 648, 146, "STUDIO EFFECTS RACK");

        // Knobs
        for (std::size_t i = 0; i < knobs.size(); ++i) {
            const auto& k = knobs[i];
            const double v = params.get_normalized(k.param);
            cairo_set_source_rgb(cr, 0.06, 0.065, 0.08);
            cairo_arc(cr, k.cx, k.cy, 23.0, 0, 2.0 * std::numbers::pi);
            cairo_fill(cr);
            if (focused_knob == static_cast<int>(i)) {
                cairo_set_source_rgb(cr, 0.97, 0.73, 0.28);
                cairo_set_line_width(cr, 1.5);
                cairo_arc(cr, k.cx, k.cy, 23.0, 0, 2.0 * std::numbers::pi);
                cairo_stroke(cr);
            } else if (hovered_knob == static_cast<int>(i)) {
                cairo_set_source_rgba(cr, 0.97, 0.73, 0.28, 0.55);
                cairo_set_line_width(cr, 1.0);
                cairo_arc(cr, k.cx, k.cy, 24.5, 0, 2.0 * std::numbers::pi);
                cairo_stroke(cr);
            }
            cairo_set_source_rgb(cr, 0.22, 0.23, 0.25);
            cairo_arc(cr, k.cx, k.cy, 16.0, 0, 2.0 * std::numbers::pi);
            cairo_fill(cr);

            const double ang = (-135.0 + 270.0 * v - 90.0) * (std::numbers::pi / 180.0);
            cairo_set_source_rgb(cr, 0.97, 0.73, 0.28);
            cairo_set_line_width(cr, 2.6);
            cairo_move_to(cr, k.cx + std::cos(ang) * 5.0, k.cy + std::sin(ang) * 5.0);
            cairo_line_to(cr, k.cx + std::cos(ang) * 20.0, k.cy + std::sin(ang) * 20.0);
            cairo_stroke(cr);

            char readout[24]{};
            rhodes::mark_i_continuous_text(readout, sizeof(readout), k.param, v);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.0);
            cairo_text_extents_t extents{};
            cairo_text_extents(cr, readout, &extents);
            draw_text(k.cx - extents.width * 0.5 - extents.x_bearing, k.cy - 28,
                      readout, 9.0, 0.67, 0.64, 0.57, false);
            draw_text(k.cx - 24, k.cy + 36, k.label, 9.5, 0.85, 0.83, 0.78, true);
        }

        // Hover affordance: full control name and formatted value near the knob.
        if (hovered_knob >= 0 && !browsing && !touch_open && !help_open) {
            const auto& hovered = knobs[static_cast<std::size_t>(hovered_knob)];
            char value[24]{};
            rhodes::mark_i_continuous_text(value, sizeof(value), hovered.param,
                                           params.get_normalized(hovered.param));
            const std::string tip =
                std::string(rhodes::kMarkIParamTable[static_cast<std::size_t>(hovered.param)].name) +
                "  " + value;
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.5);
            cairo_text_extents_t tip_extents{};
            cairo_text_extents(cr, tip.c_str(), &tip_extents);
            const double tip_x = hovered.cx - tip_extents.width * 0.5 - 7.0;
            const double tip_y = hovered.cy + 44.0;
            cairo_set_source_rgba(cr, 0.04, 0.045, 0.055, 0.94);
            cairo_rectangle(cr, tip_x, tip_y, tip_extents.width + 14.0, 17.0);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 0.55, 0.47, 0.32);
            cairo_set_line_width(cr, 0.8);
            cairo_rectangle(cr, tip_x, tip_y, tip_extents.width + 14.0, 17.0);
            cairo_stroke(cr);
            draw_text(tip_x + 7.0, tip_y + 12.0, tip.c_str(), 9.5, 0.93, 0.88, 0.76);
        }

        const auto draw_lamp = [&](double x, double y, double amount) {
            const double level = std::clamp(amount, 0.0, 1.0);
            cairo_set_source_rgb(cr, 0.19 + 0.78 * level, 0.13 + 0.42 * level, 0.10 + 0.08 * level);
            cairo_arc(cr, x, y, 4.0, 0.0, 2.0 * std::numbers::pi);
            cairo_fill(cr);
        };

        // Buttons
        const int cab = static_cast<int>(params.cabinet);
        draw_btn(cab_btns[0], "DI", cab == 0);
        draw_btn(cab_btns[1], "SUITCASE", cab == 1);
        draw_btn(cab_btns[2], "TWIN", cab == 2);
        draw_btn(vib_btn, params.vibrato_on ? "VIB ON" : "VIB OFF", params.vibrato_on);
        draw_lamp(67, 352, vibrato_lamp);

        constexpr std::array<const char*, 3> effect_on{"CHORUS ON", "PHASER ON", "REVERB ON"};
        constexpr std::array<const char*, 3> effect_off{"CHORUS OFF", "PHASER OFF", "REVERB OFF"};
        for (std::size_t i = 0; i < effect_btns.size(); ++i) {
            const bool on = mark_i_effect_active(params.get_normalized(kMarkIEffectMixControls[i]));
            draw_btn(effect_btns[i], on ? effect_on[i] : effect_off[i], on);
        }

        // Walnut rail + red felt
        cairo_set_source_rgb(cr, 0.30, 0.17, 0.09);
        cairo_rectangle(cr, 0, 392, kW, 14);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 0.47, 0.09, 0.09);
        cairo_rectangle(cr, 0, 406, kW, 6);
        cairo_fill(cr);

        draw_btn(sustain_button, "SUSTAIN", pedal_latched);
        draw_lamp(90, 397, pedal);
        draw_btn(save_user_button, "SAVE USER", false);
        draw_btn(load_user_button, "LOAD USER", user_sound_active);
        for (std::size_t i = 0; i < user_slots.size(); ++i) {
            const auto& slot = user_slots[i];
            draw_btn(slot, mark_i_ui::kUserSoundSlotNames[i], user_slot == i);
            if (occupied_slots[i]) {
                const double light = user_slot == i ? 0.12 : 0.87;
                cairo_set_source_rgb(cr, light, light, light);
                cairo_rectangle(cr, slot.x + slot.w - 6, slot.y + 4, 3, 3);
                cairo_fill(cr);
            }
        }
        draw_text(409, 401, user_sound_status, 9.0, 0.92, 0.84, 0.70);
        draw_text(475, 402, "CTRL-CLICK: RESET  ·  SHIFT-DRAG: FINE", 9.0, 0.88, 0.78, 0.62);

        // Keep the output meters on the rail, away from the Browse button.
        constexpr double meter_x = 883, meter_w = 137;
        draw_text(823, 399, "OUTPUT", 9.0, 0.92, 0.84, 0.70, true);
        const std::array<float, 2> meter_peak{
            host.peak_l.load(std::memory_order_relaxed),
            host.peak_r.load(std::memory_order_relaxed)};
        const auto draw_meter = [&](double y, float peak, std::size_t channel) {
            if (peak > meter_hold[channel] || meter_hold_age[channel] > 40) {
                meter_hold[channel] = peak;
                meter_hold_age[channel] = 0;
            } else {
                ++meter_hold_age[channel];
            }
            if (peak >= 0.999f) { meter_clip[channel] = true; }
            cairo_set_source_rgb(cr, 0.07, 0.08, 0.09);
            cairo_rectangle(cr, meter_x, y, meter_w, 5);
            cairo_fill(cr);
            const double level = standalone::meter_fraction(peak);
            cairo_set_source_rgb(cr, level > 0.92 ? 0.92 : 0.22, level > 0.92 ? 0.32 : 0.82,
                                 level > 0.92 ? 0.22 : 0.42);
            cairo_rectangle(cr, meter_x, y, meter_w * level, 5);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, 0.96, 0.86, 0.58, 0.85);
            cairo_rectangle(cr, meter_x + meter_w * standalone::meter_fraction(meter_hold[channel]),
                            y, 1.5, 5);
            cairo_fill(cr);
            if (meter_clip[channel]) {
                cairo_set_source_rgb(cr, 0.95, 0.25, 0.20);
                cairo_rectangle(cr, meter_x - 5, y, 3, 5);
                cairo_fill(cr);
            }
            meter_hold[channel] *= 0.995f;
        };
        draw_meter(390, meter_peak[0], 0);
        draw_meter(397, meter_peak[1], 1);

        // 73-Key Keyboard
        const double kw = kb_rect.w / static_cast<double>(kMarkIWhiteKeys);
        const double bw = kw * kMarkIBlackKeyWidth;
        const double bh = kb_rect.h * kMarkIBlackKeyHeight;
        int wi = 0;
        for (int m = kMarkIMinMidi; m <= kMarkIMaxMidi; ++m) {
            if (mark_i_black_key(m)) { continue; }
            const double x0 = kb_rect.x + static_cast<double>(wi) * kw;
            const bool active = held[static_cast<std::size_t>(m - kMarkIMinMidi)];
            cairo_set_source_rgb(cr, active ? 0.96 : 0.95, active ? 0.75 : 0.94, active ? 0.36 : 0.89);
            cairo_rectangle(cr, x0, kb_rect.y, kw - 1.0, kb_rect.h);
            cairo_fill(cr);
            ++wi;
        }
        wi = 0;
        for (int m = kMarkIMinMidi; m <= kMarkIMaxMidi; ++m) {
            if (!mark_i_black_key(m)) { ++wi; continue; }
            const double cx = kb_rect.x + static_cast<double>(wi) * kw;
            const bool active = held[static_cast<std::size_t>(m - kMarkIMinMidi)];
            cairo_set_source_rgb(cr, active ? 0.87 : 0.10, active ? 0.58 : 0.10, active ? 0.19 : 0.12);
            cairo_rectangle(cr, cx - bw * 0.5, kb_rect.y, bw, bh);
            cairo_fill(cr);
        }
        if (touch_open) {
            cairo_set_source_rgba(cr, 0.01, 0.01, 0.018, 0.74);
            cairo_rectangle(cr, 0, 68, kW, 344);
            cairo_fill(cr);
            draw_panel(touch_panel.x, touch_panel.y, touch_panel.w, touch_panel.h, "TOUCH RESPONSE");
            draw_btn(close_touch, "CLOSE", false);
            draw_text(235, 126, "INPUT VELOCITY  /  STRIKE RESPONSE", 10.5, 0.73, 0.69, 0.61);
            cairo_set_source_rgb(cr, 0.055, 0.06, 0.07);
            cairo_rectangle(cr, touch_graph.x, touch_graph.y, touch_graph.w, touch_graph.h);
            cairo_fill(cr);
            const auto graph_x = [&](double x) { return touch_graph.x + x * touch_graph.w; };
            const auto graph_y = [&](double y) { return touch_graph.y + (1.0 - y) * touch_graph.h; };
            cairo_set_line_width(cr, 1.0);
            cairo_set_source_rgb(cr, 0.26, 0.25, 0.23);
            cairo_move_to(cr, graph_x(0.0), graph_y(0.0));
            cairo_line_to(cr, graph_x(1.0), graph_y(1.0));
            cairo_stroke(cr);
            const auto curve = params.get_normalized(MarkIParamId::VelocityCurve);
            cairo_set_source_rgb(cr, 0.97, 0.73, 0.32);
            cairo_set_line_width(cr, 2.0);
            cairo_move_to(cr, graph_x(0.0), graph_y(0.0));
            for (int step = 1; step <= 64; ++step) {
                const double x = static_cast<double>(step) / 64.0;
                cairo_line_to(cr, graph_x(x), graph_y(mark_i_velocity_response(x, curve)));
            }
            cairo_stroke(cr);
            cairo_arc(cr, graph_x(0.5), graph_y(mark_i_velocity_response(0.5, curve)),
                      5.0, 0.0, 2.0 * std::numbers::pi);
            cairo_fill(cr);
            constexpr std::array<const char*, 3> labels{"SOFT", "NATURAL", "FIRM"};
            for (std::size_t n = 0; n < labels.size(); ++n) {
                draw_btn(touch_choices[n], labels[n], std::abs(curve - static_cast<double>(n) * 0.5) < 0.005);
            }
        }
        if (browsing) {
            cairo_set_source_rgba(cr, 0.01, 0.01, 0.018, 0.75);
            cairo_rectangle(cr, 0, 68, kW, kH - 68);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 0.14, 0.15, 0.18);
            cairo_rectangle(cr, browse_panel.x, browse_panel.y, browse_panel.w, browse_panel.h);
            cairo_fill(cr);
            draw_text(217, 104, "FACTORY PRESETS", 14.0, 0.95, 0.89, 0.76, true);
            draw_btn(close_browser, "CLOSE", false);
            draw_btn(filter_favorites, "FAVORITES", favorites_only);
            draw_btn(style_button, mark_i_ui::style_label(style), style_open || style != 0);
            cairo_set_source_rgb(cr, 0.07, 0.08, 0.1);
            cairo_rectangle(cr, 217, 117, 606, 28);
            cairo_fill(cr);
            draw_text(227, 136, query.empty() ? "Type a name, style, or sound keyword…" : query.c_str(),
                      13.0, 0.89, 0.87, 0.81);
            for (std::size_t row = 0; row < matches.size(); ++row) {
                const auto index = matches[row];
                const double y = row_top + static_cast<double>(row) * row_height;
                if (row == selected_row) {
                    cairo_set_source_rgb(cr, 0.34, 0.26, 0.15);
                    cairo_rectangle(cr, 217, y, 606, row_height);
                    cairo_fill(cr);
                }
                const auto& preset = kMarkIPresets[index];
                draw_text(226, y + 13, index == pidx ? "●" : " ", 10.0, 0.96, 0.72, 0.32);
                draw_text(246, y + 13, preset.name, 12.0, 0.95, 0.92, 0.86, true);
                draw_text(625, y + 13, preset.category, 11.0, 0.75, 0.74, 0.71);
                draw_text(799, y + 13, favorites[index] ? "★" : "☆", 14.0,
                          favorites[index] ? 0.98 : 0.65, 0.74, 0.43);
            }
            if (matches.empty()) {
                draw_text(226, 180, favorites_only ? "No matching favorites" : "No matching presets",
                          13.0, 0.82, 0.78, 0.73);
            }
            if (selected_row < matches.size()) {
                const auto& preset = kMarkIPresets[matches[selected_row]];
                cairo_set_source_rgb(cr, 0.07, 0.08, 0.10);
                cairo_rectangle(cr, 217, 449, 606, 48);
                cairo_fill(cr);
                draw_text(227, 468, preset.description, 11.0, 0.92, 0.88, 0.81);
                const auto rig = mark_i_ui::preset_rig_summary(preset.params);
                draw_text(227, 487, rig.c_str(), 11.0, 0.93, 0.72, 0.38);
            }
            const auto status = favorites_saved ?
                std::to_string(matches.size()) + " of " + std::to_string(kMarkIPresetCount) +
                  "  |  Enter: load  ·  F3: favorite  ·  F4: favorites  ·  F5: style  ·  Esc: close" :
                "Favorites could not be saved. Changes apply to this session only.";
            draw_text(217, 520, status.c_str(), 11.0, 0.75, 0.74, 0.71);
            if (style_open) {
                for (std::size_t i = 0; i < styles.size(); ++i) {
                    draw_btn({style_button.x, style_top + style_height * static_cast<double>(i),
                              style_button.w, style_height}, mark_i_ui::style_label(i), i == style_cursor);
                }
            }
        }
        if (help_open) {
            const Rect help_panel{190, 92, 660, 380};
            cairo_set_source_rgba(cr, 0.01, 0.01, 0.018, 0.80);
            cairo_rectangle(cr, 0, 68, kW, kH - 68);
            cairo_fill(cr);
            draw_panel(help_panel.x, help_panel.y, help_panel.w, help_panel.h, "KEYBOARD & MOUSE");
            const auto line = [&](double x, double y, const char* text, bool heading = false) {
                draw_text(x, y, text, heading ? 10.5 : 10.0,
                          heading ? 0.92 : 0.86, heading ? 0.74 : 0.83,
                          heading ? 0.40 : 0.78, heading);
            };
            constexpr double left = 212, right = 530;
            double y = 132;
            line(left, y, "PLAY", true);
            line(left, y += 18, "Z-M / Q-I rows   Play notes");
            line(left, y += 15, "Space (hold)     Sustain pedal");
            line(left, y += 15, "- / =            Octave down / up");
            line(left, y += 15, "Left / Right     Previous / next preset");
            line(left, y += 28, "KNOBS", true);
            line(left, y += 18, "Drag             Adjust");
            line(left, y += 15, "Shift + drag     Fine");
            line(left, y += 15, "Ctrl + click     Reset to preset");
            line(left, y += 15, "Mouse wheel      Step");
            line(left, y += 15, "Tab / arrows     Focus / adjust");
            y = 132;
            line(right, y, "PRESETS", true);
            line(right, y += 18, "F2               Browse");
            line(right, y += 15, "F3               Favorite");
            line(right, y += 15, "F4               Favorites only");
            line(right, y += 15, "F5               Style filter");
            line(right, y += 15, "Enter            Load");
            line(right, y += 15, "Esc              Close / quit");
            line(right, y += 28, "USER SOUNDS", true);
            line(right, y += 18, "Ctrl-S / Ctrl-O  Save / load");
            line(right, y += 15, "1-4              User slot");
            line(right, y += 28, "WINDOW", true);
            line(right, y += 18, "Resize           Scales the panel");
            line(right, y += 15, "F1               This help");
            draw_text(212, 446, "CLICK ANYWHERE OR PRESS F1 TO CLOSE", 10.0, 0.70, 0.66, 0.58, true);
        }
        cairo_restore(cr);
        XFlush(dpy);
    };

    Bool detectable_repeat = False;
    (void)XkbSetDetectableAutoRepeat(dpy, True, &detectable_repeat);
    standalone::AuditionKeys audition_keys;
    std::array<bool, 256> shortcut_down{};
    int frame_count = 0;
    while (host.running.load(std::memory_order_relaxed)) {
        while (XPending(dpy) > 0) {
            XEvent ev{};
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage &&
                static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete) {
                host.running.store(false);
            } else if (ev.type == ConfigureNotify) {
                const auto width = ev.xconfigure.width;
                const auto height = ev.xconfigure.height;
                if (width != window_width || height != window_height) {
                    window_width = width;
                    window_height = height;
                    cairo_xlib_surface_set_size(surface, width, height);
                    panel_view = standalone::PanelView::fit(width, height);
                    dragging_knob = -1; // The drag origin belongs to the old size.
                    touch_drag = false;
                }
            } else if (ev.type == ButtonPress &&
                       (ev.xbutton.button == Button4 || ev.xbutton.button == Button5)) {
                if (browsing || touch_open || dragging_knob >= 0 || audition_drag.active()) { continue; }
                const auto point = panel_view.to_panel(ev.xbutton.x, ev.xbutton.y);
                if (!panel_view.contains(point)) { continue; }
                for (const auto& knob : knobs) {
                    if (!knob.hit.contains(point.x, point.y)) { continue; }
                    std::lock_guard<std::mutex> lock(host.mutex);
                    const auto current = host.engine.params().get_normalized(knob.param);
                    const auto delta = ev.xbutton.button == Button4 ? 1.0 : -1.0;
                    host.engine.set_param(knob.param, rhodes::mark_i_ui::knob_scroll(
                        current, delta, (ev.xbutton.state & ShiftMask) != 0));
                    break;
                }
            } else if (ev.type == ButtonPress && ev.xbutton.button == 1) {
                const auto point = panel_view.to_panel(ev.xbutton.x, ev.xbutton.y);
                if (!panel_view.contains(point)) { continue; }
                if (help_open) {
                    help_open = false;
                    continue;
                }
                const auto [px, py] = point;
                focused_knob = -1;
                if (browsing) {
                    if (close_browser.contains(px, py) || !browse_panel.contains(px, py)) {
                        browsing = false;
                    } else if (style_button.contains(px, py)) {
                        style_open = !style_open;
                        style_cursor = style;
                    } else if (style_open) {
                        if (px >= style_button.x && px < style_button.x + style_button.w && py >= style_top &&
                            py < style_top + style_height * static_cast<double>(styles.size())) {
                            style = static_cast<std::size_t>((py - style_top) / style_height);
                            update_matches();
                        }
                        style_open = false;
                    } else if (filter_favorites.contains(px, py)) {
                        favorites_only = !favorites_only;
                        update_matches();
                    } else if (px >= 217 && px < 823 && py >= row_top &&
                               py < row_top + row_height * static_cast<double>(matches.size())) {
                        const auto row = static_cast<std::size_t>((py - row_top) / row_height);
                        if (px >= 792) { toggle_favorite(row); }
                        else { load_row(row); }
                    }
                } else if (touch_btn.contains(px, py)) {
                    touch_open = !touch_open;
                    touch_drag = false;
                } else if (touch_open && py < kb_rect.y) {
                    if (close_touch.contains(px, py) || !touch_panel.contains(px, py)) {
                        touch_open = false;
                    } else if (touch_graph.contains(px, py)) {
                        touch_drag = true;
                        set_touch_from_y(py);
                    } else {
                        for (std::size_t i = 0; i < touch_choices.size(); ++i) {
                            if (touch_choices[i].contains(px, py)) { set_touch(static_cast<double>(i) * 0.5); }
                        }
                    }
                } else if (sustain_button.contains(px, py)) {
                    std::lock_guard<std::mutex> lock(host.mutex);
                    host.sustain.mouse_latch = !host.sustain.mouse_latch;
                    host.update_sustain();
                } else if (select_user_slot(px, py)) {
                    user_sound_status = "";
                } else if (save_user_button.contains(px, py)) {
                    save_user();
                } else if (load_user_button.contains(px, py)) {
                    load_user();
                } else if (browse_btn.contains(px, py)) {
                    open_browser();
                } else if (prev_btn.contains(px, py)) {
                    host.select_preset(host.preset_index == 0 ? kMarkIPresetCount - 1 : host.preset_index - 1);
                } else if (next_btn.contains(px, py)) {
                    host.select_preset((host.preset_index + 1) % kMarkIPresetCount);
                } else if (demo_btn.contains(px, py)) {
                    host.toggle_demo();
                } else if (vib_btn.contains(px, py)) {
                    std::lock_guard<std::mutex> lock(host.mutex);
                    auto p = host.engine.params();
                    p.vibrato_on = !p.vibrato_on;
                    host.engine.set_params(p);
                } else {
                    bool hit_cab = false;
                    for (int i = 0; i < 3; ++i) {
                        if (cab_btns[static_cast<std::size_t>(i)].contains(px, py)) {
                            std::lock_guard<std::mutex> lock(host.mutex);
                            auto p = host.engine.params();
                            p.cabinet = static_cast<CabinetMode>(i);
                            host.engine.set_params(p);
                            hit_cab = true;
                        }
                    }
                    bool hit_effect = false;
                    for (std::size_t i = 0; i < effect_btns.size(); ++i) {
                        if (effect_btns[i].contains(px, py)) {
                            host.toggle_effect(i);
                            hit_effect = true;
                            break;
                        }
                    }
                    if (!hit_cab && !hit_effect) {
                        bool hit_knob = false;
                        for (std::size_t i = 0; i < knobs.size(); ++i) {
                            if (knobs[i].hit.contains(px, py)) {
                                focused_knob = static_cast<int>(i);
                                std::lock_guard<std::mutex> lock(host.mutex);
                                const auto id = knobs[i].param;
                                if (ev.xbutton.state & ControlMask) {
                                    const auto& factory = kMarkIPresets[host.preset_index].params;
                                    host.engine.set_param(id, factory.get_normalized(id));
                                } else {
                                    dragging_knob = static_cast<int>(i);
                                    knob_drag.begin(py, host.engine.params().get_normalized(id),
                                                    (ev.xbutton.state & ShiftMask) != 0);
                                }
                                hit_knob = true;
                                break;
                            }
                        }
                        if (!hit_knob && kb_rect.contains(px, py)) {
                            const int n = hit_keyboard(px, py);
                            if (n >= kMarkIMinMidi && n <= kMarkIMaxMidi) {
                                std::lock_guard<std::mutex> lock(host.mutex);
                                audition_drag.begin(n, mouse_velocity(py), play_mouse);
                            }
                        }
                    }
                }
            } else if (ev.type == MotionNotify && browsing && !style_open && !(ev.xmotion.state & Button1Mask)) {
                const auto [x, y] = panel_view.to_panel(ev.xmotion.x, ev.xmotion.y);
                if (x >= 217 && x < 823 && y >= row_top &&
                    y < row_top + row_height * static_cast<double>(matches.size())) {
                    selected_row = static_cast<std::size_t>((y - row_top) / row_height);
                }
            } else if (ev.type == MotionNotify && !(ev.xmotion.state & Button1Mask)) {
                const auto point = panel_view.to_panel(ev.xmotion.x, ev.xmotion.y);
                hovered_knob = -1;
                if (!browsing && !touch_open && !help_open && panel_view.contains(point)) {
                    for (std::size_t i = 0; i < knobs.size(); ++i) {
                        if (knobs[i].hit.contains(point.x, point.y)) {
                            hovered_knob = static_cast<int>(i);
                            break;
                        }
                    }
                }
            } else if (ev.type == MotionNotify && (ev.xmotion.state & Button1Mask)) {
                if (touch_drag) {
                    set_touch_from_y(panel_view.to_panel(ev.xmotion.x, ev.xmotion.y).y);
                } else if (dragging_knob >= 0) {
                    const auto point = panel_view.to_panel(ev.xmotion.x, ev.xmotion.y);
                    const double val = knob_drag.move(point.y, (ev.xmotion.state & ShiftMask) != 0);
                    std::lock_guard<std::mutex> lock(host.mutex);
                    host.engine.set_param(knobs[static_cast<std::size_t>(dragging_knob)].param, val);
                } else {
                    const auto point = panel_view.to_panel(ev.xmotion.x, ev.xmotion.y);
                    const int next = kb_rect.contains(point.x, point.y) ? hit_keyboard(point.x, point.y) : -1;
                    std::lock_guard<std::mutex> lock(host.mutex);
                    audition_drag.move(next, mouse_velocity(point.y), play_mouse);
                }
            } else if (ev.type == ButtonRelease && ev.xbutton.button == 1) {
                touch_drag = false;
                dragging_knob = -1;
                std::lock_guard<std::mutex> lock(host.mutex);
                audition_drag.end(play_mouse);
            } else if (ev.type == FocusOut && ev.xfocus.mode == NotifyNormal) {
                std::lock_guard<std::mutex> lock(host.mutex);
                audition_keys.release_all([&](int note) {
                    host.notes.update(host.engine, standalone::NoteSources::keyboard, note, 0.0);
                });
                audition_drag.end(play_mouse);
                dragging_knob = -1;
                focused_knob = -1;
                host.sustain.keyboard = false;
                host.update_sustain();
                touch_drag = false;
                shortcut_down.fill(false);
            } else if (ev.type == KeyPress) {
                const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                if (help_open) {
                    if (ks == XK_F1 || ks == XK_question || ks == XK_Escape) { help_open = false; }
                    continue;
                }
                const bool user_shortcut = !browsing && !touch_open &&
                    (ev.xkey.state & ControlMask) && (ks == XK_s || ks == XK_o);
                if (user_shortcut || ks == XK_F2 || (browsing && (ks == XK_F3 || ks == XK_F4 || ks == XK_F5))) {
                    const auto code = ev.xkey.keycode;
                    if (code >= shortcut_down.size() || shortcut_down[code]) { continue; }
                    shortcut_down[code] = true;
                }
                if (user_shortcut) {
                    if (ks == XK_s) { save_user(); }
                    else { load_user(); }
                } else if (ks == XK_F2) {
                    focused_knob = -1;
                    if (browsing) { browsing = false; }
                    else { open_browser(); }
                } else if (browsing) {
                    if (ks == XK_F5) {
                        style_open = !style_open;
                        style_cursor = style;
                    } else if (style_open) {
                        if (ks == XK_Escape) { style_open = false; }
                        else if (ks == XK_Up && style_cursor > 0) { --style_cursor; }
                        else if (ks == XK_Down && style_cursor + 1 < styles.size()) { ++style_cursor; }
                        else if (ks == XK_Return || ks == XK_KP_Enter) {
                            style = style_cursor;
                            style_open = false;
                            update_matches();
                        }
                    } else if (ks == XK_Escape) { browsing = false; }
                    else if (ks == XK_F3) { toggle_favorite(selected_row); }
                    else if (ks == XK_F4) {
                        favorites_only = !favorites_only;
                        update_matches();
                    } else if (ks == XK_Up && selected_row > 0) { --selected_row; }
                    else if (ks == XK_Down && selected_row + 1 < matches.size()) { ++selected_row; }
                    else if (ks == XK_Return || ks == XK_KP_Enter) { load_row(selected_row); }
                    else if (ks == XK_BackSpace && !query.empty()) {
                        query.pop_back();
                        update_matches();
                    } else if (!(ev.xkey.state & (ControlMask | Mod1Mask))) {
                        char chars[8]{};
                        const int count = XLookupString(&ev.xkey, chars, sizeof(chars), nullptr, nullptr);
                        if (count == 1 && chars[0] >= ' ' && chars[0] <= '~' && query.size() < 60) {
                            query.push_back(chars[0]);
                            update_matches();
                        }
                    }
                } else if (touch_open && ks == XK_Escape) {
                    touch_open = false;
                    touch_drag = false;
                } else if (touch_open && (ks == XK_Up || ks == XK_Down || ks == XK_Home)) {
                    if (!touch_drag) {
                        std::lock_guard<std::mutex> lock(host.mutex);
                        const auto value = host.engine.params().get_normalized(MarkIParamId::VelocityCurve);
                        const auto next = ks == XK_Home ? 0.5 : value + (ks == XK_Up ? 0.02 : -0.02);
                        host.engine.set_param(MarkIParamId::VelocityCurve, std::clamp(next, 0.0, 1.0));
                    }
                } else if (focused_knob >= 0 && !touch_open &&
                           !(ev.xkey.state & (ControlMask | Mod1Mask | Mod4Mask)) &&
                           (ks == XK_Up || ks == XK_Down || ks == XK_Home ||
                            ks == XK_Tab || ks == XK_Escape)) {
                    if (dragging_knob >= 0) { continue; }
                    const bool fine = (ev.xkey.state & ShiftMask) != 0;
                    if (ks == XK_Escape) {
                        focused_knob = -1;
                    } else if (ks == XK_Tab) {
                        const auto next = focused_knob + (fine ? -1 : 1);
                        focused_knob = next >= 0 && static_cast<std::size_t>(next) < knobs.size() ? next : -1;
                    } else {
                        const auto id = knobs[static_cast<std::size_t>(focused_knob)].param;
                        std::lock_guard<std::mutex> lock(host.mutex);
                        const auto target = ks == XK_Home
                            ? kMarkIPresets[host.preset_index].params.get_normalized(id)
                            : rhodes::mark_i_ui::knob_scroll(host.engine.params().get_normalized(id),
                                                           ks == XK_Up ? 1.0 : -1.0, fine);
                        host.engine.set_param(id, target);
                    }
                } else if (ks == XK_F1 || ks == XK_question) {
                    help_open = true;
                    dragging_knob = -1;
                    focused_knob = -1;
                    hovered_knob = -1;
                } else if (ks == XK_Escape) { host.running.store(false); }
                else if (ks == XK_space) {
                    std::lock_guard<std::mutex> lock(host.mutex);
                    host.sustain.keyboard = true;
                    host.update_sustain();
                } else if (ks == XK_Left) {
                    host.select_preset(host.preset_index == 0 ? kMarkIPresetCount - 1 : host.preset_index - 1);
                } else if (ks == XK_Right) {
                    host.select_preset((host.preset_index + 1) % kMarkIPresetCount);
                } else if (ks == XK_minus) {
                    host.octave_shift = std::max(-2, host.octave_shift - 1);
                } else if (ks == XK_equal) {
                    host.octave_shift = std::min(2, host.octave_shift + 1);
                } else {
                    const int semi = keysym_to_semitone(ks);
                    if (semi >= 0) {
                        const int midi = 48 + host.octave_shift * 12 + semi;
                        std::lock_guard<std::mutex> lock(host.mutex);
                        if (midi >= kMarkIMinMidi && midi <= kMarkIMaxMidi) {
                            audition_keys.press(ev.xkey.keycode, midi,
                                [&](int note) { host.notes.update(host.engine, standalone::NoteSources::keyboard, note, 0.78); });
                        }
                    }
                }
            } else if (ev.type == KeyRelease) {
                if (!detectable_repeat && XPending(dpy) > 0) {
                    XEvent next{};
                    XPeekEvent(dpy, &next);
                    if (next.type == KeyPress && next.xkey.keycode == ev.xkey.keycode &&
                        next.xkey.time == ev.xkey.time) {
                        XNextEvent(dpy, &next);
                        continue; // Synthetic release/press pair from legacy X11 autorepeat.
                    }
                }
                const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                std::lock_guard<std::mutex> lock(host.mutex);
                if (ev.xkey.keycode < shortcut_down.size()) { shortcut_down[ev.xkey.keycode] = false; }
                audition_keys.release(ev.xkey.keycode, [&](int note) { host.notes.update(host.engine, standalone::NoteSources::keyboard, note, 0.0); });
                if (ks == XK_space && host.sustain.keyboard) {
                    host.sustain.keyboard = false;
                    host.update_sustain();
                }
            }
        }
        draw_ui();
        if (smoke_test_exit && ++frame_count >= 5) {
            host.running.store(false);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
#endif

void print_usage() {
    std::cout
        << "Fender Rhodes Mark I Standalone 73\n"
        << "Usage:\n"
        << "  rhodes_mark_i_standalone                       Launch interactive standalone instrument\n"
        << "  rhodes_mark_i_standalone --list-presets        List all 16 factory presets\n"
        << "  rhodes_mark_i_standalone --preset <0..15>      Select initial preset\n"
        << "  rhodes_mark_i_standalone --render-demo <wav>   Render 11s stereo WAV showcase\n"
        << "  rhodes_mark_i_standalone --headless-test       Run non-interactive verification\n"
        << "  rhodes_mark_i_standalone --gui-smoke-test      Launch GUI for 5 frames and exit cleanly\n";
}

} // namespace

int main(int argc, char** argv) {
    std::size_t preset_idx = 0;
    std::string render_path;
    bool smoke_test = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        }
        if (arg == "--list-presets") {
            for (std::size_t p = 0; p < kMarkIPresetCount; ++p) {
                std::cout << p << ": " << kMarkIPresets[p].name
                          << " [" << kMarkIPresets[p].category << "] - "
                          << kMarkIPresets[p].description << "\n";
            }
            return 0;
        }
        if (arg == "--headless-test") {
            return run_headless_self_test();
        }
        if (arg == "--gui-smoke-test") {
            smoke_test = true;
        } else if (arg == "--preset" && i + 1 < argc) {
            const int parsed = std::atoi(argv[++i]);
            preset_idx = static_cast<std::size_t>(std::clamp(parsed, 0, static_cast<int>(kMarkIPresetCount - 1)));
        } else if (arg == "--render-demo" && i + 1 < argc) {
            render_path = argv[++i];
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            print_usage();
            return 1;
        }
    }

    if (!render_path.empty()) {
        if (!render_demo_wav(render_path, preset_idx)) {
            std::cerr << "Failed to write WAV: " << render_path << "\n";
            return 1;
        }
        std::cout << "Rendered '" << kMarkIPresets[preset_idx].name
                  << "' demo to " << render_path << "\n";
        return 0;
    }

    StandaloneHost host;
    host.select_preset(preset_idx);

#if defined(__linux__) && defined(RHODES_STANDALONE_ALSA)
    std::thread audio_thr(linux_audio_thread, &host);
    std::thread midi_thr(linux_midi_thread, &host);
#endif

    int rc = 0;
#if defined(__linux__) && defined(RHODES_STANDALONE_X11)
    rc = run_linux_x11_gui(host, smoke_test);
#else
    (void)smoke_test;
    std::cout << "Fender Rhodes Mark I Standalone running (preset: "
              << kMarkIPresets[preset_idx].name << ").\n"
              << "Use --render-demo <file.wav> or --list-presets for CLI export.\n";
    host.running.store(false);
#endif

    host.running.store(false);
#if defined(__linux__) && defined(RHODES_STANDALONE_ALSA)
    if (audio_thr.joinable()) { audio_thr.join(); }
    if (midi_thr.joinable()) { midi_thr.join(); }
#endif
    return rc;
}
