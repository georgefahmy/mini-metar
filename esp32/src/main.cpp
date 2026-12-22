#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <memory>
#include <time.h>

SET_LOOP_TASK_STACK_SIZE(16384);

#if __has_include("config.h")
  #include "config.h"
#elif __has_include("config.h.example")
  #include "config.h.example"
#endif

#ifndef API_BASE_URL
  #define API_BASE_URL "https://metar.n890gf.com"
#endif
#ifndef DEFAULT_AIRPORT
  #define DEFAULT_AIRPORT "KPAO"
#endif
#ifndef METAR_REFRESH_MS
  #define METAR_REFRESH_MS 120000UL
#endif
#ifndef PAGE_BUTTON_PIN
  #define PAGE_BUTTON_PIN 0
#endif

#ifdef PAGE_BUTTON_SHARED_PCLK
  #include <soc/gpio_periph.h>
  #include <soc/gpio_reg.h>
  #include <soc/io_mux_reg.h>
  #include <soc/soc.h>
  static_assert(PAGE_BUTTON_PIN >= 0 && PAGE_BUTTON_PIN < 32,
                "PAGE_BUTTON_SHARED_PCLK requires a GPIO pin 0..31");
#endif

#include "display_driver.h"
#include "metar_types.h"
#include "serial_display.h"

#ifdef WAVESHARE_S3_TOUCH_LCD_2
  #include "waveshare_lcd2_display.h"
  static WaveshareLcd2Display lcdDisplay;
  static DisplayDriver* display = &lcdDisplay;
#elif defined(ELECROW_CROWPANEL_7)
  #include "elecrow_crowpanel7_display.h"
  static ElecrowCrowPanel7Display lcdDisplay;
  static DisplayDriver* display = &lcdDisplay;
#else
  static SerialDisplay serialDisplay;
  static DisplayDriver* display = &serialDisplay;
#endif

#ifdef ELECROW_CROWPANEL_7
  static constexpr int TOUCH_NEXT_APT_MAX_X = 220;
  static constexpr int TOUCH_NEXT_APT_MAX_Y = 104;
#else
  static constexpr int TOUCH_NEXT_APT_MAX_X = 95;
  static constexpr int TOUCH_NEXT_APT_MAX_Y = 52;
#endif

static Preferences prefs;
static WebServer localWeb(80);
static StationSnapshot currentStation;
static String activeHostname = "mini-metar";
static bool webPendingRender = false;
static bool webPendingNextAirport = false;
static bool webPendingRefresh = false;
static bool webPendingSaveRefetch = false;

// Persisted user settings
static String cfgAirports = "KPAO,KE16,KSFO";
static String cfgActiveId = DEFAULT_AIRPORT;
static unsigned long cfgRotSec = 0;       // 0, 20, 30, 60
static unsigned long cfgPageSec = 15;     // 0, 15, 30
static bool cfgUseF = true;
static uint8_t cfgBrightness = 85;
static uint8_t cfgOrientMode = 0; // 0=Auto 180 IMU, 1=Flipped 180, 2=Normal
static uint8_t cfgPixelScale = 4; // 4=200x120 LED (with auto 2x small text), 5=Desk LED 4px grid
static bool cfgAirportWipe = true; // true=3D airplane wipe, false=instant preloaded cut
static uint8_t cfgAlertMode = 1;  // 0=Off, 1=Flash, 2=Solid
static uint8_t cfgAlertColor = 0; // 0=Red, 1=Orange, 2=Yellow, 3=Magenta, 4=Cyan
static uint16_t cfgMaxWindKt = 0; // 0=Off
static int32_t cfgMaxDaFt = 0;    // 0=Off
static uint8_t cfgMinCloudType = 0; // 0=Off, 1=Any(FEW+), 2=SCT+, 3=Ceil(BKN+), 4=OVC/VV
static uint16_t cfgMinCloudFt = 3000;
static String cfgApiBase = API_BASE_URL;

static constexpr size_t MAX_AIRPORTS = 20;
static String airportList[MAX_AIRPORTS];
static uint8_t airportPageMask[MAX_AIRPORTS];
static size_t airportCount = 0;

static constexpr int PAGE_COUNT = 5;
static int currentPage = 1;
static int pagesShownForAirport = 0;
static unsigned long lastFetchMs = 0;
static unsigned long nextFetchIntervalMs = METAR_REFRESH_MS;
static unsigned long lastPageCycleMs = 0;
static unsigned long lastAirportRotMs = 0;
static unsigned long lastClockDrawMs = 0;
static String lastDrawnMinute = "";
static bool alertBlinkPhase = true;
static unsigned long lastAlertBlinkMs = 0;

// Background next-airport preloader (Core 0 task; Core 1 owns display & active station)
static SemaphoreHandle_t prefetchMutex = nullptr;
static TaskHandle_t prefetchTaskHandle = nullptr;
static StationSnapshot preloadedStation;
static String preloadedId = "";
static unsigned long preloadedAtMs = 0;
static String prefetchReqId = "";
static String prefetchApiBase = API_BASE_URL;
static unsigned long lastPrefetchFailMs = 0;
static String lastPrefetchFailId = "";
static volatile bool prefetchInFlight = false;
static volatile bool otaActive = false;

static uint8_t sanitizePageMask(int m) {
  return (uint8_t)((m & 0x1F) | 0x01);
}

static uint8_t getAirportPageMask(const String& id) {
  for (size_t i = 0; i < airportCount; i++) {
    if (airportList[i] == id) return sanitizePageMask(airportPageMask[i]);
  }
  return 0x1F;
}

static int countEnabledPages(uint8_t mask) {
  int cnt = 0;
  for (int p = 1; p <= PAGE_COUNT; p++) {
    if ((mask & (1 << (p - 1))) != 0) cnt++;
  }
  return (cnt > 0) ? cnt : 1;
}

static bool isPageEnabled(uint8_t mask, int p) {
  if (p < 1 || p > PAGE_COUNT) return false;
  return (mask & (1 << (p - 1))) != 0;
}

static int nextEnabledPage(int curPage, uint8_t mask, int delta = 1) {
  mask = sanitizePageMask(mask);
  if (countEnabledPages(mask) <= 1) return 1;
  int dir = (delta >= 0) ? 1 : -1;
  int p = constrain(curPage, 1, PAGE_COUNT);
  for (int step = 0; step < PAGE_COUNT; step++) {
    p = ((p - 1 + dir + PAGE_COUNT) % PAGE_COUNT) + 1;
    if (isPageEnabled(mask, p)) return p;
  }
  return 1;
}

static int maxEnabledPagesInList() {
  int best = 1;
  for (size_t i = 0; i < airportCount; i++) {
    int c = countEnabledPages(airportPageMask[i]);
    if (c > best) best = c;
  }
  return best;
}

static String serializeAirportsCfg() {
  String out = "";
  for (size_t i = 0; i < airportCount; i++) {
    if (i > 0) out += ",";
    out += airportList[i];
    uint8_t mask = sanitizePageMask(airportPageMask[i]);
    if (mask != 0x1F) {
      out += ":" + String(mask);
    }
  }
  return out;
}

static unsigned long syncAirportRotSec(unsigned long rotSec, unsigned long pageSec) {
  if (rotSec == 0) return 0;
  if (rotSec == 1) return 1;
  if (pageSec == 0) return rotSec;
  unsigned long minLoop = pageSec * (unsigned long)maxEnabledPagesInList();
  unsigned long synced = ((rotSec + pageSec - 1) / pageSec) * pageSec;
  return (synced < minLoop) ? minLoop : synced;
}

// BOOT button handling (1x click = flip page, 2x click = next airport, 3s hold = reset Wi-Fi)
static int lastButtonState = HIGH;
static unsigned long buttonDownMs = 0;
static bool buttonHeldHandled = false;
static bool pendingSingleClick = false;
static unsigned long firstClickUpMs = 0;
static constexpr unsigned long DOUBLE_CLICK_MS = 380;

#if PAGE_BUTTON_PIN >= 0
static int readPageButtonState() {
#ifdef PAGE_BUTTON_SHARED_PCLK
  // GPIO 0 is shared with 12 MHz RGB LCD PCLK. When idle, GPIO_IN_REG bit 0
  // oscillates at 12 MHz (reads 1 within a few cycles). When BOOT is pressed,
  // the switch shorts GPIO 0 to GND so every sample reads 0.
  const uint32_t mask = (1UL << PAGE_BUTTON_PIN);
  for (int burst = 0; burst < 3; burst++) {
    for (int i = 0; i < 32; i++) {
      if (REG_READ(GPIO_IN_REG) & mask) {
        return HIGH;
      }
      // Stagger by 0..3 NOPs so sampling cannot phase-lock onto the LOW half
      // of the 12 MHz PCLK (exact 20 CPU cycles at 240 MHz).
      if (i & 1) __asm__ __volatile__("nop");
      if (i & 2) __asm__ __volatile__("nop\n\tnop");
    }
    if (burst < 2) delayMicroseconds(20);
  }
  return LOW;
#else
  return digitalRead(PAGE_BUTTON_PIN);
#endif
}
#endif

static void parseAirportList() {
  airportCount = 0;
  String rem = cfgAirports;
  rem.toUpperCase();
  while (rem.length() > 0 && airportCount < MAX_AIRPORTS) {
    int comma = rem.indexOf(',');
    String token = (comma >= 0) ? rem.substring(0, comma) : rem;
    token.trim();
    int colon = token.indexOf(':');
    String idToken = (colon >= 0) ? token.substring(0, colon) : token;
    uint8_t mask = 0x1F;
    if (colon >= 0) {
      String maskStr = token.substring(colon + 1);
      maskStr.trim();
      if (maskStr.length() > 0 && isDigit(maskStr[0])) {
        mask = sanitizePageMask(maskStr.toInt());
      }
    }
    String clean = "";
    for (size_t i = 0; i < idToken.length(); i++) {
      char c = idToken[i];
      if (isAlphaNumeric(c)) clean += c;
    }
    if (clean.length() >= 3 && clean.length() <= 4) {
      bool dup = false;
      for (size_t k = 0; k < airportCount; k++) {
        if (airportList[k] == clean) { dup = true; break; }
      }
      if (!dup) {
        airportList[airportCount] = clean;
        airportPageMask[airportCount] = mask;
        airportCount++;
      }
    }
    if (comma < 0) break;
    rem = rem.substring(comma + 1);
  }
  if (airportCount == 0) {
    airportList[0] = "KPAO";
    airportPageMask[0] = 0x1F;
    airportCount = 1;
  }
}

