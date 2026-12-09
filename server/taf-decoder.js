/**
 * Decode Aviation Weather Center (AWC) TAF JSON records into plain-English and
 * compact ESP32-ready forecast periods.
 */

import {
  decodeWeatherCodes,
  parseVisibility,
  decodeClouds,
  decodeWind,
  computeFlightRules
} from './metar-decoder.js';

function formatLocalHHMM(epochSec, timeZone) {
  if (!Number.isFinite(epochSec)) return '--:--';
  try {
    const str = new Intl.DateTimeFormat('en-US', {
      timeZone,
      hour: '2-digit',
      minute: '2-digit',
      hour12: false
    }).format(new Date(epochSec * 1000));
    return str.replace(/^24:/, '00:');
  } catch {
    return new Date(epochSec * 1000).toISOString().slice(11, 16);
  }
}

function formatWindShort(wind) {
  if (!wind) return '--';
  if (wind.isCalm) return 'Calm';
  const dir = wind.isVariable
    ? 'VRB'
    : wind.dirTrue !== null
      ? String(wind.dirTrue === 0 ? 360 : wind.dirTrue).padStart(3, '0')
      : '---';
  const gust = wind.gustKt ? `G${wind.gustKt}` : '';
  return `${dir}@${wind.speedKt}${gust}`;
}

function formatVisShort(vis) {
  if (!vis || vis.sm === null) return vis?.plain || '--';
  return vis.isPlus ? `${vis.sm}+SM` : `${vis.sm}SM`;
}

function formatCloudsShort(clouds) {
  if (!clouds || !Array.isArray(clouds.layers) || clouds.layers.length === 0) {
    return 'SKC';
  }
  return clouds.layers
    .slice(0, 2)
    .map((l) => {
      if (l.baseFt === null) return l.cover;
      const hundreds = String(Math.round(l.baseFt / 100)).padStart(3, '0');
      return `${l.cover}${hundreds}`;
    })
    .join(' ');
}

/**
 * Decode a raw AWC TAF object.
 *
 * @param {object | null | undefined} tafRaw
 * @param {string} [timeZone]
 * @param {{ isNearby?: boolean, icaoId?: string | null, distanceNm?: number, bearing?: number | null } | null} [sourceMeta]
 * @param {number} [nowMs]
 */
export function decodeTaf(tafRaw, timeZone = 'UTC', sourceMeta = null, nowMs = Date.now()) {
  if (!tafRaw || typeof tafRaw !== 'object') return null;

  const fcsts = Array.isArray(tafRaw.fcsts) ? tafRaw.fcsts : [];
  let selected = fcsts.filter((f) => Number.isFinite(f.timeTo) && f.timeTo * 1000 > nowMs - 15 * 60000);
  if (selected.length === 0 && fcsts.length > 0) {
    selected = fcsts.slice(-4);
  }
  selected = selected.slice(0, 6);

  const periods = selected.map((f) => {
    const change = f.probability
      ? `PROB${f.probability}`
      : (f.fcstChange ? String(f.fcstChange).toUpperCase() : 'INIT');

    const fromLocal = formatLocalHHMM(f.timeFrom, timeZone);
    const toLocal = formatLocalHHMM(f.timeTo, timeZone);
    const windowLabel = change === 'FM' ? `FM ${fromLocal}` : `${fromLocal}-${toLocal}`;
    const shortFrom = fromLocal.slice(0, 2);
    const shortTo = toLocal.slice(0, 2);
    const shortWindow = change === 'FM' ? `FM${fromLocal}` : `${shortFrom}-${shortTo}`;

    const wind = decodeWind(f.wdir, f.wspd, f.wgst, null);
    const visibility = parseVisibility(f.visib);
    const weather = decodeWeatherCodes(f.wxString);
    const clouds = decodeClouds(f.clouds, null);
    const flightRules = computeFlightRules(null, clouds.ceilingFt, visibility.sm);

    const windShort = formatWindShort(wind);
    const visShort = formatVisShort(visibility);
    const cloudsShort = formatCloudsShort(clouds);

    return {
      change,
      fromLocal,
      toLocal,
      windowLabel,
      shortWindow,
      wind,
      windShort,
      visibility,
      visShort,
      weather,
      clouds,
      cloudsShort,
      flightRules
    };
  });

  const validFromLocal = formatLocalHHMM(tafRaw.validTimeFrom, timeZone);
  const validToLocal = formatLocalHHMM(tafRaw.validTimeTo, timeZone);
  const issueTimeIso = tafRaw.issueTime || null;
  const issueLocal = issueTimeIso
    ? formatLocalHHMM(Math.floor(Date.parse(issueTimeIso) / 1000), timeZone)
    : '--:--';

  return {
    icaoId: String(tafRaw.icaoId || '').toUpperCase() || null,
    name: tafRaw.name || null,
    isNearby: Boolean(sourceMeta?.isNearby),
    distanceNm: sourceMeta?.distanceNm ?? 0,
    bearing: sourceMeta?.bearing ?? null,
    issueTimeIso,
    issueLocal,
    validFromIso: Number.isFinite(tafRaw.validTimeFrom)
      ? new Date(tafRaw.validTimeFrom * 1000).toISOString()
      : null,
    validToIso: Number.isFinite(tafRaw.validTimeTo)
      ? new Date(tafRaw.validTimeTo * 1000).toISOString()
      : null,
    validWindowLocal: `${validFromLocal}-${validToLocal}`,
    rawTAF: tafRaw.rawTAF || '',
    periods
  };
}
