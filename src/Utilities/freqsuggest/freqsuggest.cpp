// SPDX-License-Identifier: GPL-2.0-or-later

#include "freqsuggest.hpp"

#include <cstring>

namespace ui {

namespace {

// Lightweight integer/string formatters (avoids pulling snprintf into M0 RAM).
char* append_str(char* dst, const char* end, const char* src) {
    while (*src && dst < end) {
        *dst++ = *src++;
    }
    return dst;
}

char* append_uint(char* dst, const char* end, uint32_t v) {
    if (dst >= end) return dst;
    if (v == 0U) {
        *dst++ = '0';
        return dst;
    }
    char tmp[10];
    int n = 0;
    while (v > 0U && n < 10) {
        tmp[n++] = static_cast<char>('0' + (v % 10U));
        v /= 10U;
    }
    while (n > 0 && dst < end) {
        *dst++ = tmp[--n];
    }
    return dst;
}

// Formats Hz as "1090.0000" (MHz) or "77.5" (kHz if < 1 MHz).
char* append_freq_pretty(char* dst, const char* end, uint64_t hz, bool with_unit) {
    if (hz < 1'000'000ULL) {
        const uint32_t khz = static_cast<uint32_t>(hz / 1000ULL);
        const uint32_t rem = static_cast<uint32_t>((hz % 1000ULL) / 100ULL);
        dst = append_uint(dst, end, khz);
        if (rem != 0U && dst < end) {
            *dst++ = '.';
            if (dst < end) *dst++ = static_cast<char>('0' + rem);
        }
        if (with_unit) dst = append_str(dst, end, " kHz");
        return dst;
    }

    const uint32_t mhz = static_cast<uint32_t>(hz / 1'000'000ULL);
    uint32_t frac = static_cast<uint32_t>((hz % 1'000'000ULL) / 100ULL);  // 4 decimal digits
    dst = append_uint(dst, end, mhz);
    if (frac > 0U && dst < end) {
        *dst++ = '.';
        char d[4];
        d[3] = static_cast<char>('0' + (frac % 10U));
        frac /= 10U;
        d[2] = static_cast<char>('0' + (frac % 10U));
        frac /= 10U;
        d[1] = static_cast<char>('0' + (frac % 10U));
        frac /= 10U;
        d[0] = static_cast<char>('0' + (frac % 10U));
        int len = 4;
        while (len > 1 && d[len - 1] == '0') --len;
        for (int i = 0; i < len && dst < end; ++i) {
            *dst++ = d[i];
        }
    }
    if (with_unit) dst = append_str(dst, end, " MHz");
    return dst;
}

Color category_color(const char* cat) {
    if (!cat) return Color::white();
    switch (cat[0]) {
        case 'A':
            return (cat[1] == 'v') ? Color::yellow() : Color::cyan();  // Aviation / Amateur
        case 'B':
            return Color::light_grey();  // Broadcast / Beacon
        case 'C':
            return (cat[1] == 'e') ? Color::magenta() : Color::orange();  // Cellular / CB
        case 'D':
            return Color::orange();  // Drone / Data
        case 'I':
            return Color::green();  // ISM
        case 'M':
            return (cat[1] == 'i') ? Color::red() : Color(90, 180, 255);  // Military / Marine
        case 'N':
            return Color::yellow();  // Navigation
        case 'P':
            return (cat[1] == 'u') ? Color::red() : Color::orange();  // PublicSafety / PMR / Pager
        case 'R':
            return Color::red();  // Radar / Railway
        case 'S':
            return Color::green();  // Satellite / Science
        case 'T':
            return Color::cyan();  // Time
        case 'W':
            return (cat[1] == 'e') ? Color::green() : Color::magenta();  // Weather / Wireless
        default:
            return Color::white();
    }
}

}  // namespace

/* MatchListWidget *********************************************************/

void MatchListWidget::set_results(const freqdb::Match* matches,
                                  size_t count,
                                  size_t total_found,
                                  const NearestInfo& prev_near,
                                  const NearestInfo& next_near) {
    count_ = (count > kMaxMatches) ? kMaxMatches : count;
    for (size_t i = 0; i < count_; ++i) {
        matches_[i] = matches[i];
    }
    total_found_ = total_found;
    prev_near_ = prev_near;
    next_near_ = next_near;
    selected_ = 0;
    scroll_ = 0;
    set_dirty();
}

void MatchListWidget::set_selected(size_t idx) {
    if (count_ == 0) return;
    if (idx >= count_) idx = count_ - 1;
    selected_ = idx;

    const size_t vis = visible_rows();
    if (selected_ < scroll_) {
        scroll_ = selected_;
    } else if (selected_ >= scroll_ + vis) {
        scroll_ = selected_ - vis + 1;
    }

    if (on_select_changed) {
        on_select_changed(selected_);
    }
    set_dirty();
}

void MatchListWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Color bg = Theme::getInstance()->bg_darkest->background;
    painter.fill_rectangle(r, bg);
    painter.fill_rectangle({r.left(), r.top(), r.width(), 1}, Color::dark_grey());

