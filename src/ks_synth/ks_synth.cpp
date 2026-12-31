// SPDX-License-Identifier: GPL-2.0-or-later

#include "ks_synth.hpp"

#include <cstring>

namespace ui {

namespace {

// 8 curated musical tunings & scales (all pitches in 0.1 Hz units, low -> high)
constexpr TuningScale kScales[] = {
    // 0: C Major Pentatonic Harp (impossible to hit a bad note!)
    {"C Maj", {"C3", "D3", "E3", "G3", "A3", "C4", "D4", "E4"}, {1308, 1468, 1648, 1960, 2200, 2616, 2937, 3296}},
    // 1: A Minor Pentatonic Harp
    {"A Min", {"A2", "C3", "D3", "E3", "G3", "A3", "C4", "E4"}, {1100, 1308, 1468, 1648, 1960, 2200, 2616, 3296}},
    // 2: Open G Guitar Chord (G B D G B D G B)
    {"Open G", {"G2", "B2", "D3", "G3", "B3", "D4", "G4", "B4"}, {980, 1235, 1468, 1960, 2469, 2937, 3920, 4939}},
    // 3: Open E Minor Guitar (E2 B2 E3 G3 B3 E4 G4 B4)
    {"E Min", {"E2", "B2", "E3", "G3", "B3", "E4", "G4", "B4"}, {824, 1235, 1648, 1960, 2469, 3296, 3920, 4939}},
    // 4: Japanese Hirajoshi Koto Scale (sounds magical with Koto preset!)
    {"Japan", {"D3", "Eb3", "G3", "A3", "Bb3", "D4", "Eb4", "G4"}, {1468, 1556, 1960, 2200, 2331, 2937, 3111, 3920}},
    // 5: E Blues Scale
    {"Blues", {"E2", "G2", "A2", "Bb2", "B2", "D3", "E3", "G3"}, {824, 980, 1100, 1165, 1235, 1468, 1648, 1960}},
    // 6: D Minor Lush Chord/Arpeggio
    {"D Min", {"D3", "F3", "A3", "C4", "D4", "F4", "A4", "D5"}, {1468, 1746, 2200, 2616, 2937, 3492, 4400, 5873}},
    // 7: Standard 6-String Guitar + High A4/D5
    {"Guitar", {"E2", "A2", "D3", "G3", "B3", "E4", "A4", "D5"}, {824, 1100, 1468, 1960, 2469, 3296, 4400, 5873}},
};

constexpr size_t kScaleCount = sizeof(kScales) / sizeof(kScales[0]);

// Tiny 16-entry sine lookup (-127..+127) for smooth string vibration rendering
constexpr int8_t kSin16[16] = {
    0, 49, 90, 117, 127, 117, 90, 49,
    0, -49, -90, -117, -127, -117, -90, -49};

}  // namespace

/* StringBoardWidget *******************************************************/

void StringBoardWidget::update_telemetry(const volatile uint8_t* env_array) {
    for (size_t i = 0; i < KsSynthIPC::kNumStrings; ++i) {
        const uint8_t e = env_array[i];
        if (e > visual_amp_[i]) {
            visual_amp_[i] = e;
        } else if (visual_amp_[i] > e) {
            visual_amp_[i] = static_cast<uint8_t>((static_cast<uint16_t>(visual_amp_[i]) * 3U + e) >> 2);
            if (e == 0 && visual_amp_[i] < 6) visual_amp_[i] = 0;
        }
    }
}

void StringBoardWidget::tick_animation() {
    // Run visual string animation at ~15 Hz (every 4th 60 Hz framesync) to avoid LCD tearing.
    if (++anim_div_ < 4U) {
        return;
    }
    anim_div_ = 0U;

    uint8_t mask = 0U;
    for (size_t i = 0; i < KsSynthIPC::kNumStrings; ++i) {
        const uint8_t amp = visual_amp_[i];
        const uint8_t prev = prev_drawn_amp_[i];
        if (amp >= 6U) {
            // Actively vibrating string
            mask |= static_cast<uint8_t>(1U << i);
        } else if (prev >= 6U) {
            // Just settled back to rest -> redraw straight line once, then stay completely static
            mask |= static_cast<uint8_t>(1U << i);
        }
    }

    if (mask != 0U) {
        phase_ = static_cast<uint8_t>((phase_ + 4U) & 15U);
        dirty_mask_ |= mask;
        set_dirty();
    }
}

int8_t StringBoardWidget::y_to_string(Coord screen_y) const {
    const Rect r = screen_rect();
    if (screen_y < r.top() || screen_y >= r.bottom() || r.height() <= 0) {
        return -1;
    }
    int32_t idx = (static_cast<int32_t>(screen_y - r.top()) * static_cast<int32_t>(KsSynthIPC::kNumStrings)) / r.height();
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int32_t>(KsSynthIPC::kNumStrings)) idx = static_cast<int32_t>(KsSynthIPC::kNumStrings - 1);
    return static_cast<int8_t>(idx);
}

