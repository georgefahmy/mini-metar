#ifdef ELECROW_CROWPANEL_7
#include "elecrow_crowpanel7_display.h"
#include <Wire.h>
#include <math.h>
#include <soc/gpio_periph.h>
#include <soc/gpio_reg.h>
#include <soc/io_mux_reg.h>
#include <soc/soc.h>

// Elecrow CrowPanel 7.0" ESP32-S3 HMI (DIS08070H / ESP32-S3-WROOM-1-N4R8)
// Supports 1x (800x480 native), Desk LED (800x480 + 4px LED grid), and 2x-4x scaling.
static constexpr int TP_SDA_PIN = 19;
static constexpr int TP_SCL_PIN = 20;
static constexpr uint8_t PCA9557_ADDR = 0x18;
static constexpr uint8_t GT911_ADDR_1 = 0x5D;
static constexpr uint8_t GT911_ADDR_2 = 0x14;
static constexpr uint16_t GT911_REG_STATUS = 0x814E;
static constexpr uint16_t GT911_REG_POINT1 = 0x8150;

// Pure pitch black background & high-contrast LED palette
static constexpr uint16_t C_BG     = 0x0000; // #000000 pure black
static constexpr uint16_t C_BORDER = 0x2188; // #233349 divider
static constexpr uint16_t C_YELLOW = 0xFF02; // #F8E016
static constexpr uint16_t C_BLUE   = 0x4D1F; // #4DA3FF
static constexpr uint16_t C_GREEN  = 0x276A; // #24EC52
static constexpr uint16_t C_ORANGE = 0xFCA5; // #FF9429
static constexpr uint16_t C_RED    = 0xF9C7; // #FF3838
static constexpr uint16_t C_WHITE  = 0xF7BF; // #F4F7FB
static constexpr uint16_t C_MUTED  = 0x7C95; // #7F91A8
static constexpr uint16_t C_BLACK  = 0x0000;

static inline uint16_t dimSwap565_50(uint16_t swapped) {
  uint16_t c = __builtin_bswap16(swapped);
  return __builtin_bswap16((uint16_t)((c & 0xF7DE) >> 1));
}

LGFX_CrowPanel7::LGFX_CrowPanel7() {
  {
    auto cfg = _panel.config();
    cfg.memory_width  = 800;
    cfg.memory_height = 480;
    cfg.panel_width   = 800;
    cfg.panel_height  = 480;
    cfg.offset_x      = 0;
    cfg.offset_y      = 0;
    _panel.config(cfg);
  }
  {
    auto cfg = _panel.config_detail();
    cfg.use_psram = 1;
    _panel.config_detail(cfg);
  }
  {
    auto cfg = _bus.config();
    cfg.panel = &_panel;

    cfg.pin_d0  = GPIO_NUM_15;
    cfg.pin_d1  = GPIO_NUM_7;
    cfg.pin_d2  = GPIO_NUM_6;
    cfg.pin_d3  = GPIO_NUM_5;
    cfg.pin_d4  = GPIO_NUM_4;
    cfg.pin_d5  = GPIO_NUM_9;
    cfg.pin_d6  = GPIO_NUM_46;
    cfg.pin_d7  = GPIO_NUM_3;
    cfg.pin_d8  = GPIO_NUM_8;
    cfg.pin_d9  = GPIO_NUM_16;
    cfg.pin_d10 = GPIO_NUM_1;
    cfg.pin_d11 = GPIO_NUM_14;
    cfg.pin_d12 = GPIO_NUM_21;
    cfg.pin_d13 = GPIO_NUM_47;
    cfg.pin_d14 = GPIO_NUM_48;
    cfg.pin_d15 = GPIO_NUM_45;

    cfg.pin_henable = GPIO_NUM_41;
    cfg.pin_vsync   = GPIO_NUM_40;
    cfg.pin_hsync   = GPIO_NUM_39;
    cfg.pin_pclk    = GPIO_NUM_0;
    cfg.freq_write  = 12000000;

    cfg.hsync_polarity    = 0;
    cfg.hsync_front_porch = 40;
    cfg.hsync_pulse_width = 48;
    cfg.hsync_back_porch  = 40;
    cfg.vsync_polarity    = 0;
    cfg.vsync_front_porch = 1;
    cfg.vsync_pulse_width = 31;
    cfg.vsync_back_porch  = 13;
    cfg.pclk_active_neg   = 1;
    cfg.de_idle_high      = 0;
    cfg.pclk_idle_high    = 0;

    _bus.config(cfg);
  }
  _panel.setBus(&_bus);

  {
    auto cfg = _light.config();
    cfg.pin_bl = GPIO_NUM_2;
    cfg.invert = false;
    cfg.freq   = 5000;
    cfg.pwm_channel = 7;
    _light.config(cfg);
    _panel.setLight(&_light);
  }

  setPanel(&_panel);
}

void ElecrowCrowPanel7Display::initTouchI2C() {
  Wire.begin(TP_SDA_PIN, TP_SCL_PIN, 100000);
  Wire.setTimeOut(50);

  auto writePca = [](uint8_t reg, uint8_t val) {
    Wire.beginTransmission(PCA9557_ADDR);
    Wire.write(reg);
    Wire.write(val);
    Wire.endTransmission();
  };

  auto scanI2C = [](String& outFound, bool& g5d, bool& g14) {
    outFound = "";
    g5d = false;
    g14 = false;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        if (outFound.length()) outFound += ",";
        outFound += "0x" + String(addr, HEX);
        if (addr == GT911_ADDR_1) g5d = true;
        if (addr == GT911_ADDR_2) g14 = true;
      }
    }
    if (!outFound.length()) outFound = "none";
  };

  // Stage 1: Probe natural power-on state before modifying GPIO38 or PCA9557
  String stage = "s1";
  String found = "";
  bool hasGt5D = false;
  bool hasGt14 = false;
  scanI2C(found, hasGt5D, hasGt14);

  // Stage 2: Pulse GT911 RST/INT via PCA9557 keeping IO2..IO7 HIGH so power rails stay on
  if (!hasGt5D && !hasGt14) {
    Wire.beginTransmission(PCA9557_ADDR);
    if (Wire.endTransmission() == 0) {
      stage = "s2";
      writePca(0x02, 0x00); // Normal polarity
      writePca(0x01, 0xFC); // IO0=LOW(RST), IO1=LOW(INT), IO2..IO7=HIGH
      writePca(0x03, 0x00); // Outputs
      delay(20);
      writePca(0x01, 0xFD); // IO0=HIGH(RST), IO1=LOW(INT), IO2..IO7=HIGH
      delay(120);
      writePca(0x03, 0xFF); // Release all to high-Z input
      delay(100);
      scanI2C(found, hasGt5D, hasGt14);
    }
  }

  // Stage 3: Fallback trying GPIO 38 HIGH + re-scan
  if (!hasGt5D && !hasGt14) {
    stage = "s3";
    pinMode(38, OUTPUT);
    digitalWrite(38, HIGH);
    delay(80);
    scanI2C(found, hasGt5D, hasGt14);
  }

  _i2cReady = hasGt5D || hasGt14;
  _gtAddr = hasGt5D ? GT911_ADDR_1 : GT911_ADDR_2;

  _touchDiag = "i2c(19,20)[" + stage + "]=" + found + " gt=" + (_i2cReady ? ("0x" + String(_gtAddr, HEX)) : "miss");
}

void ElecrowCrowPanel7Display::initImu() {
  _imuType = 0;
  _imuAddr = 0;

  // Probe optional external QMI8658 (0x6B) or MPU6050 (0x68/0x69) on I2C(19,20)
  Wire.beginTransmission(0x6B);
  if (Wire.endTransmission() == 0) {
    Wire.beginTransmission(0x6B);
    Wire.write(0x00);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)0x6B, (uint8_t)1) == 1) {
      uint8_t who = Wire.read();
      if (who == 0x05) {
        auto writeQmi = [](uint8_t reg, uint8_t val) {
          Wire.beginTransmission(0x6B);
          Wire.write(reg);
          Wire.write(val);
          Wire.endTransmission();
        };
        writeQmi(0x02, 0x40);
        writeQmi(0x03, 0x15);
        writeQmi(0x08, 0x01);
        delay(20);
        _imuType = 1;
        _imuAddr = 0x6B;
      }
    }
  }

  if (_imuType == 0) {
    for (uint8_t addr : { (uint8_t)0x68, (uint8_t)0x69 }) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        Wire.beginTransmission(addr);
        Wire.write(0x6B);
        Wire.write(0x00);
        Wire.endTransmission();
        delay(20);
        _imuType = 2;
        _imuAddr = addr;
        break;
      }
    }
  }

  _touchDiag += String(" imu=") + (_imuType == 1 ? "qmi" : (_imuType == 2 ? "mpu" : "none"));
  Serial.println("[lcd7] " + _touchDiag);
}

bool ElecrowCrowPanel7Display::readImuAy(float& ay) {
  if (_imuType == 1) {
    Wire.beginTransmission(_imuAddr);
    Wire.write(0x37);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(_imuAddr, (uint8_t)2) != 2) return false;
    int16_t raw = (int16_t)((uint16_t)Wire.read() | ((uint16_t)Wire.read() << 8));
    ay = raw / 8192.0f;
    return true;
  }
  if (_imuType == 2) {
    Wire.beginTransmission(_imuAddr);
    Wire.write(0x3D);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(_imuAddr, (uint8_t)2) != 2) return false;
    int16_t raw = (int16_t)(((uint16_t)Wire.read() << 8) | (uint16_t)Wire.read());
    ay = raw / 16384.0f;
    return true;
  }
  return false;
}

bool ElecrowCrowPanel7Display::readGt911(uint16_t& rawX, uint16_t& rawY, uint8_t& points) {
  if (!_i2cReady) return false;

  Wire.beginTransmission(_gtAddr);
  Wire.write((uint8_t)(GT911_REG_STATUS >> 8));
  Wire.write((uint8_t)(GT911_REG_STATUS & 0xFF));
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(_gtAddr, (uint8_t)1) < 1) return false;
  uint8_t status = Wire.read();

  bool bufferReady = (status & 0x80) != 0;
  points = status & 0x0F;
  if (!bufferReady) return false;

  bool gotCoord = false;
  if (points > 0) {
    Wire.beginTransmission(_gtAddr);
    Wire.write((uint8_t)(GT911_REG_POINT1 >> 8));
    Wire.write((uint8_t)(GT911_REG_POINT1 & 0xFF));
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(_gtAddr, (uint8_t)4) == 4) {
      uint8_t xl = Wire.read();
      uint8_t xh = Wire.read();
      uint8_t yl = Wire.read();
      uint8_t yh = Wire.read();
      rawX = (uint16_t)xl | ((uint16_t)xh << 8);
      rawY = (uint16_t)yl | ((uint16_t)yh << 8);
      gotCoord = true;
    }
  }

  Wire.beginTransmission(_gtAddr);
  Wire.write((uint8_t)(GT911_REG_STATUS >> 8));
  Wire.write((uint8_t)(GT911_REG_STATUS & 0xFF));
  Wire.write((uint8_t)0x00);
  Wire.endTransmission();

  return gotCoord && points > 0;
}

bool ElecrowCrowPanel7Display::allocateVirtualFb(uint8_t scale) {
  _pixelScale = (scale == 5) ? 5 : 4;
  uint8_t ls = layoutScale();
  _vw = (ls == 1) ? 800 : (ls == 2) ? 400 : (ls == 3) ? 266 : 200;
  _vh = 480 / ls;

  if (_fb.getBuffer() != nullptr && _fb.width() == _vw && _fb.height() == _vh) {
    _fb.fillSprite(C_BG);
    return true;
  }

  _fb.deleteSprite();
  _fb.setPsram(true);
  _fb.setColorDepth(16);
  bool fbOk = _fb.createSprite(_vw, _vh);
  if (fbOk) {
    _fb.setTextWrap(false);
    _fb.fillSprite(C_BG);
  }
  return fbOk;
}

const lgfx::IFont* ElecrowCrowPanel7Display::fontSmall() const {
  switch (layoutScale()) {
    case 1:  return &fonts::DejaVu24;
    case 2:  return &fonts::DejaVu12;
    case 3:  return &fonts::DejaVu9;
    default: return &fonts::TomThumb;
  }
}

const lgfx::IFont* ElecrowCrowPanel7Display::fontBody() const {
  switch (layoutScale()) {
    case 1:  return &fonts::FreeSansBold18pt7b;
    case 2:  return &fonts::DejaVu18;
    case 3:  return &fonts::DejaVu12;
    default: return &fonts::Font0;
  }
}