    const size_t cols = (r.width() >= 16) ? static_cast<size_t>((r.width() - 8) / 8) : 1U;

    if (count_ == 0) {
        const Style st_dim{style().font, bg, Color::light_grey()};
        const Style st_hi{style().font, bg, Color::cyan()};
        painter.draw_string({r.left() + 6, r.top() + 8}, st_dim, "No exact match found.");

        Coord y = static_cast<Coord>(r.top() + 30);
        char line[48];
        char name_buf[64];

        if (prev_near_.valid && y + 32 <= r.bottom()) {
            char* p = append_str(line, line + sizeof(line) - 1, "Below: ");
            p = append_freq_pretty(p, line + sizeof(line) - 1, prev_near_.freq_hz, true);
            *p = '\0';
            painter.draw_string({r.left() + 6, y}, st_hi, line);
            y += 16;

            freqdb::decode_name(prev_near_.name_ptr, prev_near_.name_len, name_buf, sizeof(name_buf));
            if (strlen(name_buf) > cols) name_buf[cols] = '\0';
            painter.draw_string({r.left() + 6, y}, st_dim, name_buf);
            y += 22;
        }

        if (next_near_.valid && y + 32 <= r.bottom()) {
            char* p = append_str(line, line + sizeof(line) - 1, "Above: ");
            p = append_freq_pretty(p, line + sizeof(line) - 1, next_near_.freq_hz, true);
            *p = '\0';
            painter.draw_string({r.left() + 6, y}, st_hi, line);
            y += 16;

            freqdb::decode_name(next_near_.name_ptr, next_near_.name_len, name_buf, sizeof(name_buf));
            if (strlen(name_buf) > cols) name_buf[cols] = '\0';
            painter.draw_string({r.left() + 6, y}, st_dim, name_buf);
        }
        return;
    }

    const size_t vis = visible_rows();
    const bool focused = has_focus();

    for (size_t row = 0; row < vis; ++row) {
        const size_t idx = scroll_ + row;
        if (idx >= count_) break;

        const freqdb::Match& m = matches_[idx];
        const Coord y = static_cast<Coord>(r.top() + 2 + static_cast<Coord>(row) * kRowHeight);
        const bool is_sel = (idx == selected_);
        const Color row_bg = is_sel ? (focused ? Color::dark_blue() : Color(36, 36, 48)) : bg;

        if (is_sel) {
            painter.fill_rectangle({r.left(), y, r.width(), kRowHeight}, row_bg);
        }

        // Category accent bar on left edge
        const Color cat_col = category_color(freqdb::cat_name(m.cat_id));
        painter.fill_rectangle({r.left() + 1, y + 2, 3, kRowHeight - 4}, cat_col);

        // Format compact row: "<MOD> <Name>"
        const char* mod = freqdb::mod_name(m.mod_id);
        char name_buf[68];
        freqdb::decode_name(m.name_ptr, m.name_len, name_buf, sizeof(name_buf));

        // Draw short modulation tag (up to 7 chars) in category color
        char mod_tag[9];
        size_t mlen = 0;
        while (mod[mlen] && mlen < 7) {
            mod_tag[mlen] = mod[mlen];
            ++mlen;
        }
        mod_tag[mlen] = '\0';

        const Style st_mod{style().font, row_bg, is_sel ? Color::yellow() : cat_col};
        const Style st_name{style().font, row_bg, is_sel ? Color::white() : Color::light_grey()};

        painter.draw_string({r.left() + 6, y}, st_mod, mod_tag);

        const Coord name_x = static_cast<Coord>(r.left() + 6 + static_cast<Coord>(mlen + 1) * 8);
        const Coord avail_px = static_cast<Coord>(r.right() - name_x - 2);
        if (avail_px >= 8) {
            const size_t max_chars = static_cast<size_t>(avail_px / 8);
            if (strlen(name_buf) > max_chars) {
                if (max_chars > 2) {
                    name_buf[max_chars - 1] = '.';
                    name_buf[max_chars] = '\0';
                } else {
                    name_buf[max_chars] = '\0';
                }
            }
            painter.draw_string({name_x, y}, st_name, name_buf);
        }
    }

