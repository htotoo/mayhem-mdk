// SPDX-License-Identifier: GPL-2.0-or-later
#include "adsb_gpsjam.hpp"

#include <cstring>

using namespace portapack;

namespace ui {

namespace {

// DO-260B Type Code -> NIC (Navigation Integrity Category) lookup.
// Returns 0xFF for Type Codes that do not carry a position NIC.
uint8_t tc_to_nic(uint8_t tc) {
    switch (tc) {
        case 0:
            return 0;  // No Position Information
        case 9:
            return 11;
        case 10:
            return 10;
        case 11:
            return 8;
        case 12:
            return 7;
        case 13:
            return 6;
        case 14:
            return 5;
        case 15:
            return 4;
        case 16:
            return 2;
        case 17:
            return 1;
        case 18:
            return 0;  // Unknown / No GPS integrity
        case 20:
            return 11;
        case 21:
            return 10;
        case 22:
            return 0;  // Unknown / No GPS integrity
        default:
            return 0xFF;
    }
}

void decode_callsign(const uint8_t* raw, char out[9]) {
    static constexpr char kLut[65] =
        "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";
    uint64_t coded = 0;
    for (size_t i = 5; i < 11; ++i) {
        coded = (coded << 8) | raw[i];
    }
    for (size_t i = 0; i < 8; ++i) {
        const char ch = kLut[(coded >> 42) & 0x3FU];
        out[i] = (ch == '#') ? ' ' : ch;
        coded <<= 6;
    }
    out[8] = '\0';
}

GpsHealth evaluate_health(const AircraftGpsEntry& ac) {
    const bool has_nic = (ac.nic != 0xFF);
    const bool has_nacp = (ac.nacp != 0xFF);
    if (!has_nic && !has_nacp) {
        return GpsHealth::Unknown;
    }
    // GPSJam.org / DO-260B bad-GPS criteria:
    //   - NIC == 0 (TC 0, TC 18, TC 22)
    //   - NACp < 5 (especially NACp == 0: >10 NM / unknown accuracy)
    if ((has_nic && ac.nic == 0) || (has_nacp && ac.nacp < 5)) {
        return GpsHealth::Jammed;
    }
    // Degraded GNSS accuracy: NACp 5..7 or NIC 1..6 (or SIL == 0 with NACp < 8)
    if ((has_nacp && ac.nacp < 8) || (has_nic && ac.nic < 7)) {
        return GpsHealth::Degraded;
    }
    return GpsHealth::Good;
}

Color level_color(uint8_t pct, bool has_data) {
    if (!has_data) return Color::light_grey();
    if (pct >= 10U) return Color::red();
    if (pct >= 2U) return Color::yellow();
    return Color::green();
}

void format_hex6(uint32_t v, char out[7]) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (int i = 5; i >= 0; --i) {
        out[i] = kHex[v & 0x0FU];
        v >>= 4;
    }
    out[6] = '\0';
}

void format_u2_or_dash(uint8_t v, char out[3]) {
    if (v == 0xFF) {
        out[0] = ' ';
        out[1] = '-';
    } else if (v >= 10U) {
        out[0] = static_cast<char>('0' + (v / 10U));
        out[1] = static_cast<char>('0' + (v % 10U));
    } else {
        out[0] = ' ';
        out[1] = static_cast<char>('0' + v);
    }
    out[2] = '\0';
}

}  // namespace

/* GpsJamDashboard *******************************************************/

