/**
 * Airport geometry, runway wind components, and favorable runway selection.
 */

const SURFACE_MAP = {
  A: 'Asphalt',
  ASP: 'Asphalt',
  ASPH: 'Asphalt',
  C: 'Concrete',
  CON: 'Concrete',
  CONC: 'Concrete',
  H: 'Paved',
  T: 'Turf',
  TURF: 'Turf',
  G: 'Grass / Turf',
  GRS: 'Grass / Turf',
  GRAS: 'Grass / Turf',
  GRVL: 'Gravel',
  GVL: 'Gravel',
  D: 'Dirt',
  DIRT: 'Dirt',
  E: 'Earth',
  SAND: 'Sand',
  W: 'Water',
  WTR: 'Water',
  WATER: 'Water',
  U: 'Unpaved',
  MATS: 'Mats',
  TREATED: 'Treated',
  'ASP-CON': 'Asphalt / Concrete',
  'CON-ASP': 'Concrete / Asphalt',
  PEM: 'Paved (Mixed)'
};

const PAVED_SURFACES = new Set(['A', 'C', 'H', 'ASP', 'ASPH', 'CON', 'CONC', 'ASP-CON', 'CON-ASP', 'PEM']);

/**
 * Parse magnetic declination string (e.g. "13E", "14W") to signed degrees (+East, -West).
 *
 * @param {string | number | null | undefined} magdec
 * @returns {number | null}
 */
export function parseMagDec(magdec) {
  if (Number.isFinite(magdec)) return magdec;
  if (typeof magdec !== 'string') return null;

  const clean = magdec.trim().toUpperCase();
  const match = clean.match(/^(\d+(?:\.\d+)?)\s*([EW])$/);
  if (match) {
    const val = Number(match[1]);
    return match[2] === 'W' ? -val : val;
  }

  const num = Number(clean);
  return Number.isFinite(num) ? num : null;
}

/**
 * Convert true wind direction to magnetic direction using East-positive declination.
 * "East is least, West is best": magnetic = true - eastDeclination.
 *
 * @param {number | null} dirTrue
 * @param {number | null} magdecEast
 * @returns {number | null}
 */
export function trueToMagnetic(dirTrue, magdecEast) {
  if (!Number.isFinite(dirTrue)) return null;
  const dec = Number.isFinite(magdecEast) ? magdecEast : 0;
  return ((Math.round(dirTrue - dec) % 360) + 360) % 360;
}

/**
 * Decode FAA/AWC surface code into a human-readable string.
 *
 * @param {string | null | undefined} code
 * @returns {string}
 */
export function decodeSurface(code) {
  if (!code || typeof code !== 'string') return 'Unknown';
  const clean = code.trim().toUpperCase();
  return SURFACE_MAP[clean] || clean;
}

/**
 * Parse dimension strings like "10801x150" or "3500X75" into numeric feet.
 *
 * @param {string | null | undefined} dim
 * @returns {{ lengthFt: number | null, widthFt: number | null }}
 */
export function parseRunwayDimensions(dim) {
  if (!dim || typeof dim !== 'string') return { lengthFt: null, widthFt: null };
  const match = dim.trim().match(/^(\d+)\s*[xX×]\s*(\d+)$/);
  if (!match) return { lengthFt: null, widthFt: null };
  return {
    lengthFt: Number(match[1]),
    widthFt: Number(match[2])
  };
}

/**
 * Format decimal latitude/longitude into aviation DMS format.
 *
 * @param {number | null | undefined} lat
 * @param {number | null | undefined} lon
 * @returns {string}
 */
export function formatDMS(lat, lon) {
  if (!Number.isFinite(lat) || !Number.isFinite(lon)) return 'Unknown';

  const fmt = (val, posHemi, negHemi) => {
    const hemi = val >= 0 ? posHemi : negHemi;
    const abs = Math.abs(val);
    const deg = Math.floor(abs);
    const minFull = (abs - deg) * 60;
    const min = Math.floor(minFull);
    const sec = Math.round((minFull - min) * 60);
    if (sec === 60) {
      return `${deg}°${String(min + 1).padStart(2, '0')}'00"${hemi}`;
    }
    return `${deg}°${String(min).padStart(2, '0')}'${String(sec).padStart(2, '0')}"${hemi}`;
  };

  return `${fmt(lat, 'N', 'S')}, ${fmt(lon, 'E', 'W')}`;
}

/**
 * Calculate Haversine distance (nautical miles) and initial true bearing (degrees).
 *
 * @param {number} lat1
 * @param {number} lon1
 * @param {number} lat2
 * @param {number} lon2
 * @returns {{ distanceNm: number, bearing: number }}
 */
