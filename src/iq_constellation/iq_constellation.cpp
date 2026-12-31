// SPDX-License-Identifier: GPL-2.0-or-later

#include "iq_constellation.hpp"

#include <cstring>

using namespace portapack;

namespace ui {

namespace {

// 16-level CRT P31 phosphor density color LUT:
// 0 = background, 1..4 = fading emerald tail, 5..10 = bright scope green/cyan,
// 11..15 = hot yellow-white where constellation clouds stack densely.
constexpr Color kPhosphorLUT[16] = {
    Color(4, 10, 10),     // 0: deep CRT dark
    Color(0, 40, 16),     // 1: dim afterglow
    Color(0, 68, 24),     // 2
    Color(0, 96, 32),     // 3
    Color(0, 128, 40),    // 4
    Color(0, 164, 52),    // 5
    Color(0, 200, 64),    // 6: single fresh hit
    Color(16, 224, 80),   // 7
    Color(32, 244, 100),  // 8
    Color(64, 255, 128),  // 9
    Color(112, 255, 152), // 10
    Color(168, 255, 140), // 11
    Color(216, 255, 128), // 12
    Color(244, 255, 168), // 13
    Color(255, 255, 212), // 14
    Color(255, 255, 255), // 15: hot dense constellation core
};

constexpr Color kBgColor(4, 10, 10);
constexpr Color kAxisColor(28, 56, 56);
constexpr Color kTickColor(56, 96, 96);
constexpr Color kCircleOuterColor(34, 72, 72);
constexpr Color kCircleInnerColor(20, 44, 44);
constexpr Color kDiagColor(16, 34, 34);
constexpr Color kBorderColor(64, 112, 112);
constexpr Color kBorderFrozenColor(220, 180, 40);

uint32_t int_sqrt(uint32_t n) {
    uint32_t r = 0;
    uint32_t bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0U) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

}  // namespace

/* ConstellationWidget *****************************************************/

uint8_t ConstellationWidget::phosphor_[ConstellationWidget::kMaxPhosphorBytes]{};
int16_t ConstellationWidget::outer_x_[ConstellationWidget::kMaxGrid]{};
int16_t ConstellationWidget::inner_x_[ConstellationWidget::kMaxGrid]{};

ConstellationWidget::ConstellationWidget(Rect parent_rect)
    : Widget{parent_rect} {
}

ConstellationWidget::~ConstellationWidget() = default;

void ConstellationWidget::configure_scope(Rect parent_rect, Dim desired_grid) {
    set_parent_rect(parent_rect);

    Dim sz = (desired_grid > kMaxGrid) ? kMaxGrid : desired_grid;
    if (sz < 64) sz = 64;
    sz = static_cast<Dim>(sz & ~1);

    grid_size_ = sz;
    phosphor_bytes_ = (static_cast<size_t>(sz) * static_cast<size_t>(sz)) >> 1;
    std::memset(phosphor_, 0, phosphor_bytes_);
    build_circle_lut();

    border_dirty_ = true;
    set_dirty();
}

void ConstellationWidget::build_circle_lut() {
    const int32_t mid = static_cast<int32_t>(grid_size_) / 2;
    // Unit circle at radius 100/128 of half-width so +/-100 sits cleanly on the outer ring
    const int32_t r_outer = (mid * 100) / 128;
    const int32_t r_inner = r_outer / 2;
    const int32_t r_out_sq = r_outer * r_outer;
    const int32_t r_in_sq = r_inner * r_inner;

    for (Dim y = 0; y < grid_size_; ++y) {
        const int32_t dy = static_cast<int32_t>(y) - mid;
        const int32_t dy2 = dy * dy;

        if (dy2 <= r_out_sq) {
            outer_x_[y] = static_cast<int16_t>(int_sqrt(static_cast<uint32_t>(r_out_sq - dy2)));
        } else {
            outer_x_[y] = -1;
        }

        if (dy2 <= r_in_sq) {
            inner_x_[y] = static_cast<int16_t>(int_sqrt(static_cast<uint32_t>(r_in_sq - dy2)));
        } else {
            inner_x_[y] = -1;
        }
    }
}

void ConstellationWidget::clear() {
    if (phosphor_bytes_ > 0) {
        std::memset(phosphor_, 0, phosphor_bytes_);
    }
    set_dirty();
}

void ConstellationWidget::set_frozen(bool frozen) {
    if (frozen_ != frozen) {
        frozen_ = frozen;
        border_dirty_ = true;
        set_dirty();
    }
}

inline void ConstellationWidget::add_pixel(int32_t x, int32_t y, uint8_t boost) {
    if (x < 0 || y < 0 || x >= grid_size_ || y >= grid_size_) return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(grid_size_) + static_cast<size_t>(x)) >> 1;
    uint8_t byte = phosphor_[idx];
    if ((x & 1) == 0) {
        uint8_t v = static_cast<uint8_t>((byte & 0x0FU) + boost);
        if (v > 15U) v = 15U;
        phosphor_[idx] = static_cast<uint8_t>((byte & 0xF0U) | v);
    } else {
        uint8_t v = static_cast<uint8_t>((byte >> 4) + boost);
        if (v > 15U) v = 15U;
        phosphor_[idx] = static_cast<uint8_t>((byte & 0x0FU) | (v << 4));
    }
}