const lgfx::IFont* ElecrowCrowPanel7Display::fontClock() const {
  switch (layoutScale()) {
    case 1:  return &fonts::DejaVu40;
    case 2:  return &fonts::DejaVu18;
    case 3:  return &fonts::DejaVu12;
    default: return &fonts::Font0;
  }
}

void ElecrowCrowPanel7Display::drawCenteredBadge(int x, int y, int w, int h, const String& text,
                                                 uint16_t bgColor, uint16_t fgColor, bool isTopBadge) {
  _fb.fillRect(x, y, w, h, bgColor);
  _fb.setTextColor(fgColor, bgColor);

  uint8_t ls = layoutScale();
  if (ls == 4) {
    int sizeX = isTopBadge ? ((text.length() <= 4) ? 2 : 1) : 1;
    int sizeY = isTopBadge ? 2 : 1;
    _fb.setFont(&fonts::Font0);
    _fb.setTextSize(sizeX, sizeY);
    _fb.setTextDatum(lgfx::top_left);
    // Font0 glyphs occupy rows 0..6 of the 8px cell and columns 0..4 of 6px (leaving blank trailing edge).
    int inkH = 7 * sizeY;
    int inkW = max(1, (int)_fb.textWidth(text) - sizeX);
    int drawX = x + (w - inkW) / 2;
    int drawY = y + (h - inkH) / 2;
    _fb.drawString(text, drawX, drawY);
    _fb.setTextSize(1, 1);
    return;
  }

  _fb.setTextSize(1, 1);
  const lgfx::IFont* font = nullptr;
  int capH = 0;
  int capTop = 0;

  if (isTopBadge) {
    if (ls == 3) {
      font = &fonts::FreeSansBold12pt7b; capH = 18; capTop = -17;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 4) {
        font = &fonts::DejaVu18; capH = 13; capTop = -12;
      }
    } else if (ls == 2) {
      font = &fonts::FreeSansBold18pt7b; capH = 26; capTop = -25;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 6) {
        font = &fonts::DejaVu24; capH = 18; capTop = -17;
      }
    } else {
      font = &fonts::DejaVu72; capH = 54; capTop = -52;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 12) {
        font = &fonts::DejaVu56; capH = 43; capTop = -41;
      }
    }
  } else {
    if (ls == 3) {
      font = &fonts::DejaVu12; capH = 9; capTop = -8;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 2) {
        font = &fonts::DejaVu9; capH = 7; capTop = -6;
      }
    } else if (ls == 2) {
      font = &fonts::DejaVu18; capH = 13; capTop = -12;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 4) {
        font = &fonts::DejaVu12; capH = 9; capTop = -8;
      }
    } else {
      font = &fonts::FreeSansBold18pt7b; capH = 26; capTop = -25;
      _fb.setFont(font);
      if ((int)_fb.textWidth(text) > w - 8) {
        font = &fonts::DejaVu24; capH = 18; capTop = -17;
      }
    }
  }

  _fb.setFont(font);
  _fb.setTextDatum(lgfx::baseline_center);
  int baseY = y + (h - capH) / 2 - capTop;
  _fb.drawString(text, x + w / 2, baseY);
}

void ElecrowCrowPanel7Display::begin() {
  initTouchI2C();
  initImu();

  _lcd.init();
  PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[40]);
  bool vsyncOk = waitForVsync(60);
  _rotation = 0;
  _lcd.setRotation(0);
  _lcd.setColorDepth(16);
  _lcd.setBrightness(220);

  _out.setPsram(true);
  _out.setColorDepth(16);
  bool outOk = _out.createSprite(800, 480);

  _wipeOld.setPsram(true);
  _wipeOld.setColorDepth(16);
  bool wOldOk = _wipeOld.createSprite(400, 240);

  _wipeNew.setPsram(true);
  _wipeNew.setColorDepth(16);
  bool wNewOk = _wipeNew.createSprite(400, 240);

  _wipeFrame.setPsram(true);
  _wipeFrame.setColorDepth(16);
  bool wFrameOk = _wipeFrame.createSprite(400, 240);
  if (wFrameOk) _wipeFrame.setTextWrap(false);

  bool wipeOk = wOldOk && wNewOk && wFrameOk && (_lcd.frameBuffer() != nullptr);
  _transitionPending = false;

  _hiRes.setPsram(true);
  _hiRes.setColorDepth(16);
  bool hiOk = _hiRes.createSprite(400, 240);
  if (hiOk) {
    _hiRes.setTextWrap(false);
    _hiRes.fillSprite(C_BG);
  }
  clearHiResOverlay();

  bool fbOk = allocateVirtualFb(_pixelScale);

  if (!fbOk || !outOk) {
    Serial.printf("[lcd7] WARNING: sprite alloc failed (fb=%d out=%d hi=%d wipe=%d vsync=%d)\n",
                  fbOk, outOk, hiOk, wipeOk, vsyncOk ? 1 : 0);
  } else {
    Serial.printf("[lcd7] ready: %dx%d (%dx, hi=%d, wipe=%d, vsync=%d, free PSRAM: %u bytes)\n",
                  _vw, _vh, _pixelScale, hiOk ? 1 : 0, wipeOk ? 1 : 0, vsyncOk ? 1 : 0, (unsigned)ESP.getFreePsram());
  }
  _ready = fbOk && outOk;
}

void ElecrowCrowPanel7Display::clearHiResOverlay() {
  _hiResActive = false;
  _hiResX = 0;
  _hiResY = 0;
  _hiResW = 0;
  _hiResH = 0;
}

void ElecrowCrowPanel7Display::downsampleOutTo2x(LGFX_Sprite& dst2x) {
  const uint16_t* s = (const uint16_t*)_out.getBuffer();
  uint16_t* d = (uint16_t*)dst2x.getBuffer();
  if (!s || !d) return;
  for (int hy = 0; hy < 240; hy++) {
    const uint16_t* srow = s + (hy * 2) * 800;
    uint16_t* drow = d + hy * 400;
    for (int hx = 0; hx < 400; hx++) {
      drow[hx] = srow[hx * 2];
    }
  }
}

void ElecrowCrowPanel7Display::prepareAirportTransition() {
  if (!_ready || _out.getBuffer() == nullptr || _wipeOld.getBuffer() == nullptr) return;
  downsampleOutTo2x(_wipeOld);
  _transitionPending = true;
}

void ElecrowCrowPanel7Display::drawAirplane3D(LGFX_Sprite& spr, float planeZ, float rollRad, float propRad, bool flip180,
                                              int16_t* rowX0, int16_t* rowX1) {
  const float cosR = cosf(rollRad);
  const float sinR = sinf(rollRad);
  const float pitchCos = cosf(0.16f);
  const float pitchSin = sinf(0.16f);
  const float focal = 265.0f;

  auto markBox = [&](int x0, int y0, int x1, int y1) {
    int lx0 = max(0, min(x0, x1) - 1);
    int ly0 = max(0, min(y0, y1) - 1);
    int lx1 = min(400, max(x0, x1) + 2);
    int ly1 = min(240, max(y0, y1) + 2);
    for (int y = ly0; y < ly1; y++) {
      if (lx0 < rowX0[y]) rowX0[y] = (int16_t)lx0;
      if (lx1 > rowX1[y]) rowX1[y] = (int16_t)lx1;
    }
  };

  auto markCircle = [&](int cx, int cy, int r) {
    int rOut = r + 2;
    int rOut2 = rOut * rOut;
    int ly0 = max(0, cy - rOut);
    int ly1 = min(240, cy + rOut + 1);
    for (int y = ly0; y < ly1; y++) {
      int dy = y - cy;
      int rem = rOut2 - dy * dy;
      int hw = (rem > 0) ? ((int)ceilf(sqrtf((float)rem)) + 1) : 2;
      int lx0 = max(0, cx - hw);
      int lx1 = min(400, cx + hw);
      if (lx0 < rowX0[y]) rowX0[y] = (int16_t)lx0;
      if (lx1 > rowX1[y]) rowX1[y] = (int16_t)lx1;
    }
  };

  auto markLine = [&](int x0, int y0, int x1, int y1, bool thick) {
    int ly0 = max(0, min(y0, y1) - 1);
    int ly1 = min(240, max(y0, y1) + (thick ? 3 : 2));
    if (y0 == y1) {
      int lx0 = max(0, min(x0, x1) - 1);
      int lx1 = min(400, max(x0, x1) + 2);
      for (int y = ly0; y < ly1; y++) {
        if (lx0 < rowX0[y]) rowX0[y] = (int16_t)lx0;
        if (lx1 > rowX1[y]) rowX1[y] = (int16_t)lx1;
      }
      return;
    }
    int dy = y1 - y0;
    int pad = max(2, (int)ceilf(fabsf((float)(x1 - x0) / (float)dy)) + 1);
    for (int y = ly0; y < ly1; y++) {
      float u = constrain((float)(y - y0) / (float)dy, 0.0f, 1.0f);
      int cx = (int)roundf(x0 + u * (x1 - x0));
      int lx0 = max(0, cx - pad);
      int lx1 = min(400, cx + pad + 1);
      if (lx0 < rowX0[y]) rowX0[y] = (int16_t)lx0;
      if (lx1 > rowX1[y]) rowX1[y] = (int16_t)lx1;
    }
  };

  struct Pt2 { int x; int y; float dz; bool ok; };
  auto proj = [&](float ax, float ay, float az) -> Pt2 {
    float rx = ax * cosR - ay * sinR;
    float ry = ax * sinR + ay * cosR;
    float rz = az;

    // Slight downward camera look-angle so upper wings, canopy, and vertical tail read clearly
    float py = ry * pitchCos + rz * pitchSin + 0.22f;
    float pz = -ry * pitchSin + rz * pitchCos;
    float dz = planeZ - pz;
    if (dz <= 0.08f) return {0, 0, dz, false};

    float sc = focal / dz;
    float sx = 200.0f + rx * sc;
    float sy = 120.0f + py * sc;
    if (flip180) {
      sx = 400.0f - sx;
      sy = 240.0f - sy;
    }
    return {(int)roundf(sx), (int)roundf(sy), dz, true};
  };

  auto tri3d = [&](float x0, float y0, float z0,
                   float x1, float y1, float z1,
                   float x2, float y2, float z2, uint16_t color) {
    Pt2 a = proj(x0, y0, z0);
    Pt2 b = proj(x1, y1, z1);
    Pt2 c = proj(x2, y2, z2);
    if (!a.ok || !b.ok || !c.ok) return;
    int minX = min(a.x, min(b.x, c.x)), maxX = max(a.x, max(b.x, c.x));
    int minY = min(a.y, min(b.y, c.y)), maxY = max(a.y, max(b.y, c.y));
    if (maxX < -60 || minX > 460 || maxY < -60 || minY > 300) return;
    markBox(minX, minY, maxX, maxY);
    spr.fillTriangle(a.x, a.y, b.x, b.y, c.x, c.y, color);
  };

  auto quad3d = [&](float x0, float y0, float z0,
                    float x1, float y1, float z1,
                    float x2, float y2, float z2,
                    float x3, float y3, float z3, uint16_t color) {
    tri3d(x0, y0, z0, x1, y1, z1, x2, y2, z2, color);
    tri3d(x0, y0, z0, x2, y2, z2, x3, y3, z3, color);
  };

  auto line3d = [&](float x0, float y0, float z0,
                    float x1, float y1, float z1, uint16_t color, bool thick = false) {
    Pt2 a = proj(x0, y0, z0);
    Pt2 b = proj(x1, y1, z1);
    if (!a.ok || !b.ok) return;
    markLine(a.x, a.y, b.x, b.y, thick);
    spr.drawLine(a.x, a.y, b.x, b.y, color);
    if (thick) spr.drawLine(a.x, a.y + 1, b.x, b.y + 1, color);
  };

  // 1. Converging 3D wingtip contrails stretching far behind the aircraft
  line3d(-2.12f, -0.02f, -0.30f, -2.22f, -0.02f, -4.2f, C_BLUE, true);
  line3d( 2.12f, -0.02f, -0.30f,  2.22f, -0.02f, -4.2f, C_BLUE, true);

  // 2. Horizontal tailplane (stabilizer)
  quad3d(-0.68f, -0.03f, -1.62f,  0.68f, -0.03f, -1.62f,
          0.56f, -0.03f, -1.92f, -0.56f, -0.03f, -1.92f, 0xCE79);

  // 3. Vertical tail fin + rudder accent
  tri3d(0.0f, -0.04f, -1.18f, 0.0f, -0.74f, -1.78f, 0.0f, -0.04f, -1.92f, C_WHITE);
  tri3d(0.0f, -0.08f, -1.30f, 0.0f, -0.66f, -1.76f, 0.0f, -0.08f, -1.60f, C_BLUE);

  // 4. Rear tapered fuselage
  quad3d(-0.22f, -0.06f, -0.25f,  0.22f, -0.06f, -0.25f,
          0.07f, -0.02f, -1.85f, -0.07f, -0.02f, -1.85f, 0xBDF7);
  quad3d(-0.22f, -0.06f, -0.25f, -0.20f,  0.14f, -0.25f,
         -0.06f,  0.07f, -1.85f, -0.07f, -0.02f, -1.85f, 0x7BCF);
  quad3d( 0.22f, -0.06f, -0.25f,  0.20f,  0.14f, -0.25f,
          0.06f,  0.07f, -1.85f,  0.07f, -0.02f, -1.85f, 0x7BCF);

  // 5. Low swept main wings (slight dihedral) + leading edge & nav wingtips
  quad3d(-0.22f, 0.11f,  0.22f, -2.14f, -0.03f, -0.06f,
         -2.10f, -0.03f, -0.34f, -0.22f,  0.11f, -0.36f, C_WHITE);
  quad3d( 0.22f, 0.11f,  0.22f,  2.14f, -0.03f, -0.06f,
          2.10f, -0.03f, -0.34f,  0.22f,  0.11f, -0.36f, C_WHITE);
  quad3d(-0.22f, 0.11f,  0.22f, -2.14f, -0.03f, -0.06f,
         -2.14f, 0.02f,  -0.06f, -0.22f,  0.18f,  0.22f, 0x632C);
  quad3d( 0.22f, 0.11f,  0.22f,  2.14f, -0.03f, -0.06f,
          2.14f, 0.02f,  -0.06f,  0.22f,  0.18f,  0.22f, 0x632C);
  line3d(-0.22f, 0.10f, 0.22f, -2.14f, -0.03f, -0.06f, C_BLUE, true);
  line3d( 0.22f, 0.10f, 0.22f,  2.14f, -0.03f, -0.06f, C_BLUE, true);

  // Accurate head-on wingtip navigation lights: Green starboard (viewer left -X), Red port (viewer right +X)
  Pt2 stbdTip = proj(-2.14f, -0.02f, -0.08f);
  Pt2 portTip = proj( 2.14f, -0.02f, -0.08f);
  int tipR = max(2, min(6, (int)roundf(3.0f / max(0.35f, planeZ))));
  if (stbdTip.ok && stbdTip.x >= -20 && stbdTip.x <= 420) {
    markCircle(stbdTip.x, stbdTip.y, tipR);
    spr.fillCircle(stbdTip.x, stbdTip.y, tipR, C_GREEN);
  }
  if (portTip.ok && portTip.x >= -20 && portTip.x <= 420) {
    markCircle(portTip.x, portTip.y, tipR);
    spr.fillCircle(portTip.x, portTip.y, tipR, 0xF800);
  }

  // 6. Forward fuselage & engine cowling + cooling air intakes
  quad3d(-0.22f, -0.06f, -0.25f,  0.22f, -0.06f, -0.25f,
          0.16f, -0.02f,  0.96f, -0.16f, -0.02f,  0.96f, C_WHITE);
  quad3d(-0.22f, -0.06f, -0.25f, -0.22f,  0.18f, -0.25f,
         -0.15f,  0.16f,  0.96f, -0.16f, -0.02f,  0.96f, 0xCE79);
  quad3d( 0.22f, -0.06f, -0.25f,  0.22f,  0.18f, -0.25f,
          0.15f,  0.16f,  0.96f,  0.16f, -0.02f,  0.96f, 0xCE79);
  quad3d(-0.20f,  0.16f,  0.20f,  0.20f,  0.16f,  0.20f,
          0.14f,  0.16f,  0.96f, -0.14f,  0.16f,  0.96f, 0x7BCF);
  quad3d(-0.16f, -0.02f, 0.96f,  0.16f, -0.02f, 0.96f,
          0.14f,  0.16f, 0.96f, -0.14f,  0.16f, 0.96f, 0xBDF7);
  quad3d(-0.13f,  0.02f, 0.98f, -0.04f,  0.02f, 0.98f,
         -0.04f,  0.09f, 0.98f, -0.12f,  0.09f, 0.98f, C_BG);
  quad3d( 0.04f,  0.02f, 0.98f,  0.13f,  0.02f, 0.98f,
          0.12f,  0.09f, 0.98f,  0.04f,  0.09f, 0.98f, C_BG);

  // 7. Bubble canopy + frame & highlight
  quad3d(-0.15f, -0.05f, -0.46f,  0.15f, -0.05f, -0.46f,
          0.12f, -0.04f,  0.34f, -0.12f, -0.04f,  0.34f, C_BORDER);
  tri3d(-0.14f, -0.05f, -0.42f, 0.0f, -0.34f, -0.06f, 0.14f, -0.05f, -0.42f, C_BLUE);
  tri3d(-0.14f, -0.05f, -0.42f, -0.11f, -0.04f, 0.34f, 0.0f, -0.34f, -0.06f, C_BLUE);
  tri3d( 0.14f, -0.05f, -0.42f,  0.0f, -0.34f, -0.06f, 0.11f, -0.04f, 0.34f, C_BLUE);
  tri3d(-0.11f, -0.04f,  0.34f,  0.11f, -0.04f, 0.34f, 0.0f, -0.34f, -0.06f, C_BLUE);
  tri3d(-0.07f, -0.10f,  0.22f,  0.02f, -0.10f, 0.22f, -0.01f, -0.28f, -0.02f, C_WHITE);

  // 8. Spinning 2-blade propeller & yellow nose spinner
  float px = cosf(propRad) * 0.46f;
  float py = sinf(propRad) * 0.46f;
  float ox = -sinf(propRad) * 0.04f;
  float oy =  cosf(propRad) * 0.04f;
  quad3d(-px - ox, 0.03f - py - oy, 1.09f, -px + ox, 0.03f - py + oy, 1.09f,
          px + ox, 0.03f + py + oy, 1.09f,  px - ox, 0.03f + py - oy, 1.09f, C_MUTED);
  Pt2 spin = proj(0.0f, 0.03f, 1.14f);
  if (spin.ok && spin.x >= -20 && spin.x <= 420) {
    int spR = max(2, min(14, (int)roundf(16.0f / max(0.30f, planeZ))));
    int discR = max(6, min(120, (int)roundf(115.0f / max(0.30f, planeZ))));
    markCircle(spin.x, spin.y, discR);
    spr.drawCircle(spin.x, spin.y, discR, C_BLUE);
    spr.fillCircle(spin.x, spin.y, spR, C_YELLOW);
  }
}

