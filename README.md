# Stairway controller firmware

Firmware for the main controller of the automatic stairway lighting, based on
Raspberry Pi Pico W. It polls the distance sensors over RS485 (Modbus RTU),
tracks people walking up and down and lights the steps one by one on a WS2812
LED strip.

Part of the [stairway](https://github.com/sobs1992/stairway) project:

- **stairway-controller-fw**: this repository
- [stairway-sensor-fw](https://github.com/sobs1992/stairway-sensor-fw): STM32 distance sensor boards
- [stairway-schematic](https://github.com/sobs1992/stairway-schematic): schematic and PCB

## Features

- Up/down detection with two sensor boards (top and bottom of the stairs), two rangefinders each
- Smooth step-by-step LED animation on a WS2812 strip
- Light sensor: the lighting only works when it is dark
- Wi-Fi access point with a web page for status and settings
- Command line over USB CDC
- Settings stored in flash

## Hardware

| Signal                | Pico W pin                |
|-----------------------|---------------------------|
| WS2812 data           | GPIO3                     |
| RS485 TX / RX (UART1) | GPIO8 / GPIO9             |
| RS485 direction (DE)  | GPIO4                     |
| Modbus activity LED   | GPIO12                    |
| Light sensor (ADC0)   | GPIO26                    |
| Wi-Fi AP on/off       | BOOTSEL button            |

Modbus: 9600 baud, 8N1. Sensor board addresses: bottom = 1, top = 2.

## Web interface

The access point is enabled by default:

- SSID: `Stairway`, password: `12345678`
- Address: http://192.168.4.1

A short press on BOOTSEL turns the access point on or off. The on-board LED
shows its state and blinks when a sensor reports an error.

### Sensor view

The page can show what a rangefinder sees and set its region of interest (ROI):
the part of the 16x16 SPAD array the sensor measures with. This needs sensor
board firmware with ROI support; older boards keep working, only without the view.

| Request                     | Description                                                       |
|-----------------------------|-------------------------------------------------------------------|
| `GET /api/roi`              | ROI of the four sensors: `{"roi":[{"valid","w","h","cx","cy"}, ...]}` |
| `POST /api/roi`             | `{"sensor":0..3,"w":4..16,"h":4..16,"cx":0..15,"cy":0..15}`, stored on the board |
| `GET /api/scan?sensor=N`    | Starts or keeps a scan; `{"active","cols","rows","frame","roi","dist":[...]}` |
| `POST /api/scan_stop`       | Stops the scan                                                    |

Sensors are numbered as on the page: 0, 1 – top board, 2, 3 – bottom board
(after the "swap" settings). A scan moves a window of the working ROI size over
the array and measures each position; while it runs, that board does not detect
people. It stops by itself 5 s after the last `GET /api/scan`.

## Building

Requirements: `cmake`, `make`, `arm-none-eabi-gcc` and
[`html-minifier-terser`](https://www.npmjs.com/package/html-minifier-terser)
(used to embed the web page into the firmware).

```sh
git clone --recursive https://github.com/sobs1992/stairway-controller-fw.git
cd stairway-controller-fw
make
```

pico-sdk 2.2.0 comes as a submodule. If you cloned without `--recursive`, run
`git submodule update --init --recursive`. To build against a different SDK,
pass `-DPICO_SDK_PATH=...` to cmake. `$PICO_SDK_PATH` from the environment is
used only when the submodule is not checked out.

picotool 2.2.0 (needed to produce the `.uf2`) is also a submodule. If no
installed picotool is found, it is built from that submodule on the first build,
so no network access is needed. To use a prebuilt picotool, set
`PICO_TOOL_PATH` to its directory.

## Flashing

```sh
make flash   # waits for the Pico in BOOTSEL mode and copies build/main.uf2
make run     # flash, then open the USB console in putty
```

## Layout

| Directory        | Contents                                         |
|------------------|--------------------------------------------------|
| `stairway/`      | step lighting and sensor polling                 |
| `modbus_master/` | Modbus RTU master over RS485                     |
| `ws2812_pio/`    | WS2812 driver on PIO                             |
| `light_sensor/`  | ambient light sensor (ADC)                       |
| `settings/`      | settings in flash                                |
| `network/`       | Wi-Fi AP, DHCP, DNS and HTTP server; web page in `http_server/assets/` |
| `cli/`, `commands/` | USB command line                              |
| `pico-sdk/`      | Raspberry Pi Pico SDK (submodule)                |
| `picotool/`      | picotool sources (submodule)                     |