static void loadSettings() {
  prefs.begin("mini-metar", true);
  cfgAirports = prefs.getString("airports", "KPAO,KE16,KSFO");
  cfgActiveId = prefs.getString("activeId", DEFAULT_AIRPORT);
  cfgRotSec = prefs.getULong("rotSec", 0);
  cfgPageSec = prefs.getULong("pageSec", 15);
  cfgUseF = prefs.getBool("useF", true);
  cfgBrightness = prefs.getUChar("bright", 85);
  cfgOrientMode = prefs.getUChar("orient", 0);
  if (cfgOrientMode > 2) cfgOrientMode = 0;
  cfgPixelScale = prefs.getUChar("pixScale", 4);
  if (cfgPixelScale != 4 && cfgPixelScale != 5) cfgPixelScale = 4;
  cfgAirportWipe = prefs.getBool("aptWipe", true);
  cfgAlertMode = prefs.getUChar("alMode", 1);
  if (cfgAlertMode > 2) cfgAlertMode = 1;
  cfgAlertColor = prefs.getUChar("alCol", 0);
  if (cfgAlertColor > 4) cfgAlertColor = 0;
  cfgMaxWindKt = prefs.getUShort("alWind", 0);
  cfgMaxDaFt = prefs.getInt("alDa", 0);
  cfgMinCloudType = prefs.getUChar("alCldT", 0);
  if (cfgMinCloudType > 4) cfgMinCloudType = 0;
  cfgMinCloudFt = prefs.getUShort("alCldFt", 3000);
  cfgApiBase = prefs.getString("apiBase", API_BASE_URL);
  prefs.end();

  cfgActiveId.trim();
  cfgActiveId.toUpperCase();
  if (cfgActiveId.length() < 3 || cfgActiveId.length() > 4) cfgActiveId = "KPAO";
  parseAirportList();
  cfgRotSec = syncAirportRotSec(cfgRotSec, cfgPageSec);
}

static void saveSettings() {
  prefs.begin("mini-metar", false);
  prefs.putString("airports", cfgAirports);
  prefs.putString("activeId", cfgActiveId);
  prefs.putULong("rotSec", cfgRotSec);
  prefs.putULong("pageSec", cfgPageSec);
  prefs.putBool("useF", cfgUseF);
  prefs.putUChar("bright", cfgBrightness);
  prefs.putUChar("orient", cfgOrientMode);
  prefs.putUChar("pixScale", cfgPixelScale);
  prefs.putBool("aptWipe", cfgAirportWipe);
  prefs.putUChar("alMode", cfgAlertMode);
  prefs.putUChar("alCol", cfgAlertColor);
  prefs.putUShort("alWind", cfgMaxWindKt);
  prefs.putInt("alDa", cfgMaxDaFt);
  prefs.putUChar("alCldT", cfgMinCloudType);
  prefs.putUShort("alCldFt", cfgMinCloudFt);
  prefs.putString("apiBase", cfgApiBase);
  prefs.end();
}

static String formatHHMM(time_t utcEpoch, long tzOffSec) {
  if (utcEpoch < 1700000000) return "--:--";
  time_t localEpoch = utcEpoch + tzOffSec;
  struct tm tmLocal;
  gmtime_r(&localEpoch, &tmLocal);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
  return String(buf);
}