    // Simple scrollbar indicator on right edge if more matches than visible rows
    if (count_ > vis && r.height() > 8) {
        const Coord bar_area = static_cast<Coord>(r.height() - 4);
        const Coord thumb_h = static_cast<Coord>((bar_area * vis) / count_);
        const Coord eff_h = (thumb_h < 8) ? 8 : thumb_h;
        const Coord thumb_y = static_cast<Coord>(r.top() + 2 + ((bar_area - eff_h) * scroll_) / (count_ - vis));
        painter.fill_rectangle({r.right() - 3, thumb_y, 2, eff_h}, focused ? Color::cyan() : Color::dark_grey());
    }
}

bool MatchListWidget::on_key(KeyEvent event) {
    if (count_ == 0) return false;
    if (event == KeyEvent::Down) {
        if (selected_ + 1 < count_) {
            set_selected(selected_ + 1);
        }
        return true;
    }
    if (event == KeyEvent::Up) {
        if (selected_ > 0) {
            set_selected(selected_ - 1);
            return true;
        }
        return false;  // Release focus upward to top controls
    }
    return false;
}

bool MatchListWidget::on_encoder(EncoderEvent delta) {
    if (count_ == 0 || delta == 0) return false;
    int32_t next = static_cast<int32_t>(selected_) + delta;
    if (next < 0) next = 0;
    if (next >= static_cast<int32_t>(count_)) next = static_cast<int32_t>(count_ - 1);
    set_selected(static_cast<size_t>(next));
    return true;
}

bool MatchListWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start) {
        focus();
        const Rect r = screen_rect();
        if (count_ > 0 && event.point.y() >= r.top() + 2) {
            const size_t row = static_cast<size_t>((event.point.y() - (r.top() + 2)) / kRowHeight);
            if (scroll_ + row < count_) {
                set_selected(scroll_ + row);
            }
        }
        return true;
    }
    return false;
}

/* MatchDetailWidget *******************************************************/

void MatchDetailWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Color bg = Color(18, 22, 30);
    painter.fill_rectangle(r, bg);
    painter.fill_rectangle({r.left(), r.top(), r.width(), 1}, Color::cyan());

    if (!has_match_) {
        const Style st_hint{style().font, bg, Color::light_grey()};
        painter.draw_string({r.left() + 4, r.top() + 8}, st_hint, "Select Freq to edit digits");
        painter.draw_string({r.left() + 4, r.top() + 26}, st_hint, "DB: 1715 RF bands/channels");
        return;
    }

    const size_t cols = (r.width() >= 16) ? static_cast<size_t>((r.width() - 8) / 8) : 1U;
    char name_buf[80];
    freqdb::decode_name(match_.name_ptr, match_.name_len, name_buf, sizeof(name_buf));

    const Style st_name{style().font, bg, Color::white()};
    const Style st_range{style().font, bg, Color::cyan()};
    const Style st_meta{style().font, bg, Color::yellow()};

    // Line 1 & optional wrapped Line 2: full name
    const size_t nlen = strlen(name_buf);
    if (nlen <= cols) {
        painter.draw_string({r.left() + 4, r.top() + 3}, st_name, name_buf);
    } else {
        // Split at last space within cols if possible
        size_t split = cols;
        for (size_t i = cols; i > cols / 2; --i) {
            if (name_buf[i] == ' ') {
                split = i;
                break;
            }
        }
        char line1[48];
        const size_t c1 = (split < sizeof(line1) - 1) ? split : (sizeof(line1) - 1);
        memcpy(line1, name_buf, c1);
        line1[c1] = '\0';
        painter.draw_string({r.left() + 4, r.top() + 3}, st_name, line1);

        const char* rest = name_buf + split;
        while (*rest == ' ') ++rest;
        char line2[48];
        size_t c2 = strlen(rest);
        if (c2 > cols) c2 = cols;
        if (c2 > sizeof(line2) - 1) c2 = sizeof(line2) - 1;
        memcpy(line2, rest, c2);
        line2[c2] = '\0';
        painter.draw_string({r.left() + 4, r.top() + 19}, st_name, line2);
    }

    // Line 3: exact frequency range
    char rng[48];
    char* p = rng;
    char* const rng_end = rng + sizeof(rng) - 1;
    p = append_freq_pretty(p, rng_end, match_.start_hz, false);
    p = append_str(p, rng_end, " - ");
    p = append_freq_pretty(p, rng_end, match_.end_hz, true);
    *p = '\0';
    if (strlen(rng) > cols) rng[cols] = '\0';
    painter.draw_string({r.left() + 4, r.top() + 35}, st_range, rng);

    // Line 4: Modulation | Category | Region
    char meta[48];
    char* mp = meta;
    char* const meta_end = meta + sizeof(meta) - 1;
    mp = append_str(mp, meta_end, freqdb::mod_name(match_.mod_id));
    mp = append_str(mp, meta_end, " | ");
    mp = append_str(mp, meta_end, freqdb::cat_name(match_.cat_id));
    mp = append_str(mp, meta_end, " | ");
    mp = append_str(mp, meta_end, freqdb::reg_name(match_.reg_id));
    *mp = '\0';
    if (strlen(meta) > cols) meta[cols] = '\0';
    painter.draw_string({r.left() + 4, r.top() + 51}, st_meta, meta);
}

