# Mini-METAR ESP32 Firmware

This PlatformIO project fetches the compact aviation payload from your Mini-METAR backend (`https://metar.n890gf.com/api/station?id=KPAO&compact=1` or your local LAN server) and renders Page 1 (METAR breakdown) and Page 2 (Airport & runways) through a clean `DisplayDriver` abstraction.

## Setup & Flash

### Option A: One-Click Browser Flash (Recommended)
Visit **https://metar.n890gf.com/flash** in Chrome or Edge to flash prebuilt binaries directly over USB for:
- **Elecrow CrowPanel 7.0" ESP32-S3 HMI (`DIS08070H`)** (`-e elecrow-crowpanel-7`)
- **Waveshare ESP32-S3-Touch-LCD-2** (`-e waveshare-s3-touch-lcd-2`)

After flashing, connect to the `Mini-METAR-Setup` Wi-Fi portal (`192.168.4.1`) to enter your Wi-Fi credentials, then configure airports and updates at `http://mini-metar.local`.

### Option B: Build from Source with PlatformIO

1. Optionally copy `include/config.h.example` to `include/config.h` to change defaults (Wi-Fi can be configured via `Mini-METAR-Setup` without editing `config.h`).
2. Build and upload with PlatformIO:
   ```sh
   cd esp32
   pio run -e elecrow-crowpanel-7 -t upload
   # or: pio run -e waveshare-s3-touch-lcd-2 -t upload
   pio device monitor -b 115200
   ```
3. Visit `http://mini-metar.local` (or the IP printed in Serial Monitor) to configure airports, pages, personal minimum alerts, or upload Wi-Fi OTA `.bin` updates.
4. To regenerate all `/flash` downloadable `.bin`, manifest, and source ZIP artifacts, run `./scripts/package-release.sh` from the repository root.

## Adding a Physical Landscape Display Later

When you attach a physical screen (e.g., 480×320 SPI TFT, 800×480 RGB IPS, or Waveshare/CrowPanel ESP32-S3):

1. Add your display library (e.g., `bodmer/TFT_eSPI`, `lovyan03/LovyanGFX`, or `lvgl/lvgl`) to `platformio.ini`.
2. Create a new class implementing `DisplayDriver` from `include/display_driver.h`:
   - `begin()` — initialize display in landscape rotation (`setRotation(1)` or `3`).
   - `renderPage1(const StationSnapshot& s, const String& localTimeStr)` — draw top row (`s.id`, `localTimeStr + s.tzAbbr`, `s.obsIso`, `s.flt`) and the plain-English METAR cards.
   - `renderPage2(const StationSnapshot& s, const String& localTimeStr)` — draw airport lat/lon, elevation, frequencies, `s.fav`, and `s.runways`.
3. Swap `SerialDisplay` in `src/main.cpp` for your new `DisplayDriver` class.
