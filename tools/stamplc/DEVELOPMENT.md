# StamPLC support: development notes

Working notes for whoever continues the M5Stack StamPLC support in this fork (branch
`stamplc`). User documentation is in [`STAMPLC.md`](../../STAMPLC.md); this file is about
*how* the work is done and what is already taken.

## Rules of the work

1. **One module at a time.** Most changes touch `resources/sources/hal/stamplc.cpp`. Finish a
   module (tested, committed, pushed) before starting the next one, so every change starts
   from the pushed branch.
2. **The pushed branch is the source of truth.** Start each module from a fresh clone or
   `git pull`, read the HAL and `STAMPLC.md` as they are, not as remembered.
3. **Only tested work is pushed.** Each module is tried on the board (screen, Modbus, unplug /
   replug where it applies) before the commit. Docs mark untested features as "to test".
4. **For everybody, not one installation.** Nothing may depend on a particular network, NAS,
   router or Wi-Fi. Defaults must work out of the box; options go in the board's `define`
   list in `hals.json` or in the project.
5. **Never block the PLC scan.** The scan runs on core 1. Anything slow (sensors, network,
   display, OTA) runs non-blocking or in its own FreeRTOS task on core 0. **Nothing in the
   scan may wait for something external (USB, network, I2C bus, another task) without a
   short time limit, even if it normally takes microseconds**; what has no such limit goes
   to core 0. Seen with debug prints in the Modbus master: with nobody reading the USB port
   each write waited, one request every 4 s, then no answer at all once the monitor closed.
   Limits in place: USB writes never wait (`Serial.setTxTimeoutMs(0)` in `hardwareInit()`;
   the core default is up to 20 × 100 ms per write, `HWCDC.cpp`), each I2C transfer stops
   after 50 ms (`Wire` default, `Wire.cpp`). Check with `STAMPLC_CYCLE_STATS 1`: `max` and
   `long` show any wait.
6. **Optional hardware costs nothing when absent:** detected automatically when it is safe
   (I2C on PORT.A), or compiled in only when its pin-mapping rows exist (PORT.C, which drives
   a pin high), and always with a `STAMPLC_NO_*` switch (0/1 in `hals.json`) to leave it out.
7. **No secrets in the fork.** The Wi-Fi password lives only in the private project
   (`devices/configuration.json`) and in the firmware built from it.
8. **English for everything.** Code, comments, messages, web page, display, docs and commit
   messages are in English, so anyone can read them and the browser can translate them. The
   pin tools keep a Spanish option (`--lang es`). Internal names that the page, the firmware
   and the tools share (`/estado.json`, `/mando`, error codes such as `clave`) stay as they
   are: renaming them would break the tools for nothing.

Changes are usually delivered as one-shot Python patch scripts (exact-text anchors, refuse to
apply twice) that are run on the fork and then committed; the scripts themselves are not
committed. Tools meant for users go in `tools/stamplc/` and are committed.

## Build, upload, restart

| Change | What to do |
|---|---|
| `resources/sources/hal/stamplc.cpp` | Nothing: the editor copies it at every compile |
| `src/backend/shared/firmware/hals.json` | Restart `npm run dev` (it is bundled at start) |
| Library list (`arduino-dependencies.ts`) | Installed at editor start (and the esp32 core 3.3.10 when missing); meanwhile `arduino-cli lib install Name@ver` |

Upload: from the editor over USB, or over the network (Wi-Fi or Ethernet) with
`tools/stamplc/upload_ota.py IP PROJECT`
once the firmware has OTA. Command-line build and upload with the editor's own tools:

```bash
CLI=~/Proyectos/openplc-editor/resources/bin/linux/x64/arduino-cli
CFG=~/.config/open-plc-editor/User/arduino-cli.yaml
FQBN=esp32:esp32:esp32s3:CDCOnBoot=cdc,USBMode=hwcdc,FlashSize=8M,PartitionScheme=default_8MB
$CLI --config-file $CFG compile --upload -p /dev/ttyACM0 --fqbn $FQBN <sketch-folder>
$CLI --config-file $CFG monitor -p /dev/ttyACM0 -c baudrate=115200
```

A test sketch uploaded this way replaces the PLC firmware: upload the project again by USB
afterwards (OTA needs the PLC firmware).

Toolchain: ESP32 core 3.3.10, libraries `Ethernet@2.0.2`, `OneWire`, `DallasTemperature`,
`M5GFX@0.3.1`, `VL53L0X@1.3.1` (Pololu), `Update`/`WiFi` from the core.
Firmware size with everything: about 1.11 MB of 3.3 MB (`default_8MB`, two OTA slots).

## How the HAL and the runtime fit

- **Tasks:** PLC scan on core 1 (`updateInputBuffers` → program → `updateOutputBuffers`);
  display (`stamplc_lcd`), OTA server (`stamplc_ota`), status web page (`stamplc_web`) and
  PORT.A sensors (`stamplc_porta`) on core 0, priority 1. Values cross between tasks as `volatile` globals.
