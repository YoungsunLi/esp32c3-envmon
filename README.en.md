# ESP32-C3 CO2, temperature and humidity monitor

[简体中文](README.md) · English

[![MCU: ESP32-C3](https://img.shields.io/badge/MCU-ESP32--C3-E7352C?logo=espressif&logoColor=white)](https://www.espressif.com/en/products/socs/esp32-c3)
[![ESP-IDF: v6.1.1](https://img.shields.io/badge/ESP--IDF-v6.1.1-00979D)](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32c3/index.html)
[![Home Assistant: BTHome v2 + REST](https://img.shields.io/badge/Home_Assistant-BTHome_v2_%2B_REST-0077B6?logo=homeassistant&logoColor=white)](#home-assistant)
[![License: MIT](https://img.shields.io/badge/License-MIT-4CAF50)](LICENSE)
[![CI](https://github.com/YoungsunLi/esp32c3-envmon/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/YoungsunLi/esp32c3-envmon/actions/workflows/ci.yml)
[![Latest firmware](https://img.shields.io/github/v/release/YoungsunLi/esp32c3-envmon?label=firmware)](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest)

![A breadboard monitor displaying CO₂, temperature and humidity. From left to right: SHT41, SCD30, ST7789 and an ESP32-C3 development board.](docs/breadboard.jpg)

esp32c3-envmon is open-source firmware for monitoring carbon dioxide (CO₂), temperature and relative humidity on an ESP32-C3. No cloud service required. **The display is optional.** With just the board and sensors, you can view readings in the built-in web interface or [Home Assistant](#home-assistant). The web interface also lets you view trends, calibrate sensors, set up Wi-Fi and update the firmware.

## Hardware compatibility matrix

### ESP32-C3 boards and modules

The default firmware supports boards and modules with **ESP32-C3 chip revision v0.3 or later and at least 4 MB of flash**. Use the [wiring diagram](#hardware-and-wiring) or [board.yaml](board.yaml) to check that the required GPIOs are exposed and don't conflict with onboard peripherals. The firmware drives the display pins even when no display is connected.

### Supported sensors

**One firmware image supports 15 combinations**: six standalone modules and the nine pairs below. Each SHT family counts as one option. The firmware detects replacement sensors automatically, so there's no need to reflash.

| CO₂ module | SHT4x | SHT3x | HDC1080 |
|---|:---:|:---:|:---:|
| **SCD30** | ✅ | ✅ | ✅ |
| **SCD40** | ✅ | ✅ | ✅ |
| **SCD41** | ✅ | ✅ | ✅ |

- **SHT4x**: SHT40, SHT41, SHT43 and SHT45.
- **SHT3x-DIS**: digital I²C versions of SHT30, SHT31, SHT33 and SHT35. The analog SHT3x-ARP is not supported.

The SCD30, SCD40 and SCD41 carbon dioxide sensors also measure temperature and humidity, but self-heating can affect the readings. The firmware prefers a separate temperature and humidity sensor when available. **Settings** shows which sensor is in use. For SHT sensors it shows the family name only.

### Display (optional)

Choose an ST7789 panel that supports **40 MHz 4-wire SPI writes**. Check which rows of its 240×320 display RAM are visible. The firmware uses RGB565. Select the panel size under **Settings → Display → Resolution** without restarting. The photo at the top shows a 1.69-inch 240×280 IPS display with rounded corners.

| Resolution | Visible area | Row offset (normal / rotated 180°) |
|---|---|---|
| 240×240 | First 240 rows | 0 / 80 |
| **240×280 (default)** | Middle 280 rows | 20 / 20 |
| 240×320 | All 320 rows | 0 / 0 |

- **No BLK:** leave GPIO1 unconnected. The display works, but day and night brightness controls have no effect. The backlight may stay on when the display is off.
- **No CS:** the module must be permanently selected. Leave GPIO10 unconnected and do not share this SPI bus with other devices.

## Hardware and wiring

**The sensors and display both have pins labeled SCL and SDA. Do not wire them together.** The diagram uses GPIO numbers, not physical header positions. Orange dots mark strapping pins. Module power and ground wires are omitted.

![Default wiring: sensors share GPIO3 and GPIO4. Display SCL and SDA use GPIO6 and GPIO7. BOOT uses GPIO9.](docs/wiring.svg)

1. Disconnect power before wiring. Connect all grounds together and power each module according to its specifications. The bare SHT4x chip takes at most 3.6 V.
2. **Sensors (I²C):** connect SCL to GPIO3 and SDA to GPIO4. Both sensors share these two lines. The bus runs at 100 kHz with 3.3 V logic. Check the pull-ups on each module: do not pull the bus up to 5 V.
3. **Display (optional, SPI):** connect SCL (SCK or SCLK) to GPIO6, SDA (DIN or MOSI) to GPIO7, DC (A0) to GPIO5 and RES (RST) to GPIO2. GPIO2 is a strapping pin and needs a pull-up on the board. If present, connect CS to GPIO10 and the BLK (BL) backlight control input to GPIO1 (active-high 5 kHz PWM). The default clock, data and chip select signals use the IO MUX.
4. **Button:** if your board has a BOOT button on GPIO9, use it. Otherwise wire a push button between GPIO9 and GND. The firmware enables the internal pull-up. Holding the button at reset enters download mode.

| Module | I²C address | Notes |
|---|---|---|
| SCD30 | `0x61` | Leave SEL floating or ground it. Allow up to 2 seconds after power-up and up to 150 ms for clock stretching. |
| SCD40, SCD41 | `0x62` | Choose just one of the three CO₂ modules. |
| SHT4x | `0x44`, `0x45`, `0x46` | Address depends on the part number. |
| SHT3x-DIS | `0x44`, `0x45` | Check for address conflicts with SHT4x. |
| HDC1080 | `0x40` | Fixed address. |

If you connect multiple temperature and humidity sensors, give each a unique address. The firmware probes `0x44`, `0x45`, `0x46` and `0x40` in that order. It uses the first sensor it identifies until a read fails.

## Quick start

### First installation

Connect the board with a USB data cable. Open the [web installer](https://youngsunli.github.io/esp32c3-envmon/?lang=en) in desktop Chrome or Edge, select the serial port and confirm the installation. **The web installer erases all data on the device.** Then [set up Wi-Fi](#set-up-wi-fi).

To flash manually, download `factory.bin` from the [latest release](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest), verify it against `SHA256SUMS` and write it at address `0x0`. To [update an existing device](#everyday-use), use `ota.bin` instead.

### Build from source

Follow [Espressif's getting started guide](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32c3/get-started/index.html) to install and activate ESP-IDF v6.1.1. Run these commands from the repository root, replacing `COM5` with your serial port. `sdkconfig.defaults` sets the target chip. The first build downloads managed components. You don't need `pinplan` to build the firmware.

```sh
idf.py build
idf.py -p COM5 flash monitor
```

The console uses the chip's native USB Serial/JTAG interface. If your board has multiple USB ports, use the native one to read the logs. The device prints one set of readings per second:

```text
I (1217) sensors: 27.92 C 61.6 %RH 1013 ppm
```

Both sensor types support hot swapping. The log shows `nan` until the first valid sample arrives. By default the SCD30 measures every 2 seconds and the SCD40 and SCD41 every 5 seconds. You can ignore NimBLE's `Failed to persist local IRK` message at boot: a broadcast-only device does not need to store keys.

### Set up Wi-Fi

**The setup hotspot is open and the HTTP API has no authentication. Anyone who can reach the device, including over the hotspot, can change settings and upload firmware.** Use it only on trusted networks and keep it off the public internet.

1. On first boot, if you haven't preset Wi-Fi credentials, connect your phone to `envmon-setup` and open <http://192.168.4.1/>. A square display may crop the initial screen. Use the hotspot name and address at the top, then select 240×240 under **Settings → Display**.
2. The page follows your browser language. Select **English** or **简体中文** at the top right to switch. In **Network**, scan for or enter the name of your 2.4 GHz network, enter the password and tap **Save and connect**.
3. Note the IP address shown on the setup page. Rejoin the same network on your phone and open that address or <http://envmon.local/>. You can also find the IP address in your router's client list or press BOOT briefly to see it on the display's system page.

## Everyday use

**Display.** The home page shows the time, CO₂, temperature and humidity. The system page shows network details, firmware version, uptime, free memory, days of history and the clock source. On square displays, network messages temporarily replace the time and date in the footer. Press BOOT briefly to switch pages. Hold for 0.5 seconds to turn the screen off and press again to wake it. In **Settings → Display**, select **English** to change the screen language. The display defaults to Simplified Chinese, independently of the browser. You can also turn the screen on or off, set day and night brightness and rotate the display 180°. If black and white are reversed, toggle **Invert colors** (on by default). If only red and blue are reversed, toggle **Swap red and blue (BGR)** and restart the device.

ST7789 emulator screenshots with sample data:

![Home and system pages showing the clock, readings, Wi-Fi connection and device status](docs/display.en.png)

**Web interface.** The **Readings** tab shows the dew point, 24-hour highs and lows, and historical trends. The device syncs its clock via SNTP (`ntp.aliyun.com`, `cn.pool.ntp.org`) or uses the browser clock when offline. After clock sync, the device stores one-minute averages in littlefs on the `storage` partition (10 bytes per record). It keeps up to 50 daily files, with each day starting at midnight UTC.

**Time zone.** In **Settings → Device time zone**, choose a city or a fixed UTC offset (default `UTC+08:00`). Cities use daylight saving rules built into the firmware. Changes to local rules may require a firmware update. Fixed offsets stay the same all year. The display clock, web charts, night brightness and automatic season selection use device time, regardless of browser time zone or language. Changing the time zone does not rewrite history.

**Bluetooth.** The device name defaults to `envmon`. It sends a non-connectable, unencrypted [BTHome v2](https://bthome.io/format/) advertisement every second, omitting missing readings.

**Wi-Fi.** The device stores up to five networks in NVS. At startup or after a disconnect, it connects directly if there's only one saved network. Otherwise it tries visible networks in descending signal strength, then the ones it couldn't find. A network selected in the web interface takes priority. On authentication timeout or failure (reason 2 or 202), it retries once within the same 15-second window. If all networks fail, it opens the setup hotspot and retries every 30 seconds. The hotspot closes 10 seconds after the device connects.

**Firmware updates.** In **Firmware (固件)**, upload [ota.bin](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest/download/ota.bin) or your own `build/esp32c3-envmon.bin`, **not `factory.bin`**. The new firmware confirms the update only after it obtains an IP address over Wi-Fi. A failed connection alone does not trigger a rollback. Resetting before confirmation does. If the upload connection drops, check the version and running partition before retrying.

Mobile web interface with sample data:

![Readings and trends (top left), sensor and display settings (top right), firmware updates (bottom left) and Wi-Fi networks (bottom right).](docs/webui.en.png)

## Home Assistant

**Bluetooth (BTHome).** Configure [Bluetooth](https://www.home-assistant.io/integrations/bluetooth/), then go to **Settings → Devices & services** and add the discovered [BTHome](https://www.home-assistant.io/integrations/bthome/) device. The monitor needs neither pairing nor Wi-Fi, but its [open setup hotspot](#set-up-wi-fi) stays on until it connects to Wi-Fi.

<img src="docs/home-assistant.png" width="800" alt="Home Assistant’s BTHome device page showing CO₂, humidity and temperature">

**Local network (REST, no Bluetooth required).** [Connect the monitor to Wi-Fi](#set-up-wi-fi), then use the built-in [RESTful integration](https://www.home-assistant.io/integrations/rest/). The example makes one request to `/api/readings` every 10 seconds to update temperature, humidity and CO₂. A missing reading makes only the corresponding entity unavailable.

1. Merge the [example configuration](docs/home-assistant.yaml) into `configuration.yaml`. If you already have a `rest:` section, append just the list item under it.
2. Replace `192.168.1.100` with the monitor's local IP address. Consider reserving it on your router. For multiple monitors, give each entity a distinct `unique_id`.
3. Check the configuration and restart Home Assistant.

## HTTP API

### Readings and time

`GET /api/readings` returns the latest readings and sensor models. Missing values are `null`. If `temp_rh_sensor` and `co2_sensor` name the same model, temperature and humidity come from the CO₂ module.

```json
{"temp_c":27.84,"rh":60.8,"co2_ppm":1220,"temp_rh_sensor":"SHT4x","co2_sensor":"SCD41"}
```

`GET /api/history?range=1h|1d|3d|7d|30d|all` divides the requested interval into up to 300 equal time buckets and returns the mean for each, or `null` for an empty bucket. `t0` is the starting Unix timestamp and `step` is the bucket width in seconds. Example with some samples omitted:

```text
{"t0":1757116800,"step":288.0,"co2":[851,…],"temp":[27.84,…],"rh":[60.8,…]}
```

`GET /api/status` returns the device name, version, build time, running partition, uptime in seconds, free heap, days of history, device time and source (`sntp` / `browser` / `null`), time zone (`timezone`), current UTC offset in minutes (`utc_offset_min`, positive east of UTC), SSID, IP address and RSSI (all three `null` when disconnected), and hotspot status (`ap`).

`POST /api/time` sets the clock from the browser. Send a Unix timestamp in seconds as the request body.

### Settings and sensors

`GET /api/timezones` returns an array of supported time zone names.

`GET /api/settings` returns CO₂ sensor settings, season, time zone and display settings. Only the active module has a value under `scd30` or `scd4x`; the other is `null`. The device reads SCD40/41 settings when you connect the sensor or change its settings. Opening the page does not interrupt measurements.

```json
{"scd30":null,"scd4x":{"model":"SCD41","asc":true,"altitude_m":0},"season":"auto","timezone":"UTC+08:00","screen":{"on":true,"brightness":70,"night_brightness":20,"night_from":22,"night_to":7,"flip":false,"invert":true,"language":"zh","height":280,"bgr":false}}
```

`POST /api/settings` accepts a **flat** JSON object such as `{"brightness":60,"asc":true}`. If a request changes several settings and fails, some changes may already have taken effect. Check `GET /api/settings` before retrying. All fields are optional:

- `asc` (automatic self-calibration, boolean) and `altitude_m` (integer, 0–5000 m for SCD30 or 0–3000 m for SCD40/41) are stored on the sensor. Specify the model with `co2_sensor`, e.g. `{"co2_sensor":"SCD41","altitude_m":120}`. Only SCD30 accepts writes without a model. For SCD40/41, the firmware writes to EEPROM only when a value changes, then restarts measurement. Readings resume after about 5 seconds.
- `timezone` takes a name from `GET /api/timezones`, e.g. `{"timezone":"America/New_York"}` or `{"timezone":"UTC+05:45"}`. Other values return 400. The device saves this setting in NVS.
- `season` (`auto` / `summer` / `winter`) selects the temperature and humidity comfort ranges. Auto uses summer from May through October and winter otherwise.
- `height` (integer `240`, `280` or `320`) sets the display height. The width is fixed at 240 pixels.
- `bgr` (boolean) selects RGB (`false`, default) or BGR (`true`). The API returns the saved color order, which takes effect on restart.
- `language` (`zh` / `en`) selects the display language. For example, send `{"language":"en"}` to switch the screen to English.
- `on`, `flip`, `invert` (booleans), `brightness`, `night_brightness` (0–100), `night_from`, `night_to` (whole hours, 0–23) take effect immediately. The night interval can span midnight. Set both hours to the same value to disable it. The device stores season and display settings in NVS.

`POST /api/co2/frc` forces recalibration against a known CO₂ concentration, e.g. `{"co2_sensor":"SCD40","ppm":420}` (integer, 400–2000 ppm). Set the altitude first, then measure continuously in a stable reference gas for at least 3 minutes. SCD40/41 requests return 409 if it's too soon. Restart the timer if a settings change restarts measurement. `POST /api/scd30/frc` also accepts `{"ppm":420}` for SCD30 only.

`POST /api/sht4x/heat` runs the SHT4x heater for 1 second. The [SHT4x datasheet](https://sensirion.com/media/documents/33FD6951/6A7C10A0/HT_DS_Datasheet_SHT4x_V7.3.pdf) requires an ambient temperature below 65 °C and a heater duty cycle no higher than 10%. Temperature and humidity are `null` during the one-minute cooldown. The request returns 409 if no SHT4x is detected or if the temperature is missing or at least 65 °C.

### Networking and updates

`GET /api/wifi` lists saved networks. `target` is the network the device is trying to join, or an empty string when idle. `last` is the most recently recorded connection time in Unix seconds, or 0 if none was recorded. The device records connections only after clock sync and at most once per network per UTC day.

```json
{"target":"","ap":false,"saved":[{"ssid":"Lab","connected":true,"last":1757116800}]}
```

`POST /api/wifi` saves a network and immediately tries to connect, replacing the password for an existing SSID. Send `{"ssid":"Lab","password":""}` for an open network. Otherwise the password must be 8–63 bytes.

`POST /api/wifi/connect` and `POST /api/wifi/delete` take `{"ssid":"Lab"}`. You cannot delete a network while connected to it or while a connection attempt is in progress or queued. Connections are asynchronous. Poll `GET /api/wifi` until `target` is empty, then check `connected`.

`POST /api/wifi/scan` takes about 5 seconds. It returns visible networks in descending signal strength, keeping only the strongest result per SSID. It returns 503 while the device is connecting.

```json
[{"ssid":"Lab","rssi":-58},{"ssid":"Home","rssi":-71}]
```

`POST /api/ota` accepts an application image and restarts the device after a successful write:

```sh
curl --data-binary @build/esp32c3-envmon.bin http://envmon.local/api/ota
```

## Development

### Configuration and debugging

Run `idf.py menuconfig` and open `envmon` to set the device name and preset Wi-Fi credentials. The name is used for BLE, the hostname, mDNS and the hotspot (with `-setup` appended). Use 1–12 ASCII letters, digits or hyphens. Do not start or end with a hyphen. At boot the firmware imports preset credentials only if the saved network list is empty. **Preset credentials are compiled into the firmware. Distribute only clean builds with the credentials left blank.**

The local `sdkconfig` overrides `sdkconfig.defaults`. After changing the defaults, run `idf.py set-target esp32c3` to regenerate `sdkconfig`. The previous file is saved as `sdkconfig.old`.

To fit two OTA slots and the embedded web interface, the default build uses `-Os` and omits detailed assertion and error messages. Use `idf.py monitor` to decode backtraces or run `riscv32-esp-elf-addr2line -e build/esp32c3-envmon.elf <address>`. For single-stepping, switch to `-Og` and enable assertion and error logging in `menuconfig`.

### Emulator tests

Build from the repository root with the default configuration and no preset Wi-Fi credentials. Before the first test, also fetch the Python bus modules missing from the `esp-emu` release package:

```sh
idf.py build merge-bin -o factory.bin
git clone --depth 1 --branch v1.6.0 https://github.com/espressif/esp-emulator.git tests/esp-emulator
```

**Linux (x86_64 or ARM64), macOS (Apple Silicon) and Windows (WSL):** put the appropriate [esp-emu v1.6.0](https://github.com/espressif/esp-emulator/releases/tag/v1.6.0) executable on your `PATH`. Run `python3 -I tests/firmware.py` with Python 3.10 or later. On Windows you can build in PowerShell and run the tests from the same repository directory in WSL.

**Intel Mac:** there is no native emulator. Download the Linux x86_64 binary and run it in Docker, replacing `/path/to/esp-emu` with the path to the extracted executable:

```sh
docker run --rm --network none -v "$PWD:/project:ro" -w /project \
  -v "/path/to/esp-emu:/usr/local/bin/esp-emu:ro" \
  python:3.12-slim python3 -I tests/firmware.py
```

The tests use loopback connections to the emulator. They do not flash a board.

- **Sensors:** fixed samples on a virtual I²C bus verify detection, readings and the temperature and humidity source for all 15 combinations. Tests also cover hot swapping, CRC error recovery, the SCD30 calibration command and HTTP 409 for premature SCD40/41 calibration.
- **Time and history:** tests cover time zone persistence, invalid settings and daylight saving transitions in both hemispheres. Minute records survive a restart across midnight. Aggregation skips missing readings. Writing day 51 evicts the oldest day.
- **Wi-Fi and OTA:** the hotspot closes after setup. The tests upload the same firmware to the other slot. Resetting before the device gets an IP address rolls back; resetting afterwards keeps the new slot.
- **Display:** tests reconstruct all three panel sizes from SPI data and check BOOT page switching, the setup prompt, language changes and settings persistence. They also verify the row offset and orientation command when rotating the square display, and the color order after a restart.

Set `ENVMON_SCREENSHOTS` to an existing empty directory to export both pages at all three sizes. The default size uses `home.png` and `system.png`; other filenames have a `-240` or `-320` suffix. To test the display alone, run `python3 -I tests/firmware.py -k test_display`. In Docker, add `-v "/path/to/output:/out" -e ENVMON_SCREENSHOTS=/out` before the image name to export screenshots.

### Changing pins

The `signals` in [board.yaml](board.yaml) map directly to the [pin header](components/board/include/board_pins.h). Each signal name gets the prefix `ENVMON_` and `ioN` becomes `GPIO_NUM_N`. When changing the default pins, update the [wiring diagram](docs/wiring.svg) and both READMEs in the same commit as the pin definitions. If you change I²C, display CS/DC or button pins, also update the wiring in `SensorBus` and `Screen` in `tests/firmware.py`. See the [ESP32-C3 GPIO reference](https://lsun.net/posts/esp32-c3-gpio/) (in Chinese) for pin selection trade-offs.

If you use `pinplan`, run these commands from the repository root to validate the wiring and generate the header:

```sh
pinplan validate board.yaml --chip esp32c3
pinplan fw board.yaml -o components/board/include/board_pins.h
pinplan scan board.yaml components
pinplan scan board.yaml main
```

### Code layout

`main/` starts the components. The rest of the code lives in `components/`:

| Component | Responsibility |
|---|---|
| `board` | GPIO definitions for the sensors, display and button |
| `sensors`, `readings` | I²C drivers and sampling task; output components get the latest readings from `readings` |
| `ble_adv` | NimBLE advertising, broadcaster role only |
| `wifi` | Saved networks, scanning, reconnection, setup hotspot and mDNS |
| `devtime`, `history` | SNTP and browser clock sync, time zone conversion, history storage and queries |
| `comfort` | Season selection and comfort ranges |
| `display` | ST7789 driver, home and system pages, button handling |
| `webui` | HTTP API and web interface. CMake inlines `lang.js` into the HTML, then embeds the page and digit font in the firmware with `EMBED_FILES` |

### Display fonts

The header of each `.c` file in `components/display/fonts/` lists the `lv_font_conv` arguments. `--lv-font-name` and `--lv-fallback` require version 1.5.3 or later. The LVGL configuration in `sdkconfig.defaults` enables only label and image widgets.

- Digits use Barlow Semi Condensed (weight 600 for large digits, 500 for small ones). Before conversion, run `pyftfeatfreeze -f tnum input.ttf output.ttf` to enable tabular figures so the clock doesn't shift when the seconds change.
- Chinese characters use a 16 px subset of Noto Sans SC containing only the characters on screen. Generate static weights from the variable font with `fonttools varLib.instancer font.ttf wght=400` and `wght=500` respectively.

## License

The source code is available under the [MIT License](LICENSE). [Barlow Semi Condensed](components/webui/www/OFL-Barlow.txt), [Noto Sans SC](components/display/fonts/OFL-NotoSansSC.txt) and their subsets are licensed under SIL OFL 1.1. When distributing firmware, include the copyright and license notices required by the fonts and third-party components.