export function distanceAndBearingNm(lat1, lon1, lat2, lon2) {
  const toRad = (d) => (d * Math.PI) / 180;
  const toDeg = (r) => (r * 180) / Math.PI;
  const R_NM = 3440.065;

  const phi1 = toRad(lat1);
  const phi2 = toRad(lat2);
  const dPhi = toRad(lat2 - lat1);
  const dLambda = toRad(lon2 - lon1);

  const a =
    Math.sin(dPhi / 2) ** 2 +
    Math.cos(phi1) * Math.cos(phi2) * Math.sin(dLambda / 2) ** 2;
  const c = 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a));
  const distanceNm = Number((R_NM * c).toFixed(1));

  const y = Math.sin(dLambda) * Math.cos(phi2);
  const x =
    Math.cos(phi1) * Math.sin(phi2) -
    Math.sin(phi1) * Math.cos(phi2) * Math.cos(dLambda);
  const bearing = ((Math.round(toDeg(Math.atan2(y, x))) % 360) + 360) % 360;

  return { distanceNm, bearing };
}

/**
 * Parse AWC airport `freqs` string or array into structured `{ label, freq }[]`.
 * Handles both `"TWR 128.2 GND 121.9"` and `"TWR;128.2;GND;121.9"` / `"TWR:128.2"`.
 *
 * @param {string | Array<string> | null | undefined} freqs
 * @returns {Array<{ label: string, freq: string }>}
 */
export function parseFrequencies(freqs) {
  if (!freqs) return [];
  const raw = Array.isArray(freqs) ? freqs.join(' ') : String(freqs);
  const cleaned = raw.replace(/[;|]+/g, ' ').trim();
  if (!cleaned || /^(-|N\/A|NONE)$/i.test(cleaned)) return [];

  const result = [];
  // Match pairs like "CTAF 122.8", "TWR/CTAF 118.6", or "LCL/P,118.6 ATIS,135.275"
  const regex = /([A-Z][A-Z0-9/\-]{1,12})[\s:,]+(\d{3}\.\d{1,3})/gi;
  let match;
  while ((match = regex.exec(cleaned)) !== null) {
    result.push({
      label: match[1].toUpperCase(),
      freq: match[2]
    });
  }

  if (result.length === 0 && cleaned.length > 0) {
    result.push({ label: 'INFO', freq: cleaned });
  }
  return result;
}

/**
 * Parse a runway end designator like "31", "01L", "19R", "36C" into a magnetic heading.
 *
 * @param {string} endId
 * @returns {number | null}
 */
function parseRunwayHeading(endId) {
  const match = endId.trim().toUpperCase().match(/^(\d{1,2})([LRC]?)$/);
  if (!match) return null;
  const num = Number(match[1]);
  if (num < 1 || num > 36) return null;
  return num * 10;
}

/**
 * Compute headwind and crosswind components for a runway heading and magnetic wind.
 * Positive crosswind = wind from the RIGHT; negative = wind from the LEFT.
 *
 * @param {number} runwayHeadingDeg
 * @param {number} windDirDeg
 * @param {number} windSpeedKt
 */
function computeWindComponents(runwayHeadingDeg, windDirDeg, windSpeedKt) {
  const diffRad = ((windDirDeg - runwayHeadingDeg) * Math.PI) / 180;
  const headwindKt = Math.round(windSpeedKt * Math.cos(diffRad));
  const crosswindKt = Math.round(windSpeedKt * Math.sin(diffRad));
  const crosswindAbsKt = Math.abs(crosswindKt);
  const crosswindSide = crosswindKt === 0 ? 'None' : crosswindKt > 0 ? 'Right' : 'Left';
  return { headwindKt, crosswindKt, crosswindAbsKt, crosswindSide };
}

/**
 * Analyze all airport runways against the current wind and magnetic variation.
 *
 * @param {Array<{ id?: string, dimension?: string, surface?: string, alignment?: number }> | null | undefined} runwaysRaw
 * @param {object | null} wind
 * @param {string | number | null | undefined} magdecStr
 */
