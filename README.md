# ST-Link V2 Clone → USB-Serial Adapter

Turns a cheap aluminium "gold stick" ST-Link V2 clone into a USB CDC serial
adapter, with **no soldering**.

```
  Connector pin 1 (RST)  = PB6  -> USART1_TX  (hardware UART TX)
  Connector pin 5 (SWIM) = PB8  -> TIM4_CH3   (software UART RX, input capture)
  Connector pin 3/4      = GND  -> common ground
```

Host sees a `/dev/ttyACM0` (Linux) / `COMx` (Windows) CDC-ACM device.
Baud rate is taken from the host (`stty`, `minicom`, `screen`, …), up to
115200 8N1.

---

## 1. Hardware

### Target MCU

The project builds for **STM32F103C8** (64 KB flash / 20 KB RAM). This is the
safe common denominator: clones ship with either an STM32F103C8, an
STM32F101CB, or a rebadged CKS32F103. Firmware built for 64 KB runs on all of
them, and the F103 headers give us the USB device peripheral.

> Clone dies marked `STM32F101CB` are in practice rebadged F103 parts with a
> working USB peripheral. That is what the stock ST-Link firmware relies on,
> so if your dongle enumerated as an ST-Link, USB works.

### Pinout of the 10-pin connector

Verified against the reverse-engineered clone schematics (see *References*).

| Pin | Silkscreen | MCU pin | GPIO       | Used here as           |
|-----|------------|---------|------------|------------------------|
| 1   | RST        | 42      | **PB6**    | **UART TX** (out)      |
| 2   | SWCLK      | 15 / 26 | PA5 / PB13 | unused                 |
| 3   | GND        | —       | —          | ground                 |
| 4   | GND        | —       | —          | ground                 |
| 5   | SWIM       | 45      | **PB8**    | **UART RX** (in)       |
| 6   | SWDIO      | 27      | **PB14**   | **DFU recovery** (in)  |
| 7   | 3.3V       | —       | —          | 3.3 V out              |
| 8   | 3.3V       | —       | —          | 3.3 V out              |
| 9   | 5.0V       | —       | —          | 5 V out (from USB)     |
| 10  | 5.0V       | —       | —          | 5 V out (from USB)     |

> **Case labels are sometimes wrong.** On some MX-LINK units the SWDIO/SWCLK
> engravings are swapped. RST and SWIM — the two pins we use — are consistent
> across the aluminium variants. If your unit misbehaves, verify continuity
> from the connector to the MCU pins before assuming a firmware bug.

### Wiring to your target

```
   ST-Link clone                Target board (3.3 V logic)
   -------------                --------------------------
   pin 1  RST   -------------->  RX
   pin 5  SWIM  <--------------  TX
   pin 3  GND   <------------->  GND
   pin 7  3.3V  -------------->  VCC   (optional, if you power the target)
```

Signals are 3.3 V CMOS and 5 V tolerant, so you can read a 5 V device's TX
directly. Do **not** feed more than 5 V into any pin.

### The SWIM pull-up

Connector pin 5 has a **680 Ω pull-up (R10)** to 3.3 V on most clones. UART
idles high, so this is harmless — but it does load the line. If your target's
TX driver is weak or open-drain, the rise time may suffer at 115200. Removing
R10 fixes that, but is not required for normal push-pull CMOS TX outputs.

---

## 2. Why software RX

The natural choice would be `USART1_RX` on PB7 — but on these clones PB7 is
**not** routed to the connector. It sits behind resistor **R8**, which is
unpopulated. Reaching it needs a solder bridge, which this project avoids.

Connector pin 5 (SWIM) is **PB8**, which has no UART peripheral, only
`TIM4_CH3`. So RX is decoded in software.

This is *not* a bit-banged polling loop. `TIM4_CH3` captures the timestamp of
every edge on PB8 **in hardware**; the ISR only reads a counter and works out
how many bit-times elapsed. At 72 MHz with prescaler 1, one bit at 115200 baud
is 625 timer ticks, so sampling jitter is a fraction of a percent. Idle line
costs zero CPU.

Practical limits:

* Reliable to **115200 8N1** — the design point.
* All standard lower rates work (300 … 57600).
* Above 115200 the per-edge ISR gets tight; not supported.

