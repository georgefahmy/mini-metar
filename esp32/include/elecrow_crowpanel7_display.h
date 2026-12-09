#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#include "display_driver.h"

class LGFX_CrowPanel7 : public lgfx::LGFX_Device {
  lgfx::Panel_RGB _panel;
  lgfx::Bus_RGB _bus;
  lgfx::Light_PWM _light;

public:
  LGFX_CrowPanel7();
  uint16_t* frameBuffer() { return (uint16_t*)_bus.getDMABuffer(0); }
};

class ElecrowCrowPanel7Display : public DisplayDriver {
public:
  void begin() override;
  void renderStatus(const String& title, const String& detail) override;
  void renderSwitching(const String& nextAirportId, int rotIndex, int rotTotal) override;
  void prepareAirportTransition() override;
  void renderPage1(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage2(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage3(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage4(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage5(const StationSnapshot& s, const DisplayMeta& meta) override;
  void setBrightness(uint8_t pct) override;
  void setPixelScale(uint8_t scale) override;
  bool supportsPixelScale() const override { return true; }
  bool supportsAirportTransition() const override { return true; }
  void setOrientationMode(uint8_t mode) override;
  bool pollOrientation() override;
  void tick() override;
  bool pollTouch(int& x, int& y) override;
  bool pollTouchEvent(int& x, int& y, int& swipeDir) override;
  String touchDiagnostics() const override;

private:
  LGFX_CrowPanel7 _lcd;
  LGFX_Sprite _fb{&_lcd};   // Virtual LED matrix framebuffer
  LGFX_Sprite _out{&_lcd};  // 800x480 PSRAM output framebuffer
  LGFX_Sprite _hiRes{&_lcd}; // 400x240 2x high-res text overlay for dense small-font regions
  LGFX_Sprite _wipeOld{&_lcd};   // 400x240 2x snapshot of outgoing airport
  LGFX_Sprite _wipeNew{&_lcd};   // 400x240 2x snapshot of incoming airport
  LGFX_Sprite _wipeFrame{&_lcd}; // 400x240 2x composited wipe frame
  bool _hiResActive = false;
  int _hiResX = 0, _hiResY = 0, _hiResW = 0, _hiResH = 0;
  bool _transitionPending = false;
  bool _ready = false;
  bool _touchWasDown = false;
  unsigned long _lastTapMs = 0;
  unsigned long _lastTouchPollMs = 0;
  unsigned long _touchLastSeenMs = 0;
  int _touchStartX = 0;
  int _touchStartY = 0;
  int _touchLastX = 0;
  int _touchLastY = 0;
  bool _i2cReady = false;
  uint8_t _gtAddr = 0x5D;
  String _touchDiag;
  uint32_t _touchTapCount = 0;
  String _lastTapStr = "none";

  uint8_t _pixelScale = 4; // 1=800x480, 2=400x240, 3=266x160, 4=200x120, 5=800x480 Desk LED mask
  int _vw = 200;
  int _vh = 120;

  uint8_t _orientMode = 0; // 0=Auto (if external IMU) / Normal, 1=Flipped 180, 2=Normal
  uint8_t _rotation = 0;   // 0=Normal, 2=Flipped 180 in upscaler
  uint8_t _imuType = 0;    // 0=None, 1=QMI8658, 2=MPU6050
  uint8_t _imuAddr = 0;
  float _ay = 0.0f;
  unsigned long _lastImuPollMs = 0;
  uint8_t _pendingRot = 0;
  uint8_t _pendingCount = 0;

  struct MarqueeSlot {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    String text;
    const lgfx::IFont* font = nullptr;
    uint16_t fgColor = 0xFFFF;
    uint16_t bgColor = 0x0000;
    int textW = 0;
    int gapPx = 0;
    int lastOffset = -1;
    bool hasDeg = false;
    bool hiRes = false;
  };
  static constexpr int MAX_MARQUEES = 10;
  MarqueeSlot _marquees[MAX_MARQUEES];
  int _marqueeCount = 0;
  uint8_t _marqueePage = 0;
  uint8_t _marqueeScale = 0;
  String _marqueeAirport;
  unsigned long _marqueeStartMs = 0;
  unsigned long _lastMarqueeTickMs = 0;

  inline uint8_t layoutScale() const { return (_pixelScale == 5) ? 1 : _pixelScale; }
  bool allocateVirtualFb(uint8_t scale);
  inline int sx(int x) const { return (x * _vw) / 200; }
  inline int sy(int y) const { return (y * _vh) / 120; }
  inline int sw(int w) const { return (w * _vw) / 200; }
  inline int sh(int h) const { return (h * _vh) / 120; }
  const lgfx::IFont* fontSmall() const;
  const lgfx::IFont* fontBody() const;
  const lgfx::IFont* fontClock() const;
  void drawCenteredBadge(int x, int y, int w, int h, const String& text,
                         uint16_t bgColor, uint16_t fgColor, bool isTopBadge);
  void downsampleOutTo2x(LGFX_Sprite& dst2x);
  bool waitForVsync(uint32_t timeoutMs = 55);
  void drawAirplane3D(LGFX_Sprite& spr, float planeZ, float rollRad, float propRad, bool flip180,
                      int16_t* rowX0, int16_t* rowX1);
  void playAirplaneWipe(bool flip);
  void clearHiResOverlay();
  void beginPageMarquees(uint8_t page, const String& airportId);
  void clearMarquees();
  int measureDegWidth(const String& text, const lgfx::IFont* font);
  void drawDegUnclipped(int x, int y, const String& text, const lgfx::IFont* font, uint16_t color, uint16_t bgColor);
  int computeMarqueeOffset(const MarqueeSlot& m, unsigned long now) const;
  void drawMarqueeSlot(const MarqueeSlot& m, int offset);
  void registerMarquee(int x, int y, int w, int h, const String& text, const lgfx::IFont* font,
                       uint16_t fgColor, uint16_t bgColor, int textW, bool hasDeg = false, bool hiRes = false);
  void drawRightOrScroll(int rightX, int y, int maxW, int maxH, const String& text, const lgfx::IFont* font,
                         uint16_t fgColor, uint16_t bgColor = 0x0000);

  void initTouchI2C();
  void initImu();
  bool readImuAy(float& ay);
  bool readGt911(uint16_t& rawX, uint16_t& rawY, uint8_t& points);
  void presentFrame();
  void drawTopBar(const StationSnapshot& s, const DisplayMeta& meta);
  void drawFooter(const DisplayMeta& meta);
  uint16_t flightRulesColor(const String& flt);
  uint16_t alertColor565(uint8_t colorId);
  uint16_t alertTextOnBg(uint8_t colorId);
  void drawWrappedLineTo(LGFX_Sprite& target, bool hiRes, int x, int y, int maxW, int lineH, const String& text, const lgfx::IFont* font, uint16_t color, int maxLines = 2, uint16_t bgColor = 0x0000);
  void drawWrappedLine(int x, int y, int maxW, int lineH, const String& text, const lgfx::IFont* font, uint16_t color, int maxLines = 2, uint16_t bgColor = 0x0000);
  void drawStringWithDeg(int x, int y, const String& text, const lgfx::IFont* font, uint16_t color, int maxW, uint16_t bgColor = 0x0000);
};
