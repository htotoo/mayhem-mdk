// SPDX-License-Identifier: GPL-2.0-or-later
// Wideband FFT AM Scanner (Civil Airband, MilAir, CB 27 MHz, 10m Ham, Shortwave AM)
// with instant AM voice lock-on, adaptive spur rejection, and real-time voice/whistle filter.

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "am_fft_scan_ipc.hpp"

#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/theme.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace ui {

// Flicker-free panoramic AM spectrum widget.
// Renders learned static baseline (gray), live excess peaks (cyan/green), trigger threshold
// line, locked-out channel ticks (red), and active scan/RX cursor via atomic draw_pixels().
class AmSpecWidget : public Widget {
   public:
    static constexpr size_t kMaxSlots = 768U;
    static constexpr Dim kMaxW = 320;

    std::function<void(size_t slot_idx)> on_tap_slot{};

    explicit AmSpecWidget(Rect parent_rect)
        : Widget{parent_rect} {}

    AmSpecWidget(const AmSpecWidget&) = delete;
    AmSpecWidget& operator=(const AmSpecWidget&) = delete;

    void set_data(
        const uint8_t* live_u8,
        const uint8_t* base_u8,
        const uint8_t* lock_flags,
        size_t total_slots,
        uint8_t floor_u8,
        uint8_t thr_u8,
        int32_t active_slot,
        int32_t scan_slot,
        bool listening) {
        live_ = live_u8;
        base_ = base_u8;
        lock_ = lock_flags;
        total_slots_ = (total_slots > 0U && total_slots <= kMaxSlots) ? total_slots : kMaxSlots;
        floor_u8_ = floor_u8;
        thr_u8_ = thr_u8;
        active_slot_ = active_slot;
        scan_slot_ = scan_slot;
        listening_ = listening;
        set_dirty();
    }

    void paint(Painter& painter) override;
    bool on_touch(TouchEvent event) override;

   private:
    const uint8_t* live_{nullptr};
    const uint8_t* base_{nullptr};
    const uint8_t* lock_{nullptr};
    size_t total_slots_{kMaxSlots};
    uint8_t floor_u8_{40};
    uint8_t thr_u8_{38};
    int32_t active_slot_{-1};
    int32_t scan_slot_{-1};
    bool listening_{false};
};

// Tappable recent AM hits log widget (shows last detected calls with hit count & SNR).
class AmLogWidget : public Widget {
   public:
    static constexpr size_t kMaxEntries = 8U;

    struct Entry {
        int64_t freq_hz;
        uint16_t hits;
        int8_t peak_snr_db;
    };

    std::function<void(int64_t freq_hz)> on_select_freq{};

    explicit AmLogWidget(Rect parent_rect)
        : Widget{parent_rect} {}

    void record_hit(int64_t freq_hz, int8_t snr_db);
    void set_active_freq(int64_t freq_hz);
    void clear();

    void paint(Painter& painter) override;
    bool on_touch(TouchEvent event) override;

   private:
    Entry entries_[kMaxEntries]{};
    size_t count_{0};
    int64_t active_freq_hz_{0};
};

struct AmBandDef {
    const char* short_name;
    int64_t start_hz;
    int64_t end_hz;
    size_t num_slots;        // Baseline/panoramic slots (<= 768)
    uint8_t num_hops;        // Number of 2.4 MHz FFT hops covering the band
    uint8_t cal_sweeps;      // Calibration sweeps (~0.3-0.6s total)
    int64_t step_hz;         // Default channel snapping step
    int64_t snap_offset_hz;  // Offset for CB channels (+5000 Hz -> .x05..x95)
    bool allow_833;          // True for Civil Airband (allows 8.33 kHz grid)
};

class AmFftScanView : public View {
   public:
    explicit AmFftScanView(NavigationView& nav);
    ~AmFftScanView() override;

    void focus() override;
    void on_baseband_event() override;
    void on_framesync() override;
    std::string title() const override { return "AM FFT Scan"; }

