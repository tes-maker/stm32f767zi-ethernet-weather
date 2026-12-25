# Caen weather on a NUCLEO-F767ZI

STM32 firmware in C that fetches the current weather in Caen, France over **Ethernet** and prints it on the **UART**. It runs without an RTOS, using STM32 HAL and LwIP.

**[Download the tutorial (PDF)](https://github.com/tes-maker/stm32f767zi-ethernet-weather/raw/main/TUTORIAL.pdf)** · [Read it online](TUTORIAL.md)

![Serial output](screenshots/18-uart.png)

The tutorial covers the whole project with screenshots, from the CubeMX configuration to the serial output.

> **Status:** tested in the [Renode](https://renode.io) emulator with real Internet access, including an unplugged cable, a refused connection and a silent server. Not yet tested on a physical board.

## Features

- IP address from DHCP, name lookup with DNS, then an HTTP request to [Open-Meteo](https://open-meteo.com) (no API key)
- Update every 10 minutes, or when you press the blue button
- Automatic retry after an error or a cable reconnection
- LEDs: green for success, blue for a request in progress, red for an error

## What you need

- A NUCLEO-F767ZI board, a micro-USB cable, and an Ethernet cable to a router with DHCP and Internet access
- STM32CubeIDE 1.19

## Quick start

1. Clone the repository:
   ```bash
   git clone https://github.com/tes-maker/stm32f767zi-ethernet-weather.git
   ```
2. In STM32CubeIDE, choose *File → Import… → General → Existing Projects into Workspace* and select `meteo_caen`.
3. Connect both cables, then click **Run**.
4. Open the serial port:
   ```bash
   picocom -b 115200 /dev/ttyACM0
   ```

For another city, change `CITY`, `LATITUDE` and `LONGITUDE` in [`weather.c`](meteo_caen/Core/Src/weather.c).

## Main files

| File | Contents |
|---|---|
| [`weather.c`](meteo_caen/Core/Src/weather.c) | DNS, HTTP request, JSON parsing and display |
| [`main.c`](meteo_caen/Core/Src/main.c) | main loop, button, `printf` over USART3 |
| [`STM32F767ZITX_FLASH.ld`](meteo_caen/STM32F767ZITX_FLASH.ld) | linker script, with 16 KB reserved for Ethernet |
| [`meteo_caen.ioc`](meteo_caen/meteo_caen.ioc) | CubeMX configuration |

## Credits

Weather data by [Open-Meteo](https://open-meteo.com), under CC BY 4.0. The STM32 HAL, CMSIS and LwIP code keeps its own licences, included in `meteo_caen/Drivers` and in the source file headers.
