# FreqSuggest

Offline RF frequency allocation and signal identification lookup app for PortaPack Mayhem (works on both HackRF One and HackRF Pro — no SD card database file required at runtime).

## Features

- **1,715 curated RF allocations & channels** embedded directly inside the compiled `freqsuggest.ppmp` binary using lossless varint + byte-pair dictionary compression (~36.9 KB embedded DB, < 64 KiB total app RAM).
- **Overlap lookup**: displays every matching band and discrete channel covering the entered frequency (e.g., `1090.01 MHz` matches both `Aeronautical Radionavigation (DME / TACAN / SSR)` and `ADS-B / Mode S extended squitter`).
- **Nearest-neighbor hints**: if no exact allocation matches, displays the closest allocation immediately below and above the entered frequency.
- **Region filter**: `ALL`, `EU/R1`, `US/R2`, or `R3/AU` (always includes `GLOBAL` entries).
- **Fast digit-by-digit frequency entry**: press `Select` on `Freq` to edit individual digits (down to 100 Hz), or rotate the encoder with configurable step (`1k`, `10k`, `25k`, `100k`, `1M`, `10M`).

## Updating the Database

Edit [`freqsuggest.csv`](freqsuggest.csv) (`start_hz,end_hz,modulation,category,region,name` — no commas inside fields) and rebuild; `CMakeLists.txt` automatically runs [`gen_db.py`](gen_db.py) to regenerate `freq_db.hpp` whenever `freqsuggest.csv` is modified.

## Building

```bash
./mbt freqsuggest
```