- **Buses:** internal I2C `Wire` (SDA G13, SCL G15; AW9523B 0x59, PI4IOE5V6408 0x43, LM75B
  0x48, INA226 0x40, RX8130CE 0x32), PORT.A I2C `Wire1` (SDA G2, SCL G1), SPI shared by the
  display and the W5500 (SCK G7, MOSI G8, MISO G9; display CS G12, W5500 CS G11; the
  display task pushes the frame itself and redraws within 50 ms of an IN/OUT change, see
  `displayDirect()`; the W5500, on the ESP32 ETH driver, and the display share the
  Arduino SPI bus lock),
  1-Wire on G5 (optionally powered from G4), read by the `stamplc_ds` task on core 0,
  RS485 on
  `Serial1` (RX G39, TX G0, DE G46). Shared reset G3 (expanders + display), pulsed by the HAL.
- **Buffers:** in `hardwareInit` the `int_input[]` / `bool_input[][]` pointers exist only for
  located variables the program declares; `mapEmptyBuffers` fills the rest (pin-mapping rows,
  for Modbus) afterwards. Never decide anything from them in `hardwareInit`.
  The tables are **sized from the project** (`MAX_*` in the generated `defines.h`; the 32/56
  in `openplc.h` are only defaults) and can have size 0, so an address without a row may be
  outside the table. Never index them directly: use `setInputBit`, `setInputWord`,
  `outputWord` and `plcOutput`, which check the size and `nullptr`.
- **PORT.A sensors:** one function per sensor (`tofPoll`, `envPoll`), called in turn every
  10 ms by the same task. They must not wait: start the measurement, return, read it on a later
  call (a wait in one delays the other). The ENV-III is driven without a library; its pressure
  formula comes from M5Unit-ENV (MIT, notice in the HAL).
- **Pin mapping:** `NUM_ANALOG_INPUT` etc. are **row counts**, and the editor assigns addresses
  **in row order**: deleting a row moves the ones below it up. `PINMASK_DIN` / `PINMASK_AIN`
  carry the pin numbers in the same order. The optional sensors are found by pin number at
  compile time (`stamplcPinRow`, `ROW_*`) and written with `setInputBitRow` /
  `setInputWordRow`, so each value follows its row; do the same for new ones. The basic rows
  and the outputs use fixed addresses.
- **RUN/STOP:** owned by the runtime (FC 0x46 status, FC 0x4B set). In STOP every output,
  coil and `%QW` is set to 0 **every scan**, so outputs cannot carry commands in STOP; the
  RTC set (`%QW0/1`) and the display page (`%QW2`) only work in RUN. Modbus success byte for
  the OpenPLC function codes is `0x7E`.
- **OTA:** own protocol on TCP 3232, only in STOP. Password `STAMPLC_OTA_PWD`: `MBTCP_PWD` on
  Wi-Fi projects, `MBTCP_UPLOAD_PWD` on Ethernet projects (the editor emits it from
  `network.upload_password`, Ethernet branch of `modbus-defines.ts`). On Wi-Fi in the
  `stamplc_ota` task; on Ethernet from `updateOutputBuffers()` (`otaEthPoll()`: the PLC task
  owns the W5500; `g_ota_tick` pushes the display frame during the session). The protocol is described in
  the HAL. Crypto (SHA-256, HMAC, PBKDF2) is implemented in the HAL because the mbedTLS API
  changes between core versions; keep it byte-compatible with `upload_ota.py`.
- **Key K:** `otaKeyTask` derives it at start-up on core 0 (PBKDF2, about a second), so it
  is never derived inside the PLC scan; `otaKeyWait(ms)` waits for it (the web task 3 s,
  the PLC task 0 ms: it answers `espera`).
- **Minimal page over Ethernet** (`STAMPLC_WEB_ETH`: OTA and W5500): `webEthPoll()` from
  `updateOutputBuffers()`, only with Ethernet in use. Never waits: each scan it reads at most
  256 bytes and answers when the headers are complete; bytes read past them are handed to
  `webFwData` through `WebEthClient`. Unfinished request: closed after 2 s; in RUN the
  socket is closed with `setConnectionTimeout(20)` instead of waiting up to 1 s. The page
  is `WEB_MIN_A` + `WEB_JS` + `WEB_MIN_B` (about 8 KB); `WEB_JS` (crypto, `cmd`, `fwup`) is
  shared with the Wi-Fi page (`WEB_PAGE_A` + `WEB_JS` + `WEB_PAGE_B`, sent by
  `webSendParts`). The handlers are templates on the client type.
- **Web RUN/STOP and clock:** `GET /reto` returns the OTA salt and a 16-byte nonce (one use,
  30 s); `GET /mando?c=run|stop|hora[&v=VALUE]&n=NONCE&t=HMAC(K, "WEB" | nonce | command)`
  with the OTA key K, where command is `c`, or `c:v` with a value (`hora:` + seconds since
  2000-01-01 local time). The RTC is written by the PLC task (`applyWebRtcSet()` in
  `updateOutputBuffers()`), which owns the I2C bus.
