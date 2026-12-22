#pragma once

#include <Arduino.h>

struct RunwayBrief {
  String id;
  String dim;
  String sfc;
};

struct TafPeriodBrief {
  String time;
  String flt;
  String wind;
  String vis;
  String clouds;
};

struct TfrBrief {
  String id;
  String type;
  float distNm = 0.0f;
  String bearing;
  bool inside = false;
  String title;
};

struct SolarBrief {
  bool valid = false;
  String phase;
  String nextText;
  String dawn;
  String rise;
  String noon;
  String set;
  String dusk;
  String night6157;
  String daylight;
  float bar[5] = {25.0f, 29.0f, 71.0f, 75.0f, 50.0f}; // cd, sr, ss, cdsk, now
};

struct StationSnapshot {
  bool valid = false;
  String id;
  String name;
  String state;
  String tzAbbr;
  long tzOffSec = 0;
  String obsIso;
  String flt;
  String wind;
  String vis;
  String wx;
  String clouds;
  long ceilFt = -1;
  String temp;
  String altim;
  String elev;
  String da;
  String raw;
  String src;
  String dms;
  String mag;
  String fav;
  String freqs;
  RunwayBrief runways[6];
  size_t runwayCount = 0;

  // TAF (Page 3)
  bool tafValid = false;
  String tafSrc;
  String tafWindow;
  TafPeriodBrief tafPeriods[4];
  size_t tafCount = 0;

  // TFR (Page 4)
  bool tfrLoaded = false;
  int tfrCount = 0;
  int tfrUsTotal = 0;
  TfrBrief tfrs[3];
  size_t tfrItemCount = 0;

  // Solar / Twilight (Page 5)
  SolarBrief sun;

  // Concise pre-parsed fields for compact 320x240 landscape rendering
  String windShort;
  String visShort;
  String altShort;
  String tempF;
  String tempC;
  String dewpF;
  String dewpC;
  String elevShort;
  String daShort;
  String wxShort;
  int favRwyHdg = -1;
  String favRwyEnd;
  int windDirMag = -1;

  // Numeric fields for personal-minimum alerts
  int windPeakKt = 0;
  bool hasDa = false;
  long daFt = 0;
  long lowestCloudAnyFt = -1;
  long lowestCloudSctFt = -1;
  long lowestCloudCeilFt = -1;
  long lowestCloudOvcFt = -1;
};

struct DisplayMeta {
  String localHHMM = "--:--";
  String metarHHMM = "--:--";
  int metarAgeMin = -1; // Minutes since obsUtc, -1 if unknown
  bool metarStale = false;
  int page = 1;
  uint8_t pageMask = 0x1F;
  int rotIndex = 0;
  int rotTotal = 0;
  String ipStr = "";
  String hostLocal = "mini-metar.local";
  bool useFahrenheit = true;
  bool alertWind = false;
  bool alertClouds = false;
  bool alertDa = false;
  uint8_t alertColorId = 0;
  bool alertBlinkOn = true;
};
