// SPDX-License-Identifier: GPL-2.0-or-later

#include "am_fft_scan.hpp"

#include <cstring>

using namespace portapack;

namespace ui {

namespace {

// All major real-world AM voice bands (each scanned via 2.4 MHz wideband FFT hops)
constexpr AmBandDef kBands[6] = {
    // 0: Civil VHF Airband (118.0 - 137.2 MHz, 8 hops = ~80 ms/sweep, 25k/8.33k)
    {"Air", 118'000'000LL, 137'200'000LL, 768U, 8U, 6U, 25'000LL, 0LL, true},
    // 1: Military UHF Airband Low (225.0 - 301.8 MHz, 32 hops = ~320 ms/sweep, 25k)
    {"MilLo", 225'000'000LL, 301'800'000LL, 768U, 32U, 2U, 25'000LL, 0LL, false},
    // 2: Military UHF Airband High (301.8 - 378.6 MHz, 32 hops = ~320 ms/sweep, 25k)
    {"MilHi", 301'800'000LL, 378'600'000LL, 768U, 32U, 2U, 25'000LL, 0LL, false},
    // 3: Citizens Band 27 MHz (26.960 - 27.410 MHz, 1 hop = ~10 ms!, exact 10 kHz + 5 kHz Ch1-40)
    {"CB", 26'960'000LL, 27'410'000LL, 45U, 1U, 16U, 10'000LL, 5'000LL, false},
    // 4: 10-Meter Amateur Radio AM/DX (28.000 - 29.700 MHz, 1 hop = ~10 ms!, 10 kHz)
    {"10m", 28'000'000LL, 29'700'000LL, 170U, 1U, 16U, 10'000LL, 0LL, false},
    // 5: HF Shortwave AM Broadcast (5.800 - 15.400 MHz, 49m/41m/31m/25m/22m/19m, 4 hops = ~40 ms, 5 kHz)
    {"SW", 5'800'000LL, 15'400'000LL, 768U, 4U, 8U, 5'000LL, 0LL, false},
};

std::string format_am_mhz(int64_t freq_hz) {
    if (freq_hz < 0) freq_hz = 0;
    const uint32_t mhz = static_cast<uint32_t>(freq_hz / 1'000'000LL);
    const uint32_t khz = static_cast<uint32_t>((freq_hz % 1'000'000LL) / 1'000LL);
    return to_string_dec_uint(mhz) + "." + to_string_dec_uint(khz, 3, '0');
}

std::string format_axis_mhz(int64_t freq_hz) {
    if (freq_hz < 0) freq_hz = 0;
    const uint32_t mhz = static_cast<uint32_t>(freq_hz / 1'000'000LL);
    if (mhz >= 100U) {
        const uint32_t d1 = static_cast<uint32_t>((freq_hz % 1'000'000LL) / 100'000LL);
        return to_string_dec_uint(mhz) + "." + to_string_dec_uint(d1);
    }
    const uint32_t d2 = static_cast<uint32_t>((freq_hz % 1'000'000LL) / 10'000LL);
    return to_string_dec_uint(mhz) + "." + to_string_dec_uint(d2, 2, '0');
}

}  // namespace

/* AmSpecWidget ************************************************************/

void AmSpecWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Dim w = (r.width() > kMaxW) ? kMaxW : r.width();
    const Dim h = r.height();
    if (w < 8 || h < 8 || !live_ || !base_) {
        painter.fill_rectangle(r, Color(4, 8, 16));
        return;
    }

    constexpr Color kBg(4, 8, 16);
    constexpr Color kBorder(52, 80, 108);
    constexpr Color kBorderRx(40, 212, 88);
    constexpr Color kGrid(18, 28, 44);
    constexpr Color kBaseCol(40, 56, 76);      // Learned static baseline / masked spurs
    constexpr Color kSigCol(0, 208, 240);      // Live RF energy above baseline
    constexpr Color kHotCol(80, 255, 112);     // Strong peak exceeding trigger threshold
    constexpr Color kThrCol(192, 164, 32);     // Trigger threshold line
    constexpr Color kLockCol(220, 44, 44);     // Locked-out channel marker
    constexpr Color kScanCol(24, 96, 132);     // Active wideband FFT scan window cursor
    constexpr Color kActiveCol(64, 255, 96);   // Locked AM RX frequency cursor

    uint8_t col_live_y[kMaxW];
    uint8_t col_base_y[kMaxW];
    uint8_t col_locked[kMaxW];

    const int32_t base_floor = static_cast<int32_t>(floor_u8_) - 14;
    constexpr int32_t kDynRange = 160;  // ~50 dB vertical span

    auto val_to_y = [&](uint8_t v) -> uint8_t {
        int32_t rel = static_cast<int32_t>(v) - base_floor;
        if (rel < 0) rel = 0;
        if (rel > kDynRange) rel = kDynRange;
        int32_t y = (static_cast<int32_t>(h - 2) * (kDynRange - rel)) / kDynRange + 1;
        if (y < 1) y = 1;
        if (y >= h - 1) y = h - 2;
        return static_cast<uint8_t>(y);
    };

    const uint8_t thr_y = val_to_y(
        static_cast<uint8_t>((static_cast<uint16_t>(floor_u8_) + thr_u8_ > 255U) ? 255U : (floor_u8_ + thr_u8_)));

    for (Dim x = 0; x < w; ++x) {
        const size_t c0 = (static_cast<size_t>(x) * total_slots_) / static_cast<size_t>(w);
        size_t c1 = (static_cast<size_t>(x + 1) * total_slots_) / static_cast<size_t>(w);
        if (c1 <= c0) c1 = c0 + 1U;
        if (c1 > total_slots_) c1 = total_slots_;

        uint8_t ml = 0U;
        uint8_t mb = 0U;
        uint8_t lk = 0U;
        for (size_t c = c0; c < c1; ++c) {
            if (live_[c] > ml) ml = live_[c];
            if (base_[c] > mb) mb = base_[c];
            if (lock_ && lock_[c]) lk = 1U;
        }
        col_live_y[x] = val_to_y(ml);
        col_base_y[x] = val_to_y(mb);
        col_locked[x] = lk;
    }

    int32_t active_x = -1;
    if (active_slot_ >= 0 && active_slot_ < static_cast<int32_t>(total_slots_)) {
        active_x = static_cast<int32_t>((static_cast<size_t>(active_slot_) * static_cast<size_t>(w)) / total_slots_);
    }

    int32_t scan_x = -1;
    if (scan_slot_ >= 0 && scan_slot_ < static_cast<int32_t>(total_slots_)) {
        scan_x = static_cast<int32_t>((static_cast<size_t>(scan_slot_) * static_cast<size_t>(w)) / total_slots_);
    }

    const Color bcol = listening_ ? kBorderRx : kBorder;
    const Dim q1 = static_cast<Dim>(w / 4);
    const Dim q2 = static_cast<Dim>(w / 2);
    const Dim q3 = static_cast<Dim>((w * 3) / 4);

    Color row_buf[kMaxW];

    for (Dim y = 0; y < h; ++y) {
        if (y == 0 || y == h - 1) {
            for (Dim x = 0; x < w; ++x) row_buf[x] = bcol;
            painter.draw_pixels({r.left(), static_cast<Coord>(r.top() + y), w, 1}, row_buf, w);
            continue;
        }

        const bool is_thr = (y == thr_y);
        const bool is_lock_row = (y >= h - 4);

        for (Dim x = 0; x < w; ++x) {
            Color c = kBg;

            if (x == q1 || x == q2 || x == q3) {
                if ((y & 3) == 0) c = kGrid;
            }
            if (!listening_ && scan_x >= 0 && x >= scan_x - 3 && x <= scan_x + 3) {
                if (((x + y) & 1) == 0) c = kScanCol;
            }

            if (y >= col_base_y[x]) {
                c = kBaseCol;
            }
            if (y >= col_live_y[x] && col_live_y[x] < col_base_y[x]) {
                c = (y <= thr_y) ? kHotCol : kSigCol;
            }
            if (is_thr && ((x & 3) < 2)) {
                c = kThrCol;
            }
            if (is_lock_row && col_locked[x]) {
                c = kLockCol;
            }
            if (listening_ && active_x >= 0 && (x == active_x)) {
                c = kActiveCol;
            }

            row_buf[x] = c;
        }

        row_buf[0] = bcol;
        row_buf[w - 1] = bcol;
        painter.draw_pixels({r.left(), static_cast<Coord>(r.top() + y), w, 1}, row_buf, w);
    }
}

bool AmSpecWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start) {
        const Rect r = screen_rect();
        if (r.width() <= 0) return false;
        int32_t rel = event.point.x() - r.left();
        if (rel < 0) rel = 0;
        if (rel >= r.width()) rel = r.width() - 1;
        size_t slot = (static_cast<size_t>(rel) * total_slots_) / static_cast<size_t>(r.width());
        if (slot >= total_slots_) slot = total_slots_ - 1U;
        if (on_tap_slot) on_tap_slot(slot);
        return true;
    }
    return false;
}

/* AmLogWidget *************************************************************/

void AmLogWidget::record_hit(int64_t freq_hz, int8_t snr_db) {
    active_freq_hz_ = freq_hz;

    for (size_t i = 0; i < count_; ++i) {
        const int64_t diff = (entries_[i].freq_hz > freq_hz) ? (entries_[i].freq_hz - freq_hz)
                                                             : (freq_hz - entries_[i].freq_hz);
        if (diff <= 10'000LL) {
            Entry e = entries_[i];
            e.freq_hz = freq_hz;
            if (e.hits < 999U) ++e.hits;
            if (snr_db > e.peak_snr_db) e.peak_snr_db = snr_db;
            for (size_t j = i; j > 0; --j) {
                entries_[j] = entries_[j - 1];
            }
            entries_[0] = e;
            set_dirty();
            return;
        }
    }

    if (count_ < kMaxEntries) ++count_;
    for (size_t j = count_ - 1; j > 0; --j) {
        entries_[j] = entries_[j - 1];
    }
    entries_[0] = {freq_hz, 1U, snr_db};
    set_dirty();
}

void AmLogWidget::set_active_freq(int64_t freq_hz) {
    if (active_freq_hz_ != freq_hz) {
        active_freq_hz_ = freq_hz;
        set_dirty();
    }
}

void AmLogWidget::clear() {
    count_ = 0U;
    active_freq_hz_ = 0;
    set_dirty();
}

void AmLogWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Color bg = Theme::getInstance()->bg_darkest->background;
    painter.fill_rectangle(r, bg);
    painter.draw_hline({r.left(), r.top()}, r.width(), Color(40, 56, 76));

    const Style st_hdr{style().font, bg, Color(128, 160, 192)};
    if (count_ == 0U) {
        painter.draw_string({static_cast<Coord>(r.left() + 4), static_cast<Coord>(r.top() + 4)},
                            st_hdr,
                            "Recent AM hits (tap to listen)");
        return;
    }

    const size_t max_rows = static_cast<size_t>((r.height() - 2) / 16);
    const size_t rows = (count_ < max_rows) ? count_ : max_rows;

    for (size_t i = 0; i < rows; ++i) {
        const Entry& e = entries_[i];
        const bool is_cur = (active_freq_hz_ > 0 && e.freq_hz == active_freq_hz_);
        const Color row_bg = is_cur ? Color(12, 48, 24) : bg;
        const Color row_fg = is_cur ? Color::green() : ((i == 0) ? Color::white() : Color(180, 200, 215));
        const Coord y = static_cast<Coord>(r.top() + 2 + static_cast<Coord>(i) * 16);

        if (is_cur) {
            painter.fill_rectangle({r.left(), y, r.width(), 16}, row_bg);
        }

        const std::string line =
            (is_cur ? ">" : " ") + format_am_mhz(e.freq_hz) + "M  x" +
            to_string_dec_uint(e.hits, 2) + "  +" +
            to_string_dec_int(e.peak_snr_db) + "dB";

        const Style st_row{style().font, row_bg, row_fg};
        painter.draw_string({static_cast<Coord>(r.left() + 2), y}, st_row, line);
    }
}

bool AmLogWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start && count_ > 0U) {
        const Rect r = screen_rect();
        const int32_t rel_y = event.point.y() - (r.top() + 2);
        if (rel_y < 0) return false;
        const size_t row = static_cast<size_t>(rel_y / 16);
        if (row < count_ && on_select_freq) {
            on_select_freq(entries_[row].freq_hz);
            return true;
        }
    }
    return false;
}

/* AmFftScanView ***********************************************************/

AmFftScanIPC AmFftScanView::ipc_{};
uint8_t AmFftScanView::live_u8_[AmFftScanView::kMaxSlots]{};
uint16_t AmFftScanView::base_q4_[AmFftScanView::kMaxSlots]{};
uint8_t AmFftScanView::base_u8_[AmFftScanView::kMaxSlots]{};
uint8_t AmFftScanView::lock_flags_[AmFftScanView::kMaxSlots]{};
uint16_t AmFftScanView::skip_ticks_[AmFftScanView::kMaxSlots]{};

AmFftScanView::AmFftScanView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    // Dynamically proportion panoramic spectrum + hits log for PortaPack (240x320) & PortaRF (320x480)
    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord usable_h = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);
    const Coord spec_y = 94;
    const Dim spec_h = (UI_POS_MAXHEIGHT >= 400) ? 140 : 88;
    const Coord ax_y = static_cast<Coord>(spec_y + spec_h + 1);
    const Coord log_y = static_cast<Coord>(ax_y + 17);
    const Dim log_h = (usable_h > log_y + 16) ? static_cast<Dim>(usable_h - log_y) : 32;