- **Web program upload:** `GET /fwinicio?s=SIZE&h=SHA256&n=NONCE&t=HMAC(K, "WEB" | nonce |
  "fw:SIZE:sha256hex")` checks the signature and STOP and calls `Update.begin`; then
  `POST /firmware` (within 30 s) carries exactly SIZE bytes encrypted like the OTA (stream
  `HMAC(Ke, n BE32)`, `Ke = HMAC(K, "WENC" | nonce)`); SHA-256 checked before
  `Update.end`, then restart. The page encrypts in JavaScript (about 1 s for 1.1 MB on a PC).
- **Web network setup:** `GET /red?sh=SSIDHEX&pe=PWDENC&d=0|1&ip=&gw=&mk=&dn=&n=&t=`, signed
  text `red:sh:pe:d:ip:gw:mk:dn`; the password is XORed with `HMAC(Kn, i BE32)`,
  `Kn = HMAC(K, "WNET" | nonce)`, empty = keep the current one. Stored in NVS namespace
  `stamplc_net` as `new` (to try) and `cfg` (confirmed), with a hash of the project network.
  `modbus_tcp.cpp` calls the weak `mbtcp_wifi_begin_override()`; the HAL's version
  (`netCfgBegin()`) takes `new` (erasing it first, so a restart or power cut goes back) or
  `cfg`, drops both when the project hash changes. Any HTTP request confirms `new`
  (`netCfgConfirm()`); none in 3 min restarts (`netCfgWatch()`). Power-up buttons in
  `hardwareInit()` (`netCfgRescueCheck()`): within the first 3 s, A + C (rescue, LED red) or
  B alone (own access point, LED blue) held 1 s in a row, read every 50 ms; no button in
  the first 500 ms ends the wait. Reading the buttons once right after enabling their
  pull-ups read them as pressed and erased the network on every boot; requiring the
  same reading for 2 s from the first one made B nearly impossible to catch.
  `/mando?c=redproy` erases it from the page. Saving and erasing need STOP.
- **Own access point:** `apWatch()` in the web task: `WIFI_AP_STA` with
  `softAP("StamPLC-XXXX", MBTCP_PWD)` when B was held at power-up (read with the A + C
  rescue, started once the network has started) or after 5 min without STA; switched off 15 min
  after it started if STA is connected. The web server listens while STA or the AP is up;
  `netCfgConfirm()` only counts requests whose `client.localIP()` is the STA address. The
  display shows `AP` and the AP address when STA is down. `/redes` returns
  `WiFi.scanNetworks()` as JSON; the page shows the networks as buttons (a `<datalist>`
  does not open its full list on Android).
  Shares the OTA failure counter and lockout. The page's JavaScript SHA-256/HMAC/PBKDF2 must
  give the same results as the HAL's (checked against Python's `hashlib`).

## Addresses: used and reserved

Addresses with all the rows present; those of the optional sensors (pins 26–28, 36–39, 43)
depend on which rows the project has, the pin number does not.

Modbus offsets are the same numbers: discrete input = byte × 8 + bit (`%IX1.7` → 15),
input register / holding register = word number.

`tools/stamplc/list_io.py PROJECT` prints this table for a given project and checks it against
what the HAL expects (basic rows by position, optional rows by pin). Its `BASICAS` and
`OPCIONALES` lists must be kept in step with the HAL when a signal is added, and so must
`FILAS` in `tools/stamplc/set_pins.py`, which writes the whole table into a project. The
signal texts are in Spanish and English (`BASICAS`/`OPCIONALES` carry both, messages in `T`).

| Address | Pin label | Content | Status |
|---|---|---|---|
| `%IX0.0`–`%IX0.7` | 0–7 | Inputs 1–8 | used |
| `%IX1.0`–`%IX1.2` | 20–22 | Buttons A, B, C | used |
| `%IX1.3` | 23 | RTC valid | used |
| `%IX1.4` | 24 | RTC backup battery low | used |
| `%IX1.5` | 25 | NTP synced | used |
| `%IX1.6` | 26 | DS18B20 OK (enables the probe) | used |
| `%IX1.7` | 27 | Unit ToF OK | used |
| `%IX2.0` | 28 | ENV-III OK | used |
| `%QX0.0`–`%QX0.3` | 10–13 | Relays 1–4 | used |
| `%QX0.4`–`%QX0.6` | 14–16 | RGB LED | used |
| `%QX0.7` | 17 | Display off | used |
| `%IW0` | 30 | Board temperature, 0.1 °C | used |
| `%IW1` | 31 | Supply voltage, mV | used |
| `%IW2` | 32 | IO socket current, mA | used |
| `%IW3` | 33 | RTC time HHMM | used |
| `%IW4` | 34 | Weekday 1–7 | used |
| `%IW5` | 35 | Wi-Fi RSSI, dBm | used |
| `%IW6` | 36 | DS18B20 temperature, 0.1 °C (enables the probe) | used |
| `%IW7` | 37 | Unit ToF distance, mm (−1 no target) | used |
| `%IW8`–`%IW10` | 38, 39, 43 | ENV-III temperature 0.1 °C, humidity 0.1 %, pressure 0.1 hPa (absolute) | used |
| `%QW0`–`%QW1` | 40–41 | RTC set (seconds since 2000, local) | used |
| `%QW2` | 42 | Display page: 0 auto, 1 board, 2 DS18B20, 3 ToF, 4 ENV-III | used |

