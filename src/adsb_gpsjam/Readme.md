# GPS Jamming Detector via ADS-B (`adsb_gpsjam`)

Self-contained single-file Standalone API v5 app (`.ppmp` with embedded 1090 MHz ADS-B Cortex-M4 baseband) that detects nearby GNSS / GPS interference using real DO-260B / GPSJam.org aviation integrity metrics:

- **NIC (Navigation Integrity Category)** from Airborne Position frames (TC 0, TC 9–18, TC 20–22)
- **NACp (Navigation Accuracy Category - Position)** & **SIL** from Operational Status frames (TC 31)
- **Sudden Drop Detector** (`DRP`) when a previously healthy aircraft drops to degraded/jammed GPS
- **Graphical + Textual UI**: color-coded status card (`TISZTA / ENYHE ZAVAR / GPS ZAVAR!`), interference `%` gauge, live 3.5-minute sparkline trend graph, and per-aircraft `ICAO / Callsign / NIC / NACp / Status` table (affected aircraft pinned at top).

## Build

```sh
./mbt adsb_gpsjam
```

## Install

Copy the single bundled file `src/output_ppmp/adsb_gpsjam.ppmp` to `/APPS/` on the SD card (or embed `src/output_h/adsb_gpsjam.h` for I2C module), then launch **Receive → GPS Jam ADS-B**.