bool ElecrowCrowPanel7Display::waitForVsync(uint32_t timeoutMs) {
  auto vsyncHigh = []() -> bool {
    return ((REG_READ(GPIO_IN1_REG) >> (40 - 32)) & 1U) != 0;
  };
  unsigned long startUs = micros();
  unsigned long timeoutUs = (unsigned long)timeoutMs * 1000UL;
  // Wait for active-LOW VSYNC pulse falling edge
  while (!vsyncHigh()) {
    if ((unsigned long)(micros() - startUs) >= timeoutUs) return false;
    esp_rom_delay_us(20);
  }
  while (vsyncHigh()) {
    if ((unsigned long)(micros() - startUs) >= timeoutUs) return false;
    esp_rom_delay_us(20);
  }
  return true;
}

void ElecrowCrowPanel7Display::playAirplaneWipe(bool flip) {
  const uint16_t* oldBuf = (const uint16_t*)_wipeOld.getBuffer();
  uint16_t* newBuf = (uint16_t*)_wipeNew.getBuffer();
  uint16_t* frameBuf = (uint16_t*)_wipeFrame.getBuffer();
  uint16_t* lcdFb = _lcd.frameBuffer();
  if (!oldBuf || !newBuf || !frameBuf || !lcdFb) {
    _out.pushSprite(0, 0);
    return;
  }

  downsampleOutTo2x(_wipeNew);
  memcpy(frameBuf, oldBuf, 400UL * 240UL * sizeof(uint16_t));

  static constexpr int WIPE_FRAMES = 16;
  unsigned long wipeStartMs = millis();
  unsigned long compUs = 0, drawUs = 0, pushUs = 0;
  int vsyncHits = 0;
  uint32_t rowBuf[400];
  int16_t prevX0[240], prevX1[240], curX0[240], curX1[240];
  for (int y = 0; y < 240; y++) {
    prevX0[y] = 400;
    prevX1[y] = 0;
  }

  for (int f = 0; f < WIPE_FRAMES; f++) {
    float t = (float)f / (float)WIPE_FRAMES;
    float planeZ = 4.6f * powf(0.055f, t);
    float rollRad = -0.24f * (1.0f - t) + 0.14f * sinf(t * 3.14159265f);
    float propRad = f * 1.45f;

    float rt = constrain((t - 0.18f) / 0.80f, 0.0f, 1.0f);
    int radius = (int)roundf(242.0f * rt * rt);
    int r2 = radius * radius;

    for (int y = 0; y < 240; y++) {
      curX0[y] = 400;
      curX1[y] = 0;
    }
    if (radius > 0) {
      int rOut = radius + 2;
      int rOut2 = rOut * rOut;
      int cy0 = max(0, 120 - rOut);
      int cy1 = min(240, 120 + rOut + 1);
      for (int y = cy0; y < cy1; y++) {
        int dy = y - 120;
        int rem = rOut2 - dy * dy;
        int hw = (rem > 0) ? ((int)ceilf(sqrtf((float)rem)) + 1) : 2;
        curX0[y] = (int16_t)max(0, 200 - hw);
        curX1[y] = (int16_t)min(400, 200 + hw);
      }
    }

    unsigned long tComp = micros();
    for (int y = 0; y < 240; y++) {
      bool hasPrev = (prevX0[y] < prevX1[y]);
      int dy = y - 120;
      int dy2 = dy * dy;
      bool inCircle = (radius > 0 && dy2 < r2);
      if (!hasPrev && !inCircle) continue;

      const int rowOff = y * 400;
      const uint16_t* newRow = newBuf + rowOff;
      const uint16_t* oldRow = oldBuf + rowOff;
      uint16_t* dstRow = frameBuf + rowOff;
      if (!inCircle) {
        memcpy(dstRow + prevX0[y], oldRow + prevX0[y], (size_t)(prevX1[y] - prevX0[y]) * sizeof(uint16_t));
      } else {
        int halfW = (int)sqrtf((float)(r2 - dy2));
        int x0 = max(0, 200 - halfW);
        int x1 = min(400, 200 + halfW);
        if (hasPrev && prevX0[y] < x0) {
          int rx1 = min((int)prevX1[y], x0);
          memcpy(dstRow + prevX0[y], oldRow + prevX0[y], (size_t)(rx1 - prevX0[y]) * sizeof(uint16_t));
        }
        if (x1 > x0) memcpy(dstRow + x0, newRow + x0, (size_t)(x1 - x0) * sizeof(uint16_t));
        if (hasPrev && prevX1[y] > x1) {
          int rx0 = max((int)prevX0[y], x1);
          memcpy(dstRow + rx0, oldRow + rx0, (size_t)(prevX1[y] - rx0) * sizeof(uint16_t));
        }
      }
    }
    compUs += (unsigned long)(micros() - tComp);

    unsigned long tDraw = micros();
    if (radius > 4 && radius < 240) {
      _wipeFrame.drawCircle(200, 120, radius, C_BLUE);
      if (radius > 6) _wipeFrame.drawCircle(200, 120, radius - 1, C_WHITE);
    }

    if (planeZ > 0.28f) {
      drawAirplane3D(_wipeFrame, planeZ, rollRad, propRad, flip, curX0, curX1);
    }
    drawUs += (unsigned long)(micros() - tDraw);

    int firstY = 240, lastY = 0;
    for (int y = 0; y < 240; y++) {
      int rx0 = min((int)prevX0[y], (int)curX0[y]);
      int rx1 = max((int)prevX1[y], (int)curX1[y]);
      if (rx0 < rx1) {
        if (y < firstY) firstY = y;
        lastY = y + 1;
      }
    }

    if (waitForVsync(55)) vsyncHits++;
    if (firstY < lastY) {
      unsigned long tPush = micros();
      for (int y = firstY; y < lastY; y++) {
        int rx0 = min((int)prevX0[y], (int)curX0[y]);
        int rx1 = max((int)prevX1[y], (int)curX1[y]);
        if (rx0 >= rx1) continue;
        const uint16_t* srow = frameBuf + y * 400;
        for (int x = rx0; x < rx1; x++) {
          uint32_t c = srow[x];
          rowBuf[x] = (c << 16) | c;
        }
        const size_t rowBytes = (size_t)(rx1 - rx0) * 4;
        uint16_t* r0 = lcdFb + (y * 2) * 800 + rx0 * 2;
        memcpy(r0, rowBuf + rx0, rowBytes);
        memcpy(r0 + 800, rowBuf + rx0, rowBytes);
      }
      _lcd.display(0, firstY * 2, 800, (lastY - firstY) * 2);
      pushUs += (unsigned long)(micros() - tPush);
    }

    memcpy(prevX0, curX0, sizeof(prevX0));
    memcpy(prevX1, curX1, sizeof(prevX1));
    yield();
  }

  waitForVsync(55);
  _out.pushSprite(0, 0);
  Serial.printf("[wipe-3d] %d frames (%d vsync) in %lums (comp=%lu draw=%lu push=%lu)\n",
                WIPE_FRAMES, vsyncHits, millis() - wipeStartMs,
                compUs / 1000UL, drawUs / 1000UL, pushUs / 1000UL);
}

