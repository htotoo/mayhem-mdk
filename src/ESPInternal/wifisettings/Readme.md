# Wifi settings app for ESP32PP

# to build

cmake -DCMAKE_TOOLCHAIN_FILE=arm-none-eabi-toolchain.cmake -B build -S.
make -C build wifisettings

## Build with mbt

```sh
./mbt wifisettings
```
