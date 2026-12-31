// SPDX-License-Identifier: GPL-2.0-or-later
// Karplus-Strong 8-string polyphonic touchscreen synthesizer standalone app.

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "ks_synth_ipc.hpp"

#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/theme.hpp"

#include <cstdint>
#include <cstddef>
#include <functional>

namespace ui {

struct TuningScale {
    const char* name;
    const char* note_names[KsSynthIPC::kNumStrings];
    uint16_t freq_x10[KsSynthIPC::kNumStrings];  // Pitch in 0.1 Hz units (low -> high)
};

// Interactive 8-string harp/guitar touch surface:
// - Tap any string to pluck immediately (X position controls warm neck <-> bright bridge timbre)
// - Drag across strings to strum smoothly in either direction
// - D-pad / Encoder + Select also plays without touchscreen
// - Animates live damped string vibrations at 60 Hz
class StringBoardWidget : public Widget {
   public:
    std::function<void(uint8_t voice, uint8_t velocity, uint8_t pluck_pos)> on_pluck{};
    std::function<void(void)> on_strum_all{};

    explicit StringBoardWidget(Rect parent_rect)
        : Widget{parent_rect} {
        set_focusable(true);
    }

    StringBoardWidget(const StringBoardWidget&) = delete;
    StringBoardWidget& operator=(const StringBoardWidget&) = delete;

    void set_scale(const TuningScale* scale) {
        scale_ = scale;
        full_redraw_ = true;
        dirty_mask_ = 0xFFU;
        set_dirty();
    }

    void update_telemetry(const volatile uint8_t* env_array);
    void tick_animation();

    void paint(Painter& painter) override;
    void on_focus() override {
        dirty_mask_ |= static_cast<uint8_t>(1U << selected_string_);
        set_dirty();
    }
    void on_blur() override {
        dirty_mask_ |= static_cast<uint8_t>(1U << selected_string_);
        set_dirty();
    }
    bool on_touch(TouchEvent event) override;
    bool on_key(KeyEvent event) override;
    bool on_encoder(EncoderEvent delta) override;

   private:
    const TuningScale* scale_{nullptr};
    uint8_t visual_amp_[KsSynthIPC::kNumStrings]{};
    uint8_t prev_drawn_amp_[KsSynthIPC::kNumStrings]{};
    uint8_t dirty_mask_{0xFFU};
    bool full_redraw_{true};
    uint8_t phase_{0};
    uint8_t anim_div_{0};
    int8_t last_touch_string_{-1};
    uint8_t selected_string_{0};

    int8_t y_to_string(Coord screen_y) const;
    uint8_t x_to_pluck_pos(Coord screen_x) const;
    void draw_string_lane(Painter& painter, size_t i, bool draw_badge);
    void trigger_string(uint8_t idx, uint8_t velocity, uint8_t pluck_pos);
};

class KsSynthView : public View {
   public:
    explicit KsSynthView(NavigationView& nav);
    ~KsSynthView() override;

    void focus() override;
    void on_framesync() override;
    std::string title() const override { return "KS Strings"; }

   private:
    NavigationView& nav_;
    KsSynthIPC ipc_{};
    bool bb_ok_{false};
    size_t scale_idx_{0};

    // Staggered auto-strum state (triggered by Strum button or Select)
    bool strum_active_{false};
    bool strum_down_{true};
    uint8_t strum_step_{0};
    uint8_t strum_tick_{0};

    // Row 0: Volume + Instrument + Live VU bar
    Text label_vol{{4, 2, 32, 16}, "Vol:"};
    AudioVolumeField field_volume{{36, 2}};
    OptionsField field_inst{
        {58, 2},
        6,
        {
            {"Guitar", KsSynthIPC::kInstGuitar},
            {"Harp", KsSynthIPC::kInstHarp},
            {"Koto", KsSynthIPC::kInstKoto},
            {"Bass", KsSynthIPC::kInstBass},
            {"Sitar", KsSynthIPC::kInstSitar},
            {"Banjo", KsSynthIPC::kInstBanjo},
        }};
    LevelBar bar_audio{{114, 6, 122, 10}, Color::green()};

    // Row 1: Tuning/Scale + Decay + Strum & Mute buttons
    OptionsField field_scale{
        {4, 22},
        7,
        {
            {"C Maj", 0},
            {"A Min", 1},
            {"Open G", 2},
            {"E Min", 3},
            {"Japan", 4},
            {"Blues", 5},
            {"D Min", 6},
            {"Guitar", 7},
        }};
    OptionsField field_decay{
        {64, 22},
        4,
        {
            {"Shrt", 0},
            {"Med", 1},
            {"Long", 2},
        }};
    Button btn_strum{{102, 20, 66, 20}, "Strum"};
    Button btn_mute{{172, 20, 64, 20}, "Mute"};

    // Main touchscreen stringboard (dynamically sized to remaining screen height)
    StringBoardWidget board_{{0, 44, 240, 242}};

    // Bottom hint / status bar
    Text text_status{{4, 288, 232, 16}, "Tap or drag strings!"};

    void enqueue_pluck(uint8_t voice, uint8_t velocity, uint8_t pluck_pos);
    void start_strum();
    void palm_mute_all();
};

}  // namespace ui