void ElecrowCrowPanel7Display::setPixelScale(uint8_t scale) {
  uint8_t clamped = (scale == 5) ? 5 : 4;
  if (clamped == _pixelScale && _ready) return;
  clearMarquees();
  clearHiResOverlay();
  _transitionPending = false;
  _pixelScale = clamped;
  if (_out.getBuffer() == nullptr) {
    // begin() not yet called; allocateVirtualFb will use _pixelScale on init
    uint8_t ls = layoutScale();
    _vw = (ls == 1) ? 800 : (ls == 2) ? 400 : (ls == 3) ? 266 : 200;
    _vh = 480 / ls;
    return;
  }
  bool fbOk = allocateVirtualFb(_pixelScale);
  _ready = fbOk && (_out.getBuffer() != nullptr);
  Serial.printf("[lcd7] resolution set: %dx%d (scale=%d, ok=%d, free PSRAM: %u bytes)\n",
                _vw, _vh, _pixelScale, _ready ? 1 : 0, (unsigned)ESP.getFreePsram());
}

void ElecrowCrowPanel7Display::presentFrame() {
  if (!_ready) return;
  const uint16_t* src = (const uint16_t*)_fb.getBuffer();
  uint16_t* dst = (uint16_t*)_out.getBuffer();
  const bool flip = (_rotation == 2);

  if (_pixelScale == 1) {
    if (!flip) {
      _fb.pushSprite(0, 0);
      return;
    }
    const size_t total = 800UL * 480UL;
    for (size_t i = 0; i < total; i++) {
      dst[total - 1 - i] = src[i];
    }
    if (_transitionPending && _wipeOld.getBuffer() != nullptr && _wipeNew.getBuffer() != nullptr &&
        _wipeFrame.getBuffer() != nullptr && _lcd.frameBuffer() != nullptr) {
      _transitionPending = false;
      playAirplaneWipe(flip);
      return;
    }
    _out.pushSprite(0, 0);
    return;
  }

  if (_pixelScale == 5) {
    // Native 800x480 with crisp 4px LED grid (1px black lines every 4px, 3x3 LED dot with 100% + core / 50% corners)
    if (!flip) {
      for (int y = 0; y < 480; y++) {
        uint16_t* drow = dst + y * 800;
        if ((y & 3) == 3) {
          memset(drow, 0, 800 * sizeof(uint16_t));
          continue;
        }
        const uint16_t* srow = src + y * 800;
        const bool yEdge = ((y & 3) != 1);
        for (int x = 0; x < 800; x++) {
          int xm4 = x & 3;
          if (xm4 == 3) {
            drow[x] = 0;
            continue;
          }
          uint16_t c = srow[x];
          if (c == 0) {
            drow[x] = 0;
          } else if (yEdge && xm4 != 1) {
            drow[x] = dimSwap565_50(c);
          } else {
            drow[x] = c;
          }
        }
      }
    } else {
      for (int dy = 0; dy < 480; dy++) {
        uint16_t* drow = dst + dy * 800;
        if ((dy & 3) == 3) {
          memset(drow, 0, 800 * sizeof(uint16_t));
          continue;
        }
        const uint16_t* srow = src + (479 - dy) * 800;
        const bool yEdge = ((dy & 3) != 1);
        for (int dx = 0; dx < 800; dx++) {
          int xm4 = dx & 3;
          if (xm4 == 3) {
            drow[dx] = 0;
            continue;
          }
          uint16_t c = srow[799 - dx];
          if (c == 0) {
            drow[dx] = 0;
          } else if (yEdge && xm4 != 1) {
            drow[dx] = dimSwap565_50(c);
          } else {
            drow[dx] = c;
          }
        }
      }
    }
    if (_transitionPending && _wipeOld.getBuffer() != nullptr && _wipeNew.getBuffer() != nullptr &&
        _wipeFrame.getBuffer() != nullptr && _lcd.frameBuffer() != nullptr) {
      _transitionPending = false;
      playAirplaneWipe(flip);
      return;
    }
    _out.pushSprite(0, 0);
    return;
  }

  memset(dst, 0, 800 * 480 * sizeof(uint16_t));

  if (_pixelScale == 2) {
    for (int vy = 0; vy < _vh; vy++) {
      const int dy = flip ? (_vh - 1 - vy) : vy;
      const uint16_t* srow = src + vy * _vw;
      uint16_t* r0 = dst + (dy * 2) * 800;
      uint16_t* r1 = r0 + 800;
      for (int vx = 0; vx < _vw; vx++) {
        uint16_t c = srow[vx];
        if (c == 0) continue;
        const int px = (flip ? (_vw - 1 - vx) : vx) * 2;
        r0[px] = c; r0[px + 1] = c;
        r1[px] = c; r1[px + 1] = c;
      }
    }
  } else if (_pixelScale == 3) {
    const int xOff = 1; // Center 266*3 = 798 across 800px
    for (int vy = 0; vy < _vh; vy++) {
      const int dy = flip ? (_vh - 1 - vy) : vy;
      const uint16_t* srow = src + vy * _vw;
      uint16_t* r0 = dst + (dy * 3) * 800 + xOff;
      uint16_t* r1 = r0 + 800;
      for (int vx = 0; vx < _vw; vx++) {
        uint16_t c = srow[vx];
        if (c == 0) continue;
        const int px = (flip ? (_vw - 1 - vx) : vx) * 3;
        r0[px] = c; r0[px + 1] = c;
        r1[px] = c; r1[px + 1] = c;
      }
    }
  } else {
    for (int vy = 0; vy < _vh; vy++) {
      const int dy = flip ? (_vh - 1 - vy) : vy;
      const uint16_t* srow = src + vy * _vw;
      uint16_t* baseRow = dst + (dy * 4) * 800;
      for (int vx = 0; vx < _vw; vx++) {
        uint16_t c = srow[vx];
        if (c == 0) continue;
        const int px = (flip ? (_vw - 1 - vx) : vx) * 4;
        for (int r = 0; r < 3; r++) {
          uint16_t* drow = baseRow + r * 800 + px;
          drow[0] = c;
          drow[1] = c;
          drow[2] = c;
        }
      }
    }
  }

  if (_hiResActive && (_pixelScale == 3 || _pixelScale == 4) && _hiRes.getBuffer() != nullptr) {
    const uint16_t* hsrc = (const uint16_t*)_hiRes.getBuffer();
    int x0 = constrain(_hiResX, 0, 400);
    int y0 = constrain(_hiResY, 0, 240);
    int x1 = constrain(_hiResX + _hiResW, x0, 400);
    int y1 = constrain(_hiResY + _hiResH, y0, 240);
    for (int hy = y0; hy < y1; hy++) {
      const int dy = flip ? (239 - hy) : hy;
      const uint16_t* srow = hsrc + hy * 400;
      uint16_t* r0 = dst + (dy * 2) * 800;
      uint16_t* r1 = r0 + 800;
      for (int hx = x0; hx < x1; hx++) {
        uint16_t c = srow[hx];
        const int px = (flip ? (399 - hx) : hx) * 2;
        r0[px] = c; r0[px + 1] = c;
        r1[px] = c; r1[px + 1] = c;
      }
    }
  }

  if (_transitionPending && _wipeOld.getBuffer() != nullptr && _wipeNew.getBuffer() != nullptr &&
      _wipeFrame.getBuffer() != nullptr && _lcd.frameBuffer() != nullptr) {
    _transitionPending = false;
    playAirplaneWipe(flip);
    return;
  }

  _out.pushSprite(0, 0);
}

void ElecrowCrowPanel7Display::setBrightness(uint8_t pct) {
  uint8_t clamped = constrain(pct, 10, 100);
  uint8_t pwm = (uint8_t)map(clamped, 0, 100, 25, 255);
  _lcd.setBrightness(pwm);
}

void ElecrowCrowPanel7Display::setOrientationMode(uint8_t mode) {
  _orientMode = (mode > 2) ? 0 : mode;
  if (_orientMode == 1 && _rotation != 2) {
    _rotation = 2;
    presentFrame();
  } else if ((_orientMode == 2 || (_orientMode == 0 && _imuType == 0)) && _rotation != 0) {
    _rotation = 0;
    presentFrame();
  }
}

bool ElecrowCrowPanel7Display::pollOrientation() {
  if (!_ready || _orientMode != 0 || _imuType == 0) return false;
  unsigned long now = millis();
  if (now - _lastImuPollMs < 180) return false;
  _lastImuPollMs = now;

  float ay = 0.0f;
  if (!readImuAy(ay)) return false;
  _ay = ay;

  uint8_t desired = _rotation;
  if (_ay < -0.40f) desired = 2;
  else if (_ay > 0.40f) desired = 0;

  if (desired != _rotation) {
    if (desired == _pendingRot) {
      _pendingCount++;
    } else {
      _pendingRot = desired;
      _pendingCount = 1;
    }
    if (_pendingCount >= 3) {
      _pendingCount = 0;
      _rotation = desired;
      presentFrame();
      return true;
    }
  } else {
    _pendingCount = 0;
  }
  return false;
}

bool ElecrowCrowPanel7Display::pollTouch(int& x, int& y) {
  int swipeDir = 0;
  return pollTouchEvent(x, y, swipeDir);
}

bool ElecrowCrowPanel7Display::pollTouchEvent(int& x, int& y, int& swipeDir) {
  swipeDir = 0;
  if (!_ready || !_i2cReady) return false;
  unsigned long now = millis();
  if (now - _lastTouchPollMs < 20) return false;
  _lastTouchPollMs = now;

  uint16_t rawX = 0, rawY = 0;
  uint8_t pts = 0;
  bool gotReady = readGt911(rawX, rawY, pts);
  bool down = gotReady && pts > 0;

  if (down) {
    int lx = constrain((int)rawX, 0, 799);
    int ly = constrain((int)rawY, 0, 479);
    if (_rotation == 2) {
      lx = 799 - lx;
      ly = 479 - ly;
    }
    if (!_touchWasDown) {
      _touchStartX = lx;
      _touchStartY = ly;
      _touchWasDown = true;
    }
    _touchLastX = lx;
    _touchLastY = ly;
    _touchLastSeenMs = now;
    return false;
  }

  if (_touchWasDown && (gotReady || (now - _touchLastSeenMs > 90))) {
    _touchWasDown = false;
    if (now - _lastTapMs < 260) return false;
    _lastTapMs = now;

    int dx = _touchLastX - _touchStartX;
    int dy = _touchLastY - _touchStartY;
    if (abs(dx) >= 60 && abs(dx) > abs(dy)) {
      swipeDir = (dx < 0) ? -1 : 1;
      _lastTapStr = "swipe(" + String(dx) + ")";
      Serial.printf("[touch] swipe %s dx=%d (%d,%d)->(%d,%d)\n",
                    swipeDir < 0 ? "left" : "right", dx,
                    _touchStartX, _touchStartY, _touchLastX, _touchLastY);
    } else {
      swipeDir = 0;
      _lastTapStr = "(" + String(_touchLastX) + "," + String(_touchLastY) + ")";
      Serial.printf("[touch] tap #%lu at (%d,%d)\n",
                    (unsigned long)(_touchTapCount + 1), _touchLastX, _touchLastY);
    }
    x = _touchLastX;
    y = _touchLastY;
    _touchTapCount++;
    return true;
  }
  return false;
}

String ElecrowCrowPanel7Display::touchDiagnostics() const {
  String modeStr = (_pixelScale == 5) ? String("desk") : (String(_pixelScale) + "x");
  return _touchDiag + " rot=" + String(_rotation) + " res=" + String(_vw) + "x" + String(_vh) + "(" + modeStr + ")" +
         " taps=" + String(_touchTapCount) + " last=" + _lastTapStr;
}

