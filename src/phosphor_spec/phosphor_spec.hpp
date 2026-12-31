// SPDX-License-Identifier: GPL-2.0-or-later
// Real-Time Persistence Spectrum Analyzer (Phosphor Display).

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "phosphor_spec_ipc.hpp"

#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/theme.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace ui {

// Flicker-free 2D persistence heatmap spectrum widget.
// Accumulates 8 peak-detected FFT sub-slices per frame into a 4-bit packed
// 256x192 density/persistence bitmap in Bank 1 static .bss (zero heap usage)
// and blits scanline-by-scanline across any screen width (240px PortaPack / 320px PortaRF).
class PhosphorCanvasWidget : public Widget {
   public:
    static constexpr uint8_t kTrailFast = 0U;
    static constexpr uint8_t kTrailMed = 1U;
    static constexpr uint8_t kTrailLong = 2U;
    static constexpr uint8_t kTrailInf = 3U;

    static constexpr uint8_t kPalHeat = 0U;
    static constexpr uint8_t kPalFire = 1U;
    static constexpr uint8_t kPalPhos = 2U;

    std::function<void(int16_t bin)> on_marker_changed{};

    explicit PhosphorCanvasWidget(Rect parent_rect);
    ~PhosphorCanvasWidget() override = default;

    PhosphorCanvasWidget(const PhosphorCanvasWidget&) = delete;
    PhosphorCanvasWidget& operator=(const PhosphorCanvasWidget&) = delete;

    void configure_rect(Rect parent_rect);
    void clear();
    void set_palette(uint8_t pal) {
        palette_ = pal;
        set_dirty();
    }
    void set_show_peak_hold(bool on) {
        show_peak_ = on;
        set_dirty();
    }
    void set_frozen(bool frozen) {
        frozen_ = frozen;
        set_dirty();
    }
    void set_marker_bin(int16_t bin) {
        marker_bin_ = bin;
        set_dirty();
    }
    int16_t marker_bin() const { return marker_bin_; }
    uint8_t peak_val_at(uint8_t bin) const { return peak_val_u8_[bin]; }

    void push_slices(
        const uint8_t slices[PhosphorSpecIPC::kSlicesPerFrame][PhosphorSpecIPC::kFftBins],
        int32_t floor_u8,
        uint8_t trail_mode);

    void paint(Painter& painter) override;
    bool on_touch(TouchEvent event) override;

   private:
    static constexpr uint16_t kBins = PhosphorSpecIPC::kFftBins;  // 256
    static constexpr uint16_t kRows = 192U;
    static constexpr Dim kMaxScreenW = 320;

    // Stored in Bank 1 static .bss (24 KiB) to avoid ChibiOS M0 heap panic
    static uint8_t phosphor_[kRows][kBins / 2U];
    static uint8_t peak_row_[kBins];
    static uint8_t peak_val_u8_[kBins];
    static uint8_t x_to_bin_[kMaxScreenW];

    Dim disp_w_{240};
    Dim disp_h_{192};
    uint8_t palette_{kPalHeat};
    uint8_t decay_tick_{0};
    bool show_peak_{false};
    bool frozen_{false};
    int16_t marker_bin_{-1};

    void decay_phosphor(uint8_t trail_mode);
    inline void boost_cell(uint16_t bin, int32_t row, uint8_t amount);
};

class PhosphorSpecView : public View {
   public:
    explicit PhosphorSpecView(NavigationView& nav);
    ~PhosphorSpecView() override;

    void focus() override;
    void on_baseband_event() override;
    std::string title() const override { return "Phosphor Spec"; }

   private:
    // Default 2440 MHz (2.4 GHz ISM / BLE / Wi-Fi / Drone FHSS band)
    static constexpr rf::Frequency kDefaultFrequencyHz = 2'440'000'000LL;

    NavigationView& nav_;
    static PhosphorSpecIPC ipc_;

    bool bb_ok_{false};
    bool frozen_{false};
    uint8_t span_index_{PhosphorSpecIPC::kSpan20M};
    uint8_t trail_mode_{PhosphorCanvasWidget::kTrailMed};
    uint8_t palette_{PhosphorCanvasWidget::kPalHeat};
    bool show_peak_{false};
    int8_t floor_mode_{0};  // 0 = Auto, 1 = -10, 2 = 0, 3 = +10, 4 = +20
    uint32_t last_frame_seq_{0};
    int32_t auto_floor_u8_{32};
    uint8_t ui_div_{0};
    uint8_t last_rate_state_{255U};

