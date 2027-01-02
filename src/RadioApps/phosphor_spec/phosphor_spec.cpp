// SPDX-License-Identifier: GPL-2.0-or-later

#include "phosphor_spec.hpp"

#include <cstring>

using namespace portapack;

namespace ui {

namespace {

// 3 RTSA phosphor color palettes (16 occurrence/heat levels: 0=bg, 1=rare hop, 15=persistent hot)
constexpr Color kPalettes[3][16] = {
    // 0: Persistence thermal density (black -> blue -> cyan -> green -> yellow -> red -> white)
    {
        Color(2, 4, 12),      // 0: deep midnight
        Color(8, 24, 92),     // 1: fading rare hop
        Color(12, 48, 152),   // 2
        Color(16, 84, 212),   // 3: brief FHSS flash (vivid blue!)
        Color(0, 140, 244),   // 4
        Color(0, 196, 232),   // 5: bright cyan
        Color(0, 232, 176),   // 6
        Color(16, 244, 96),   // 7: emerald green
        Color(96, 252, 32),   // 8
        Color(184, 255, 0),   // 9: lime-yellow
        Color(248, 240, 0),   // 10: bright yellow
        Color(255, 184, 0),   // 11: amber
        Color(255, 112, 0),   // 12: hot orange
        Color(255, 44, 0),    // 13: blazing red
        Color(255, 128, 112), // 14
        Color(255, 255, 255), // 15: white-hot continuous carrier
    },
    // 1: Thermal Fire / Plasma (black -> indigo -> magenta -> crimson -> orange -> yellow -> white)
    {
        Color(4, 2, 10),
        Color(32, 8, 64),
        Color(68, 12, 108),
        Color(112, 16, 128),
        Color(156, 20, 104),
        Color(196, 24, 68),
        Color(224, 40, 28),
        Color(244, 72, 8),
        Color(255, 108, 0),
        Color(255, 144, 0),
        Color(255, 180, 12),
        Color(255, 212, 40),
        Color(255, 236, 92),
        Color(255, 248, 152),
        Color(255, 255, 212),
        Color(255, 255, 255),
    },
    // 2: P31 Green CRT Phosphor (black -> dark emerald -> bright neon green -> white)
    {
        Color(2, 8, 4),
        Color(0, 36, 14),
        Color(0, 56, 20),
        Color(0, 80, 28),
        Color(0, 108, 36),
        Color(0, 138, 44),
        Color(0, 170, 54),
        Color(8, 202, 66),
        Color(24, 228, 84),
        Color(48, 246, 108),
        Color(88, 255, 136),
        Color(136, 255, 160),
        Color(184, 255, 184),
        Color(220, 255, 212),
        Color(240, 255, 236),
        Color(255, 255, 255),
    },
};

constexpr Color kGridColor(22, 34, 48);
constexpr Color kCenterGridColor(38, 56, 76);
constexpr Color kPeakLineColor(255, 244, 168);
constexpr Color kMarkerLineColor(220, 248, 255);
constexpr Color kBorderColor(56, 84, 112);
constexpr Color kBorderFrozenColor(232, 188, 40);

struct SpanConfig {
    uint32_t span_hz;
    uint32_t adc_rate_hz;
    uint32_t lpf_bw_hz;
    bool use_fs4;
};

constexpr SpanConfig kSpanConfigs[6] = {
    {20'000'000U, 20'000'000U, 15'000'000U, false},  // 20M
    {10'000'000U, 10'000'000U, 7'500'000U, false},   // 10M
    {5'000'000U, 5'000'000U, 3'500'000U, false},     // 5M
    {2'500'000U, 2'500'000U, 1'750'000U, false},     // 2.5M
    {1'000'000U, 4'000'000U, 1'750'000U, true},      // 1M (4M / 4 FS4)
    {500'000U, 4'000'000U, 1'750'000U, true},        // 500k (4M / 8 FS4)
};

}  // namespace

/* PhosphorCanvasWidget *********************************************************/

uint8_t PhosphorCanvasWidget::phosphor_[PhosphorCanvasWidget::kRows][PhosphorCanvasWidget::kBins / 2U]{};
uint8_t PhosphorCanvasWidget::peak_row_[PhosphorCanvasWidget::kBins]{};
uint8_t PhosphorCanvasWidget::peak_val_u8_[PhosphorCanvasWidget::kBins]{};
uint8_t PhosphorCanvasWidget::x_to_bin_[PhosphorCanvasWidget::kMaxScreenW]{};

PhosphorCanvasWidget::PhosphorCanvasWidget(Rect parent_rect)
    : Widget{parent_rect} {
    clear();
}

void PhosphorCanvasWidget::configure_rect(Rect parent_rect) {
    set_parent_rect(parent_rect);
    disp_w_ = (parent_rect.width() > kMaxScreenW) ? kMaxScreenW : parent_rect.width();
    if (disp_w_ < 32) disp_w_ = 32;
    disp_h_ = (parent_rect.height() > 32) ? parent_rect.height() : 32;

    // Precompute horizontal screen-pixel -> FFT-bin lookup (zero division in scanline blit!)
    for (Dim x = 0; x < disp_w_; ++x) {
        x_to_bin_[x] = static_cast<uint8_t>((static_cast<uint32_t>(x) * kBins) / static_cast<uint32_t>(disp_w_));
    }

    clear();
}

void PhosphorCanvasWidget::clear() {
    std::memset(phosphor_, 0, sizeof(phosphor_));
    std::memset(peak_row_, static_cast<uint8_t>(kRows - 1U), sizeof(peak_row_));
    std::memset(peak_val_u8_, 0, sizeof(peak_val_u8_));
    set_dirty();
}

inline void PhosphorCanvasWidget::boost_cell(uint16_t bin, int32_t row, uint8_t amount) {
    if (row < 0 || row >= static_cast<int32_t>(kRows) || bin >= kBins) return;
    uint8_t& cell = phosphor_[row][bin >> 1];
    if ((bin & 1U) == 0U) {
        uint8_t v = static_cast<uint8_t>((cell & 0x0FU) + amount);
        if (v > 15U) v = 15U;
        cell = static_cast<uint8_t>((cell & 0xF0U) | v);
    } else {
        uint8_t v = static_cast<uint8_t>((cell >> 4) + amount);
        if (v > 15U) v = 15U;
        cell = static_cast<uint8_t>((cell & 0x0FU) | (v << 4));
    }
}

void PhosphorCanvasWidget::decay_phosphor(uint8_t trail_mode) {
    if (trail_mode == kTrailInf) return;

    uint8_t step = 1U;
    if (trail_mode == kTrailFast) {
        step = 3U;
    } else if (trail_mode == kTrailMed) {
        step = 1U;
    } else {
        // kTrailLong: decay by 1 every 3rd frame (~2.5s persistence so FHSS hops linger vividly)
        if (++decay_tick_ < 3U) return;
        decay_tick_ = 0U;
        step = 1U;
    }

    uint8_t* p = &phosphor_[0][0];
    constexpr size_t kTotalBytes = sizeof(phosphor_);
    for (size_t i = 0; i < kTotalBytes; ++i) {
        const uint8_t b = p[i];
        if (b == 0U) continue;
        uint8_t lo = b & 0x0FU;
        uint8_t hi = b >> 4;
        lo = (lo > step) ? static_cast<uint8_t>(lo - step) : 0U;
        hi = (hi > step) ? static_cast<uint8_t>(hi - step) : 0U;
        p[i] = static_cast<uint8_t>(lo | (hi << 4));
    }
}

void PhosphorCanvasWidget::push_slices(
    const uint8_t slices[PhosphorSpecIPC::kSlicesPerFrame][PhosphorSpecIPC::kFftBins],
    int32_t floor_u8,
    uint8_t trail_mode) {
    if (frozen_) return;

    decay_phosphor(trail_mode);

    for (size_t s = 0; s < PhosphorSpecIPC::kSlicesPerFrame; ++s) {
        const uint8_t* row_v = slices[s];
        int32_t prev_y = -1;

        for (uint16_t b = 0; b < kBins; ++b) {
            const uint8_t val = row_v[b];
            // Map 192 u8 steps (~60 dB) onto 192 phosphor rows (0=top, 191=bottom)
            int32_t y = static_cast<int32_t>(kRows - 1U) - (static_cast<int32_t>(val) - floor_u8);
            if (y < 0) y = 0;
            if (y >= static_cast<int32_t>(kRows)) y = static_cast<int32_t>(kRows - 1U);

            if (val > peak_val_u8_[b]) {
                peak_val_u8_[b] = val;
            }
            if (static_cast<uint8_t>(y) < peak_row_[b]) {
                peak_row_[b] = static_cast<uint8_t>(y);
            }

            // Stamp this sub-slice point (+3 so even a single 100us FHSS hop pops brightly!)
            boost_cell(b, y, 3U);

            // Connect steep vertical edges smoothly like a real spectrum trace
            if (prev_y >= 0 && prev_y != y) {
                const int32_t y0 = (prev_y < y) ? (prev_y + 1) : (y + 1);
                const int32_t y1 = (prev_y < y) ? (y - 1) : (prev_y - 1);
                for (int32_t yy = y0; yy <= y1; ++yy) {
                    boost_cell(b, yy, 2U);
                }
            }
            prev_y = y;
        }
    }

    set_dirty();
}

void PhosphorCanvasWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Dim w = (disp_w_ <= r.width()) ? disp_w_ : r.width();
    const Dim h = (disp_h_ <= r.height()) ? disp_h_ : r.height();
    if (w < 8 || h < 8) return;

