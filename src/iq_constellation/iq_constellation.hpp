// SPDX-License-Identifier: GPL-2.0-or-later
// Real-time I/Q Constellation Viewer (XY Phosphor Scope) standalone app.

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "iq_constellation_ipc.hpp"

#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/theme.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace ui {

// Flicker-free CRT phosphor persistence XY oscilloscope widget.
// Maintains a compact 4-bit packed persistence/density framebuffer (16 intensity levels)
// and blits scanline-by-scanline with an embedded graticule (unit circle, 0.5 circle,
// I/Q axes, and 45-degree diagonals) using draw_pixels() so the screen never flashes blank.
class ConstellationWidget : public Widget {
   public:
    static constexpr uint8_t kTrailOff = 0U;
    static constexpr uint8_t kTrailFast = 1U;
    static constexpr uint8_t kTrailMed = 2U;
    static constexpr uint8_t kTrailLong = 3U;
    static constexpr uint8_t kTrailInf = 4U;

    std::function<void(void)> on_tap{};

    explicit ConstellationWidget(Rect parent_rect);
    ~ConstellationWidget() override;

    ConstellationWidget(const ConstellationWidget&) = delete;
    ConstellationWidget& operator=(const ConstellationWidget&) = delete;

    void configure_scope(Rect parent_rect, Dim desired_grid);
    void clear();
    void set_frozen(bool frozen);
    void push_frame(const IqPoint* pts, size_t count, bool vector_mode, uint8_t trail_mode);

    void paint(Painter& painter) override;
    bool on_touch(TouchEvent event) override;

   private:
    static constexpr Dim kMaxGrid = 256;
    static constexpr size_t kMaxPhosphorBytes = (static_cast<size_t>(kMaxGrid) * static_cast<size_t>(kMaxGrid)) >> 1;

    // Stored in standalone Bank 1 static .bss (88 KiB One / 128 KiB Pro) so we
    // never touch the small M0 ChibiOS heap (which panics on large malloc()).
    static uint8_t phosphor_[kMaxPhosphorBytes];
    static int16_t outer_x_[kMaxGrid];
    static int16_t inner_x_[kMaxGrid];

    size_t phosphor_bytes_{0};
    Dim grid_size_{0};
    uint8_t decay_tick_{0};
    bool frozen_{false};
    bool border_dirty_{true};

    void build_circle_lut();
    void decay_phosphor(uint8_t trail_mode);
    inline void add_pixel(int32_t x, int32_t y, uint8_t boost);
    void draw_vec_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t boost);
};

class IqConstellationView : public View {
   public:
    explicit IqConstellationView(NavigationView& nav);
    ~IqConstellationView() override;

    void focus() override;
    void on_baseband_event() override;
    std::string title() const override { return "IQ XY Scope"; }

   private:
    static constexpr rf::Frequency kDefaultFrequencyHz = 103'300'000LL;
    static constexpr uint32_t kHardwareBandwidthHz = 1'750'000U;

    NavigationView& nav_;
    static IqConstellationIPC ipc_;

    bool bb_ok_{false};
    bool frozen_{false};
    uint8_t bw_index_{IqConstellationIPC::kBw200k};
    uint8_t gain_mode_{IqConstellationIPC::kGainAuto};
    uint8_t avg_count_{1U};
    uint8_t trail_mode_{ConstellationWidget::kTrailMed};
    bool vector_mode_{false};
    uint32_t last_frame_seq_{0};
    uint8_t stats_div_{0};
    uint8_t last_shape_code_{255U};
    uint8_t last_pk_{255U};
    uint8_t last_sp_{255U};