void GpsJamDashboard::paint(Painter& painter) {
    const auto r = screen_rect();
    const Coord x0 = r.left();
    const Coord y0 = r.top();
    const Coord w = r.width();
    const Coord h = r.height();

    const Color bg_darkest = Theme::getInstance()->bg_darkest->background;
    const Color bg_card = Color(20, 24, 34);
    const Color border_c = Color(56, 64, 84);
    const Style s5_light{font::fixed_5x8(), bg_card, Color::light_grey()};
    const Style s5_dark{font::fixed_5x8(), bg_darkest, Color::light_grey()};

    painter.fill_rectangle(r, bg_darkest);

    // --- 1. Status Card + Horizontal Interference Gauge (y: 0..56) ---
    const Coord card_x = static_cast<Coord>(x0 + 4);
    const Coord card_y = static_cast<Coord>(y0 + 2);
    const Coord card_w = static_cast<Coord>(w - 8);
    const Coord card_h = 54;
    painter.fill_rectangle({card_x, card_y, card_w, card_h}, bg_card);
    painter.draw_rectangle({card_x, card_y, card_w, card_h}, border_c);

    const bool has_eval = summary_.eval_ac > 0;
    const Color status_col = !summary_.bb_ok
                                 ? Color::red()
                                 : level_color(summary_.jam_pct, has_eval);

    const char* status_text = "NO DATA";
    const char* status_sub = "Varakozas ADS-B jelekre...";
    if (!summary_.bb_ok) {
        status_text = "BB HIBA";
        status_sub = "Baseband inditas sikertelen";
    } else if (!has_eval) {
        status_text = "KERESES";
        status_sub = (summary_.total_ac > 0) ? "Van gep, NIC/NACp varas..." : "Varakozas 1090 MHz jelekre";
    } else if (summary_.jam_pct >= 10U || summary_.jammed_ac >= 2U) {
        status_text = "GPS ZAVAR!";
        status_sub = "Eros GNSS/GPS zavaras eszlelve";
    } else if (summary_.jam_pct >= 2U || summary_.jammed_ac > 0 || summary_.degraded_ac > 0) {
        status_text = "ENYHE ZAVAR";
        status_sub = "Romlo GPS pontossag a kozelben";
    } else {
        status_text = "TISZTA (OK)";
        status_sub = "Nincs GPS zavar a kornyeken";
    }

    // Colored status pill on top-left of card
    const Style badge_style{font::fixed_8x16(), status_col, Color::black()};
    painter.fill_rectangle({static_cast<Coord>(card_x + 4), static_cast<Coord>(card_y + 4), 104, 18}, status_col);
    painter.draw_string({static_cast<Coord>(card_x + 8), static_cast<Coord>(card_y + 5)}, badge_style, status_text);

    // Big percentage readout on top-right
    const std::string pct_str = has_eval ? (to_string_dec_uint(summary_.jam_pct) + "%") : "--%";
    const Style pct_style{font::fixed_8x16(), bg_card, status_col};
    const Coord pct_x = static_cast<Coord>(card_x + card_w - static_cast<Coord>(pct_str.size() * 8) - 6);
    painter.draw_string({pct_x, static_cast<Coord>(card_y + 5)}, pct_style, pct_str);

    // Hungarian textual verdict line (5x8)
    painter.draw_string({static_cast<Coord>(card_x + 5), static_cast<Coord>(card_y + 25)}, s5_light, status_sub);

    // Horizontal segmented interference gauge (y: +35..+44)
    const Coord bar_x = static_cast<Coord>(card_x + 5);
    const Coord bar_y = static_cast<Coord>(card_y + 36);
    const Coord bar_w = static_cast<Coord>(card_w - 10);
    const Coord bar_h = 8;
    painter.fill_rectangle({bar_x, bar_y, bar_w, bar_h}, Color(36, 40, 54));
    // Subtle threshold ticks at 2% and 10% (mapped on visual 0..100 scale)
    const Coord tick10 = static_cast<Coord>(bar_x + (bar_w * 10) / 100);
    const Coord tick50 = static_cast<Coord>(bar_x + bar_w / 2);
    painter.draw_vline({tick10, bar_y}, bar_h, Color(96, 96, 40));
    painter.draw_vline({tick50, bar_y}, bar_h, Color(96, 48, 48));
    if (has_eval) {
        int fill_w = (static_cast<int>(bar_w) * static_cast<int>(summary_.jam_pct)) / 100;
        if (fill_w < 3 && summary_.jam_pct > 0) fill_w = 3;
        if (fill_w == 0) fill_w = 4;  // Minimal green active bar when 0% & CLEAR
        if (fill_w > bar_w) fill_w = bar_w;
        painter.fill_rectangle({bar_x, bar_y, fill_w, bar_h}, status_col);
    }

    // Counters footer inside card (y: +45)
    const std::string cnt_str =
        "AC:" + to_string_dec_uint(summary_.total_ac) +
        " OK:" + to_string_dec_uint(summary_.good_ac) +
        " Deg:" + to_string_dec_uint(summary_.degraded_ac) +
        " Bad:" + to_string_dec_uint(summary_.jammed_ac) +
        " Drp:" + to_string_dec_uint(summary_.drop_events);
    painter.draw_string({static_cast<Coord>(card_x + 5), static_cast<Coord>(card_y + 45)}, s5_light, cnt_str);

    // --- 2. Live Trend Graph (y: 60..112) ---
    const Coord gr_x = static_cast<Coord>(x0 + 4);
    const Coord gr_y = static_cast<Coord>(y0 + 60);
    const Coord gr_w = static_cast<Coord>(w - 8);
    const Coord gr_h = 52;
    painter.fill_rectangle({gr_x, gr_y, gr_w, gr_h}, Color(12, 16, 24));
    painter.draw_rectangle({gr_x, gr_y, gr_w, gr_h}, border_c);

    // Graph header & reference lines
    const Style s5_graph{font::fixed_5x8(), Color(12, 16, 24), Color::light_grey()};
    painter.draw_string({static_cast<Coord>(gr_x + 3), static_cast<Coord>(gr_y + 2)}, s5_graph,
                        "Zavar trend (2s/oszlop)  ES:" + to_string_dec_uint(summary_.adsb_frames));

    const Coord plot_top = static_cast<Coord>(gr_y + 12);
    const Coord plot_h = static_cast<Coord>(gr_h - 14);
    const Coord plot_bottom = static_cast<Coord>(plot_top + plot_h);
    const Coord mid_y = static_cast<Coord>(plot_top + plot_h / 2);
    const Coord warn_y = static_cast<Coord>(plot_bottom - (plot_h * 10) / 100);

    painter.draw_hline({static_cast<Coord>(gr_x + 1), mid_y}, static_cast<Coord>(gr_w - 2), Color(32, 38, 52));
    painter.draw_hline({static_cast<Coord>(gr_x + 1), warn_y}, static_cast<Coord>(gr_w - 2), Color(52, 46, 24));

    const size_t max_cols = static_cast<size_t>((gr_w - 6) / 2);
    const size_t show_cols = (history_count_ < max_cols) ? history_count_ : max_cols;
    const size_t start_idx = (history_head_ + kHistoryLen - show_cols) % kHistoryLen;

    for (size_t i = 0; i < show_cols; ++i) {
        const size_t idx = (start_idx + i) % kHistoryLen;
        const Coord bx = static_cast<Coord>(gr_x + 3 + static_cast<Coord>(i * 2));
        if (!history_valid_[idx]) {
            painter.fill_rectangle({bx, static_cast<Coord>(plot_bottom - 2), 1, 2}, Color(48, 52, 64));
            continue;
        }
        const uint8_t pct = history_pct_[idx];
        int bh = (static_cast<int>(plot_h) * static_cast<int>(pct)) / 100;
        if (bh < 2) bh = 2;  // Visible green baseline when 0% interference
        if (bh > plot_h) bh = plot_h;
        const Color c = level_color(pct, true);
        painter.fill_rectangle({bx, static_cast<Coord>(plot_bottom - bh), 2, bh}, c);
    }

    // --- 3. Per-Aircraft Table (y: 116..bottom) ---
    const Coord tbl_y = static_cast<Coord>(y0 + 116);
    painter.draw_string({static_cast<Coord>(x0 + 4), tbl_y}, s5_dark, "ICAO   CALLSIGN NIC NAC ALLAPOT");
    painter.draw_hline({static_cast<Coord>(x0 + 4), static_cast<Coord>(tbl_y + 9)}, static_cast<Coord>(w - 8), border_c);

    const Coord list_top = static_cast<Coord>(tbl_y + 12);
    const int avail_h = static_cast<int>(y0 + h - list_top);
    const bool use_compact = (avail_h < 110);
    const int row_h = use_compact ? 10 : 16;
    const size_t max_rows = (avail_h > 0) ? static_cast<size_t>(avail_h / row_h) : 0U;

    if (ac_count_ == 0U) {
        painter.draw_string(
            {static_cast<Coord>(x0 + 4), static_cast<Coord>(list_top + 4)},
            *Theme::getInstance()->fg_light,
            "Nincs meg vett repulogep...");
        return;
    }

    const size_t rows = (ac_count_ < max_rows) ? ac_count_ : max_rows;
    char hex_buf[7];
    char nic_buf[3];
    char nac_buf[3];

    for (size_t i = 0; i < rows; ++i) {
        const auto& ac = aircraft_[i];
        format_hex6(ac.icao, hex_buf);
        format_u2_or_dash(ac.nic, nic_buf);
        format_u2_or_dash(ac.nacp, nac_buf);

        const char* st_str = "---";
        Color row_col = Color::light_grey();
        switch (ac.health) {
            case GpsHealth::Jammed:
                st_str = ac.dropped ? "DRP" : "JAM";
                row_col = Color::red();
                break;
            case GpsHealth::Degraded:
                st_str = "DEG";
                row_col = Color::yellow();
                break;
            case GpsHealth::Good:
                st_str = "OK ";
                row_col = Color::green();
                break;
            default:
                st_str = "...";
                row_col = Color::light_grey();
                break;
        }

        // Format compact 29-char row: "4A1B2C WZZ1234  11 10  OK "
        char line[32];
        size_t p = 0;
        for (size_t k = 0; k < 6; ++k) line[p++] = hex_buf[k];
        line[p++] = ' ';
        for (size_t k = 0; k < 8; ++k) {
            line[p++] = (ac.callsign[k] != '\0') ? ac.callsign[k] : ' ';
        }
        line[p++] = ' ';
        line[p++] = nic_buf[0];
        line[p++] = nic_buf[1];
        line[p++] = ' ';
        line[p++] = nac_buf[0];
        line[p++] = nac_buf[1];
        line[p++] = ' ';
        line[p++] = ' ';
        line[p++] = st_str[0];
        line[p++] = st_str[1];
        line[p++] = st_str[2];
        line[p] = '\0';

        const Style row_style{use_compact ? font::fixed_5x8() : font::fixed_8x16(), bg_darkest, row_col};
        const Coord ry = static_cast<Coord>(list_top + static_cast<int>(i) * row_h);
        painter.draw_string({static_cast<Coord>(x0 + 4), ry}, row_style, std::string_view{line, p});
    }
}