uint16_t ElecrowCrowPanel7Display::flightRulesColor(const String& flt) {
  if (flt == "VFR")  return 0x1709;
  if (flt == "MVFR") return 0x2C1F;
  if (flt == "IFR")  return 0xF9C7;
  if (flt == "LIFR") return 0xD9DF;
  return 0x63AD;
}

uint16_t ElecrowCrowPanel7Display::alertColor565(uint8_t colorId) {
  switch (colorId) {
    case 1:  return C_ORANGE;
    case 2:  return C_YELLOW;
    case 3:  return 0xD9DF;
    case 4:  return 0x26BF;
    default: return 0xF9C7;
  }
}

uint16_t ElecrowCrowPanel7Display::alertTextOnBg(uint8_t colorId) {
  switch (colorId) {
    case 1:
    case 2:
    case 4:
      return C_BLACK;
    default:
      return C_WHITE;
  }
}

void ElecrowCrowPanel7Display::drawTopBar(const StationSnapshot& s, const DisplayMeta& meta) {
  clearHiResOverlay();
  _fb.fillSprite(C_BG);

  const lgfx::IFont* clockF = fontClock();
  const lgfx::IFont* smallF = fontSmall();

  // 1. Airport ID & 4. Flight Rules badges (centered on exact uppercase ink box)
  drawCenteredBadge(sx(2), sy(2), sw(51), sh(18), s.id, C_YELLOW, C_BLACK, true);
  uint16_t fltBg = flightRulesColor(s.flt);
  drawCenteredBadge(sx(147), sy(2), sw(51), sh(18), s.flt, fltBg, C_BLACK, true);

  // 2 & 3. Center clock columns aligned to badge ink span
  const int colW = sx(123) - sx(77) - sx(2);
  String localLbl = s.tzAbbr.length() ? ("LOCAL (" + s.tzAbbr + ")") : String("LOCAL");
  String metarLbl = (meta.metarAgeMin >= 0)
    ? (String(meta.metarAgeMin) + "M AGO")
    : String("METAR");
  _fb.setFont(smallF);
  if ((int)_fb.textWidth(localLbl) > colW && s.tzAbbr.length()) {
    String alt = "LOC (" + s.tzAbbr + ")";
    localLbl = ((int)_fb.textWidth(alt) <= colW) ? alt : s.tzAbbr;
  }
  if (meta.metarAgeMin >= 0 && (int)_fb.textWidth(metarLbl) > colW) {
    metarLbl = String(meta.metarAgeMin) + "M";
  }

  uint8_t ls = layoutScale();
  if (ls == 4) {
    _fb.setTextDatum(lgfx::top_center);
    _fb.setFont(clockF);
    _fb.setTextColor(C_YELLOW, C_BG);
    _fb.drawString(meta.localHHMM, sx(77), 3);
    _fb.setTextColor(meta.metarStale ? C_ORANGE : C_WHITE, C_BG);
    _fb.drawString(meta.metarHHMM, sx(123), 3);

    _fb.setFont(smallF);
    _fb.setTextColor(C_MUTED, C_BG);
    _fb.drawString(localLbl, sx(77), 13);
    _fb.setTextColor(meta.metarStale ? C_ORANGE : C_MUTED, C_BG);
    _fb.drawString(metarLbl, sx(123), 13);
  } else {
    int clkBaseY = (ls == 1) ? 43 : (ls == 2 ? 19 : 13);
    int lblBaseY = (ls == 1) ? 70 : (ls == 2 ? 33 : 23);
    _fb.setTextDatum(lgfx::baseline_center);

    _fb.setFont(clockF);
    _fb.setTextColor(C_YELLOW, C_BG);
    _fb.drawString(meta.localHHMM, sx(77), clkBaseY);
    _fb.setTextColor(meta.metarStale ? C_ORANGE : C_WHITE, C_BG);
    _fb.drawString(meta.metarHHMM, sx(123), clkBaseY);

    _fb.setFont(smallF);
    _fb.setTextColor(C_MUTED, C_BG);
    _fb.drawString(localLbl, sx(77), lblBaseY);
    _fb.setTextColor(meta.metarStale ? C_ORANGE : C_MUTED, C_BG);
    _fb.drawString(metarLbl, sx(123), lblBaseY);
  }

  int divH = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
  _fb.fillRect(0, sy(21), _vw, divH, C_BORDER);
}

void ElecrowCrowPanel7Display::drawFooter(const DisplayMeta& meta) {
  uint8_t ls = layoutScale();
  int divY = sy(111);
  int divH = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
  _fb.fillRect(0, divY, _vw, divH, C_BORDER);

  int footerTop = divY + divH;
  int footerH = _vh - footerTop;
  int dotSz = (ls == 1) ? 12 : (ls == 2 ? 6 : (ls == 3 ? 4 : 3));
  int dotY = footerTop + (footerH - dotSz) / 2;

  int dotIdx = 0;
  for (int p = 1; p <= 5; p++) {
    bool enabled = (meta.pageMask & (1 << (p - 1))) != 0;
    if (!enabled && meta.page != p) continue;
    int dotX = sx(3) + dotIdx * sw(6);
    _fb.fillRect(dotX, dotY, dotSz, dotSz, meta.page == p ? C_BLUE : C_BORDER);
    dotIdx++;
  }

  _fb.setFont(fontSmall());
  bool hasRot = (meta.rotTotal >= 2 && meta.rotIndex > 0);
  String hostLabel = meta.hostLocal.length() ? meta.hostLocal : String("mini-metar.local");
  String rotStr = hasRot ? ("Airport: " + String(meta.rotIndex) + "/" + String(meta.rotTotal)) : String("");
  int rotW = hasRot ? (int)_fb.textWidth(rotStr) : 0;

  if (ls == 4) {
    int ty = footerTop + (footerH - 5) / 2;
    _fb.setTextDatum(lgfx::top_right);
    if (hasRot) {
      _fb.setTextColor(C_WHITE, C_BG);
      _fb.drawString(rotStr, sx(198), ty);
      _fb.setTextColor(C_MUTED, C_BG);
      _fb.drawString(hostLabel + " | ", sx(198) - rotW, ty);
    } else {
      _fb.setTextColor(C_MUTED, C_BG);
      _fb.drawString(hostLabel, sx(198), ty);
    }
  } else {
    int smallCapH = (ls == 1) ? 18 : (ls == 2 ? 9 : 7);
    int smallCapTop = (ls == 1) ? -17 : (ls == 2 ? -8 : -6);
    int baseY = footerTop + (footerH - smallCapH) / 2 - smallCapTop;
    _fb.setTextDatum(lgfx::baseline_right);
    if (hasRot) {
      _fb.setTextColor(C_WHITE, C_BG);
      _fb.drawString(rotStr, sx(198), baseY);
      _fb.setTextColor(C_MUTED, C_BG);
      _fb.drawString(hostLabel + " | ", sx(198) - rotW, baseY);
    } else {
      _fb.setTextColor(C_MUTED, C_BG);
      _fb.drawString(hostLabel, sx(198), baseY);
    }
  }
}

void ElecrowCrowPanel7Display::clearMarquees() {
  _marqueeCount = 0;
  _marqueePage = 0;
  _marqueeAirport = "";
}

void ElecrowCrowPanel7Display::beginPageMarquees(uint8_t page, const String& airportId) {
  _marqueeCount = 0;
  unsigned long now = millis();
  if (page != _marqueePage || airportId != _marqueeAirport || _pixelScale != _marqueeScale) {
    _marqueePage = page;
    _marqueeAirport = airportId;
    _marqueeScale = _pixelScale;
    _marqueeStartMs = now;
    _lastMarqueeTickMs = now;
  }
}

int ElecrowCrowPanel7Display::measureDegWidth(const String& text, const lgfx::IFont* font) {
  _fb.setFont(font);
  uint8_t ls = layoutScale();
  int curX = 0;
  const size_t n = text.length();
  size_t i = 0;
  while (i < n) {
    if (i + 1 < n && (uint8_t)text[i] == 0xC2 && (uint8_t)text[i + 1] == 0xB0) {
      curX += (ls >= 3) ? 4 : (ls == 2 ? 7 : 11);
      i += 2;
      continue;
    }
    String seg;
    while (i < n) {
      if (i + 1 < n && (uint8_t)text[i] == 0xC2 && (uint8_t)text[i + 1] == 0xB0) break;
      seg += text[i];
      i++;
    }
    if (seg.length() > 0) curX += _fb.textWidth(seg);
  }
  return curX;
}

void ElecrowCrowPanel7Display::drawDegUnclipped(int x, int y, const String& text, const lgfx::IFont* font, uint16_t color, uint16_t bgColor) {
  _fb.setFont(font);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(color, bgColor);

  uint8_t ls = layoutScale();
  int curX = x;
  const size_t n = text.length();
  size_t i = 0;
  while (i < n) {
    if (i + 1 < n && (uint8_t)text[i] == 0xC2 && (uint8_t)text[i + 1] == 0xB0) {
      if (ls == 4) {
        _fb.drawPixel(curX + 1, y,     color);
        _fb.drawPixel(curX,     y + 1, color);
        _fb.drawPixel(curX + 2, y + 1, color);
        _fb.drawPixel(curX + 1, y + 2, color);
        curX += 4;
      } else if (ls == 3) {
        _fb.drawPixel(curX + 1, y + 1, color);
        _fb.drawPixel(curX,     y + 2, color);
        _fb.drawPixel(curX + 2, y + 2, color);
        _fb.drawPixel(curX + 1, y + 3, color);
        curX += 4;
      } else if (ls == 2) {
        _fb.drawCircle(curX + 3, y + 3, 2, color);
        curX += 7;
      } else {
        _fb.drawCircle(curX + 5, y + 4, 3, color);
        _fb.drawCircle(curX + 5, y + 4, 2, color);
        curX += 11;
      }
      i += 2;
      continue;
    }

    String seg;
    while (i < n) {
      if (i + 1 < n && (uint8_t)text[i] == 0xC2 && (uint8_t)text[i + 1] == 0xB0) break;
      seg += text[i];
      i++;
    }
    if (seg.length() > 0) {
      _fb.drawString(seg, curX, y);
      curX += _fb.textWidth(seg);
    }
  }
}

int ElecrowCrowPanel7Display::computeMarqueeOffset(const MarqueeSlot& m, unsigned long now) const {
  static constexpr unsigned long MARQUEE_PAUSE_MS = 1200UL;
  int baseW = m.hiRes ? 400 : _vw;
  int speedPxPerSec = max(12, (baseW * 8) / 100);
  int loopDist = m.textW + m.gapPx;
  if (loopDist <= 0) return 0;
  unsigned long scrollDurMs = max(1000UL, ((unsigned long)loopDist * 1000UL) / (unsigned long)speedPxPerSec);
  unsigned long phaseMs = (now - _marqueeStartMs) % (MARQUEE_PAUSE_MS + scrollDurMs);
  if (phaseMs < MARQUEE_PAUSE_MS) return 0;
  int off = (int)(((phaseMs - MARQUEE_PAUSE_MS) * (unsigned long)speedPxPerSec) / 1000UL);
  return (off >= loopDist) ? (loopDist - 1) : off;
}

void ElecrowCrowPanel7Display::drawMarqueeSlot(const MarqueeSlot& m, int offset) {
  if (m.w <= 0 || m.h <= 0) return;
  LGFX_Sprite& spr = (m.hiRes && _hiRes.getBuffer() != nullptr) ? _hiRes : _fb;
  spr.setClipRect(m.x, m.y, m.w, m.h);
  spr.fillRect(m.x, m.y, m.w, m.h, m.bgColor);

  int drawX1 = m.x - offset;
  if (m.hasDeg && !m.hiRes) {
    drawDegUnclipped(drawX1, m.y, m.text, m.font, m.fgColor, m.bgColor);
  } else {
    spr.setFont(m.font);
    spr.setTextDatum(lgfx::top_left);
    spr.setTextColor(m.fgColor, m.bgColor);
    spr.drawString(m.text, drawX1, m.y);
  }

  int drawX2 = drawX1 + m.textW + m.gapPx;
  if (drawX2 < m.x + m.w) {
    if (m.hasDeg && !m.hiRes) {
      drawDegUnclipped(drawX2, m.y, m.text, m.font, m.fgColor, m.bgColor);
    } else {
      spr.setFont(m.font);
      spr.setTextDatum(lgfx::top_left);
      spr.setTextColor(m.fgColor, m.bgColor);
      spr.drawString(m.text, drawX2, m.y);
    }
  }

  spr.clearClipRect();
}

