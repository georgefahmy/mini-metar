# Mini-METAR

**Live US aviation weather & airport dashboard for desktop browsers and standalone ESP32-S3 LED/IPS displays.**

- **Live Web Dashboard:** [https://metar.n890gf.com](https://metar.n890gf.com)
- **One-Click USB Browser Flasher & Hardware Guide:** [https://metar.n890gf.com/flash](https://metar.n890gf.com/flash)

---

## Features

### 5 Aviation Display Pages
1. **Page 1 — Plain-English METAR Breakdown:** Top status bar (Airport ID, local timezone clock, METAR observation timestamp, color-coded FAA flight rules pill: `VFR`, `MVFR`, `IFR`, `LIFR`), decoded wind direction/speed/gusts and present weather, cloud layers & ceiling, visibility, altimeter (`inHg`), temperature / dewpoint (`°F` or `°C`), field elevation, and computed **Density Altitude** — plus configurable **Personal Minimum Alerts** (flash or solid highlight on wind/gusts, cloud height/coverage, and density altitude).
2. **Page 2 — Airport Info & Runways:** Airport name/IDs, preferred lowest-crosswind runway highlighted in green (`Fav` + scaled runway strips), magnetic headwind/crosswind breakdown, DMS coordinates, elevation, magnetic variation, and ATC/CTAF frequencies (plus live SVG runway wind vector diagram in the Web UI).
3. **Page 3 — Terminal Aerodrome Forecast (TAF):** Decoded forecast periods (`FM`, `TEMPO`, `BECMG`) with category colors, winds, visibility, weather phenomena, and cloud bases.
4. **Page 4 — Temporary Flight Restrictions (TFR):** Active FAA WFS TFRs within 100 NM of the active airport with NOTAM summary and status pill.
5. **Page 5 — Solar & Night Currency:** Civil dawn, sunrise, solar noon, sunset, civil dusk, night currency start (`+60m` after sunset), daylight duration, and current flight phase.

### Hardware & Firmware Highlights
- **Multi-Airport Rotation (up to 20 US Airports):** Configure any 4-letter ICAO (`KPAO`, `PANC`, `PHNL`, `TJSJ`) or 3/4-char FAA ID (`PAO`, `SFO`, `0O4`) with per-airport enabled page masks and automatic nearest-METAR fallback via NOAA/FAA Aviation Weather Center (`aviationweather.gov`).
- **Seamless Airport Transitions:** Background Core 0 preloader fetches the next airport before rotation; CrowPanel 7.0" plays a hardware VSYNC-locked (`GPIO 40`) **3D head-on airplane fly-through** transition (`~877ms` at 16 frames).
- **4x Desk LED Renderer:** Pixel-scaled LED matrix presentation with automatic `2x` high-resolution text overlay for multi-runway Page 2 layouts, plus optional `Desk LED` 4px diode grid mode.
- **Zero-Config Wi-Fi & Self-Service Portal:**
  - Captive setup AP (`Mini-METAR-Setup` at `192.168.4.1`) on first boot and automatic fallback if Wi-Fi is unreachable for 45 seconds.
  - Built-in device configuration page at `http://mini-metar.local` (multiple displays on the same Wi-Fi automatically claim `mini-metar-2.local`, `mini-metar-3.local`, etc., shown in the screen footer) for airports, page masks, rotation timers, units, brightness, orientation, LED style, personal minimum thresholds, custom API URL, Wi-Fi scanner, and `/update` web OTA uploader.
  - Supports `ArduinoOTA` (`mini-metar.local:3232`) as well as browser `.bin` uploads.

### Zero-Dependency Backend
- Pure Node.js (`>= 20`) HTTP server with zero external npm dependencies.
- SWR caching and parallel upstream fetches for NOAA/FAA AWC METARs, TAFs, FAA TFR WFS geometry, airport/runway metadata, and solar/timezone calculations.
- Serves both the full browser studio UI and a compact `< 1.5 KB` JSON payload (`?compact=1`) tailored for ESP32-S3 microcontrollers.

---

## Supported Hardware

| Display | Resolution / Panel | MCU / Memory | Features | PlatformIO Env | Store & Docs |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Elecrow CrowPanel 7.0" HMI (`DIS08070H`)** *(Recommended)* | 7.0" 800×480 RGB IPS | ESP32-S3-WROOM-1-N4R8 (4MB Flash / 8MB PSRAM) | 4x Desk LED + Auto 2x text, VSYNC 3D airplane wipe, `BOOT` button control, Wi-Fi OTA | `elecrow-crowpanel-7`<br>`elecrow-crowpanel-7-ota` | [Amazon](https://www.amazon.com/dp/B0F8NFFH29) · [Elecrow Store](https://www.elecrow.com/esp32-display-7-inch-hmi-display-rgb-tft-lcd-touch-screen-support-lvgl.html) · [Wiki](https://www.elecrow.com/wiki/index.php?title=CrowPanel_ESP32_7.0-inch_HMI_Display) |
| **Waveshare ESP32-S3-Touch-LCD-2** | 2.0" 320×240 ST7789 SPI IPS | ESP32-S3R8 (16MB Flash / 8MB PSRAM) | Capacitive touch (swipe/tap), QMI8658 6-axis auto-rotate IMU, `BOOT` button control | `waveshare-s3-touch-lcd-2` | [Waveshare Store](https://www.waveshare.com/esp32-s3-touch-lcd-2.htm) · [Wiki](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-2) |
| **Headless / Custom ESP32** | Serial console or custom `DisplayDriver` | `esp32dev` / `esp32-s3-devkitc-1` | Full web UI & serial output; implement `DisplayDriver` for other panels | `esp32dev`<br>`esp32-s3-devkitc-1` | [esp32/README.md](esp32/README.md) |

---

## Quick Start (Hardware Displays)

Prebuilt firmware defaults to `https://metar.n890gf.com` for weather data and requires no hardcoded Wi-Fi credentials.

### Option 1: One-Click USB Flash in Chrome or Edge (Easiest)
1. Plug your Elecrow CrowPanel 7.0" or Waveshare 2.0" board into your computer with a **USB-C data cable**.
2. Open **[https://metar.n890gf.com/flash](https://metar.n890gf.com/flash)** in desktop **Google Chrome** or **Microsoft Edge**.
3. Click **Flash via USB** on your display card and pick the USB serial port.

### Option 2: Flash Merged `0x0` Factory `.bin` with `esptool`
Download the `*-factory.bin` image for your display from `https://metar.n890gf.com/flash` (or build one via `./scripts/package-release.sh`), then flash at offset `0x0`:

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbserial-10 --baud 460800 \
  write_flash -z 0x0 mini-metar-crowpanel7-factory.bin
```

### Option 3: Build & Flash from Source with PlatformIO
```sh
cd esp32
# Optionally copy include/config.h.example -> include/config.h to customize defaults
pio run -e elecrow-crowpanel-7 -t upload
# or for Waveshare 2.0":
pio run -e waveshare-s3-touch-lcd-2 -t upload
```

### First-Boot Wi-Fi Setup & Physical Controls
1. On first boot, the screen creates a Wi-Fi hotspot named **`Mini-METAR-Setup`**.
2. Connect with your phone or laptop and visit **`192.168.4.1`** to save your Wi-Fi credentials.
3. Once connected, visit **`http://mini-metar.local`** from the same network (if you run multiple displays on one Wi-Fi, extra boards automatically claim `mini-metar-2.local`, `mini-metar-3.local`, and show their address in the bottom footer) to manage airports, alerts, display options, or Wi-Fi OTA updates.

**On-Device Controls:**
- **`BOOT` button (`GPIO 0`):** Single-click → next page · Double-click → next airport · Hold 3 seconds → reset Wi-Fi and open `Mini-METAR-Setup`.
- **Touchscreen (Waveshare 2.0"):** Swipe left/right → switch page · Tap top-left airport ID badge → next airport · Tap anywhere else → next page.

---

## Quick Start (Web UI & Self-Hosting)

### Run Locally (Node.js >= 20)
```sh
npm start
# or auto-reload during development:
npm run dev
```
Open `http://localhost:3000` (or `http://localhost:3000/?id=KPAO&demo=1` for offline fixture data, and `http://localhost:3000/flash` for the flasher page).

**Web Keyboard Shortcuts:** `1`–`5` or `←` / `→` switch pages · `/` opens the US Airport switcher · `R` refreshes METAR/TAF/TFR data.

### Self-Host with Docker & Cloudflare Tunnel
```sh
MINI_METAR_PORT=3075 docker compose -f deploy/docker-compose.yml up -d --build
```
See [deploy/cloudflare-setup.md](deploy/cloudflare-setup.md), [deploy/Dockerfile](deploy/Dockerfile), and [deploy/docker-compose.yml](deploy/docker-compose.yml). Point your ESP32's **API Server URL** on `http://mini-metar.local` (or `API_BASE_URL` in `esp32/include/config.h`) to your self-hosted domain or LAN IP.

---

## HTTP & Firmware Endpoints

| Endpoint | Description |
| :--- | :--- |
| `GET /` | Interactive LED matrix Web UI |
| `GET /flash` | Browser USB Web Serial flasher, display specs, downloads & SHA-256 checksums |
| `GET /api/health` | Service health JSON (`status`, `uptimeSec`, `timeUtc`) |
| `GET /api/station?id=KPAO` | Full decoded METAR, airport runways, TAF, TFRs, solar times & timezone (`&demo=1` for offline demo) |
| `GET /api/station?id=KPAO&compact=1` | Compact `< 1.5 KB` JSON payload optimized for ESP32 devices |
| `GET /api/search?q=PAO` | Search US airports by ICAO/FAA identifier, name, or city |
| `GET /downloads/release.json` | Packaged firmware versions, byte sizes, and SHA-256 checksums |

---

## Packaging Firmware Releases

To compile both ESP32-S3 targets, create merged `0x0` factory binaries, Wi-Fi OTA `.bin` files, ESP Web Tools manifests, `release.json`, and a clean source archive (`public/downloads/mini-metar-source.zip` with no `config.h` or build caches):

```sh
./scripts/package-release.sh
# Or skip PlatformIO compilation if .pio/build artifacts are already up to date:
./scripts/package-release.sh --skip-build
```

All generated artifacts in `public/downloads/` are gitignored so the repository stays lightweight while `./deploy/deploy-pi.sh` deploys them to production.

---

## Project Structure

```text
mini-metar/
├── server/                     # Zero-dependency Node.js HTTP server & aviation decoders
│   ├── index.js                # Routing, static assets (/flash, /downloads), compact logging
│   ├── aviation.js             # AWC/FAA data fetching, caching, compact ESP32 serializer
│   ├── metar-decoder.js        # Plain-English METAR, clouds, weather & density altitude
│   ├── runway-calc.js          # Magnetic variation & runway headwind/crosswind math
│   ├── taf-decoder.js          # Terminal Aerodrome Forecast parser
│   ├── tfr.js                  # FAA WFS TFR polygon & 100 NM proximity filter
│   ├── solar.js                # Sunrise, sunset, civil twilight & night currency math
│   ├── timezones.js            # US airport IANA timezone resolver
│   └── admin-insights.js       # Optional protected traffic/insights endpoint
├── public/                     # Web UI, Web Flasher (/flash), & legal pages
│   ├── index.html, app.js, styles.css
│   ├── flash.html, flash.js, flash.css
│   ├── terms.html, privacy.html, favicon.svg
│   └── downloads/              # Generated factory .bin, OTA .bin, manifests & source ZIP (gitignored)
├── esp32/                      # PlatformIO C++ firmware
│   ├── platformio.ini          # Elecrow CrowPanel 7.0", Waveshare 2.0", ESP32/S3 targets
│   ├── include/                # DisplayDriver interface, drivers, snapshot types, config.h.example
│   └── src/                    # main.cpp (WiFiManager, OTA, localWeb, Core 0 prefetcher) + display drivers
├── scripts/
│   └── package-release.sh      # Compiles, merges 0x0 bins, builds manifests & source ZIP
├── deploy/                     # Docker, Compose, systemd, Cloudflare & Pi deploy helpers
└── test/                       # Node built-in test runner suite (npm test)
```

---

## Tests

```sh
npm test
```

The test suite verifies METAR decoding, runway wind math, timezone resolution, solar/TAF/TFR geometry, HTTP API & `/flash` routes, and packaged release integrity (skipping packaged-artifact checks on a clean clone until `./scripts/package-release.sh` is run).

---

## Aviation Safety Disclaimer

Mini-METAR is an informational display and educational project. **Not for official flight planning, preflight weather briefing, or in-flight navigation (14 CFR § 91.103).** Always obtain official weather and NOTAM briefings from FAA-approved sources before flight.

## License

[MIT](LICENSE) © 2026 George Fahmy