/* AdsbGpsJamView ********************************************************/

AdsbGpsJamIPC AdsbGpsJamView::ipc_{};

AdsbGpsJamView::AdsbGpsJamView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);
    btn_reset.set_parent_rect({static_cast<Coord>(sw - 52), 0, 50, 18});
    dashboard.set_parent_rect({0, 20, sw, static_cast<Coord>(sh - 20)});

    add_children({
        &field_frequency,
        &top_labels,
        &field_rf_amp,
        &field_lna,
        &field_vga,
        &btn_reset,
        &dashboard,
    });

    // ADS-B at 1090 MHz is zero-IF (DC-centered, no -fs/4 offset).
    receiver_model.set_use_quarter_rate_offset(false);
    receiver_model.set_sampling_rate(AdsbGpsJamIPC::kBasebandSampleRate);
    receiver_model.set_baseband_bandwidth(AdsbGpsJamIPC::kBasebandBandwidth);

    // Known-good HackRF ADS-B defaults: 1090 MHz, RF Amp ON, LNA 32, VGA 32.
    field_frequency.set_step(1'000'000LL);
    field_frequency.set_value(AdsbGpsJamIPC::kDefaultFrequencyHz);
    field_rf_amp.set_value(1);

    btn_reset.on_select = [this](Button&) {
        reset_all();
    };

    ipc_ = {};
    bb_ok_ = baseband::run_image(ipc_);
    if (bb_ok_) {
        bb_ok_ = receiver_model.enable();
    }

    rebuild_summary_and_refresh(false);
}

