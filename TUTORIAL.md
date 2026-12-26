# Caen weather on a NUCLEO-F767ZI, over Ethernet and UART

The board connects to the Internet through its Ethernet port, asks [Open-Meteo](https://open-meteo.com) (free, no key) for the weather in Caen, and prints it on the USB serial port.

![Result in the serial terminal](screenshots/22-uart.png)

*Serial output of the compiled program, run in the Renode emulator with real Internet access.*

**Two ways to follow this tutorial**

- **Use the supplied project** (`meteo_caen/`): import it with *File → Import… → General → Existing Projects into Workspace*, then go to [step 7](#7-build).
- **Build it all yourself**: start at step 1.

## Hardware and software

- A **NUCLEO-F767ZI** board and a micro-USB cable, plugged into the ST-LINK side (CN1).
- An Ethernet cable to a **home router**: the board needs a DHCP server and Internet access. A Wi-Fi hotspot alone is not enough.
- STM32CubeIDE **1.19** (which includes CubeMX) and the STM32Cube FW_F7 **V1.17.4** package. From version 2.0, CubeMX is a separate program: the settings are the same, but the windows differ.

## 1. Create the project

Click **Start new STM32 project**.

![CubeIDE home page](screenshots/01-home.png)

If CubeMX reports a failed download (`crdb.zip`), close the message: the local database is enough.

Open the **Board Selector** tab (not *MCU/MPU Selector*), search for `NUCLEO-F767ZI`, select the board, then click **Next**.

![Choosing the board](screenshots/02-board.png)

Name the project `meteo_caen`, choose its folder, then click **Next** and **Finish**.

![Project name](screenshots/03-name.png)

When asked *Initialize all peripherals with their default Mode ?*, answer **No**. *Yes* would also switch on peripherals this project does not use, such as USB.

![Answer No](screenshots/04-peripherals.png)

Then agree to open the *Device Configuration Tool* perspective (CubeMX).

## 2. Enable only what you need

CubeMX knows how the board is wired, so the pins already have names:

- **orange**: reserved for a function that is still off
- **green**: in use

![Pins at the start](screenshots/05-reserved.png)

Three peripherals are enough. The LEDs and the blue button are already set up.

### Ethernet

Under **Connectivity → ETH**, set the mode to **RMII**.

![Ethernet configuration](screenshots/06-eth.png)

The *GPIO Settings* tab lists the nine pins, which are now green:

![Ethernet pins](screenshots/07-eth-gpio.png)

| Pin | Signal | Purpose |
|---|---|---|
| PA1 | ETH_REF_CLK | 50 MHz clock supplied by the PHY |
| PA2 | ETH_MDIO | PHY configuration (data) |
| PC1 | ETH_MDC | PHY configuration (clock) |
| PA7 | ETH_CRS_DV | receive: data valid |
| PC4 | ETH_RXD0 | receive, bit 0 |
| PC5 | ETH_RXD1 | receive, bit 1 |
| PG11 | ETH_TX_EN | transmit enable |
| PG13 | ETH_TXD0 | transmit, bit 0 |
| PB13 | ETH_TXD1 | transmit, bit 1 |

> **If you started from the bare microcontroller instead of the board**, check this table carefully: CubeMX picks other pins for TX_EN and TXD0. Move them to PG11 and PG13, or nothing will leave the board. Also check that USART3 is on PD8/PD9, and set up the LEDs (outputs PB0 `LD1`, PB7 `LD2`, PB14 `LD3`) and the button (input PC13 `USER_Btn`) with exactly these labels, because the program uses them.

### Serial port

Under **Connectivity → USART3**, set the mode to **Asynchronous**. Check for **115200** baud, 8 bits, no parity, 1 stop bit. This UART (PD8/PD9) is wired to the ST-LINK, so it appears as the PC's USB serial port.

![USART3](screenshots/08-usart3.png)

### Debug port

Under **System Core → SYS**, set *Debug* to **Serial Wire**. This keeps PA13 and PA14 for the ST-LINK, which programs the board.

![Debug port](screenshots/09-sys.png)

### Result

PG6 and PG7 are green too, but they only serve USB. To free them, click each one and choose **Reset_State** (optional). The pins that stay orange are off: leave them alone.

![Final pinout](screenshots/10-pinout.png)

## 3. Configure the clock

Open the **Clock Configuration** tab. If CubeMX offers to run the automatic clock solver, answer **No**: there is only one setting to change.

**HCLK is red.** The chip starts on its internal 16 MHz oscillator (HSI), but Ethernet needs HCLK to be at least 25 MHz.

![HCLK too low](screenshots/11-clock-error.png)

The PLL already turns these 16 MHz into 96 MHz. You only have to use it:

1. In **System Clock Mux**, select **PLLCLK**.
2. Check that **APB1 Prescaler** is **/2**. With /1, APB1 would run at 96 MHz, above its 54 MHz limit.

![Clock at 96 MHz](screenshots/12-clock.png)

Nothing should be red any more. The values to check, from left to right:

| Setting | Value | Result |
|---|---|---|
| PLL Source Mux | HSI | 16 MHz |
| PLLM | /16 | 1 MHz |
| \*N | X 192 | 192 MHz |
| /P | /2 | 96 MHz |
| System Clock Mux | PLLCLK | SYSCLK = 96 MHz |
| AHB Prescaler | /1 | HCLK = 96 MHz |
| APB1 Prescaler | /2 | 48 MHz (54 max), also feeds USART3 |
| APB2 Prescaler | /1 | 96 MHz (108 max) |

The board's Ethernet chip supplies the separate 50 MHz clock on PA1, so there is nothing to set for it here.

## 4. Enable LwIP

LwIP is the network stack: IP, DHCP, DNS and TCP. Back in **Pinout & Configuration**, under **Middleware and Software Packs → LWIP**, tick **Enabled**.

![Enabling LwIP](screenshots/13-lwip.png)

**Platform Settings tab** (the yellow triangle): choose **LAN8742** in both lists. This is the board's Ethernet chip.

![Choosing the PHY](screenshots/14-phy.png)

**General Settings tab**: set **LWIP_DNS** to *Enabled*. DHCP already is.

![Enabling DNS](screenshots/15-dns.png)

**Key Options tab**: set up the memory.

| Parameter | Value | Why |
|---|---|---|
| `MEM_SIZE` | `10240` | the default 1600 bytes is a little tight |
| `LWIP_RAM_HEAP_POINTER` | `0x2007D000` | puts the LwIP heap in SRAM2, which you reserve in step 5 |

![LwIP memory](screenshots/16-memory.png)

> The default address, `0x20048000`, is in the middle of your program's RAM, and the linker does not know it. Everything works while the program is small, then the variables and the network overwrite each other.

Save with **Ctrl+S** and agree to generate the code.

![Generating the code](screenshots/17-generate.png)

## 5. Reserve the Ethernet memory

The Ethernet controller reads and writes memory by itself (DMA). CubeMX plans its descriptors at address `0x2007C000`, but does not update the linker script. Open `STM32F767ZITX_FLASH.ld`.

Replace the `MEMORY` block, to take 16 KB from the RAM and give it to Ethernet:

```ld
MEMORY
{
  RAM     (xrw)   : ORIGIN = 0x20000000,   LENGTH = 496K
  ETH_RAM (xrw)   : ORIGIN = 0x2007C000,   LENGTH = 16K
  FLASH    (rx)    : ORIGIN = 0x8000000,   LENGTH = 2048K
}
```

![Linker script](screenshots/18-linker.png)

Then add this block just before `/* Remove information from the compiler libraries */`:

```ld
  .eth_ram (NOLOAD) :
  {
    . = ABSOLUTE(0x2007C000);
    *(.RxDecripSection)
    . = ABSOLUTE(0x2007C0A0);
    *(.TxDecripSection)
    . = ABSOLUTE(0x2007D000);
  } >ETH_RAM
```

> Do write `Decrip`, without the "s": the typo comes from ST's generated code. With the correct spelling, the section would be ignored without any error message.

## 6. Add the program

Copy two files from the supplied project:

- [`weather.h`](meteo_caen/Core/Inc/weather.h) into `Core/Inc`
- [`weather.c`](meteo_caen/Core/Src/weather.c) into `Core/Src`

Then complete `Core/Src/main.c`. Stay **between the `USER CODE` markers**: everything else is overwritten each time code is generated.

```c
/* USER CODE BEGIN Includes */
#include "weather.h"
#include <stdio.h>
/* USER CODE END Includes */
```

```c
  /* USER CODE BEGIN 2 */
  setvbuf(stdout, NULL, _IONBF, 0);   /* printf sends immediately, unbuffered */
  Weather_Init();
  GPIO_PinState last_button = HAL_GPIO_ReadPin(USER_Btn_GPIO_Port, USER_Btn_Pin);
  /* USER CODE END 2 */
```

```c
    /* USER CODE BEGIN 3 */
    MX_LWIP_Process();                /* network: receive, timers, cable */
    Weather_Process();                /* our application */

    /* Blue button B1: one update per press (rising edge) */
    GPIO_PinState button = HAL_GPIO_ReadPin(USER_Btn_GPIO_Port, USER_Btn_Pin);
    if (button == GPIO_PIN_SET && last_button == GPIO_PIN_RESET)
    {
      Weather_Refresh();
    }
    last_button = button;
  }
  /* USER CODE END 3 */
```

```c
/* USER CODE BEGIN 4 */
/* printf() -> USART3 -> ST-LINK -> PC USB serial port */
int __io_putchar(int ch)
{
  uint8_t byte = (uint8_t)ch;
  HAL_UART_Transmit(&huart3, &byte, 1, HAL_MAX_DELAY);
  return ch;
}
/* USER CODE END 4 */
```

![Completed main.c](screenshots/19-main.png)

> `MX_LWIP_Process()` keeps the whole network running, and CubeMX does not call it for you. Without it, the board never gets an IP address. Do not add `HAL_Delay()` to this loop.

### How `weather.c` works

1. **DHCP**: waits for the router to assign an IP address.
2. **DNS**: turns `api.open-meteo.com` into an address.
3. **TCP and HTTP**: connects to port 80 and sends the request, with Caen's coordinates.
4. **JSON**: extracts the values and prints them.
5. **Wait**: starts again after 10 minutes, or after 30 seconds if there was an error.

For another city, change `CITY`, `LATITUDE` and `LONGITUDE` at the top of the file.

## 7. Build

Click the hammer. The console should end with `0 errors, 0 warnings`.

![Build](screenshots/20-build.png)

## 8. Program the board

Plug in the USB and Ethernet cables, then click **Run** (green triangle). The first time, accept the suggested configuration with **OK**.

![Run](screenshots/21-run.png)

If CubeIDE offers to update the ST-LINK firmware, accept.

## 9. Read the weather

In a Linux terminal:

```bash
picocom -b 115200 /dev/ttyACM0
```

Press the black button (RESET) to see the startup again. To quit picocom: **Ctrl+A** then **Ctrl+X**.

The blue button (B1) requests an immediate update. The LEDs show the state:

| LED | Meaning |
|---|---|
| Green | weather received |
| Blue | request in progress |
| Red | error or network lost |

## Troubleshooting

| Symptom | What to check |
|---|---|
| HCLK in red in CubeMX | *System Clock Mux* on PLLCLK ([step 3](#3-configure-the-clock)) |
| APB1 in red in CubeMX | *APB1 Prescaler* on /2 |
| Nothing in the terminal | Port (`ls /dev/ttyACM*`), 115200 baud, your user is in the `dialout` group |
| Stuck on "Waiting for the cable…" | Are the RJ45 connector LEDs on? Is the cable connected to a router with DHCP? Is `MX_LWIP_Process()` called in the loop? |
| "Name not found (DNS)" | The router's Internet access |
| "Request timed out" or "Connection lost or refused" | A firewall blocking port 80. The program retries by itself every 30 s |
| "Unexpected HTTP response" | Service unavailable or too many requests: wait a while |
| Garbled ° symbol | Set the terminal to UTF-8 |
| Two boards on the same network | Give them different MAC addresses in *ETH → Parameter Settings* |

The request uses unencrypted HTTP. That is fine for public weather data, but never send a password this way: you would need to add TLS (mbedTLS).