    const Color* const pal = kPalettes[(palette_ < 3U) ? palette_ : 0U];
    const Color bg = pal[0];
    const Color border = frozen_ ? kBorderFrozenColor : kBorderColor;

    const Dim q1 = static_cast<Dim>(w / 4);
    const Dim q2 = static_cast<Dim>(w / 2);
    const Dim q3 = static_cast<Dim>((w * 3) / 4);

    const Dim h1 = static_cast<Dim>(h / 4);
    const Dim h2 = static_cast<Dim>(h / 2);
    const Dim h3 = static_cast<Dim>((h * 3) / 4);

    int32_t marker_x = -1;
    if (marker_bin_ >= 0 && marker_bin_ < static_cast<int16_t>(kBins)) {
        marker_x = (static_cast<int32_t>(marker_bin_) * static_cast<int32_t>(w)) / static_cast<int32_t>(kBins);
    }

    Color row_buf[kMaxScreenW];

    for (Dim sy = 0; sy < h; ++sy) {
        // Top and bottom 1px frame border directly in scanline (zero flicker)
        if (sy == 0 || sy == h - 1) {
            for (Dim x = 0; x < w; ++x) row_buf[x] = border;
            painter.draw_pixels({r.left(), static_cast<Coord>(r.top() + sy), w, 1}, row_buf, w);
            continue;
        }

        const uint16_t py = static_cast<uint16_t>((static_cast<uint32_t>(sy) * kRows) / static_cast<uint32_t>(h));
        const uint8_t* const prow = phosphor_[py];

        const bool is_hgrid = (sy == h1 || sy == h2 || sy == h3);

        for (Dim x = 0; x < w; ++x) {
            const uint8_t b = x_to_bin_[x];
            const uint8_t packed = prow[b >> 1];
            const uint8_t lvl = ((b & 1U) == 0U) ? (packed & 0x0FU) : (packed >> 4);

            if (lvl != 0U) {
                row_buf[x] = pal[lvl];
            } else if (x == q2) {
                row_buf[x] = kCenterGridColor;
            } else if (is_hgrid || x == q1 || x == q3) {
                row_buf[x] = ((x & 1) == 0 || (sy & 1) == 0) ? kGridColor : bg;
            } else {
                row_buf[x] = bg;
            }

            // Optional crisp Max-Hold ceiling envelope
            if (show_peak_ && peak_row_[b] == py && peak_row_[b] < kRows - 2U) {
                row_buf[x] = kPeakLineColor;
            }
        }

        // Optional touch marker hairline
        if (marker_x >= 1 && marker_x < static_cast<int32_t>(w - 1) && ((sy & 1) == 0)) {
            row_buf[marker_x] = kMarkerLineColor;
        }

        row_buf[0] = border;
        row_buf[w - 1] = border;

        // Atomic scanline blit -> 100% flicker-free!
        painter.draw_pixels({r.left(), static_cast<Coord>(r.top() + sy), w, 1}, row_buf, w);
    }
}

bool PhosphorCanvasWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start || event.type == TouchEvent::Type::Move) {
        const Rect r = screen_rect();
        if (r.width() <= 0) return false;
        int32_t rel = event.point.x() - r.left();
        if (rel < 0) rel = 0;
        if (rel >= r.width()) rel = r.width() - 1;
        const int16_t bin = static_cast<int16_t>((rel * static_cast<int32_t>(kBins)) / r.width());
        if (bin != marker_bin_) {
            marker_bin_ = bin;
            set_dirty();
            if (on_marker_changed) on_marker_changed(marker_bin_);
        }
        return true;
    }
    return false;
}

