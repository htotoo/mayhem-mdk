# PortaPack Mayhem External Module Developer Kit "MDK"
This is the Developer Kit External Module for the [HackRF+PortaPack H4](https://github.com/portapack-mayhem/mayhem-firmware)

<img src="./docs/mdk.jpg" width="700">

<img src="./docs/pcb.jpg" width="700">


## How to get the hardware
All the design files are in the pcb folder. They are set up so you can let [JLCPCB](https://jlcpcb.com/) manufacture a few boards by using the files in pcb/production.


## How to compile
The software consists of two separate parts:
- **Standalone Apps** (`.ppmp`, with optional embedded Cortex-M4 RF baseband) executed on the PortaPack.
  - Full guide (creating apps, `./mbt` native build without Docker, using the radio/audio/baseband API, and the ADS-B GPS Jammer Detector example): **[README_APPS.md](README_APPS.md)**
  - Legacy Docker build guide: [src/uart/Readme.md](src/uart/Readme.md)
- **Firmware for the ESP32-S3** external module:
  - The guide can be found [here](src/portapack-external-module/README.md)
  - Note: ESP-IDF version 5.4 introduced a breaking change in the I2C subsystem. So use the latest version of 5.3.

## How to use the example UART app
Once the Firmware is uploaded and the module is plugged into the Portapack, the UART app should appear in the Utilities menu.

![uart app](./docs/uart.png)

The UART app will display any UART signal on pin 14.

## Schematics
![dcdc](./docs/dcdc.png)

![gpioin](./docs/gpioin.png)

![buttons](./docs/buttons.png)

![usb](./docs/usb.png)

![esp32](./docs/esp32.png)

![gpioout](./docs/gpioout.png)


## Pinout
![pinout](./docs/H4MPinout.png)
