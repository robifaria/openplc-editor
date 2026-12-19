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
| Compile and upload from the editor over USB (no button needed) | ✅ tested |
| 8 MB flash (`default_8MB` partition scheme) | ✅ tested |
| Debugger over USB (Modbus RTU) | ✅ connects |
| Display, RGB LED, buttons (PI4IOE5V6408), RS485, CAN, temperature/power sensors, RTC | ❌ not implemented yet |

Tested with all 8 inputs and 4 relays, checked with a multimeter on the relay contacts.

## I/O mapping

The inputs and relays are not on GPIO pins: they are behind an **AW9523B I2C I/O expander**
(address `0x59`, SDA = G13, SCL = G15, shared reset on G3).

| StamPLC | Expander pin | IEC address |
|---|---|---|
| Input 1–4 | P0_4 – P0_7 | `%IX0.0` – `%IX0.3` |
| Input 5–8 | P1_4 – P1_7 | `%IX0.4` – `%IX0.7` |
| Relay 1–4 | P0_0 – P0_3 | `%QX0.0` – `%QX0.3` |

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

3. In the same screen, add the **Pin Mapping** rows. They are required: without them the
   compiler reports that nothing produces `%IX` / `%QX`.

   | Pin | Type | Address |
   |---|---|---|
   | 0 … 7 | Digital Input | `%IX0.0` … `%IX0.7` |
   | 10 … 13 | Digital Output | `%QX0.0` … `%QX0.3` |

   The pin numbers are only labels (the HAL uses the channel index). Inputs and outputs
   cannot share a pin number, hence 10–13 for the relays.

4. Use those addresses in your program variables, then compile and upload over USB.

## Implementation

| File | Purpose |
|---|---|
| `src/backend/shared/firmware/hals.json` | Board entry `M5Stack StamPLC` (core `esp32:esp32`, FQBN options `CDCOnBoot=cdc`, `USBMode=hwcdc`, `FlashSize=8M`, `PartitionScheme=default_8MB`) |
| `resources/sources/hal/stamplc.cpp` | Hardware layer: AW9523B setup over I2C, inputs read from ports P0/P1, relays written to port P0 |
| `src/backend/shared/hardware/board-info-resolver.ts` | Passes `defaultSerial` and `platformOptions` from `hals.json` boards to the build |
| `src/backend/editor/compiler/compiler-module.ts` | Fix: FQBN options joined with `,` instead of `:` (reported upstream as [#1378](https://github.com/Autonomy-Logic/openplc-editor/issues/1378)) |

## Tested with

- OpenPLC Editor 4.4.2 (run from source)
- Arduino core `esp32:esp32` 3.3.10
- Fedora Linux 45 (x64)

## License

GPL-3.0, same as OpenPLC Editor.