/* FreqSuggestView *********************************************************/

FreqSuggestView::FreqSuggestView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    // Dynamic layout based on runtime screen dimensions (supports 240x320, 320x240, etc.)
    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);
    const Coord detail_h = 68;
    const Coord list_y = 42;
    const Coord list_h = (sh > list_y + detail_h + 16) ? static_cast<Coord>(sh - list_y - detail_h) : 32;

    field_step.set_parent_rect({static_cast<Coord>(sw - 44), 2, 40, 16});
    text_summary.set_parent_rect({94, 22, static_cast<Dim>(sw - 98), 16});
    list_matches.set_parent_rect({0, list_y, sw, list_h});
    detail_panel.set_parent_rect({0, static_cast<Coord>(list_y + list_h), sw, detail_h});

    add_children({
        &label_freq,
        &field_freq,
        &label_mhz,
        &field_step,
        &label_reg,
        &field_region,
        &text_summary,
        &list_matches,
        &detail_panel,
    });

    field_step.set_selected_index(2);  // 25 kHz default step
    field_freq.set_step(25'000LL);
    field_freq.set_value(1'090'000'000LL, false);  // Default: 1090.0000 MHz (ADS-B demo)

    field_freq.on_change = [this](rf::Frequency) {
        run_lookup();
    };

    field_step.on_change = [this](size_t, OptionsField::value_t v) {
        field_freq.set_step(static_cast<rf::Frequency>(v));
    };

    field_region.on_change = [this](size_t, OptionsField::value_t v) {
        region_filter_ = static_cast<RegionFilter>(v);
        run_lookup();
    };

    list_matches.on_select_changed = [this](size_t) {
        detail_panel.set_match(list_matches.selected_match());
        update_summary();
    };

    run_lookup();
}

FreqSuggestView::~FreqSuggestView() {
    Theme::destroy();
}

void FreqSuggestView::focus() {
    field_freq.focus();
}

bool FreqSuggestView::region_matches(const char* reg, RegionFilter filter) {
    if (filter == RegionFilter::ALL) return true;
    if (strcmp(reg, "GLOBAL") == 0) return true;

    if (filter == RegionFilter::EU_R1) {
        return strcmp(reg, "EU") == 0 || strcmp(reg, "R1") == 0 ||
               strcmp(reg, "DE") == 0 || strcmp(reg, "FR") == 0 ||
               strcmp(reg, "UK") == 0 || strcmp(reg, "NL") == 0 ||
               strcmp(reg, "SE") == 0 || strcmp(reg, "RU") == 0 ||
               strcmp(reg, "CH") == 0 || strcmp(reg, "AT") == 0 ||
               strcmp(reg, "IT") == 0 || strcmp(reg, "ES") == 0 ||
               strcmp(reg, "BE") == 0 || strcmp(reg, "PL") == 0 ||
               strcmp(reg, "SI") == 0 || strcmp(reg, "HU") == 0;
    }
    if (filter == RegionFilter::US_R2) {
        return strcmp(reg, "US") == 0 || strcmp(reg, "NA") == 0 ||
               strcmp(reg, "R2") == 0 || strcmp(reg, "CA") == 0 ||
               strcmp(reg, "BR") == 0;
    }
    if (filter == RegionFilter::R3_AU_JP) {
        return strcmp(reg, "R3") == 0 || strcmp(reg, "AU") == 0 ||
               strcmp(reg, "NZ") == 0 || strcmp(reg, "JP") == 0 ||
               strcmp(reg, "CN") == 0 || strcmp(reg, "KR") == 0 ||
               strcmp(reg, "IN") == 0;
    }
    return true;
}

void FreqSuggestView::run_lookup() {
    const uint64_t query_hz = static_cast<uint64_t>(field_freq.value());
    const uint32_t q_u = static_cast<uint32_t>(query_hz / freqdb::kUnitHz);

    freqdb::Match hits[MatchListWidget::kMaxMatches]{};
    size_t stored = 0;
    size_t total = 0;
    NearestInfo prev_near{};
    NearestInfo next_near{};

    const uint8_t* p = freqdb::kFreqDbStream;
    uint32_t cur_s = 0U;

    for (uint16_t i = 0U; i < freqdb::kRecordCount; ++i) {
        const uint32_t delta_s = freqdb::read_uleb128(p);
        const uint32_t span = freqdb::read_uleb128(p);
        cur_s += delta_s;

        const uint8_t mod_id = static_cast<uint8_t>(*p++ ^ freqdb::kXorMask);
        const uint8_t cat_id = static_cast<uint8_t>(*p++ ^ freqdb::kXorMask);
        const uint8_t reg_id = static_cast<uint8_t>(*p++ ^ freqdb::kXorMask);
        const uint8_t name_len = static_cast<uint8_t>(*p++ ^ freqdb::kXorMask);
        const uint8_t* name_ptr = p;
        p += name_len;

        if (!region_matches(freqdb::reg_name(reg_id), region_filter_)) {
            continue;
        }

        const uint32_t cur_e = cur_s + span;

        if (cur_s > q_u) {
            if (!next_near.valid) {
                next_near.valid = true;
                next_near.freq_hz = static_cast<uint64_t>(cur_s) * freqdb::kUnitHz;
                next_near.mod_id = mod_id;
                next_near.name_len = name_len;
                next_near.name_ptr = name_ptr;
            }
            break;
        }

        if (q_u <= cur_e) {
            ++total;
            if (stored < MatchListWidget::kMaxMatches) {
                hits[stored++] = {
                    static_cast<uint64_t>(cur_s) * freqdb::kUnitHz,
                    static_cast<uint64_t>(cur_e) * freqdb::kUnitHz,
                    mod_id,
                    cat_id,
                    reg_id,
                    name_len,
                    name_ptr,
                };
            }
        } else {
            // Track closest allocation ending below query_hz
            const uint64_t e_hz = static_cast<uint64_t>(cur_e) * freqdb::kUnitHz;
            if (!prev_near.valid || e_hz >= prev_near.freq_hz) {
                prev_near.valid = true;
                prev_near.freq_hz = e_hz;
                prev_near.mod_id = mod_id;
                prev_near.name_len = name_len;
                prev_near.name_ptr = name_ptr;
            }
        }
    }

    list_matches.set_results(hits, stored, total, prev_near, next_near);
    detail_panel.set_match(list_matches.selected_match());
    update_summary();
}

void FreqSuggestView::update_summary() {
    char buf[32];
    char* p = buf;
    char* const end = buf + sizeof(buf) - 1;
    const size_t total = list_matches.total_found();
    if (total == 0) {
        p = append_str(p, end, "Hits: 0");
    } else {
        p = append_str(p, end, "Hits:");
        p = append_uint(p, end, static_cast<uint32_t>(total));
        p = append_str(p, end, " [");
        p = append_uint(p, end, static_cast<uint32_t>(list_matches.selected() + 1));
        p = append_str(p, end, "/");
        p = append_uint(p, end, static_cast<uint32_t>(list_matches.count()));
        p = append_str(p, end, "]");
    }
    *p = '\0';
    text_summary.set(buf);
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::FreqSuggestView>();
}