   private:
    static constexpr size_t kMaxSlots = AmSpecWidget::kMaxSlots;  // 768
    static constexpr int64_t kHopStepHz = 2'400'000LL;
    static constexpr int64_t kLoDitherHz = 125'000LL;
    static constexpr uint32_t kScanBandwidthHz = 2'500'000U;
    static constexpr uint32_t kListenBandwidthHz = 1'750'000U;

    static constexpr uint8_t kBandAir = 0U;
    static constexpr uint8_t kBandMilLo = 1U;
    static constexpr uint8_t kBandMilHi = 2U;
    static constexpr uint8_t kBandCb = 3U;
    static constexpr uint8_t kBand10m = 4U;
    static constexpr uint8_t kBandSw = 5U;

    NavigationView& nav_;
    static AmFftScanIPC ipc_;

    // Panoramic channel/baseline tables in Bank 1 static .bss (zero M0 heap usage!)
    static uint8_t live_u8_[kMaxSlots];
    static uint16_t base_q4_[kMaxSlots];
    static uint8_t base_u8_[kMaxSlots];
    static uint8_t lock_flags_[kMaxSlots];
    static uint16_t skip_ticks_[kMaxSlots];

    bool bb_ok_{false};
    bool listening_{false};
    bool manual_hold_{false};
    bool grid_833_{false};
    bool voice_filter_{true};  // Rejects high-pitched whistles, dead carriers, and internal LO spurs

    uint8_t band_idx_{kBandAir};
    uint8_t thr_db_{12U};
    uint8_t hold_sec_{2U};
    uint8_t hop_idx_{0U};
    uint8_t hop_tag_{1U};
    uint32_t sweep_pass_{0U};
    uint8_t cal_sweeps_left_{6U};
    uint16_t locked_count_{0U};

    int64_t current_hop_center_hz_{119'200'000LL};
    int64_t listen_freq_hz_{118'100'000LL};
    int32_t listen_slot_{-1};
    int8_t pending_hit_snr_db_{0};
    uint8_t listen_floor_u8_{48U};
    uint8_t global_floor_u8_{48U};

    uint32_t last_fft_seq_{0U};
    uint32_t last_listen_seq_{0U};
    uint16_t hang_frames_left_{0U};
    uint16_t squelch_open_frames_{0U};
    uint8_t spec_div_{0U};

    // Real-time whistle / spur verification state during Listen mode
    bool voice_confirmed_{false};
    uint16_t verify_ticks_{0U};
    uint16_t voice_ticks_{0U};
    uint16_t whistle_ticks_{0U};
    uint16_t post_whistle_ticks_{0U};