uint8_t StringBoardWidget::x_to_pluck_pos(Coord screen_x) const {
    const Rect r = screen_rect();
    const Coord usable_left = static_cast<Coord>(r.left() + 34);
    const Coord usable_w = static_cast<Coord>(r.width() - 40);
    if (usable_w <= 4) return 45U;
    int32_t rel = screen_x - usable_left;
    if (rel < 0) rel = 0;
    if (rel > usable_w) rel = usable_w;
    // Map left (neck) -> 85% (warm/hollow), right (bridge) -> 15% (bright/metallic)
    const int32_t pos = 85 - (rel * 70) / usable_w;
    return static_cast<uint8_t>(pos);
}

void StringBoardWidget::trigger_string(uint8_t idx, uint8_t velocity, uint8_t pluck_pos) {
    if (idx >= KsSynthIPC::kNumStrings) return;
    if (selected_string_ != idx) {
        dirty_mask_ |= static_cast<uint8_t>(1U << selected_string_);
    }
    selected_string_ = idx;
    visual_amp_[idx] = 100U;
    dirty_mask_ |= static_cast<uint8_t>(1U << idx);
    if (on_pluck) {
        on_pluck(idx, velocity, pluck_pos);
    }
    set_dirty();
}

void StringBoardWidget::draw_string_lane(Painter& painter, size_t i, bool draw_badge) {
    const Rect r = screen_rect();
    const Color wood_bg(24, 16, 12);
    const Color soundhole_bg(12, 8, 6);
    const Color hole_rim(72, 48, 28);

    const Coord hole_x = static_cast<Coord>(r.left() + (r.width() * 56) / 100);
    const Dim hole_w = static_cast<Dim>((r.width() * 22) / 100);
    const Coord str_x0 = static_cast<Coord>(r.left() + 34);
    const Coord str_x1 = static_cast<Coord>(r.right() - 8);
    const Dim str_w = (str_x1 > str_x0) ? static_cast<Dim>(str_x1 - str_x0) : 16;

    const Coord y_top = static_cast<Coord>(r.top() + (r.height() * static_cast<int32_t>(i)) / static_cast<int32_t>(KsSynthIPC::kNumStrings));
    const Coord y_bot = static_cast<Coord>(r.top() + (r.height() * static_cast<int32_t>(i + 1)) / static_cast<int32_t>(KsSynthIPC::kNumStrings));
    const Coord y_mid = static_cast<Coord>((y_top + y_bot) / 2);
    const Coord lane_top = static_cast<Coord>(y_top + ((i == 0) ? 1 : 0));
    const Dim lane_h = (y_bot > lane_top) ? static_cast<Dim>(y_bot - lane_top) : 1;

    const uint8_t amp = visual_amp_[i];
    const bool is_vib = (amp >= 6U);

    // Clear ONLY this single string's horizontal strip (three small background pieces, no full-screen flash)
    if (hole_x > str_x0) {
        painter.fill_rectangle({str_x0, lane_top, static_cast<Dim>(hole_x - str_x0), lane_h}, wood_bg);
    }
    painter.fill_rectangle({hole_x, lane_top, hole_w, lane_h}, soundhole_bg);
    painter.fill_rectangle({hole_x, lane_top, 1, lane_h}, hole_rim);
    painter.fill_rectangle({static_cast<Coord>(hole_x + hole_w), lane_top, 1, lane_h}, hole_rim);
    const Coord after_hole = static_cast<Coord>(hole_x + hole_w + 1);
    if (str_x1 > after_hole) {
        painter.fill_rectangle({after_hole, lane_top, static_cast<Dim>(str_x1 - after_hole), lane_h}, wood_bg);
    }

    if (draw_badge) {
        if (i > 0) {
            painter.fill_rectangle({r.left(), y_top, 32, 1}, Color(48, 34, 24));
        }
        const bool is_sel = has_focus() && (i == selected_string_);
        const Color badge_bg = is_sel ? Color::dark_blue() : (is_vib ? Color(64, 42, 18) : wood_bg);
        const Color badge_fg = is_vib ? Color::yellow() : (is_sel ? Color::white() : Color(210, 185, 145));
        painter.fill_rectangle({r.left() + 1, static_cast<Coord>(y_top + 1), 30, static_cast<Dim>(y_bot - y_top - 2)}, badge_bg);

        if (scale_) {
            const Style st_note{style().font, badge_bg, badge_fg};
            painter.draw_string({r.left() + 3, static_cast<Coord>(y_mid - 8)}, st_note, scale_->note_names[i]);
        }
    }

    // String thickness: bass strings thicker (3 px -> 1 px)
    const Dim thick = (i < 2) ? 3 : ((i < 5) ? 2 : 1);
    const Color str_col = is_vib
                              ? Color(255, static_cast<uint8_t>(185 + (amp / 2 > 70 ? 70 : amp / 2)), 90)
                              : ((i < 4) ? Color(205, 155, 85) : Color(210, 215, 225));

    if (!is_vib) {
        painter.fill_rectangle({str_x0, static_cast<Coord>(y_mid - thick / 2), str_w, thick}, str_col);
    } else {
        const int32_t max_disp = ((y_bot - y_top) / 2) - 2;
        const int32_t disp = (max_disp * static_cast<int32_t>(amp)) / 125;
        const int32_t osc = kSin16[(phase_ + i * 3U) & 15U];
        constexpr int32_t kSegs = 10;
        Point prev_pt{str_x0, y_mid};
        for (int32_t seg = 1; seg <= kSegs; ++seg) {
            const Coord px = static_cast<Coord>(str_x0 + (str_w * seg) / kSegs);
            const int32_t env_s = kSin16[(seg * 8) / kSegs];
            const int32_t dy = (disp * osc * env_s) / (127 * 127);
            Point cur_pt{px, static_cast<Coord>(y_mid + dy)};
            painter.draw_line(prev_pt, cur_pt, str_col);
            if (thick >= 2) {
                painter.draw_line({prev_pt.x(), static_cast<Coord>(prev_pt.y() + 1)},
                                  {cur_pt.x(), static_cast<Coord>(cur_pt.y() + 1)},
                                  str_col);
            }
            prev_pt = cur_pt;
        }
    }
}

void StringBoardWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Color wood_bg(24, 16, 12);
    const Color nut_col(160, 145, 120);
    const Color bridge_col(140, 95, 55);

    const bool do_full = full_redraw_ || (dirty_mask_ == 0U);
    const uint8_t mask = do_full ? 0xFFU : dirty_mask_;
    full_redraw_ = false;
    dirty_mask_ = 0U;

    if (do_full) {
        // Draw static borders/nut/bridge/margins once (never cleared during string animation)
        const Coord str_x0 = static_cast<Coord>(r.left() + 34);
        const Coord str_x1 = static_cast<Coord>(r.right() - 8);
        painter.fill_rectangle({r.left(), r.top(), r.width(), 1}, Color(90, 62, 36));
        painter.fill_rectangle({r.left(), static_cast<Coord>(r.top() + 1), 32, static_cast<Dim>(r.height() - 1)}, wood_bg);
        painter.fill_rectangle({static_cast<Coord>(str_x0 - 2), r.top(), 2, r.height()}, nut_col);
        painter.fill_rectangle({str_x1, r.top(), 3, r.height()}, bridge_col);
        if (r.right() > str_x1 + 3) {
            painter.fill_rectangle({static_cast<Coord>(str_x1 + 3), r.top(), static_cast<Dim>(r.right() - (str_x1 + 3)), r.height()}, wood_bg);
        }
    }

    for (size_t i = 0; i < KsSynthIPC::kNumStrings; ++i) {
        if ((mask & (1U << i)) == 0U) continue;
        const bool was_vib = (prev_drawn_amp_[i] >= 6U);
        const bool is_vib = (visual_amp_[i] >= 6U);
        const bool need_badge = do_full || (was_vib != is_vib) || (i == selected_string_);
        draw_string_lane(painter, i, need_badge);
        prev_drawn_amp_[i] = visual_amp_[i];
    }
}