export function analyzeRunways(runwaysRaw, wind, magdecStr) {
  const magdecEast = parseMagDec(magdecStr);
  const hasWindDir = wind && !wind.isCalm && !wind.isVariable && Number.isFinite(wind.dirTrue);
  const windDirMag = hasWindDir ? trueToMagnetic(wind.dirTrue, magdecEast) : null;

  const list = Array.isArray(runwaysRaw) ? runwaysRaw : [];
  const runways = [];
  const allFixedWingEnds = [];

  for (const rwy of list) {
    const id = String(rwy.id || '').trim().toUpperCase();
    if (!id) continue;

    const isHelipad = /^H\d*/i.test(id) || id.includes('/H');
    const { lengthFt, widthFt } = parseRunwayDimensions(rwy.dimension);
    const surfaceCode = String(rwy.surface || '').trim().toUpperCase();
    const surfacePlain = decodeSurface(surfaceCode);
    const isPaved = PAVED_SURFACES.has(surfaceCode);

    const endParts = id.split('/').map((s) => s.trim()).filter(Boolean);
    const ends = [];

    for (let i = 0; i < endParts.length; i++) {
      const endId = endParts[i];
      let headingMag = parseRunwayHeading(endId);

      // Use exact alignment if provided by upstream dataset for first end
      if (headingMag !== null && Number.isFinite(rwy.alignment) && i === 0) {
        headingMag = ((Math.round(rwy.alignment) % 360) + 360) % 360;
      } else if (headingMag !== null && Number.isFinite(rwy.alignment) && i === 1) {
        headingMag = ((Math.round(rwy.alignment + 180) % 360) + 360) % 360;
      }

      let windStats = {
        headwindKt: null,
        crosswindKt: null,
        crosswindAbsKt: null,
        crosswindSide: null,
        gustHeadwindKt: null,
        gustCrosswindAbsKt: null
      };

      if (!isHelipad && headingMag !== null && windDirMag !== null && Number.isFinite(wind.speedKt)) {
        const steady = computeWindComponents(headingMag, windDirMag, wind.speedKt);
        windStats = {
          ...steady,
          gustHeadwindKt: wind.gustKt
            ? computeWindComponents(headingMag, windDirMag, wind.gustKt).headwindKt
            : null,
          gustCrosswindAbsKt: wind.gustKt
            ? computeWindComponents(headingMag, windDirMag, wind.gustKt).crosswindAbsKt
            : null
        };
      }

      const endObj = {
        id: endId,
        runwayId: id,
        headingMag,
        lengthFt,
        widthFt,
        surfaceCode,
        surfacePlain,
        isPaved,
        isHelipad,
        ...windStats
      };

      ends.push(endObj);
      if (!isHelipad && headingMag !== null) {
        allFixedWingEnds.push(endObj);
      }
    }

    runways.push({
      id,
      dimension: rwy.dimension || null,
      lengthFt,
      widthFt,
      surfaceCode,
      surfacePlain,
      isPaved,
      isHelipad,
      ends
    });
  }

  // Pick favorable runway end
  let favorable = null;
  let favorableSummary = 'No fixed-wing runway data available';

  if (allFixedWingEnds.length > 0) {
    if (wind && wind.isCalm) {
      const sorted = [...allFixedWingEnds].sort(
        (a, b) =>
          Number(b.isPaved) - Number(a.isPaved) ||
          (b.lengthFt ?? 0) - (a.lengthFt ?? 0)
      );
      favorable = sorted[0];
      favorableSummary = `Calm winds — Runway ${favorable.id} (${favorable.lengthFt ? `${favorable.lengthFt.toLocaleString('en-US')} ft ` : ''}${favorable.surfacePlain})`;
    } else if (wind && wind.isVariable) {
      const sorted = [...allFixedWingEnds].sort(
        (a, b) =>
          Number(b.isPaved) - Number(a.isPaved) ||
          (b.lengthFt ?? 0) - (a.lengthFt ?? 0)
      );
      favorable = sorted[0];
      favorableSummary = `Variable winds (${wind.speedKt} kt) — Check local CTAF/ATIS; longest is Runway ${favorable.id}`;
    } else if (windDirMag !== null) {
      const sorted = [...allFixedWingEnds].sort(
        (a, b) =>
          (b.headwindKt ?? -999) - (a.headwindKt ?? -999) ||
          (a.crosswindAbsKt ?? 999) - (b.crosswindAbsKt ?? 999) ||
          Number(b.isPaved) - Number(a.isPaved) ||
          (b.lengthFt ?? 0) - (a.lengthFt ?? 0)
      );
      favorable = sorted[0];
      const hwLabel =
        favorable.headwindKt >= 0
          ? `${favorable.headwindKt} kt headwind`
          : `${Math.abs(favorable.headwindKt)} kt tailwind`;
      const xwLabel =
        favorable.crosswindAbsKt > 0
          ? `, ${favorable.crosswindAbsKt} kt ${favorable.crosswindSide.toLowerCase()} crosswind`
          : ', no crosswind';
      favorableSummary = `Runway ${favorable.id} favored (${hwLabel}${xwLabel})`;
    } else {
      const sorted = [...allFixedWingEnds].sort(
        (a, b) =>
          Number(b.isPaved) - Number(a.isPaved) ||
          (b.lengthFt ?? 0) - (a.lengthFt ?? 0)
      );
      favorable = sorted[0];
      favorableSummary = `Runway ${favorable.id} (${favorable.surfacePlain})`;
    }
  }

  return {
    magdecEast,
    windDirMag,
    runways,
    favorable,
    favorableSummary
  };
}