void ElecrowCrowPanel7Display::registerMarquee(int x, int y, int w, int h, const String& text, const lgfx::IFont* font,
                                               uint16_t fgColor, uint16_t bgColor, int textW, bool hasDeg, bool hiRes) {
  if (w <= 0 || h <= 0) return;
  MarqueeSlot slot;
  slot.x = x;
  slot.y = y;
  slot.w = w;
  slot.h = h;
  slot.text = text;
  slot.font = font;
  slot.fgColor = fgColor;
  slot.bgColor = bgColor;
  slot.textW = textW;
  slot.gapPx = hiRes ? 48 : max(12, sw(24));
  slot.hasDeg = hasDeg;
  slot.hiRes = hiRes;
  int off = computeMarqueeOffset(slot, millis());
  slot.lastOffset = off;
  drawMarqueeSlot(slot, off);
  if (_marqueeCount < MAX_MARQUEES) {
    _marquees[_marqueeCount++] = slot;
  }
}

void ElecrowCrowPanel7Display::drawRightOrScroll(int rightX, int y, int maxW, int maxH, const String& text,
                                                 const lgfx::IFont* font, uint16_t fgColor, uint16_t bgColor) {
  _fb.setFont(font);
  int tw = _fb.textWidth(text);
  if (tw <= maxW) {
    _fb.setTextDatum(lgfx::top_right);
    _fb.setTextColor(fgColor, bgColor);
    _fb.drawString(text, rightX, y);
  } else {
    int clipH = min((int)_fb.fontHeight(font), max(maxH, 1));
    registerMarquee(rightX - maxW, y, maxW, clipH, text, font, fgColor, bgColor, tw, false);
  }
}

void ElecrowCrowPanel7Display::tick() {
  if (!_ready || _marqueeCount == 0) return;
  unsigned long now = millis();
  if (now - _lastMarqueeTickMs < 125UL) return;
  _lastMarqueeTickMs = now;

  bool anyChanged = false;
  for (int i = 0; i < _marqueeCount; i++) {
    int off = computeMarqueeOffset(_marquees[i], now);
    if (off != _marquees[i].lastOffset) {
      _marquees[i].lastOffset = off;
      drawMarqueeSlot(_marquees[i], off);
      anyChanged = true;
    }
  }
  if (anyChanged) {
    presentFrame();
  }
}

void ElecrowCrowPanel7Display::drawWrappedLineTo(LGFX_Sprite& target, bool hiRes, int x, int y, int maxW, int lineH, const String& text, const lgfx::IFont* font, uint16_t color, int maxLines, uint16_t bgColor) {
  target.setFont(font);
  target.setTextDatum(lgfx::top_left);
  target.setTextColor(color, bgColor);

  String rem = text;
  rem.trim();
  for (int line = 0; line < maxLines && rem.length() > 0; line++) {
    int tw = target.textWidth(rem);
    if (tw <= maxW) {
      target.drawString(rem, x, y + line * lineH);
      break;
    }
    if (line == maxLines - 1) {
      int clipH = min((int)target.fontHeight(font), max(lineH, 1));
      registerMarquee(x, y + line * lineH, maxW, clipH, rem, font, color, bgColor, tw, false, hiRes);
      break;
    }

    int split = rem.length();
    while (split > 1 && target.textWidth(rem.substring(0, split)) > maxW) {
      split--;
    }
    int spaceIdx = rem.lastIndexOf(' ', split);
    if (spaceIdx > 2) split = spaceIdx;
    target.drawString(rem.substring(0, split), x, y + line * lineH);
    rem = rem.substring(split);
    rem.trim();
  }
}

void ElecrowCrowPanel7Display::drawWrappedLine(int x, int y, int maxW, int lineH, const String& text, const lgfx::IFont* font, uint16_t color, int maxLines, uint16_t bgColor) {
  drawWrappedLineTo(_fb, false, x, y, maxW, lineH, text, font, color, maxLines, bgColor);
}

void ElecrowCrowPanel7Display::drawStringWithDeg(int x, int y, const String& text, const lgfx::IFont* font, uint16_t color, int maxW, uint16_t bgColor) {
  int totalW = measureDegWidth(text, font);
  if (totalW <= maxW) {
    drawDegUnclipped(x, y, text, font, color, bgColor);
  } else {
    _fb.setFont(font);
    int clipH = max(sh(8), (int)_fb.fontHeight(font));
    registerMarquee(x, y, maxW, clipH, text, font, color, bgColor, totalW, true);
  }
}

void ElecrowCrowPanel7Display::renderSwitching(const String& nextAirportId, int rotIndex, int rotTotal) {
  if (!_ready) return;
  clearMarquees();
  clearHiResOverlay();
  _transitionPending = false;

  const lgfx::IFont* bodyF = fontBody();
  const lgfx::IFont* smallF = fontSmall();

  drawCenteredBadge(sx(2), sy(2), sw(51), sh(18), nextAirportId, C_YELLOW, C_BLACK, true);

  int bx = sx(30), by = sy(42), bw = sw(140), bh = sh(36);
  _fb.fillRect(bx, by, bw, bh, C_BG);
  uint8_t ls = layoutScale();
  int border = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
  for (int t = 0; t < border; t++) {
    _fb.drawRect(bx + t, by + t, bw - 2 * t, bh - 2 * t, C_BLUE);
  }

  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::middle_center);
  _fb.setTextColor(C_YELLOW, C_BG);
  _fb.drawString("LOADING " + nextAirportId + "...", sx(100), sy(54));

  _fb.setFont(smallF);
  _fb.setTextColor(C_WHITE, C_BG);
  String sub = (rotTotal >= 2 && rotIndex > 0)
    ? ("Airport " + String(rotIndex) + "/" + String(rotTotal) + " | Weather...")
    : String("Fetching weather...");
  _fb.drawString(sub, sx(100), sy(68));

  presentFrame();
}

void ElecrowCrowPanel7Display::renderStatus(const String& title, const String& detail) {
  if (!_ready) return;
  clearMarquees();
  clearHiResOverlay();
  _transitionPending = false;
  _fb.fillSprite(C_BG);

  const lgfx::IFont* bodyF = fontBody();
  const lgfx::IFont* smallF = fontSmall();

  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_YELLOW, C_BG);
  _fb.drawString("MINI-METAR", sx(6), sy(6));
  _fb.drawFastHLine(0, sy(18), _vw, C_BORDER);

  drawWrappedLine(sx(6), sy(25), sw(188), sh(11), title, bodyF, C_WHITE, 2, C_BG);

  int y = sy(50);
  String rem = detail;
  while (rem.length() > 0 && y < sy(110)) {
    int nl = rem.indexOf('|');
    String line = (nl >= 0) ? rem.substring(0, nl) : rem;
    drawWrappedLine(sx(6), y, sw(188), sh(9), line, smallF, C_BLUE, 2, C_BG);
    y += sh(16);
    if (nl < 0) break;
    rem = rem.substring(nl + 1);
  }

  presentFrame();
}

void ElecrowCrowPanel7Display::renderPage1(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  drawTopBar(s, meta);
  beginPageMarquees(meta.page, s.id);

  const lgfx::IFont* bodyF = fontBody();
  const lgfx::IFont* smallF = fontSmall();
  const int bodyLineH = max(sh(9), (int)_fb.fontHeight(bodyF) + sh(1));
  const int smallLineH = max(sh(6), (int)_fb.fontHeight(smallF));

  // Airport Name (no background box, identical across Page 1 & Page 2)
  String aptName = s.name;
  if (s.state.length()) aptName += ", " + s.state;
  drawWrappedLine(sx(2), sy(23), sw(196), bodyLineH, aptName, bodyF, C_YELLOW, 1, C_BG);

  // Wind row (no background box unless active alert is highlighted)
  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_BLUE, C_BG);
  _fb.drawString("Wind:", sx(2), sy(36));
  int windX = sx(2) + _fb.textWidth("Wind:") + sx(3);

  if (s.wxShort.length()) {
    int wxY = sy(36) + max(0, (bodyLineH - smallLineH) / 2);
    drawRightOrScroll(sx(198), wxY, sw(54), max(smallLineH, bodyLineH), s.wxShort, smallF, C_ORANGE, C_BG);
  }

  int windMaxW = s.wxShort.length() ? (sx(140) - windX) : (sx(198) - windX);
  if (meta.alertWind && meta.alertBlinkOn) {
    uint16_t aBg = alertColor565(meta.alertColorId);
    uint16_t aFg = alertTextOnBg(meta.alertColorId);
    _fb.setFont(bodyF);
    int w = min(windMaxW + sx(2), (int)_fb.textWidth(s.windShort) + sx(4));
    _fb.fillRect(windX - sx(2), sy(35), w, max(sh(10), bodyLineH + sh(2)), aBg);
    drawWrappedLine(windX, sy(36), w - sw(3), bodyLineH, s.windShort, bodyF, aFg, 1, aBg);
  } else {
    drawWrappedLine(windX, sy(36), windMaxW, bodyLineH, s.windShort, bodyF, C_WHITE, 1, C_BG);
  }

  // Clouds row (no background box unless active alert is highlighted)
  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_GREEN, C_BG);
  _fb.drawString("Clouds:", sx(2), sy(50));
  int cldX = sx(2) + _fb.textWidth("Clouds:") + sx(3);
  int cldMaxW = sx(198) - cldX;

  _fb.setFont(bodyF);
  bool useSmallClouds = (_fb.textWidth(s.clouds) > cldMaxW * 2 - sw(8));
  const lgfx::IFont* cldFont = useSmallClouds ? smallF : bodyF;
  int cldLineH = useSmallClouds ? max(sh(8), smallLineH + sh(1)) : max(sh(10), bodyLineH + sh(1));
  if (meta.alertClouds && meta.alertBlinkOn) {
    uint16_t aBg = alertColor565(meta.alertColorId);
    uint16_t aFg = alertTextOnBg(meta.alertColorId);
    _fb.fillRect(cldX - sx(2), sy(49), cldMaxW + sx(2), max(sh(21), cldLineH * 2 + sh(2)), aBg);
    drawWrappedLine(cldX, sy(50), cldMaxW - sw(2), cldLineH, s.clouds, cldFont, aFg, 2, aBg);
  } else {
    drawWrappedLine(cldX, sy(50), cldMaxW, cldLineH, s.clouds, cldFont, C_WHITE, 2, C_BG);
  }

  // Boxless 3-column metrics row 1 & row 2
  auto drawMetric = [&](int x, int y, const char* lbl, uint16_t lblC, const String& val, bool alertOn = false) {
    _fb.setFont(smallF);
    _fb.setTextDatum(lgfx::top_left);
    int lw = _fb.textWidth(lbl);
    int lblY = y + max(0, (bodyLineH - smallLineH) / 2);
    int metricLineH = max(bodyLineH, (int)_fb.fontHeight(bodyF));
    if (alertOn) {
      uint16_t aBg = alertColor565(meta.alertColorId);
      uint16_t aFg = alertTextOnBg(meta.alertColorId);
      _fb.setFont(bodyF);
      int vw = _fb.textWidth(val);
      _fb.fillRect(x, y - sh(1), min(sw(64), lw + vw + sx(4)), max(sh(10), bodyLineH + sh(2)), aBg);
      _fb.setFont(smallF);
      _fb.setTextColor(aFg, aBg);
      _fb.drawString(lbl, x + sx(1), lblY);
      drawWrappedLine(x + lw + sx(2), y, max(sw(20), sw(61) - lw), metricLineH, val, bodyF, aFg, 1, aBg);
    } else {
      _fb.setTextColor(lblC, C_BG);
      _fb.drawString(lbl, x, lblY);
      drawWrappedLine(x + lw + sx(1), y, max(sw(20), sw(63) - lw), metricLineH, val, bodyF, C_WHITE, 1, C_BG);
    }
  };

  drawMetric(sx(2),   sy(77), "Vis:",  C_BLUE,   s.visShort);
  drawMetric(sx(68),  sy(77), "Alt:",  C_BLUE,   s.altShort);
  drawMetric(sx(134), sy(77), "Temp:", C_BLUE,   meta.useFahrenheit ? s.tempF : s.tempC);

  drawMetric(sx(2),   sy(94), "Elev:", C_ORANGE, s.elevShort);
  drawMetric(sx(68),  sy(94), "DA:",   C_ORANGE, s.daShort, meta.alertDa && meta.alertBlinkOn);
  drawMetric(sx(134), sy(94), "DewP:", C_BLUE,   meta.useFahrenheit ? s.dewpF : s.dewpC);

  drawFooter(meta);
  presentFrame();
}

static String normalizeRwyToken(String tok) {
  tok.trim();
  tok.toUpperCase();
  if (tok.length() >= 2 && tok[0] == '0' && isDigit((unsigned char)tok[1])) {
    tok.remove(0, 1);
  }
  return tok;
}

