// SPDX-License-Identifier: GPL-2.0-or-later
#include "standalone_application.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,

    /*.app_name = */ "ADS-B Raw",
    /*.bitmap_data = */ {
        0x00, 0x00, 0x80, 0x01, 0x80, 0x01, 0x80, 0x01,
        0xC0, 0x03, 0xE0, 0x07, 0xF8, 0x1F, 0xFE, 0x7F,
        0xFE, 0x7F, 0x80, 0x01, 0x80, 0x01, 0x80, 0x01,
        0xC0, 0x03, 0xE0, 0x07, 0x00, 0x00, 0x00, 0x00,
    },
    /*.icon_color = 16 bit: 5R 6G 5B*/ 0x07E0,
    /*.menu_location = */ app_location_t::RX,

    /*.initialize = */ initialize,
    /*.on_event = */ on_event,
    /*.shutdown = */ shutdown,
    /*.PaintViewMirror = */ PaintViewMirror,
    /*.OnTouchEvent = */ OnTouchEvent,
    /*.OnFocus = */ OnFocus,
    /*.OnKeyEvent = */ OnKeyEvent,
    /*.OnEncoder = */ OnEncoder,
    /*.OnKeyboad = */ OnKeyboad,
};
}