---

## 3. Status LED

The dongle's built-in LED (PA9) reports link state by blink pattern. This
only works because USART1 is remapped to PB6/PB7, which frees PA9 as an
ordinary GPIO — see `Core/Src/status_led.c`.

| State   | Pattern                               | Meaning                                      |
|---------|----------------------------------------|-----------------------------------------------|
| Idle    | slow heartbeat (60 ms flash / 1.5 s)  | USB not yet configured by the host           |
| Ready   | steady on                             | host has enumerated the device, link usable  |
| Traffic | flickers over steady-on               | bytes moving on the serial link              |
| Error   | fast blink (200 ms period)            | fatal start-up error (`Error_Handler_Loop`)  |

The LED is a single GPIO — colour, if any, is fixed by the board's wiring
and not selectable in software.

---

## 4. Build

### Vendor code is not included

This repo contains only the application sources. The HAL and the USB device
middleware are ST's, and are not vendored here — they come from the
**STM32Cube_FW_F1** package.

**Already present on this machine**, and verified against the code:

```
C:/Users/clega/STM32Cube/Repository/STM32Cube_FW_F1_V1.8.7
```

That is the default in `CMakeLists.txt` and in `.vscode/settings.json`, so
nothing needs changing. On another machine, install it from **STM32CubeMX**
(`Help → Manage embedded software packages → STM32F1`) or clone
[STM32CubeF1](https://github.com/STMicroelectronics/STM32CubeF1), then pass
`-DCUBE_FW_PATH=<path>`.

### Prerequisites

| Component                                       | Status                                       |
|--------------------------------------------------|-----------------------------------------------|
| STM32Cube_FW_F1 V1.8.7                          | ✅ installed, all required files verified    |
| CMake (bundle 4.3.1+st.1)                       | ✅ installed                                  |
| Ninja (bundle 1.13.2+st.1)                      | ✅ installed                                  |
| STM32_Programmer_CLI 2.23.0                     | ✅ installed                                  |
| arm-none-eabi-gdb 14.3.1+st.2                   | ✅ installed                                  |
| ARM compiler `gnu-tools-for-stm32` 14.3.1+st.2  | ✅ installed                                  |

On a fresh machine the ARM compiler is the one thing not installed by
default. Add it from VS Code → **STM32Cube** view → **Bundles Manager** →
**GNU Tools for STM32 toolchain (GCC)** (~326 MB).

Nothing is on `PATH` — the extension keeps these under
`%LOCALAPPDATA%\stm32cube\bundles`. `build.sh` locates them there directly,
so no PATH setup is needed.

You will also need a **second** ST-Link / SWD programmer to flash this one.

### Easiest: `build.sh`

Finds the extension's bundled CMake, Ninja and compiler on its own — nothing
needs to be on `PATH`:

```sh
cd stlink-serial
./build.sh              # configure + build
./build.sh clean        # wipe build/ first
```

If the compiler bundle is missing it says so and stops, rather than failing
with a confusing CMake error.

Output in `build/`: `boot.bin` (bootloader), `app.bin` (application) and `combined.bin` (both, for the initial SWD flash).

### Using VS Code (STM32 extension)

The ST VS Code extension drives **CMake**, so `CMakeLists.txt` is the build
that matters — the `.cproject`-style Eclipse flow does not apply here.
`.vscode/settings.json` is already configured with the verified Cube path.

1. Open this `stlink-serial` folder in VS Code.
2. `Ctrl+Shift+P` → **CMake: Configure**, then **CMake: Build**.

### Using CMake directly

```sh
cmake -B build -G Ninja
cmake --build build
```

`CUBE_FW_PATH` defaults to the installed package; override it with
`-DCUBE_FW_PATH=<path>` if yours is elsewhere.

### Using make

A plain `Makefile` is kept for CLI builds without the bundles:

```sh
make CUBE_PATH="$HOME/STM32Cube/Repository/STM32Cube_FW_F1_V1.8.7"
```

### Build status — compiles clean

Built with **gnu-tools-for-stm32 14.3.1+st.2** against Cube F1 V1.8.7:

| Image          |     Size | Region | Used |
|----------------|---------:|-------:|-----:|
| `boot.bin`     | 14,400 B |  16 KB | 87.9 % |
| `app.bin`      | 16,336 B |  48 KB | 33.2 % |
| `combined.bin` | 32,720 B |  64 KB |   50 % |

RAM: bootloader 23.9 %, application 32.1 % of 20 KB.

The bootloader is the tight one at 87.9 %. Two things keep it inside 16 KB
and should not be undone casually:

* It is compiled `-Os` while the application is `-O3`.
* It avoids `snprintf` and `malloc`. Either one drags newlib's stdio and
  heap machinery in and costs roughly 2.4 KB — enough on its own to
  overflow the region.

The linker script enforces the limit with an `ASSERT`, so an overflow is a
build failure rather than a device that silently fails to boot.

---

## 5. DFU bootloader — updates without opening the case

The dongle ships with a **USB DFU bootloader** in the first 16 KB. You open
the case and use SWD **once**; every firmware update after that happens over
the same USB cable that carries the serial traffic.

```
0x08000000  +----------------------+
            | DFU bootloader 16 KB |   flashed once, over SWD
0x08004000  +----------------------+
            | Application    48 KB |   updated over USB, forever after
0x08010000  +----------------------+
```

### Entering DFU mode

Three ways in, so a bad flash is never fatal:

| Trigger                                                 | When to use |
|----------------------------------------------------------|-------------|
| `python tools/dfu-trigger.py`                           | Normal updates. Sends an in-band escape sequence at the port's current baud, then resets into the bootloader. Default because some CDC drivers (Windows' usbser.sys included) can swallow or coalesce a baud-rate-only change. |
| `python tools/dfu-trigger.py --touch`                   | Classic 1200-baud Arduino-style touch instead, for hosts where that convention is expected. |
| **Jumper pin 6 (SWDIO) → pin 3 or 4 (GND)** at plug-in  | **Recovery.** Works even if the application is bricked and cannot answer the host. |