static bool runwayMatchesFavEnd(const String& rwyId, const String& favEnd) {
  String normFav = normalizeRwyToken(favEnd);
  if (!normFav.length()) return false;
  int start = 0;
  while (start <= (int)rwyId.length()) {
    int slash = rwyId.indexOf('/', start);
    String part = (slash < 0) ? rwyId.substring(start) : rwyId.substring(start, slash);
    if (normalizeRwyToken(part) == normFav) return true;
    if (slash < 0) break;
    start = slash + 1;
  }
  return false;
}

void ElecrowCrowPanel7Display::renderPage2(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  drawTopBar(s, meta);
  beginPageMarquees(meta.page, s.id);

  const lgfx::IFont* bodyF = fontBody();
  const lgfx::IFont* smallF = fontSmall();
  const int bodyLineH = max(sh(9), (int)_fb.fontHeight(bodyF) + sh(1));

  _fb.setFont(bodyF);
  int colValX = sx(2) + max((int)_fb.textWidth("Rwy:"), (int)_fb.textWidth("Elv:")) + sx(3);

  // Row 1 (full width): Airport Name (matches Page 1 exactly)
  String aptName = s.name;
  if (s.state.length()) aptName += ", " + s.state;
  drawWrappedLine(sx(2), sy(23), sw(196), bodyLineH, aptName, bodyF, C_YELLOW, 1, C_BG);

  // Compass geometry computed first so leftMaxW never overlaps 'W'
  const int cx = sx(173);
  const int cy = sy(56);
  const int r = sh(15);
  _fb.setFont(bodyF);
  int wLabelW = _fb.textWidth("W");
  int leftMaxW = (cx - r - sw(3) - wLabelW - sx(3)) - colValX;

  uint8_t ls = layoutScale();
  bool denseRwys = (s.runwayCount >= 4);
  bool veryDenseRwys = (s.runwayCount >= 5);

  if (denseRwys && (_pixelScale == 3 || _pixelScale == 4) && _hiRes.getBuffer() != nullptr) {
    // Render dense Fav/Rwy region at crisp 2x (400x240) resolution even while screen uses 3x/4x reduction.
    int leftEdgeV = sx(2);
    int rightEdgeV = cx - r - sw(3) - wLabelW - sx(3);
    int hx0 = max(0, (leftEdgeV * 400) / _vw);
    int hx1 = min(400, (rightEdgeV * 400) / _vw - 2);
    int hy0 = 34 * 2;
    int hy1 = 81 * 2;
    int hColValX = (colValX * 400) / _vw;
    int hMaxW = max(20, hx1 - hColValX);

    _hiResX = hx0;
    _hiResY = hy0;
    _hiResW = max(0, hx1 - hx0);
    _hiResH = max(0, hy1 - hy0);
    _hiRes.fillRect(_hiResX, _hiResY, _hiResW, _hiResH, C_BG);
    _hiResActive = (_hiResW > 0 && _hiResH > 0);

    const lgfx::IFont* hFavF = &fonts::DejaVu12;
    int hFavFontH = (int)_hiRes.fontHeight(hFavF);
    int hFavLineH = hFavFontH + 1;
    int favMaxLines = veryDenseRwys ? 1 : 2;

    _hiRes.setFont(hFavF);
    _hiRes.setTextDatum(lgfx::top_left);
    _hiRes.setTextColor(C_GREEN, C_BG);
    _hiRes.drawString("Fav:", hx0, hy0);

    String favStr = s.fav.length() ? s.fav : "N/A";
    _hiRes.setFont(hFavF);
    if ((int)_hiRes.textWidth(favStr) > hMaxW * favMaxLines - 16) {
      favStr.replace("Runway ", "Rwy ");
      favStr.replace(" headwind", " hw");
      favStr.replace(" crosswind", " xw");
      favStr.replace(" tailwind", " tw");
      favStr.replace(" kt", "kt");
    }
    int favLinesUsed = (favMaxLines == 1 || (int)_hiRes.textWidth(favStr) <= hMaxW) ? 1 : 2;
    drawWrappedLineTo(_hiRes, true, hColValX, hy0, hMaxW, hFavLineH, favStr, hFavF, C_WHITE, favMaxLines, C_BG);

    int hRwyStartY = hy0 + favLinesUsed * hFavLineH + 3;
    size_t maxRwyShow = min((size_t)6, s.runwayCount);
    int availH = max(12, hy1 - hRwyStartY);

    const lgfx::IFont* hRwyF = &fonts::DejaVu12;
    if ((int)_hiRes.fontHeight(hRwyF) > (availH / (int)maxRwyShow)) {
      hRwyF = &fonts::DejaVu9;
    }
    int hRwyFontH = (int)_hiRes.fontHeight(hRwyF);
    int hRwyStepY = min(hRwyFontH + 2, availH / (int)maxRwyShow);
    int hRwyLineH = max(hRwyStepY, hRwyFontH);

    _hiRes.setFont(hRwyF);
    _hiRes.setTextDatum(lgfx::top_left);
    _hiRes.setTextColor(C_GREEN, C_BG);
    _hiRes.drawString("Rwy:", hx0, hRwyStartY);

    for (size_t i = 0; i < maxRwyShow; i++) {
      bool isFav = runwayMatchesFavEnd(s.runways[i].id, s.favRwyEnd);
      String rwyTag = isFav ? (s.runways[i].id + "*") : s.runways[i].id;
      String line = rwyTag + " " + s.runways[i].dim + " " + s.runways[i].sfc;
      _hiRes.setFont(hRwyF);
      if ((int)_hiRes.textWidth(line) > hMaxW) {
        line.replace("Asphalt", "Asph");
        line.replace("Concrete", "Conc");
        line.replace("Gravel", "Grvl");
        line.replace("Grass", "Grs");
        line.replace("Water", "Wtr");
      }
      drawWrappedLineTo(_hiRes, true, hColValX, hRwyStartY + (int)i * hRwyStepY, hMaxW, hRwyLineH, line, hRwyF, isFav ? C_GREEN : C_WHITE, 1, C_BG);
    }
  } else {
    const lgfx::IFont* favF = denseRwys ? smallF : bodyF;
    const lgfx::IFont* rwyF = denseRwys ? smallF : bodyF;
    if (veryDenseRwys && ls == 3) {
      rwyF = &fonts::Font0;
    }

    // Fav (left column, scales down / scrolls on dense airports so all runways fit)
    _fb.setFont(favF);
    _fb.setTextDatum(lgfx::top_left);
    _fb.setTextColor(C_GREEN, C_BG);
    _fb.drawString("Fav:", sx(2), sy(34));
    String favStr = s.fav.length() ? s.fav : "N/A";
    _fb.setFont(favF);
    int favMaxLines = veryDenseRwys ? 1 : 2;
    if (_fb.textWidth(favStr) > leftMaxW * favMaxLines - sw(12)) {
      favStr.replace("Runway ", "Rwy ");
      favStr.replace(" headwind", " hw");
      favStr.replace(" crosswind", " xw");
      favStr.replace(" tailwind", " tw");
      favStr.replace(" kt", "kt");
    }
    int favLineH = denseRwys ? max(sh(7), (int)_fb.fontHeight(favF) + max(1, sh(1) / 2)) : sh(9);
    drawWrappedLine(colValX, sy(34), leftMaxW, favLineH, favStr, favF, C_WHITE, favMaxLines, C_BG);

    // Rwy (left column, scales to fit up to 6 runways cleanly above Elv: at sy(82))
    int rwyStartY = veryDenseRwys ? sy(42) : (denseRwys ? sy(50) : sy(54));
    _fb.setFont(rwyF);
    _fb.setTextDatum(lgfx::top_left);
    _fb.setTextColor(C_GREEN, C_BG);
    _fb.drawString("Rwy:", sx(2), rwyStartY);
    if (s.runwayCount == 0) {
      _fb.setFont(bodyF);
      _fb.setTextColor(C_MUTED, C_BG);
      _fb.drawString("No runway records", colValX, rwyStartY);
    } else {
      size_t maxRwyShow = min((size_t)6, s.runwayCount);
      int availRwyH = max(sh(12), sy(81) - rwyStartY);
      int prefLineH = denseRwys
        ? max((int)_fb.fontHeight(rwyF) + (veryDenseRwys ? 0 : 1), availRwyH / (int)maxRwyShow)
        : sh(9);
      int rwyStepY = min(prefLineH, availRwyH / (int)maxRwyShow);
      int rwyLineH = max(rwyStepY, (int)_fb.fontHeight(rwyF));
      for (size_t i = 0; i < maxRwyShow; i++) {
        bool isFav = runwayMatchesFavEnd(s.runways[i].id, s.favRwyEnd);
        String rwyTag = isFav ? (s.runways[i].id + "*") : s.runways[i].id;
        String line = rwyTag + " " + s.runways[i].dim + " " + s.runways[i].sfc;
        _fb.setFont(rwyF);
        if (_fb.textWidth(line) > leftMaxW) {
          line.replace("Asphalt", "Asph");
          line.replace("Concrete", "Conc");
          line.replace("Gravel", "Grvl");
          line.replace("Grass", "Grs");
          line.replace("Water", "Wtr");
        }
        drawWrappedLine(colValX, rwyStartY + (int)i * rwyStepY, leftMaxW, rwyLineH, line, rwyF, isFav ? C_GREEN : C_WHITE, 1, C_BG);
      }
    }
  }

  // Elv and Var (row y=82)
  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_ORANGE, C_BG);
  _fb.drawString("Elv:", sx(2), sy(82));
  _fb.setTextColor(C_WHITE, C_BG);
  _fb.drawString(s.elevShort, colValX, sy(82));

  int varX = max(sx(64), colValX + (int)_fb.textWidth(s.elevShort) + sx(4));
  _fb.setTextColor(C_ORANGE, C_BG);
  _fb.drawString("Var:", varX, sy(82));
  int varValX = varX + _fb.textWidth("Var:") + sx(3);
  _fb.setTextColor(C_WHITE, C_BG);
  _fb.drawString(s.mag, varValX, sy(82));
  int varEndX = varValX + _fb.textWidth(s.mag);

  // Right Runway & Wind Compass
  int ringThick = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
  for (int t = 0; t < ringThick; t++) {
    if (r - t >= 1) _fb.drawCircle(cx, cy, r - t, C_BORDER);
  }
  _fb.setFont(bodyF);
  _fb.setTextColor(C_MUTED, C_BG);
  _fb.setTextDatum(lgfx::bottom_center);
  _fb.drawString("N", cx, cy - r - sh(1));
  _fb.setTextDatum(lgfx::top_center);
  _fb.drawString("S", cx, cy + r + sh(2));
  _fb.setTextDatum(lgfx::middle_right);
  _fb.drawString("W", cx - r - sw(2), cy);
  _fb.setTextDatum(lgfx::middle_left);
  _fb.drawString("E", cx + r + sw(2), cy);

  for (int pass = 0; pass < 2; pass++) {
    for (size_t i = 0; i < s.runwayCount && i < 6; i++) {
      String rid = s.runways[i].id;
      if (rid.startsWith("H")) continue;
      int rNum = rid.toInt();
      if (rNum < 1 || rNum > 36) continue;
      bool isFav = runwayMatchesFavEnd(rid, s.favRwyEnd);
      if ((pass == 0 && isFav) || (pass == 1 && !isFav)) continue;

      int modNum = rNum % 18;
      int sameCount = 0;
      int sameIdx = 0;
      for (size_t j = 0; j < s.runwayCount && j < 6; j++) {
        String orid = s.runways[j].id;
        if (orid.startsWith("H")) continue;
        int oNum = orid.toInt();
        if (oNum >= 1 && oNum <= 36 && (oNum % 18) == modNum) {
          if (j < i) sameIdx++;
          sameCount++;
        }
      }

      float hdgRad = (rNum * 10.0f) * 3.14159265f / 180.0f;
      float dx = sinf(hdgRad);
      float dy = -cosf(hdgRad);
      int len = sh(11);
      uint16_t rc = isFav ? C_GREEN : 0x5AEB;
      int thick = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
      int px = (int)roundf(-dy);
      int py = (int)roundf(dx);
      int sepStep = (ls == 1) ? 8 : (ls == 2 ? 4 : (ls == 3 ? 3 : 2));
      int shift = (sameCount > 1) ? (int)roundf((sameIdx - (sameCount - 1) * 0.5f) * sepStep) : 0;
      int ox = px * shift;
      int oy = py * shift;
      for (int t = -thick + 1; t <= thick; t++) {
        _fb.drawLine(cx + ox + px * t - (int)(dx * len), cy + oy + py * t - (int)(dy * len),
                     cx + ox + px * t + (int)(dx * len), cy + oy + py * t + (int)(dy * len), rc);
      }
    }
  }

  if (s.windDirMag >= 0) {
    float wRad = s.windDirMag * 3.14159265f / 180.0f;
    float wx = sinf(wRad);
    float wy = -cosf(wRad);
    int x1 = cx + (int)(wx * (r - max(2, sh(2))));
    int y1 = cy + (int)(wy * (r - max(2, sh(2))));
    int x2 = cx + (int)(wx * sh(4));
    int y2 = cy + (int)(wy * sh(4));
    int arrowThick = (ls == 1) ? 3 : (ls == 2 ? 2 : 1);
    int ax = (int)roundf(-wy);
    int ay = (int)roundf(wx);
    for (int t = -(arrowThick / 2); t <= arrowThick / 2; t++) {
      _fb.drawLine(x1 + ax * t, y1 + ay * t, x2 + ax * t, y2 + ay * t, C_RED);
    }
    int headR = (ls == 1) ? 5 : (ls == 2 ? 3 : 1);
    _fb.fillCircle(x2, y2, headR, C_RED);
  }

  _fb.setFont(bodyF);
  String compactWind = s.windShort;
  compactWind.replace(" @ ", "@");
  compactWind.replace(" kt", "kt");
  String cap = (s.windDirMag >= 0)
    ? (String(s.windDirMag) + "M " + compactWind)
    : (s.wind.startsWith("Calm") ? String("Calm") : String("Variable"));
  int capMaxW = max(sw(40), sx(198) - varEndX - sx(4));
  if ((int)_fb.textWidth(cap) > capMaxW && s.windDirMag >= 0) {
    cap = compactWind;
  }
  drawRightOrScroll(sx(198), sy(82), capMaxW, bodyLineH, cap, bodyF, C_BLUE, C_BG);

  // Pos (full width)
  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_BLUE, C_BG);
  _fb.drawString("Pos:", sx(2), sy(92));
  drawStringWithDeg(colValX, sy(92), s.dms, bodyF, C_WHITE, sx(198) - colValX, C_BG);

  // Freq (full width)
  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_BLUE, C_BG);
  _fb.drawString("Freq:", sx(2), sy(102));
  int freqValX = sx(2) + _fb.textWidth("Freq:") + sx(3);
  drawWrappedLine(freqValX, sy(102), sx(198) - freqValX, bodyLineH, s.freqs.length() ? s.freqs : "N/A", bodyF, C_WHITE, 1, C_BG);

  drawFooter(meta);
  presentFrame();
}

