#pragma once

#include "metar_types.h"

/**
 * Abstract landscape display driver interface for Mini-METAR.
 */
class DisplayDriver {
public:
  virtual ~DisplayDriver() = default;

  virtual void begin() = 0;

  virtual void renderPage1(const StationSnapshot& s, const DisplayMeta& meta) = 0;

  virtual void renderPage2(const StationSnapshot& s, const DisplayMeta& meta) = 0;

  virtual void renderPage3(const StationSnapshot& s, const DisplayMeta& meta) {}

  virtual void renderPage4(const StationSnapshot& s, const DisplayMeta& meta) {}

  virtual void renderPage5(const StationSnapshot& s, const DisplayMeta& meta) {}

  virtual void renderStatus(const String& title, const String& detail) = 0;

  virtual void renderSwitching(const String& nextAirportId, int rotIndex, int rotTotal) {}

  virtual void prepareAirportTransition() {}

  virtual void setBrightness(uint8_t pct) {}

  virtual void setPixelScale(uint8_t scale) {}

  virtual bool supportsPixelScale() const { return false; }

  virtual bool supportsAirportTransition() const { return false; }

  virtual void setOrientationMode(uint8_t mode) {}

  virtual bool pollOrientation() { return false; }

  virtual void tick() {}

  virtual bool pollTouch(int& x, int& y) { return false; }

  // swipeDir: 0 = tap, -1 = swipe left (next page), +1 = swipe right (prev page)
  virtual bool pollTouchEvent(int& x, int& y, int& swipeDir) {
    swipeDir = 0;
    return pollTouch(x, y);
  }

  virtual String touchDiagnostics() const { return ""; }
};