Pin labels must be unique across all types: the ENV-III analog rows cannot use 40–42 (taken
by the analog outputs), hence 38, 39 and 43. Next free: `%IX2.1`, `%IW11`, `%QW3`.

## Options (`define` list in `hals.json`)

`STAMPLC_TZ` (POSIX time zone), `MBTCP_WIFI_ETH_AUTO` (Ethernet if the W5500 has a cable),
`STAMPLC_NTP_SERVER1` / `STAMPLC_NTP_SERVER2` (after the gateway; default `pool.ntp.org`,
`time.google.com`), `STAMPLC_1WIRE_PIN` (5) / `STAMPLC_1WIRE_PWR_PIN` (`-1` = no pin
powers the probe; `4` = G4 driven high to power it),
`MBETH_ESP_SPI` and its pins (W5500 on the ESP32 ETH driver; Ethernet without it is a
compile error). Switches written as `"NAME 0"` (all at 0): `STAMPLC_NO_DISPLAY`,
`STAMPLC_NO_OTA`, `STAMPLC_NO_TOF`, `STAMPLC_NO_ENV3`, `STAMPLC_NO_WEB`, `STAMPLC_CYCLE_STATS`
(+ `STAMPLC_CYCLE_LONG_MS`, 25). The HAL turns each into `STAMPLC_OPT_*` with
`defined(X) && ((X + 0) || (0 - X - 1 == 1))`: 1 = on, 0 = off, no value = on (older lines).

## Pending

- CAN, microSD.

## Last state

Last module: Modbus TCP server fix (`modbus_tcp.cpp`, shared runtime code). The StamPLC
defines no `BOARD_ESP32`, so `handle_tcp()` took the generic branch, which keeps the accepted
client in a local `WiFiClient`; it is destroyed when the function returns, which closes the
socket. A client that connects and sends its request later, as any polling SCADA does, was
disconnected unanswered, and the next client could be lost too. QModbus and the phone app
send at once, which is why it went unnoticed. Now, on `ARDUINO_ARCH_ESP32` with
`MBTCP_WIFI`, the multi-client table (`MAX_SRV_CLIENTS` = 3, `hasClient()` + `available()`)
is used, as on `BOARD_ESP32`; the same server serves the automatic Ethernet route. The
ESP32 core 3.3.10 (`NetworkServer`, `NetworkClient`) was checked and is not the cause.
Tested on the board over Wi-Fi and over Ethernet (W5500, same fixed address): a request
sent 1 s after connecting is answered, repeated requests are answered, and FUXA (Docker on
a NAS, polling every 500 ms) reads IN1 (1 pressed, 0 released). Any ESP32 board without
`BOARD_ESP32` had the same fault.

Second fix, found with the first one in place: a slot whose peer had closed (EOF) is no
longer `connected()`, but its socket stayed open until a new client reused the slot, so the
peer never saw the close. FUXA waits for it when it restarts its connection (after saving its
project) and hung there. Now, on `ARDUINO_ARCH_ESP32`, every slot that is not `connected()`
is stopped before the table is served (`stop()` on an empty slot does nothing). Tested on the
board over Wi-Fi and over Ethernet: the close is answered at once (no 5 s wait in the test
client), and FUXA keeps reading IN1 and RELE1 (coil 0) after saving its project.

Before that: English everywhere, stage 3: the comments of `stamplc.cpp` (398, each on its own
line, so the file keeps its 3184 lines) and the docstrings and comments of `set_pins.py`,
`set_pins_gui.py` and `list_io.py`. Checked that only comments changed: both versions of
`stamplc.cpp` with the comments stripped by the compiler (`gcc -fpreprocessed -dD -E`) are
identical. Tested on the board: build, upload, RUN, web page. With this, English everywhere
is done (rule 8).

Before that: English everywhere, stage 2: default pin aliases in English in `set_pins.py`
(`RELAY1`…`RELAY4`, `LED_RED`/`GREEN`/`BLUE`, `DISPLAY_OFF`, `RTC_BATT_LOW`, `BOARD_TEMP`,
`CURRENT_MA`, `TIME_HHMM`, `WEEKDAY`, `DISPLAY_PAGE`). `set_pins.py` keeps the aliases a
project already has (by pin number), so existing projects keep theirs. The network tools
(`set_network.py`, `upload_ota.py`, `set_rtc_time.py`) were already in English; `set_pins`
and `list_io` keep `--lang es|en`. Tested on a copy of a project with its aliases removed.

Before that: English everywhere, stage 1: status page, display, USB messages and the
pin-mapping build errors of `stamplc.cpp`, only text for people. Internal names stay (URLs
such as `/estado.json`, `/mando`, JSON keys and error codes such as `clave`, `ocupado`), so
the tools keep working. The page uses a decimal point and English day names; the browser's
file picker, whose text follows the browser language, is replaced by our own *Choose file*
button over a hidden `<input type="file">`. Tested on the board: display (`20:50 Mon`), the
three tabs, file chosen, *Set time* answered *Time set: 21:05*. Still in Spanish: the pin
aliases (`RELE1`, `TEMP_PLACA`…), the tools' messages and the code comments (stages 2 and 3).