    spectrum_.set_parent_rect({0, spec_y, sw, spec_h});
    text_ax_lo.set_parent_rect({UI_POS_X(0) + 2, ax_y, UI_POS_WIDTH(6), UI_POS_HEIGHT(1)});
    text_ax_mid.set_parent_rect({UI_POS_X_CENTER(6), ax_y, UI_POS_WIDTH(6), UI_POS_HEIGHT(1)});
    text_ax_hi.set_parent_rect({UI_POS_X_RIGHT(6), ax_y, UI_POS_WIDTH(6) - 2, UI_POS_HEIGHT(1)});
    log_.set_parent_rect({0, log_y, sw, log_h});

    add_children({
        &label_vol,
        &field_volume,
        &label_amp,
        &field_rf_amp,
        &label_lna,
        &field_lna,
        &label_vga,
        &field_vga,
        &field_band,
        &label_thr,
        &field_thr,
        &label_hld,
        &field_hld,
        &label_vf,
        &field_vf,
        &field_grd,
        &btn_cal,
        &btn_hold,
        &btn_skip,
        &btn_lock,
        &btn_clrl,
        &text_banner,
        &label_rf,
        &bar_rf,
        &label_au,
        &bar_audio,
        &spectrum_,
        &text_ax_lo,
        &text_ax_mid,
        &text_ax_hi,
        &log_,
    });

