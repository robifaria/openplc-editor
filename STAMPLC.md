# M5Stack StamPLC support for OpenPLC Editor

This fork of [OpenPLC Editor](https://github.com/Autonomy-Logic/openplc-editor) adds the
**M5Stack StamPLC** (ESP32-S3 / StampS3A) as a target board, so IEC 61131-3 programs
(Ladder, ST, FBD…) can be compiled and uploaded to it directly from the editor.

> Unofficial work. Not affiliated with Autonomy Logic or M5Stack.

## What works

| Feature | Status |
|---|---|
| 8 opto-isolated digital inputs | ✅ tested |
| 4 relay outputs | ✅ tested |
| Buttons A / B / C | ✅ tested |
| RGB LED (on/off per color, no PWM) | ✅ tested |
| Compile and upload from the editor over USB (no button needed) | ✅ tested |
| 8 MB flash (`default_8MB` partition scheme) | ✅ tested |
| Debugger over USB (Modbus RTU) | ✅ connects |
| Modbus TCP server over Wi-Fi (read and write) | ✅ tested |
| Board sensors: temperature, supply voltage, IO socket current | ✅ tested |
| Display, RS485, CAN, RTC | ❌ not implemented yet |

Inputs and relays were checked with a multimeter on the relay contacts.

## I/O mapping

Nothing is on a plain GPIO pin: the I/O is behind two I2C expanders on the internal bus
(SDA = G13, SCL = G15, shared reset on G3, kept high).

**AW9523B (`0x59`): inputs and relays**

| StamPLC | Expander pin | IEC address |
|---|---|---|
| Input 1–4 | P0_4 – P0_7 | `%IX0.0` – `%IX0.3` |
| Input 5–8 | P1_4 – P1_7 | `%IX0.4` – `%IX0.7` |
| Relay 1–4 | P0_0 – P0_3 | `%QX0.0` – `%QX0.3` |

**PI4IOE5V6408 (`0x43`): buttons and RGB LED**

| StamPLC | Expander pin | IEC address | Notes |
|---|---|---|---|
| Button A | P2 | `%IX1.0` | 1 = pressed (active low, internal pull-up enabled) |
| Button B | P1 | `%IX1.1` | |
| Button C | P0 | `%IX1.2` | |
| LED red | P6 | `%QX0.4` | 1 = on (active low, inverted by the HAL) |
| LED green | P5 | `%QX0.5` | |
| LED blue | P4 | `%QX0.6` | |

The RGB LED power switch (GPIO38) is turned on at start-up. P7 (LCD backlight) is not touched.

**Board sensors: analog inputs, read every 500 ms**

| Sensor | IEC address | Unit | Notes |
|---|---|---|---|
| LM75B (`0x48`) | `%IW0` | 0.1 °C (`INT`) | Board temperature, not ambient |
| INA226 (`0x40`) bus voltage | `%IW1` | mV (`UINT`) | Supply voltage (SYS_VIN) |
| INA226 (`0x40`) shunt | `%IW2` | mA (`INT`) | Output current of the IO socket, the same value as `getIoSocketOutputCurrent()` in M5Stack's library. 0 with nothing connected. Not the board's own consumption |

The current uses a 10 mΩ shunt (0.25 mA per step) and is truncated to whole mA. When the board runs from USB only, the supply voltage reads about 4.5 V.

The buttons have a 100 nF filter capacitor on the board. For counters or toggle logic,
add a short `TON` (30–50 ms) in the program as debounce.

## Getting started

1. Clone this fork and run the editor from source (see the main [README](README.md)
   for the prerequisites):

   ```sh
   git clone https://github.com/robifaria/openplc-editor.git
   cd openplc-editor
   npm install
   npm run dev
   ```

2. Create a project and select **M5Stack StamPLC** in **Device → Configuration**.

3. In the same screen, add the **Pin Mapping** rows, **in this order**, so the editor
   assigns the addresses below. They are required: without them the compiler reports
   that nothing produces `%IX` / `%QX`.

   | Pin | Type | Address |
   |---|---|---|
   | 0 … 7 | Digital Input | `%IX0.0` … `%IX0.7` |
   | 20 … 22 | Digital Input | `%IX1.0` … `%IX1.2` |
   | 10 … 13 | Digital Output | `%QX0.0` … `%QX0.3` |
   | 14 … 16 | Digital Output | `%QX0.4` … `%QX0.6` |
   | 30 … 32 | Analog Input | `%IW0` … `%IW2` |

   The pin numbers are only labels (the HAL uses the channel index). Pin numbers must be
   unique across inputs and outputs.

4. Use those addresses in your program variables, then compile and upload over USB.

## Modbus TCP over Wi-Fi

The StamPLC has no Ethernet of its own and the ESP32-S3 only supports **2.4 GHz** Wi-Fi.

1. In the project, **+ → Server**, protocol **Modbus/TCP**. Enable it and set
   **Transport** to **Modbus RTU and TCP** (keeps Modbus over USB as a fallback). Port 502.

2. The editor has no network form for `hals.json` boards, so add the Wi-Fi settings to the
   project's `devices/configuration.json` by hand, **with the editor closed**. They go in
   both `vendorScreenData` and `vendorScreenDataByBoard["M5Stack StamPLC"]`:

   ```json
   "network": {
     "enabled": true,
     "interface": "Wi-Fi",
     "wifi_ssid": "YOUR_2_4_GHZ_SSID",
     "wifi_password": "YOUR_PASSWORD",
     "enable_dhcp": true
   }
   ```

   The password ends up in the firmware and in `configuration.json`: keep that file out of
   any public repository.

3. Compile and upload. The board gets an IP by DHCP (a DHCP reservation in the router is
   recommended).

**Modbus addresses** (slave ID 1, port 502):

| Modbus | Address | Signal |
|---|---|---|
| Discrete inputs (FC 02) | 0 – 7 | Inputs 1–8 |
| Discrete inputs (FC 02) | 8 – 10 | Buttons A, B, C |
| Coils (FC 01 / 05) | 0 – 3 | Relays 1–4 |
| Coils (FC 01 / 05) | 4 – 6 | LED red, green, blue |
| Input registers (FC 04) | 0 – 2 | Temperature, supply voltage, IO socket current |

A coil written over Modbus is overwritten on every scan if the program also drives that
output. Leave the outputs you want to control from the network out of the program.

Wi-Fi power saving stays on, so replies can take a few hundred milliseconds; use a client
timeout of at least 1 s.

## Implementation

| File | Purpose |
|---|---|
| `src/backend/shared/firmware/hals.json` | Board entry `M5Stack StamPLC` (core `esp32:esp32`, FQBN options `CDCOnBoot=cdc`, `USBMode=hwcdc`, `FlashSize=8M`, `PartitionScheme=default_8MB`) |
| `resources/sources/hal/stamplc.cpp` | Hardware layer over I2C: AW9523B (inputs, relays), PI4IOE5V6408 (buttons, RGB LED), LM75B and INA226 (sensors) |
| `src/backend/shared/hardware/board-info-resolver.ts` | Passes `defaultSerial`, `platformOptions` and `networkInterfaces` from `hals.json` boards to the build |
| `src/backend/editor/hardware/hardware-module.ts`, `types.ts` | Forward the same fields to the editor screens (board list) |
| `src/middleware/shared/utils/modbus-server-profile/resolve.ts` | A board that declares `networkInterfaces` gets Modbus TCP even without a VPP network screen |
| `src/backend/editor/compiler/compiler-module.ts` | Fix: FQBN options joined with `,` instead of `:` (reported upstream as [#1378](https://github.com/Autonomy-Logic/openplc-editor/issues/1378)) |

## Tested with

- OpenPLC Editor 4.4.2 (run from source)
- Arduino core `esp32:esp32` 3.3.10
- Fedora Linux 45 (x64)

## License

GPL-3.0, same as OpenPLC Editor.