void ConstellationWidget::draw_vec_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t boost) {
    int32_t dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int32_t sx = (x0 < x1) ? 1 : -1;
    int32_t dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
    int32_t sy = (y0 < y1) ? 1 : -1;
    int32_t err = dx + dy;

    // Limit extreme spikes to keep M0 loop strictly bounded
    int32_t steps = 0;
    while (steps++ < kMaxGrid) {
        add_pixel(x0, y0, boost);
        if (x0 == x1 && y0 == y1) break;
        const int32_t e2 = err << 1;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void ConstellationWidget::decay_phosphor(uint8_t trail_mode) {
    if (phosphor_bytes_ == 0) return;

    if (trail_mode == kTrailOff) {
        std::memset(phosphor_, 0, phosphor_bytes_);
        return;
    }
    if (trail_mode == kTrailInf) {
        return;
    }

    uint8_t step = 2U;
    if (trail_mode == kTrailFast) {
        step = 4U;
    } else if (trail_mode == kTrailMed) {
        step = 2U;
    } else {
        // kTrailLong: decay by 1 every 2nd frame (~1.5s silky CRT persistence)
        if ((++decay_tick_ & 1U) != 0U) return;
        step = 1U;
    }

    uint8_t* p = phosphor_;
    for (size_t i = 0; i < phosphor_bytes_; ++i) {
        const uint8_t b = p[i];
        if (b == 0U) continue;
        uint8_t lo = b & 0x0FU;
        uint8_t hi = b >> 4;
        lo = (lo > step) ? static_cast<uint8_t>(lo - step) : 0U;
        hi = (hi > step) ? static_cast<uint8_t>(hi - step) : 0U;
        p[i] = static_cast<uint8_t>(lo | (hi << 4));
    }
}

void ConstellationWidget::push_frame(const IqPoint* pts, size_t count, bool vector_mode, uint8_t trail_mode) {
    if (grid_size_ == 0 || frozen_ || !pts || count == 0) return;

    decay_phosphor(trail_mode);

    const int32_t mid = static_cast<int32_t>(grid_size_) / 2;
    const int32_t half = mid - 2;

    if (vector_mode) {
        int32_t prev_x = mid + (static_cast<int32_t>(pts[0].i) * half) / 128;
        int32_t prev_y = mid - (static_cast<int32_t>(pts[0].q) * half) / 128;
        add_pixel(prev_x, prev_y, 6U);

        for (size_t k = 1; k < count; ++k) {
            const int32_t px = mid + (static_cast<int32_t>(pts[k].i) * half) / 128;
            const int32_t py = mid - (static_cast<int32_t>(pts[k].q) * half) / 128;
            draw_vec_line(prev_x, prev_y, px, py, 3U);
            add_pixel(px, py, 4U);
            prev_x = px;
            prev_y = py;
        }
    } else {
        for (size_t k = 0; k < count; ++k) {
            const int32_t px = mid + (static_cast<int32_t>(pts[k].i) * half) / 128;
            const int32_t py = mid - (static_cast<int32_t>(pts[k].q) * half) / 128;
            add_pixel(px, py, 6U);
        }
    }

    set_dirty();
}

void ConstellationWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    if (grid_size_ == 0) {
        painter.fill_rectangle(r, kBgColor);
        return;
    }

    const Coord ox = static_cast<Coord>(r.left() + (r.width() - grid_size_) / 2);
    const Coord oy = static_cast<Coord>(r.top() + (r.height() - grid_size_) / 2);

    // Draw 1px scope frame outside the active grid
    const Color bcol = frozen_ ? kBorderFrozenColor : kBorderColor;
    painter.draw_rectangle(
        {static_cast<Coord>(ox - 1), static_cast<Coord>(oy - 1),
         static_cast<Dim>(grid_size_ + 2), static_cast<Dim>(grid_size_ + 2)},
        bcol);
    border_dirty_ = false;

    const int32_t mid = static_cast<int32_t>(grid_size_) / 2;
    const size_t row_bytes = static_cast<size_t>(grid_size_) >> 1;
    Color row_buf[kMaxGrid];

    for (Dim y = 0; y < grid_size_; ++y) {
        // 1. Fill background scanline
        for (Dim x = 0; x < grid_size_; ++x) {
            row_buf[x] = kBgColor;
        }

        const int32_t dy = static_cast<int32_t>(y) - mid;
        const int32_t ady = (dy < 0) ? -dy : dy;

        // 2. Stamp CRT graticule in O(1) directly into the scanline
        if (y == mid) {
            // Horizontal I axis with tick marks every 16 px
            for (Dim x = 0; x < grid_size_; ++x) {
                row_buf[x] = (((static_cast<int32_t>(x) - mid) & 15) == 0) ? kTickColor : kAxisColor;
            }
        } else {
            // Vertical Q axis + tick marks
            row_buf[mid] = ((ady & 15) == 0) ? kTickColor : kAxisColor;

            // Subtle 45-degree dashed diagonals (aligns QPSK / 8PSK quadrants)
            if ((ady & 3) == 0) {
                const int32_t d1 = mid - ady;
                const int32_t d2 = mid + ady;
                if (d1 >= 0 && d1 < grid_size_) row_buf[d1] = kDiagColor;
                if (d2 >= 0 && d2 < grid_size_) row_buf[d2] = kDiagColor;
            }
        }

        // Inner 0.5 radius circle (connect horizontal arcs near top/bottom poles)
        const int16_t ri = inner_x_[y];
        if (ri >= 0) {
            int16_t ri_next = (y + 1 < grid_size_) ? inner_x_[y + 1] : -1;
            int16_t ri_prev = (y > 0) ? inner_x_[y - 1] : -1;
            int16_t ri_min = ri;
            if (ri_next >= 0 && ri_next < ri_min) ri_min = ri_next;
            if (ri_prev >= 0 && ri_prev < ri_min) ri_min = ri_prev;
            if (ri_next < 0 || ri_prev < 0) ri_min = 0;
            for (int32_t dx = ri_min; dx <= ri; ++dx) {
                if (mid - dx >= 0) row_buf[mid - dx] = kCircleInnerColor;
                if (mid + dx < grid_size_) row_buf[mid + dx] = kCircleInnerColor;
            }
        }

        // Outer unit circle
        const int16_t ro = outer_x_[y];
        if (ro >= 0) {
            int16_t ro_next = (y + 1 < grid_size_) ? outer_x_[y + 1] : -1;
            int16_t ro_prev = (y > 0) ? outer_x_[y - 1] : -1;
            int16_t ro_min = ro;
            if (ro_next >= 0 && ro_next < ro_min) ro_min = ro_next;
            if (ro_prev >= 0 && ro_prev < ro_min) ro_min = ro_prev;
            if (ro_next < 0 || ro_prev < 0) ro_min = 0;
            for (int32_t dx = ro_min; dx <= ro; ++dx) {
                if (mid - dx >= 0) row_buf[mid - dx] = kCircleOuterColor;
                if (mid + dx < grid_size_) row_buf[mid + dx] = kCircleOuterColor;
            }
        }

        // 3. Overlay tiny crisp 3x5 axis markers ("Q" at top, "I" at right) directly into scanline (zero flicker)
        constexpr Color kLabelColor(96, 176, 176);
        if (y >= 3 && y <= 7) {
            static constexpr uint8_t kGlyphQ[5] = {0b010, 0b101, 0b101, 0b111, 0b011};
            const uint8_t bits = kGlyphQ[y - 3];
            for (int32_t gx = 0; gx < 3; ++gx) {
                if ((bits & (1U << (2 - gx))) && (mid + 4 + gx < grid_size_)) {
                    row_buf[mid + 4 + gx] = kLabelColor;
                }
            }
        }
        if (y >= mid - 8 && y <= mid - 4) {
            static constexpr uint8_t kGlyphI[5] = {0b111, 0b010, 0b010, 0b010, 0b111};
            const uint8_t bits = kGlyphI[y - (mid - 8)];
            const int32_t ix0 = static_cast<int32_t>(grid_size_) - 7;
            for (int32_t gx = 0; gx < 3; ++gx) {
                if ((bits & (1U << (2 - gx))) && (ix0 + gx >= 0) && (ix0 + gx < grid_size_)) {
                    row_buf[ix0 + gx] = kLabelColor;
                }
            }
        }

        // 4. Overlay non-zero phosphor pixels (fast skip over zero bytes!)
        const uint8_t* prow = phosphor_ + static_cast<size_t>(y) * row_bytes;
        for (size_t bx = 0; bx < row_bytes; ++bx) {
            const uint8_t b = prow[bx];
            if (b == 0U) continue;
            const uint8_t lo = b & 0x0FU;
            const uint8_t hi = b >> 4;
            const Dim px = static_cast<Dim>(bx << 1);
            if (lo != 0U) row_buf[px] = kPhosphorLUT[lo];
            if (hi != 0U) row_buf[px + 1] = kPhosphorLUT[hi];
        }

        // 5. Blit complete scanline in one atomic LCD write (ZERO flicker!)
        painter.draw_pixels({ox, static_cast<Coord>(oy + y), grid_size_, 1}, row_buf, grid_size_);
    }
}

bool ConstellationWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start) {
        if (on_tap) on_tap();
        return true;
    }
    return false;
}

