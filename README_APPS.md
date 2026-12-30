# Developing Standalone Apps & Radio Basebands (MDK)

This guide explains how to create, compile, and install **firmware-independent standalone apps** (`.ppmp`) for PortaPack Mayhem — both plain UI/utility apps and full **RF/SDR apps** with an embedded Cortex-M4 baseband processor — using the **Standalone API v5** compatibility layer.

Because standalone apps do not depend on the main firmware's internal `message.hpp` or `portapack_shared_memory.hpp`, a compiled `.ppmp` continues to work across Mayhem firmware updates without recompiling.

---

## 1. Quick Start: Building with `./mbt` (No Docker Needed)

The repository includes a lightweight native build tool (`./mbt`) that automatically downloads the required `arm-none-eabi-gcc 9.2.1` toolchain into `armbin/` and collects all outputs into `src/output_ppmp/` and `src/output_h/`.

```bash
# Install Linux host build packages (Debian/Ubuntu or Arch)
./mbt deps

# Verify host tools and ARM toolchain
./mbt doctor

# List all standalone apps in src/
./mbt list

# Build a single app (e.g. the ADS-B GPS Jammer Detector)
./mbt adsb_gpsjam

# Build all standalone apps
./mbt all

# Clean build artifacts (one app or all)
./mbt clean adsb_gpsjam
./mbt clean
```

> **Tip:** If you already have an ARM GCC 9.2.1 toolchain (for example from a `portapack-mayhem` checkout), pass `--toolchain-dir /path/to/armbin` or symlink it to `./armbin` to skip downloading.

### Outputs

- `src/output_ppmp/<app>.ppmp` — Copy to `/APPS/` on your PortaPack SD card.
- `src/output_h/<app>.h` — C byte array header ready to embed into the ESP32-S3 I2C external module firmware.

If an app includes a `baseband/` folder, the Cortex-M0 UI and Cortex-M4 baseband are automatically combined into **one single `.ppmp` file** (128-byte aligned with a 16-byte `PPBB` trailer). This single file works identically from the SD card and over I2C with no separate `.ppbb` file required.

*(Docker build scripts `build.sh` and `src/docker_buildall.sh` remain available as an alternative.)*

---

## 2. Creating a New Standalone App

Create a new folder under `src/<my_app>/`. The folder name automatically becomes the project and output filename (`<my_app>.ppmp` and `<my_app>.h`).

### Minimal folder layout

```text
src/my_app/
├── CMakeLists.txt                   # 10-line boilerplate (just copy it from the adsb_gpsjam)
├── standalone_application_entry.cpp # App metadata (name, icon, menu location)
├── my_app.hpp                       # Main UI view (Cortex-M0)
├── my_app.cpp                       # View logic & initialize() entry point
├── my_app_ipc.hpp                   # (Optional) Private M0 <-> M4 shared struct
└── baseband/                        # (Optional) Presence enables M4 build + bundling
    └── my_app_bb.cpp                # Cortex-M4 DSP / demodulator / modulator
```

### Universal `CMakeLists.txt`

Every new app — with or without a baseband — uses the same minimal `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
get_filename_component(APP_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
project(${APP_NAME} CXX C ASM)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
else()
    include("${CMAKE_CURRENT_SOURCE_DIR}/../common/config/mdk_standalone_app.cmake")
endif()

mdk_standalone_app()
```

What `mdk_standalone_app()` does automatically:
- Discovers all `*.c` / `*.cpp` files in the app directory (excluding `common/`, `baseband/`, `build/`).
- Links `common/ui/*.cpp` as a static archive (`libmdk_ui.a`), so unused UI widgets/modules add zero bytes.
- If a `baseband/` subfolder with `*.c` / `*.cpp` exists:
  - Compiles the Cortex-M4 baseband with the self-contained ChibiOS + LPC43xx M4 SDK in `src/common/baseband/`.
  - Links `libmdk_bb_dsp.a` (`audio_dma`, `dsp_decimate`, `dsp_demodulate`, `dsp_iir`, `dsp_fir_taps`, `fxpt_atan2`, `tone_gen`, etc.) — only symbols actually used are pulled in.
  - Bundles the M0 image and M4 baseband into a single `<app>.ppmp` and generates `<app>.h`.
