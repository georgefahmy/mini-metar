/**
 * Pure METAR parsing, plain-English decoding, and aviation performance math.
 */

const HPA_PER_INHG = 33.863886666667;
const METERS_TO_FEET = 3.280839895;

const INTENSITY_PREFIXES = {
  '-': 'Light',
  '+': 'Heavy',
  VC: 'In the Vicinity'
};

const DESCRIPTORS = {
  MI: 'Shallow',
  PR: 'Partial',
  BC: 'Patchy',
  DR: 'Low Drifting',
  BL: 'Blowing',
  SH: 'Showers',
  TS: 'Thunderstorm',
  FZ: 'Freezing'
};

const PHENOMENA = {
  DZ: 'Drizzle',
  RA: 'Rain',
  SN: 'Snow',
  SG: 'Snow Grains',
  IC: 'Ice Crystals',
  PL: 'Ice Pellets',
  GR: 'Hail',
  GS: 'Small Hail',
  UP: 'Unknown Precipitation',
  BR: 'Mist',
  FG: 'Fog',
  FU: 'Smoke',
  VA: 'Volcanic Ash',
  DU: 'Widespread Dust',
  SA: 'Sand',
  HZ: 'Haze',
  PY: 'Spray',
  PO: 'Dust Whirls',
  SQ: 'Squalls',
  FC: 'Funnel Cloud',
  SS: 'Sandstorm',
  DS: 'Duststorm'
};

const CLOUD_COVER_LABELS = {
  SKC: 'Sky Clear',
  CLR: 'Clear (below 12,000 ft)',
  FEW: 'Few Clouds',
  SCT: 'Scattered Clouds',
  BKN: 'Broken Clouds (Ceiling)',
  OVC: 'Overcast (Ceiling)',
  VV: 'Vertical Visibility (Indefinite Ceiling)',
  NSC: 'No Significant Clouds',
  NCD: 'No Clouds Detected'
};

const FLIGHT_RULE_LABELS = {
  VFR: 'Visual Flight Rules',
  MVFR: 'Marginal VFR',
  IFR: 'Instrument Flight Rules',
  LIFR: 'Low IFR'
};

/**
 * Decode a METAR present-weather string (e.g. "-RA BR", "+TSRA", "VCSH") into plain English.
 *
 * @param {string | null | undefined} wxString
 * @returns {string}
 */
export function decodeWeatherCodes(wxString) {
  if (!wxString || typeof wxString !== 'string') return 'None reported';
  const tokens = wxString.trim().split(/\s+/).filter(Boolean);
  if (tokens.length === 0) return 'None reported';

  const decoded = tokens.map((rawToken) => {
    let token = rawToken.toUpperCase();
    const parts = [];
    let vicinity = false;

    if (token.startsWith('+') || token.startsWith('-')) {
      parts.push(INTENSITY_PREFIXES[token[0]]);
      token = token.slice(1);
    }
    if (token.startsWith('VC')) {
      vicinity = true;
      token = token.slice(2);
    }

    // Parse 2-letter descriptors and phenomena pairs
    const descList = [];
    const phenList = [];
    for (let i = 0; i + 1 < token.length; i += 2) {
      const pair = token.slice(i, i + 2);
      if (DESCRIPTORS[pair]) {
        descList.push(DESCRIPTORS[pair]);
      } else if (PHENOMENA[pair]) {
        phenList.push(PHENOMENA[pair]);
      }
    }

    if (descList.length === 0 && phenList.length === 0) {
      return rawToken;
    }

    const phrase = [...parts, ...descList, ...phenList].join(' ');
    return vicinity ? `${phrase} (in vicinity)` : phrase;
  });

  return decoded.join(', ');
}

/**
 * Parse altimeter setting preferring exact FAA Axxxx token in rawOb, else hPa or Qxxxx.
 *
 * @param {string | null | undefined} rawOb
 * @param {number | null | undefined} altimHpa
 * @returns {{ inHg: number | null, hPa: number | null, plain: string }}
 */
export function parseAltimeter(rawOb, altimHpa) {
  if (typeof rawOb === 'string') {
    const aMatch = rawOb.match(/\bA(\d{4})\b/);
    if (aMatch) {
      const inHg = Number((Number(aMatch[1]) / 100).toFixed(2));
      const hPa = Number((inHg * HPA_PER_INHG).toFixed(1));
      return {
        inHg,
        hPa,
        plain: `${inHg.toFixed(2)} inHg (${Math.round(hPa)} hPa)`
      };
    }

    const qMatch = rawOb.match(/\bQ(\d{4})\b/);
    if (qMatch && !Number.isFinite(altimHpa)) {
      const hPa = Number(qMatch[1]);
      const inHg = Number((hPa / HPA_PER_INHG).toFixed(2));
      return {
        inHg,
        hPa,
        plain: `${inHg.toFixed(2)} inHg (${Math.round(hPa)} hPa)`
      };
    }
  }

  if (Number.isFinite(altimHpa) && altimHpa > 0) {
    const hPa = Number(altimHpa.toFixed(1));
    const inHg = Number((hPa / HPA_PER_INHG).toFixed(2));
    return {
      inHg,
      hPa,
      plain: `${inHg.toFixed(2)} inHg (${Math.round(hPa)} hPa)`
    };
  }

  return { inHg: null, hPa: null, plain: 'Not reported' };
}