    text_banner.set_style(Theme::getInstance()->fg_yellow);
    text_ax_lo.set_style(Theme::getInstance()->fg_light);
    text_ax_mid.set_style(Theme::getInstance()->fg_light);
    text_ax_hi.set_style(Theme::getInstance()->fg_light);

    field_band.set_by_value(kBandAir);
    field_thr.set_by_value(12);  // +12 dB above floor & baseline
    field_hld.set_by_value(2);   // 2s hang timer
    field_vf.set_by_value(1);    // Voice/Whistle filter ON
    field_grd.set_by_value(0);   // 25 kHz grid (Civil Airband)

    std::memset(live_u8_, 0, sizeof(live_u8_));
    std::memset(base_q4_, 0, sizeof(base_q4_));
    std::memset(base_u8_, 0, sizeof(base_u8_));
    std::memset(lock_flags_, 0, sizeof(lock_flags_));
    std::memset(skip_ticks_, 0, sizeof(skip_ticks_));

    field_band.on_change = [this](size_t, OptionsField::value_t v) {
        switch_band(static_cast<uint8_t>(v));
    };

    field_thr.on_change = [this](size_t, OptionsField::value_t v) {
        thr_db_ = static_cast<uint8_t>(v);
        update_spectrum_view();
    };

    field_hld.on_change = [this](size_t, OptionsField::value_t v) {
        hold_sec_ = static_cast<uint8_t>(v);
    };