Hold the jumper on while plugging the dongle in; it can be removed once the
device enumerates as DFU. The bootloader samples the pin once, early in
start-up.

> Pin 6 is used rather than pin 5 (SWIM) because pin 5 is the adapter's RX
> line. A target holding its TX low at power-up would otherwise force the
> dongle into DFU mode every time it was plugged in.
>
> On units where the SWDIO/SWCLK silkscreen is swapped, pin 6 is PB13 rather
> than PB14. The bootloader samples both, so the jumper works either way.

The bootloader also stays in DFU on its own if the application area is blank
or its stack pointer is invalid, so an interrupted download cannot strand the
device.

### Updating

```sh
# 1. put it in DFU mode
python tools/dfu-trigger.py

# 2. flash the new application
dfu-util -a 0 -s 0x08004000:leave -D build/app.bin
```

Or with the ST tool, which is already installed:

```sh
STM32_Programmer_CLI -c port=USB1 -w build/app.bin 0x08004000 -v -rst
```

`:leave` (or `-rst`) makes the bootloader jump straight into the new
firmware, so the dongle comes back as a serial port by itself.

### What the bootloader will not let you do

The DFU interface advertises its own 16 KB as read-only (`a` pages) and the
application region as writable (`g` pages). Writes and erases outside the
application region are refused in `Flash_If_Write` / `Flash_If_Erase`
regardless of what the host asks for — **a bad application image can never
destroy the bootloader**, so USB recovery always remains available.

On a 128 KB clone the bootloader reads the factory flash-size register and
advertises the full 112 KB of application space. Note the consequence: an
image built for a 128 KB part will not fit a 64 KB one. The default linker
script targets the safe 48 KB, so stock builds run on any dongle.

### Windows driver note

