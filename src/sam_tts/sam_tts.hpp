// SPDX-License-Identifier: GPL-2.0-or-later
// SAM TTS standalone app (Cortex-M0 UI + real-time Cortex-M4 SAM synthesizer).

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "sam_tts_ipc.hpp"

#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/ui_textentry.hpp"
#include "ui/theme.hpp"
#include "ui/file.hpp"

#include <cstdint>
#include <cstddef>
#include <functional>
#include <string>

namespace ui {

// Focusable quick-select list of recent phrases (zero dynamic widget churn).
class PhraseHistoryWidget : public Widget {
   public:
    static constexpr size_t kMaxItems = 8;
    static constexpr size_t kMaxLen = 64;

    std::function<void(const char*)> on_activate{};

    explicit PhraseHistoryWidget(Rect parent_rect)
        : Widget{parent_rect} {
        set_focusable(true);
    }

    void clear() {
        count_ = 0;
        selected_ = 0;
        scroll_ = 0;
        set_dirty();
    }

    void push_front(const char* phrase);
    void append_loaded(const char* phrase);

    size_t count() const { return count_; }
    const char* item(size_t i) const { return (i < count_) ? items_[i] : ""; }
    const char* selected_item() const { return (count_ > 0) ? items_[selected_] : ""; }

    void paint(Painter& painter) override;
    bool on_key(KeyEvent event) override;
    bool on_encoder(EncoderEvent delta) override;
    bool on_touch(TouchEvent event) override;

   private:
    static constexpr Coord kRowHeight = 16;

    char items_[kMaxItems][kMaxLen]{};
    size_t count_{0};
    size_t selected_{0};
    size_t scroll_{0};

    size_t visible_rows() const {
        const Coord h = screen_rect().height();
        return (h > 4) ? static_cast<size_t>((h - 2) / kRowHeight) : 1U;
    }

    void set_selected(size_t idx);
};

class SamTtsView : public View {
   public:
    explicit SamTtsView(NavigationView& nav);
    ~SamTtsView() override;

    void focus() override;
    void on_baseband_event() override;
    std::string title() const override { return "SAM TTS"; }

   private:
    struct VoicePreset {
        const char* name;
        uint8_t speed;
        uint8_t pitch;
        uint8_t mouth;
        uint8_t throat;
    };

    static constexpr VoicePreset kPresets[] = {
        {"SAM", 72, 64, 128, 128},
        {"Elf", 72, 64, 160, 110},
        {"Robot", 92, 60, 190, 190},
        {"Stuffy", 82, 72, 105, 110},
        {"Old", 82, 32, 145, 145},
        {"Alien", 100, 64, 200, 150},
    };

    NavigationView& nav_;
    SamTtsIPC ipc_{};
    bool bb_ok_{false};
    std::string edit_buf_{};
    uint8_t mouth_{128};
    uint8_t throat_{128};

    // Row 0: Volume + Voice preset + live VU bar
    Text label_vol{{4, 2, 32, 16}, "Vol:"};
    AudioVolumeField field_volume{{36, 2}};
    Text label_voice{{58, 2, 32, 16}, "Vce:"};
    OptionsField field_voice{
        {90, 2},
        6,
        {
            {"SAM", 0},
            {"Elf", 1},
            {"Robot", 2},
            {"Stuffy", 3},
            {"Old", 4},
            {"Alien", 5},
        }};
    LevelBar bar_audio{{144, 6, 92, 10}, Color::green()};

    // Row 1: Current phrase display (click Edit to change)
    Text text_current{{4, 22, 232, 16}, ""};

    // Row 2: Action buttons
    Button btn_edit{{4, 42, 72, 22}, "Edit"};
    Button btn_speak{{84, 42, 72, 22}, "Speak"};
    Button btn_stop{{164, 42, 72, 22}, "Stop"};

    // Row 3: Fine voice parameters
    Text label_spd{{4, 68, 32, 16}, "Spd:"};
    NumberField field_speed{{36, 68}, 3, {20, 180}, 4, ' '};
    Text label_pit{{68, 68, 32, 16}, "Pit:"};
    NumberField field_pitch{{100, 68}, 3, {20, 180}, 4, ' '};
    Text label_sing{{134, 68, 40, 16}, "Sing:"};
    OptionsField field_sing{
        {174, 68},
        3,
        {
            {"Off", 0},
            {"On", 1},
        }};

    // Saved phrases header + list
    Text label_history{{4, 88, 232, 16}, "Recent (Select to speak):"};
    PhraseHistoryWidget list_history{{0, 104, 240, 180}};

    // Bottom status bar
    Text text_status{{4, 286, 232, 16}, "Starting SAM..."};

    void open_text_editor();
    void speak_text(const char* phrase);
    void stop_speech();
    void update_current_preview();
    void load_history();
    void save_history();
    void apply_preset(size_t idx);
};

}  // namespace ui
