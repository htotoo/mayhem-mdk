# DPX Spectrum (Real-Time Digital Phosphor Spectrum Analyzer)

A standalone PortaPack Mayhem RTSA-style **Digital Phosphor (DPX) Persistence Spectrum Analyzer** with an embedded Cortex-M4F real-time FFT baseband.

## Features

- **Real-Time Multi-FFT Engine (Cortex-M4F)**: Computes up to **~4,900 Hann-windowed 256-point FFTs per second** and packs 8 peak-detected sub-slices into every ~45 ms frame. Short frequency-hopping (FHSS) bursts from **drones (OcuSync, ELRS, FrSky), Bluetooth/BLE, Wi-Fi, and ISM transmitters** are preserved instead of being averaged into the noise floor.
- **True 2D Occurrence / Density Heatmap**: A 256×192 4-bit persistence bitmap tracks how often each frequency-amplitude bin is hit. Continuous carriers glow white/red-hot while fleeting FHSS hops flash bright blue/cyan and slowly fade out.
- **6 Selectable Spans**: `20M`, `10M`, `5M`, `2.5M` (direct Zero-IF with center DC-spike suppression), plus `1M` and `500k` (4 MHz ADC with `-fs/4` FIR decimation for zero DC spike).
- **3 Phosphor Color Palettes**: `DPX` (Tektronix thermal blue→cyan→green→yellow→red→white), `Fire` (plasma infrared), and `Phos` (classic P31 green CRT).
- **Configurable Persistence (`Tr`)**: `Fast`, `Med`, `Long`, or `Inf` (infinite accumulation until `Clr`).
- **Peak-Hold Ceiling (`Pk`), Floor/Gain (`Fl`), Freeze (`Frz`), and Touch Marker**: Tap anywhere on the spectrum to place a vertical frequency marker with live MHz & dBFS readout.
- **Flicker-Free & Multi-Resolution**: Uses atomic scanline blitting (`draw_pixels`) and `UI_POS_*` macros for both **PortaPack (`240×320`)** and **PortaRF (`320×480`)**, with all large buffers in Bank 1 static `.bss` (works cleanly on both HackRF One and HackRF Pro).

## Building

From the repository root:

```bash
./mbt dpx_spectrum
```

Output single-file bundle:

- `src/output_ppmp/dpx_spectrum.ppmp`