    field_vf.on_change = [this](size_t, OptionsField::value_t v) {
        voice_filter_ = (v != 0);
        if (!voice_filter_ && listening_) {
            voice_confirmed_ = true;
            ipc_.audio_unmute = 1U;
            baseband::signal();
        }
    };

    field_grd.on_change = [this](size_t, OptionsField::value_t v) {
        grid_833_ = (v != 0);
    };

    btn_cal.on_select = [this](Button&) {
        manual_hold_ = false;
        btn_hold.set_text("Hold");
        start_calibration();
    };

    btn_hold.on_select = [this](Button&) {
        manual_hold_ = !manual_hold_;
        btn_hold.set_text(manual_hold_ ? "Scan" : "Hold");
        if (manual_hold_) {
            if (!listening_) {
                enter_listen_mode(listen_freq_hz_, 0, true);
            } else {
                voice_confirmed_ = true;
                ipc_.audio_unmute = 1U;
                baseband::signal();
            }
        } else {
            resume_scanning();
        }
    };

    btn_skip.on_select = [this](Button&) {
        const size_t nslots = cur_band().num_slots;
        if (listening_ && listen_slot_ >= 0 && listen_slot_ < static_cast<int32_t>(nslots)) {
            for (int32_t d = -1; d <= 1; ++d) {
                const int32_t c = listen_slot_ + d;
                if (c >= 0 && c < static_cast<int32_t>(nslots)) {
                    skip_ticks_[c] = 600U;  // 10s cooldown
                }
            }
        }
        manual_hold_ = false;
        btn_hold.set_text("Hold");
        resume_scanning();
    };

    btn_lock.on_select = [this](Button&) {
        const size_t nslots = cur_band().num_slots;
        if (listen_slot_ >= 0 && listen_slot_ < static_cast<int32_t>(nslots)) {
            for (int32_t d = -1; d <= 1; ++d) {
                const int32_t c = listen_slot_ + d;
                if (c >= 0 && c < static_cast<int32_t>(nslots)) {
                    if (lock_flags_[c] == 0U) {
                        lock_flags_[c] = 1U;
                        ++locked_count_;
                    }
                }
            }
            update_lock_button();
        }
        manual_hold_ = false;
        btn_hold.set_text("Hold");
        resume_scanning();
    };

    btn_clrl.on_select = [this](Button&) {
        std::memset(lock_flags_, 0, sizeof(lock_flags_));
        std::memset(skip_ticks_, 0, sizeof(skip_ticks_));
        locked_count_ = 0U;
        update_lock_button();
        update_spectrum_view();
    };

    spectrum_.on_tap_slot = [this](size_t slot) {
        const int64_t f = slot_to_freq(slot);
        manual_hold_ = true;
        btn_hold.set_text("Scan");
        enter_listen_mode(f, 0, true);
    };

    log_.on_select_freq = [this](int64_t freq_hz) {
        manual_hold_ = true;
        btn_hold.set_text("Scan");
        enter_listen_mode(freq_hz, 0, true);
    };

    update_axis_labels();
    update_lock_button();

    // Launch embedded Cortex-M4 dual-mode FFT + AM baseband
    ipc_ = {};
    ipc_.mode = AmFftScanIPC::kModeScan;
    ipc_.audio_unmute = 0U;
    ipc_.hop_tag = hop_tag_;
    ipc_.cmd_seq = 1U;

    if (!baseband::run_image(ipc_)) {
        bb_ok_ = false;
        text_banner.set_style(Theme::getInstance()->fg_red);
        text_banner.set("BB ERR: am_fft_scan");
        return;
    }

    bb_ok_ = true;
    receiver_model.set_use_quarter_rate_offset(false);
    receiver_model.set_sampling_rate(AmFftScanIPC::kSampleRateHz);
    receiver_model.set_baseband_bandwidth(kScanBandwidthHz);
    receiver_model.set_target_frequency(cur_band().start_hz + kHopStepHz / 2);
    receiver_model.enable();

    audio::set_rate(audio::Rate::Hz_48000);
    audio::output::start();

