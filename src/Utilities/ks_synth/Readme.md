# Karplus-Strong String Synthesizer (`ks_synth`)

Real-time 8-voice polyphonic Karplus-Strong plucked-string synthesizer standalone app for PortaPack Mayhem (Cortex-M0 touchscreen UI + Cortex-M4 fixed-point 24 kHz stereo DSP).

## Features

- **Touchscreen Tap & Drag-Strum**:
  - **Tap** any of the 8 visual strings to pluck it immediately.
  - **Drag** up or down across the strings to strum smoothly like a real harp or guitar.
  - **Horizontal pluck position**: tapping or strumming on the **left** (near the neck) produces a warm, mellow fingerstyle tone; tapping on the **right** (near the bridge) produces a bright, crisp pick tone via a pluck-position comb filter.
- **Physical Controls**:
  - **Encoder / Up / Down** plucks strings sequentially; **Select** re-plucks the current string; **Right** or **Strum** button strums a staggered chord (alternating downstroke / upstroke); **Mute** applies a realistic palm mute.
- **6 Acoustic Instrument Voicings**: `Guitar`, `Harp`, `Koto`, `Bass`, `Sitar` (with jawari shimmer), and `Banjo`, plus `Shrt / Med / Long` decay control.
- **8 Musical Scales & Tunings**: `C Maj`, `A Min`, `Open G`, `E Min`, `Japan` (Hirajoshi koto), `Blues`, `D Min`, and `Guitar` (standard tuning + high extensions).
- **Real-Time Fixed-Point M4 DSP**: 8 independent `int16_t` ring buffers with 2-tap averaging filter, first-order allpass fractional-delay tuning (< 0.1 cent accuracy), gentle stereo panning, and soft-clipping limiter, driving the 24 kHz I2S audio codec directly via GPDMA.

## Build

```sh
./mbt ks_synth
```

Copy the single bundled file `src/output_ppmp/ks_synth.ppmp` to `/APPS/` on your PortaPack SD card (works on both HackRF One and HackRF Pro).
