#ifdef WAVESHARE_S3_TOUCH_LCD_2
#include "waveshare_lcd2_display.h"
#include <Wire.h>
#include <math.h>

static constexpr int TP_SDA_PIN = 48;
static constexpr int TP_SCL_PIN = 47;
static constexpr int TP_INT_PIN = 46;
static constexpr uint8_t CST816D_ADDR = 0x15;
static constexpr uint8_t QMI8658_ADDR = 0x6B;
static constexpr uint8_t QMI_REG_WHO_AM_I = 0x00;
static constexpr uint8_t QMI_REG_CTRL1 = 0x02;
static constexpr uint8_t QMI_REG_CTRL2 = 0x03;
static constexpr uint8_t QMI_REG_CTRL7 = 0x08;
static constexpr uint8_t QMI_REG_AX_L = 0x35;
static volatile bool g_touchIrq = false;
static volatile uint32_t g_touchIrqCount = 0;
static void IRAM_ATTR onTouchInt() {
  g_touchIrq = true;
  g_touchIrqCount++;
}

static constexpr uint16_t C_BG     = 0x0021; // #030406 pitch dark
static constexpr uint16_t C_CARD   = 0x10A3; // #10141A
static constexpr uint16_t C_BORDER = 0x2188; // #233349
static constexpr uint16_t C_YELLOW = 0xFF02; // #F8E016
static constexpr uint16_t C_BLUE   = 0x4D1F; // #4DA3FF
static constexpr uint16_t C_GREEN  = 0x276A; // #24EC52
static constexpr uint16_t C_ORANGE = 0xFCA5; // #FF9429
static constexpr uint16_t C_RED    = 0xF9C7; // #FF3838
static constexpr uint16_t C_WHITE  = 0xF7BF; // #F4F7FB
static constexpr uint16_t C_MUTED  = 0x7C95; // #7F91A8
static constexpr uint16_t C_BLACK  = 0x0000;

LGFX_Waveshare2::LGFX_Waveshare2() {
  {
    auto cfg = _bus.config();
    cfg.spi_host = SPI2_HOST;
    cfg.spi_mode = 0;
    cfg.freq_write = 40000000;
    cfg.freq_read = 16000000;
    cfg.spi_3wire = false;
    cfg.use_lock = true;
    cfg.dma_channel = SPI_DMA_CH_AUTO;
    cfg.pin_sclk = 39;
    cfg.pin_mosi = 38;
    cfg.pin_miso = 40;
    cfg.pin_dc = 42;
    _bus.config(cfg);
    _panel.setBus(&_bus);
  }

  {
    auto cfg = _panel.config();
    cfg.pin_cs = 45;
    cfg.pin_rst = -1;
    cfg.pin_busy = -1;
    cfg.panel_width = 240;
    cfg.panel_height = 320;
    cfg.offset_x = 0;
    cfg.offset_y = 0;
    cfg.offset_rotation = 0;
    cfg.dummy_read_pixel = 16;
    cfg.dummy_read_bits = 1;
    cfg.readable = false;
    cfg.invert = true;
    cfg.rgb_order = false;
    cfg.dlen_16bit = false;
    cfg.bus_shared = true;
    _panel.config(cfg);
  }

  {
    auto cfg = _light.config();
    cfg.pin_bl = 1;
    cfg.invert = false;
    cfg.freq = 44100;
    cfg.pwm_channel = 7;
    _light.config(cfg);
    _panel.setLight(&_light);
  }

  setPanel(&_panel);
}

void WaveshareLcd2Display::begin() {
  _lcd.init();
  _lcd.setRotation(_rotation); // 320x240 landscape (3 = 180 deg flipped from 1)
  _lcd.setBrightness(215);
  _lcd.fillScreen(C_BG);

  _canvas.setPsram(true);
  _canvas.setColorDepth(16);
  _ready = _canvas.createSprite(320, 240) != nullptr;
  if (!_ready) {
    // Fallback to internal RAM if PSRAM unavailable
    _canvas.setPsram(false);
    _ready = _canvas.createSprite(320, 240) != nullptr;
  }

  initTouchI2C();
  initImu();
}

void WaveshareLcd2Display::initTouchI2C() {
  pinMode(TP_INT_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(TP_INT_PIN), onTouchInt, FALLING);

  auto scanPins = [](int sda, int scl, String& addrsOut) -> int {
    Wire.end();
    Wire.begin(sda, scl, 100000);
    Wire.setTimeOut(20);
    int found = 0;
    addrsOut = "";
    Serial.printf("[touch] I2C scan on SDA=%d SCL=%d:", sda, scl);
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        char buf[8];
        snprintf(buf, sizeof(buf), "0x%02X", addr);
        if (addrsOut.length() > 0) addrsOut += ",";
        addrsOut += buf;
        Serial.printf(" %s", buf);
        found++;
      }
    }
    if (found == 0) {
      Serial.print(" (none)");
    }
    Serial.println();
    return found;
  };

  struct PinPair { int sda; int scl; };
  static constexpr PinPair candidates[] = {
    {48, 47}, {47, 48}, {11, 10}, {15, 7}, {6, 7}, {7, 6}, {4, 5}, {8, 9}
  };

  String foundList = "";
  bool matched = false;
  for (const auto& pair : candidates) {
    String addrs;
    if (scanPins(pair.sda, pair.scl, addrs) > 0) {
      _i2cSda = pair.sda;
      _i2cScl = pair.scl;
      foundList = addrs;
      matched = true;
      break;
    }
  }

  if (!matched) {
    _i2cSda = TP_SDA_PIN;
    _i2cScl = TP_SCL_PIN;
    Wire.end();
    Wire.begin(_i2cSda, _i2cScl, 100000);
    Wire.setTimeOut(20);
  }

  _touchDiag = "SDA=" + String(_i2cSda) + " SCL=" + String(_i2cScl) +
               " found=[" + foundList + "] INT=" + String(TP_INT_PIN);
  _i2cReady = true;
  Serial.printf("[touch] I2C ready %s (level=%d)\n",
                _touchDiag.c_str(), digitalRead(TP_INT_PIN));
}

