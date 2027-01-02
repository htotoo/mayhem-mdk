# IQ XY Scope (Real-Time I/Q Constellation Viewer)

A standalone PortaPack Mayhem application with an embedded Cortex-M4 DSP baseband that plots live channelized **I/Q samples** on an **X-Y CRT phosphor oscilloscope**.

## Features

- **DC-Spike-Free Channelizer (Cortex-M4)**: Samples at 3.072 MHz with `-fs/4` quarter-rate LO translation and multi-stage FIR decimation, eliminating HackRF's hardware DC spike at the center of the constellation.
- **6 Selectable Channel Bandwidths**: `750k`, `200k`, `80k`, `25k`, `12.5k`, and `6k` — covering broadcast WFM, DMR/TETRA/4FSK, PMR/NFM, ISM OOK/ASK, BPSK/QPSK, AM, and CW beacons.
- **Smart Rate Limiting & Coherent Averaging**: Delivers 256 rate-limited I/Q points per ~45 ms frame with optional `1x / 2x / 4x / 8x` coherent boxcar averaging on the M4 to sharpen digital constellation clouds.
- **Flicker-Free CRT Phosphor Persistence**: Compact 4-bit packed density framebuffer with 16-level P31 green-to-white heat grading and atomic scanline blitting (`draw_pixels`) over an embedded graticule (unit circle, 0.5 circle, I/Q axes, 45-degree diagonals).
- **Auto-Gain (AGC) & Manual Gain**: Automatic radial scaling onto the unit circle (`Auto`), or fixed `1x..16x` gain for comparing absolute signal levels.
- **Dot & Vector Modes**: Switch between classic constellation point clouds (`Dot`) and connected phase-trajectory vectors (`Vec`).
- **Live Modulation Hint & ADC Clip Detector**: Computes radial spread (`Sp%`) to highlight constant-envelope (`CONST ENV`), phase/amplitude (`PSK / QAM`, `AM / OOK`), `NOISE`, or `ADC CLIP!`.
- **Responsive Layout**: Uses `UI_POS_*` macros to scale cleanly across both PortaPack (`240x320`, `220x220` scope) and PortaRF (`320x480`, `256x256` scope), while fitting comfortably on HackRF One and HackRF Pro.

## Quick Visual Guide

| Signal Type | Recommended BW | Expected XY Pattern |
|---|---|---|
| Broadcast FM (WFM, e.g. 103.3 MHz) | `200k` | Crisp bright glowing circle on the unit ring |
| Narrowband FM / FSK / GFSK / DMR | `25k` or `12.5k` | Tight constant-radius ring (`CONST ENV`) |
| Unmodulated Carrier (CW) | `6k` | Single dot rotating smoothly around the circle |
| OOK / ASK (433.92 MHz remotes) | `25k` or `80k` | Center dot (OFF) + outer ring/cloud (ON) |
| BPSK / QPSK | `12.5k`–`80k` | 2 or 4 dense hot-white clusters (try `Av: 2x/4x`) |
| Saturated / Overdriven RX | Any | Square shape + `ADC CLIP!` warning -> lower LNA/VGA |

## Building

From the repository root:

```bash
./mbt iq_constellation
```

Output bundle (M0 UI + embedded M4 baseband in a single file):

- `src/output_ppmp/iq_constellation.ppmp`