    start_calibration();
}

AmFftScanView::~AmFftScanView() {
    audio::output::stop();
    receiver_model.disable();
    if (bb_ok_) {
        baseband::shutdown();
    }
    Theme::destroy();
}

void AmFftScanView::focus() {
    field_volume.focus();
}

const AmBandDef& AmFftScanView::cur_band() const {
    return kBands[(band_idx_ < 6U) ? band_idx_ : 0U];
}

size_t AmFftScanView::freq_to_slot(int64_t freq_hz) const {
    const auto& b = cur_band();
    if (freq_hz <= b.start_hz) return 0U;
    if (freq_hz >= b.end_hz) return b.num_slots - 1U;
    const int64_t span = b.end_hz - b.start_hz;
    size_t s = static_cast<size_t>(((freq_hz - b.start_hz) * static_cast<int64_t>(b.num_slots)) / span);
    return (s < b.num_slots) ? s : (b.num_slots - 1U);
}

int64_t AmFftScanView::slot_to_freq(size_t slot) const {
    const auto& b = cur_band();
    if (slot >= b.num_slots) slot = b.num_slots - 1U;
    const int64_t span = b.end_hz - b.start_hz;
    return b.start_hz + (static_cast<int64_t>(slot) * span + static_cast<int64_t>(b.num_slots / 2U)) /
                            static_cast<int64_t>(b.num_slots);
}

int64_t AmFftScanView::snap_band_freq(int64_t freq_hz) const {
    const auto& b = cur_band();
    if (freq_hz < b.start_hz) freq_hz = b.start_hz;
    if (freq_hz > b.end_hz) freq_hz = b.end_hz;

    if (b.allow_833 && grid_833_) {
        // 8.33 kHz ICAO aviation spacing (exact 25 kHz / 3 multiples)
        const int64_t rel = freq_hz - b.start_hz;
        const int64_t idx = (rel * 3 + 12'500LL) / 25'000LL;
        return b.start_hz + (idx * 25'000LL + 1) / 3;
    }

    const int64_t step = b.step_hz;
    const int64_t adj = freq_hz - b.snap_offset_hz;
    return ((adj + step / 2) / step) * step + b.snap_offset_hz;
}

uint8_t AmFftScanView::thr_db_to_u8(uint8_t db) const {
    const uint32_t u = (static_cast<uint32_t>(db) * 319U) / 100U;
    return static_cast<uint8_t>(u > 200U ? 200U : u);
}

void AmFftScanView::switch_band(uint8_t new_band) {
    if (new_band >= 6U) new_band = kBandAir;
    band_idx_ = new_band;
    hop_idx_ = 0U;
    sweep_pass_ = 0U;
    manual_hold_ = false;
    btn_hold.set_text("Hold");
    listen_freq_hz_ = snap_band_freq((cur_band().start_hz + cur_band().end_hz) / 2);

    std::memset(live_u8_, 0, sizeof(live_u8_));
    std::memset(lock_flags_, 0, sizeof(lock_flags_));
    std::memset(skip_ticks_, 0, sizeof(skip_ticks_));
    locked_count_ = 0U;

    update_axis_labels();
    update_lock_button();
    start_calibration();
}

void AmFftScanView::update_lock_button() {
    const uint16_t shown = (locked_count_ + 2U) / 3U;
    btn_clrl.set_text("L:" + to_string_dec_uint(shown));
}

void AmFftScanView::update_axis_labels() {
    const auto& b = cur_band();
    text_ax_lo.set(format_axis_mhz(b.start_hz));
    text_ax_mid.set(format_axis_mhz((b.start_hz + b.end_hz) / 2));
    text_ax_hi.set(format_axis_mhz(b.end_hz));
}

void AmFftScanView::update_banner_scan() {
    const auto& b = cur_band();
    if (cal_sweeps_left_ > 0U) {
        text_banner.set_style(Theme::getInstance()->fg_yellow);
        text_banner.set(std::string("CAL ") + b.short_name + ": Learning spurs...");
    } else {
        text_banner.set_style(Theme::getInstance()->fg_cyan);
        text_banner.set(
            std::string("SCAN ") + b.short_name + " " +
            format_axis_mhz(b.start_hz) + "-" + format_axis_mhz(b.end_hz) + "M");
    }
}

void AmFftScanView::start_calibration() {
    cal_sweeps_left_ = cur_band().cal_sweeps;
    hop_idx_ = 0U;
    std::memset(base_q4_, 0, sizeof(base_q4_));
    std::memset(base_u8_, 0, sizeof(base_u8_));
    resume_scanning();
}

void AmFftScanView::start_scan_hop(uint8_t hop) {
    if (!bb_ok_) return;
    const auto& b = cur_band();
    if (hop >= b.num_hops) hop = 0U;
    hop_idx_ = hop;

    int64_t center = 0;
    if (b.num_hops == 1U) {
        // Single-hop bands (CB 27 MHz, 10m Ham): park LO off-band-edge (+350 kHz for CB / +/-125 kHz for 10m)
        // so the hardware DC spike NEVER sits inside the active band!
        const int64_t mid = (b.start_hz + b.end_hz) / 2;
        if ((b.end_hz - b.start_hz) < 800'000LL) {
            center = mid + 450'000LL;  // Entire 450 kHz CB band sits cleanly at -675..-225 kHz off DC!
        } else {
            center = mid + (((sweep_pass_ & 1U) != 0U) ? kLoDitherHz : -kLoDitherHz);
        }
    } else {
        center = b.start_hz + (kHopStepHz / 2) + static_cast<int64_t>(hop) * kHopStepHz;
        if ((sweep_pass_ & 1U) != 0U) {
            center += kLoDitherHz;  // Odd-pass LO shift removes every DC blind spot
        }
    }
    current_hop_center_hz_ = center;

    receiver_model.set_use_quarter_rate_offset(false);
    receiver_model.set_baseband_bandwidth(kScanBandwidthHz);
    receiver_model.set_target_frequency(center);

    ++hop_tag_;
    if (hop_tag_ == 0U) hop_tag_ = 1U;
    ipc_.mode = AmFftScanIPC::kModeScan;
    ipc_.audio_unmute = 0U;
    ipc_.hop_tag = hop_tag_;
    ipc_.cmd_seq = ipc_.cmd_seq + 1U;
    baseband::signal();
}

void AmFftScanView::enter_listen_mode(int64_t freq_hz, int8_t hit_snr_db, bool from_manual) {
    if (!bb_ok_) return;

    listening_ = true;
    listen_freq_hz_ = snap_band_freq(freq_hz);
    listen_slot_ = static_cast<int32_t>(freq_to_slot(listen_freq_hz_));
    pending_hit_snr_db_ = hit_snr_db;
    listen_floor_u8_ = global_floor_u8_;
    hang_frames_left_ = static_cast<uint16_t>(hold_sec_) * 60U;
    squelch_open_frames_ = 0U;

    const bool immediate_open = from_manual || manual_hold_ || !voice_filter_;
    voice_confirmed_ = immediate_open;
    verify_ticks_ = 0U;
    voice_ticks_ = 0U;
    whistle_ticks_ = 0U;
    post_whistle_ticks_ = 0U;

    // Tune radio with -fs/4 (-768 kHz) quarter-rate shift for DC-free crystal-clear AM voice!
    receiver_model.set_use_quarter_rate_offset(true);
    receiver_model.set_baseband_bandwidth(kListenBandwidthHz);
    receiver_model.set_target_frequency(listen_freq_hz_);

    ipc_.mode = AmFftScanIPC::kModeListen;
    ipc_.audio_unmute = immediate_open ? 1U : 0U;
    ipc_.cmd_seq = ipc_.cmd_seq + 1U;
    baseband::signal();

    if (immediate_open) {
        if (!from_manual) {
            log_.record_hit(listen_freq_hz_, hit_snr_db);
        } else {
            log_.set_active_freq(listen_freq_hz_);
        }
        text_banner.set_style(Theme::getInstance()->fg_green);
        text_banner.set(
            (manual_hold_ ? "HOLD AM " : "RX AM  ") + format_am_mhz(listen_freq_hz_) + " MHz");
    } else {
        text_banner.set_style(Theme::getInstance()->fg_yellow);
        text_banner.set("CHK    " + format_am_mhz(listen_freq_hz_) + " MHz");
    }
    update_spectrum_view();
}

void AmFftScanView::reject_spur_and_resume(uint16_t cooldown_frames, bool learn_baseline) {
    const size_t nslots = cur_band().num_slots;
    if (listen_slot_ >= 0 && listen_slot_ < static_cast<int32_t>(nslots)) {
        for (int32_t d = -1; d <= 1; ++d) {
            const int32_t c = listen_slot_ + d;
            if (c >= 0 && c < static_cast<int32_t>(nslots)) {
                if (skip_ticks_[c] < cooldown_frames) {
                    skip_ticks_[c] = cooldown_frames;
                }
                if (learn_baseline && live_u8_[c] > base_u8_[c]) {
                    base_u8_[c] = live_u8_[c];
                    base_q4_[c] = static_cast<uint16_t>(live_u8_[c]) << 4;
                }
            }
        }
    }
    resume_scanning();
}

void AmFftScanView::resume_scanning() {
    listening_ = false;
    listen_slot_ = -1;
    bar_audio.set_value(0U);
    log_.set_active_freq(0);
    update_banner_scan();
    start_scan_hop(hop_idx_);
    update_spectrum_view();
}

void AmFftScanView::handle_fft_frame() {
    if (listening_ || ipc_.fft_hop_tag != hop_tag_) {
        return;
    }

    const auto& b = cur_band();
    const uint8_t* bins = ipc_.fft_bins;
    const uint8_t hop_floor = ipc_.fft_floor_u8;
    global_floor_u8_ = static_cast<uint8_t>((static_cast<uint16_t>(global_floor_u8_) * 3U + hop_floor) >> 2);

    const uint8_t thr_u8 = thr_db_to_u8(thr_db_);
    const uint8_t delta_u8 = (thr_u8 > 32U) ? static_cast<uint8_t>(thr_u8 - 6U) : 26U;

    int32_t best_k = -1;
    int32_t best_excess = 0;
    int64_t best_freq_hz = 0;
    int8_t best_snr_db = 0;

    // Scan usable passband bins (26..229), strictly skipping DC spike zone (123..133)
    size_t prev_slot = kMaxSlots;
    for (int32_t k = 26; k <= 229; ++k) {
        if (k >= 123 && k <= 133) continue;  // Hard DC spike immunity

        const int64_t f_bin = current_hop_center_hz_ + static_cast<int64_t>(k - 128) * static_cast<int64_t>(AmFftScanIPC::kBinWidthHz);
        if (f_bin < b.start_hz || f_bin >= b.end_hz) continue;

        const size_t slot = freq_to_slot(f_bin);
        const uint8_t v = bins[k];

        if (slot != prev_slot) {
            live_u8_[slot] = v;
            prev_slot = slot;
        } else if (v > live_u8_[slot]) {
            live_u8_[slot] = v;
        }

        if (cal_sweeps_left_ > 0U) {
            const uint16_t vq4 = static_cast<uint16_t>(v) << 4;
            if (base_q4_[slot] == 0U || vq4 > base_q4_[slot]) {
                base_q4_[slot] = vq4;
            } else {
                base_q4_[slot] = static_cast<uint16_t>((static_cast<uint32_t>(base_q4_[slot]) * 3U + vq4) >> 2);
            }
            base_u8_[slot] = static_cast<uint8_t>(base_q4_[slot] >> 4);
            continue;
        }

        const uint8_t base_v = base_u8_[slot];
        const int32_t over_floor = static_cast<int32_t>(v) - static_cast<int32_t>(hop_floor);
        const int32_t over_base = static_cast<int32_t>(v) - static_cast<int32_t>(base_v);

        // Local narrowband shoulder check (+/-48 kHz = +/-4 bins) rejects broadband static impulses
        const uint8_t left_s = bins[k - 4];
        const uint8_t right_s = bins[k + 4];
        const uint8_t shoulder = (left_s < right_s) ? left_s : right_s;
        const int32_t over_shoulder = static_cast<int32_t>(v) - static_cast<int32_t>(shoulder);

        const bool is_peak = (v >= bins[k - 1]) && (v >= bins[k + 1]);
        const bool triggered = is_peak &&
                               (lock_flags_[slot] == 0U) &&
                               (skip_ticks_[slot] == 0U) &&
                               (over_floor >= static_cast<int32_t>(thr_u8)) &&
                               (over_base >= static_cast<int32_t>(delta_u8)) &&
                               (over_shoulder >= static_cast<int32_t>((thr_u8 * 3U) >> 2));

        if (triggered) {
            if (over_base > best_excess) {
                best_excess = over_base;
                best_k = k;

                // Parabolic sub-bin interpolation for exact AM carrier tuning
                const int32_t vl = bins[k - 1];
                const int32_t vc = v;
                const int32_t vr = bins[k + 1];
                const int32_t denom = (vl - 2 * vc + vr);
                int32_t frac_hz = 0;
                if (denom != 0) {
                    int32_t num = (vl - vr) * static_cast<int32_t>(AmFftScanIPC::kBinWidthHz);
                    frac_hz = num / (2 * denom);
                    if (frac_hz > 6000) frac_hz = 6000;
                    if (frac_hz < -6000) frac_hz = -6000;
                }
                best_freq_hz = f_bin + frac_hz;
                best_snr_db = static_cast<int8_t>((over_floor * 80) / 255);
            }
        } else {
            // Gently adapt baseline to absorb slow environmental drift or newly appearing constant spurs
            const int32_t vq4 = static_cast<int32_t>(v) << 4;
            const int32_t bq4 = static_cast<int32_t>(base_q4_[slot]);
            const int32_t next_q4 = bq4 + ((vq4 - bq4) >> 5);
            base_q4_[slot] = static_cast<uint16_t>(next_q4 < 0 ? 0 : next_q4);
            base_u8_[slot] = static_cast<uint8_t>(base_q4_[slot] >> 4);
        }
    }

    if (best_k >= 0 && cal_sweeps_left_ == 0U && !manual_hold_) {
        enter_listen_mode(best_freq_hz, best_snr_db, false);
        return;
    }

    uint8_t next_hop = static_cast<uint8_t>(hop_idx_ + 1U);
    if (next_hop >= b.num_hops) {
        next_hop = 0U;
        ++sweep_pass_;
        if (cal_sweeps_left_ > 0U) {
            --cal_sweeps_left_;
            if (cal_sweeps_left_ == 0U) {
                update_banner_scan();
            }
        }
    }
    start_scan_hop(next_hop);

    if ((++spec_div_ & 1U) == 0U) {
        bar_rf.set_value(static_cast<uint16_t>((static_cast<uint32_t>(hop_floor) * 100U) / 255U));
        update_spectrum_view();
    }
}

void AmFftScanView::handle_listen_telemetry() {
    if (!listening_) return;

    const uint8_t carrier = ipc_.carrier_u8;
    const uint8_t thr_u8 = thr_db_to_u8(thr_db_);
    const int32_t sq_open_u8 = static_cast<int32_t>(listen_floor_u8_) + static_cast<int32_t>(thr_u8) - 13;

    const int32_t snr_u8 = static_cast<int32_t>(carrier) - static_cast<int32_t>(listen_floor_u8_);
    int32_t rf_pct = (snr_u8 > 0) ? ((snr_u8 * 100) / 140) : 0;
    if (rf_pct > 100) rf_pct = 100;
    bar_rf.set_value(static_cast<uint16_t>(rf_pct));
    bar_audio.set_value(ipc_.audio_level);

    if (listen_slot_ >= 0 && listen_slot_ < static_cast<int32_t>(cur_band().num_slots)) {
        live_u8_[listen_slot_] = carrier;
    }

    if (manual_hold_) {
        ipc_.audio_unmute = 1U;
        baseband::signal();
        return;
    }

    const uint32_t low = ipc_.voice_low_u8;    // 300-1150 Hz voice body
    const uint32_t high = ipc_.voice_high_u8;  // 1150-3000 Hz whistle / hiss
    const uint32_t zcr_hz = static_cast<uint32_t>(ipc_.voice_zcr_10hz) * 10U;

    const bool carrier_present = (static_cast<int32_t>(carrier) >= sq_open_u8);
    const bool looks_whistle = (high >= 10U) &&
                               ((high * 10U >= low * 13U) || (zcr_hz >= 1450U));
    const bool looks_voice = (low >= 12U) &&
                             (low * 10U >= high * 8U) &&
                             (zcr_hz <= 1350U);

    // Phase 1: Silent verification gate (rejects LO spurs, high-pitched whistles, and dead carriers)
    if (voice_filter_ && !voice_confirmed_) {
        ++verify_ticks_;

        if (verify_ticks_ >= 2U && !carrier_present) {
            reject_spur_and_resume(2700U, true);  // 45s cooldown + learn into baseline
            return;
        }

        if (looks_whistle && !looks_voice) {
            ++whistle_ticks_;
            if (whistle_ticks_ >= 5U) {  // ~160 ms of pure high-pitched whistle -> silent drop
                reject_spur_and_resume(3600U, true);
                return;
            }
        }

        if (carrier_present && looks_voice) {
            ++voice_ticks_;
            if (voice_ticks_ >= 2U) {  // ~64 ms voice confirmation -> unmute!
                voice_confirmed_ = true;
                hang_frames_left_ = static_cast<uint16_t>(hold_sec_) * 60U;
                ipc_.audio_unmute = 1U;
                baseband::signal();
                log_.record_hit(listen_freq_hz_, pending_hit_snr_db_);
                text_banner.set_style(Theme::getInstance()->fg_green);
                text_banner.set("RX AM  " + format_am_mhz(listen_freq_hz_) + " MHz");
                return;
            }
        }

        if (verify_ticks_ >= 24U) {  // ~770 ms silent unmodulated dead carrier -> drop
            reject_spur_and_resume(1800U, true);
            return;
        }
        return;
    }

    // Phase 2: Confirmed voice active -> monitor carrier squelch + continuous whistle guard
    if (carrier_present) {
        if (voice_filter_ && looks_whistle && !looks_voice && (high >= 14U) && (high > low * 2U)) {
            if (++post_whistle_ticks_ >= 18U) {
                reject_spur_and_resume(3600U, true);
                return;
            }
        } else {
            post_whistle_ticks_ = 0U;
        }

        hang_frames_left_ = static_cast<uint16_t>(hold_sec_) * 60U;
        if (ipc_.audio_unmute == 0U) {
            ipc_.audio_unmute = 1U;
            baseband::signal();
        }
        ++squelch_open_frames_;
    } else {
        if (ipc_.audio_unmute != 0U) {
            ipc_.audio_unmute = 0U;
            baseband::signal();
        }
    }
}

void AmFftScanView::update_spectrum_view() {
    const int32_t scan_slot = static_cast<int32_t>(freq_to_slot(current_hop_center_hz_));
    spectrum_.set_data(
        live_u8_,
        base_u8_,
        lock_flags_,
        cur_band().num_slots,
        global_floor_u8_,
        thr_db_to_u8(thr_db_),
        listen_slot_,
        scan_slot,
        listening_);
}

void AmFftScanView::on_baseband_event() {
    if (!bb_ok_) return;

    const uint32_t fseq = ipc_.fft_seq;
    if (fseq != last_fft_seq_) {
        last_fft_seq_ = fseq;
        handle_fft_frame();
    }

    const uint32_t lseq = ipc_.listen_seq;
    if (lseq != last_listen_seq_) {
        last_listen_seq_ = lseq;
        handle_listen_telemetry();
    }
}

void AmFftScanView::on_framesync() {
    if (!bb_ok_) return;

    const size_t nslots = cur_band().num_slots;
    for (size_t i = 0; i < nslots; ++i) {
        if (skip_ticks_[i] > 0U) {
            --skip_ticks_[i];
        }
    }

    if (listening_ && !manual_hold_ && voice_confirmed_) {
        if (ipc_.audio_unmute == 0U) {
            if (hang_frames_left_ > 0U) {
                --hang_frames_left_;
            } else {
                resume_scanning();
            }
        }
    }
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::AmFftScanView>();
}
