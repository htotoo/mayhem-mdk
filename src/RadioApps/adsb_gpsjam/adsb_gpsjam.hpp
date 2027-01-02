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
#include "ui/ui_font_fixed_5x8.hpp"
#include "ui/ui_font_fixed_8x16.hpp"
#include "adsb_gpsjam_ipc.hpp"

#include <cstdint>

namespace ui {

enum class GpsHealth : uint8_t {
    Unknown = 0,   // Seen callsign/velocity only; no NIC/NACp yet
    Good = 1,      // NIC >= 7 and NACp >= 8
    Degraded = 2,  // NIC 1..6 or NACp 5..7
    Jammed = 3,    // NIC == 0 (TC 0/18/22) or NACp < 5
};

struct AircraftGpsEntry {
    uint32_t icao{0};
    char callsign[9]{};  // Null-terminated up to 8 chars
    uint8_t nic{0xFF};
    uint8_t nacp{0xFF};
    uint8_t sil{0xFF};
    uint8_t best_nic{0};
    uint8_t best_nacp{0};
    bool dropped{false};  // Previously good, then dropped to degraded/jammed
    uint16_t frames{0};
    uint32_t last_seen_sec{0};
    GpsHealth health{GpsHealth::Unknown};
};

struct GpsJamSummary {
    uint8_t total_ac{0};
    uint8_t eval_ac{0};
    uint8_t good_ac{0};
    uint8_t degraded_ac{0};
    uint8_t jammed_ac{0};
    uint8_t jam_pct{0};       // 0..100 interference index (GPSJam.org style)
    uint16_t drop_events{0};  // Count of sudden good -> bad GPS drops
    uint32_t adsb_frames{0};
    uint32_t preambles{0};
    bool bb_ok{false};
};

// Custom zero-allocation graphical + textual GPS interference dashboard widget:
//  - Top status card + horizontal interference gauge (green / yellow / red)
//  - Live 3-minute interference trend sparkline chart
//  - Sorted per-aircraft NIC / NACp / status table (jammed aircraft pinned on top)
class GpsJamDashboard : public Widget {
   public:
    static constexpr size_t kHistoryLen = 160U;  // Covers up to 320px+ wide displays
    static constexpr size_t kMaxAircraft = 32U;

    explicit GpsJamDashboard(Rect parent_rect)
        : Widget{parent_rect} {
    }

    void reset() {
        history_head_ = 0;
        history_count_ = 0;
        for (size_t i = 0; i < kHistoryLen; ++i) {
            history_pct_[i] = 0;
            history_valid_[i] = 0;
        }
        summary_ = {};
        ac_count_ = 0;
        set_dirty();
    }

    void set_data(const GpsJamSummary& summary, const AircraftGpsEntry* list, size_t count) {
        summary_ = summary;
        ac_count_ = (count <= kMaxAircraft) ? count : kMaxAircraft;
        for (size_t i = 0; i < ac_count_; ++i) {
            aircraft_[i] = list[i];
        }
        set_dirty();
    }

    void push_history(uint8_t pct, bool has_data) {
        history_pct_[history_head_] = pct;
        history_valid_[history_head_] = has_data ? 1U : 0U;
        history_head_ = (history_head_ + 1U) % kHistoryLen;
        if (history_count_ < kHistoryLen) {
            history_count_++;
        }
        set_dirty();
    }

    void paint(Painter& painter) override;

   private:
    GpsJamSummary summary_{};
    AircraftGpsEntry aircraft_[kMaxAircraft]{};
    size_t ac_count_{0};

    uint8_t history_pct_[kHistoryLen]{};
    uint8_t history_valid_[kHistoryLen]{};
    size_t history_head_{0};
    size_t history_count_{0};
};

class AdsbGpsJamView : public View {
   public:
    explicit AdsbGpsJamView(NavigationView& nav);
    ~AdsbGpsJamView() override;

    AdsbGpsJamView(const AdsbGpsJamView&) = delete;
    AdsbGpsJamView& operator=(const AdsbGpsJamView&) = delete;

    void focus() override;
    void on_framesync() override;
    void on_baseband_event() override;

   private:
    static constexpr size_t kMaxAircraft = GpsJamDashboard::kMaxAircraft;
    static constexpr uint32_t kAircraftExpireSec = 90U;

    static AdsbGpsJamIPC ipc_;

    NavigationView& nav_;
    AircraftGpsEntry aircraft_[kMaxAircraft]{};
    size_t ac_count_{0};

    uint32_t frame_ticks_{0};
    uint32_t uptime_sec_{0};
    uint16_t drop_events_{0};
    bool bb_ok_{false};

    void process_frame(const AdsbGpsJamIPC::Frame& f);
    AircraftGpsEntry* find_or_alloc_aircraft(uint32_t icao);
    void expire_old_aircraft();
    void rebuild_summary_and_refresh(bool push_hist);
    void reset_all();

    // Row 0: Frequency (1090.0 MHz) + Amp / LNA / VGA + Reset button
    RxFrequencyField field_frequency{{0, 0}, nav_};
    Labels top_labels{
        {{11 * 8, 0}, "A", Color::light_grey()},
        {{14 * 8, 0}, "L", Color::light_grey()},
        {{18 * 8, 0}, "V", Color::light_grey()},
    };
    RFAmpField field_rf_amp{{12 * 8, 0}};
    LNAGainField field_lna{{15 * 8, 0}};
    VGAGainField field_vga{{19 * 8, 0}};
    Button btn_reset{{22 * 8 + 4, 0, 56, 18}, "Reset"};

    // Main graphical + textual GPS interference dashboard
    GpsJamDashboard dashboard{{0, 20, 240, 284}};
};

}  // namespace ui