static time_t parseIsoUtc(const String& iso) {
  if (iso.length() < 19) return 0;
  struct tm t = {};
  if (sscanf(iso.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d",
             &t.tm_year, &t.tm_mon, &t.tm_mday,
             &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) {
    return 0;
  }
  t.tm_year -= 1900;
  t.tm_mon -= 1;
  // Convert struct tm (UTC) to epoch portably using TZ=UTC0
  setenv("TZ", "UTC0", 1);
  tzset();
  return mktime(&t);
}

static void deriveCompactFields(StationSnapshot& s) {
  // Wind short: "From 330° true at 9 kt, gusting 16 kt" -> "330 @ 9G16 kt"
  s.windPeakKt = 0;
  if (s.wind.startsWith("Calm")) {
    s.windShort = "Calm";
  } else if (s.wind.startsWith("Variable")) {
    int atIdx = s.wind.indexOf("at ");
    String spd = (atIdx >= 0) ? s.wind.substring(atIdx + 3) : s.wind;
    int sp = spd.indexOf(' ');
    String spdNum = (sp >= 0) ? spd.substring(0, sp) : spd;
    s.windPeakKt = spdNum.toInt();
    s.windShort = "VRB @ " + spdNum + " kt";
  } else if (s.wind.startsWith("From ")) {
    String dir = s.wind.substring(5, 8);
    int atIdx = s.wind.indexOf("at ");
    String spd = "0";
    if (atIdx >= 0) {
      int sp = s.wind.indexOf(' ', atIdx + 3);
      spd = (sp >= 0) ? s.wind.substring(atIdx + 3, sp) : s.wind.substring(atIdx + 3);
    }
    int spdVal = spd.toInt();
    int gstVal = 0;
    int gIdx = s.wind.indexOf("gusting ");
    String gst = "";
    if (gIdx >= 0) {
      int gsp = s.wind.indexOf(' ', gIdx + 8);
      String gStr = (gsp >= 0) ? s.wind.substring(gIdx + 8, gsp) : s.wind.substring(gIdx + 8);
      gstVal = gStr.toInt();
      gst = "G" + gStr;
    }
    s.windPeakKt = max(spdVal, gstVal);
    s.windShort = dir + " @ " + spd + gst + " kt";
  } else {
    s.windShort = s.wind;
  }

  // Visibility short: "10+ statute miles (unlimited)" -> "10+SM"
  int spVis = s.vis.indexOf(' ');
  s.visShort = (spVis > 0) ? (s.vis.substring(0, spVis) + "SM") : s.vis;

  // Altimeter short: "30.08 inHg (1019 hPa)" -> "30.08"
  int spAlt = s.altim.indexOf(' ');
  s.altShort = (spAlt > 0) ? s.altim.substring(0, spAlt) : s.altim;

  // Temp & Dewpoint: "14°C / 9°C (57°F / 48°F)"
  int slash1 = s.temp.indexOf('/');
  int paren = s.temp.indexOf('(');
  if (slash1 > 0 && paren > slash1) {
    s.tempC = s.temp.substring(0, slash1); s.tempC.trim();
    s.dewpC = s.temp.substring(slash1 + 1, paren); s.dewpC.trim();
    int slash2 = s.temp.indexOf('/', paren);
    int closeP = s.temp.indexOf(')', paren);
    if (slash2 > paren && closeP > slash2) {
      s.tempF = s.temp.substring(paren + 1, slash2); s.tempF.trim();
      s.dewpF = s.temp.substring(slash2 + 1, closeP); s.dewpF.trim();
    }
  } else {
    s.tempC = s.temp; s.tempF = s.temp;
    s.dewpC = "--"; s.dewpF = "--";
  }
  s.tempC.replace("°", "");
  s.dewpC.replace("°", "");
  s.tempF.replace("°", "");
  s.dewpF.replace("°", "");

  // Elevation short: "282 ft MSL" -> "282FT"
  int spElev = s.elev.indexOf(" ft");
  s.elevShort = (spElev > 0) ? (s.elev.substring(0, spElev) + "FT") : s.elev;
  s.elevShort.replace(",", "");

  // Density altitude short: "-5 ft (ISA -2°C)" -> "-5FT"
  int spDa = s.da.indexOf(" ft");
  s.daShort = (spDa > 0) ? (s.da.substring(0, spDa) + "FT") : s.da;
  s.daShort.replace(",", "");
  s.hasDa = (s.daShort.length() > 0 && (isDigit(s.daShort[0]) || s.daShort[0] == '-' || s.daShort[0] == '+'));
  s.daFt = s.hasDa ? s.daShort.toInt() : 0;

  // Lowest cloud base heights by cover category from clouds summary
  s.lowestCloudAnyFt = -1;
  s.lowestCloudSctFt = -1;
  s.lowestCloudCeilFt = (s.ceilFt >= 0) ? s.ceilFt : -1;
  s.lowestCloudOvcFt = -1;

  auto scanLayerTag = [&](const char* tag, int rank) {
    int pos = 0;
    size_t tagLen = strlen(tag);
    while ((pos = s.clouds.indexOf(tag, pos)) >= 0) {
      size_t idx = (size_t)pos + tagLen;
      String digits = "";
      while (idx < s.clouds.length()) {
        char c = s.clouds[idx];
        if (isDigit(c)) digits += c;
        else if (c == ',') { /* thousands separator */ }
        else break;
        idx++;
      }
      if (digits.length() > 0) {
        long h = digits.toInt();
        auto updateMin = [&](long& slot) {
          if (slot < 0 || h < slot) slot = h;
        };
        updateMin(s.lowestCloudAnyFt);
        if (rank >= 2) updateMin(s.lowestCloudSctFt);
        if (rank >= 3) updateMin(s.lowestCloudCeilFt);
        if (rank >= 4) updateMin(s.lowestCloudOvcFt);
      }
      pos += (int)tagLen;
    }
  };
  scanLayerTag("FEW ", 1);
  scanLayerTag("SCT ", 2);
  scanLayerTag("BKN ", 3);
  scanLayerTag("OVC ", 4);
  scanLayerTag("VV ",  4);

  // Weather short
  s.wxShort = (s.wx == "None reported" || s.wx.length() == 0) ? "" : s.wx;
  if (s.wxShort.length() > 14) s.wxShort = s.wxShort.substring(0, 14);

  // Extract favored runway end & heading from "Runway 01R favored..." -> favRwyEnd="01R", favRwyHdg=10
  s.favRwyHdg = -1;
  s.favRwyEnd = "";
  int rIdx = s.fav.indexOf("Runway ");
  if (rIdx >= 0) {
    String rest = s.fav.substring(rIdx + 7);
    int sp = rest.indexOf(' ');
    String tok = (sp > 0) ? rest.substring(0, sp) : rest;
    tok.trim();
    tok.toUpperCase();
    s.favRwyEnd = tok;
    int rNum = tok.toInt();
    if (rNum >= 1 && rNum <= 36) s.favRwyHdg = rNum * 10;
  }

  // Approximate magnetic wind direction using magdec if numeric wind exists
  s.windDirMag = -1;
  if (s.wind.startsWith("From ")) {
    int wTrue = s.wind.substring(5, 8).toInt();
    int dec = 0;
    if (s.mag.length() >= 2) {
      int magVal = s.mag.toInt();
      dec = s.mag.endsWith("W") ? -magVal : magVal;
    }
    s.windDirMag = ((wTrue - dec) % 360 + 360) % 360;
  }

  auto cleanLcdAscii = [](String& str, bool keepDeg) {
    str.replace("\xC2\xB7", "|");
    str.replace("\xE2\x80\x93", "-");
    str.replace("\xE2\x80\x94", "-");
    str.replace("\xE2\x80\x98", "'");
    str.replace("\xE2\x80\x99", "'");
    if (!keepDeg) {
      str.replace("\xC2\xB0", "");
    }
  };
  cleanLcdAscii(s.name, false);
  cleanLcdAscii(s.freqs, false);
  cleanLcdAscii(s.fav, false);
  cleanLcdAscii(s.clouds, false);
  cleanLcdAscii(s.windShort, false);
  cleanLcdAscii(s.wxShort, false);
  cleanLcdAscii(s.tafSrc, false);
  cleanLcdAscii(s.tafWindow, false);
  for (size_t i = 0; i < s.tafCount; i++) {
    cleanLcdAscii(s.tafPeriods[i].wind, false);
    cleanLcdAscii(s.tafPeriods[i].clouds, false);
  }
  for (size_t i = 0; i < s.tfrItemCount; i++) {
    cleanLcdAscii(s.tfrs[i].title, false);
  }
  cleanLcdAscii(s.sun.nextText, false);
  cleanLcdAscii(s.dms, true);
  s.dms.replace(", ", " ");
}

static void evaluateAlerts(const StationSnapshot& s, bool& windAlert, bool& cloudAlert, bool& daAlert) {
  windAlert = false;
  cloudAlert = false;
  daAlert = false;
  if (!s.valid || cfgAlertMode == 0) return;

  if (cfgMaxWindKt > 0 && s.windPeakKt >= (int)cfgMaxWindKt) {
    windAlert = true;
  }
  if (cfgMaxDaFt > 0 && s.hasDa && s.daFt >= cfgMaxDaFt) {
    daAlert = true;
  }
  if (cfgMinCloudType > 0) {
    long h = -1;
    if (cfgMinCloudType == 1) h = s.lowestCloudAnyFt;
    else if (cfgMinCloudType == 2) h = s.lowestCloudSctFt;
    else if (cfgMinCloudType == 3) h = s.lowestCloudCeilFt;
    else if (cfgMinCloudType == 4) h = s.lowestCloudOvcFt;
    if (h >= 0 && h <= (long)cfgMinCloudFt) {
      cloudAlert = true;
    }
  }
}

static void renderCurrentPage() {
  if (!currentStation.valid) return;

  time_t nowUtc = time(nullptr);
  time_t obsUtc = parseIsoUtc(currentStation.obsIso);

  DisplayMeta meta;
  meta.localHHMM = formatHHMM(nowUtc, currentStation.tzOffSec);
  meta.metarHHMM = formatHHMM(obsUtc, currentStation.tzOffSec);
  meta.metarAgeMin = -1;
  if (nowUtc > 1700000000 && obsUtc > 1700000000) {
    long diffSec = (long)(nowUtc - obsUtc);
    meta.metarAgeMin = (diffSec > 0) ? (int)((diffSec + 30L) / 60L) : 0;
  }
  meta.metarStale = (meta.metarAgeMin > 70);
  meta.page = currentPage;
  meta.pageMask = getAirportPageMask(currentStation.id);
  meta.rotTotal = (int)airportCount;
  meta.rotIndex = 0;
  for (size_t i = 0; i < airportCount; i++) {
    if (airportList[i] == currentStation.id) {
      meta.rotIndex = (int)i + 1;
      break;
    }
  }
  meta.ipStr = WiFi.localIP().toString();
  meta.hostLocal = activeHostname + ".local";
  meta.useFahrenheit = cfgUseF;
  evaluateAlerts(currentStation, meta.alertWind, meta.alertClouds, meta.alertDa);
  meta.alertColorId = cfgAlertColor;
  meta.alertBlinkOn = (cfgAlertMode == 2) ? true : alertBlinkPhase;
  lastDrawnMinute = meta.localHHMM;

  if (currentPage == 1) {
    display->renderPage1(currentStation, meta);
  } else if (currentPage == 2) {
    display->renderPage2(currentStation, meta);
  } else if (currentPage == 3) {
    display->renderPage3(currentStation, meta);
  } else if (currentPage == 4) {
    display->renderPage4(currentStation, meta);
  } else {
    display->renderPage5(currentStation, meta);
  }
}

static bool fetchStationSnapshot(const String& airportId, const String& apiBaseUrl, StationSnapshot& next,
                                 int& outHttpCode, String& outJsonErr) {
  unsigned long fetchStartMs = millis();
  String url = apiBaseUrl + "/api/station?id=" + airportId + "&compact=1";
  outHttpCode = -1;
  outJsonErr = "";
  String body;

  for (int attempt = 0; attempt < 2; attempt++) {
    HTTPClient http;
    WiFiClientSecure secureClient;
    bool began = false;

    if (url.startsWith("https://")) {
      secureClient.setInsecure();
      began = http.begin(secureClient, url);
    } else {
      began = http.begin(url);
    }

    if (!began) {
      outHttpCode = -2;
      outJsonErr = url;
      return false;
    }

    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    http.setReuse(false);
    int code = http.GET();
    outHttpCode = code;
    if (code == 200) {
      body = http.getString();
      http.end();
      Serial.printf("[fetch] %s OK (%u B) in %lums\n", airportId.c_str(), (unsigned)body.length(), millis() - fetchStartMs);
      break;
    }
    http.end();
    Serial.printf("[fetch] %s attempt %d failed: HTTP %d\n", airportId.c_str(), attempt + 1, code);
    if (attempt == 0 && (code < 0 || code >= 500)) {
      delay(450);
      continue;
    }
    break;
  }

  if (outHttpCode != 200) {
    return false;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    outJsonErr = err.c_str();
    return false;
  }

  next.valid = true;
  next.id = doc["id"] | airportId;
  next.name = doc["name"] | "";
  next.state = doc["st"] | "";
  next.tzAbbr = doc["tzAbbr"] | "UTC";
  next.tzOffSec = doc["tzOff"] | 0L;
  next.obsIso = doc["obsIso"] | "";
  next.flt = doc["flt"] | "UNK";
  next.wind = doc["wind"] | "";
  next.vis = doc["vis"] | "";
  next.wx = doc["wx"] | "";
  next.clouds = doc["clouds"] | "";
  next.ceilFt = doc["ceil"] | -1L;
  next.temp = doc["temp"] | "";
  next.altim = doc["altim"] | "";
  next.elev = doc["elev"] | "";
  next.da = doc["da"] | "";
  next.raw = doc["raw"] | "";
  next.src = doc["src"] | "";
  next.dms = doc["dms"] | "";
  next.mag = doc["mag"] | "";
  next.fav = doc["fav"] | "";
  next.freqs = doc["freqs"] | "";

  JsonArray rwys = doc["rwys"].as<JsonArray>();
  next.runwayCount = 0;
  for (JsonObject r : rwys) {
    if (next.runwayCount >= 6) break;
    next.runways[next.runwayCount].id = r["id"] | "";
    next.runways[next.runwayCount].dim = r["dim"] | "";
    next.runways[next.runwayCount].sfc = r["sfc"] | "";
    next.runwayCount++;
  }

  // TAF (Page 3)
  if (!doc["taf"].isNull() && doc["taf"].is<JsonObject>()) {
    JsonObject taf = doc["taf"].as<JsonObject>();
    next.tafValid = true;
    next.tafSrc = taf["src"] | next.id;
    next.tafWindow = taf["valid"] | "";
    JsonArray periods = taf["p"].as<JsonArray>();
    next.tafCount = 0;
    for (JsonObject p : periods) {
      if (next.tafCount >= 4) break;
      next.tafPeriods[next.tafCount].time = p["t"] | "";
      next.tafPeriods[next.tafCount].flt = p["flt"] | "UNK";
      next.tafPeriods[next.tafCount].wind = p["w"] | "";
      next.tafPeriods[next.tafCount].vis = p["v"] | "";
      next.tafPeriods[next.tafCount].clouds = p["c"] | "";
      next.tafCount++;
    }
  }

  // TFRs (Page 4)
  if (!doc["tfrs"].isNull() && doc["tfrs"].is<JsonObject>()) {
    JsonObject tfrs = doc["tfrs"].as<JsonObject>();
    next.tfrLoaded = true;
    next.tfrCount = tfrs["n"] | 0;
    next.tfrUsTotal = tfrs["us"] | 0;
    JsonArray items = tfrs["items"].as<JsonArray>();
    next.tfrItemCount = 0;
    for (JsonObject item : items) {
      if (next.tfrItemCount >= 3) break;
      next.tfrs[next.tfrItemCount].id = item["id"] | "";
      next.tfrs[next.tfrItemCount].type = item["typ"] | "TFR";
      next.tfrs[next.tfrItemCount].distNm = item["d"] | 0.0f;
      next.tfrs[next.tfrItemCount].bearing = item["brg"] | "";
      next.tfrs[next.tfrItemCount].inside = item["in"] | false;
      next.tfrs[next.tfrItemCount].title = item["txt"] | "";
      next.tfrItemCount++;
    }
  }

  // Solar / Twilight (Page 5)
  if (!doc["sun"].isNull() && doc["sun"].is<JsonObject>()) {
    JsonObject sun = doc["sun"].as<JsonObject>();
    next.sun.valid = true;
    next.sun.phase = sun["ph"] | "";
    next.sun.nextText = sun["nxt"] | "";
    next.sun.dawn = sun["cd"] | "--:--";
    next.sun.rise = sun["sr"] | "--:--";
    next.sun.noon = sun["sn"] | "--:--";
    next.sun.set = sun["ss"] | "--:--";
    next.sun.dusk = sun["cdsk"] | "--:--";
    next.sun.night6157 = sun["nc"] | "--:--";
    next.sun.daylight = sun["dl"] | "--";
    JsonArray bar = sun["b"].as<JsonArray>();
    for (size_t i = 0; i < 5 && i < bar.size(); i++) {
      next.sun.bar[i] = bar[i] | 0.0f;
    }
  }

  deriveCompactFields(next);
  return true;
}

static bool fetchStation(const String& airportId, bool quietOnError = false) {
  if (WiFi.status() != WL_CONNECTED) {
    if (!quietOnError || !currentStation.valid) {
      display->renderStatus("WiFi Disconnected", "Reconnecting...");
    }
    nextFetchIntervalMs = 15000UL;
    return false;
  }

  std::unique_ptr<StationSnapshot> next(new StationSnapshot());
  int httpCode = -1;
  String jsonErr;
  if (!fetchStationSnapshot(airportId, cfgApiBase, *next, httpCode, jsonErr)) {
    if (quietOnError && currentStation.valid && currentStation.id == airportId) {
      nextFetchIntervalMs = 20000UL;
      return false;
    }
    if (httpCode == -2) {
      display->renderStatus("URL Error", jsonErr);
    } else if (httpCode == 200 && jsonErr.length()) {
      display->renderStatus("JSON Error", jsonErr.c_str());
    } else {
      display->renderStatus("Fetch Error", "HTTP " + String(httpCode) + " for " + airportId + "|Retrying in 15s...");
    }
    nextFetchIntervalMs = 15000UL;
    return false;
  }

  currentStation = *next;
  cfgActiveId = next->id;
  nextFetchIntervalMs = METAR_REFRESH_MS;
  return true;
}

static String getNextAirportId() {
  if (airportCount < 2) return "";
  int curIdx = -1;
  for (size_t i = 0; i < airportCount; i++) {
    if (airportList[i] == cfgActiveId) { curIdx = (int)i; break; }
  }
  size_t nextIdx = (curIdx < 0) ? 0 : (size_t)((curIdx + 1) % airportCount);
  return airportList[nextIdx];
}

static void invalidatePreload() {
  if (!prefetchMutex) return;
  xSemaphoreTake(prefetchMutex, portMAX_DELAY);
  preloadedStation.valid = false;
  preloadedId = "";
  preloadedAtMs = 0;
  lastPrefetchFailId = "";
  lastPrefetchFailMs = 0;
  xSemaphoreGive(prefetchMutex);
}

static void requestPrefetchNextAirport() {
  if (airportCount < 2 || WiFi.status() != WL_CONNECTED || otaActive || prefetchInFlight || !prefetchTaskHandle || !prefetchMutex) {
    return;
  }
  String nextId = getNextAirportId();
  if (!nextId.length() || nextId == cfgActiveId) return;

  bool shouldSkip = false;
  unsigned long now = millis();
  xSemaphoreTake(prefetchMutex, portMAX_DELAY);
  if (preloadedStation.valid && preloadedId == nextId && (now - preloadedAtMs < METAR_REFRESH_MS)) {
    shouldSkip = true;
  } else if (nextId == lastPrefetchFailId && (now - lastPrefetchFailMs < 15000UL)) {
    shouldSkip = true;
  } else {
    prefetchReqId = nextId;
    prefetchApiBase = cfgApiBase;
  }
  xSemaphoreGive(prefetchMutex);

  if (!shouldSkip) {
    xTaskNotifyGive(prefetchTaskHandle);
  }
}

static void prefetchTaskLoop(void* /*param*/) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    if (otaActive || WiFi.status() != WL_CONNECTED || !prefetchMutex) continue;

    String targetId;
    String apiBase;
    bool alreadyReady = false;
    unsigned long now = millis();
    xSemaphoreTake(prefetchMutex, portMAX_DELAY);
    targetId = prefetchReqId;
    apiBase = prefetchApiBase;
    if (!targetId.length() || (preloadedStation.valid && preloadedId == targetId && (now - preloadedAtMs < METAR_REFRESH_MS))) {
      alreadyReady = true;
    }
    xSemaphoreGive(prefetchMutex);

    if (alreadyReady || !targetId.length()) continue;

    prefetchInFlight = true;
    std::unique_ptr<StationSnapshot> snap(new StationSnapshot());
    int code = -1;
    String jsonErr;
    bool ok = fetchStationSnapshot(targetId, apiBase, *snap, code, jsonErr);
    unsigned long doneMs = millis();

    xSemaphoreTake(prefetchMutex, portMAX_DELAY);
    if (ok && targetId == prefetchReqId) {
      preloadedStation = *snap;
      preloadedId = targetId;
      preloadedAtMs = doneMs;
      lastPrefetchFailId = "";
      Serial.printf("[prefetch] %s ready\n", targetId.c_str());
    } else if (!ok) {
      lastPrefetchFailId = targetId;
      lastPrefetchFailMs = doneMs;
    }
    xSemaphoreGive(prefetchMutex);
    prefetchInFlight = false;
  }
}