void ElecrowCrowPanel7Display::renderPage3(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  drawTopBar(s, meta);
  beginPageMarquees(meta.page, s.id);

  const lgfx::IFont* bodyF = fontBody();

  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_YELLOW, C_BG);
  _fb.drawString("TAF:", sx(2), sy(23));
  int srcX = sx(2) + _fb.textWidth("TAF:") + sx(3);
  String srcTxt = s.tafValid ? s.tafSrc : (s.id + " (None)");
  _fb.setTextColor(C_WHITE, C_BG);
  _fb.drawString(srcTxt, srcX, sy(23));
  int srcEndX = srcX + _fb.textWidth(srcTxt);

  if (s.tafValid && s.tafWindow.length()) {
    String winFull = "Valid " + s.tafWindow;
    String winStr = (sx(198) - (int)_fb.textWidth(winFull) > srcEndX + sx(4)) ? winFull : s.tafWindow;
    int winMaxW = max(sw(30), sx(198) - (srcEndX + sx(4)));
    drawRightOrScroll(sx(198), sy(23), winMaxW, max(sh(9), (int)_fb.fontHeight(bodyF)), winStr, bodyF, C_MUTED, C_BG);
  }

  if (!s.tafValid || s.tafCount == 0) {
    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::middle_center);
    _fb.setTextColor(C_MUTED, C_BG);
    _fb.drawString("No TAF available near airport", sx(100), sy(66));
    drawFooter(meta);
    presentFrame();
    return;
  }

  _fb.setFont(bodyF);
  int badgeW = max(sw(27), (int)_fb.textWidth("MVFR") + sw(4));
  int badgeH = sh(11);
  int valX = sx(2) + badgeW + sx(3);

  for (size_t i = 0; i < s.tafCount && i < 4; i++) {
    int y = sy(34 + (int)i * 19);
    uint16_t fc = flightRulesColor(s.tafPeriods[i].flt);
    drawCenteredBadge(sx(2), y, badgeW, badgeH, s.tafPeriods[i].flt, fc, C_BLACK, false);

    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::top_left);
    _fb.setTextColor(C_YELLOW, C_BG);
    _fb.drawString(s.tafPeriods[i].time, valX, y + sh(1));

    _fb.setTextDatum(lgfx::top_right);
    _fb.setTextColor(C_BLUE, C_BG);
    String w = s.tafPeriods[i].wind == "Calm" ? "Calm" : (s.tafPeriods[i].wind + "kt");
    _fb.drawString(w, sx(198), y + sh(1));

    String sky = s.tafPeriods[i].vis + " | " + s.tafPeriods[i].clouds;
    drawWrappedLine(valX, y + sh(10), sx(198) - valX, sh(8), sky, bodyF, C_WHITE, 1, C_BG);
  }

  drawFooter(meta);
  presentFrame();
}

void ElecrowCrowPanel7Display::renderPage4(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  drawTopBar(s, meta);
  beginPageMarquees(meta.page, s.id);

  const lgfx::IFont* bodyF = fontBody();

  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_YELLOW, C_BG);
  _fb.drawString("TFRs:", sx(2), sy(23));
  int stX = sx(2) + _fb.textWidth("TFRs:") + sx(3);

  uint16_t stColor = C_ORANGE;
  String stTxt = "UNAVAIL";
  if (s.tfrLoaded) {
    if (s.tfrCount == 0) {
      stColor = C_GREEN;
      stTxt = "CLEAR";
    } else {
      stColor = 0xF9C7;
      stTxt = String(s.tfrCount) + " ACTIVE";
    }
  }
  _fb.setTextColor(stColor, C_BG);
  _fb.drawString(stTxt, stX, sy(23));

  if (s.tfrLoaded) {
    _fb.setTextDatum(lgfx::top_right);
    _fb.setTextColor(C_MUTED, C_BG);
    _fb.drawString(String(s.tfrUsTotal) + " US", sx(198), sy(23));
  }

  if (!s.tfrLoaded) {
    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::middle_center);
    _fb.setTextColor(C_ORANGE, C_BG);
    _fb.drawString("FAA TFR feed unavailable", sx(100), sy(66));
    drawFooter(meta);
    presentFrame();
    return;
  }

  if (s.tfrCount == 0) {
    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::middle_center);
    _fb.setTextColor(C_GREEN, C_BG);
    _fb.drawString("NO ACTIVE TFRs", sx(100), sy(56));
    _fb.setFont(bodyF);
    _fb.setTextColor(C_MUTED, C_BG);
    _fb.drawString("WITHIN 100 NM (" + String(s.tfrUsTotal) + " US)", sx(100), sy(70));
    drawFooter(meta);
    presentFrame();
    return;
  }

  _fb.setFont(bodyF);
  int tagW = max(sw(40), (int)_fb.textWidth("HAZARD") + sw(4));
  int tagH = sh(11);
  int distX = sx(2) + tagW + sx(4);

  for (size_t i = 0; i < s.tfrItemCount && i < 3; i++) {
    int y = sy(36 + (int)i * 24);
    bool over = s.tfrs[i].inside;
    uint16_t tc = over ? 0xF9C7 : C_ORANGE;
    String tag = over ? "OVER" : s.tfrs[i].type;

    drawCenteredBadge(sx(2), y, tagW, tagH, tag, tc, C_BLACK, false);

    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::top_left);
    _fb.setTextColor(C_YELLOW, C_BG);
    String distStr = over ? "0 nm" : (String((int)roundf(s.tfrs[i].distNm)) + " nm " + s.tfrs[i].bearing);
    _fb.drawString(distStr, distX, y + sh(1));

    _fb.setTextDatum(lgfx::top_right);
    _fb.setTextColor(C_BLUE, C_BG);
    _fb.drawString(s.tfrs[i].id, sx(198), y + sh(1));

    drawWrappedLine(sx(2), y + sh(12), sw(196), sh(8), s.tfrs[i].title, bodyF, C_WHITE, 1, C_BG);
  }

  drawFooter(meta);
  presentFrame();
}

void ElecrowCrowPanel7Display::renderPage5(const StationSnapshot& s, const DisplayMeta& meta) {
  if (!_ready) return;
  drawTopBar(s, meta);
  beginPageMarquees(meta.page, s.id);

  const lgfx::IFont* bodyF = fontBody();
  const int bodyLineH = max(sh(8), (int)_fb.fontHeight(bodyF));

  _fb.setFont(bodyF);
  _fb.setTextDatum(lgfx::top_left);
  _fb.setTextColor(C_YELLOW, C_BG);
  _fb.drawString("SOLAR:", sx(2), sy(23));
  int phX = sx(2) + _fb.textWidth("SOLAR:") + sx(3);

  uint16_t phColor = (s.sun.phase == "DAYLIGHT") ? C_YELLOW : (s.sun.phase == "NIGHT" ? C_BLUE : C_ORANGE);
  String phStr = s.sun.valid ? s.sun.phase : "--";
  _fb.setTextColor(phColor, C_BG);
  _fb.drawString(phStr, phX, sy(23));
  int phEndX = phX + _fb.textWidth(phStr);

  int nxtMaxW = max(sw(40), sx(198) - phEndX - sx(4));
  drawRightOrScroll(sx(198), sy(23), nxtMaxW, bodyLineH, s.sun.nextText, bodyF, C_WHITE, C_BG);

  // Boxless 3x2 solar timings
  int valOffY = max(sh(9), bodyLineH + sh(1));
  auto drawSunItem = [&](int x, int y, const char* lbl, uint16_t c, const String& val) {
    _fb.setFont(bodyF);
    _fb.setTextDatum(lgfx::top_left);
    _fb.setTextColor(c, C_BG);
    _fb.drawString(lbl, x, y);
    _fb.setTextColor(C_WHITE, C_BG);
    _fb.drawString(val, x, y + valOffY);
  };

  drawSunItem(sx(2),   sy(36), "Dawn:",  C_ORANGE, s.sun.dawn);
  drawSunItem(sx(69),  sy(36), "Rise:",  C_YELLOW, s.sun.rise);
  drawSunItem(sx(136), sy(36), "Noon:",  C_BLUE,   s.sun.noon);
  drawSunItem(sx(2),   sy(58), "Dusk:",  C_ORANGE, s.sun.dusk);
  drawSunItem(sx(69),  sy(58), "Set:",   C_YELLOW, s.sun.set);
  drawSunItem(sx(136), sy(58), "Night:", C_GREEN,  s.sun.night6157);

  // 24h daylight/twilight bar directly on black
  const int bx = sx(2), by = sy(81), bw = sw(196), bh = sh(11);
  _fb.drawRect(bx, by, bw, bh, C_BORDER);

  auto pctToX = [&](float pct) {
    float c = pct < 0.0f ? 0.0f : (pct > 100.0f ? 100.0f : pct);
    return bx + (int)roundf((c / 100.0f) * bw);
  };

  int xCd = pctToX(s.sun.bar[0]);
  int xSr = pctToX(s.sun.bar[1]);
  int xSs = pctToX(s.sun.bar[2]);
  int xCdsk = pctToX(s.sun.bar[3]);
  int xNow = pctToX(s.sun.bar[4]);

  if (xSr > xCd)   _fb.fillRect(xCd, by + 1, xSr - xCd, bh - 2, C_ORANGE);
  if (xSs > xSr)   _fb.fillRect(xSr, by + 1, xSs - xSr, bh - 2, C_YELLOW);
  if (xCdsk > xSs) _fb.fillRect(xSs, by + 1, xCdsk - xSs, bh - 2, C_ORANGE);
  uint8_t ls = layoutScale();
  int nowW = (ls == 1) ? 4 : (ls == 2 ? 3 : 2);
  _fb.fillRect(xNow, by - sh(1), nowW, bh + sh(2), C_WHITE);

  _fb.setFont(bodyF);
  _fb.setTextColor(C_MUTED, C_BG);
  _fb.setTextDatum(lgfx::top_left);
  _fb.drawString("00:00", bx, sy(97));
  _fb.setTextDatum(lgfx::top_center);
  _fb.drawString("06:00", bx + bw / 4, sy(97));
  _fb.drawString("12:00", bx + bw / 2, sy(97));
  _fb.drawString("18:00", bx + (bw * 3) / 4, sy(97));
  _fb.setTextDatum(lgfx::top_right);
  _fb.drawString("24:00", bx + bw, sy(97));

  drawFooter(meta);
  presentFrame();
}
#endif // ELECROW_CROWPANEL_7
