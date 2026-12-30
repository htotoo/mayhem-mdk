# App manager for ESP32PP

# to build

cmake -DCMAKE_TOOLCHAIN_FILE=arm-none-eabi-toolchain.cmake -B build -S.
make -C build espapps

## Build with mbt

```sh
./mbt espapps
```