static void advanceAirport() {
  if (airportCount < 2) return;
  String nextId = getNextAirportId();
  if (!nextId.length()) return;

  std::unique_ptr<StationSnapshot> ready(new StationSnapshot());
  bool usedPreload = false;
  if (prefetchMutex) {
    xSemaphoreTake(prefetchMutex, portMAX_DELAY);
    if (preloadedStation.valid && preloadedId == nextId && (millis() - preloadedAtMs < 300000UL)) {
      *ready = preloadedStation;
      preloadedStation.valid = false;
      preloadedId = "";
      preloadedAtMs = 0;
      usedPreload = true;
    }
    xSemaphoreGive(prefetchMutex);
  }

  if (usedPreload) {
    if (cfgAirportWipe) {
      display->prepareAirportTransition();
    }
    currentStation = *ready;
    cfgActiveId = ready->id;
    currentPage = 1;
    nextFetchIntervalMs = METAR_REFRESH_MS;
    lastFetchMs = millis();
    saveSettings();
    renderCurrentPage();
    Serial.printf("[switch] %s instant (preloaded)\n", cfgActiveId.c_str());
    requestPrefetchNextAirport();
    return;
  }

  // Fallback if user switched before background preload completed: keep current screen visible (no loading box).
  int code = -1;
  String jsonErr;
  if (WiFi.status() == WL_CONNECTED && fetchStationSnapshot(nextId, cfgApiBase, *ready, code, jsonErr)) {
    if (cfgAirportWipe) {
      display->prepareAirportTransition();
    }
    currentStation = *ready;
    cfgActiveId = ready->id;
    currentPage = 1;
    nextFetchIntervalMs = METAR_REFRESH_MS;
    lastFetchMs = millis();
    saveSettings();
    renderCurrentPage();
    requestPrefetchNextAirport();
  } else {
    nextFetchIntervalMs = 15000UL;
  }
}

static String htmlEscape(const String& in) {
  String out = in;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  out.replace("\"", "&quot;");
  return out;
}

static String fltBadgeStyle(const String& flt) {
  if (flt == "VFR")  return "background:#18e048;color:#050608";
  if (flt == "MVFR") return "background:#2b82ff;color:#050608";
  if (flt == "IFR")  return "background:#ff3838;color:#fff";
  if (flt == "LIFR") return "background:#df38ff;color:#fff";
  return "background:#64748b;color:#fff";
}

static String alertCssColor(uint8_t id) {
  switch (id) {
    case 1:  return "#ff9429";
    case 2:  return "#f8e016";
    case 3:  return "#df38ff";
    case 4:  return "#22d3ee";
    default: return "#ff3838";
  }
}