In DFU mode the device enumerates as `0483:DF11`. `STM32_Programmer_CLI`
works with it directly. `dfu-util` needs the WinUSB driver bound to that
VID:PID once, using [Zadig](https://zadig.akeo.ie/) — this is a one-time
step, and it does not affect the CDC serial port, which keeps its normal
driver.

## 6. Flashing

> **Warning — this is irreversible.** Unlocking read-protection triggers a
> mass erase. The proprietary ST-Link firmware on the device will be
> permanently destroyed. The dongle will no longer work as a debugger. You
> cannot re-download the stock firmware from ST; recovery requires a dump
> taken from an identical unit beforehand. Make sure you are flashing the
> dongle you intend to sacrifice, not your working programmer.

### 6.1 Open the case

Slide the aluminium shell off. The PCB has four test pads for SWD — usually
labelled, otherwise: **SWDIO = MCU pin 34**, **SWCLK = MCU pin 37**, plus
GND and 3.3 V.

### 6.2 Wire the second programmer

```
   Programmer          Target dongle (PCB pads)
   ----------          ------------------------
   SWDIO   <-------->  SWDIO  (pin 34)
   SWCLK   -------->   SWCLK  (pin 37)
   GND     <-------->  GND
   3.3V    -------->   3.3V
```

Keep the target dongle **unplugged from USB** while powering it from the
programmer's 3.3 V. Do not power it from both at once.

### 6.3 Unlock (mass-erases stock firmware)

**STM32_Programmer_CLI** is already installed on this machine, at
`%LOCALAPPDATA%\stm32cube\bundles\programmer\2.23.0\bin`:

```sh
STM32_Programmer_CLI -c port=SWD mode=UR -rdu
```

`-rdu` drops read-protection from Level 1 to Level 0, which triggers the
mass erase.

Or with OpenOCD, if you prefer:

```sh
openocd -f interface/stlink-v2.cfg -f target/stm32f1x.cfg \
        -c "init" -c "halt" -c "stm32f1x unlock 0" -c "shutdown"
```

Expect `device id 0x20036410` and a `stm32x unlocked` message.

**Now power-cycle the target** — disconnect the 3.3 V wire and reconnect it.
The new option bytes only take effect after a genuine power cycle; a warm
reset is not enough.

### 6.4 Flash the combined image

Write **`combined.bin`** — bootloader plus application in one shot. This is
the only time SWD is needed; updates after this go over USB (section 5).

```sh
STM32_Programmer_CLI -c port=SWD mode=UR \
                     -w build/combined.bin 0x08000000 -v -rst
```

Or with OpenOCD:

```sh
openocd -f interface/stlink-v2.cfg -f target/stm32f1x.cfg \
        -c "program build/combined.bin 0x08000000 verify reset exit"
```

> Flash `combined.bin`, not `app.bin`. The application is linked to run from
> 0x08004000, so writing it to 0x08000000 produces a device that does not
> start.

### 6.5 Test

Unplug from the programmer, plug into USB. On Linux:

```sh
dmesg | tail            # expect: cdc_acm ... ttyACM0: USB ACM device
screen /dev/ttyACM0 115200
```

Loopback check: jumper connector **pin 1 (RST)** to **pin 5 (SWIM)**.
Everything you type must echo back exactly once.

---

## 7. Troubleshooting

| Symptom                             | Cause / fix |
|---------------------------------------|-------------|
| No USB enumeration                  | Flash didn't take, or wrong address. Re-run 6.4 and confirm `verify` passes. |
| Enumerates, no data at all          | Check GND is connected between dongle and target. |
| Garbage on RX only                  | Baud mismatch, or target TX too weak against the 680 Ω pull-up (R10). Try a lower baud. |
| Garbage on TX only                  | Target's RX threshold. Confirm target is 3.3 V-logic compatible. |
| Occasional dropped bytes at 115200  | Host flow control. This is a 3-wire link with no RTS/CTS — use XON/XOFF or slow down. |
| Works at 9600, fails at 115200      | Almost always the R10 pull-up loading a slow TX driver. Remove R10. |

---

## 8. References

* [Black Magic Debug — stlink platform README](https://github.com/blackmagic-debug/blackmagic/blob/main/src/platforms/stlink/README.md) — clone pinmaps, `SWIM_NRST_AS_UART`
* [Hackaday.io — ST-Link clone repurposing](https://hackaday.io/project/162597-st-link-clone-repurposing) — full connector→GPIO table, R8 / R10
* [hobbiton.be — Repurpose an ST-Link clone](https://www.hobbiton.be/blog/repurpose-stlink/) — aluminium variant teardown
* [CuVoodoo JTAG wiki](https://wiki.cuvoodoo.info/doku.php?id=jtag) — reverse-engineered schematics (`alu.pdf`, `baite.pdf`)