AdsbGpsJamView::~AdsbGpsJamView() {
    receiver_model.disable();
    baseband::shutdown();
    Theme::destroy();
}

void AdsbGpsJamView::focus() {
    field_vga.focus();
}

void AdsbGpsJamView::reset_all() {
    ac_count_ = 0;
    drop_events_ = 0;
    dashboard.reset();
    rebuild_summary_and_refresh(false);
}

AircraftGpsEntry* AdsbGpsJamView::find_or_alloc_aircraft(uint32_t icao) {
    for (size_t i = 0; i < ac_count_; ++i) {
        if (aircraft_[i].icao == icao) {
            return &aircraft_[i];
        }
    }

    if (ac_count_ < kMaxAircraft) {
        auto& slot = aircraft_[ac_count_++];
        slot = {};
        slot.icao = icao;
        return &slot;
    }

    // Evict oldest entry (preferring non-jammed entries so jammed aircraft stay tracked).
    size_t victim = 0;
    for (size_t i = 1; i < ac_count_; ++i) {
        const bool i_jam = (aircraft_[i].health == GpsHealth::Jammed);
        const bool v_jam = (aircraft_[victim].health == GpsHealth::Jammed);
        if (!i_jam && v_jam) {
            victim = i;
        } else if (i_jam == v_jam && aircraft_[i].last_seen_sec < aircraft_[victim].last_seen_sec) {
            victim = i;
        }
    }

    auto& slot = aircraft_[victim];
    slot = {};
    slot.icao = icao;
    return &slot;
}

