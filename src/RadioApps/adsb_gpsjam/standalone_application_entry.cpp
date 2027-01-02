// SPDX-License-Identifier: GPL-2.0-or-later
#include "standalone_application.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,

    /*.app_name = */ "GPS Jam ADS-B",
    /*.bitmap_data = */ {
        0x00, 0x00, 0xC0, 0x03, 0x30, 0x0C, 0x08, 0x10,
        0x84, 0x21, 0x84, 0x21, 0xC2, 0x43, 0xF2, 0x4F,
        0xF2, 0x4F, 0x82, 0x41, 0x84, 0x21, 0x44, 0x22,
        0x08, 0x10, 0x30, 0x0C, 0xC0, 0x03, 0x00, 0x00,
    },
    /*.icon_color = 16 bit: 5R 6G 5B*/ 0xFFE0,  // Yellow (warning / radar)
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