String WaveshareLcd2Display::touchDiagnostics() const {
  return _touchDiag +
         " intLevel=" + String(digitalRead(TP_INT_PIN)) +
         " irqCount=" + String(g_touchIrqCount) +
         " taps=" + String(_touchTapCount) +
         " last=" + _lastTapStr +
         " imu=" + String(_imuReady ? "ok" : "no") +
         " who=0x" + String(_imuWho, HEX) +
         " rot=" + String(_rotation) +
         " mode=" + String(_orientMode) +
         " acc=(" + String(_ax, 2) + "," + String(_ay, 2) + "," + String(_az, 2) + ")";
}

void WaveshareLcd2Display::initImu() {
  Wire.beginTransmission(QMI8658_ADDR);
  Wire.write(QMI_REG_WHO_AM_I);
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom((int)QMI8658_ADDR, 1, (int)true) == 1) {
    _imuWho = Wire.read();
  }

  auto writeQmiReg = [](uint8_t reg, uint8_t val) {
    Wire.beginTransmission(QMI8658_ADDR);
    Wire.write(reg);
    Wire.write(val);
    return Wire.endTransmission(true) == 0;
  };

  bool ok = writeQmiReg(QMI_REG_CTRL1, 0x40); // auto-increment, little-endian
  ok = writeQmiReg(QMI_REG_CTRL2, 0x15) && ok; // +-4g, 250 Hz -> 8192 LSB/g
  ok = writeQmiReg(QMI_REG_CTRL7, 0x01) && ok; // enable accelerometer

  _imuReady = (_imuWho == 0x05) && ok;
  if (_imuReady) {
    delay(20);
    if (readImuAccel(_ax, _ay, _az) && _orientMode == 0 && fabsf(_ay) > 0.40f) {
      applyRotation((_ay > 0.40f) ? 1 : 3);
    }
  }
  Serial.printf("[imu] ready=%d who=0x%02X rot=%u acc=(%.2f,%.2f,%.2f)\n",
                _imuReady ? 1 : 0, _imuWho, _rotation, _ax, _ay, _az);
}

bool WaveshareLcd2Display::readImuAccel(float& ax, float& ay, float& az) {
  Wire.beginTransmission(QMI8658_ADDR);
  Wire.write(QMI_REG_AX_L);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)QMI8658_ADDR, 6, (int)true) != 6) return false;
  uint8_t buf[6];
  for (int i = 0; i < 6; i++) buf[i] = Wire.read();
  int16_t rx = (int16_t)((buf[1] << 8) | buf[0]);
  int16_t ry = (int16_t)((buf[3] << 8) | buf[2]);
  int16_t rz = (int16_t)((buf[5] << 8) | buf[4]);
  ax = rx / 8192.0f;
  ay = ry / 8192.0f;
  az = rz / 8192.0f;
  return true;
}

void WaveshareLcd2Display::applyRotation(uint8_t rot) {
  if (rot != _rotation) {
    _rotation = rot;
    _lcd.setRotation(_rotation);
    if (_ready) {
      _canvas.pushSprite(0, 0);
    }
  }
}

void WaveshareLcd2Display::setOrientationMode(uint8_t mode) {
  _orientMode = (mode <= 2) ? mode : 0;
  _pendingCount = 0;
  if (_orientMode == 1) {
    applyRotation(3);
  } else if (_orientMode == 2) {
    applyRotation(1);
  } else if (_imuReady && readImuAccel(_ax, _ay, _az) && fabsf(_ay) > 0.40f) {
    applyRotation((_ay > 0.40f) ? 1 : 3);
  }
}

bool WaveshareLcd2Display::pollOrientation() {
  unsigned long now = millis();
  if (now - _lastImuPollMs < 250) return false;
  _lastImuPollMs = now;

  if (_orientMode == 1) {
    if (_rotation != 3) { applyRotation(3); return true; }
    return false;
  }
  if (_orientMode == 2) {
    if (_rotation != 1) { applyRotation(1); return true; }
    return false;
  }
  if (!_imuReady || !readImuAccel(_ax, _ay, _az)) return false;

  uint8_t desired = _rotation;
  if (_ay < -0.40f) {
    desired = 3;
  } else if (_ay > 0.40f) {
    desired = 1;
  } else {
    _pendingCount = 0;
    return false;
  }

  if (desired != _rotation) {
    if (desired == _pendingRot) {
      _pendingCount++;
    } else {
      _pendingRot = desired;
      _pendingCount = 1;
    }
    if (_pendingCount >= 2) {
      _pendingCount = 0;
      applyRotation(desired);
      Serial.printf("[imu] rotated -> %u (ax=%.2f ay=%.2f az=%.2f)\n",
                    _rotation, _ax, _ay, _az);
      return true;
    }
  } else {
    _pendingCount = 0;
  }
  return false;
}

bool WaveshareLcd2Display::readCst816d(uint16_t& rawX, uint16_t& rawY, uint8_t& fingers, uint8_t& gesture) {
  Wire.beginTransmission(CST816D_ADDR);
  if (Wire.endTransmission(true) != 0) return false;

  Wire.beginTransmission(CST816D_ADDR);
  Wire.write(0x01);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)CST816D_ADDR, 6, (int)true) != 6) return false;
  uint8_t buf[6];
  for (int i = 0; i < 6; i++) buf[i] = Wire.read();
  gesture = buf[0];
  fingers = buf[1];
  rawX = ((uint16_t)(buf[2] & 0x0F) << 8) | buf[3];
  rawY = ((uint16_t)(buf[4] & 0x0F) << 8) | buf[5];
  return true;
}

