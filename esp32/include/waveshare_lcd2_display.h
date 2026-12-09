#pragma once

#include <LovyanGFX.hpp>
#include "display_driver.h"

class LGFX_Waveshare2 : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;

public:
  LGFX_Waveshare2();
};

class WaveshareLcd2Display : public DisplayDriver {
public:
  void begin() override;
  void renderStatus(const String& title, const String& detail) override;
  void renderSwitching(const String& nextAirportId, int rotIndex, int rotTotal) override;
  void renderPage1(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage2(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage3(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage4(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage5(const StationSnapshot& s, const DisplayMeta& meta) override;
  void setBrightness(uint8_t pct) override;
  void setOrientationMode(uint8_t mode) override;
  bool pollOrientation() override;
  bool pollTouch(int& x, int& y) override;
  String touchDiagnostics() const override;

private:
  LGFX_Waveshare2 _lcd;
  LGFX_Sprite _canvas{&_lcd};
  bool _ready = false;
  bool _touchWasDown = false;
  unsigned long _lastTapMs = 0;
  unsigned long _lastTouchPollMs = 0;
  bool _i2cReady = false;
  int _i2cSda = 48;
  int _i2cScl = 47;
  String _touchDiag;
  uint32_t _touchTapCount = 0;
  String _lastTapStr = "none";

  uint8_t _orientMode = 0; // 0=Auto 180 IMU, 1=Flipped 180 (rot=3), 2=Normal (rot=1)
  uint8_t _rotation = 3;
  bool _imuReady = false;
  uint8_t _imuWho = 0;
  float _ax = 0.0f;
  float _ay = 0.0f;
  float _az = 0.0f;
  unsigned long _lastImuPollMs = 0;
  uint8_t _pendingRot = 3;
  uint8_t _pendingCount = 0;

  void initTouchI2C();
  void initImu();
  bool readImuAccel(float& ax, float& ay, float& az);
  void applyRotation(uint8_t rot);
  bool readCst816d(uint16_t& rawX, uint16_t& rawY, uint8_t& fingers, uint8_t& gesture);
  void drawTopBar(const StationSnapshot& s, const DisplayMeta& meta);
  void drawFooter(const DisplayMeta& meta);
  uint16_t flightRulesColor(const String& flt);
  uint16_t alertColor565(uint8_t colorId);
  uint16_t alertTextOnBg(uint8_t colorId);
  void drawWrappedLine(int x, int y, int maxW, int lineH, const String& text, uint16_t color, int maxLines = 2, uint16_t bgColor = 0x0021);
  void drawFitText(int x, int y, int maxW, const String& text, const lgfx::IFont* primary, const lgfx::IFont* fallback, uint16_t color, uint16_t bgColor, lgfx::textdatum_t datum);
  void drawWrappedFont(int x, int y, int maxW, int lineH, const String& text, const lgfx::IFont* font, uint16_t color, int maxLines = 2, uint16_t bgColor = 0x0021);
  void drawMetricCard(int x, int y, int w, int h, const char* lbl, uint16_t lblCol, const String& val, bool alert = false, bool blinkOn = false, uint16_t alCol = 0, uint16_t alTxt = 0);
  void drawStringWithDeg(int x, int y, const String& text, uint16_t color, int maxW);
};
