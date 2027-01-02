// SPDX-License-Identifier: GPL-2.0-or-later
// FreqSuggest: Offline RF frequency allocation & signal lookup standalone app.
// Embeds the compressed frequency database generated from freqsuggest.csv so
// no SD card file access is required at runtime.

#pragma once

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"
#include "ui/ui_widget.hpp"
#include "ui/ui_navigation.hpp"
#include "ui/ui_receiver.hpp"
#include "ui/theme.hpp"
#include "freq_db.hpp"

#include <cstdint>
#include <cstddef>
#include <functional>

namespace ui {

enum class RegionFilter : uint8_t {
    ALL = 0,
    EU_R1,
    US_R2,
    R3_AU_JP,
};

struct NearestInfo {
    bool valid{false};
    uint64_t freq_hz{0};
    uint8_t mod_id{0};
    uint8_t name_len{0};
    const uint8_t* name_ptr{nullptr};
};

// Scrollable match list widget (zero heap allocations, adapts to runtime screen dimensions).
class MatchListWidget : public Widget {
   public:
    static constexpr size_t kMaxMatches = 32;

    std::function<void(size_t)> on_select_changed{};

    explicit MatchListWidget(Rect parent_rect)
        : Widget{parent_rect} {
        set_focusable(true);
    }

    void set_results(const freqdb::Match* matches,
                     size_t count,
                     size_t total_found,
                     const NearestInfo& prev_near,
                     const NearestInfo& next_near);

    size_t count() const { return count_; }
    size_t total_found() const { return total_found_; }
    size_t selected() const { return selected_; }
    const freqdb::Match* selected_match() const {
        return (count_ > 0 && selected_ < count_) ? &matches_[selected_] : nullptr;
    }

    void paint(Painter& painter) override;
    bool on_key(KeyEvent event) override;
    bool on_encoder(EncoderEvent delta) override;
    bool on_touch(TouchEvent event) override;

   private:
    static constexpr Coord kRowHeight = 16;

    freqdb::Match matches_[kMaxMatches]{};
    size_t count_{0};
    size_t total_found_{0};
    size_t selected_{0};
    size_t scroll_{0};
    NearestInfo prev_near_{};
    NearestInfo next_near_{};

    size_t visible_rows() const {
        const Coord h = screen_rect().height();
        return (h > 4) ? static_cast<size_t>((h - 2) / kRowHeight) : 1U;
    }

    void set_selected(size_t idx);
};

// Detail card showing full name, exact frequency range, modulation, category, and region.
class MatchDetailWidget : public Widget {
   public:
    explicit MatchDetailWidget(Rect parent_rect)
        : Widget{parent_rect} {}

    void set_match(const freqdb::Match* m) {
        has_match_ = (m != nullptr);
        if (m) {
            match_ = *m;
        }
        set_dirty();
    }

    void paint(Painter& painter) override;

   private:
    bool has_match_{false};
    freqdb::Match match_{};
};

class FreqSuggestView : public View {
   public:
    explicit FreqSuggestView(NavigationView& nav);
    ~FreqSuggestView() override;

    void focus() override;
    std::string title() const override { return "FreqSuggest"; }

   private:
    NavigationView& nav_;
    RegionFilter region_filter_{RegionFilter::ALL};

    Text label_freq{{4, 2, 40, 16}, "Freq:"};
    FrequencyField field_freq{{46, 2}, rf::FrequencyRange{3'000LL, 9'999'999'900LL}};
    Text label_mhz{{128, 2, 24, 16}, "MHz"};
    OptionsField field_step{
        {164, 2},
        5,
        {
            {"1k", 1'000},
            {"10k", 10'000},
            {"25k", 25'000},
            {"100k", 100'000},
            {"1M", 1'000'000},
            {"10M", 10'000'000},
        }};

    Text label_reg{{4, 22, 32, 16}, "Reg:"};
    OptionsField field_region{
        {38, 22},
        6,
        {
            {"ALL", static_cast<OptionsField::value_t>(RegionFilter::ALL)},
            {"EU/R1", static_cast<OptionsField::value_t>(RegionFilter::EU_R1)},
            {"US/R2", static_cast<OptionsField::value_t>(RegionFilter::US_R2)},
            {"R3/AU", static_cast<OptionsField::value_t>(RegionFilter::R3_AU_JP)},
        }};
    Text text_summary{{94, 22, 142, 16}, ""};

    MatchListWidget list_matches{{0, 42, 240, 190}};
    MatchDetailWidget detail_panel{{0, 236, 240, 68}};

    void run_lookup();
    void update_summary();
    static bool region_matches(const char* reg, RegionFilter filter);
};

}  // namespace ui
