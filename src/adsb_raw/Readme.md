# ADS-B Raw Hex Receiver (`adsb_raw`)

Self-contained Standalone API v5 1090 MHz Mode-S / ADS-B receiver that prints decoded raw frames in hex (14-byte / 112-bit and 7-byte / 56-bit frames) with Mode-S CRC-24 validation.

- **Radio defaults:** `1090.0 MHz`, `2.0 Msps`, `2.5 MHz` BW, RF Amp ON, LNA 32, VGA 32.
- **Colors:** Green = ADS-B (DF17/DF18) CRC OK, Cyan = other Mode-S CRC OK, Yellow = CRC fail (in `ALL` mode).

## Build

```sh
# Using native mbt (no Docker):
./mbt adsb_raw
```

## Install

Copy both files from `src/output_ppmp/` to `/APPS/` on the SD card:
- `/APPS/adsb_raw.ppmp`
- `/APPS/adsb_raw.ppbb`

Launch **Receive → ADS-B Raw**.