/* IqConstellationView *****************************************************/

IqConstellationIPC IqConstellationView::ipc_{};

IqConstellationView::IqConstellationView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord scope_top = 60;
    const Coord scope_bottom = static_cast<Coord>(UI_POS_Y_BOTTOM(2) - 4);
    const Dim avail_w = (sw > 12) ? static_cast<Dim>(sw - 12) : 96;
    const Dim avail_h = (scope_bottom > scope_top + 64) ? static_cast<Dim>(scope_bottom - scope_top) : 96;
    Dim grid = (avail_w < avail_h) ? avail_w : avail_h;
    if (grid > 256) grid = 256;
    grid = static_cast<Dim>(grid & ~1);
    const Coord sx = static_cast<Coord>((sw - grid) / 2);
    const Coord sy = static_cast<Coord>(scope_top + (avail_h - grid) / 2);
    scope_.configure_scope({sx, sy, grid, grid}, grid);

    add_children({
        &field_frequency,
        &label_amp,
        &field_rf_amp,
        &label_lna,
        &field_lna,
        &label_vga,
        &field_vga,
        &field_step,
        &label_bw,
        &field_bw,
        &label_gain,
        &field_gain,
        &label_avg,
        &field_avg,
        &label_mode,
        &field_mode,
        &label_trail,
        &field_trail,
        &btn_clear,
        &btn_freeze,
        &bar_rf,
        &scope_,
        &text_stats,
        &text_shape,
    });

    text_stats.set_style(Theme::getInstance()->fg_light);
    text_shape.set_style(Theme::getInstance()->fg_cyan);

    // Defaults: 103.3 MHz, 100 kHz step, 200 kHz BW (instant FM circle!), Auto gain, Med CRT trail
    field_frequency.set_step(100'000LL);
    field_frequency.set_value(kDefaultFrequencyHz);
    field_frequency.updated = [this](rf::Frequency) {
        scope_.clear();
    };

    field_step.set_by_value(100'000);
    field_bw.set_by_value(IqConstellationIPC::kBw200k);
    field_gain.set_by_value(IqConstellationIPC::kGainAuto);
    field_avg.set_by_value(1);
    field_mode.set_by_value(0);
    field_trail.set_by_value(ConstellationWidget::kTrailMed);

    field_step.on_change = [this](size_t, OptionsField::value_t v) {
        field_frequency.set_step(static_cast<rf::Frequency>(v));
    };

    field_bw.on_change = [this](size_t, OptionsField::value_t v) {
        bw_index_ = static_cast<uint8_t>(v);
        scope_.clear();
        push_baseband_config();
    };

    field_gain.on_change = [this](size_t, OptionsField::value_t v) {
        gain_mode_ = static_cast<uint8_t>(v);
        scope_.clear();
        push_baseband_config();
    };

    field_avg.on_change = [this](size_t, OptionsField::value_t v) {
        avg_count_ = static_cast<uint8_t>(v);
        scope_.clear();
        push_baseband_config();
    };

    field_mode.on_change = [this](size_t, OptionsField::value_t v) {
        vector_mode_ = (v != 0);
        scope_.clear();
        push_baseband_config();
    };

    field_trail.on_change = [this](size_t, OptionsField::value_t v) {
        trail_mode_ = static_cast<uint8_t>(v);
        if (trail_mode_ == ConstellationWidget::kTrailOff) {
            scope_.clear();
        }
    };

    btn_clear.on_select = [this](Button&) {
        scope_.clear();
    };

    btn_freeze.on_select = [this](Button&) {
        toggle_freeze();
    };

    scope_.on_tap = [this]() {
        scope_.clear();
    };

    // Launch embedded Cortex-M4 I/Q channelizer & enable RX with -fs/4 DC-spike rejection
    ipc_ = {};
    ipc_.bw_index = bw_index_;
    ipc_.gain_mode = gain_mode_;
    ipc_.avg_count = avg_count_;
    ipc_.vector_mode = vector_mode_ ? 1U : 0U;
    ipc_.config_seq = 1U;

    if (!baseband::run_image(ipc_)) {
        bb_ok_ = false;
        text_shape.set_style(Theme::getInstance()->fg_red);
        text_shape.set("BB ERROR");
        text_stats.set("Baseband failed");
        return;
    }

    bb_ok_ = true;
    receiver_model.set_use_quarter_rate_offset(true);
    receiver_model.set_sampling_rate(IqConstellationIPC::kBasebandSampleRate);
    receiver_model.set_baseband_bandwidth(kHardwareBandwidthHz);
    receiver_model.set_target_frequency(kDefaultFrequencyHz);
    if (!receiver_model.enable()) {
        text_shape.set_style(Theme::getInstance()->fg_red);
        text_shape.set("RX ERROR");
    } else {
        text_shape.set_style(Theme::getInstance()->fg_green);
        text_shape.set("LIVE XY");
    }
}

IqConstellationView::~IqConstellationView() {
    receiver_model.disable();
    if (bb_ok_) {
        baseband::shutdown();
    }
    Theme::destroy();
}

void IqConstellationView::focus() {
    field_frequency.focus();
}

void IqConstellationView::push_baseband_config() {
    if (!bb_ok_) return;
    ipc_.bw_index = bw_index_;
    ipc_.gain_mode = gain_mode_;
    ipc_.avg_count = avg_count_;
    ipc_.vector_mode = vector_mode_ ? 1U : 0U;
    ipc_.config_seq = ipc_.config_seq + 1U;
    baseband::signal();
}

void IqConstellationView::toggle_freeze() {
    frozen_ = !frozen_;
    btn_freeze.set_text(frozen_ ? "Run" : "Frz");
    scope_.set_frozen(frozen_);
    last_shape_code_ = 255U;
    if (frozen_) {
        text_shape.set_style(Theme::getInstance()->fg_yellow);
        text_shape.set("FROZEN");
    }
}

void IqConstellationView::update_telemetry_text() {
    bar_rf.set_value(ipc_.rf_level);

    // Throttle numeric text to ~5 Hz and only redraw when values actually change
    if ((++stats_div_ & 3U) == 0U) {
        const uint8_t pk = ipc_.peak_pct;
        const uint8_t sp = ipc_.spread_pct;
        if (pk != last_pk_ || sp != last_sp_) {
            last_pk_ = pk;
            last_sp_ = sp;
            text_stats.set(
                "Pk:" + to_string_dec_uint(pk, 3) +
                "% Sp:" + to_string_dec_uint(sp, 2) + "%");
        }
    }

    if (frozen_) {
        return;
    }

    uint8_t shape_code = 0U;
    if (ipc_.clipped) {
        shape_code = 1U;
    } else if (ipc_.rf_level < 4U) {
        shape_code = 2U;
    } else if (ipc_.spread_pct < 18U) {
        shape_code = 3U;
    } else if (ipc_.spread_pct < 36U) {
        shape_code = 4U;
    } else {
        shape_code = 5U;
    }

    if (shape_code != last_shape_code_) {
        last_shape_code_ = shape_code;
        switch (shape_code) {
            case 1U:
                text_shape.set_style(Theme::getInstance()->fg_red);
                text_shape.set("ADC CLIP!");
                break;
            case 2U:
                text_shape.set_style(Theme::getInstance()->fg_light);
                text_shape.set("NOISE");
                break;
            case 3U:
                text_shape.set_style(Theme::getInstance()->fg_green);
                text_shape.set("CONST ENV");
                break;
            case 4U:
                text_shape.set_style(Theme::getInstance()->fg_cyan);
                text_shape.set("PSK / QAM");
                break;
            default:
                text_shape.set_style(Theme::getInstance()->fg_yellow);
                text_shape.set("AM / OOK");
                break;
        }
    }
}

void IqConstellationView::on_baseband_event() {
    if (!bb_ok_) return;

    const uint32_t seq = ipc_.frame_seq;
    if (seq == last_frame_seq_) return;
    last_frame_seq_ = seq;

    if (!frozen_) {
        const uint8_t buf_idx = ipc_.ready_buf & 1U;
        scope_.push_frame(
            ipc_.frames[buf_idx],
            IqConstellationIPC::kFramePoints,
            vector_mode_,
            trail_mode_);
    }

    update_telemetry_text();
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::IqConstellationView>();
}