void WaveshareLcd2Display::setBrightness(uint8_t pct) {
  uint8_t clamped = pct < 10 ? 10 : (pct > 100 ? 100 : pct);
  _lcd.setBrightness((uint8_t)((clamped * 255) / 100));
}

bool WaveshareLcd2Display::pollTouch(int& x, int& y) {
  if (!_i2cReady) return false;

  bool irq = g_touchIrq;
  unsigned long now = millis();
  if (!irq && (now - _lastTouchPollMs < 25)) {
    return false;
  }
  g_touchIrq = false;
  _lastTouchPollMs = now;

  uint16_t rawX = 0, rawY = 0;
  uint8_t fingers = 0, gesture = 0;
  if (!readCst816d(rawX, rawY, fingers, gesture)) {
    _touchWasDown = false;
    return false;
  }

  bool active = (fingers >= 1 && fingers <= 2) ||
                (irq && gesture != 0 && rawX < 240 && rawY < 320);

  if (active && !_touchWasDown && (now - _lastTapMs > 280)) {
    _touchWasDown = true;
    _lastTapMs = now;
    x = constrain((int)rawY, 0, 319);
    y = constrain(239 - (int)rawX, 0, 239);
    _touchTapCount++;
    _lastTapStr = String(x) + "," + String(y) + " (raw " + String(rawX) + "," + String(rawY) + ")";
    Serial.printf("[touch] tap raw=(%u,%u) mapped=(%d,%d) fingers=%u gest=0x%02X irq=%d\n",
                  rawX, rawY, x, y, fingers, gesture, irq ? 1 : 0);
    return true;
  }

  if (fingers == 0) {
    _touchWasDown = false;
  }
  return false;
}

uint16_t WaveshareLcd2Display::flightRulesColor(const String& flt) {
  if (flt == "VFR")  return _lcd.color565(0x18, 0xE0, 0x48);
  if (flt == "MVFR") return _lcd.color565(0x2B, 0x82, 0xFF);
  if (flt == "IFR")  return _lcd.color565(0xFF, 0x38, 0x38);
  if (flt == "LIFR") return _lcd.color565(0xDF, 0x38, 0xFF);
  return _lcd.color565(0x64, 0x74, 0x8B);
}

uint16_t WaveshareLcd2Display::alertColor565(uint8_t colorId) {
  switch (colorId) {
    case 1:  return C_ORANGE;
    case 2:  return C_YELLOW;
    case 3:  return _lcd.color565(0xDF, 0x38, 0xFF); // Magenta
    case 4:  return _lcd.color565(0x22, 0xD3, 0xEE); // Cyan
    default: return _lcd.color565(0xFF, 0x38, 0x38); // Red
  }
}

uint16_t WaveshareLcd2Display::alertTextOnBg(uint8_t colorId) {
  return (colorId == 0 || colorId == 3) ? C_WHITE : C_BLACK;
}

void WaveshareLcd2Display::drawTopBar(const StationSnapshot& s, const DisplayMeta& meta) {
  // 1. Airport ID yellow block (x: 3..91)
  _canvas.fillRoundRect(3, 3, 88, 42, 4, C_YELLOW);
  drawFitText(47, 24, 82, s.id, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              C_BLACK, C_YELLOW, lgfx::middle_center);

  // 2. Local time (x: 94..160)
  drawFitText(127, 15, 62, meta.localHHMM, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              C_WHITE, C_BG, lgfx::middle_center);
  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::middle_center);
  _canvas.setTextColor(C_MUTED, C_BG);
  _canvas.drawString("LOCAL", 127, 37);

  // 3. METAR timestamp (x: 160..226)
  uint16_t metarCol = meta.metarStale ? C_ORANGE : C_WHITE;
  drawFitText(193, 15, 62, meta.metarHHMM, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              metarCol, C_BG, lgfx::middle_center);
  String metarLbl = (meta.metarAgeMin >= 0)
    ? (String(meta.metarAgeMin) + "M AGO")
    : String("METAR");
  drawFitText(193, 37, 62, metarLbl, &fonts::Font2, &fonts::Font0,
              meta.metarStale ? C_ORANGE : C_MUTED, C_BG, lgfx::middle_center);

  // 4. Flight Rules solid block (x: 229..317)
  uint16_t fltBg = flightRulesColor(s.flt);
  _canvas.fillRoundRect(229, 3, 88, 42, 4, fltBg);
  drawFitText(273, 24, 82, s.flt, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              C_BLACK, fltBg, lgfx::middle_center);

  _canvas.drawFastHLine(4, 48, 312, C_BORDER);
}