bool StringBoardWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start) {
        focus();
        const int8_t idx = y_to_string(event.point.y());
        if (idx >= 0 && idx != last_touch_string_) {
            last_touch_string_ = idx;
            trigger_string(static_cast<uint8_t>(idx), 92U, x_to_pluck_pos(event.point.x()));
        }
        return true;
    }

    if (event.type == TouchEvent::Type::Move) {
        const int8_t idx = y_to_string(event.point.y());
        if (idx >= 0 && idx != last_touch_string_) {
            const uint8_t ppos = x_to_pluck_pos(event.point.x());
            if (last_touch_string_ < 0) {
                trigger_string(static_cast<uint8_t>(idx), 85U, ppos);
            } else {
                // Pluck every string crossed during fast finger strums!
                const int8_t step = (idx > last_touch_string_) ? 1 : -1;
                for (int8_t s = static_cast<int8_t>(last_touch_string_ + step);
                     s != static_cast<int8_t>(idx + step);
                     s = static_cast<int8_t>(s + step)) {
                    trigger_string(static_cast<uint8_t>(s), 88U, ppos);
                }
            }
            last_touch_string_ = idx;
        }
        return true;
    }

    if (event.type == TouchEvent::Type::End) {
        last_touch_string_ = -1;
        return true;
    }

    return false;
}

bool StringBoardWidget::on_key(KeyEvent event) {
    if (event == KeyEvent::Down) {
        if (static_cast<size_t>(selected_string_) + 1U < KsSynthIPC::kNumStrings) {
            ++selected_string_;
            trigger_string(selected_string_, 85U, 45U);
        }
        return true;
    }
    if (event == KeyEvent::Up) {
        if (selected_string_ > 0) {
            --selected_string_;
            trigger_string(selected_string_, 85U, 45U);
            return true;
        }
        return false;  // Release focus upward to top controls
    }
    if (event == KeyEvent::Select) {
        trigger_string(selected_string_, 95U, 45U);
        return true;
    }
    if (event == KeyEvent::Right) {
        if (on_strum_all) on_strum_all();
        return true;
    }
    return false;
}

bool StringBoardWidget::on_encoder(EncoderEvent delta) {
    if (delta == 0) return false;
    int32_t next = static_cast<int32_t>(selected_string_) + ((delta > 0) ? 1 : -1);
    if (next < 0) next = 0;
    if (next >= static_cast<int32_t>(KsSynthIPC::kNumStrings)) next = static_cast<int32_t>(KsSynthIPC::kNumStrings - 1);
    selected_string_ = static_cast<uint8_t>(next);
    trigger_string(selected_string_, 88U, 45U);
    return true;
}

/* KsSynthView *************************************************************/

