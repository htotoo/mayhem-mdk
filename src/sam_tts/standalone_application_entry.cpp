// SPDX-License-Identifier: GPL-2.0-or-later

#include "standalone_application.hpp"
#include "standaloneviewmirror.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    /*.header_version = */ CURRENT_STANDALONE_APPLICATION_API_VERSION,
    /*.app_name = */ "SAM TTS",
    /*.bitmap_data = */ {
        0x00, 0x00,
        0x00, 0x00,
        0xC0, 0x04,
        0xE0, 0x18,
        0xFC, 0x24,
        0xFC, 0x48,
        0xFC, 0x52,
        0xFC, 0x52,
        0xFC, 0x52,
        0xFC, 0x48,
        0xFC, 0x24,
        0xE0, 0x18,
        0xC0, 0x04,
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,
    },
    /*.icon_color = */ 0x000007E0,  // Green (RGB565)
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
