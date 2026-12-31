// SPDX-License-Identifier: GPL-2.0-or-later
#include "standalone_application.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,

    /*.app_name = */ "IQ Constellation",
    // 16x16 constellation scope icon: crosshair + 4 QPSK cluster dots inside a circle
    /*.bitmap_data = */ {
        0x00,
        0x00,
        0xE0,
        0x07,
        0x18,
        0x18,
        0x84,
        0x20,
        0xB2,
        0x4C,
        0xB2,
        0x4C,
        0x81,
        0x80,
        0xFF,
        0xFF,
        0x81,
        0x80,
        0x81,
        0x80,
        0xB2,
        0x4C,
        0xB2,
        0x4C,
        0x84,
        0x20,
        0x18,
        0x18,
        0xE0,
        0x07,
        0x00,
        0x00,
    },
    /*.icon_color = 16 bit: 5R 6G 5B (bright phosphor green-cyan)*/ 0x07F6,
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
