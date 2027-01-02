# The SatTrack app for ESP32PP

# to build

cmake -DCMAKE_TOOLCHAIN_FILE=arm-none-eabi-toolchain.cmake -B build -S.
make -C build sattack

## Build with mbt

```sh
./mbt espmanager
```