- If no `baseband/` folder exists, produces a plain `<app>.ppmp` and `<app>.h`.

Optional parameters:
```cmake
mdk_standalone_app(
    NAME custom_name      # Override output name (default: folder name)
    BB_FLASH_SIZE 40k     # M4 code budget (max 40k HackRF One, 64k HackRF Pro)
    BB_RAM_SIZE 32k       # M4 RAM budget (smaller leaves more RAM for M0 app)
)
```

### App Entry Point (`standalone_application_entry.cpp`)

Declare the app metadata table placed at offset 0 of the `.ppmp` image:

```cpp
#include "standalone_application.hpp"

extern "C" {
__attribute__((section(".standalone_application_information"), used))
standalone_application_information_t _standalone_application_information = {
    CURRENT_STANDALONE_APPLICATION_API_VERSION,  // API v5
    "My App",                                    // Up to 15 chars + NUL
    { /* 32-byte 16x16 1-bit icon bitmap */ },
    0x07E0,                                      // RGB565 icon color
    app_location_t::RX,                          // UTILITIES, RX, TX, DEBUG, HOME, SETTINGS, GAMES, TRX
    initialize,
    on_event,
    shutdown,
    PaintViewMirror,
    OnTouchEvent,
    OnFocus,
    OnKeyEvent,
    OnEncoder,
    OnKeyboad,
};
}
```

### Dynamic Screen Dimensions

Never hardcode `240` or `320` for display layout. Always query the runtime screen dimensions via `ui/ui_helper.hpp` (backed by `*_api->screen_width` and `*_api->screen_height`):

```cpp
const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);  // Subtract 16px top status bar
```

In `initialize()`:
```cpp
extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Coord>(UI_POS_MAXWIDTH), static_cast<ui::Coord>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::MyAppView>();
}
```

---

## 3. Using the Radio, Audio, and Baseband (Mayhem-Compatible API)

`src/common/ui/` provides header-only drop-in wrappers mirroring Mayhem's native headers (`portapack.hpp`, `radio.hpp`, `audio.hpp`, `baseband_api.hpp`, `receiver_model.hpp`, `transmitter_model.hpp`, `ui_receiver.hpp`, `ui_freq_field.hpp`), so existing Mayhem external app code can be ported with minimal changes.

### Pre-wired UI Widgets (`ui/ui_receiver.hpp`)

These widgets automatically stay synchronized with `portapack::receiver_model` / `portapack::transmitter_model` and `audio::headphone`:

| Widget | Control | Model binding |
| --- | --- | --- |
| `ui::RxFrequencyField{{x, y}, nav_}` | RX frequency (encoder + Select digit edit) | `portapack::receiver_model` |
| `ui::TxFrequencyField{{x, y}, nav_}` | TX frequency | `portapack::transmitter_model` |
| `ui::RFAmpField{{x, y}}` | RX RF Amp (`0` / `1`) | `portapack::receiver_model` |
| `ui::LNAGainField{{x, y}}` | LNA gain (`0..40` dB, step 8) | `portapack::receiver_model` |
| `ui::VGAGainField{{x, y}}` | VGA gain (`0..62` dB, step 2) | `portapack::receiver_model` |
| `ui::TXGainField{{x, y}}` | TX VGA gain (`0..47` dB) | `portapack::transmitter_model` |
| `ui::AudioVolumeField{{x, y}}` | Headphone volume (`0..99`) | `audio::headphone` |

### Starting & Stopping RX Radio + Baseband