/* PhosphorSpecView *********************************************************/

PhosphorSpecIPC PhosphorSpecView::ipc_{};

PhosphorSpecView::PhosphorSpecView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    // Dynamically size the persistence spectrum canvas between top controls and bottom frequency scale
    // Works natively on both PortaPack (240x320) and PortaRF (320x480) via UI_POS_* macros.
    const Coord top_y = 58;
    const Coord bottom_y = static_cast<Coord>(UI_POS_Y_BOTTOM(3) - 2);
    const Dim canvas_h = (bottom_y > top_y + 64) ? static_cast<Dim>(bottom_y - top_y) : 128;
    canvas_.configure_rect({0, top_y, static_cast<Dim>(UI_POS_MAXWIDTH), canvas_h});

    add_children({
        &field_frequency,
        &label_amp,
        &field_rf_amp,
        &label_lna,
        &field_lna,
        &label_vga,
        &field_vga,
        &field_step,
        &label_span,
        &field_span,
        &label_trail,
        &field_trail,
        &label_pal,
        &field_pal,
        &label_pk,
        &field_pk,
        &label_flr,
        &field_flr,
        &btn_clear,
        &btn_freeze,
        &text_rate,
        &canvas_,
        &text_freq_lo,
        &text_freq_mid,
        &text_freq_hi,
        &text_marker,
    });

    text_rate.set_style(Theme::getInstance()->fg_cyan);
    text_freq_lo.set_style(Theme::getInstance()->fg_light);
    text_freq_mid.set_style(Theme::getInstance()->fg_yellow);
    text_freq_hi.set_style(Theme::getInstance()->fg_light);
    text_marker.set_style(Theme::getInstance()->fg_green);

    // Default: 2440 MHz, 5 MHz step, 20 MHz span (BLE/Wi-Fi/Drone FHSS fireworks immediately!)
    field_frequency.set_step(5'000'000LL);
    field_frequency.set_value(kDefaultFrequencyHz);
    field_frequency.updated = [this](rf::Frequency) {
        canvas_.clear();
        update_freq_axis();
    };

    field_step.set_by_value(5'000'000);
    field_span.set_by_value(PhosphorSpecIPC::kSpan20M);
    field_trail.set_by_value(PhosphorCanvasWidget::kTrailMed);
    field_pal.set_by_value(PhosphorCanvasWidget::kPalHeat);
    field_pk.set_by_value(0);
    field_flr.set_by_value(0);

    field_step.on_change = [this](size_t, OptionsField::value_t v) {
        field_frequency.set_step(static_cast<rf::Frequency>(v));
    };

    field_span.on_change = [this](size_t, OptionsField::value_t v) {
        span_index_ = static_cast<uint8_t>(v);
        apply_radio_span();
        canvas_.clear();
        update_freq_axis();
    };

    field_trail.on_change = [this](size_t, OptionsField::value_t v) {
        trail_mode_ = static_cast<uint8_t>(v);
    };

    field_pal.on_change = [this](size_t, OptionsField::value_t v) {
        palette_ = static_cast<uint8_t>(v);
        canvas_.set_palette(palette_);
    };

    field_pk.on_change = [this](size_t, OptionsField::value_t v) {
        show_peak_ = (v != 0);
        canvas_.set_show_peak_hold(show_peak_);
    };

    field_flr.on_change = [this](size_t, OptionsField::value_t v) {
        floor_mode_ = static_cast<int8_t>(v);
        canvas_.clear();
    };

    btn_clear.on_select = [this](Button&) {
        canvas_.set_marker_bin(-1);
        canvas_.clear();
    };

    btn_freeze.on_select = [this](Button&) {
        toggle_freeze();
    };

    canvas_.on_marker_changed = [this](int16_t) {
        update_telemetry();
    };

    update_freq_axis();

    // Launch embedded Cortex-M4 real-time FFT engine
    ipc_ = {};
    ipc_.span_index = span_index_;
    ipc_.config_seq = 1U;

    if (!baseband::run_image(ipc_)) {
        bb_ok_ = false;
        text_rate.set_style(Theme::getInstance()->fg_red);
        text_rate.set("BB ERR");
        text_marker.set("Baseband launch failed");
        return;
    }

    bb_ok_ = true;
    const auto& cfg = kSpanConfigs[span_index_];
    receiver_model.set_use_quarter_rate_offset(cfg.use_fs4);
    receiver_model.set_sampling_rate(cfg.adc_rate_hz);
    receiver_model.set_baseband_bandwidth(cfg.lpf_bw_hz);
    receiver_model.set_target_frequency(kDefaultFrequencyHz);
    if (!receiver_model.enable()) {
        text_rate.set_style(Theme::getInstance()->fg_red);
        text_rate.set("RX ERR");
    } else {
        text_rate.set_style(Theme::getInstance()->fg_green);
        text_rate.set("LIVE");
    }
}