void AdsbGpsJamView::process_frame(const AdsbGpsJamIPC::Frame& f) {
    const uint32_t icao =
        (static_cast<uint32_t>(f.data[1]) << 16) |
        (static_cast<uint32_t>(f.data[2]) << 8) |
        static_cast<uint32_t>(f.data[3]);
    if (icao == 0U) {
        return;
    }

    auto* ac = find_or_alloc_aircraft(icao);
    ac->last_seen_sec = uptime_sec_;
    ac->frames++;

    const GpsHealth prev_health = ac->health;
    const uint8_t tc = static_cast<uint8_t>(f.data[4] >> 3);

    if (tc >= 1U && tc <= 4U) {
        // Aircraft Identification (Callsign)
        decode_callsign(f.data, ac->callsign);
    } else if (tc == 31U) {
        // Aircraft Operational Status (DO-260A/B): NACp + SIL
        const uint8_t subtype = static_cast<uint8_t>(f.data[4] & 0x07U);
        if (subtype <= 1U) {
            const uint8_t nacp = static_cast<uint8_t>(f.data[9] & 0x0FU);
            const uint8_t sil = static_cast<uint8_t>((f.data[10] >> 4) & 0x03U);
            ac->nacp = nacp;
            ac->sil = sil;
            if (nacp > ac->best_nacp) {
                ac->best_nacp = nacp;
            }
        }
    } else {
        const uint8_t nic = tc_to_nic(tc);
        if (nic != 0xFF) {
            ac->nic = nic;
            if (nic > ac->best_nic) {
                ac->best_nic = nic;
            }
        }
    }

    ac->health = evaluate_health(*ac);

    // Detect sudden degradation (was Good -> now Jammed/Degraded)
    if (prev_health == GpsHealth::Good &&
        (ac->health == GpsHealth::Jammed || ac->health == GpsHealth::Degraded)) {
        ac->dropped = true;
        drop_events_++;
    } else if (ac->health == GpsHealth::Good) {
        ac->dropped = false;
    }
}

