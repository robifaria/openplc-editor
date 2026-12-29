# OpenPLC Editor for the M5Stack StamPLC

<p align="center">
  <img src="docs/stamplc/stamplc.jpg" width="720" alt="M5Stack StamPLC running an OpenPLC program">
</p>

<p align="center">
  <b>Program the M5Stack StamPLC like an industrial PLC.</b><br>
  Ladder, Structured Text or FBD in OpenPLC Editor, then one click to compile and upload, over USB or the network.
</p>

<p align="center">
  <a href="https://github.com/robifaria/openplc-editor/releases/latest"><b>Download for Windows or Linux</b></a>
  &nbsp;·&nbsp;
  <a href="STAMPLC.md"><b>Full guide</b></a>
  &nbsp;·&nbsp;
  <a href="https://community.m5stack.com/topic/8475/openplc-editor-for-the-stamplc-ladder-st-web-page-modbus-tcp-rtu-and-ota"><b>Forum thread</b></a>
</p>

> Unofficial work. Not affiliated with Autonomy Logic or M5Stack.

## Press a button, a relay clicks

| | |
|---|---|
| <img src="docs/stamplc/button_relay.jpg" width="420" alt="A push button on input 1 switches relay 4"> | <img src="docs/stamplc/editor_ladder.png" width="420" alt="The ladder program in OpenPLC Editor"> |
| The button on input 1 is pressed: input 1 is green and relay 4 is on, on the display and on the relay. | The program in the editor: one rung, *input 1 → relay 4*. |

## What you get

- **8 inputs, 4 relays, 3 buttons and the RGB LED** as plain PLC addresses (`%IX0.0`, `%QX0.3`…).
- **Status display**: clock, network, RUN/STOP, inputs, relays, temperature and supply.
- **Status page in the browser**, with RUN/STOP, clock setting and program upload, protected by a password.
- **Modbus TCP server** over Wi-Fi or Ethernet (W5500), and **Modbus RTU** over RS-485.
- **Modbus master**: read and write other devices (TCP or RS-485), set up in the editor's *Remote Devices*.
- **Upload over the network** (OTA), only in STOP.
- **Clock** (RTC) set automatically by NTP, and board sensors: temperature, supply voltage, current.
- **Optional sensors**, detected automatically: DS18B20 probe, Unit ToF (distance), Unit ENV-III (temperature, humidity, pressure).
- **Ready-made builds**: Windows installer and Linux AppImage, no administrator rights needed.

