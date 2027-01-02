# WFM Standalone (`wfm_rx`)

Self-contained Standalone API v5 Wideband FM receiver example for `mayhem-mdk` using the Mayhem-compatible drop-in wrappers (`portapack.hpp`, `audio.hpp`, `baseband_api.hpp`, `ui_receiver.hpp`, `ui_freq_field.hpp`), `NavigationView` / `StandaloneViewMirror`, and the bundled Cortex-M4 baseband SDK (`common/baseband/`).

## Build

Builds a single self-contained `wfm_rx.ppmp` (Cortex-M0 UI + embedded Cortex-M4 baseband) with zero external repo dependencies:

```sh
./mbt wfm_rx
```

## Install

Copy the bundled file from `src/output_ppmp/` to `/APPS/` on the SD card:
- `/APPS/wfm_rx.ppmp`