void AdsbGpsJamView::expire_old_aircraft() {
    size_t dst = 0;
    for (size_t i = 0; i < ac_count_; ++i) {
        if ((uptime_sec_ - aircraft_[i].last_seen_sec) <= kAircraftExpireSec) {
            if (dst != i) {
                aircraft_[dst] = aircraft_[i];
            }
            dst++;
        }
    }
    ac_count_ = dst;
}

void AdsbGpsJamView::rebuild_summary_and_refresh(bool push_hist) {
    // Sort aircraft in-place: Jammed > Degraded > Good > Unknown, then most recently seen.
    for (size_t i = 1; i < ac_count_; ++i) {
        const AircraftGpsEntry key = aircraft_[i];
        size_t j = i;
        while (j > 0) {
            const auto& prev = aircraft_[j - 1];
            const bool higher_sev = static_cast<uint8_t>(key.health) > static_cast<uint8_t>(prev.health);
            const bool same_sev_newer = (key.health == prev.health) && (key.last_seen_sec > prev.last_seen_sec);
            if (!higher_sev && !same_sev_newer) {
                break;
            }
            aircraft_[j] = aircraft_[j - 1];
            j--;
        }
        aircraft_[j] = key;
    }

    GpsJamSummary s{};
    s.bb_ok = bb_ok_;
    s.total_ac = static_cast<uint8_t>(ac_count_);
    s.drop_events = drop_events_;
    s.adsb_frames = ipc_.adsb_frames;
    s.preambles = ipc_.total_preambles;

    for (size_t i = 0; i < ac_count_; ++i) {
        switch (aircraft_[i].health) {
            case GpsHealth::Good:
                s.good_ac++;
                break;
            case GpsHealth::Degraded:
                s.degraded_ac++;
                break;
            case GpsHealth::Jammed:
                s.jammed_ac++;
                break;
            default:
                break;
        }
    }

    s.eval_ac = static_cast<uint8_t>(s.good_ac + s.degraded_ac + s.jammed_ac);
    if (s.eval_ac > 0U) {
        const uint32_t weighted = static_cast<uint32_t>(s.jammed_ac) * 100U +
                                  static_cast<uint32_t>(s.degraded_ac) * 50U;
        uint32_t pct = (weighted + (s.eval_ac / 2U)) / s.eval_ac;
        if (pct > 100U) pct = 100U;
        s.jam_pct = static_cast<uint8_t>(pct);
    }

    dashboard.set_data(s, aircraft_, ac_count_);
    if (push_hist) {
        dashboard.push_history(s.jam_pct, s.eval_ac > 0U);
    }
}

void AdsbGpsJamView::on_framesync() {
    frame_ticks_++;
    if (frame_ticks_ >= 60U) {  // ~1 Hz (60 Hz frame sync)
        frame_ticks_ = 0;
        uptime_sec_++;
        expire_old_aircraft();
        const bool sample_trend = ((uptime_sec_ & 1U) == 0U);  // Push sparkline sample every 2s
        rebuild_summary_and_refresh(sample_trend);
    }
}

void AdsbGpsJamView::on_baseband_event() {
    if (!baseband::is_image_running()) {
        return;
    }

    bool got_frame = false;
    uint32_t rd = ipc_.read_idx;
    const uint32_t wr = ipc_.write_idx;
    while (rd != wr) {
        const AdsbGpsJamIPC::Frame f = ipc_.ring[rd & (AdsbGpsJamIPC::kRingSize - 1U)];
        rd++;
        process_frame(f);
        got_frame = true;
    }
    ipc_.read_idx = rd;

    if (got_frame) {
        rebuild_summary_and_refresh(false);
    }
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Coord>(UI_POS_MAXWIDTH), static_cast<ui::Coord>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::AdsbGpsJamView>();
}