```cpp
#include "ui/portapack.hpp"
#include "ui/audio.hpp"
#include "ui/baseband_api.hpp"

using namespace portapack;

// 1. Configure receiver model
//    Default tuning applies Mayhem's -fs/4 quarter-rate offset (for FS4 decimators like WFM).
//    For zero-IF DC-centered basebands (e.g. ADS-B), disable the offset:
receiver_model.set_use_quarter_rate_offset(false);
receiver_model.set_sampling_rate(2'000'000U);
receiver_model.set_baseband_bandwidth(2'500'000U);
field_frequency.set_value(1'090'000'000LL);
field_rf_amp.set_value(1);  // Updates both the UI field and receiver_model

// 2. Start embedded M4 baseband (zero SD card I/O; works from SD and I2C)
//    Note: ipc_ must live in static/BSS or heap memory, NOT on the stack.
if (!baseband::run_image(ipc_)) {
    // Handle startup error
}

// 3. Enable radio hardware (and audio if needed)
receiver_model.enable();
// audio::set_rate(audio::Rate::Hz_48000);
// audio::output::start();
```

In your view destructor:
```cpp
// audio::output::stop();
receiver_model.disable();
baseband::shutdown();
Theme::destroy();
```

> **Note:** For apps that need multiple switchable baseband images on SD card, `baseband::run_image("/APPS/other.ppbb", ipc_)` is also supported.

### M0 ↔ M4 Private IPC

Define a plain POD struct shared only between your M0 app and M4 baseband (no pointers, no STL types, use `volatile` for cross-core fields, and `__DMB()` before publishing ringbuffer write indices):

- **M0 → M4**: Write config fields in `ipc_`, then call `baseband::signal()`. On M4, `Processor::on_signal()` wakes up.
- **M4 → M0**: Write telemetry/frames in `ipc_`, then call `standalone_bb::signal_host()`. On M0, `ui::View::on_baseband_event()` is invoked automatically by `StandaloneViewMirror`.
- **Periodic UI updates**: Override `ui::View::on_framesync()` (called at ~60 Hz).

### Memory Budgets (HackRF One vs HackRF Pro)

- **M4 Baseband Code** lives in Bank 2 (`m4_code`): **40 KiB** on HackRF One, **64 KiB** on HackRF Pro. Keeping `BB_FLASH_SIZE 40k` guarantees compatibility with both boards.
- **Bank 1 (`standalone_app`)** is shared between the M0 `.ppmp` (loaded from the top down) and the M4 baseband RAM (from the bottom up):
  - **HackRF One**: `88 KiB` total → `M0_app_size + BB_RAM_SIZE <= 88 KiB`
  - **HackRF Pro (PRALINE)**: `128 KiB` total → `M0_app_size + BB_RAM_SIZE <= 128 KiB`
- Keep `BB_RAM_SIZE` tight to your baseband's actual RAM usage (e.g. `32k` for ADS-B, `36k` for WFM) to maximize free space for the M0 UI.

---

## 4. Complete Walkthrough: ADS-B GPS Jammer Detector (`src/adsb_gpsjam/`)

The [`src/adsb_gpsjam/`](src/adsb_gpsjam/) app is a complete reference example combining a custom 1090 MHz Cortex-M4 demodulator, lock-free SPSC IPC, Mayhem-compatible RF controls, and a responsive graphical dashboard.

### How it works

1. **Private IPC ([`adsb_gpsjam_ipc.hpp`](src/adsb_gpsjam/adsb_gpsjam_ipc.hpp))**:
   Defines `AdsbGpsJamIPC` with radio constants (`1090 MHz`, `2.0 Msps`, `2.5 MHz` BW), live counters (`total_preambles`, `adsb_frames`, `dropped_frames`), and a 16-slot lock-free SPSC ringbuffer of verified 112-bit DF17/DF18 frames.

