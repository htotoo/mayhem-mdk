// SPDX-License-Identifier: GPL-2.0-or-later
#include "adsb_raw.hpp"

using namespace portapack;

namespace ui {

AdsbRawIPC AdsbRawView::ipc_{};

AdsbRawView::AdsbRawView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 32);
    text_stats.set_parent_rect({4, 44, static_cast<Coord>(sw - 8), 16});
    hex_log.set_parent_rect({0, 62, sw, static_cast<Coord>(sh - 62)});

    add_children({
        &field_frequency,
        &top_labels,
        &field_rf_amp,
        &field_lna,
        &field_vga,
        &ctrl_labels,
        &field_filter,
        &btn_pause,
        &btn_clear,
        &text_stats,
        &hex_log,
    });

    // ADS-B at 1090 MHz is zero-IF (DC-centered, no -fs/4 offset).
    receiver_model.set_use_quarter_rate_offset(false);
    receiver_model.set_sampling_rate(AdsbRawIPC::kBasebandSampleRate);
    receiver_model.set_baseband_bandwidth(AdsbRawIPC::kBasebandBandwidth);

    // Known-good HackRF ADS-B defaults: 1090 MHz, RF Amp ON, LNA 32, VGA 32.
    field_frequency.set_step(1'000'000LL);
    field_frequency.set_value(AdsbRawIPC::kDefaultFrequencyHz);
    field_rf_amp.set_value(1);
    field_filter.set_by_value(1);

    field_filter.on_change = [](size_t, OptionsField::value_t v) {
        ipc_.crc_filter = (v != 0) ? 1U : 0U;
    };

    btn_pause.on_select = [this](Button&) {
        paused_ = !paused_;
        ipc_.paused = paused_ ? 1U : 0U;
        btn_pause.set_text(paused_ ? "Run" : "Pause");
    };

    btn_clear.on_select = [this](Button&) {
        hex_log.clear();
    };

    // Initialize shared IPC and start standalone ADS-B baseband
    ipc_ = {};
    ipc_.crc_filter = 1U;
    ipc_.paused = 0U;

    if (!baseband::run_image(kBasebandPath, ipc_)) {
        text_stats.set_style(Theme::getInstance()->fg_red);
        text_stats.set("BB ERR: /APPS/adsb_raw.ppbb");
        return;
    }

    const bool rx_ok = receiver_model.enable();
    if (!rx_ok) {
        text_stats.set_style(Theme::getInstance()->fg_red);
        text_stats.set("BB: OK  RX ERR");
        return;
    }

    text_stats.set_style(Theme::getInstance()->fg_light);
    update_stats();
}

AdsbRawView::~AdsbRawView() {
    receiver_model.disable();
    baseband::shutdown();
    Theme::destroy();
}

void AdsbRawView::focus() {
    field_filter.focus();
}

void AdsbRawView::update_stats() {
    text_stats.set(
        "OK:" + to_string_dec_uint(ipc_.crc_ok_frames) +
        " Raw:" + to_string_dec_uint(ipc_.total_frames) +
        " Drp:" + to_string_dec_uint(ipc_.dropped_frames));
}

void AdsbRawView::on_baseband_event() {
    if (!baseband::is_image_running()) {
        return;
    }

    uint32_t rd = ipc_.read_idx;
    const uint32_t wr = ipc_.write_idx;
    while (rd != wr) {
        const AdsbRawIPC::Frame f = ipc_.ring[rd & (AdsbRawIPC::kRingSize - 1U)];
        rd++;
        if (!paused_) {
            hex_log.push_frame(f);
        }
    }
    ipc_.read_idx = rd;

    update_stats();
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Coord>(UI_POS_MAXWIDTH), static_cast<ui::Coord>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::AdsbRawView>();
}
