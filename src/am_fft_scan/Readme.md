# AM FFT Scan (Wideband FFT AM Voice Scanner)

A standalone PortaPack Mayhem wideband FFT scanner with an embedded dual-mode Cortex-M4 baseband that rapidly sweeps **all major AM voice bands** in 2.4 MHz FFT hops and instantaneously switches to **AM voice reception** the moment a transmission appears.

## Supported AM Bands

| Band | Frequency Range | Hops | Sweep Time | Channel Grid |
|---|---|---|---|---|
| `Air118` | 118.000 – 137.200 MHz | 8 | ~80 ms | 25 kHz / 8.33 kHz (Civil VHF Airband) |
| `Mil225` | 225.000 – 301.800 MHz | 32 | ~320 ms | 25 kHz (Military UHF Airband Low, 243.0 Guard) |
| `Mil302` | 301.800 – 378.600 MHz | 32 | ~320 ms | 25 kHz (Military UHF Airband High) |
| `CB 27M` | 26.960 – 27.410 MHz | 1 | ~10 ms | 10 kHz (+5 kHz offset, all 40 CB channels at once!) |
| `10m AM` | 28.000 – 29.700 MHz | 1 | ~10 ms | 10 kHz (10-meter Amateur Radio AM/DX) |
| `SW AM` | 5.800 – 15.400 MHz | 4 | ~40 ms | 5 kHz (HF Shortwave AM Broadcast 49m–19m) |

## Key Features

- **Dual-Mode Zero-Reload Baseband (Cortex-M4F)**: Runs continuously at 3.072 MHz. Scans with averaged 256-point Hann-windowed FFTs (12 kHz/bin) and switches in <10 ms to `-fs/4` DC-free 6 kHz **AM voice demodulation** with voice AGC, 300–3000 Hz audio bandpass filtering, and 48 kHz I2S output.
- **5-Layer Constant Noise, Spur & Whistle Rejection**:
  1. **Hard DC Mask + Alternating LO Dither**: Masks ±60 kHz around the LO DC spike and dithers hop centers by ±125 kHz on odd passes (or offsets LO completely outside CB).
  2. **Per-Slot Adaptive Baseline (up to 768 slots)**: Learns constant birdies, harmonics, and local interference during fast startup calibration (`Cal`) and continuously tracks drift.
  3. **Narrowband Carrier Shape Check**: Compares peaks against ±48 kHz shoulders to reject broadband impulse noise.
  4. **Real-Time Voice vs Whistle Filter (`VF: On/Off`)**: Splits demodulated AM audio into a 300–1150 Hz voice band vs 1150–3000 Hz whistle/hiss band + zero-crossing rate (`ZCR`). Pure high-pitched whistles, off-channel beat tones, scan-LO spurs, and silent dead carriers are silently rejected before unmuting audio, absorbed into the baseline, and placed on cooldown.
  5. **One-Tap Skip & Permanent Lockout**: `Skip` applies a 10 s cooldown, `Lock` permanently blacklists a channel for the session (`L:N` clears lockouts).
- **Responsive Layout**: Uses `UI_POS_*` macros for both **PortaPack (`240×320`)** and **PortaRF (`320×480`)**, with all large arrays in Bank 1 static `.bss` (works cleanly on HackRF One and HackRF Pro).

## Building

From the repository root:

```bash
./mbt am_fft_scan
```

Output single-file bundle:

- `src/output_ppmp/am_fft_scan.ppmp`
