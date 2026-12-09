#pragma once

#include "display_driver.h"

/**
 * SerialDisplay renders formatted landscape frames to Serial Monitor (115200 baud).
 */
class SerialDisplay : public DisplayDriver {
public:
  void begin() override;
  void renderStatus(const String& title, const String& detail) override;
  void renderPage1(const StationSnapshot& s, const DisplayMeta& meta) override;
  void renderPage2(const StationSnapshot& s, const DisplayMeta& meta) override;
};
