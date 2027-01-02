// SPDX-License-Identifier: GPL-2.0-or-later

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,
    /*.app_name = */ "KS Strings",
    /*.bitmap_data = */ {
        0x00, 0x00,
        0x00, 0x1E,
        0x00, 0x12,
        0x00, 0x1E,
        0x00, 0x0C,
        0x00, 0x0C,
        0x38, 0x0C,
        0x7C, 0x0E,
        0xFE, 0x07,
        0xE6, 0x03,
        0xE6, 0x03,
        0xFE, 0x03,
        0x7C, 0x01,
        0x38, 0x00,
        0x00, 0x00,
        0x00, 0x00,
    },
    /*.icon_color = */ 0x0000FD20,  // Warm acoustic amber/orange (RGB565)
    /*.menu_location = */ app_location_t::UTILITIES,

    /*.initialize_app = */ initialize,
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
