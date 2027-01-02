// SPDX-License-Identifier: GPL-2.0-or-later

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,
    /*.app_name = */ "FreqSuggest",
    /*.bitmap_data = */ {
        0x00, 0x00,
        0xF0, 0x03,
        0x18, 0x06,
        0x0C, 0x0C,
        0x04, 0x08,
        0xE4, 0x09,
        0x24, 0x08,
        0xC4, 0x09,
        0x04, 0x08,
        0x0C, 0x0C,
        0x18, 0x06,
        0xF0, 0x07,
        0x00, 0x0E,
        0x00, 0x1C,
        0x00, 0x38,
        0x00, 0x10,
    },
    /*.icon_color = */ 0x000007FF,  // Cyan (RGB565)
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