Everything in the list is tested on a real board; the [full guide](STAMPLC.md#what-works) has the details.

## How it fits together

```mermaid
flowchart LR
    ED["OpenPLC Editor<br/>Ladder · ST · FBD"] -- "USB or network" --> PLC["M5Stack StamPLC"]
    PLC --> IO["8 inputs · 4 relays<br/>buttons · LED · display"]
    PLC --> WEB["Web page<br/>status · RUN/STOP · upload"]
    SCADA["SCADA, HMI,<br/>phone apps"] <-- "Modbus TCP / RTU" --> PLC
    PLC <-- "Modbus master" --> RD["Other devices<br/>(TCP or RS-485)"]
    SENS["Sensors<br/>DS18B20 · ToF · ENV-III"] --> PLC
```

## The status page

| Status (Wi-Fi) | Status (Ethernet) |
|---|---|
| <img src="docs/stamplc/web_status.png" width="420" alt="Status page over Wi-Fi"> | <img src="docs/stamplc/web_status_ethernet.png" width="420" alt="Status page over Ethernet"> |
| **Control** | **Wi-Fi network** |
| <img src="docs/stamplc/web_control.png" width="420" alt="Control tab: RUN, STOP, set time, upload program"> | <img src="docs/stamplc/web_wifi.png" width="420" alt="Wi-Fi network tab"> |

Open the board's IP in any browser on the same network. It refreshes four times a second.
Over Ethernet the *Wi-Fi network* tab is not shown, because it is not needed.

## Quick start

1. **Download and install** the editor from the
   [Releases](https://github.com/robifaria/openplc-editor/releases/latest) page: the
   `Setup-x64.exe` for Windows or the `.AppImage` for Linux. The release notes explain the
   Windows "protected your PC" warning.
2. **Start it once with internet.** The first time, it installs the ESP32 core and the
   libraries in the background (a few minutes; the console says when it is done).
3. **Create a project.** In **Device → Configuration** choose **M5Stack StamPLC** and the
   board's serial port. Save and close the project.
4. **Fill in the pin mapping in one go.** From the same release, download **Source code
   (zip)** and unzip it. Then run (Python 3 with tkinter; on Windows, `python` instead of
   `python3`):

   ```bash
   python3 tools/stamplc/set_pins_gui.py
   ```

   Choose the project folder and press **Write pin mapping**. Open the project again.
5. **Draw one rung:** a contact on `IN1`, a coil on `RELAY4`. Compile and upload over USB.
6. **Press a button or switch on input 1** (5–36 V DC): relay 4 clicks, and the display shows
   both.

Next steps, in the [full guide](STAMPLC.md): the
[I/O addresses](STAMPLC.md#io-mapping),
[Modbus over Wi-Fi](STAMPLC.md#modbus-tcp-over-wi-fi) or
[Ethernet](STAMPLC.md#modbus-tcp-over-ethernet-w5500),
[the status page](STAMPLC.md#status-page-in-the-browser),
[upload over the network](STAMPLC.md#run--stop-and-upload-over-the-network-ota) and the
[Modbus master](STAMPLC.md#modbus-tcp-master-remote-devices).

---

*Below: the original README of OpenPLC Editor.*

## Open PLC Editor - IDE

![GitHub stars](https://img.shields.io/github/stars/Autonomy-Logic/openplc-editor?color=fa6470)
![GitHub issues](https://img.shields.io/github/issues/Autonomy-Logic/openplc-editor?color=d8b22d)

<p align="center">
<img alt="draft-cover" src="assets/images/github-background.png">
</p>

## Running a preview version

In order to run the development version, clone the repository, and install dependencies via `npm`, you need network access.

You'll need the following tools:

- [Git](https://git-scm.com/)
- [NodeJS](https://nodejs.org/en/download/), version `22.x`

### Step by step

- Clone the repository locally and go to the project folder.

```bash
git clone https://github.com/Autonomy-Logic/openplc-editor.git

cd openplc-editor
```

- Install the dependencies

```bash
npm install
```

`npm install` also fetches the pinned tools named in `binary-versions.json`: STruC++ (into `node_modules/strucpp`) and
the HMI widget libraries from [openplc-hmi-widgets](https://github.com/Autonomy-Logic/openplc-hmi-widgets) (into
`vendor/hmi-widgets/`, checked against the pinned SHA-256). `npm run setup:strucpp` and `npm run setup:hmi-widgets`
fetch each one again. To try a local build of openplc-hmi-widgets instead of the pinned release, point the setup at it:
`OPENPLC_HMI_WIDGETS_DIR=<openplc-hmi-widgets>/dist npm run setup:hmi-widgets`.

- Run the development script

```bash
npm run dev
```

### Running tests

```bash
npm run test         # Unit tests (Jest, with coverage)
npm run test:watch   # Unit tests in watch mode (no coverage)
npm run test:e2e     # End-to-end tests (Playwright, builds the app first)
```

## Releasing a New Version

The project uses GitHub Actions to automatically build and release new versions for all supported platforms (macOS, Windows, and Linux) in both x64 and ARM64 architectures.

### Creating a Release

To create a new release, simply create and push a new tag with the version number:

```bash
git tag v4.2.0
git push origin v4.2.0
```

This will automatically:
1. Build the application for all platforms (macOS, Windows, Linux) and architectures (x64, ARM64)
2. Sign and notarize the macOS builds
3. Create a GitHub Release with all artifacts attached
4. Generate release notes based on commits since the last release

### Version Naming

- Use semantic versioning: `vMAJOR.MINOR.PATCH` (e.g., `v4.2.0`)
- For pre-releases, add a suffix: `v4.2.0-beta`, `v4.2.0-alpha`, or `v4.2.0-rc1`
- Pre-release tags will be marked as pre-releases on GitHub

### Manual Workflow Trigger

You can also trigger the build workflow manually from the GitHub Actions tab without creating a release. This is useful for testing builds:

1. Go to Actions > Build and Release
2. Click "Run workflow"
3. Optionally specify a version number
4. Click "Run workflow"

Note: Manual triggers will build all artifacts but won't create a GitHub Release (releases are only created when pushing a tag).

## Documentation

Please go to the repository [wiki](https://github.com/Autonomy-Logic/openplc-editor/wiki) page to get instruction about the project.

## Project Management

Go to [project](https://github.com/orgs/Autonomy-Logic/projects/4) management page to see the current state of the project.

## Issues

Go to [issues](https://github.com/Autonomy-Logic/openplc-editor/issues) page to view the current state of issues in the project.

## License

The OpenPLC Editor is licensed under the GPLv3 (see [LICENSE](LICENSE)).

The baremetal runtime the editor builds into microcontroller firmware is dual-licensed: GPLv3 or a commercial licence. If you are using it in a commercial setting, you may need a commercial licence. Licences can be bought from the OpenPLC Editor (desktop or web) when you upload a program to the device.

Contributions require agreeing to the [Contributor License Agreement](CLA.md) by ticking its checkbox on the pull request; see [CONTRIBUTING.md](CONTRIBUTING.md).