PhosphorSpecView::~PhosphorSpecView() {
    receiver_model.disable();
    if (bb_ok_) {
        baseband::shutdown();
    }
    Theme::destroy();
}

void PhosphorSpecView::focus() {
    field_frequency.focus();
}

uint32_t PhosphorSpecView::current_span_hz() const {
    const uint8_t idx = (span_index_ < 6U) ? span_index_ : 0U;
    return kSpanConfigs[idx].span_hz;
}

void PhosphorSpecView::apply_radio_span() {
    const uint8_t idx = (span_index_ < 6U) ? span_index_ : 0U;
    const auto& cfg = kSpanConfigs[idx];

    receiver_model.set_use_quarter_rate_offset(cfg.use_fs4);
    receiver_model.set_sampling_rate(cfg.adc_rate_hz);
    receiver_model.set_baseband_bandwidth(cfg.lpf_bw_hz);

    if (bb_ok_) {
        ipc_.span_index = idx;
        ipc_.config_seq = ipc_.config_seq + 1U;
        baseband::signal();
    }
}

std::string PhosphorSpecView::format_mhz_short(int64_t freq_hz) const {
    if (freq_hz < 0) freq_hz = 0;
    const uint32_t mhz = static_cast<uint32_t>(freq_hz / 1'000'000LL);
    const uint32_t khz10 = static_cast<uint32_t>((freq_hz % 1'000'000LL) / 10'000LL);
    return to_string_dec_uint(mhz) + "." + to_string_dec_uint(khz10, 2, '0');
}

void PhosphorSpecView::update_freq_axis() {
    const int64_t fc = field_frequency.value();
    const int64_t half = static_cast<int64_t>(current_span_hz() / 2U);
    text_freq_lo.set(format_mhz_short(fc - half));
    text_freq_mid.set(format_mhz_short(fc));
    text_freq_hi.set(format_mhz_short(fc + half));
}

void PhosphorSpecView::toggle_freeze() {
    frozen_ = !frozen_;
    btn_freeze.set_text(frozen_ ? "Run" : "Frz");
    canvas_.set_frozen(frozen_);
    last_rate_state_ = 255U;
    if (frozen_) {
        text_rate.set_style(Theme::getInstance()->fg_yellow);
        text_rate.set("FROZEN");
    }
}

void PhosphorSpecView::update_telemetry() {
    const int64_t fc = field_frequency.value();
    const int64_t span = static_cast<int64_t>(current_span_hz());
    const int16_t mbin = canvas_.marker_bin();

    uint8_t bin = ipc_.peak_bin;
    uint8_t val = ipc_.peak_val_u8;
    const char* tag = "Pk:";
    if (mbin >= 0 && mbin < static_cast<int16_t>(PhosphorSpecIPC::kFftBins)) {
        bin = static_cast<uint8_t>(mbin);
        val = canvas_.peak_val_at(bin);
        tag = "Mk:";
    }

    const int64_t offset_hz = ((static_cast<int64_t>(bin) - 128LL) * span) / 256LL;
    const int64_t f_hz = fc + offset_hz;
    // Convert u8 [0..255] back to approximate dBFS [-82 .. -2]
    const int32_t db = -82 + (static_cast<int32_t>(val) * 80) / 255;

    text_marker.set(
        std::string(tag) + format_mhz_short(f_hz) + "M " +
        to_string_dec_int(db) + "dB");

    if (frozen_) return;

    uint8_t state = 0U;
    if (ipc_.clipped) {
        state = 1U;
    } else {
        state = static_cast<uint8_t>(2U + span_index_);
    }

    if (state != last_rate_state_) {
        last_rate_state_ = state;
        if (state == 1U) {
            text_rate.set_style(Theme::getInstance()->fg_red);
            text_rate.set("CLIP!");
        } else {
            text_rate.set_style(Theme::getInstance()->fg_cyan);
            const uint32_t kps = ipc_.ffts_per_sec / 100U;  // tenths of kFFT/s
            text_rate.set(
                to_string_dec_uint(kps / 10U) + "." +
                to_string_dec_uint(kps % 10U) + "k/s");
        }
    }
}

void PhosphorSpecView::on_baseband_event() {
    if (!bb_ok_) return;

    const uint32_t seq = ipc_.frame_seq;
    if (seq == last_frame_seq_) return;
    last_frame_seq_ = seq;

    if (!frozen_) {
        // Compute display baseline floor (u8)
        int32_t floor_u8 = 32;
        if (floor_mode_ == 0) {
            // Auto-floor keeps noise band cleanly near bottom 15% of spectrum
            const int32_t target = static_cast<int32_t>(ipc_.noise_floor_u8) - 22;
            auto_floor_u8_ += (target - auto_floor_u8_) >> 3;
            floor_u8 = auto_floor_u8_;
        } else if (floor_mode_ == 1) {
            floor_u8 = 12;   // -10 dB lower baseline (pulls very weak hops up)
        } else if (floor_mode_ == 2) {
            floor_u8 = 44;   // 0 dB nominal
        } else if (floor_mode_ == 3) {
            floor_u8 = 76;   // +10 dB higher baseline
        } else {
            floor_u8 = 108;  // +20 dB high-signal baseline
        }
        if (floor_u8 < 0) floor_u8 = 0;
        if (floor_u8 > 140) floor_u8 = 140;

        const uint8_t buf_idx = ipc_.ready_buf & 1U;
        canvas_.push_slices(ipc_.slices[buf_idx], floor_u8, trail_mode_);
    }

    if ((++ui_div_ & 3U) == 0U) {
        update_telemetry();
    }
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::PhosphorSpecView>();
}