KsSynthView::KsSynthView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    // Dynamic layout for any PortaPack screen resolution (240x320, 320x240, etc.)
    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);

    bar_audio.set_parent_rect({114, 6, static_cast<Dim>(sw > 126 ? (sw - 118) : 16), 10});

    const Coord btn_w = static_cast<Coord>((sw > 236) ? 68 : ((sw - 106) / 2));
    btn_strum.set_parent_rect({static_cast<Coord>(sw - 2 * btn_w - 8), 20, btn_w, 20});
    btn_mute.set_parent_rect({static_cast<Coord>(sw - btn_w - 4), 20, btn_w, 20});

    const Coord board_y = 44;
    const Coord status_h = 18;
    const Coord board_h = (sh > board_y + status_h + 64) ? static_cast<Coord>(sh - board_y - status_h) : 80;
    board_.set_parent_rect({0, board_y, sw, board_h});
    text_status.set_parent_rect({4, static_cast<Coord>(sh - 16), static_cast<Dim>(sw - 8), 16});

    add_children({
        &label_vol,
        &field_volume,
        &field_inst,
        &bar_audio,
        &field_scale,
        &field_decay,
        &btn_strum,
        &btn_mute,
        &board_,
        &text_status,
    });

    field_inst.set_selected_index(0);   // Guitar
    field_scale.set_selected_index(0);  // C Maj Harp
    field_decay.set_selected_index(1);  // Medium decay
    board_.set_scale(&kScales[0]);

    field_inst.on_change = [this](size_t, OptionsField::value_t v) {
        ipc_.instrument = static_cast<uint8_t>(v);
    };

    field_decay.on_change = [this](size_t, OptionsField::value_t v) {
        ipc_.decay_mode = static_cast<uint8_t>(v);
    };

    field_scale.on_change = [this](size_t idx, OptionsField::value_t) {
        if (idx < kScaleCount) {
            scale_idx_ = idx;
            board_.set_scale(&kScales[scale_idx_]);
            start_strum();
        }
    };

    btn_strum.on_select = [this](Button&) {
        start_strum();
    };

    btn_mute.on_select = [this](Button&) {
        palm_mute_all();
    };

    board_.on_pluck = [this](uint8_t voice, uint8_t velocity, uint8_t pluck_pos) {
        enqueue_pluck(voice, velocity, pluck_pos);
    };

    board_.on_strum_all = [this]() {
        start_strum();
    };

    // Launch embedded Cortex-M4 Karplus-Strong synthesizer + 24 kHz stereo audio
    ipc_ = {};
    ipc_.instrument = KsSynthIPC::kInstGuitar;
    ipc_.decay_mode = 1U;

    if (!baseband::run_image(ipc_)) {
        bb_ok_ = false;
        text_status.set_style(Theme::getInstance()->fg_red);
        text_status.set("BB ERR: KS synth failed");
        return;
    }

    bb_ok_ = true;
    audio::set_rate(audio::Rate::Hz_24000);
    audio::output::start();

    text_status.set_style(Theme::getInstance()->fg_green);
    text_status.set("Tap/drag strings  L=Warm R=Br");
}

KsSynthView::~KsSynthView() {
    if (bb_ok_) {
        baseband::shutdown();
    }
    audio::output::stop();
    Theme::destroy();
}

void KsSynthView::focus() {
    board_.focus();
}

void KsSynthView::enqueue_pluck(uint8_t voice, uint8_t velocity, uint8_t pluck_pos) {
    if (!bb_ok_ || voice >= KsSynthIPC::kNumStrings) return;
    const uint32_t next_head = ipc_.queue_head + 1U;
    if ((next_head - ipc_.queue_tail) > KsSynthIPC::kQueueSize) {
        return;  // Queue full
    }
    const uint32_t slot = ipc_.queue_head & (KsSynthIPC::kQueueSize - 1U);
    ipc_.queue[slot] = {
        kScales[scale_idx_].freq_x10[voice],
        voice,
        velocity,
        pluck_pos,
        {0, 0, 0},
    };
    ipc_.queue_head = next_head;
}

void KsSynthView::start_strum() {
    strum_active_ = true;
    strum_step_ = 0;
    strum_tick_ = 0;
    strum_down_ = !strum_down_;  // Alternate downstroke / upstroke like a real guitarist
}

void KsSynthView::palm_mute_all() {
    strum_active_ = false;
    if (bb_ok_) {
        ipc_.mute_seq = ipc_.mute_seq + 1U;
    }
}

void KsSynthView::on_framesync() {
    if (!bb_ok_) return;

    // Staggered realistic strum (~33 ms per string at 60 Hz framesync)
    if (strum_active_) {
        if (strum_tick_ == 0) {
            const uint8_t v = strum_down_
                                  ? strum_step_
                                  : static_cast<uint8_t>(KsSynthIPC::kNumStrings - 1U - strum_step_);
            enqueue_pluck(v, 90U, 42U);
            if (++strum_step_ >= KsSynthIPC::kNumStrings) {
                strum_active_ = false;
            } else {
                strum_tick_ = 2;  // 2 frames (~33 ms) between strings
            }
        } else {
            --strum_tick_;
        }
    }

    bar_audio.set_value(ipc_.audio_level);
    board_.update_telemetry(ipc_.string_env);
    board_.tick_animation();
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::KsSynthView>();
}