    // Row 0: Volume, AMP/LNA/VGA, AM Band selector (UI_POS_* for 240x320 & 320x480)
    Text label_vol{{UI_POS_X(0), UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "V:"};
    AudioVolumeField field_volume{{UI_POS_X(2), UI_POS_Y(0)}};
    Text label_amp{{UI_POS_X(5), UI_POS_Y(0), UI_POS_WIDTH(1), UI_POS_HEIGHT(1)}, "A"};
    RFAmpField field_rf_amp{{UI_POS_X(6), UI_POS_Y(0)}};
    Text label_lna{{UI_POS_X(8), UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "LN"};
    LNAGainField field_lna{{UI_POS_X(10), UI_POS_Y(0)}};
    Text label_vga{{UI_POS_X(13), UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "VG"};
    VGAGainField field_vga{{UI_POS_X(15), UI_POS_Y(0)}};
    OptionsField field_band{
        {UI_POS_X_RIGHT(8), UI_POS_Y(0)},
        8,
        {
            {"Air118", kBandAir},
            {"Mil225", kBandMilLo},
            {"Mil302", kBandMilHi},
            {"CB 27M", kBandCb},
            {"10m AM", kBand10m},
            {"SW AM", kBandSw},
        }};

    // Row 1: Threshold, Hang Hold, Voice/Whistle Filter, Airband Grid, Calibrate Spurs button
    Text label_thr{{UI_POS_X(0), UI_POS_Y(1) + 2, UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "T:"};
    OptionsField field_thr{
        {UI_POS_X(2), UI_POS_Y(1) + 2},
        4,
        {
            {"+8dB", 8},
            {"+12d", 12},
            {"+16d", 16},
            {"+20d", 20},
            {"+26d", 26},
        }};
    Text label_hld{{UI_POS_X(7), UI_POS_Y(1) + 2, UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "H:"};
    OptionsField field_hld{
        {UI_POS_X(9), UI_POS_Y(1) + 2},
        2,
        {
            {"1s", 1},
            {"2s", 2},
            {"3s", 3},
            {"5s", 5},
        }};
    Text label_vf{{UI_POS_X(12), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "VF:"};
    OptionsField field_vf{
        {UI_POS_X(15), UI_POS_Y(1) + 2},
        3,
        {
            {"On", 1},
            {"Off", 0},
        }};
    OptionsField field_grd{
        {UI_POS_X(19), UI_POS_Y(1) + 2},
        3,
        {
            {"25k", 0},
            {"8.3", 1},
        }};
    Button btn_cal{{UI_POS_X_RIGHT(6), 17, UI_POS_WIDTH(6) - 2, 18}, "Cal"};

    // Row 2: Hold/Scan, Skip, Lockout, Clear Lockouts
    Button btn_hold{{UI_POS_X(0) + 2, 37, UI_POS_WIDTH(7), 20}, "Hold"};
    Button btn_skip{{UI_POS_X(7) + 6, 37, UI_POS_WIDTH(7), 20}, "Skip"};
    Button btn_lock{{UI_POS_X(15) + 2, 37, UI_POS_WIDTH(7), 20}, "Lock"};
    Button btn_clrl{{UI_POS_X_RIGHT(7), 37, UI_POS_WIDTH(7) - 2, 20}, "L:0"};

    // Row 3: Live status & active AM frequency banner
    Text text_banner{{UI_POS_X(0) + 4, 60, UI_POS_MAXWIDTH - 8, UI_POS_HEIGHT(1)}, "CAL: Learning spurs..."};

    // Row 4: RF Signal / SNR bar + Audio VU bar
    Text label_rf{{UI_POS_X(0) + 4, 77, UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "RF"};
    LevelBar bar_rf{{UI_POS_X(3), 80, (UI_POS_MAXWIDTH / 2) - 32, 10}, Color::cyan()};
    Text label_au{{(UI_POS_MAXWIDTH / 2) + 2, 77, UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "AU"};
    LevelBar bar_audio{{(UI_POS_MAXWIDTH / 2) + 22, 80, (UI_POS_MAXWIDTH / 2) - 26, 10}, Color::green()};

    // Panoramic band spectrum + axis labels
    AmSpecWidget spectrum_{{0, 94, UI_POS_MAXWIDTH, 88}};
    Text text_ax_lo{{UI_POS_X(0) + 2, 183, UI_POS_WIDTH(6), UI_POS_HEIGHT(1)}, "118.0"};
    Text text_ax_mid{{UI_POS_X_CENTER(6), 183, UI_POS_WIDTH(6), UI_POS_HEIGHT(1)}, "127.6"};
    Text text_ax_hi{{UI_POS_X_RIGHT(6), 183, UI_POS_WIDTH(6) - 2, UI_POS_HEIGHT(1)}, "137.2"};

    // Recent AM activity log (tappable to jump & listen)
    AmLogWidget log_{{0, 201, UI_POS_MAXWIDTH, 96}};

    const AmBandDef& cur_band() const;
    size_t freq_to_slot(int64_t freq_hz) const;
    int64_t slot_to_freq(size_t slot) const;
    int64_t snap_band_freq(int64_t freq_hz) const;
    uint8_t thr_db_to_u8(uint8_t db) const;

    void switch_band(uint8_t new_band);
    void start_calibration();
    void start_scan_hop(uint8_t hop);
    void enter_listen_mode(int64_t freq_hz, int8_t hit_snr_db, bool from_manual);
    void reject_spur_and_resume(uint16_t cooldown_frames, bool learn_baseline);
    void resume_scanning();
    void handle_fft_frame();
    void handle_listen_telemetry();
    void update_spectrum_view();
    void update_axis_labels();
    void update_lock_button();
    void update_banner_scan();
};

}  // namespace ui