    // Row 0: Frequency, AMP/LNA/VGA, tuning step (UI_POS_* for 240x320 & 320x480)
    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}};
    Text label_amp{{UI_POS_X(10) + 4, UI_POS_Y(0), UI_POS_WIDTH(1), UI_POS_HEIGHT(1)}, "A"};
    RFAmpField field_rf_amp{{UI_POS_X(11) + 4, UI_POS_Y(0)}};
    Text label_lna{{UI_POS_X(13) + 4, UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "LN"};
    LNAGainField field_lna{{UI_POS_X(15) + 4, UI_POS_Y(0)}};
    Text label_vga{{UI_POS_X(18) + 2, UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "VG"};
    VGAGainField field_vga{{UI_POS_X(20) + 2, UI_POS_Y(0)}};
    OptionsField field_step{
        {UI_POS_X_RIGHT(4), UI_POS_Y(0)},
        4,
        {
            {"10M", 10'000'000},
            {"5M", 5'000'000},
            {"1M", 1'000'000},
            {"100k", 100'000},
            {"25k", 25'000},
        }};

    // Row 1: Span, Decay Trail, Color Palette, Max-Hold Peak overlay
    Text label_span{{UI_POS_X(0), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Sp:"};
    OptionsField field_span{
        {UI_POS_X(3), UI_POS_Y(1) + 2},
        4,
        {
            {"20M", PhosphorSpecIPC::kSpan20M},
            {"10M", PhosphorSpecIPC::kSpan10M},
            {"5M", PhosphorSpecIPC::kSpan5M},
            {"2.5M", PhosphorSpecIPC::kSpan2M5},
            {"1M", PhosphorSpecIPC::kSpan1M},
            {"500k", PhosphorSpecIPC::kSpan500k},
        }};
    Text label_trail{{UI_POS_X(8), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Tr:"};
    OptionsField field_trail{
        {UI_POS_X(11), UI_POS_Y(1) + 2},
        4,
        {
            {"Fast", PhosphorCanvasWidget::kTrailFast},
            {"Med", PhosphorCanvasWidget::kTrailMed},
            {"Long", PhosphorCanvasWidget::kTrailLong},
            {"Inf", PhosphorCanvasWidget::kTrailInf},
        }};
    Text label_pal{{UI_POS_X(16), UI_POS_Y(1) + 2, UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "C:"};
    OptionsField field_pal{
        {UI_POS_X(18), UI_POS_Y(1) + 2},
        4,
        {
            {"Heat", PhosphorCanvasWidget::kPalHeat},
            {"Fire", PhosphorCanvasWidget::kPalFire},
            {"Phos", PhosphorCanvasWidget::kPalPhos},
        }};
    Text label_pk{{UI_POS_X_RIGHT(6), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Pk:"};
    OptionsField field_pk{
        {UI_POS_X_RIGHT(3), UI_POS_Y(1) + 2},
        3,
        {
            {"Off", 0},
            {"On", 1},
        }};

    // Row 2: Floor/Ref offset, Clear, Freeze, live FFT rate / CLIP badge
    Text label_flr{{UI_POS_X(0), 38, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Fl:"};
    OptionsField field_flr{
        {UI_POS_X(3), 38},
        4,
        {
            {"Auto", 0},
            {"-10", 1},
            {"0", 2},
            {"+10", 3},
            {"+20", 4},
        }};
    Button btn_clear{{UI_POS_X(8), 36, UI_POS_WIDTH(6), 20}, "Clr"};
    Button btn_freeze{{UI_POS_X(14) + 4, 36, UI_POS_WIDTH(6), 20}, "Frz"};
    Text text_rate{{UI_POS_X_RIGHT(8), 38, UI_POS_WIDTH(8) - 2, UI_POS_HEIGHT(1)}, "INIT..."};

    // Main full-width persistence phosphor spectrum canvas
    PhosphorCanvasWidget canvas_{{0, 58, UI_POS_MAXWIDTH, 192}};

    // Frequency axis labels (left / center / right)
    Text text_freq_lo{{UI_POS_X(0) + 2, UI_POS_Y_BOTTOM(3), UI_POS_WIDTH(9), UI_POS_HEIGHT(1)}, ""};
    Text text_freq_mid{{UI_POS_X_CENTER(9), UI_POS_Y_BOTTOM(3), UI_POS_WIDTH(9), UI_POS_HEIGHT(1)}, ""};
    Text text_freq_hi{{UI_POS_X_RIGHT(9), UI_POS_Y_BOTTOM(3), UI_POS_WIDTH(9) - 2, UI_POS_HEIGHT(1)}, ""};

    // Bottom live peak / touch marker readout
    Text text_marker{{UI_POS_X(0) + 2, UI_POS_Y_BOTTOM(2), UI_POS_MAXWIDTH - 4, UI_POS_HEIGHT(1)}, "Tap spectrum for marker"};

    uint32_t current_span_hz() const;
    void apply_radio_span();
    void update_freq_axis();
    void update_telemetry();
    void toggle_freeze();
    std::string format_mhz_short(int64_t freq_hz) const;
};

}  // namespace ui