Before that: Modbus RTU master over RS485, tested on the board; no code change. Remote
device on RTU (Serial1 = PWR-485, RX G39, TX G0, DE G46), 38400 8N1, slave ID 1, timeout
1000 ms, same IO groups as the TCP test. The Modbus server of the test project was on
"Modbus RTU and TCP" on Serial1 at 9600: it had to go to TCP only, since master and server
cannot share the bus. Slave: CoreS3 with `emelianov/modbus-esp8266` (`ModbusRTU` on
`Serial1`, RX G18, TX G17 on PORT.C), TTL-RS485 module with automatic direction powered at
3.3 V from an external supply with common GND, A to A and B to B; the display is drawn by a
task on core 0 from a copy of the values, and `loop()` serves only Modbus and touch. 22
requests per second (two groups at 100 ms, two at 1000 ms), last answer 30-40 ms old, inputs
and outputs both ways at once.

Before that: no waits in the scan, and Wi-Fi without modem sleep, both in `hardwareInit()`.
(1) `Serial.setTxTimeoutMs(0)`: the HAL already printed from the scan (I2C read failures,
`[CICLO]`), and with the cable in and no monitor each print could wait up to about 2 s.
Tested with `STAMPLC_CYCLE_STATS 1` and the monitor closed: scan 20 ms average, 24-26 ms max,
buttons and relays at once; the debugger (Connect) works over the same USB. (2)
`WiFi.setSleep(false)`: the runtime turns modem sleep off only for `BOARD_ESP32` boards with
the TCP master, and the StamPLC defines no `BOARD_ESP32`, so on Wi-Fi the radio dozed between
beacons. The core stores the setting before the station starts and applies it at every
station start (`STA.cpp`). Measured from the PC to the board on Wi-Fi (-70 dBm), 20 pings:
before 4/118/336 ms (min/avg/max), after 4/9/21 ms; the status page shows an input change in
about 0.3-0.5 s (one 250 ms refresh plus the answer).

Before that: first install on a clean Windows 11 PC, and two fixes it showed in
`arduino-dependencies.ts`. (1) No esp32 core: the editor installs board cores only with
packages, and the StamPLC comes from `hals.json`; the startup check now installs
`esp32:esp32@3.3.10` (Espressif index URL) when no esp32 core is installed, keeping any
installed version. (2) Firmware aborting at start-up (`i2c: CONFLICT! driver_ng is not
allowed to be used with this old driver`): the startup check counted a library as present by
name, also in the Arduino IDE sketchbook (`ide`), so an old M5GFX there stood in for
`M5GFX@0.3.1`, which was never installed, and the build used the old one. A pinned
`Name@version` now counts only with that version in the editor's folder (`user`). Tests in
`arduino-dependencies.test.ts` (26 pass). Tested on Windows with a build from a test branch
(tag `stamplc-v1-prueba3`): no esp32 core, no editor M5GFX and M5GFX 0.1.17 in
`Documents\Arduino\libraries`; the editor installed the core and M5GFX 0.3.1 in about
5 minutes, the build waited for it, used `…\arduino\user\libraries\M5GFX` 0.3.1 (the
sketchbook copy listed as not used) and the board started in RUN. Also seen there: the COM
port is `COMx (ESP32 Family Device)` or `COMx (Microsoft)` with no driver, and the editor
connects to the running firmware over it (`Disconnect`, GPLv3); the Board Package Manager is not in the Windows
File menu (upstream, `menu.ts`); the data folder `%APPDATA%\open-plc-editor` is shared with
the official editor.

Before that: Modbus TCP master (Remote Devices) and the board capabilities. The editor did
not forward the `capabilities` of `hals.json` boards to its screens
(`getAvailableBoards` in `hardware-module.ts`, `BoardInfoSchema` in `types.ts`), so the
Remote Device form used the compiler preset and offered RTU only. Now they are forwarded
and merged over the preset by `resolveTargetCapabilities`: the StamPLC offers TCP/IP, and
the debugger only `modbus-serial`, which is what the backend already used. Simulator,
Runtime v3 and v4 unchanged (their declared capabilities equal their presets). No change
in the runtime: `modbus_master*.cpp` and `baremetal_net.cpp` work as they are.
Tested on the board with a CoreS3 slave (PlatformIO, `emelianov/modbus-esp8266`) on Wi-Fi
and the StamPLC on Ethernet: discrete inputs (FC 2), coils (FC 15), input register (FC 4)
and holding register (FC 6); groups at 100 ms and 1000 ms, timeout 1000 ms. Measured with
temporary prints: about 11 requests per second, all answered, 50-70 ms on average, peaks
up to about 1 s from the slave's Wi-Fi. A first failure (`timeout`, no SYN-ACK) was the
test network's Wi-Fi client isolation, not the code; documented in `STAMPLC.md`.

Before that: tested on the board: automatic mode with the W5500 removed (power off) goes
straight to Wi-Fi, connected about 2 s after power-on, page fine; Ethernet-only project
started without cable (display `Eth` grey, `Sin cable`, RUN), cable plugged in without a
restart: `Eth` green with .250 about 2 s later, page fine.