/**
 * Parse visibility value (e.g. "10+", 10, "1/2", "1 1/2", "M1/4") into statute miles and plain text.
 *
 * @param {string | number | null | undefined} visib
 * @returns {{ sm: number | null, isPlus: boolean, plain: string }}
 */
export function parseVisibility(visib) {
  if (visib === null || visib === undefined || visib === '') {
    return { sm: null, isPlus: false, plain: 'Not reported' };
  }

  if (typeof visib === 'number' && Number.isFinite(visib)) {
    const sm = Number(visib.toFixed(2));
    return {
      sm,
      isPlus: false,
      plain: `${sm} statute mile${sm === 1 ? '' : 's'}`
    };
  }

  const str = String(visib).trim();
  const isPlus = str.endsWith('+');
  const isLess = str.startsWith('M');
  const cleaned = str.replace(/[+M]/g, '').replace(/SM$/i, '').trim();

  let sm = null;
  const mixedMatch = cleaned.match(/^(\d+)\s+(\d+)\/(\d+)$/);
  const fracMatch = cleaned.match(/^(\d+)\/(\d+)$/);

  if (mixedMatch) {
    sm = Number(mixedMatch[1]) + Number(mixedMatch[2]) / Number(mixedMatch[3]);
  } else if (fracMatch) {
    sm = Number(fracMatch[1]) / Number(fracMatch[2]);
  } else {
    const parsed = Number(cleaned);
    if (Number.isFinite(parsed)) sm = parsed;
  }

  if (sm === null) {
    return { sm: null, isPlus, plain: str };
  }

  if (isPlus) {
    return { sm, isPlus: true, plain: `${sm}+ statute miles (unlimited)` };
  }
  if (isLess) {
    return { sm, isPlus: false, plain: `Less than ${cleaned} statute mile` };
  }
  const displayVal = mixedMatch || fracMatch ? cleaned : String(Number(sm.toFixed(2)));
  return {
    sm: Number(sm.toFixed(2)),
    isPlus: false,
    plain: `${displayVal} statute mile${sm === 1 ? '' : 's'}`
  };
}

/**
 * Decode AWC cloud layers (where `base` is already in feet AGL) or fall back to rawOb tokens.
 *
 * @param {Array<{ cover?: string, base?: number }> | null | undefined} clouds
 * @param {string | null | undefined} rawOb
 * @returns {{ layers: Array<{ cover: string, baseFt: number | null, plain: string }>, ceilingFt: number | null, summary: string }}
 */
export function decodeClouds(clouds, rawOb) {
  let rawLayers = Array.isArray(clouds) ? clouds : [];

  // Fallback to rawOb if AWC clouds array is missing/empty
  if (rawLayers.length === 0 && typeof rawOb === 'string') {
    const matches = [...rawOb.matchAll(/\b(SKC|CLR|FEW|SCT|BKN|OVC|VV)(\d{3})?(?:CB|TCU)?\b/g)];
    rawLayers = matches.map((m) => ({
      cover: m[1],
      base: m[2] ? Number(m[2]) * 100 : undefined
    }));
  }

  if (rawLayers.length === 0) {
    return {
      layers: [],
      ceilingFt: null,
      summary: 'Clear skies'
    };
  }

  const layers = rawLayers.map((layer) => {
    const cover = String(layer.cover || '').toUpperCase();
    const baseFt = Number.isFinite(layer.base) ? Math.round(layer.base) : null;
    const label = CLOUD_COVER_LABELS[cover] || cover;

    if (cover === 'SKC' || cover === 'CLR' || cover === 'NSC' || cover === 'NCD') {
      return { cover, baseFt: null, plain: label };
    }

    const baseText = baseFt !== null ? `${baseFt.toLocaleString('en-US')} ft AGL` : 'height unknown';
    return {
      cover,
      baseFt,
      plain: `${label} at ${baseText}`
    };
  });

  const ceilingLayers = layers.filter(
    (l) => (l.cover === 'BKN' || l.cover === 'OVC' || l.cover === 'VV') && l.baseFt !== null
  );
  const ceilingFt =
    ceilingLayers.length > 0 ? Math.min(...ceilingLayers.map((l) => l.baseFt)) : null;

  const summary =
    layers.length === 1 && (layers[0].cover === 'SKC' || layers[0].cover === 'CLR')
      ? layers[0].plain
      : layers.map((l) => (l.baseFt !== null ? `${l.cover} ${l.baseFt.toLocaleString('en-US')} ft` : l.cover)).join(', ');

  return { layers, ceilingFt, summary };
}

