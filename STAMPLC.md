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
| Fixed IP over Wi-Fi (DHCP off) | ✅ tested |
| Board sensors: temperature, supply voltage, IO socket current | ✅ tested |
| Wi-Fi signal strength (dBm) as an analog input | ✅ tested |
| RTC: read the time, set it over Modbus or automatically by NTP (Wi-Fi or Ethernet), backup battery low flag | ✅ tested |
| Status display (time, Wi-Fi, IP, inputs, relays, sensors) | ✅ tested |
| Display on/off from the program or Modbus | ✅ tested |
| Modbus RTU server over RS485 (PWR-485), together with Modbus TCP | ✅ tested |
| Modbus TCP over Ethernet with a W5500 module on the StamPLC-Bus | ✅ tested |
| Automatic choice at start-up: Ethernet if the W5500 has a cable, otherwise Wi-Fi | ✅ tested |
| DS18B20 temperature probe (1-Wire) on PORT.C, powered at 3.3 V by a regulator (no GPIO drives it by default) | ✅ tested |
| RUN / STOP from the editor (Start/Stop PLC) or over Modbus, shown on the display | ✅ tested |
| Secure program upload over the network (OTA), Wi-Fi or Ethernet, only in STOP | ✅ tested |
| Status page in the browser over Wi-Fi, with RUN/STOP, clock setting, program upload and Wi-Fi network setup protected by password | ✅ tested |
| Ethernet (Ethernet-only projects and the automatic mode): W5500 through the ESP32 core's own driver; full status page, upload, NTP and fast display as over Wi-Fi | ✅ tested |
| Unit ToF distance sensor (VL53L0X) on PORT.A, detected automatically, hot-pluggable | ✅ tested |
| Display bottom line selectable from the program or Modbus (`%QW2`) | ✅ tested |
| Unit ENV-III (temperature, humidity, pressure) on PORT.A, detected automatically, hot-pluggable, together with the Unit ToF | ✅ tested |
| Modbus TCP master (Remote Devices): reads and writes a slave, over Wi-Fi or Ethernet | ✅ tested |
| Modbus RTU master over RS485 (Remote Devices) | ✅ tested |
| Ready-made builds: Linux AppImage and Windows installer on the [Releases](https://github.com/robifaria/openplc-editor/releases) page | ✅ tested |
| CAN, microSD | ❌ not implemented yet |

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
| Display off | P7 | `%QX0.7` | 1 = display off. 0, or no pin mapping row, = on |

The RGB LED power switch (GPIO38) is turned on at start-up. P7 is the LCD backlight, on at start-up and switched off by `%QX0.7` (see [Status display](#status-display)).

**Board sensors: analog inputs, read every 500 ms**

| Sensor | IEC address | Unit | Notes |
|---|---|---|---|
| LM75B (`0x48`) | `%IW0` | 0.1 °C (`INT`) | Board temperature, not ambient |
| INA226 (`0x40`) bus voltage | `%IW1` | mV (`UINT`) | Supply voltage (SYS_VIN) |
| INA226 (`0x40`) shunt | `%IW2` | mA (`INT`) | Output current of the IO socket, the same value as `getIoSocketOutputCurrent()` in M5Stack's library. 0 with nothing connected. Not the board's own consumption |

The current uses a 10 mΩ shunt (0.25 mA per step) and is truncated to whole mA. When the board runs from USB only, the supply voltage reads about 4.5 V.

**Wi-Fi signal: analog input, read every 500 ms**

| Signal | IEC address | Unit | Notes |
|---|---|---|---|
| Signal strength (RSSI) | `%IW5` | dBm (`INT`) | Negative, e.g. −58. 0 when Wi-Fi is not connected |

As a rough guide: −55 dBm or better is excellent, down to −67 good, down to −75 fair, and
below −85 the link becomes unreliable.

**DS18B20 probe on PORT.C (optional): read every second**

| Signal | IEC address | Unit | Notes |
|---|---|---|---|
| Probe OK | `%IX1.6` | | 1 = the probe answers |
| Temperature | `%IW6` | 0.1 °C (`INT`) | 184 = 18.4 °C. Keeps the last good reading while the probe does not answer |

The probe is searched for and read by a task of its own on core 0, so it never lengthens
the PLC scan, with the probe connected or not. See
[DS18B20 temperature probe](#ds18b20-temperature-probe).

**Unit ToF on PORT.A (optional, detected automatically): about 30 measurements per second**

| Signal | IEC address | Unit | Notes |
|---|---|---|---|
| ToF OK | `%IX1.7` | | 1 = sensor connected and the measurement is valid |
| Distance | `%IW7` | mm (`INT`) | −1 (65535 over Modbus) with no target, out of range or no sensor |

See [Unit ToF distance sensor](#unit-tof-distance-sensor).

**Unit ENV-III on PORT.A (optional, detected automatically): read every second**

| Signal | IEC address | Unit | Notes |
|---|---|---|---|
| ENV-III OK | `%IX2.0` | | 1 = both chips answer with valid readings |
| Temperature | `%IW8` | 0.1 °C (`INT`) | 215 = 21.5 °C |
| Humidity | `%IW9` | 0.1 % (`UINT`) | 452 = 45.2 % |
| Pressure | `%IW10` | 0.1 hPa (`UINT`) | 10132 = 1013.2 hPa. Absolute pressure, not reduced to sea level |

The last good reading is kept while the sensor does not answer: check `%IX2.0`. See
[Unit ENV-III environment sensor](#unit-env-iii-environment-sensor).

**RTC RX8130CE (`0x32`): read every 500 ms**

| Signal | IEC address | Notes |
|---|---|---|
| RTC valid | `%IX1.3` | 1 = the RTC has a valid time. 0 if it was never set or lost the time |
| Time | `%IW3` | `HHMM` as a number (`UINT`): 1205 = 12:05 |
| Weekday | `%IW4` | 1 = Monday … 7 = Sunday |
| Backup battery low | `%IX1.4` | 1 = backup cell below about 2.4 V (see below) |
| NTP synced | `%IX1.5` | 1 = the time came from NTP within the last 3 hours (see [Setting the RTC](#setting-the-rtc)) |
| Set time, high word | `%QW0` | See [Setting the RTC](#setting-the-rtc) |
| Set time, low word | `%QW1` | |

When RTC valid is 0, ignore `%IW3` and `%IW4`. The RTC keeps running from its backup
battery when the board is unplugged.

The backup is a rechargeable cell fed through 1 kΩ. At start-up the HAL sets INIEN and CHGEN
in the RTC (register 1Fh), as M5Stack's M5Unified library does for this board, so the cell
is charged while the board is powered. If the cell ever runs flat and the RTC loses these
settings, the next start-up turns charging back on.
`%IX1.4` comes from the RTC's VBLF flag: it is only checked while the board is powered, and
the HAL clears it at every start-up so the RTC tests the cell again.

The buttons have a 100 nF filter capacitor on the board. For counters or toggle logic,
add a short `TON` (30–50 ms) in the program as debounce.

## Getting started

1. **The quick way:** download a ready-made build from the
   [Releases](https://github.com/robifaria/openplc-editor/releases) page, an AppImage for
   Linux or an installer for Windows (see [Windows](#windows)). Or clone this fork and run
   the editor from source (see the main [README](README.md) for the prerequisites):

   ```sh
   git clone https://github.com/robifaria/openplc-editor.git
   cd openplc-editor
   npm install
   npm run dev
   ```

   On its first start the editor installs, in the background, the Arduino core of the
   StamPLC (`esp32:esp32` 3.3.10, a few hundred MB) and the Arduino libraries it needs,
   with M5GFX pinned to 0.3.1, so it must be online that time. The console shows
   *Installing Arduino components…* and, a few minutes later, *Arduino components
   installed.*; a build started meanwhile waits for it. An `esp32:esp32` core that is
   already installed is kept as it is. Libraries of the same name in the Arduino IDE
   folder (`Documents/Arduino/libraries`, `~/Arduino/libraries` on Linux) do not replace
   the pinned ones: the editor installs its own copy and builds with it.

2. Create a project and select **M5Stack StamPLC** in **Device → Configuration**.

3. In the same screen, add the **Pin Mapping** rows, **in this order**, so the editor
   assigns the addresses below. They are required: without them the compiler reports
   that nothing produces `%IX` / `%QX`.

   | Pin | Type | Address | Suggested alias | Data type (variable) |
   |---|---|---|---|---|
   | 0 … 7 | Digital Input | `%IX0.0` … `%IX0.7` | `IN1` … `IN8` | `BOOL` |
   | 20 … 25 | Digital Input | `%IX1.0` … `%IX1.5` | `BTN_A`, `BTN_B`, `BTN_C`, `RTC_OK`, `RTC_PILA_BAJA`, `NTP_OK` | `BOOL` |
   | 26 | Digital Input | `%IX1.6` (only with the DS18B20 probe) | `DS_OK` | `BOOL` |
   | 27 | Digital Input | `%IX1.7` (only with the Unit ToF) | `TOF_OK` | `BOOL` |
   | 28 | Digital Input | `%IX2.0` (only with the Unit ENV-III) | `ENV_OK` | `BOOL` |
   | 10 … 13 | Digital Output | `%QX0.0` … `%QX0.3` | `RELE1` … `RELE4` | `BOOL` |
   | 14 … 17 | Digital Output | `%QX0.4` … `%QX0.7` | `LED_ROJO`, `LED_VERDE`, `LED_AZUL`, `PANTALLA_OFF` | `BOOL` |
   | 30 … 35 | Analog Input | `%IW0` … `%IW5` | `TEMP_PLACA`, `VIN_MV`, `CORRIENTE_MA`, `HORA_HHMM`, `DIA_SEMANA`, `WIFI_RSSI` | `INT`, `UINT`, `INT`, `UINT`, `UINT`, `INT` |
   | 36 | Analog Input | `%IW6` (only with the DS18B20 probe) | `DS_TEMP` | `INT` |
   | 37 | Analog Input | `%IW7` (only with the Unit ToF) | `TOF_MM` | `INT` |
   | 38, 39, 43 | Analog Input | `%IW8`, `%IW9`, `%IW10` (only with the Unit ENV-III) | `ENV_TEMP`, `ENV_HUM`, `ENV_PRES` | `INT`, `UINT`, `UINT` |
   | 40 … 41 | Analog Output | `%QW0` … `%QW1` | `RTC_SET_H`, `RTC_SET_L` | `UINT` |
   | 42 | Analog Output | `%QW2`: display page (optional, see [Status display](#status-display)) | `PANTALLA_PAGINA` | `UINT` |

   `INT` values can be negative (temperatures, current, Wi-Fi signal, ToF −1 with no target);
   declare them as `INT`, or a negative value reads as a large positive number (−1 → 65535).

   Pin numbers must be unique across inputs and outputs. The rows of the optional sensors
   (DS18B20, Unit ToF, Unit ENV-III) are **identified by their pin number**: 26 and 36 are
   always the DS18B20, 27 and 37 the ToF, and 28, 38, 39 and 43 the ENV-III. Leave out the
   ones you do not use: the editor closes the gap, so the rows below move up, and each value
   follows its own row. **The address of a value is the one the editor shows in its row**; the
   ones in this document are those with all the rows. After adding or removing rows, check the
   addresses in your program and in your Modbus clients.

   **Recommended: keep all the rows**, even for sensors that are not connected: their "OK"
   input reads 0 and nothing else happens, and the addresses never move. The only reason to
   remove rows is to free G5 for something else: without the DS18B20 rows (26 and 36) the
   probe code is left out and that pin is not touched (see
   [DS18B20 temperature probe](#ds18b20-temperature-probe)).

   **To fill the table in one go**, close the project in the editor and run:

   ```bash
   python3 tools/stamplc/set_pins.py ~/path/to/project
   ```

   It writes all the rows above, in this order and with the aliases of the table (keeping
   any alias the project already has, matched by pin number), leaves the rows of other boards
   alone, asks before writing and then runs `list_io.py`. The editor keeps the pins per board:
   in a project created with another board (the editor starts with *OpenPLC Simulator*) the
   rows appear when you choose **M5Stack StamPLC**. Then open the project again.

   The same tool in a window, to choose the folder with the mouse:

   ```bash
   python3 tools/stamplc/set_pins_gui.py
   ```

   It shows what will change, writes on *Write pin mapping* and shows the `list_io.py` table.
   It needs tkinter (Fedora: `sudo dnf install python3-tkinter`; Debian/Ubuntu:
   `sudo apt install python3-tk`). The window speaks Spanish or English (chosen top right,
   remembered in `~/.config/stamplc-tools.json`); `set_pins.py` and `list_io.py` take
   `--lang es` or `--lang en`, and otherwise follow `STAMPLC_LANG` or the system language.

   To see where each signal is in a project, run (it only reads the project):

   ```bash
   python3 tools/stamplc/list_io.py ~/path/to/project
   ```

   It prints, row by row, the program address, the Modbus table and number, the alias and the
   signal the firmware puts there, and warns if the pin mapping does not match the firmware.

   The other rows (0 … 25, 30 … 35 and the outputs) are always needed, in this order and
   before the optional ones; their pin numbers are only labels. If an optional row ends up
   among them (for example, because a basic row was deleted), the build stops with a
   `StamPLC pin mapping` error instead of mixing values.

   The addresses work over Modbus even if no program variable uses them; declare variables
   only for the signals your program needs.

4. Fill the **Alias** column (the table above has suggestions) and put the alias, not the
   address, in the **Location** of your program variables: the editor resolves it at every
   compile, so a variable follows its row if the rows move. Then compile and upload over USB.

   To put an alias in a Location, open its list, **type the alias in the text box** at the top
   and press **Add custom value** with the mouse. Do not pick an entry such as `%IX0.0 (IN1)`:
   that stores the address, and the variable would not follow its row.

## Windows

Tested on Windows 11 (x64) with the installer from the Releases page.

- **Install:** run the `Setup-x64.exe` with a normal double click; it installs for your
  user only (`AppData\Local\Programs\OpenPLC Editor StamPLC`), so administrator rights are
  not needed. The installer is not signed: if Windows shows *"Windows protected your PC"*,
  click **More info**, then **Run anyway**. It has its own name and id, so it installs next
  to the official OpenPLC Editor instead of replacing it.
- **Serial port:** the StamPLC appears as **COMx (ESP32 Family Device)** or **COMx
  (Microsoft)**, with the driver Windows already has; nothing to install. To find the number, open **Device Manager → Ports
  (COM & LPT)** and unplug and plug the board. A project made on Linux remembers
  `/dev/ttyACM0`: choose the COM port once in **Device → Configuration**.
- **First build:** after the components are installed, the first build compiles the whole
  ESP32 core and takes several minutes (about 5 on an old i5); later builds only rebuild what
  changed. Windows Defender scanning the build files adds to it.
- **Data folder:** settings, project history and the Arduino core and libraries are in
  `%APPDATA%\open-plc-editor`, **the same folder as the official editor**. Uninstalling
  (Settings → Apps) leaves it in place; delete it by hand only if no OpenPLC Editor is
  left. Your projects are never touched.
- **Tools:** the scripts in `tools/stamplc` need Python for Windows; those that use the
  network (`upload_ota.py`, `set_rtc_time.py`) work the same. The serial monitor is
  `python -m serial.tools.miniterm COM6 115200` (with your COM number).

## Modbus TCP over Wi-Fi

The ESP32-S3 only supports **2.4 GHz** Wi-Fi. Its power saving (*modem sleep*) is turned off,
so the board answers at once (ping 4-20 ms instead of up to 300 ms). For a wired connection, see
[Modbus TCP over Ethernet (W5500)](#modbus-tcp-over-ethernet-w5500).

1. In the project, **+ → Server**, protocol **Modbus/TCP**. Enable it and set
   **Transport** to **Modbus RTU and TCP** (keeps Modbus over USB as a fallback). Port 502.

2. The editor has no network form for `hals.json` boards. With the **editor closed**, run
   the helper script from the fork on the project folder:

   ```bash
   python3 tools/stamplc/set_network.py ~/path/to/your/project
   ```

   It shows the current settings, lists the 2.4 GHz networks the computer sees (on Linux
   with `nmcli`), asks for the network, the password (typed twice, one `*` per character,
   with an option to show it) and DHCP or a fixed address, and writes them to the project's
   `devices/configuration.json`, keeping a backup of the previous file. `--show` only shows
   the current settings. Use the same script to change network later, or to switch between
   Wi-Fi and Ethernet.

   The backups (`configuration.json.<date>.bak`) contain the password too: delete them, or
   add `*.bak` to the project's `.gitignore`.

   By hand, the settings go in both `vendorScreenData` and
   `vendorScreenDataByBoard["M5Stack StamPLC"]`:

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

3. Compile and upload. The board gets an IP by DHCP, or uses the fixed address. A fixed
   address must be one the router does not hand out to other devices: outside its DHCP
   range, or, when the range covers the whole network, one no device uses and no
   reservation holds. A DHCP reservation in the router is the alternative.

**Modbus addresses** (slave ID 1, port 502):

| Modbus | Address | Signal |
|---|---|---|
| Discrete inputs (FC 02) | 0 – 7 | Inputs 1–8 |
| Discrete inputs (FC 02) | 8 – 10 | Buttons A, B, C |
| Coils (FC 01 / 05) | 0 – 3 | Relays 1–4 |
| Coils (FC 01 / 05) | 4 – 6 | LED red, green, blue |
| Coils (FC 01 / 05) | 7 | Display off (1 = off) |
| Discrete inputs (FC 02) | 11 – 13 | RTC valid, RTC backup battery low, NTP synced |
| Discrete inputs (FC 02) | 14 | DS18B20 probe OK |
| Discrete inputs (FC 02) | 15 | Unit ToF OK |
| Discrete inputs (FC 02) | 16 | Unit ENV-III OK |
| Input registers (FC 04) | 0 – 2 | Temperature, supply voltage, IO socket current |
| Input registers (FC 04) | 3 – 4 | RTC time (`HHMM`), weekday (1 = Monday … 7 = Sunday) |
| Input registers (FC 04) | 5 | Wi-Fi signal in dBm, signed (see below) |
| Input registers (FC 04) | 6 | DS18B20 temperature in 0.1 °C, signed |
| Input registers (FC 04) | 7 | Unit ToF distance in mm, signed (−1 = no target) |
| Input registers (FC 04) | 8 – 10 | Unit ENV-III: temperature in 0.1 °C (signed), humidity in 0.1 %, pressure in 0.1 hPa |
| Holding registers (FC 16) | 0 – 1 | Set the RTC (see below) |
| Holding registers (FC 06 / 16) | 2 | Display page (see [Status display](#status-display)) |

These are the addresses with all the pin mapping rows. Without the rows of some optional
sensors, the ones after them move down (see [Getting started](#getting-started)). An address
beyond the last row answers with a Modbus "illegal data address" error.

Registers 0 (temperature), 2 (current), 5 (Wi-Fi signal), 6 (DS18B20), 7 (ToF) and 8 (ENV-III temperature) are signed 16-bit values. A
client that reads them as unsigned shows a negative value as 65536 plus that value: −73 dBm
reads 65463. Set the client to signed 16-bit (`INT16`) or subtract 65536 from any value of
32768 or more.

A coil written over Modbus is overwritten on every scan if the program also drives that
output. Leave the outputs you want to control from the network out of the program.

Wi-Fi power saving stays on, so replies can take a few hundred milliseconds; use a client
timeout of at least 1 s.

## Modbus TCP over Ethernet (W5500)

The StamPLC has no Ethernet of its own, but a generic **W5500** SPI module on the
StamPLC-Bus (the 2×8 header on the side) gives it a wired connection. It is the same chip
and wiring as M5Stack's StamPLC PoE module.

**Wiring** (names as printed on the StamPLC-Bus label):

| StamPLC-Bus | W5500 module |
|---|---|
| G8 (MOSI) | MOSI |
| G9 (MISO) | MISO |
| G7 (SCK) | SCLK |
| G11 (CS) | SCS / CS |
| 5V OUT | 5V |
| GND | GND |

The module's 3.3V, RST and INT pins stay unconnected. Use the 5V pin only if the module
has its own 3.3 V regulator (the usual blue W5500 boards do); otherwise power it from 3.3 V.
The W5500 shares the SPI bus with the display.

**Automatic (default): Wi-Fi, or Ethernet when there is a cable.** With the project on
**Wi-Fi** (see [Modbus TCP over Wi-Fi](#modbus-tcp-over-wi-fi)), the board checks at
start-up whether a W5500 is on the bus and has a cable:

| At start-up | Result |
|---|---|
| No W5500 on the bus | Wi-Fi, without waiting (connected about 2 s after start-up) |
| W5500, no cable | Wi-Fi, after waiting up to 5 s for a link |
| W5500 and cable | Ethernet: DHCP (up to 10 s) or the project's fixed address; Wi-Fi if no address comes |

The choice is made only at start-up: plugging or unplugging the cable later changes
nothing until the next restart. The display shows `Eth` or `Wi-Fi` accordingly. Over
Ethernet everything works as over Wi-Fi (full status page without the *Red Wi-Fi* tab,
upload, NTP), with the project's Wi-Fi password; the board's own Wi-Fi access point is not
started. Over Ethernet input register 5 (Wi-Fi signal) reads 0. Modbus addresses are the
same. With a cable, the link comes up about 2 s after start-up.

This comes from `MBTCP_WIFI_ETH_AUTO` in the board's `define` list in `hals.json`; remove it
to use Wi-Fi only. The waits can be changed by adding `MBTCP_AUTO_ETH_LINK_MS` and
`MBTCP_AUTO_ETH_DHCP_MS` (milliseconds) the same way.

**Ethernet only:** in `devices/configuration.json` (both places), set
`"interface": "Ethernet"`:

```json
"network": {
  "enabled": true,
  "interface": "Ethernet",
  "upload_password": "YOUR_UPLOAD_PASSWORD",
  "enable_dhcp": true
}
```

`upload_password` (8 to 63 characters, without `"` or `\`) protects the program upload
over the network, which on Wi-Fi uses the Wi-Fi password; `set_network.py` asks for it
when you choose Ethernet. Without it, upload by USB.

The Wi-Fi radio stays off. Modbus addresses are the same as over Wi-Fi; input register 5
(Wi-Fi signal) reads 0.

An Ethernet-only project drives the W5500 with the **ESP32 core's own Ethernet driver**
(the same network stack as Wi-Fi, on core 0), not with the Arduino `Ethernet` library:
Modbus, the full status page, the program upload and NTP work as over Wi-Fi, and none of
them uses the PLC task. It needs no INT pin (the driver polls the chip every 10 ms) and
shares the SPI bus with the display. This comes from `MBETH_ESP_SPI` and its pins in the
board's `define` list in `hals.json`. The automatic mode uses the same driver; when it
falls back to Wi-Fi, the driver is stopped.

**MAC address:** if the project sets none, the board uses a fixed MAC derived from the
chip's factory MAC (the Wi-Fi one with the "locally administered" bit set, for example
`d0:cf:13:…` becomes `d2:cf:13:…`). It is unique per board and does not change, so it can
be used for a DHCP reservation. A `"mac_address": "02:12:34:56:78:9A"` entry in the
`network` block overrides it.

**Notes:**

- With `"interface": "Ethernet"`, the address (DHCP or fixed) is set up in the
  background: the PLC does not wait for it. Plugging the cable in later brings the
  network up without a restart, about 2 s after plugging it in.
- The display shows `Eth`: green = connected with an address, orange = cable but no
  address, grey = no cable (`Sin cable`).
- The ESP32 core's Ethernet driver comes with the editor; nothing to add.
- The display's current reading (IO socket) includes the module: a W5500 board draws
  about 130 mA from `5V OUT`.
- Uploading from the editor works with the module connected.

## DS18B20 temperature probe

A DS18B20 1-Wire probe can be connected to **PORT.C** (the blue Grove connector):

```
PORT.C red (5 V)     ──► regulator IN
PORT.C black (GND)   ──► regulator GND ──► probe GND
regulator OUT 3.3 V  ──► probe VDD (and the pull-up)
PORT.C yellow (G5)   ──► probe DQ / data
PORT.C white (G4)        not connected
```

The probe must be powered at **3.3 V**, never straight from the 5 V wire: the usual probe
boards have a pull-up resistor from data to VDD, and at 5 V it would put 5 V on an ESP32
pin. A small 5 V to 3.3 V linear regulator module does it (an AMS1117-3.3 module with a
4.5–7 V input, for example); measure its output before connecting the probe (3.3 V, never
above 3.6 V). The firmware does not drive any pin to power the probe. Use a board with a
pull-up (4.7 kΩ is standard), or add one between DQ and VDD.

**Long cables.** A DS18B20 draws at most 1.5 mA, so the voltage drop along the cable is
negligible; what limits the length is the data signal. Use twisted-pair cable (shielded,
with the shield grounded at the StamPLC end only), wire several probes in a line rather
than a star, and put the pull-up at the StamPLC end; with long cables a lower value
(down to 2.2 kΩ) helps.

The probe is enabled when the pin mapping has the row with pin 26 or the one with pin 36, see
[Getting started](#getting-started). Otherwise its code is left out of the firmware and G5
is not touched, so PORT.C stays free for other uses. Only one probe is read (the first one found on the bus). It is read every
second without stopping the PLC scan; if it stops answering, `%IX1.6` goes to 0 and the
HAL looks for it again every 5 s. The `OneWire` and `DallasTemperature` libraries are
installed by the editor.

**Other pins.** Two entries in the board's `define` list in `hals.json` change the pins
(restart the editor afterwards):

| Define | Default | Meaning |
|---|---|---|
| `STAMPLC_1WIRE_PIN` | `5` (G5) | GPIO of the data wire (DQ) |
| `STAMPLC_1WIRE_PWR_PIN` | `-1` (none) | GPIO driven high (3.3 V) to power the probe from the StamPLC, for a probe near the board without a regulator |

For example, to power the probe from G4 (white wire to VDD, red wire cut and insulated):

```json
"STAMPLC_1WIRE_PWR_PIN 4"
```

Never set it with a regulator or another supply on VDD: the pin and the supply would
fight. Tested: the default (no pin driven) with an external 3.3 V supply, and `4` (G4).
Other GPIOs for the data wire are not tested yet; use one that is free and not a
strapping pin.

## Unit ToF distance sensor

M5Stack's **Unit ToF** (VL53L0X laser distance sensor, 0–2 m) plugs into **PORT.A** (the red
Grove connector) with its own cable. PORT.A is a separate I2C bus (SDA G2 yellow, SCL G1
white, `Wire1`), so the sensor never shares the bus of the expanders, RTC and board sensors.
Its label says 5 V: the Grove connectors give 5 V. Do not confuse it with the *ToF HAT*
for the M5StickC, which runs at 3.3 V.

Nothing has to be configured: at start-up, and every 5 s while there is none, the HAL looks
for a device at I2C address `0x29` on PORT.A. When it answers, it starts it in continuous
mode; the sensor measures by itself (about 33 ms per measurement) and the HAL only reads the
last result when it is ready. All of this runs in a separate task on core 0, so the PLC scan
never waits for the sensor. If it is unplugged, it is noticed within a second (`%IX1.7` = 0,
`%IW7` = −1) and it is found again within 5 s of plugging it back.

Add the pin mapping rows with pins 27 and 37 (see [Getting started](#getting-started)) to use
the values in the program or over Modbus. The rows of the DS18B20 are not needed; without them
the ToF addresses are `%IX1.6` and `%IW6`.

Accuracy: about ±3 % with the default 33 ms per measurement; readings move by a few mm from
one to the next, more below about 3 cm, on dark or small targets and in strong sunlight. To
smooth them, average a few readings in the program. With nothing in front, or beyond about
1.2 m in normal light (2 m in the dark), the sensor reports no target and `%IW7` is −1.

The `VL53L0X` library (Pololu) is installed by the editor. To leave the sensor out of the
firmware, change `"STAMPLC_NO_TOF 0"` to `"STAMPLC_NO_TOF 1"` in the board's `define` list
in `hals.json`.

## Unit ENV-III environment sensor

M5Stack's **Unit ENV-III** (SHT30 temperature and humidity, QMP6988 pressure) plugs into
**PORT.A**, alone or together with the Unit ToF through a passive Grove hub (such as M5Stack's
1-to-3 HUB): their I2C addresses are different (`0x44` and `0x70`, against the ToF's `0x29`).
An I2C multiplexer hub (PaHub) also uses `0x70` and is not supported.

Like the ToF, it is looked for at start-up and every 5 s while it is missing, in the PORT.A
task on core 0, and it can be plugged in with the board running. Both chips must answer, and
the second one must identify itself as a QMP6988, so other units with an SHT30 at `0x44` (such
as the ENV-II) are not taken for it. It is read once per second without waiting inside the
reading. If it is unplugged, `%IX2.0` goes to 0 in about a second and `%IW8`–`%IW10` keep the
last good values.

Add the pin mapping rows with pins 28, 38, 39 and 43 (see [Getting started](#getting-started))
to use the values in the program or over Modbus; without them, they are only shown on the
display. The rows of the DS18B20 and the ToF are not needed; without them the addresses are
lower, as shown by the editor.

The pressure is the absolute one at the sensor: weather reports give it reduced to sea level,
which is about 1 hPa more for every 8 m of altitude. The temperature is the sensor's own:
keep the unit away from the StamPLC and other sources of heat.

No library is needed. To leave the sensor out of the firmware, change `"STAMPLC_NO_ENV3 0"`
to `"STAMPLC_NO_ENV3 1"` in the board's `define` list in `hals.json`.

## Status page in the browser

Open `http://` followed by the board's IP (for example `http://192.168.1.50/`) in a
browser on a phone or computer in the same network. The page shows the PLC state (RUN,
STOP or OTA), the inputs, relays and buttons, the board temperature, supply voltage and
IO socket current, the RTC time, the IP and Wi-Fi signal, the time since start-up, and the
DS18B20, Unit ToF and Unit ENV-III readings. It refreshes four times a second (the next
request goes out only when the previous answer has arrived).

The page has three tabs: *Estado* (all of the above), *Control* (password, RUN/STOP, clock
and program upload) and *Red Wi-Fi* (only on a Wi-Fi project connected over Wi-Fi). The
RUN/STOP state stays visible at the top. On a phone everything is in one column; on a wide
screen the *Estado* tab uses two. Each browser remembers the last tab it showed. The board
sends the same page to every browser: the tabs and the layout are handled by the browser.

Anyone who reaches port 80 can **see** the page, as anyone who reaches port 502 can read
Modbus, which is one more reason to keep the StamPLC on an isolated network.

**RUN / STOP.** The *Control* tab puts the PLC in RUN or STOP, like the
editor's Start/Stop PLC (STOP switches off every output and asks for confirmation). It
needs the project's Wi-Fi password, the same as the OTA upload, and only exists when OTA
is in the firmware (a Wi-Fi password of 8 characters or more). The password **never
travels**: the page asks the board for a one-time challenge (valid once, for 30 s), signs
it together with the command using a key derived from the password in the browser (the
same PBKDF2 key as the OTA), and sends only the signature. A captured signature is
useless: its challenge is spent, and a STOP signature does not work as a RUN. Wrong
passwords count together with the OTA's: three in a row lock both for a minute. The
browser still shows "not secure" because the page is plain HTTP; browsers do not let a
plain HTTP page use their own cryptography, so the page carries its own SHA-256, HMAC and
PBKDF2.

**Set the clock.** The *Poner en hora* button writes the phone's or computer's local time
into the RTC, in RUN or in STOP, with the same password and challenge. The time is part of
what is signed, so it cannot be changed on the way. It is meant for boards without NTP:
when NTP works, it sets the RTC again at the next synchronisation (on connecting and every
hour). The browser's time zone should match `STAMPLC_TZ`.

**Upload the program.** With the PLC in STOP, choose the compiled `Baremetal.ino.bin`
(in the project's `build/M5Stack StamPLC/examples/Baremetal/build/esp32.esp32.esp32s3/`)
and press *Subir programa*. It is the same secure upload as `upload_ota.py`, from any
computer or phone without Python: the size and SHA-256 of the file are signed with the
password, the firmware travels encrypted (it contains the Wi-Fi password), and the board
checks the SHA-256 before accepting it. The page shows the progress and the display shows
`OTA nn%`; when it is done the board restarts with the new program, in RUN. If anything
fails (wrong password, PLC in RUN, upload cut, damaged data), the old program stays.

**Wi-Fi network.** The *Red Wi-Fi* tab changes the network without recompiling: network
name, Wi-Fi password (empty keeps the current one) and automatic IP (DHCP) or a fixed IP
with gateway, mask and DNS. With the PLC in STOP, *Guardar red* stores it on the board
(it survives program uploads; the new Wi-Fi password travels encrypted) and restarts.
The board's password (the one in *Control*) stays the project's Wi-Fi password. Safety
nets:

- **Confirm by using it.** After the restart the new network is on trial: it stays only if
  a request reaches the page through it within 3 minutes (open the page at the new
  address; the display shows it). Otherwise, or if the power is cut meanwhile, the board
  restarts with the previous network. A fixed IP from another network, which joins the
  Wi-Fi but cannot be reached, is undone this way too.
- **The project wins when it changes.** A program whose project network differs from the
  one it had when the network was stored drops the stored network.
- **Rescue.** Holding **A and C** while powering the board up, until the RGB LED turns red
  (about 1 second), erases
  the stored network and goes back to the project's (an upload by USB does not erase it).
- *Volver a la red del proyecto* does the same from the page.

*Origen* shows which network is in use: the project's, the one stored from the page, or one
on trial. *Buscar redes* lists the Wi-Fi networks the board can see (2.4 GHz only, like
every ESP32): touch one to put its name in the form.

**The board's own Wi-Fi.** To set the network up from scratch (a new site, a network that
no longer exists), the board can create its own Wi-Fi, `StamPLC-XXXX` (the last digits of
its MAC), with the board's password (the project's Wi-Fi password):

- hold **B** while powering the board up, until the RGB LED turns blue (about 1 second), or
- it starts by itself after 5 minutes without a connection to any network.

Join it from a phone or computer (the phone may warn that it has no Internet: keep the
connection) and open `http://192.168.4.1/`; the display shows `AP` and that address. The
PLC keeps running, and the board keeps trying its own network meanwhile; once that one is
connected, its own Wi-Fi switches off after 15 minutes. A request through its own Wi-Fi
does not confirm a network on trial: only a request through that network does.

The data comes from `http://IP/estado.json`, which other programs can read too:

```json
{"run":1,"ota":-1,"ip":"192.168.1.50","rssi":-71,"rtc":1,"hhmm":1803,"wday":4,
 "in":8,"out":4,"btn":4,"temp":217,"vin":4310,"cur":0,"up":180,
 "ds":{"on":1,"ok":0,"t":0},"tof":{"on":1,"ok":1,"mm":429},
 "env":{"on":1,"ok":1,"t":190,"h":686,"p":10241}}
```

`in`, `out` and `btn` are bit masks (bit 0 = input 1, relay 1, button A); `temp`, `ds.t` and
`env.t` are in 0.1 °C, `env.h` in 0.1 %, `env.p` in 0.1 hPa, `vin` in mV, `up` in seconds;
`ota` is -1 or the upload percentage; `on` = the sensor is enabled (DS18B20) or detected
(ToF), `ok` = valid reading.

The server runs in its own task on core 0, so the PLC scan is not slowed down.

**Over Ethernet** (an Ethernet-only project, or a Wi-Fi project that started on Ethernet)
the same full page is served, by the same task, without the *Red Wi-Fi* tab. The
password is the upload password on an Ethernet project and the Wi-Fi password on a Wi-Fi
project.

To leave the page out of the firmware, change `"STAMPLC_NO_WEB 0"` to `"STAMPLC_NO_WEB 1"`
in the board's `define` list in `hals.json`.

## RUN / STOP and upload over the network (OTA)

**RUN / STOP.** The OpenPLC runtime has a real STOP state: the program does not run, all
outputs (relays, LED, `%QW`) are kept at 0 every scan, inputs are still read and IEC timers
are frozen. Going back to RUN restarts the program from its initial values (retained
variables keep theirs). The state is changed with:

- the editor: **Stop PLC** / **Start PLC** while connected to the board (USB or Modbus TCP);
- any Modbus client, with OpenPLC's function code `0x4B` (`[0x4B][0]` = STOP,
  `[0x4B][1]` = RUN); `0x46` reports it. `upload_ota.py` uses them.

A coil cannot be used for this: in STOP the runtime clears every coil each scan. After a
power cycle or a restart the StamPLC always starts in RUN. The display shows the state.

**Upload over the network.** The firmware accepts uploads on TCP port 3232, but **only
while the PLC is in STOP**, over Wi-Fi or Ethernet. The password is the project's Wi-Fi
password on a Wi-Fi project (also when it started on Ethernet in the automatic mode), and
the upload password (`upload_password`) on an Ethernet project; an Ethernet project
without one has no upload over the network. The computer opens the connection,
in the same direction as Modbus, so it also works when the StamPLC is on an isolated IoT
network that cannot open connections towards the computer (the usual ESP32 tool,
`espota.py`, needs the board to connect back, and such networks block it).

Security: the password (Wi-Fi or upload password, as above) **never travels**. Both
sides prove they know it by challenge-response: a key is derived from it with
PBKDF2-HMAC-SHA256 (10 000 iterations, salt from the board's MAC), each session uses fresh
random numbers from both ends, and the request is signed with HMAC-SHA256 together with
the firmware's SHA-256. The firmware travels **encrypted** with a key valid for that session
only (it contains the passwords). The StamPLC checks the SHA-256 before accepting the
image, so a firmware modified on the way is rejected and nothing is changed. Three wrong
passwords in a row lock OTA for a minute. With no Wi-Fi password (open network), or on
Ethernet with no upload password, OTA stays off. Remember that Modbus TCP itself has no password: anyone who reaches port 502 can put
the PLC in STOP, which is why the StamPLC belongs on an isolated network. They still cannot
change its program without the password.

Over Wi-Fi and over Ethernet the upload is received in a separate task on core 0, so the
PLC keeps scanning (in STOP) meanwhile. When the upload is complete and checked, the board restarts with the new program,
in RUN. If it is interrupted, the old program stays.

The first firmware with OTA has to be uploaded by USB. The board checks the password its
current firmware carries: after changing the password or switching between Wi-Fi and
Ethernet, the first upload goes from the page with the old password, or by USB
(`upload_ota.py` reads the project's new password). From then on, from the status page
(*Subir programa*, see [Status page in the browser](#status-page-in-the-browser)) or with
the script:

1. Compile the project in the editor (no need to upload).
2. Run the script with the StamPLC's IP (shown on its screen) and the project folder:

   ```bash
   python3 tools/stamplc/upload_ota.py 192.168.1.50 ~/path/to/your/project
   ```

   It shows the firmware the editor compiled (size and time), asks the PLC for its state
   and, if it is in RUN, offers to stop it (`--yes` does not ask). Then it sends the
   firmware and waits for the board to come back in RUN. It needs only Python 3.

To leave OTA out of the firmware, change `"STAMPLC_NO_OTA 0"` to `"STAMPLC_NO_OTA 1"` in the
board's `define` list in `hals.json`.

## Modbus TCP master (Remote Devices)

The StamPLC can also be the **master**: it reads and writes other Modbus TCP devices (remote
I/O, another PLC, a meter) and gives their values to the program as ordinary addresses.
Tested with an M5Stack CoreS3 as the slave over Wi-Fi: 4 discrete inputs, 4 coils, one
input register and one holding register.

1. **+ → Remote Device**. Set **Transport** to **TCP/IP**, the slave's **IP Address**,
   **Port** (502) and **Slave ID**. Leave **Reconnect** checked: if the slave restarts or
   the network drops, the master tries again by itself.

2. **Timeout (ms)**: how long the master waits for an answer. 1000 ms worked well with a
   slave on Wi-Fi, whose answers took about 50 ms on average but sometimes close to a
   second; with a short timeout those slow answers count as failures.

3. In **IO Tag Mapping**, add one **IO Group** (the **+** on the right) for each block to
   read or write: name, **Function Code**, **Offset** (first address in the slave),
   **Length** and **Cycle Time (ms)**. The editor gives every group addresses after the
   local ones and shows them in the **Address** column; use them in the program like any
   other variable.

   The names are always seen **from the StamPLC**: a group that writes coils (FC 5, 15) is
   a PLC output (`%QX…`) even if it lights a lamp on the other device, and a group that
   reads discrete inputs (FC 2) is a PLC input (`%IX…`).

4. **Cycle Time is per group** (the pencil in the group's row). The master sends a group
   again only when its time comes, so a change shorter than the cycle may never reach the
   slave. 100 ms is a good value for I/O that must react quickly; counters and set points
   can use 1000 ms. A pulse that must always arrive should be lengthened in the program
   (for example with a `TOF` timer).

5. Compile and upload. The master works only in **RUN**.

Measured with two groups at 100 ms and two at 1000 ms: about 11 requests per second, every
one answered, and the changes appear on the other side at once.

**If the master does not connect** to a slave that is on the same Wi-Fi network, check
whether the router has **client isolation** (also called *AP isolation*) turned on. It
stops two Wi-Fi devices from talking to each other while both still reach the Internet and
the wired network. Turn it off, or connect one of the two by cable (the StamPLC on
Ethernet with the slave on Wi-Fi worked straight away).

## Modbus RTU over RS485

The StamPLC has an RS485 transceiver on board (SIT3088) on the orange **PWR-485** connector.
The Modbus server can answer on it while USB stays free for the editor and the debugger,
and Modbus TCP keeps working at the same time.

1. In the Modbus server (**+ → Server**), set **Transport** to **Modbus RTU and TCP** (or RTU
   only), **Serial Port** to **Serial1** and choose the **Baud Rate** (9600 is the usual
   choice). The frame format is 8N1.

2. Wire the bus. Looking at the orange connector, from left to right:

   | Pin | Signal | Connect to |
   |---|---|---|
   | 1 | GND | GND of the other device |
   | 2 | + (board supply voltage) | **nothing** (see below) |
   | 3 | A | A |
   | 4 | B | B |

   Pin 2 carries the board's input voltage, meant to power M5Stack Roller485/RollerCAN
   units (6–16 V). Leave it free unless the other device is designed for it. If there is
   no reply, swap A and B: some manufacturers name them the other way round.

3. Compile and upload over USB.

The Modbus addresses are the same as over TCP (see the table above), with the slave ID set
in the server. The board has a 120 Ω termination resistor switched on, as printed on its
label.

Hardware notes: RX is G39, TX is G0 and the driver enable is G46, switched by the firmware
(`MBSERIAL_TXPIN`). G0 is also the BOOT pin; in our tests the board started and was
programmed normally with the bus connected.

### Modbus RTU master

The StamPLC can also be the **master** on the RS485 bus and read and write RTU slaves, the
same way as over TCP (see [Modbus TCP master](#modbus-tcp-master-remote-devices)).
Tested with an M5Stack CoreS3 as the slave, through a TTL-RS485 module with automatic
direction (no DE pin) powered at 3.3 V, at 38400 baud.

1. **+ → Remote Device**. Set **Transport** to **RTU (Serial)**, **Serial Port** to
   **Serial1**, and the **Baud Rate**, **Parity**, **Data Bits** and **Stop Bits** of the
   slave, plus its **Slave ID**. The IO groups work as over TCP.
2. **Serial1 is used by one side only.** If the Modbus server is on **Modbus RTU and TCP**
   or RTU, set it to **Modbus TCP**: the board cannot be master and slave on the same bus.
3. Wire the bus as above: A with A, B with B, GND with GND, and pin 2 (+) free.

Measured with two groups at 100 ms and two at 1000 ms: 22 requests per second, the last
answer a few tens of milliseconds old, and changes appear on the other side at once.

**Slave on a 3.3 V board:** a TTL-RS485 module powered at 5 V can send 5 V to the RX pin
of an ESP32, which takes 3.3 V only. Power it at 3.3 V if its chip allows it (MAX3485,
SP3485; a MAX485 is made for 5 V), or at 5 V with a voltage divider on its RO/TXD output.

## Setting the RTC

**Automatically, over NTP**, over Wi-Fi or Ethernet. The board asks for the time when the
network comes up and then every hour, and writes it to the RTC as local time, daylight
saving time included. It tries, in this order:

1. the gateway (the router, as received by DHCP or set in the project): many routers serve
   the time, and it needs neither Internet access nor DNS;
2. `pool.ntp.org`;
3. `time.google.com`.

A server that does not answer within a couple of seconds is skipped. Some routers serve
the time on one network and not on another (for example an isolated IoT network whose
firewall blocks access to the router): the board then simply uses the next server. Nothing to set up
beyond the time zone. `%IX1.5` (discrete input 13) reads 1 while the last sync is under
3 hours old. Over both networks this is the ESP32's own SNTP client.

The time zone is `STAMPLC_TZ` in the board's `define` list in `hals.json`, as a POSIX TZ
string. It comes set for Spain (mainland):

```json
"STAMPLC_TZ \"CET-1CEST,M3.5.0,M10.5.0/3\""
```

Other examples: `GMT0BST,M3.5.0/1,M10.5.0` (UK), `EST5EDT,M3.2.0,M11.1.0` (US Eastern),
`<-03>3` (Argentina), `UTC0`. Restart the editor after changing it. The two named servers
can be changed by adding `STAMPLC_NTP_SERVER1` and `STAMPLC_NTP_SERVER2` the same way.

Without network or NTP, set the RTC from the status page (*Poner en hora*, see
[Status page in the browser](#status-page-in-the-browser)) or over Modbus as below; the
RTC keeps the time when the
board is unplugged.

**Over Modbus TCP**, for example when there is no Internet access:

**With the script.** [`tools/stamplc/set_rtc_time.py`](tools/stamplc/set_rtc_time.py)
sends your computer's local time and reads it back from the board. It needs only Python 3:

```sh
python3 tools/stamplc/set_rtc_time.py 192.168.1.50
```

```
Computer time: 2026-12-20 12:04:57
Value sent:    851083497 (%QW0 = 12986, %QW1 = 33001)
Board time:    12:04, Sunday, RTC valid = 1
OK
```

**From another Modbus client** (Node-RED, Home Assistant, a SCADA…):

1. Compute the number of seconds from 2000-01-01 00:00:00 to the local time you want,
   for example `unix_time + utc_offset_seconds - 946684800`.
2. Write it as a 32-bit value to holding registers 0 and 1 (high word first) **in a single
   Write Multiple Registers request (FC 16)**. Two separate single-register writes set a
   wrong time, because the board would act on the first one alone.

The board writes the RTC on the next scan, sets RTC valid to 1 and resets both registers to
0. Values outside 2000–2099 are ignored. The program must not write `%QW0` or `%QW1`.

The RTC stores local time. Without NTP it does not follow daylight saving time: set it again
after each change. With NTP, a time set over Modbus is overwritten at the next sync.

## Status display

The built-in 1.14" screen shows the board status with no configuration. It is drawn by the
firmware itself, not by the PLC program. It refreshes every 500 ms, and also as soon as an
input or a relay changes:

| Line | Content |
|---|---|
| Header | RTC time and weekday (`--:--` if the RTC is not valid), network (`Wi-Fi` or `Eth`): green = connected, orange = connecting / no address, grey = off or no cable |
| 2 | IP address, `Conectando...`, `Sin red` (Wi-Fi) or `Sin cable` (Ethernet); on the right the PLC state: `RUN` (green), `STOP` (red) or `OTA nn%` (orange) during an upload |
| IN | Inputs 1–8, green = active |
| OUT | Relays 1–4, red = on |
| Bottom | Selected with `%QW2` (below). By default it rotates every 4 s through: board temperature, supply voltage and IO socket current; `Sonda` and the DS18B20 temperature, when the probe is found; `Distancia` and the Unit ToF distance in mm, when the sensor is found; temperature, humidity and pressure of the Unit ENV-III, when it is found |

It runs in its own task on core 0, so it does not slow down the PLC scan (core 1).

`%QW2` (holding register 2 over Modbus) selects the bottom line:

| `%QW2` | Bottom line |
|---|---|
| 0 (default) | Rotates every 4 s through the board and whatever is connected |
| 1 | Board: temperature, supply voltage, IO socket current |
| 2 | DS18B20 probe (`no activada` / `sin lectura` when not available) |
| 3 | Unit ToF distance (`no conectado` / `sin medida` when not available) |
| 4 | Unit ENV-III: temperature, humidity, pressure (`Ambiente` `no conectado` when not available) |

The program can set it, for example to change page with button C, or it can be written
over Modbus while the program does not use it. In STOP the runtime clears all outputs, so the
screen goes back to rotating.

`%QX0.7` = 1 (coil 7 over Modbus) switches the backlight off and stops drawing; back to 0,
the screen comes on and redraws within 500 ms. The program can drive it too, for example:

- Auto-off: a `TOF` of a few minutes fed by the buttons A, B and C (`%IX1.0`–`%IX1.2`),
  with its inverted output to `%QX0.7`, so any button wakes the screen.
- Night mode: compare the RTC time `%IW3` (`HHMM`) and set `%QX0.7` from 2300 to 0700.

If the program drives `%QX0.7`, a value written over Modbus is overwritten on the next scan.

To run without the display, change `"STAMPLC_NO_DISPLAY 0"` to `"STAMPLC_NO_DISPLAY 1"` in
the board's `define` list in `hals.json` and restart the editor: the screen stays blank (`%QX0.7` = 1 switches its backlight
off) and the rest of the board works as usual.

Hardware notes, in case you change the code: the ST7789V2 panel (SPI: SCK G7, MOSI G8,
DC G6, CS G12) shares its reset line G3 with the I/O expanders. The HAL resets G3 itself at
start-up (10 ms low, then 64 ms before the first I2C access), which resets the display and
both expanders at once; the display library is set not to touch G3. The microSD slot shares
the SPI bus (CS G10, kept high). The backlight is P7 of the PI4IOE5V6408 (active low).

## Build options

The board's `define` list in `hals.json` carries these switches, all at 0 (as described
above, everything in). Change a 0 to 1, restart the editor and compile:

| Line | With 1 |
|---|---|
| `"STAMPLC_NO_WEB 0"` | no status page |
| `"STAMPLC_NO_OTA 0"` | no upload over the network (nor RUN/STOP and clock from the page) |
| `"STAMPLC_NO_DISPLAY 0"` | display off |
| `"STAMPLC_NO_TOF 0"` | no Unit ToF |
| `"STAMPLC_NO_ENV3 0"` | no Unit ENV-III |
| `"STAMPLC_CYCLE_STATS 0"` | PLC scan measure over USB (below) |

`hals.json` is JSON, which has no comments, so a line is switched with its value rather
than commented out. A line written without a value (`"STAMPLC_NO_WEB"`, as in older
versions) counts as 1.

**PLC scan measure.** With `"STAMPLC_CYCLE_STATS 1"` the firmware times each PLC scan (from
one output update to the next) and every 5 s prints a summary on the USB serial port
(115200 baud):

```
[CICLO] min 16.0 ms  media 18.1 ms  max 24.0 ms  largos (> 25 ms) 0
```

`largos` counts the scans longer than 25 ms (adding `STAMPLC_CYCLE_LONG_MS` with another
value changes the limit). It is for finding what slows the PLC down; leave it at 0 otherwise.

## Implementation

| File | Purpose |
|---|---|
| `src/backend/shared/firmware/hals.json` | Board entry `M5Stack StamPLC` (core `esp32:esp32`, FQBN options `CDCOnBoot=cdc`, `USBMode=hwcdc`, `FlashSize=8M`, `PartitionScheme=default_8MB`); UARTs `Serial` and `Serial1`, RS485 enable pin `Serial1: 46`; network interfaces `Wi-Fi` and `Ethernet`; time zone `STAMPLC_TZ`; automatic Ethernet `MBTCP_WIFI_ETH_AUTO`; W5500 through the ESP32 core's driver `MBETH_ESP_SPI` and its pins |
| `resources/sources/hal/stamplc.cpp` | Hardware layer over I2C: AW9523B (inputs, relays), PI4IOE5V6408 (buttons, RGB LED), LM75B and INA226 (sensors), RX8130CE (RTC and backup charging, NTP sync over Wi-Fi or Ethernet), DS18B20 on PORT.C, Unit ToF (VL53L0X) and Unit ENV-III (SHT30, QMP6988) on PORT.A detected automatically, ST7789V2 status display (M5GFX) with the RUN/STOP state and a selectable bottom line; secure OTA over Wi-Fi or Ethernet (Wi-Fi password, or `MBTCP_UPLOAD_PWD` on Ethernet projects; own protocol: challenge-response, encrypted transfer, SHA-256 check; only in STOP); status page in the browser over Wi-Fi or Ethernet (HTTP port 80, `/` and `/estado.json`; RUN/STOP, RTC setting, program upload and Wi-Fi network setup with the Wi-Fi password through `/reto`, `/mando`, `/fwinicio`, `POST /firmware` and `/red`; network stored in NVS, A + C rescue at power-up; own access point `StamPLC-XXXX` at 192.168.4.1 with B at power-up or after 5 min without a network, `/redes` scan); RS485 pins of `Serial1`; W5500 on the StamPLC-Bus through the ESP32 core's ETH driver (software reset at start-up, GPIO interrupt service installed from core 0); USB writes never wait (`Serial.setTxTimeoutMs(0)`), so a message with nobody reading the port cannot stop the PLC; Wi-Fi without power saving (`WiFi.setSleep(false)`) |
| `src/backend/shared/packages/arduino-dependencies.ts` | Adds `M5GFX@0.3.1` and `VL53L0X@1.3.1` to the libraries the editor installs at startup, and the StamPLC core `esp32:esp32` 3.3.10 when no esp32 core is installed (the board comes from `hals.json`, so no package brings it). A pinned library counts as installed only with that version in the editor's own folder: before, any copy of the same name in the Arduino IDE sketchbook was taken for it, and an old M5GFX there (legacy I2C driver) made the firmware abort at start-up with `i2c: CONFLICT! driver_ng is not allowed to be used with this old driver` |
| `resources/sources/Baremetal/modbus_tcp.h` | Board option `MBTCP_WIFI_ETH_AUTO`: builds Wi-Fi and the WIZnet Ethernet library together (generic boards only), or Wi-Fi and the ESP32 core's ETH driver with `MBETH_ESP_SPI` |
| `resources/sources/Baremetal/modbus_tcp.cpp` | With `MBETH_ESP_SPI` and Ethernet: the SPI module (W5500) through the ESP32 core's ETH driver (no INT pin, shared Arduino SPI bus), and the same Modbus server as the ESP32 boards with their own Ethernet. With `MBTCP_WIFI_ETH_AUTO`: at start-up use the SPI Ethernet module if it has a cable, otherwise Wi-Fi; the Modbus TCP server listens on the one chosen. With `MBETH_ESP_SPI` the module goes through the ETH driver (stopped if Wi-Fi is used) and one `WiFiServer` listens on either network. Fix for any ESP32 board with an SPI Ethernet module: with no MAC in the project, use one derived from the chip's factory MAC instead of an invalid one (with which DHCP never answers). Weak hook `mbtcp_wifi_begin_override()`: a board can start Wi-Fi with a network it stores itself (the StamPLC's web page); other boards keep the compiled network |
| `tools/stamplc/set_network.py` | Sets the project's network (Wi-Fi or Ethernet, DHCP or fixed address, upload password on Ethernet) in `devices/configuration.json` |
| `tools/stamplc/set_pins_gui.py` | Window (tkinter, Spanish/English) for `set_pins.py`: choose the project folder, see the changes, write, check |
| `tools/stamplc/set_pins.py` | Writes the full StamPLC pin mapping into a project (`devices/pin-mapping.json`), keeping its aliases and the other boards' rows, then checks it with `list_io.py` |
| `tools/stamplc/upload_ota.py` | Uploads the compiled program over the network (OTA, Wi-Fi or Ethernet): stops the PLC over Modbus TCP, sends the firmware encrypted and authenticated, waits for the restart |
| `tools/stamplc/set_rtc_time.py` | Sets the RTC from a computer over Modbus TCP |
| `src/backend/shared/hardware/board-info-resolver.ts` | Passes `defaultSerial`, `platformOptions`, `networkInterfaces`, `serialPorts` and `rs485FixedPins` from `hals.json` boards to the build |
| `src/backend/editor/hardware/hardware-module.ts`, `types.ts` | Forward the same fields to the editor screens (board list), and the board's `capabilities` from `hals.json`, so the editor offers what the board declares: TCP/IP for Remote Devices (`modbusTcpMaster`) and only the debugger transports in `debuggerTransports` (before, the screens used the compiler preset alone and offered RTU only) |
| `src/middleware/shared/utils/modbus-server-profile/resolve.ts` | A board that declares `networkInterfaces` gets Modbus TCP even without a VPP network screen |
| `src/backend/editor/compiler/compiler-module.ts` | Fix: FQBN options joined with `,` instead of `:` (reported upstream as [#1378](https://github.com/Autonomy-Logic/openplc-editor/issues/1378)) |

## Tested with

- OpenPLC Editor 4.4.2 (run from source)
- Arduino core `esp32:esp32` 3.3.10
- M5GFX 0.3.1
- Fedora Linux 45 (x64)
- Windows 11 x64 (installer from the Releases page)

## License

GPL-3.0, same as OpenPLC Editor.