static const char WEB_CSS[] PROGMEM = R"raw(*{box-sizing:border-box}
body{font-family:-apple-system,system-ui,sans-serif;background:#070b12;color:#eef4fb;padding:0 12px 28px;max-width:560px;margin:0 auto;-webkit-text-size-adjust:100%}
.hdr{background:#070b12;padding:12px 0 10px;border-bottom:1px solid #1e2d44;margin-bottom:12px}
.brand{display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.brand h1{font-size:17px;margin:0;color:#f8e016;letter-spacing:.04em;margin-right:auto}
.badge{padding:3px 9px;border-radius:6px;font-size:12px;font-weight:800}
.qact{display:flex;gap:6px;margin-top:8px}
.qact a{flex:1;padding:7px 8px;border-radius:8px;border:1px solid #2b3b52;background:#152132;color:#fff;font-size:12px;font-weight:700;text-align:center;text-decoration:none}
.toast{background:rgba(36,236,82,.14);border:1px solid rgba(36,236,82,.5);color:#86efac;padding:8px 12px;border-radius:8px;font-size:13px;font-weight:700;margin-bottom:12px}
.card{background:#101926;border:1px solid #233349;border-radius:12px;padding:14px;margin-bottom:12px}
h2{margin:0 0 6px;font-size:16px;color:#f8e016}
label{display:block;font-size:12px;color:#8ea4be;margin:10px 0 4px;font-weight:600}
input,select{width:100%;padding:9px 10px;border-radius:8px;border:1px solid #2b3b52;background:#05080d;color:#fff;font-size:16px}
.row{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.btns{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px}
button,a.btn{padding:10px 12px;border-radius:8px;border:1px solid #2b3b52;background:#152132;color:#fff;font-weight:700;text-decoration:none;cursor:pointer;font-size:13px;text-align:center}
button.primary,a.btn.primary{background:#f8e016;color:#050608;border:none;width:100%;font-size:15px;padding:12px}
button.danger,a.btn.danger{border-color:#ef4444;color:#fca5a5}
.kv{display:grid;grid-template-columns:1fr 1fr;gap:8px;font-size:13px;margin-top:8px}
.kv div{background:#09101a;border:1px solid #1a273b;border-radius:8px;padding:7px 9px}
.kv b{display:block;font-size:11px;color:#7f91a8;margin-bottom:2px}
.chips{display:flex;flex-wrap:wrap;gap:6px;margin-top:8px}
.chip{padding:6px 10px;border-radius:999px;border:1px solid #2b3b52;background:#09101a;color:#eef4fb;font-size:12px;cursor:pointer}
.add-row{display:flex;gap:8px;align-items:center}
.add-row input{flex:1;text-transform:uppercase}
.add-row button{white-space:nowrap;flex-shrink:0}
.pg-row{display:flex;flex-wrap:wrap;gap:5px;margin-top:6px}
.pg-pill{display:inline-flex;align-items:center;gap:4px;padding:5px 8px;border-radius:7px;border:1px solid #26364d;background:#0e1623;color:#dbe7f5;font-size:12px;font-weight:700;cursor:pointer;margin:0;width:auto}
.pg-pill input{width:14px;height:14px;padding:0;margin:0;accent-color:#4da3ff}
.pg-pill.lock{border-color:rgba(248,224,22,.45);background:rgba(248,224,22,.08);color:#f8e016;cursor:not-allowed;opacity:.9}
.apt-card{background:#09101a;border:1px solid #1e2d44;border-radius:10px;padding:9px;margin-top:8px}
.apt-head{display:flex;align-items:center;gap:6px;margin-bottom:6px}
.apt-id{font-size:15px;font-weight:800;color:#f8e016;margin-right:auto}
.apt-act{padding:3px 8px;border-radius:6px;border:1px solid #2b3b52;background:#101926;color:#9cb0c9;font-size:11px;font-weight:700;cursor:pointer}
.apt-act.on{border-color:#24ec52;background:rgba(36,236,82,.14);color:#86efac}
.apt-del{padding:2px 8px;border-radius:6px;border:1px solid #3b2430;background:#1a0e14;color:#fca5a5;font-size:13px;font-weight:800;cursor:pointer}
@media(max-width:420px){.row{grid-template-columns:1fr}})raw";

static const char WEB_JS[] PROGMEM = R"raw((function(){
const PGS=[[1,'METAR',1],[2,'APT',0],[4,'TAF',0],[8,'TFR',0],[16,'SUN',0]];
const hv=document.getElementById('airportsVal'),act=document.getElementById('actIn'),lst=document.getElementById('aptList');
let items=(hv.value||'').split(',').map(s=>{
  const p=s.trim().toUpperCase().split(':');
  const id=(p[0]||'').replace(/[^A-Z0-9]/g,'');
  let m=p.length>1?parseInt(p[1],10):31;
  if(!Number.isFinite(m)||m<=0)m=31;
  return id.length>=3&&id.length<=4?{id,mask:(m&31)|1}:null;
}).filter(Boolean);
if(!items.length)items=[{id:'KPAO',mask:31}];
function writeVal(){
  hv.value=items.map(x=>x.mask===31?x.id:x.id+':'+x.mask).join(',');
}
function draftMask(){
  let m=1;
  document.querySelectorAll('#draftPgs input').forEach(c=>{if(c.checked)m|=parseInt(c.dataset.bit,10)||0;});
  return (m&31)|1;
}
function render(){
  lst.textContent='';
  const cur=act.value.trim().toUpperCase();
  items.forEach((it,idx)=>{
    const c=document.createElement('div');c.className='apt-card';
    const h=document.createElement('div');h.className='apt-head';
    const sp=document.createElement('span');sp.className='apt-id';sp.textContent=it.id;h.appendChild(sp);
    const ab=document.createElement('button');ab.type='button';ab.className='apt-act'+(it.id===cur?' on':'');
    ab.textContent=it.id===cur?'Active':'Set Active';
    ab.onclick=()=>{act.value=it.id;render();};h.appendChild(ab);
    if(items.length>1){
      const db=document.createElement('button');db.type='button';db.className='apt-del';db.textContent='x';
      db.onclick=()=>{items.splice(idx,1);writeVal();render();};h.appendChild(db);
    }
    const pr=document.createElement('div');pr.className='pg-row';
    PGS.forEach(([bit,lbl,lk])=>{
      const lb=document.createElement('label');lb.className='pg-pill'+(lk?' lock':'');
      const cb=document.createElement('input');cb.type='checkbox';cb.checked=(it.mask&bit)!==0;cb.disabled=!!lk;
      if(!lk)cb.onchange=()=>{it.mask=cb.checked?(it.mask|bit):((it.mask&~bit)|1);writeVal();};
      lb.appendChild(cb);lb.appendChild(document.createTextNode(lbl));pr.appendChild(lb);
    });
    c.appendChild(h);c.appendChild(pr);lst.appendChild(c);
  });
}
window.addApt=function(){
  const ni=document.getElementById('newApt');
  const id=ni.value.trim().toUpperCase().replace(/[^A-Z0-9]/g,'');
  if(id.length<3||id.length>4)return;
  const ex=items.find(x=>x.id===id);
  const m=draftMask();
  if(ex)ex.mask=m;
  else if(items.length<20)items.push({id,mask:m});
  ni.value='';writeVal();render();
};
window.scanWifi=async function(){
  const b=document.getElementById('scanBtn'),l=document.getElementById('scanList');
  b.textContent='Scanning...';b.disabled=true;l.textContent='';
  try{
    const r=await fetch('/scan-wifi');const d=await r.json();
    (d.networks||[]).forEach(n=>{
      const c=document.createElement('button');c.type='button';c.className='chip';
      c.textContent=n.ssid+' ('+n.rssi+'dBm)';
      c.onclick=()=>{document.getElementById('ssidIn').value=n.ssid;};
      l.appendChild(c);
    });
    if(!l.children.length)l.textContent='No networks found.';
  }catch{l.textContent='Scan failed.';}
  b.textContent='Scan Nearby Networks';b.disabled=false;
};
act.addEventListener('input',render);
document.getElementById('dispForm').addEventListener('submit',()=>{window.addApt();writeVal();});
writeVal();render();
})();)raw";

static void sendReliableResponse(int code, const char* contentType, const char* data, size_t len,
                                 const char* extraHeaders = nullptr) {
  WiFiClient client = localWeb.client();
  if (!client || !client.connected()) return;
  client.setNoDelay(true);
  client.setTimeout(3);

  const char* statusText = (code == 200) ? "OK" : (code == 204) ? "No Content" : (code == 302) ? "Found" : "Error";
  char hdr[320];
  int hdrLen = snprintf(
    hdr, sizeof(hdr),
    "HTTP/1.1 %d %s\r\n"
    "Content-Type: %s\r\n"
    "Content-Length: %u\r\n"
    "%s"
    "Connection: close\r\n\r\n",
    code, statusText, contentType, (unsigned)len,
    extraHeaders ? extraHeaders : "Cache-Control: no-store\r\n"
  );
  if (hdrLen > 0) {
    client.write((const uint8_t*)hdr, (size_t)min(hdrLen, (int)sizeof(hdr) - 1));
  }

  static constexpr size_t CHUNK = 1024;
  uint8_t sramBuf[CHUNK];
  size_t sent = 0;
  unsigned long deadline = millis() + 15000UL;
  while (sent < len && client.connected() && (long)(deadline - millis()) > 0) {
    size_t n = min(CHUNK, len - sent);
    memcpy(sramBuf, data + sent, n);
    size_t w = client.write(sramBuf, n);
    if (w == 0) {
      delay(15);
      if (!client.connected()) break;
      continue;
    }
    sent += w;
    if (sent < len) {
      yield();
      delay(2);
    }
  }
  client.flush();
}

static void handleWebRoot() {
  String html;
  html.reserve(7168);
  html += F(
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1,viewport-fit=cover'>"
  );
  html += "<title>Mini-METAR Settings — " + htmlEscape(activeHostname + ".local") + "</title>";
  html += F("<link rel='stylesheet' href='/s.css?v=2'></head><body>");

  html += "<div class='hdr'><div class='brand'><h1>MINI-METAR</h1>";
  if (currentStation.valid) {
    html += "<span class='badge' style='" + fltBadgeStyle(currentStation.flt) + "'>" +
            htmlEscape(currentStation.id) + " · " + htmlEscape(currentStation.flt) + "</span>";
  } else {
    html += "<span class='badge' style='background:#334155;color:#fff'>CONNECTING</span>";
  }
  html += "</div><div class='qact'>"
          "<a href='/page'>Next Page</a>"
          "<a href='/next'>Next Airport</a>"
          "<a href='/refresh'>Refresh Now</a>"
          "</div></div>";

  if (localWeb.hasArg("saved")) {
    html += "<div class='toast'>Settings saved and applied.</div>";
  }

  // Unified Settings Form: Display & Airports + Personal Minimum Alerts + API URL
  html += "<form id='dispForm' action='/save' method='POST'>"
          "<div class='card'>"
          "<input type='hidden' id='airportsVal' name='airports' value='" + htmlEscape(serializeAirportsCfg()) + "'>"
          "<h2>Display &amp; Airports</h2>"
          "<label>Active Airport (ICAO / FAA)</label>"
          "<input id='actIn' name='active' maxlength='4' value='" + htmlEscape(cfgActiveId) + "'>"
          "<label>Add Airport &amp; Select Pages (max 20)</label>"
          "<div class='add-row'><input id='newApt' maxlength='4' placeholder='Add ID (e.g. KSQL)'><button type='button' onclick='addApt()'>+ Add</button></div>"
          "<div class='pg-row' id='draftPgs'>"
          "<label class='pg-pill lock' title='METAR is always included'><input type='checkbox' data-bit='1' checked disabled>METAR</label>"
          "<label class='pg-pill'><input type='checkbox' data-bit='2' checked>APT</label>"
          "<label class='pg-pill'><input type='checkbox' data-bit='4' checked>TAF</label>"
          "<label class='pg-pill'><input type='checkbox' data-bit='8' checked>TFR</label>"
          "<label class='pg-pill'><input type='checkbox' data-bit='16' checked>SUN</label>"
          "</div>"
          "<label>Configured Airports</label>"
          "<div id='aptList'></div>"
          "<div class='row'><div><label>Airport Rotation</label><select name='rot'>";
  for (unsigned long opt : {0UL, 1UL, 30UL, 60UL, 75UL, 150UL, 300UL}) {
    String label = "Off";
    if (opt == 1UL) label = "1 Full Loop (per airport)";
    else if (opt == 30UL) label = "30 sec";
    else if (opt == 60UL) label = "60 sec";
    else if (opt == 75UL) label = "1m 15s (1 loop)";
    else if (opt == 150UL) label = "2m 30s (2 loops)";
    else if (opt == 300UL) label = "5m";
    html += "<option value='" + String(opt) + "'" + (cfgRotSec == opt ? " selected" : "") + ">" + label + "</option>";
  }
  html += "</select></div><div><label>Page Auto-Cycle</label><select name='pageSec'>";
  for (unsigned long opt : {0UL, 15UL, 30UL}) {
    html += "<option value='" + String(opt) + "'" + (cfgPageSec == opt ? " selected" : "") + ">" +
            (opt == 0 ? "Off" : String(opt) + " sec") + "</option>";
  }
  html += "</select></div></div>"
          "<div class='row'><div><label>Temperature Unit</label><select name='unit'>"
          "<option value='F'" + String(cfgUseF ? " selected" : "") + ">Fahrenheit (°F)</option>"
          "<option value='C'" + String(!cfgUseF ? " selected" : "") + ">Celsius (°C)</option>"
          "</select></div><div><label>Brightness (<span id='bv'>" + String(cfgBrightness) + "</span>%)</label>"
          "<input type='range' name='bright' min='15' max='100' value='" + String(cfgBrightness) +
          "' oninput=\"document.getElementById('bv').textContent=this.value\"></div></div>";
  if (display->supportsPixelScale()) {
    html += "<div class='row'><div>";
  }
  html += "<label>Display Orientation</label><select name='orient'>"
          "<option value='0'" + String(cfgOrientMode == 0 ? " selected" : "") + ">Auto (IMU if present)</option>"
          "<option value='1'" + String(cfgOrientMode == 1 ? " selected" : "") + ">Flipped 180°</option>"
          "<option value='2'" + String(cfgOrientMode == 2 ? " selected" : "") + ">Normal (Default)</option>"
          "</select>";
  if (display->supportsPixelScale()) {
    html += "</div><div><label>Display Style</label><select name='pixScale'>"
            "<option value='4'" + String(cfgPixelScale != 5 ? " selected" : "") + ">4x LED — Auto 2x Small Text (Default)</option>"
            "<option value='5'" + String(cfgPixelScale == 5 ? " selected" : "") + ">Desk LED — Native + 4px Grid</option>"
            "</select></div></div>";
  }
  if (display->supportsAirportTransition()) {
    html += "<label>Airport Transition</label><select name='aptWipe'>"
            "<option value='1'" + String(cfgAirportWipe ? " selected" : "") + ">3D Airplane Wipe</option>"
            "<option value='0'" + String(!cfgAirportWipe ? " selected" : "") + ">Instant Cut (Preloaded)</option>"
            "</select>";
  }
  html += "</div>"
          "<div class='card'>"
          "<h2>Personal Minimum Alerts</h2>"
          "<small style='color:#8ea4be'>Highlights or flashes exceeded limits on Page 1. Set 0 or Off to disable.</small>"
          "<div class='row'><div><label>Highlight Style</label><select name='alMode'>"
          "<option value='0'" + String(cfgAlertMode == 0 ? " selected" : "") + ">Off</option>"
          "<option value='1'" + String(cfgAlertMode == 1 ? " selected" : "") + ">Flash</option>"
          "<option value='2'" + String(cfgAlertMode == 2 ? " selected" : "") + ">Solid Highlight</option>"
          "</select></div><div><label>Highlight Color</label><select name='alCol'>"
          "<option value='0'" + String(cfgAlertColor == 0 ? " selected" : "") + ">Red</option>"
          "<option value='1'" + String(cfgAlertColor == 1 ? " selected" : "") + ">Orange</option>"
          "<option value='2'" + String(cfgAlertColor == 2 ? " selected" : "") + ">Yellow</option>"
          "<option value='3'" + String(cfgAlertColor == 3 ? " selected" : "") + ">Magenta</option>"
          "<option value='4'" + String(cfgAlertColor == 4 ? " selected" : "") + ">Cyan</option>"
          "</select></div></div>"
          "<div class='row'><div><label>Max Wind / Gust (kt, now " + String(currentStation.windPeakKt) + ")</label>"
          "<input type='number' name='alWind' min='0' max='150' value='" + String(cfgMaxWindKt) + "'></div>"
          "<div><label>Max Density Alt (ft, now " + (currentStation.hasDa ? String(currentStation.daFt) : String("--")) + ")</label>"
          "<input type='number' name='alDa' min='0' max='20000' step='100' value='" + String(cfgMaxDaFt) + "'></div></div>"
          "<div class='row'><div><label>Lowest Cloud Layer Type</label><select name='alCldT'>"
          "<option value='0'" + String(cfgMinCloudType == 0 ? " selected" : "") + ">Off</option>"
          "<option value='1'" + String(cfgMinCloudType == 1 ? " selected" : "") + ">Any Layer (FEW+)</option>"
          "<option value='2'" + String(cfgMinCloudType == 2 ? " selected" : "") + ">Scattered+ (SCT/BKN/OVC)</option>"
          "<option value='3'" + String(cfgMinCloudType == 3 ? " selected" : "") + ">Ceiling Only (BKN/OVC/VV)</option>"
          "<option value='4'" + String(cfgMinCloudType == 4 ? " selected" : "") + ">Overcast Only (OVC/VV)</option>"
          "</select></div><div><label>Lowest Cloud Height (ft AGL)</label>"
          "<input type='number' name='alCldFt' min='0' max='25000' step='100' value='" + String(cfgMinCloudFt) + "'></div></div>"
          "</div>"
          "<div class='card'>"
          "<h2>API Server</h2>"
          "<label>API Server URL</label>"
          "<input name='apiBase' value='" + htmlEscape(cfgApiBase) + "'>"
          "<div class='btns'><button class='primary' type='submit'>Save All Settings</button></div>"
          "</div></form>";

  // Separate Wi-Fi Network Form
  html += "<form class='card' action='/save-wifi' method='POST'>"
          "<h2>Wi-Fi Network</h2>"
          "<div class='kv'>"
          "<div><b>Local URL</b>" + htmlEscape(activeHostname + ".local") + "</div>"
          "<div><b>IP Address</b>" + htmlEscape(WiFi.localIP().toString()) + "</div>"
          "<div><b>SSID</b>" + htmlEscape(WiFi.SSID()) + "</div>"
          "<div><b>Signal</b>" + String(WiFi.RSSI()) + " dBm</div>"
          "</div>"
          "<div class='btns'><button type='button' id='scanBtn' onclick='scanWifi()'>Scan Nearby Networks</button></div>"
          "<div id='scanList' class='chips'></div>"
          "<label>Wi-Fi SSID</label>"
          "<input id='ssidIn' name='ssid' maxlength='32' value='" + htmlEscape(WiFi.SSID()) + "' required>"
          "<label>Wi-Fi Password</label>"
          "<input type='password' name='pass' maxlength='64' placeholder='Leave blank if open network'>"
          "<div class='btns'>"
          "<button class='primary' type='submit'>Connect &amp; Save Wi-Fi</button>"
          "<a class='btn' style='flex:1' href='/diag'>Diagnostics</a>"
          "<a class='btn danger' style='flex:1' href='/reset-wifi' onclick=\"return confirm('Clear WiFi and open setup portal?')\">Reset WiFi Portal</a>"
          "</div></form>"
          "<form class='card' action='/update' method='POST' enctype='multipart/form-data'>"
          "<h2>Firmware Update (OTA)</h2>"
          "<small style='color:#8ea4be'>Upload a compiled <code>firmware.bin</code> over Wi-Fi, or run <code>pio run -d esp32 -e elecrow-crowpanel-7-ota -t upload</code>.</small>"
          "<label>Firmware Binary (.bin)</label>"
          "<input type='file' name='firmware' accept='.bin' required>"
          "<div class='btns'><button class='primary' type='submit'>Upload &amp; Flash Firmware</button></div>"
          "</form>";

  html += "<script defer src='/s.js?v=3'></script></body></html>";
  sendReliableResponse(200, "text/html; charset=utf-8", html.c_str(), html.length());
}

static void handleWebSave() {
  bool needRefetch = false;

  if (localWeb.hasArg("airports") && localWeb.arg("airports") != cfgAirports) {
    cfgAirports = localWeb.arg("airports");
  }
  if (localWeb.hasArg("active")) {
    String a = localWeb.arg("active");
    a.trim();
    a.toUpperCase();
    if (a.length() >= 3 && a.length() <= 4 && a != cfgActiveId) {
      cfgActiveId = a;
      needRefetch = true;
    }
  }
  if (localWeb.hasArg("rot")) cfgRotSec = (unsigned long)localWeb.arg("rot").toInt();
  if (localWeb.hasArg("pageSec")) cfgPageSec = (unsigned long)localWeb.arg("pageSec").toInt();
  if (localWeb.hasArg("unit")) cfgUseF = (localWeb.arg("unit") != "C");
  if (localWeb.hasArg("bright")) {
    int b = localWeb.arg("bright").toInt();
    cfgBrightness = (uint8_t)constrain(b, 15, 100);
    display->setBrightness(cfgBrightness);
  }
  if (localWeb.hasArg("orient")) {
    cfgOrientMode = (uint8_t)constrain(localWeb.arg("orient").toInt(), 0, 2);
    display->setOrientationMode(cfgOrientMode);
  }
  if (localWeb.hasArg("pixScale")) {
    cfgPixelScale = (localWeb.arg("pixScale").toInt() == 5) ? 5 : 4;
    display->setPixelScale(cfgPixelScale);
  }
  if (localWeb.hasArg("aptWipe")) {
    cfgAirportWipe = (localWeb.arg("aptWipe") != "0");
  }
  if (localWeb.hasArg("alMode")) {
    cfgAlertMode = (uint8_t)constrain(localWeb.arg("alMode").toInt(), 0, 2);
    alertBlinkPhase = true;
  }
  if (localWeb.hasArg("alCol")) {
    cfgAlertColor = (uint8_t)constrain(localWeb.arg("alCol").toInt(), 0, 4);
  }
  if (localWeb.hasArg("alWind")) {
    cfgMaxWindKt = (uint16_t)constrain(localWeb.arg("alWind").toInt(), 0, 150);
  }
  if (localWeb.hasArg("alDa")) {
    cfgMaxDaFt = constrain(localWeb.arg("alDa").toInt(), 0, 25000);
  }
  if (localWeb.hasArg("alCldT")) {
    cfgMinCloudType = (uint8_t)constrain(localWeb.arg("alCldT").toInt(), 0, 4);
  }
  if (localWeb.hasArg("alCldFt")) {
    cfgMinCloudFt = (uint16_t)constrain(localWeb.arg("alCldFt").toInt(), 0, 25000);
  }
  if (localWeb.hasArg("apiBase")) {
    String u = localWeb.arg("apiBase");
    u.trim();
    if (u.startsWith("http") && u != cfgApiBase) {
      cfgApiBase = u;
      needRefetch = true;
    }
  }

  parseAirportList();
  cfgAirports = serializeAirportsCfg();
  cfgRotSec = syncAirportRotSec(cfgRotSec, cfgPageSec);
  if (!isPageEnabled(getAirportPageMask(cfgActiveId), currentPage)) {
    currentPage = 1;
  }
  saveSettings();
  pagesShownForAirport = 0;
  lastPageCycleMs = millis();
  lastAirportRotMs = lastPageCycleMs;

  invalidatePreload();
  webPendingSaveRefetch = needRefetch;
  webPendingRender = !needRefetch;

  localWeb.sendHeader("Location", "/?saved=1");
  localWeb.send(302, "text/plain", "Saved");
}

static void handleWebTogglePage() {
  if (localWeb.hasArg("p")) {
    int p = localWeb.arg("p").toInt();
    currentPage = constrain(p, 1, PAGE_COUNT);
  } else {
    currentPage = nextEnabledPage(currentPage, getAirportPageMask(cfgActiveId), 1);
  }
  lastPageCycleMs = millis();
  webPendingRender = true;
  localWeb.sendHeader("Location", "/");
  localWeb.send(302, "text/plain", "OK");
}

static void handleWebNextAirport() {
  webPendingNextAirport = true;
  localWeb.sendHeader("Location", "/");
  localWeb.send(302, "text/plain", "OK");
}

static void handleWebRefresh() {
  webPendingRefresh = true;
  localWeb.sendHeader("Location", "/");
  localWeb.send(302, "text/plain", "OK");
}

static void handleWebScanWifi() {
  int count = WiFi.scanNetworks();
  JsonDocument doc;
  JsonArray nets = doc["networks"].to<JsonArray>();
  String seen = "|";
  int added = 0;
  for (int i = 0; i < count && added < 15; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;
    String token = "|" + ssid + "|";
    if (seen.indexOf(token) >= 0) continue;
    seen += ssid + "|";
    JsonObject obj = nets.add<JsonObject>();
    obj["ssid"] = ssid;
    obj["rssi"] = WiFi.RSSI(i);
    obj["open"] = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    added++;
  }
  WiFi.scanDelete();
  String out;
  serializeJson(doc, out);
  localWeb.sendHeader("Connection", "close");
  localWeb.send(200, "application/json", out);
}

static void applyOptimalWifiRadio() {
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.setAutoReconnect(true);
#ifdef ELECROW_CROWPANEL_7
  int rssi = WiFi.RSSI();
  WiFi.setTxPower((rssi != 0 && rssi < -52) ? WIFI_POWER_17dBm : WIFI_POWER_15dBm);
#endif
}

static void preferStrongestMeshAp() {
  if (WiFi.status() != WL_CONNECTED) return;
  int curRssi = WiFi.RSSI();
  if (curRssi >= -50) return;

  String ssid = WiFi.SSID();
  String pass = WiFi.psk();
  if (ssid.length() == 0) return;

  int n = WiFi.scanNetworks();
  int bestIdx = -1;
  int bestRssi = -999;
  int32_t bestChan = 0;
  uint8_t bestBssid[6] = {};
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i) == ssid) {
      int r = WiFi.RSSI(i);
      const uint8_t* bssid = WiFi.BSSID(i);
      if (bssid != nullptr && (bestIdx < 0 || r > bestRssi)) {
        bestIdx = i;
        bestRssi = r;
        bestChan = WiFi.channel(i);
        memcpy(bestBssid, bssid, 6);
      }
    }
  }
  WiFi.scanDelete();

  if (bestIdx >= 0 && bestRssi >= curRssi + 12) {
    Serial.printf("[wifi] steering %s from %d dBm to stronger node %d dBm (ch %d)\n",
                  ssid.c_str(), curRssi, bestRssi, (int)bestChan);
    WiFi.persistent(false);
    WiFi.disconnect(false, false);
    delay(100);
    WiFi.begin(ssid.c_str(), pass.c_str(), bestChan, bestBssid);
    unsigned long startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < 8000) {
      delay(200);
    }
    if (WiFi.status() != WL_CONNECTED) {
      WiFi.begin(ssid.c_str(), pass.c_str());
      startMs = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - startMs < 8000) {
        delay(200);
      }
    }
  }
}

static void handleWebSaveWifi() {
  String ssid = localWeb.hasArg("ssid") ? localWeb.arg("ssid") : "";
  String pass = localWeb.hasArg("pass") ? localWeb.arg("pass") : "";
  ssid.trim();
  if (ssid.length() == 0) {
    localWeb.sendHeader("Connection", "close");
    localWeb.sendHeader("Location", "/");
    localWeb.send(302, "text/plain", "Missing SSID");
    return;
  }

  localWeb.sendHeader("Connection", "close");
  localWeb.send(
    200,
    "text/html",
    "<!doctype html><html><body style='font-family:system-ui;background:#070b12;color:#eef4fb;padding:24px;text-align:center'>"
    "<h2 style='color:#f8e016'>Connecting to " + htmlEscape(ssid) + "...</h2>"
    "<p>Watch the Mini-METAR screen for the new IP address, then reopen <a style='color:#4da3ff' href='http://" + htmlEscape(activeHostname) + ".local'>" + htmlEscape(activeHostname) + ".local</a>.</p>"
    "</body></html>"
  );
  delay(350);

  display->renderStatus("Switching WiFi", ssid + "|Connecting...");
  WiFi.persistent(true);
  WiFi.disconnect(false, false);
  delay(150);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  WiFi.begin(ssid.c_str(), pass.c_str());

  unsigned long startMs = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startMs < 10000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    preferStrongestMeshAp();
    applyOptimalWifiRadio();
    display->renderStatus("WiFi Connected", WiFi.localIP().toString() + "|Refreshing METAR...");
    if (fetchStation(cfgActiveId)) {
      renderCurrentPage();
    }
  } else {
    display->renderStatus("WiFi Failed", "Rebooting setup portal...");
    delay(1200);
    ESP.restart();
  }
}

static void handleWebResetWifi() {
  localWeb.sendHeader("Connection", "close");
  localWeb.send(200, "text/plain", "Clearing WiFi and rebooting into Mini-METAR-Setup...");
  delay(400);
  WiFiManager wm;
  wm.resetSettings();
  ESP.restart();
}

static bool otaWebFailed = false;
static String otaWebErr = "";

static void handleWebUpdateUpload() {
  HTTPUpload& upload = localWeb.upload();
  if (upload.status == UPLOAD_FILE_START) {
    otaActive = true;
    otaWebFailed = false;
    otaWebErr = "";
    Serial.printf("[ota-web] start: %s\n", upload.filename.c_str());
    display->renderStatus("Firmware Update", "Receiving via web...");
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      otaWebFailed = true;
      otaWebErr = Update.errorString();
      Serial.printf("[ota-web] begin failed: %s\n", otaWebErr.c_str());
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!otaWebFailed && Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      otaWebFailed = true;
      otaWebErr = Update.errorString();
      Serial.printf("[ota-web] write failed: %s\n", otaWebErr.c_str());
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (!otaWebFailed) {
      if (!Update.end(true)) {
        otaWebFailed = true;
        otaWebErr = Update.errorString();
        Serial.printf("[ota-web] end failed: %s\n", otaWebErr.c_str());
      } else {
        Serial.printf("[ota-web] success: %u bytes\n", (unsigned)upload.totalSize);
      }
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    otaWebFailed = true;
    otaWebErr = "Upload aborted";
    otaActive = false;
    Serial.println("[ota-web] aborted");
  }
}

static void handleWebUpdateDone() {
  localWeb.sendHeader("Connection", "close");
  if (!otaWebFailed && !Update.hasError()) {
    localWeb.send(
      200,
      "text/html",
      "<!doctype html><html><head><meta http-equiv='refresh' content='10;url=/'></head>"
      "<body style='font-family:system-ui;background:#070b12;color:#eef4fb;padding:24px;text-align:center'>"
      "<h2 style='color:#24ec52'>Firmware Update Complete</h2>"
      "<p>Rebooting Mini-METAR now... You will be redirected back to <a style='color:#4da3ff' href='/'>" + htmlEscape(activeHostname) + ".local</a>.</p>"
      "</body></html>"
    );
    display->renderStatus("Update Complete", "Rebooting...");
    delay(500);
    ESP.restart();
  } else {
    otaActive = false;
    String err = otaWebErr.length() ? otaWebErr : String(Update.errorString());
    localWeb.send(500, "text/plain", "OTA failed: " + err + "\n");
    renderCurrentPage();
  }
}

static void launchWifiConfigPortal(const char* reasonTitle) {
  otaActive = true;
  localWeb.stop();
  WiFi.disconnect(false, false);
  delay(100);

  WiFiManager wm;
  wm.setConfigPortalTimeout(180);
  wm.setAPCallback([reasonTitle](WiFiManager* mgr) {
    display->renderStatus(
      reasonTitle ? reasonTitle : "WiFi Setup Mode",
      "Connect phone to WiFi:|Mini-METAR-Setup|Then open: 192.168.4.1"
    );
  });

  bool saved = wm.startConfigPortal("Mini-METAR-Setup");
  display->renderStatus(
    saved ? "WiFi Saved" : "Retrying WiFi...",
    "Rebooting Mini-METAR..."
  );
  delay(800);
  ESP.restart();
}

static String resolveUniqueMdnsHostname() {
  String chosen = "mini-metar";
  uint16_t macTag = (uint16_t)(ESP.getEfuseMac() & 0xFFFFU);
  char probeHost[32];
  snprintf(probeHost, sizeof(probeHost), "mini-metar-%04x", (unsigned)macTag);
  if (!MDNS.begin(probeHost)) {
    return chosen;
  }

  IPAddress selfIp = WiFi.localIP();
  for (int idx = 1; idx <= 9; idx++) {
    String candidate = (idx == 1) ? String("mini-metar") : ("mini-metar-" + String(idx));
    IPAddress found = MDNS.queryHost(candidate.c_str(), 600);
    if (found == IPAddress(0, 0, 0, 0) || found == selfIp) {
      chosen = candidate;
      break;
    }
    Serial.printf("[mdns] %s.local already in use by %s\n", candidate.c_str(), found.toString().c_str());
    chosen = "mini-metar-" + String(idx + 1);
  }

  MDNS.end();
  delay(20);
  return chosen;
}

void setup() {
  Serial.begin(115200);
  delay(250);
#if PAGE_BUTTON_PIN >= 0 && !defined(PAGE_BUTTON_SHARED_PCLK)
  pinMode(PAGE_BUTTON_PIN, INPUT_PULLUP);
#endif

  loadSettings();
  display->begin();
  display->setPixelScale(cfgPixelScale);
#if PAGE_BUTTON_PIN >= 0 && defined(PAGE_BUTTON_SHARED_PCLK)
  PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[PAGE_BUTTON_PIN]);
  lastButtonState = readPageButtonState();
#endif
  display->setOrientationMode(cfgOrientMode);
  display->setBrightness(cfgBrightness);
  display->renderStatus("Booting...", "Loading saved configuration");

  WiFi.mode(WIFI_STA);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  wifi_config_t staCfg = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &staCfg) == ESP_OK && staCfg.sta.ssid[0] != '\0') {
    staCfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    staCfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    staCfg.sta.bssid_set = false;
    esp_wifi_set_config(WIFI_IF_STA, &staCfg);
  }

  WiFiManager wm;
  wm.setConnectTimeout(12);
  wm.setConnectRetries(2);
  wm.setConfigPortalTimeout(180);
  wm.setAPCallback([](WiFiManager* mgr) {
    display->renderStatus(
      "WiFi Setup Mode",
      "Connect phone to WiFi:|Mini-METAR-Setup|Then open: 192.168.4.1"
    );
  });

  if (!wm.autoConnect("Mini-METAR-Setup")) {
    display->renderStatus("Retrying WiFi...", "Rebooting setup portal...");
    delay(2000);
    ESP.restart();
  }

  preferStrongestMeshAp();
  applyOptimalWifiRadio();
  display->renderStatus("WiFi Connected", WiFi.localIP().toString() + "|Syncing time & METAR...");
  Serial.println("[touch] diag: " + display->touchDiagnostics());
#if PAGE_BUTTON_PIN >= 0 && defined(PAGE_BUTTON_SHARED_PCLK)
  Serial.printf("[btn] shared-pclk gpio=%d idle=%s\n",
                PAGE_BUTTON_PIN,
                readPageButtonState() == HIGH ? "HIGH" : "LOW");
#endif
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");

  activeHostname = resolveUniqueMdnsHostname();
  WiFi.setHostname(activeHostname.c_str());
  ArduinoOTA.setHostname(activeHostname.c_str());
  ArduinoOTA.onStart([]() {
    otaActive = true;
    String kind = (ArduinoOTA.getCommand() == U_FLASH) ? "Firmware" : "Filesystem";
    Serial.println("[ota] start: " + kind);
    display->renderStatus("OTA Update", "Starting (" + kind + ")...");
  });
  static unsigned int lastOtaPct = 999;
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    if (total == 0) return;
    unsigned int pct = (progress * 100U) / total;
    if (pct / 10U != lastOtaPct / 10U || pct == 100U) {
      lastOtaPct = pct;
      display->renderStatus("OTA Update", "Progress: " + String(pct) + "%");
    }
  });
  ArduinoOTA.onEnd([]() {
    lastOtaPct = 999;
    Serial.println("[ota] complete, rebooting...");
    display->renderStatus("OTA Complete", "Rebooting...");
  });
  ArduinoOTA.onError([](ota_error_t error) {
    lastOtaPct = 999;
    otaActive = false;
    Serial.printf("[ota] error[%u]\n", (unsigned)error);
    display->renderStatus("OTA Error", "Code: " + String((int)error));
  });
  ArduinoOTA.begin();
  MDNS.addService("http", "tcp", 80);
  Serial.printf("[ota] ready: %s.local:3232\n", activeHostname.c_str());

  localWeb.on("/", HTTP_GET, handleWebRoot);
  localWeb.on("/s.css", HTTP_GET, []() {
    sendReliableResponse(200, "text/css; charset=utf-8", WEB_CSS, sizeof(WEB_CSS) - 1,
                         "Cache-Control: public, max-age=604800\r\n");
  });
  localWeb.on("/s.js", HTTP_GET, []() {
    sendReliableResponse(200, "application/javascript; charset=utf-8", WEB_JS, sizeof(WEB_JS) - 1,
                         "Cache-Control: public, max-age=604800\r\n");
  });
  localWeb.on("/favicon.ico", HTTP_GET, []() {
    sendReliableResponse(204, "image/x-icon", "", 0, "Cache-Control: public, max-age=604800\r\n");
  });
  localWeb.on("/save", HTTP_POST, handleWebSave);
  localWeb.on("/save", HTTP_GET, handleWebSave);
  localWeb.on("/page", HTTP_GET, handleWebTogglePage);
  localWeb.on("/next", HTTP_GET, handleWebNextAirport);
  localWeb.on("/refresh", HTTP_GET, handleWebRefresh);
  localWeb.on("/scan-wifi", HTTP_GET, handleWebScanWifi);
  localWeb.on("/save-wifi", HTTP_POST, handleWebSaveWifi);
  localWeb.on("/reset-wifi", HTTP_GET, handleWebResetWifi);
  localWeb.on("/update", HTTP_POST, handleWebUpdateDone, handleWebUpdateUpload);
  localWeb.on("/diag", HTTP_GET, []() {
    String out = display->touchDiagnostics();
    wifi_ps_type_t psMode = WIFI_PS_NONE;
    esp_wifi_get_ps(&psMode);
    int8_t txQdbm = 0;
    esp_wifi_get_max_tx_power(&txQdbm);
    out += " host=" + activeHostname + ".local" +
           " rssi=" + String(WiFi.RSSI()) +
           " ch=" + String(WiFi.channel()) +
           " ps=" + String((int)psMode) +
           " tx=" + String(txQdbm / 4.0f, 1) + "dBm" +
           " wipe=" + String(cfgAirportWipe ? 1 : 0) +
           " heap=" + String((unsigned)ESP.getFreeHeap()) +
           " psram=" + String((unsigned)ESP.getFreePsram()) +
           " up=" + String((unsigned)(millis() / 1000UL)) + "s\n";
    sendReliableResponse(200, "text/plain; charset=utf-8", out.c_str(), out.length());
  });
  localWeb.enableDelay(false);
  localWeb.begin();

  prefetchMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(prefetchTaskLoop, "apt_prefetch", 16384, nullptr, 1, &prefetchTaskHandle, 0);

  // Overlap SNTP sync with initial METAR TLS fetch rather than blocking 4s up front.
  if (fetchStation(cfgActiveId)) {
    unsigned long ntpWait = millis();
    while (time(nullptr) < 1700000000 && millis() - ntpWait < 350) {
      delay(50);
    }
    renderCurrentPage();
    requestPrefetchNextAirport();
  }

  unsigned long now = millis();
  lastFetchMs = now;
  lastPageCycleMs = now;
  lastAirportRotMs = now;
  lastClockDrawMs = now;
}

void loop() {
  localWeb.handleClient();
  ArduinoOTA.handle();

  if (webPendingNextAirport) {
    webPendingNextAirport = false;
    pagesShownForAirport = 0;
    currentPage = 1;
    advanceAirport();
    lastPageCycleMs = millis();
    lastAirportRotMs = lastPageCycleMs;
  } else if (webPendingRefresh) {
    webPendingRefresh = false;
    display->renderSwitching(cfgActiveId, 0, 0);
    if (fetchStation(cfgActiveId)) {
      renderCurrentPage();
    }
  } else if (webPendingSaveRefetch) {
    webPendingSaveRefetch = false;
    webPendingRender = false;
    display->renderSwitching(cfgActiveId, 0, 0);
    if (fetchStation(cfgActiveId)) {
      renderCurrentPage();
    }
    requestPrefetchNextAirport();
  } else if (webPendingRender) {
    webPendingRender = false;
    renderCurrentPage();
    requestPrefetchNextAirport();
  }

  static unsigned long wifiLostSinceMs = 0;
  static unsigned long lastWifiRetryMs = 0;
  if (!otaActive) {
    unsigned long wNow = millis();
    if (WiFi.status() == WL_CONNECTED) {
      wifiLostSinceMs = 0;
    } else {
      if (wifiLostSinceMs == 0) {
        wifiLostSinceMs = wNow;
        lastWifiRetryMs = wNow;
        Serial.println("[wifi] connection lost, attempting reconnect...");
      } else if (wNow - lastWifiRetryMs >= 10000UL) {
        lastWifiRetryMs = wNow;
        WiFi.reconnect();
      }
      if (wNow - wifiLostSinceMs >= 45000UL) {
        Serial.println("[wifi] unable to reconnect after 45s -> broadcasting Mini-METAR-Setup");
        launchWifiConfigPortal("WiFi Unreachable");
      }
    }
  }

  display->pollOrientation();
  display->tick();

  // Capacitive touch: swipe left/right flips page; tap Airport ID block -> next airport; tap elsewhere -> next page
  int tx = 0, ty = 0, swipeDir = 0;
  if (display->pollTouchEvent(tx, ty, swipeDir)) {
    if (swipeDir != 0) {
      int delta = (swipeDir < 0) ? 1 : -1;
      int nextP = nextEnabledPage(currentPage, getAirportPageMask(cfgActiveId), delta);
      lastPageCycleMs = millis();
      if (nextP != currentPage) {
        currentPage = nextP;
        Serial.printf("[touch] action: swipe -> page %d\n", currentPage);
        renderCurrentPage();
      }
    } else if (tx < TOUCH_NEXT_APT_MAX_X && ty < TOUCH_NEXT_APT_MAX_Y && airportCount >= 2) {
      Serial.printf("[touch] action: next airport at (%d,%d)\n", tx, ty);
      pagesShownForAirport = 0;
      advanceAirport();
      lastPageCycleMs = millis();
      lastAirportRotMs = lastPageCycleMs;
    } else {
      int nextP = nextEnabledPage(currentPage, getAirportPageMask(cfgActiveId), 1);
      lastPageCycleMs = millis();
      if (nextP != currentPage) {
        currentPage = nextP;
        Serial.printf("[touch] action: flip page -> %d at (%d,%d)\n", currentPage, tx, ty);
        renderCurrentPage();
      }
    }
  }

#if PAGE_BUTTON_PIN >= 0
  // BOOT button: single-click flips page; double-click switches airport; hold 3s resets WiFi
  int btnState = readPageButtonState();
  unsigned long btnNow = millis();
  if (btnState == LOW && lastButtonState == HIGH) {
    buttonDownMs = btnNow;
    buttonHeldHandled = false;
  } else if (btnState == LOW && !buttonHeldHandled && (btnNow - buttonDownMs > 3000)) {
    buttonHeldHandled = true;
    pendingSingleClick = false;
    display->renderStatus("Resetting WiFi", "Launching Mini-METAR-Setup...");
    delay(400);
    WiFiManager wm;
    wm.resetSettings();
    ESP.restart();
  } else if (btnState == HIGH && lastButtonState == LOW && !buttonHeldHandled) {
    unsigned long heldMs = btnNow - buttonDownMs;
    if (heldMs >= 35 && heldMs <= 1500) {
      if (pendingSingleClick && (btnNow - firstClickUpMs <= DOUBLE_CLICK_MS)) {
        pendingSingleClick = false;
        if (airportCount >= 2) {
          Serial.println("[btn] double-click -> next airport");
          pagesShownForAirport = 0;
          currentPage = 1;
          advanceAirport();
          lastPageCycleMs = millis();
          lastAirportRotMs = lastPageCycleMs;
        } else {
          int nextP = nextEnabledPage(currentPage, getAirportPageMask(cfgActiveId), 1);
          lastPageCycleMs = millis();
          if (nextP != currentPage) {
            currentPage = nextP;
            renderCurrentPage();
          }
        }
      } else {
        pendingSingleClick = true;
        firstClickUpMs = btnNow;
      }
    }
  }
  lastButtonState = btnState;

  if (pendingSingleClick && btnState == HIGH && (btnNow - firstClickUpMs > DOUBLE_CLICK_MS)) {
    pendingSingleClick = false;
    int nextP = nextEnabledPage(currentPage, getAirportPageMask(cfgActiveId), 1);
    lastPageCycleMs = millis();
    if (nextP != currentPage) {
      currentPage = nextP;
      Serial.printf("[btn] single-click -> page %d\n", currentPage);
      renderCurrentPage();
    }
  }
#endif // PAGE_BUTTON_PIN >= 0

  unsigned long now = millis();

  // Refresh METAR every 2 minutes (or retry quickly on transient errors)
  if (now - lastFetchMs >= nextFetchIntervalMs) {
    lastFetchMs = now;
    if (fetchStation(cfgActiveId, true)) {
      renderCurrentPage();
    }
  }
  static unsigned long lastPrefetchPollMs = 0;
  if (now - lastPrefetchPollMs >= 1000UL) {
    lastPrefetchPollMs = now;
    requestPrefetchNextAirport();
  }

  // Synchronized page auto-cycle & airport rotation timers
  uint8_t curMask = getAirportPageMask(cfgActiveId);
  int curPages = countEnabledPages(curMask);
  unsigned long effRot = (airportCount >= 2) ? syncAirportRotSec(cfgRotSec, cfgPageSec) : 0;

  if (cfgPageSec > 0 && effRot > 0) {
    if (now - lastPageCycleMs >= cfgPageSec * 1000UL) {
      int pagesPerAirport = (effRot == 1UL) ? curPages : max(curPages, (int)(effRot / cfgPageSec));
      pagesShownForAirport++;
      if (pagesShownForAirport >= pagesPerAirport) {
        pagesShownForAirport = 0;
        currentPage = 1;
        advanceAirport();
        lastPageCycleMs = millis();
        lastAirportRotMs = lastPageCycleMs;
      } else {
        int nextP = nextEnabledPage(currentPage, curMask, 1);
        lastPageCycleMs = millis();
        if (nextP != currentPage) {
          currentPage = nextP;
          renderCurrentPage();
        }
      }
    }
  } else if (cfgPageSec > 0) {
    if (now - lastPageCycleMs >= cfgPageSec * 1000UL) {
      lastPageCycleMs = now;
      int nextP = nextEnabledPage(currentPage, curMask, 1);
      if (nextP != currentPage) {
        currentPage = nextP;
        renderCurrentPage();
      }
    }
  } else if (effRot > 0) {
    unsigned long rotWaitSec = (effRot == 1UL) ? 30UL : effRot;
    if (now - lastAirportRotMs >= rotWaitSec * 1000UL) {
      currentPage = 1;
      advanceAirport();
      lastAirportRotMs = millis();
    }
  }

  // Redraw when minute ticks over
  if (now - lastClockDrawMs >= 5000) {
    lastClockDrawMs = now;
    if (currentStation.valid) {
      String curMin = formatHHMM(time(nullptr), currentStation.tzOffSec);
      if (curMin != lastDrawnMinute) {
        renderCurrentPage();
      }
    }
  }

  // Flash active personal-minimum alerts on Page 1 every 600ms
  if (currentStation.valid && currentPage == 1 && cfgAlertMode == 1) {
    bool aw = false, ac = false, ad = false;
    evaluateAlerts(currentStation, aw, ac, ad);
    if ((aw || ac || ad) && (now - lastAlertBlinkMs >= 600)) {
      alertBlinkPhase = !alertBlinkPhase;
      lastAlertBlinkMs = now;
      renderCurrentPage();
    }
  }

  delay(1);
}