/**
 * Decode wind direction, speed, gusts, and variable spans into structured data + plain English.
 *
 * @param {number | string | null | undefined} wdir
 * @param {number | null | undefined} wspd
 * @param {number | null | undefined} wgst
 * @param {string | null | undefined} rawOb
 */
export function decodeWind(wdir, wspd, wgst, rawOb) {
  const speedKt = Number.isFinite(wspd) ? Math.round(wspd) : 0;
  const gustKt = Number.isFinite(wgst) && wgst > 0 ? Math.round(wgst) : null;

  let varFrom = null;
  let varTo = null;
  if (typeof rawOb === 'string') {
    const varMatch = rawOb.match(/\b(\d{3})V(\d{3})\b/);
    if (varMatch) {
      varFrom = Number(varMatch[1]);
      varTo = Number(varMatch[2]);
    }
  }

  const isVariable =
    String(wdir).toUpperCase() === 'VRB' ||
    (typeof rawOb === 'string' && /\bVRB\d{2,3}(?:G\d{2,3})?KT\b/.test(rawOb));

  const dirNum = Number(wdir);
  const hasDir = !isVariable && Number.isFinite(dirNum) && !(dirNum === 0 && speedKt === 0);
  const dirTrue = hasDir ? ((Math.round(dirNum) % 360) + 360) % 360 : null;
  const isCalm = speedKt === 0 && !hasDir && !isVariable;

  let plain = '';
  if (isCalm) {
    plain = 'Calm';
  } else if (isVariable) {
    plain = `Variable at ${speedKt} kt`;
  } else if (dirTrue !== null) {
    const padded = String(dirTrue === 0 ? 360 : dirTrue).padStart(3, '0');
    plain = `From ${padded}° true at ${speedKt} kt`;
  } else {
    plain = `${speedKt} kt`;
  }

  if (!isCalm && gustKt) {
    plain += `, gusting ${gustKt} kt`;
  }
  if (!isCalm && varFrom !== null && varTo !== null) {
    plain += ` (varying ${String(varFrom).padStart(3, '0')}°–${String(varTo).padStart(3, '0')}°)`;
  }

  return {
    dirTrue,
    isVariable,
    varFrom,
    varTo,
    speedKt,
    gustKt,
    isCalm,
    plain
  };
}

/**
 * Determine FAA flight category using AWC `fltCat` or ceiling/visibility thresholds.
 *
 * @param {string | null | undefined} fltCat
 * @param {number | null} ceilingFt
 * @param {number | null} visSm
 * @returns {{ code: 'VFR' | 'MVFR' | 'IFR' | 'LIFR' | 'UNK', plain: string }}
 */
export function computeFlightRules(fltCat, ceilingFt, visSm) {
  const norm = typeof fltCat === 'string' ? fltCat.trim().toUpperCase() : '';
  if (norm === 'VFR' || norm === 'MVFR' || norm === 'IFR' || norm === 'LIFR') {
    return { code: norm, plain: FLIGHT_RULE_LABELS[norm] };
  }

  // Fallback FAA threshold computation
  if (ceilingFt === null && visSm === null) {
    return { code: 'UNK', plain: 'Unknown' };
  }

  const c = ceilingFt ?? Infinity;
  const v = visSm ?? Infinity;

  let code = 'VFR';
  if (c < 500 || v < 1) {
    code = 'LIFR';
  } else if (c < 1000 || v < 3) {
    code = 'IFR';
  } else if (c <= 3000 || v <= 5) {
    code = 'MVFR';
  }

  return { code, plain: FLIGHT_RULE_LABELS[code] };
}

/**
 * Compute Pressure Altitude, ISA deviation, and Density Altitude in feet.
 *
 * @param {number | null} elevationFt
 * @param {number | null} altimInHg
 * @param {number | null} altimHpa
 * @param {number | null} tempC
 */