2. **Cortex-M4 Baseband ([`baseband/adsb_gpsjam_bb.cpp`](src/adsb_gpsjam/baseband/adsb_gpsjam_bb.cpp))**:
   Subclasses `standalone_bb::Processor` and starts SGPIO DMA streaming with `standalone_bb::run(processor, baseband::Direction::Receive, 2'000'000U, true)`:
   - Runs the 2 Msps 16-sample Mode-S preamble detector and PPM bit slicer in `execute(const buffer_c8_t& buffer)`.
   - Verifies 24-bit Mode-S CRC (`0x1205FFF`) on 112-bit Extended Squitter (`DF 17` / `DF 18`) frames right on the M4 core.
   - Pushes valid frames into `ipc->ring`, issues `__DMB()`, advances `ipc->write_idx`, and notifies M0 via `standalone_bb::signal_host()`.

3. **Cortex-M0 App & Graphical Dashboard ([`adsb_gpsjam.hpp`](src/adsb_gpsjam/adsb_gpsjam.hpp), [`adsb_gpsjam.cpp`](src/adsb_gpsjam/adsb_gpsjam.cpp))**:
   - Configures zero-IF 1090 MHz RX (`set_use_quarter_rate_offset(false)`, RF Amp ON, LNA 32, VGA 32) and starts the embedded baseband with `baseband::run_image(ipc_)`.
   - In `on_baseband_event()`, drains frames from the ringbuffer and decodes DO-260B GPS integrity fields per aircraft (up to 32 active aircraft, auto-expiring after 90 s):
     - **TC 1–4**: Aircraft callsign
     - **TC 0, TC 9–18, TC 20–22**: **NIC** (Navigation Integrity Category; `NIC == 0` indicates lost GPS integrity)
     - **TC 31**: **NACp** (Navigation Accuracy Category for Position) & **SIL** (`NACp < 5` = jammed, `NACp 5..7` = degraded, `NACp >= 8` = good)
     - **Drop detector**: Flags aircraft that suddenly drop from `OK` to `DEG`/`JAM` (`DRP`)
   - In `on_framesync()` (60 Hz), ticks a 1-second timer to expire stale aircraft and appends a sample every 2 seconds to the live 3.5-minute sparkline trend chart.
   - `GpsJamDashboard::paint()` renders a status card (`CLEAR (OK)` / `LOW WARN` / `GPS JAM!`), interference `%` gauge, live trend bar graph, and a severity-sorted aircraft table — dynamically adapting to both `240x320` and `320x240` displays.

4. **Build configuration ([`CMakeLists.txt`](src/adsb_gpsjam/CMakeLists.txt))**:
   ```cmake
   cmake_minimum_required(VERSION 3.16)
   get_filename_component(APP_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
   project(${APP_NAME} CXX C ASM)

   if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
       include("${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
   else()
       include("${CMAKE_CURRENT_SOURCE_DIR}/../common/config/mdk_standalone_app.cmake")
   endif()

   mdk_standalone_app(BB_RAM_SIZE 32k)
   ```

5. **Compile and run**:
   ```bash
   ./mbt adsb_gpsjam
   ```
   Copy the single resulting file `src/output_ppmp/adsb_gpsjam.ppmp` (~32 KiB total, leaving >30 KiB free RAM on HackRF One) to `/APPS/` on your SD card, and launch **Receive → GPS Jam ADS-B**.

---

## 5. Other Reference Apps in This Repo

- [`src/wfm_rx/`](src/wfm_rx/) — Standalone Wideband FM stereo/mono audio receiver (`103.3 MHz`, `3.072 Msps`, `-fs/4` offset, `audio::output`, `audio_dma`, `dsp_decimate`, `dsp_demodulate`).
- [`src/adsb_raw/`](src/adsb_raw/) — Standalone 1090 MHz ADS-B / Mode-S raw hex frame monitor with `CRC OK` / `ALL` filter.
- [`src/uart/`](src/uart/) — Plain M0 standalone app communicating with the ESP32-S3 external module over I2C (no baseband).