void WaveshareLcd2Display::drawFooter(const DisplayMeta& meta) {
  _canvas.drawFastHLine(4, 221, 312, C_BORDER);

  // Page dots (only enabled pages for this airport, plus current page if manually inspected)
  int dotIdx = 0;
  for (int p = 1; p <= 5; p++) {
    bool enabled = (meta.pageMask & (1 << (p - 1))) != 0;
    if (!enabled && meta.page != p) continue;
    int dotX = 10 + dotIdx * 9;
    _canvas.fillCircle(dotX, 231, 3, meta.page == p ? C_BLUE : C_BORDER);
    dotIdx++;
  }

  String hostLabel = meta.hostLocal.length() ? meta.hostLocal : String("mini-metar.local");
  String rotStr = (meta.rotTotal >= 2 && meta.rotIndex > 0)
    ? ("Airport: " + String(meta.rotIndex) + "/" + String(meta.rotTotal))
    : String("");
  String fullRight = rotStr.length() ? (hostLabel + " | " + rotStr) : hostLabel;

  int rightStartMin = 10 + dotIdx * 9 + 6;
  int availW = 315 - rightStartMin;
  _canvas.setFont(&fonts::Font2);
  if (_canvas.textWidth(fullRight) > availW) {
    _canvas.setFont(&fonts::Font0);
  }
  _canvas.setTextDatum(lgfx::middle_right);
  if (rotStr.length()) {
    int rotW = _canvas.textWidth(rotStr);
    _canvas.setTextColor(C_WHITE, C_BG);
    _canvas.drawString(rotStr, 315, 231);
    _canvas.setTextColor(C_MUTED, C_BG);
    _canvas.drawString(hostLabel + " | ", 315 - rotW, 231);
  } else {
    _canvas.setTextColor(C_MUTED, C_BG);
    _canvas.drawString(hostLabel, 315, 231);
  }
}

void WaveshareLcd2Display::drawFitText(int x, int y, int maxW, const String& text,
                                       const lgfx::IFont* primary, const lgfx::IFont* fallback,
                                       uint16_t color, uint16_t bgColor, lgfx::textdatum_t datum) {
  _canvas.setTextSize(1.0f, 1.0f);
  _canvas.setFont(primary);
  if (_canvas.textWidth(text) > maxW && fallback != nullptr) {
    _canvas.setFont(fallback);
  }
  if (_canvas.textWidth(text) > maxW) {
    _canvas.setFont(&fonts::Font2);
  }
  String out = text;
  while (out.length() > 3 && _canvas.textWidth(out) > maxW) {
    out.remove(out.length() - 1);
  }
  _canvas.setTextDatum(datum);
  _canvas.setTextColor(color, bgColor);
  _canvas.drawString(out, x, y);
}

void WaveshareLcd2Display::drawWrappedFont(int x, int y, int maxW, int lineH, const String& text,
                                           const lgfx::IFont* font, uint16_t color, int maxLines, uint16_t bgColor) {
  _canvas.setTextSize(1.0f, 1.0f);
  _canvas.setFont(font);
  _canvas.setTextDatum(lgfx::top_left);
  _canvas.setTextColor(color, bgColor);

  String rem = text;
  rem.trim();
  for (int line = 0; line < maxLines && rem.length() > 0; line++) {
    if (_canvas.textWidth(rem) <= maxW || line == maxLines - 1) {
      String out = rem;
      while (out.length() > 3 && _canvas.textWidth(out) > maxW) {
        out.remove(out.length() - 1);
      }
      _canvas.drawString(out, x, y + line * lineH);
      break;
    }

    int split = rem.length();
    while (split > 1 && _canvas.textWidth(rem.substring(0, split)) > maxW) {
      split--;
    }
    int spaceIdx = rem.lastIndexOf(' ', split);
    if (spaceIdx > 4) split = spaceIdx;
    _canvas.drawString(rem.substring(0, split), x, y + line * lineH);
    rem = rem.substring(split);
    rem.trim();
  }
}

void WaveshareLcd2Display::drawWrappedLine(int x, int y, int maxW, int lineH, const String& text, uint16_t color, int maxLines, uint16_t bgColor) {
  drawWrappedFont(x, y, maxW, lineH, text, &fonts::Font2, color, maxLines, bgColor);
}

void WaveshareLcd2Display::drawMetricCard(int x, int y, int w, int h, const char* lbl, uint16_t lblCol,
                                          const String& val, bool alert, bool blinkOn, uint16_t alCol, uint16_t alTxt) {
  uint16_t cardBg = (alert && blinkOn) ? alCol : C_BG;
  uint16_t valCol = alert ? (blinkOn ? alTxt : alCol) : C_WHITE;
  uint16_t topCol = (alert && blinkOn) ? alTxt : lblCol;

  if (alert) {
    if (blinkOn) {
      _canvas.fillRoundRect(x, y, w, h, 4, alCol);
    } else {
      _canvas.drawRoundRect(x, y, w, h, 4, alCol);
    }
  }

  _canvas.setTextSize(1.0f, 1.0f);
  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::middle_center);
  _canvas.setTextColor(topCol, cardBg);
  _canvas.drawString(lbl, x + w / 2, y + 7);

  _canvas.setFont(&fonts::FreeSansBold12pt7b);
  if (_canvas.textWidth(val) > w - 8) {
    _canvas.setFont(&fonts::FreeSansBold9pt7b);
  }
  if (_canvas.textWidth(val) > w - 6) {
    _canvas.setFont(&fonts::Font2);
  }
  String out = val;
  while (out.length() > 2 && _canvas.textWidth(out) > w - 6) {
    out.remove(out.length() - 1);
  }
  _canvas.setTextColor(valCol, cardBg);
  _canvas.drawString(out, x + w / 2, y + 26);
}

void WaveshareLcd2Display::drawStringWithDeg(int x, int y, const String& text, uint16_t color, int maxW) {
  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::top_left);
  _canvas.setTextColor(color, C_BG);

  int curX = x;
  const int endX = x + maxW;
  const size_t n = text.length();
  size_t i = 0;
  while (i < n) {
    if (i + 1 < n && (uint8_t)text[i] == 0xC2 && (uint8_t)text[i + 1] == 0xB0) {
      if (curX + 6 > endX) break;
      _canvas.drawFastHLine(curX + 2, y + 2, 2, color);
      _canvas.drawFastHLine(curX + 2, y + 5, 2, color);
      _canvas.drawFastVLine(curX + 1, y + 3, 2, color);
      _canvas.drawFastVLine(curX + 4, y + 3, 2, color);
      curX += 6;
      i += 2;
      continue;
    }

    char ch[2] = { text[i], '\0' };
    int w = _canvas.textWidth(ch);
    if (curX + w > endX) break;
    _canvas.drawString(ch, curX, y);
    curX += w;
    i++;
  }
}