Last module: `tools/stamplc/set_pins_gui.py` and languages. `set_pins.py` split into
`cargar()`, `resumen()`, `escribir()`, `comprobar()` so the window runs the same code;
`list_io.py` gives `informe()` (text) and both take `--lang es|en` (default `STAMPLC_LANG`,
then `LANG`). The window (tkinter) chooses the folder, shows the summary, writes after a
confirmation and shows the `list_io` table; language and last folder in
`~/.config/stamplc-tools.json`. Spanish output of `list_io.py` unchanged (checked on six
test projects with every warning); same file written in both languages. Tested on the
computer: the window in English on a new project, 39 rows, no warnings.

Before that: `tools/stamplc/set_pins.py`. Writes the 39 rows (basic by position, optional by
pin) under the `M5Stack StamPLC` key of `devices/pin-mapping.json` (per-board dict; a legacy
flat list is keyed under the project's board), addresses computed by position, aliases kept
by (type, pin), unknown rows dropped and listed, other boards untouched, same layout as the
editor (2 spaces); asks before writing, then runs `list_io.py`. Tested: a new project (board
*OpenPLC Simulator*, warned) got the 39 rows, `list_io.py` without warnings, and the editor
showed them all with their aliases after choosing M5Stack StamPLC.

Before that: W5500 through the ESP32 core's ETH driver, stage 3 (cleanup). Removed from the
HAL everything under `STAMPLC_W5500` / `STAMPLC_WEB_ETH` (WIZnet library: minimal page and
`webEthPoll`, `otaEthPoll`, NTP over the W5500, link polling and frame pushed from the PLC
task, `g_ota_tick`, `g_web_wait_ms`); the display task always draws and pushes. `#error` if
Ethernet is used without `MBETH_ESP_SPI`. Build switches 0/1 in `hals.json` (see Options),
with the new optional scan measure `STAMPLC_CYCLE_STATS`. Tested on the board: compile, Wi-Fi
project without cable (display, page, STOP/RUN) and with cable (`Eth`, page without the
Wi-Fi tab, STOP/RUN). Measured over Ethernet: `/estado.json` answers in 50-90 ms.
Then: the page asks for `/estado.json` every 250 ms instead of 500 ms. Measured on the
board over Ethernet (Chrome HAR, 41 requests): one every 303-346 ms, answer 51-93 ms, none
lost.

Before that: status page with tabs (*Estado*, *Control*, *Red Wi-Fi*) and responsive layout.
Only the HTML, CSS and JavaScript of `WEB_PAGE_A`/`WEB_PAGE_B` change: `<nav>` with three
buttons, each group of sections in a `.pane` (`p_est`, `p_ctl`, `p_red`); `tab()` shows one
and keeps it in `localStorage` (`stamplc_tab`, in try/catch); `nored()` hides the Wi-Fi tab
when `/estado.json` carries `eth`. CSS: from 760 px wide the *Estado* pane uses two columns
(`columns:2`); up to 420 px smaller dots so the 8 inputs fit in one row. Nothing changes on
the board side (same requests, same JSON). Tested on the board (Wi-Fi project): phone and
PC, the three tabs, STOP and RUN from *Control*. Then: active inputs in bright green
(`#2ee82e`) and `/estado.json` every 500 ms instead of 1 s, chained with `setTimeout`
after each answer so requests never pile up; tested on the board.

Before that: W5500 through the ESP32 core's ETH driver, stage 2 (automatic mode).
With `MBTCP_WIFI` + `MBTCP_WIFI_ETH_AUTO` + `MBETH_ESP_SPI`, `modbus_tcp.h` defines
`MBTCP_AUTO_ETH_IDF` instead of `MBTCP_AUTO_ETH` (WIZnet): `mbtcp_try_eth_idf()` starts ETH
as the Ethernet route does, waits for the link (`MBTCP_AUTO_ETH_LINK_MS`, 5000) and an
address (`MBTCP_AUTO_ETH_DHCP_MS`, 10000); on success `mbtcp_on_ethernet`, otherwise
`ETH.end()` and Wi-Fi as before. One `WiFiServer` (lwIP) serves Modbus on either netif, so
`handle_tcp()` is unchanged; `link_up()` follows `mbtcp_on_ethernet`. HAL: `STAMPLC_ETH_IDF`
now also in the automatic mode, so `STAMPLC_W5500` is no longer compiled for the StamPLC;
`netUp()`, the NTP gateway, the display and `/estado.json` choose ETH or Wi-Fi with
`netIsEthernet()`; `"eth":2` = Wi-Fi project on Ethernet (the page hides the Wi-Fi box but
keeps the Wi-Fi password placeholder); `apWatch()` is skipped on Ethernet (it would start
the access point after 5 min with Wi-Fi "disconnected").
Tested on the board (Wi-Fi project, fixed IP .250, cable on port 3): `[NET] Ethernet: link
after 2000 ms`, display `Eth`, full page without the Wi-Fi box, STOP and upload from the
page, *Poner en hora*, `upload_ota.py` (STOP over Modbus TCP) and restart on Ethernet;
without the cable: display `Wi-Fi`, full page with the Wi-Fi box and signal, `upload_ota.py`
over Wi-Fi and restart on Wi-Fi.

Before that: W5500 through the ESP32 core's ETH driver, stage 1 (Ethernet-only projects).
`MBETH_ESP_SPI` (+ `_CS/_SCK/_MISO/_MOSI/_IRQ/_RST`) in the board's `define` list selects, with
`MBTCP_ETHERNET`, a new runtime route: `ETH.begin(ETH_PHY_W5500, 1, CS, -1, -1, SPI)` and
`ETH.config()` in `mbconfig_ethernet_iface`, `WiFiServer` (lwIP) for Modbus as on the ESP32
RMII boards, `ETH.linkUp()` in `link_up()`; `modbus_config.h` keeps it out of `MBETH_SPI`.
Other boards do not define it. HAL: `STAMPLC_ETH_IDF`; `netUp()` (ETH or Wi-Fi has an
address) gates the OTA and web tasks and SNTP; the full web page with `"eth":1` in
`/estado.json` (the page hides the Wi-Fi box); the stored network, access point and scan
only with Wi-Fi (`STAMPLC_WEB_WIFI`). Experiment before it (ETH beside Wi-Fi, W5500 on
the router's main network, PLC scan measured from `updateOutputBuffers`): no INT pin
needed, display and W5500 share the bus, the scan unchanged at rest and at most +1.6 ms
with the page refreshing; the W5500 task has no core affinity.
Boot loop after every software restart (OTA, USB upload), not after power-on or the
reset button: `Stack canary watchpoint triggered (ipc1)`, decoded to `ipc_task` ->
`gpio_isr_register_on_core_static` -> `esp_intr_alloc` -> `malloc` interrupted. ETH.begin()
installs the GPIO ISR service, which ESP-IDF always does through the ipc task of the
calling core (core 1, tiny stack); after a software restart the USB is still connected
and its interrupts (core 1) arrive at once. Fix: `gpioIsrInstallCore0()` installs it from
a core-0 task first (ETH then gets `ESP_ERR_INVALID_STATE`, which it accepts; the log
shows `GPIO isr service already installed`). The HAL also soft-resets the W5500 (MR.RST)
before the runtime starts it, since the chip keeps its state across ESP32 resets.
Tested on the board (Ethernet-only, fixed IP .250, port 3): display `Eth`, full page,
STOP/RUN and upload from the page with the upload password, `upload_ota.py` (STOP over
Modbus TCP), restart after uploads without loop, NTP (`%IX1.5` = 1), fast display; Wi-Fi
project afterwards: full page with the Wi-Fi box, STOP and upload from the page.

Before that: the DS18B20 in its own task (`dsTask`, core 0). Measured from the PLC task
(time between `updateOutputBuffers` calls, 20 ms scan): before, without the probe, one
scan of ~176 ms every 5 s (`DallasTemperature::begin()` retries 3 times with 50 ms
delays when it finds nothing) and, with the probe, one of ~54 ms every second
(`getTempCByIndex` searches the bus again on every read). Now the task checks the bus
with `OneWire::reset()` (1 ms) before calling the library, keeps the address and reads
it with `getTempC(addr)`; the PLC only copies `g_ds_ok` / `g_ds_temp_dc`. Tested on the
board: longest scan 24 ms with and without the probe, readings shown, probe found again
within 5 s after reconnecting it.

Before that: minimal page over Ethernet (password, RUN, STOP, *Subir programa*). The key
is now derived at start-up (`otaKeyTask`). Tested on the board, W5500 on router port 3:
Wi-Fi project started on Ethernet (STOP in RUN, upload from the page, wrong password
rejected, RUN); the Wi-Fi page over Wi-Fi unchanged (full page, refresh, STOP, RUN);
Ethernet project with fixed IP and upload password (compiles, STOP, upload, RUN); and the
Wi-Fi project uploaded back from the Ethernet page with the upload password.

Before that: program upload (OTA) over Ethernet. `otaEthPoll()`, called from
`updateOutputBuffers()`, does nothing unless the PLC is in STOP and Ethernet is in use;
then it listens on 3232 with an `EthernetServer` (`accept()`, because the board speaks
first) and runs the same `otaSession()`. Wi-Fi projects use the Wi-Fi password (also when
they start on Ethernet); Ethernet projects use `upload_password`, asked by
`set_network.py`, emitted as `MBTCP_UPLOAD_PWD` (test in `modbus-defines.test.ts`) and read
by `upload_ota.py`. An Ethernet build has no `otaTask` (Wi-Fi) and is about 616 KB.
Tested on the board (W5500 on router port 3, IOT_NET, .250): Wi-Fi project started on
Ethernet, upload of 1 151 776 bytes; Ethernet project with fixed IP .250 (first test of a
fixed address over Ethernet) and upload password, upload of 615 968 bytes; Wi-Fi project
on Wi-Fi again, upload of 1 151 776 bytes. Each time `OTA nn%` on the display and back in
RUN after 2.5 to 6.5 s. The editor's 46 `modbus-defines` tests pass.

Before that: the display redraws as soon as an input or a relay changes. `displayDirect()`
decides at run time: once the PLC has run a cycle (`g_plc_cycled`, set in
`updateOutputBuffers`) the network is chosen, and if it is not Ethernet nothing else uses
the W5500, so the `stamplc_lcd` task (core 0) pushes the frame itself and checks
`g_in_bits` / `g_out_p0_cache` every 50 ms (otherwise every 500 ms, as before). The PLC
task only gains the store to `g_plc_cycled`. A first version chose at build time and never
ran: `MBTCP_WIFI_ETH_AUTO` is always in the board's `define` list, so `STAMPLC_W5500` is
defined in Wi-Fi builds too. Tested on the board (started on Wi-Fi): the relay driven by a
button and its OUT mark change together. Started on Ethernet the code path is the old one
and was not retested.

Before that: the board's own Wi-Fi access point and *Buscar redes*. Tested on the board:
B held at power-up (until the LED turned blue) created `StamPLC-CE70`, the phone joined it and opened
`http://192.168.4.1/`, and *Buscar redes* listed the nearby 2.4 GHz networks as buttons.
Later tested too: with the project network switched off at the router the display went to
`Conectando...` and about 5 min later to `AP` and `192.168.4.1` (`StamPLC-CE70` on the
phone), with the PLC in RUN throughout; with the network back the board reconnected at
once, and its own Wi-Fi went off 15 min after it had started.

Before that: Wi-Fi network setup from the status page. Tested on the board: fixed IP changed
to .251 from the page and confirmed by opening it there; .252 saved and not opened went
back to .251 by itself after 3 minutes; A + C held at power-up went back to the project's
.250.

Before that: program upload from the status page (same protocol ideas as the OTA, over
HTTP). Tested on the board: uploaded the compiled `Baremetal.ino.bin` from the browser in
STOP, progress shown, the board restarted with it in RUN.

Before that: *Poner en hora* button on the status page (RTC from the browser's local time,
signed with the Wi-Fi password). Tested on the board: the RTC set to 2026-01-01 00:00 over
Modbus came back to the real time with the button.

Before that: RUN/STOP from the status page with the Wi-Fi password (challenge-response, same
key and lockout as the OTA). Tested on the board: STOP (with confirmation) and RUN from the
browser, and wrong passwords rejected until the lockout.

Before that: read-only status page in the browser (`http://IP/` and `/estado.json`), own
minimal HTTP server on port 80 in the `stamplc_web` task (core 0), only over Wi-Fi. Tested
on the board: the page loads, refreshes every second and follows the inputs, the buttons
and the relays they drive, and the ToF and ENV-III readings.

Before that: the DS18B20 is no longer powered from a GPIO by default
(`STAMPLC_1WIRE_PWR_PIN` defaults to `-1`). It is powered at 3.3 V through a regulator
from the PORT.C 5 V wire, so a forgotten setting can only leave the probe unread, never
put a GPIO against a supply. G4 powering stays available with `STAMPLC_1WIRE_PWR_PIN 4`.
Tested on the board: default with the probe on G4 (no reading, G4 not driven), default
with an external 3.3 V supply (reads), and `4` with the probe on G4 (reads).

Before that: DS18B20 with its own supply. `STAMPLC_1WIRE_PWR_PIN -1` skips driving the
power pin (`#if` in `ds18b20Init()`). Tested on the board: with `-1` and the probe still
on G4 it stops answering (`%IX1.6` = 0, so G4 is not driven); with VDD on an external
3.3 V supply and common ground it reads again (`%IX1.6` = 1, `%IW6` = 198). The pins are
documented in `STAMPLC.md` (DS18B20 section).

Before that: fixed IP over Wi-Fi, tested on the board (QModbus and an OTA upload at the
fixed address). The StamPLC defines no `BOARD_ESP32`, so `modbus_tcp.cpp` takes the
generic branch and calls `WiFi.config(ip, dns, gateway, subnet)` in the Arduino order; the
ESP32 core (3.3.10, `WiFiSTAClass::config`) sees a subnet whose first byte is not 255 and
puts the arguments back in its own order. `set_network.py` sets the four values.

Before that: optional sensor rows found by pin number, build check for the basic rows,
`list_io.py` and aliases in the docs (see `git log`). Tested on the board: all rows; DS18B20
rows removed (ToF and ENV-III followed their rows, read over Modbus); a basic row removed (the
build stops with the `StamPLC pin mapping` error); program variables bound to aliases (same
addresses in `generated.hpp`, relays follow the buttons). Everything listed as ✅ in
`STAMPLC.md` is tested on the board.

Editor behaviour worth knowing: in the variables table, the **Location** list offers pin-mapping
entries as `%IX0.0 (IN1)` and picking one stores the **address**, not the alias (by design, see
`location-dropdown-options.ts`). To store the alias, type it in the list's text box and press
**Add custom value** (the button is disabled while the box is empty; Enter may pick the
highlighted address instead). The file then reads `IN0 : BOOL AT IN1;`, and the editor resolves
it at every compile.
