#include "serial_display.h"

void SerialDisplay::begin() {
  Serial.println();
  Serial.println(F("================================================================================"));
  Serial.println(F("  MINI-METAR ESP32 · Serial Display Driver Ready"));
  Serial.println(F("================================================================================"));
}

void SerialDisplay::renderStatus(const String& title, const String& detail) {
  Serial.println();
  Serial.print(F("[STATUS] "));
  Serial.print(title);
  Serial.print(F(" — "));
  Serial.println(detail);
}

void SerialDisplay::renderPage1(const StationSnapshot& s, const DisplayMeta& meta) {
  Serial.println();
  Serial.println(F("+------------------------------------------------------------------------------+"));
  Serial.printf("| %-6s | LOCAL %-5s %-4s | METAR %-5s | FLT: %-4s | (%d/%d)\n",
                s.id.c_str(), meta.localHHMM.c_str(), s.tzAbbr.c_str(),
                meta.metarHHMM.c_str(), s.flt.c_str(), meta.rotIndex, meta.rotTotal);
  Serial.println(F("+------------------------------------------------------------------------------+"));
  Serial.println(F("  PAGE 1 · METAR BREAKDOWN"));
  Serial.printf("  Wind      : %s\n", s.wind.c_str());
  Serial.printf("  Visibility: %s  (Weather: %s)\n", s.vis.c_str(), s.wx.c_str());
  Serial.printf("  Clouds    : %s\n", s.clouds.c_str());
  Serial.printf("  Temp/Dew  : %s\n", s.temp.c_str());
  Serial.printf("  Altimeter : %s\n", s.altim.c_str());
  Serial.printf("  Elevation : %s\n", s.elev.c_str());
  Serial.printf("  DensityAlt: %s\n", s.da.c_str());
  Serial.printf("  Favorable : %s\n", s.fav.c_str());
  Serial.println(F("+------------------------------------------------------------------------------+"));
}

void SerialDisplay::renderPage2(const StationSnapshot& s, const DisplayMeta& meta) {
  Serial.println();
  Serial.println(F("+------------------------------------------------------------------------------+"));
  Serial.printf("| %-6s | LOCAL %-5s %-4s | METAR %-5s | FLT: %-4s | (%d/%d)\n",
                s.id.c_str(), meta.localHHMM.c_str(), s.tzAbbr.c_str(),
                meta.metarHHMM.c_str(), s.flt.c_str(), meta.rotIndex, meta.rotTotal);
  Serial.println(F("+------------------------------------------------------------------------------+"));
  Serial.printf("  PAGE 2 · AIRPORT INFO — %s (%s)\n", s.name.c_str(), s.state.c_str());
  Serial.printf("  Lat / Lon : %s\n", s.dms.c_str());
  Serial.printf("  Elev / Mag: %s  | Var: %s\n", s.elev.c_str(), s.mag.c_str());
  Serial.printf("  Freqs     : %s\n", s.freqs.c_str());
  Serial.printf("  Favorable : %s\n", s.fav.c_str());
  for (size_t i = 0; i < s.runwayCount; i++) {
    Serial.printf("    - %-10s | %-12s | %s\n",
                  s.runways[i].id.c_str(),
                  s.runways[i].dim.c_str(),
                  s.runways[i].sfc.c_str());
  }
  Serial.println(F("+------------------------------------------------------------------------------+"));
}
