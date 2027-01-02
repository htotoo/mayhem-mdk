# SAM TTS (`sam_tts`)

Real-time English Text-to-Speech standalone app for PortaPack Mayhem using **SAM (Software Automatic Mouth)** running directly on the Cortex-M4 baseband processor and streaming 24 kHz PCM straight to the PortaPack I2S audio codec — no WAV files or large audio buffers required.

## Features

- **Real-time synthesis**: streams 22,050 Hz SAM formant output through a 16-byte sliding window and fixed-point linear resampler directly into the 24 kHz I2S GPDMA ring buffer.
- **Text input & quick history**: press **Edit** to enter any English phrase on the virtual keyboard (speaks immediately upon pressing OK and saves it to the top of the 8-item history persisted in `SETTINGS/sam_tts.txt`).
- **One-button replay**: navigate the recent phrases list and press **Select** (or tap) to speak any saved phrase immediately, or press **Speak** / **Stop** at any time.
- **Voice presets & tuning**: built-in classic SAM presets (`SAM`, `Elf`, `Robot`, `Stuffy`, `Old`, `Alien`) plus live Speed, Pitch, Sing mode, Volume, and real-time audio level meter.

## Build

```sh
./mbt sam_tts
```

Copy the single bundled file `src/output_ppmp/sam_tts.ppmp` to `/APPS/` on your PortaPack SD card (works on both HackRF One and HackRF Pro).