    // Row 0: RF frequency, AMP/LNA/VGA, step (dynamic UI_POS_* for 240x320 PortaPack & 320x480 PortaRF)
    RxFrequencyField field_frequency{{UI_POS_X(0), UI_POS_Y(0)}};
    Text label_amp{{UI_POS_X(10) + 4, UI_POS_Y(0), UI_POS_WIDTH(1), UI_POS_HEIGHT(1)}, "A"};
    RFAmpField field_rf_amp{{UI_POS_X(11) + 4, UI_POS_Y(0)}};
    Text label_lna{{UI_POS_X(13) + 4, UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "LN"};
    LNAGainField field_lna{{UI_POS_X(15) + 4, UI_POS_Y(0)}};
    Text label_vga{{UI_POS_X(18) + 2, UI_POS_Y(0), UI_POS_WIDTH(2), UI_POS_HEIGHT(1)}, "VG"};
    VGAGainField field_vga{{UI_POS_X(20) + 2, UI_POS_Y(0)}};
    OptionsField field_step{
        {UI_POS_X_RIGHT(5), UI_POS_Y(0)},
        5,
        {
            {"1M", 1'000'000},
            {"100k", 100'000},
            {"25k", 25'000},
            {"10k", 10'000},
            {"1k", 1'000},
        }};

    // Row 1: Channel BW, Gain, Averaging, Plot Mode
    Text label_bw{{UI_POS_X(0), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "BW:"};
    OptionsField field_bw{
        {UI_POS_X(3), UI_POS_Y(1) + 2},
        5,
        {
            {"750k", IqConstellationIPC::kBw750k},
            {"200k", IqConstellationIPC::kBw200k},
            {"80k", IqConstellationIPC::kBw80k},
            {"25k", IqConstellationIPC::kBw25k},
            {"12.5k", IqConstellationIPC::kBw12k5},
            {"6k", IqConstellationIPC::kBw6k},
        }};
    Text label_gain{{UI_POS_X(8) + 4, UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Gn:"};
    OptionsField field_gain{
        {UI_POS_X(11) + 4, UI_POS_Y(1) + 2},
        4,
        {
            {"Auto", IqConstellationIPC::kGainAuto},
            {"1x", IqConstellationIPC::kGain1x},
            {"2x", IqConstellationIPC::kGain2x},
            {"4x", IqConstellationIPC::kGain4x},
            {"8x", IqConstellationIPC::kGain8x},
            {"16x", IqConstellationIPC::kGain16x},
        }};
    Text label_avg{{UI_POS_X(16), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Av:"};
    OptionsField field_avg{
        {UI_POS_X(19), UI_POS_Y(1) + 2},
        2,
        {
            {"1x", 1},
            {"2x", 2},
            {"4x", 4},
            {"8x", 8},
        }};
    Text label_mode{{UI_POS_X_RIGHT(6), UI_POS_Y(1) + 2, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Md:"};
    OptionsField field_mode{
        {UI_POS_X_RIGHT(3), UI_POS_Y(1) + 2},
        3,
        {
            {"Dot", 0},
            {"Vec", 1},
        }};

    // Row 2: Persistence trail, Clear, Freeze, RF level bar
    Text label_trail{{UI_POS_X(0), 38, UI_POS_WIDTH(3), UI_POS_HEIGHT(1)}, "Tr:"};
    OptionsField field_trail{
        {UI_POS_X(3), 38},
        4,
        {
            {"Off", ConstellationWidget::kTrailOff},
            {"Fast", ConstellationWidget::kTrailFast},
            {"Med", ConstellationWidget::kTrailMed},
            {"Long", ConstellationWidget::kTrailLong},
            {"Inf", ConstellationWidget::kTrailInf},
        }};
    Button btn_clear{{UI_POS_X(8), 36, UI_POS_WIDTH(6), 20}, "Clr"};
    Button btn_freeze{{UI_POS_X(14) + 4, 36, UI_POS_WIDTH(6), 20}, "Frz"};
    LevelBar bar_rf{{UI_POS_X(21), 41, UI_POS_WIDTH_REMAINING(21) - 4, 10}, Color::cyan()};

    // Main XY constellation CRT scope (sized dynamically in constructor)
    ConstellationWidget scope_{{0, 60, 192, 192}};

    // Bottom telemetry readout & live modulation hint
    Text text_stats{{UI_POS_X(0) + 4, UI_POS_Y_BOTTOM(2), UI_POS_WIDTH_REMAINING(11) - 8, UI_POS_HEIGHT(1)}, "Pk:  0% Sp:  0%"};
    Text text_shape{{UI_POS_X_RIGHT(11), UI_POS_Y_BOTTOM(2), UI_POS_WIDTH(11) - 4, UI_POS_HEIGHT(1)}, "WAIT..."};

    void push_baseband_config();
    void toggle_freeze();
    void update_telemetry_text();
};

}  // namespace ui