void WaveshareLcd2Display::renderSwitching(const String& nextAirportId, int rotIndex, int rotTotal) {
  if (!_ready) return;

  // Update the top-left yellow ID badge immediately so the user sees which airport is next.
  _canvas.fillRoundRect(3, 3, 88, 42, 4, C_YELLOW);
  drawFitText(47, 24, 82, nextAirportId, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              C_BLACK, C_YELLOW, lgfx::middle_center);

  // Centered blue-bordered loading overlay card over the current page.
  _canvas.fillRoundRect(42, 82, 236, 78, 6, C_CARD);
  _canvas.drawRoundRect(42, 82, 236, 78, 6, C_BLUE);
  _canvas.drawRoundRect(43, 83, 234, 76, 5, C_BLUE);

  String headline = "LOADING " + nextAirportId + "...";
  drawFitText(160, 110, 218, headline, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
              C_YELLOW, C_CARD, lgfx::middle_center);

  String sub = (rotTotal >= 2 && rotIndex > 0)
    ? ("Airport " + String(rotIndex) + "/" + String(rotTotal) + " | Weather...")
    : String("Fetching weather...");
  drawFitText(160, 140, 218, sub, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_WHITE, C_CARD, lgfx::middle_center);

  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderStatus(const String& title, const String& detail) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  _canvas.fillRoundRect(12, 20, 296, 200, 8, C_CARD);
  _canvas.drawRoundRect(12, 20, 296, 200, 8, C_BORDER);

  _canvas.fillRoundRect(22, 30, 276, 36, 5, C_YELLOW);
  _canvas.setFont(&fonts::FreeSansBold12pt7b);
  _canvas.setTextDatum(lgfx::middle_center);
  _canvas.setTextColor(C_BLACK, C_YELLOW);
  _canvas.drawString("MINI-METAR", 160, 48);

  drawFitText(160, 86, 276, title, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_BLUE, C_CARD, lgfx::middle_center);

  // Split detail on '|' into up to 4 centered lines
  String rem = detail;
  int y = 114;
  while (rem.length() > 0 && y < 208) {
    int bar = rem.indexOf('|');
    String line = (bar >= 0) ? rem.substring(0, bar) : rem;
    line.trim();
    drawFitText(160, y, 276, line, &fonts::FreeSansBold9pt7b, &fonts::Font2,
                C_WHITE, C_CARD, lgfx::middle_center);
    y += 24;
    if (bar < 0) break;
    rem = rem.substring(bar + 1);
  }

  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderPage1(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  drawTopBar(s, meta);

  // Row 0: Airport name
  String aptTitle = s.name;
  if (s.state.length() > 0) aptTitle += ", " + s.state;
  drawFitText(6, 60, 308, aptTitle, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_YELLOW, C_BG, lgfx::middle_left);

  uint16_t alCol = alertColor565(meta.alertColorId);
  uint16_t alTxtOn = alertTextOnBg(meta.alertColorId);

  // Row 1: Wind (+ wx)
  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::middle_left);
  _canvas.setTextColor(C_BLUE, C_BG);
  _canvas.drawString("WIND", 6, 86);

  int windMaxW = 266;
  if (s.wxShort.length() > 0) {
    _canvas.setFont(&fonts::FreeSansBold9pt7b);
    int wxW = _canvas.textWidth(s.wxShort);
    if (wxW > 110) {
      _canvas.setFont(&fonts::Font2);
      wxW = _canvas.textWidth(s.wxShort);
    }
    _canvas.setTextDatum(lgfx::middle_right);
    _canvas.setTextColor(C_YELLOW, C_BG);
    _canvas.drawString(s.wxShort, 314, 86);
    windMaxW = max(120, 314 - wxW - 10 - 46);
  }

  _canvas.setFont(&fonts::FreeSansBold12pt7b);
  int windW = _canvas.textWidth(s.windShort);
  if (windW > windMaxW) {
    _canvas.setFont(&fonts::FreeSansBold9pt7b);
    windW = _canvas.textWidth(s.windShort);
  }
  if (meta.alertWind) {
    int pillW = min(windMaxW + 8, windW + 10);
    if (meta.alertBlinkOn) {
      _canvas.fillRoundRect(43, 73, pillW, 26, 4, alCol);
      _canvas.setTextColor(alTxtOn, alCol);
    } else {
      _canvas.drawRoundRect(43, 73, pillW, 26, 4, alCol);
      _canvas.setTextColor(alCol, C_BG);
    }
    _canvas.setTextDatum(lgfx::middle_left);
    _canvas.drawString(s.windShort, 47, 86);
  } else {
    _canvas.setTextDatum(lgfx::middle_left);
    _canvas.setTextColor(C_WHITE, C_BG);
    _canvas.drawString(s.windShort, 47, 86);
  }

  // Row 2: Clouds (1 or 2 lines, bold when it fits)
  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::top_left);
  _canvas.setTextColor(C_GREEN, C_BG);
  _canvas.drawString("CLD", 6, 105);

  _canvas.setFont(&fonts::FreeSansBold9pt7b);
  bool cldFitsBold = (_canvas.textWidth(s.clouds) <= (int)(274 * 1.85f));
  const lgfx::IFont* cldFont = cldFitsBold ? (const lgfx::IFont*)&fonts::FreeSansBold9pt7b
                                           : (const lgfx::IFont*)&fonts::Font2;
  int cldLineH = cldFitsBold ? 18 : 16;
  _canvas.setFont(cldFont);
  bool cldWraps = (_canvas.textWidth(s.clouds) > 274);

  if (meta.alertClouds) {
    int boxH = cldWraps ? 37 : 22;
    if (meta.alertBlinkOn) {
      _canvas.fillRoundRect(37, 101, 279, boxH, 4, alCol);
      drawWrappedFont(40, 103, 274, cldLineH, s.clouds, cldFont, alTxtOn, 2, alCol);
    } else {
      _canvas.drawRoundRect(37, 101, 279, boxH, 4, alCol);
      drawWrappedFont(40, 103, 274, cldLineH, s.clouds, cldFont, alCol, 2, C_BG);
    }
  } else {
    drawWrappedFont(40, 103, 274, cldLineH, s.clouds, cldFont, C_WHITE, 2);
  }

  // Bottom 2x3 Metric Tiles (w=101, h=38)
  drawMetricCard(4,   140, 101, 38, "VIS",  C_BLUE,   s.visShort);
  drawMetricCard(109, 140, 101, 38, "ALT",  C_BLUE,   s.altShort);
  drawMetricCard(214, 140, 101, 38, "TEMP", C_BLUE,   meta.useFahrenheit ? s.tempF : s.tempC);

  drawMetricCard(4,   180, 101, 38, "ELEV", C_ORANGE, s.elevShort);
  drawMetricCard(109, 180, 101, 38, "DA",   C_ORANGE, s.daShort,
                 meta.alertDa, meta.alertBlinkOn, alCol, alTxtOn);
  drawMetricCard(214, 180, 101, 38, "DEW",  C_BLUE,   meta.useFahrenheit ? s.dewpF : s.dewpC);

  drawFooter(meta);
  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderPage2(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  drawTopBar(s, meta);

  // Left Info Column (x: 6..218)
  String aptTitle = s.name;
  if (s.state.length() > 0) aptTitle += ", " + s.state;
  drawFitText(6, 59, 214, aptTitle, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_YELLOW, C_BG, lgfx::middle_left);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::top_left);
  _canvas.setTextColor(C_GREEN, C_BG);
  _canvas.drawString("Fav:", 6, 72);
  _canvas.setFont(&fonts::FreeSansBold9pt7b);
  const lgfx::IFont* favFont = (_canvas.textWidth(s.fav) <= 320)
    ? (const lgfx::IFont*)&fonts::FreeSansBold9pt7b
    : (const lgfx::IFont*)&fonts::Font2;
  drawWrappedFont(38, 72, 180, 18, s.fav, favFont, C_WHITE, 2);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextColor(C_GREEN, C_BG);
  _canvas.drawString("Rwy:", 6, 110);
  String rwyText = "";
  for (size_t i = 0; i < s.runwayCount && i < 2; i++) {
    if (i > 0) rwyText += " | ";
    rwyText += s.runways[i].id + " " + s.runways[i].dim + " " + s.runways[i].sfc;
  }
  if (rwyText.length() == 0) rwyText = "No runway data";
  _canvas.setFont(&fonts::FreeSansBold9pt7b);
  const lgfx::IFont* rwyFont = (_canvas.textWidth(rwyText) <= 280)
    ? (const lgfx::IFont*)&fonts::FreeSansBold9pt7b
    : (const lgfx::IFont*)&fonts::Font2;
  drawWrappedFont(40, 110, 178, 17, rwyText, rwyFont, C_WHITE, 2);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextColor(C_ORANGE, C_BG);
  _canvas.drawString("Elv:", 6, 151);
  drawFitText(36, 158, 76, s.elevShort, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_WHITE, C_BG, lgfx::middle_left);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextColor(C_ORANGE, C_BG);
  _canvas.drawString("Var:", 116, 151);
  drawFitText(146, 158, 72, s.mag.length() ? s.mag : String("--"),
              &fonts::FreeSansBold9pt7b, &fonts::Font2, C_WHITE, C_BG, lgfx::middle_left);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::top_left);
  _canvas.setTextColor(C_BLUE, C_BG);
  _canvas.drawString("Pos:", 6, 175);
  drawStringWithDeg(38, 175, s.dms, C_WHITE, 180);

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextColor(C_BLUE, C_BG);
  _canvas.drawString("Frq:", 6, 197);
  drawFitText(38, 204, 180, s.freqs.length() ? s.freqs : String("N/A"),
              &fonts::FreeSansBold9pt7b, &fonts::Font2, C_WHITE, C_BG, lgfx::middle_left);

  // Right Runway & Magnetic Wind Compass (cx=270, cy=128, r=38)
  const int cx = 270;
  const int cy = 128;
  const int r = 38;
  _canvas.fillCircle(cx, cy, r, _lcd.color565(0x06, 0x0A, 0x10));
  _canvas.drawCircle(cx, cy, r, C_BORDER);

  _canvas.setFont(&fonts::Font0);
  _canvas.setTextColor(C_MUTED, C_BG);
  _canvas.setTextDatum(lgfx::middle_center);
  _canvas.drawString("N", cx, cy - r - 6);
  _canvas.drawString("S", cx, cy + r + 6);
  _canvas.drawString("E", cx + r + 7, cy);
  _canvas.drawString("W", cx - r - 7, cy);

  if (s.favRwyHdg >= 0) {
    float rad = (s.favRwyHdg - 90) * PI / 180.0f;
    int dx = (int)roundf(26 * cosf(rad));
    int dy = (int)roundf(26 * sinf(rad));
    for (int o = -2; o <= 2; o++) {
      int px = (int)roundf(o * sinf(rad));
      int py = (int)roundf(-o * cosf(rad));
      _canvas.drawLine(cx - dx + px, cy - dy + py, cx + dx + px, cy + dy + py, C_GREEN);
    }
  }

  if (s.windDirMag >= 0) {
    float wrad = (s.windDirMag - 90) * PI / 180.0f;
    int x0 = cx + (int)roundf((r - 3) * cosf(wrad));
    int y0 = cy + (int)roundf((r - 3) * sinf(wrad));
    int x1 = cx + (int)roundf(10 * cosf(wrad));
    int y1 = cy + (int)roundf(10 * sinf(wrad));
    _canvas.drawLine(x0, y0, x1, y1, C_RED);
    _canvas.fillCircle(x1, y1, 3, C_RED);
    _canvas.setFont(&fonts::FreeSansBold9pt7b);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.setTextColor(C_BLUE, C_BG);
    _canvas.drawString(String(s.windDirMag) + "M", cx, 198);
  }

  drawFooter(meta);
  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderPage3(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  drawTopBar(s, meta);

  String hdr = "TAF";
  if (s.tafValid) {
    hdr += " " + s.tafSrc;
    if (s.tafWindow.length() > 0) hdr += " (" + s.tafWindow + ")";
  }
  drawFitText(6, 59, 308, hdr, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_YELLOW, C_BG, lgfx::middle_left);

  if (!s.tafValid || s.tafCount == 0) {
    _canvas.fillRoundRect(14, 94, 292, 78, 6, C_CARD);
    _canvas.drawRoundRect(14, 94, 292, 78, 6, C_BORDER);
    drawFitText(160, 122, 276, "No TAF available near station",
                &fonts::FreeSansBold9pt7b, &fonts::Font2, C_MUTED, C_CARD, lgfx::middle_center);
    _canvas.setFont(&fonts::Font2);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.drawString("Update API server if older", 160, 150);
    drawFooter(meta);
    _canvas.pushSprite(0, 0);
    return;
  }

  for (size_t i = 0; i < s.tafCount && i < 4; i++) {
    const int y = 74 + (int)i * 36;
    const TafPeriodBrief& p = s.tafPeriods[i];

    _canvas.fillRoundRect(4, y, 312, 33, 4, C_CARD);

    uint16_t fcol = flightRulesColor(p.flt);
    _canvas.fillRoundRect(6, y + 4, 44, 25, 3, fcol);
    _canvas.setFont(&fonts::Font2);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.setTextColor(C_BLACK, fcol);
    _canvas.drawString(p.flt, 28, y + 17);

    String wStr = (p.wind == "Calm") ? "Calm" : (p.wind + "kt");
    _canvas.setFont(&fonts::FreeSansBold9pt7b);
    int timeW = _canvas.textWidth(p.time);
    int wStrW = _canvas.textWidth(wStr);
    bool topBold = (timeW + 10 + wStrW <= 254);
    const lgfx::IFont* topFont = topBold ? (const lgfx::IFont*)&fonts::FreeSansBold9pt7b
                                         : (const lgfx::IFont*)&fonts::Font2;
    _canvas.setFont(topFont);
    if (!topBold) timeW = _canvas.textWidth(p.time);
    _canvas.setTextDatum(lgfx::top_left);
    _canvas.setTextColor(C_YELLOW, C_CARD);
    _canvas.drawString(p.time, 55, y + 2);
    _canvas.setTextColor(C_BLUE, C_CARD);
    _canvas.drawString(wStr, 55 + timeW + 10, y + 2);

    String sky = p.vis + " " + p.clouds;
    _canvas.setFont(&fonts::Font2);
    _canvas.setTextColor(C_WHITE, C_CARD);
    while (sky.length() > 3 && _canvas.textWidth(sky) > 256) {
      sky.remove(sky.length() - 1);
    }
    _canvas.drawString(sky, 55, y + 17);
  }

  drawFooter(meta);
  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderPage4(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  drawTopBar(s, meta);

  _canvas.setFont(&fonts::FreeSansBold9pt7b);
  _canvas.setTextDatum(lgfx::middle_left);
  _canvas.setTextColor(C_YELLOW, C_BG);
  _canvas.drawString("TFRs (100 NM)", 6, 59);

  if (!s.tfrLoaded) {
    _canvas.fillRoundRect(14, 94, 292, 78, 6, C_CARD);
    _canvas.drawRoundRect(14, 94, 292, 78, 6, C_BORDER);
    drawFitText(160, 122, 276, "TFR feed unavailable",
                &fonts::FreeSansBold9pt7b, &fonts::Font2, C_ORANGE, C_CARD, lgfx::middle_center);
    _canvas.setFont(&fonts::Font2);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.setTextColor(C_MUTED, C_CARD);
    _canvas.drawString("Ensure hosted API includes TFR support", 160, 150);
    drawFooter(meta);
    _canvas.pushSprite(0, 0);
    return;
  }

  _canvas.setFont(&fonts::Font2);
  _canvas.setTextDatum(lgfx::middle_right);
  _canvas.setTextColor(C_MUTED, C_BG);
  _canvas.drawString("US:" + String(s.tfrUsTotal), 314, 59);

  if (s.tfrItemCount == 0) {
    _canvas.fillRoundRect(10, 80, 300, 128, 6, _lcd.color565(0x06, 0x1A, 0x0C));
    _canvas.drawRoundRect(10, 80, 300, 128, 6, C_GREEN);
    _canvas.setFont(&fonts::FreeSansBold18pt7b);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.setTextColor(C_GREEN, _lcd.color565(0x06, 0x1A, 0x0C));
    _canvas.drawString("CLEAR", 160, 122);
    drawFitText(160, 168, 280, "No active TFRs within 100 NM",
                &fonts::FreeSansBold9pt7b, &fonts::Font2, C_WHITE, _lcd.color565(0x06, 0x1A, 0x0C),
                lgfx::middle_center);
    drawFooter(meta);
    _canvas.pushSprite(0, 0);
    return;
  }

  for (size_t i = 0; i < s.tfrItemCount && i < 3; i++) {
    const int y = 76 + (int)i * 47;
    const TfrBrief& t = s.tfrs[i];
    uint16_t accent = t.inside ? _lcd.color565(0xFF, 0x38, 0x38) : C_ORANGE;

    _canvas.fillRoundRect(4, y, 312, 43, 4, C_CARD);
    _canvas.fillRect(4, y, 4, 43, accent);

    _canvas.setFont(&fonts::Font2);
    _canvas.setTextDatum(lgfx::middle_center);
    _canvas.fillRoundRect(12, y + 4, 72, 18, 3, accent);
    _canvas.setTextColor(C_BLACK, accent);
    String tag = t.inside ? "OVER FLD" : t.type;
    while (tag.length() > 3 && _canvas.textWidth(tag) > 66) {
      tag.remove(tag.length() - 1);
    }
    _canvas.drawString(tag, 48, y + 13);

    String metaLine = t.id + "  " + (t.inside ? "0nm" : (String(t.distNm, 1) + "nm " + t.bearing));
    drawFitText(90, y + 13, 220, metaLine, &fonts::FreeSansBold9pt7b, &fonts::Font2,
                C_YELLOW, C_CARD, lgfx::middle_left);

    String title = t.title;
    _canvas.setFont(&fonts::Font2);
    _canvas.setTextDatum(lgfx::top_left);
    _canvas.setTextColor(C_WHITE, C_CARD);
    while (title.length() > 3 && _canvas.textWidth(title) > 296) {
      title.remove(title.length() - 1);
    }
    _canvas.drawString(title, 12, y + 25);
  }

  drawFooter(meta);
  _canvas.pushSprite(0, 0);
}

void WaveshareLcd2Display::renderPage5(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  _canvas.fillSprite(C_BG);
  drawTopBar(s, meta);

  if (!s.sun.valid) {
    _canvas.fillRoundRect(14, 94, 292, 78, 6, C_CARD);
    _canvas.drawRoundRect(14, 94, 292, 78, 6, C_BORDER);
    drawFitText(160, 133, 276, "Solar / twilight data unavailable",
                &fonts::FreeSansBold9pt7b, &fonts::Font2, C_MUTED, C_CARD, lgfx::middle_center);
    drawFooter(meta);
    _canvas.pushSprite(0, 0);
    return;
  }

  // Row 0 header: Phase badge + Next event
  uint16_t pCol = (s.sun.phase == "DAYLIGHT") ? C_YELLOW : ((s.sun.phase == "NIGHT") ? C_BORDER : C_ORANGE);
  uint16_t pTxt = (s.sun.phase == "NIGHT") ? C_WHITE : C_BLACK;
  _canvas.fillRoundRect(4, 52, 98, 22, 4, pCol);
  drawFitText(53, 63, 92, s.sun.phase, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              pTxt, pCol, lgfx::middle_center);

  drawFitText(108, 63, 208, s.sun.nextText, &fonts::FreeSansBold9pt7b, &fonts::Font2,
              C_WHITE, C_BG, lgfx::middle_left);

  // 2x3 Solar grid
  drawMetricCard(4,   78,  101, 38, "DAWN",  C_ORANGE, s.sun.dawn);
  drawMetricCard(109, 78,  101, 38, "RISE",  C_YELLOW, s.sun.rise);
  drawMetricCard(214, 78,  101, 38, "NOON",  C_BLUE,   s.sun.noon);
  drawMetricCard(4,   119, 101, 38, "DUSK",  C_ORANGE, s.sun.dusk);
  drawMetricCard(109, 119, 101, 38, "SET",   C_YELLOW, s.sun.set);
  drawMetricCard(214, 119, 101, 38, "NIGHT", C_GREEN,  s.sun.night6157);

  // Daylight duration
  drawFitText(6, 171, 308, "Daylight: " + s.sun.daylight,
              &fonts::FreeSansBold9pt7b, &fonts::Font2, C_WHITE, C_BG, lgfx::middle_left);

  // 24h daylight/twilight bar (x=10, y=189, w=300, h=16)
  const int bx = 10, by = 189, bw = 300, bh = 16;
  _canvas.fillRoundRect(bx, by, bw, bh, 4, C_CARD);
  _canvas.drawRoundRect(bx, by, bw, bh, 4, C_BORDER);

  auto pctToX = [&](float pct) {
    float c = pct < 0.0f ? 0.0f : (pct > 100.0f ? 100.0f : pct);
    return bx + (int)roundf((c / 100.0f) * bw);
  };

  int xCd = pctToX(s.sun.bar[0]);
  int xSr = pctToX(s.sun.bar[1]);
  int xSs = pctToX(s.sun.bar[2]);
  int xCdsk = pctToX(s.sun.bar[3]);
  int xNow = pctToX(s.sun.bar[4]);

  if (xSr > xCd)   _canvas.fillRect(xCd, by + 2, xSr - xCd, bh - 4, C_ORANGE);
  if (xSs > xSr)   _canvas.fillRect(xSr, by + 2, xSs - xSr, bh - 4, C_YELLOW);
  if (xCdsk > xSs) _canvas.fillRect(xSs, by + 2, xCdsk - xSs, bh - 4, C_ORANGE);
  _canvas.fillRect(xNow - 1, by - 2, 3, bh + 4, C_WHITE);

  drawFooter(meta);
  _canvas.pushSprite(0, 0);
}
#endif // WAVESHARE_S3_TOUCH_LCD_2