export function computeDensityAltitude(elevationFt, altimInHg, altimHpa, tempC) {
  if (!Number.isFinite(elevationFt)) {
    return {
      pressureAltitudeFt: null,
      densityAltitudeFt: null,
      isaTempC: null,
      isaDevC: null,
      plain: 'Unavailable'
    };
  }

  const hPa = Number.isFinite(altimHpa)
    ? altimHpa
    : Number.isFinite(altimInHg)
      ? altimInHg * HPA_PER_INHG
      : null;

  if (hPa === null) {
    return {
      pressureAltitudeFt: null,
      densityAltitudeFt: null,
      isaTempC: null,
      isaDevC: null,
      plain: 'Unavailable (missing altimeter)'
    };
  }

  const pressureAltitudeFt = Math.round(
    elevationFt + 145442.16 * (1 - Math.pow(hPa / 1013.25, 0.190263))
  );
  const isaTempC = Number((15 - 0.0019812 * pressureAltitudeFt).toFixed(1));

  if (!Number.isFinite(tempC)) {
    return {
      pressureAltitudeFt,
      densityAltitudeFt: null,
      isaTempC,
      isaDevC: null,
      plain: `PA ${pressureAltitudeFt.toLocaleString('en-US')} ft (missing temp)`
    };
  }

  const isaDevC = Number((tempC - isaTempC).toFixed(1));
  const densityAltitudeFt = Math.round(pressureAltitudeFt + 118.8 * (tempC - isaTempC));
  const sign = isaDevC >= 0 ? '+' : '';

  return {
    pressureAltitudeFt,
    densityAltitudeFt,
    isaTempC,
    isaDevC,
    plain: `${densityAltitudeFt.toLocaleString('en-US')} ft (ISA ${sign}${Math.round(isaDevC)}°C)`
  };
}

/**
 * Convert Celsius to Fahrenheit rounded to 1 decimal place.
 * @param {number | null | undefined} c
 */
function cToF(c) {
  return Number.isFinite(c) ? Number(((c * 9) / 5 + 32).toFixed(1)) : null;
}

/**
 * Decode an AWC METAR JSON record into a plain-English structured breakdown.
 * Note: AWC `elev` is in meters; `clouds[].base` is in feet AGL.
 *
 * @param {object | null | undefined} metarRaw
 * @param {number | null} [airportElevationFt]
 */
export function decodeMetar(metarRaw, airportElevationFt = null) {
  if (!metarRaw || typeof metarRaw !== 'object') {
    return null;
  }

  const elevFt = Number.isFinite(airportElevationFt)
    ? Math.round(airportElevationFt)
    : Number.isFinite(metarRaw.elev)
      ? Math.round(metarRaw.elev * METERS_TO_FEET)
      : null;

  const altimeter = parseAltimeter(metarRaw.rawOb, metarRaw.altim);
  const visibility = parseVisibility(metarRaw.visib);
  const clouds = decodeClouds(metarRaw.clouds, metarRaw.rawOb);
  const wind = decodeWind(metarRaw.wdir, metarRaw.wspd, metarRaw.wgst, metarRaw.rawOb);
  const flightRules = computeFlightRules(metarRaw.fltCat, clouds.ceilingFt, visibility.sm);

  const tempC = Number.isFinite(metarRaw.temp) ? Number(metarRaw.temp.toFixed(1)) : null;
  const dewpC = Number.isFinite(metarRaw.dewp) ? Number(metarRaw.dewp.toFixed(1)) : null;
  const tempF = cToF(tempC);
  const dewpF = cToF(dewpC);
  const spreadC = tempC !== null && dewpC !== null ? Number((tempC - dewpC).toFixed(1)) : null;

  const densityAltitude = computeDensityAltitude(elevFt, altimeter.inHg, altimeter.hPa, tempC);
  const weatherPlain = decodeWeatherCodes(metarRaw.wxString);

  let obsTimeIso = null;
  if (Number.isFinite(metarRaw.obsTime)) {
    obsTimeIso = new Date(metarRaw.obsTime * 1000).toISOString();
  } else if (metarRaw.reportTime) {
    const parsed = Date.parse(metarRaw.reportTime);
    if (Number.isFinite(parsed)) obsTimeIso = new Date(parsed).toISOString();
  }

  let tempPlain = 'Not reported';
  if (tempC !== null && dewpC !== null) {
    tempPlain = `${Math.round(tempC)}°C / ${Math.round(dewpC)}°C (${Math.round(tempF)}°F / ${Math.round(dewpF)}°F)`;
  } else if (tempC !== null) {
    tempPlain = `Temp ${Math.round(tempC)}°C (${Math.round(tempF)}°F)`;
  }

  return {
    icaoId: metarRaw.icaoId || null,
    metarType: metarRaw.metarType || 'METAR',
    rawOb: metarRaw.rawOb || '',
    obsTimeIso,
    flightRules,
    wind,
    visibility,
    weather: {
      raw: metarRaw.wxString || '',
      plain: weatherPlain
    },
    clouds,
    temperature: {
      tempC,
      dewpC,
      tempF,
      dewpF,
      spreadC,
      plain: tempPlain
    },
    altimeter,
    elevationFt: elevFt,
    densityAltitude
  };
}
