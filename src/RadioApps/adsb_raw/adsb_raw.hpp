// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "ui/portapack.hpp"
#include "ui/baseband_api.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/ui_freq_field.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_helper.hpp"
#include "adsb_raw_ipc.hpp"

#include <cstdint>

namespace ui {

// Lightweight zero-allocation scrolling hex log widget for raw Mode-S / ADS-B frames.
class AdsbHexLogView : public Widget {
   public:
    static constexpr size_t kMaxLines = 20U;

    explicit AdsbHexLogView(Rect parent_rect)
        : Widget{parent_rect} {
    }

    void clear() {
        head_ = 0;
        count_ = 0;
        set_dirty();
    }

    void push_frame(const AdsbRawIPC::Frame& f) {
        lines_[head_] = f;
        head_ = (head_ + 1U) % kMaxLines;
        if (count_ < kMaxLines) {
            count_++;
        }
        set_dirty();
    }

    void paint(Painter& painter) override {
        const auto r = screen_rect();
        const auto bg = Theme::getInstance()->bg_darkest->background;
        painter.fill_rectangle(r, bg);

        if (count_ == 0U) {
            painter.draw_string(
                {static_cast<Coord>(r.left() + 4), static_cast<Coord>(r.top() + 8)},
                *Theme::getInstance()->fg_light,
                "Listening on 1090 MHz...");
            return;
        }

        const size_t visible = static_cast<size_t>(r.height() / 16);
        const size_t to_show = (count_ < visible) ? count_ : visible;
        const size_t first_idx = (head_ + kMaxLines - to_show) % kMaxLines;
        const bool wide_screen = (r.width() >= 300);

        static constexpr char kHex[] = "0123456789ABCDEF";
        char line_buf[40];

        for (size_t row = 0; row < to_show; ++row) {
            const auto& f = lines_[(first_idx + row) % kMaxLines];
            const size_t nbytes = (f.len <= 14U) ? f.len : 14U;
            size_t pos = 0;

            for (size_t b = 0; b < nbytes; ++b) {
                line_buf[pos++] = kHex[(f.data[b] >> 4) & 0x0FU];
                line_buf[pos++] = kHex[f.data[b] & 0x0FU];
            }

            if (wide_screen) {
                while (pos < 28U) {
                    line_buf[pos++] = ' ';
                }
                const uint8_t df = static_cast<uint8_t>(f.data[0] >> 3);
                line_buf[pos++] = ' ';
                line_buf[pos++] = 'D';
                line_buf[pos++] = 'F';
                line_buf[pos++] = static_cast<char>('0' + (df / 10U));
                line_buf[pos++] = static_cast<char>('0' + (df % 10U));
                if (!f.crc_ok) {
                    line_buf[pos++] = ' ';
                    line_buf[pos++] = '!';
                }
            }
            line_buf[pos] = '\0';

            const uint8_t df = static_cast<uint8_t>(f.data[0] >> 3);
            const Style* st = Theme::getInstance()->fg_yellow;
            if (f.crc_ok) {
                st = (df == 17U || df == 18U) ? Theme::getInstance()->fg_green
                                              : Theme::getInstance()->fg_cyan;
            }

            const Coord y = static_cast<Coord>(r.top() + static_cast<int>(row) * 16);
            painter.draw_string({static_cast<Coord>(r.left() + 4), y}, *st, std::string_view{line_buf, pos});
        }
    }

   private:
    AdsbRawIPC::Frame lines_[kMaxLines]{};
    size_t head_{0};
    size_t count_{0};
};

class AdsbRawView : public View {
   public:
    explicit AdsbRawView(NavigationView& nav);
    ~AdsbRawView() override;

    AdsbRawView(const AdsbRawView&) = delete;
    AdsbRawView& operator=(const AdsbRawView&) = delete;

    void focus() override;
    void on_baseband_event() override;

   private:
    static constexpr const char* kBasebandPath = "/APPS/adsb_raw.ppbb";

    // Shared M0 <-> M4 IPC struct (lives in standalone app .bss, outside M4 RAM).
    static AdsbRawIPC ipc_;

    NavigationView& nav_;
    bool paused_{false};

    void update_stats();

    // Row 0: Frequency (1090.0 MHz) + Amp / LNA / VGA (pre-wired to receiver_model)
    RxFrequencyField field_frequency{{0, 0}, nav_};
    Labels top_labels{
        {{11 * 8, 0}, "A", Color::light_grey()},
        {{15 * 8, 0}, "L", Color::light_grey()},
        {{20 * 8, 0}, "V", Color::light_grey()},
    };
    RFAmpField field_rf_amp{{12 * 8, 0}};
    LNAGainField field_lna{{16 * 8, 0}};
    VGAGainField field_vga{{21 * 8, 0}};

    // Row 1: Filter mode + Pause + Clear
    Labels ctrl_labels{
        {{0, 22}, "Mode", Color::light_grey()},
    };
    OptionsField field_filter{
        {5 * 8, 22},
        6,
        {{"CRC OK", 1},
         {"ALL", 0}}};
    Button btn_pause{{13 * 8, 19, 58, 22}, "Pause"};
    Button btn_clear{{21 * 8, 19, 58, 22}, "Clear"};

    // Row 2: Live packet statistics
    Text text_stats{{4, 44, 232, 16}, "BB: loading..."};

    // Body: Scrolling raw Mode-S / ADS-B hex dump
    AdsbHexLogView hex_log{{0, 62, 240, 226}};
};

}  // namespace ui
