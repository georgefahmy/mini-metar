/**
 * Zero-dependency NOAA solar & civil twilight calculator for aviation operations.
 * Computes Sunrise, Sunset, Civil Dawn/Dusk (6° solar depression), Solar Noon,
 * and FAR 61.57 night currency bounds (sunset + 60m to sunrise - 60m).
 */

const DEG_TO_RAD = Math.PI / 180;
const RAD_TO_DEG = 180 / Math.PI;
const ZENITH_SUNRISE = 90.833;
const ZENITH_CIVIL = 96.0;

function getLocalYmd(date, timeZone) {
  const parts = new Intl.DateTimeFormat('en-US', {
    timeZone,
    year: 'numeric',
    month: '2-digit',
    day: '2-digit'
  }).formatToParts(date);
  const get = (t) => Number(parts.find((p) => p.type === t)?.value ?? 0);
  return { year: get('year'), month: get('month'), day: get('day') };
}

function formatHHMM(date, timeZone) {
  try {
    const str = new Intl.DateTimeFormat('en-US', {
      timeZone,
      hour: '2-digit',
      minute: '2-digit',
      hour12: false
    }).format(date);
    return str.replace(/^24:/, '00:');
  } catch {
    return date.toISOString().slice(11, 16);
  }
}

function formatEvent(utcMs, timeZone) {
  if (!Number.isFinite(utcMs)) return null;
  const d = new Date(utcMs);
  return {
    iso: d.toISOString(),
    localHHMM: formatHHMM(d, timeZone),
    zuluHHMM: `${String(d.getUTCHours()).padStart(2, '0')}${String(d.getUTCMinutes()).padStart(2, '0')}Z`
  };
}

function hhmmToDayPct(hhmm) {
  if (!hhmm || !hhmm.includes(':')) return null;
  const [h, m] = hhmm.split(':').map(Number);
  if (!Number.isFinite(h) || !Number.isFinite(m)) return null;
  return Number((((h * 60 + m) / 1440) * 100).toFixed(1));
}

function computeSolarDayEvents(lat, lon, year, month, day) {
  const dayStartUtcMs = Date.UTC(year, month - 1, day, 0, 0, 0);
  const jd = dayStartUtcMs / 86400000 + 2440587.5 + 0.5;
  const T = (jd - 2451545.0) / 36525.0;

  const L0 = (((280.46646 + T * (36000.76983 + 0.0003032 * T)) % 360) + 360) % 360;
  const M = 357.52911 + T * (35999.05029 - 0.0001537 * T);
  const e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T);

  const mRad = M * DEG_TO_RAD;
  const C =
    Math.sin(mRad) * (1.914602 - T * (0.004817 + 0.000014 * T)) +
    Math.sin(2 * mRad) * (0.019993 - 0.000101 * T) +
    Math.sin(3 * mRad) * 0.000289;

  const trueLong = L0 + C;
  const omega = 125.04 - 1934.136 * T;
  const lambda = trueLong - 0.00569 - 0.00478 * Math.sin(omega * DEG_TO_RAD);

  const eps0 = 23 + (26 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60) / 60;
  const eps = eps0 + 0.00256 * Math.cos(omega * DEG_TO_RAD);

  const decl = Math.asin(Math.sin(eps * DEG_TO_RAD) * Math.sin(lambda * DEG_TO_RAD));
  const y = Math.tan((eps * DEG_TO_RAD) / 2) ** 2;
  const l0Rad = L0 * DEG_TO_RAD;
  const eqTimeMin =
    4 *
    RAD_TO_DEG *
    (y * Math.sin(2 * l0Rad) -
      2 * e * Math.sin(mRad) +
      4 * e * y * Math.sin(mRad) * Math.cos(2 * l0Rad) -
      0.5 * y * y * Math.sin(4 * l0Rad) -
      1.25 * e * e * Math.sin(2 * mRad));

  const solarNoonMinUtc = 720 - 4 * lon - eqTimeMin;
  const latRad = lat * DEG_TO_RAD;

  const hourAngleDeg = (zenithDeg) => {
    const cosH =
      Math.cos(zenithDeg * DEG_TO_RAD) / (Math.cos(latRad) * Math.cos(decl)) -
      Math.tan(latRad) * Math.tan(decl);
    if (cosH > 1 || cosH < -1) return null;
    return Math.acos(cosH) * RAD_TO_DEG;
  };

  const haRise = hourAngleDeg(ZENITH_SUNRISE);
  const haCivil = hourAngleDeg(ZENITH_CIVIL);

  const toUtcMs = (minUtc) => (minUtc === null ? null : dayStartUtcMs + Math.round(minUtc * 60000));

  const solarNoonMs = toUtcMs(solarNoonMinUtc);
  const sunriseMs = haRise !== null ? toUtcMs(solarNoonMinUtc - 4 * haRise) : null;
  const sunsetMs = haRise !== null ? toUtcMs(solarNoonMinUtc + 4 * haRise) : null;
  const civilDawnMs = haCivil !== null ? toUtcMs(solarNoonMinUtc - 4 * haCivil) : null;
  const civilDuskMs = haCivil !== null ? toUtcMs(solarNoonMinUtc + 4 * haCivil) : null;

  return {
    civilDawnMs,
    sunriseMs,
    solarNoonMs,
    sunsetMs,
    civilDuskMs,
    nightCurrencyStartMs: sunsetMs !== null ? sunsetMs + 60 * 60000 : null,
    nightCurrencyEndMs: sunriseMs !== null ? sunriseMs - 60 * 60000 : null
  };
}

function formatMinutesDelta(min) {
  const m = Math.max(0, Math.round(min));
  const hrs = Math.floor(m / 60);
  const rem = m % 60;
  if (hrs > 0) return `in ${hrs}h ${rem}m`;
  return `in ${rem}m`;
}

/**
 * Compute Sunrise, Sunset, Civil Dawn/Dusk, Solar Noon, FAR 61.57 night currency bounds,
 * current solar phase, and 24-hour bar percentages for a coordinate and IANA timezone.
 *
 * @param {number | null | undefined} lat
 * @param {number | null | undefined} lon
 * @param {Date} [date]
 * @param {string} [timeZone]
 */
export function computeSolarTimes(lat, lon, date = new Date(), timeZone = 'UTC') {
  if (!Number.isFinite(lat) || !Number.isFinite(lon)) return null;

  const { year, month, day } = getLocalYmd(date, timeZone);
  const today = computeSolarDayEvents(lat, lon, year, month, day);
  const nowMs = date.getTime();

  const daylightMin =
    today.sunriseMs !== null && today.sunsetMs !== null
      ? Math.round((today.sunsetMs - today.sunriseMs) / 60000)
      : null;
  const daylightText =
    daylightMin !== null
      ? `${Math.floor(daylightMin / 60)}h ${String(daylightMin % 60).padStart(2, '0')}m`
      : 'Polar';

  let phase = 'NIGHT';
  if (today.civilDawnMs !== null && today.sunriseMs !== null && nowMs >= today.civilDawnMs && nowMs < today.sunriseMs) {
    phase = 'CIVIL DAWN';
  } else if (today.sunriseMs !== null && today.sunsetMs !== null && nowMs >= today.sunriseMs && nowMs < today.sunsetMs) {
    phase = 'DAYLIGHT';
  } else if (today.sunsetMs !== null && today.civilDuskMs !== null && nowMs >= today.sunsetMs && nowMs < today.civilDuskMs) {
    phase = 'CIVIL DUSK';
  }

  const timeline = [
    { label: 'Civil Dawn', ms: today.civilDawnMs },
    { label: 'Sunrise', ms: today.sunriseMs },
    { label: 'Solar Noon', ms: today.solarNoonMs },
    { label: 'Sunset', ms: today.sunsetMs },
    { label: 'Civil Dusk', ms: today.civilDuskMs }
  ];

  let next = timeline.find((item) => item.ms !== null && item.ms > nowMs) || null;
  if (!next) {
    const nextDate = new Date(Date.UTC(year, month - 1, day + 1, 12, 0, 0));
    const tomorrow = computeSolarDayEvents(
      lat,
      lon,
      nextDate.getUTCFullYear(),
      nextDate.getUTCMonth() + 1,
      nextDate.getUTCDate()
    );
    if (tomorrow.civilDawnMs !== null) {
      next = { label: 'Civil Dawn', ms: tomorrow.civilDawnMs };
    }
  }

  const inMinutes = next ? Math.max(0, Math.round((next.ms - nowMs) / 60000)) : null;
  const nextEvent = next
    ? {
        label: next.label,
        inMinutes,
        text: `${next.label} ${formatMinutesDelta(inMinutes)}`
      }
    : null;

  const civilDawn = formatEvent(today.civilDawnMs, timeZone);
  const sunrise = formatEvent(today.sunriseMs, timeZone);
  const solarNoon = formatEvent(today.solarNoonMs, timeZone);
  const sunset = formatEvent(today.sunsetMs, timeZone);
  const civilDusk = formatEvent(today.civilDuskMs, timeZone);
  const nightCurrencyStart = formatEvent(today.nightCurrencyStartMs, timeZone);
  const nightCurrencyEnd = formatEvent(today.nightCurrencyEndMs, timeZone);

  return {
    dateLocal: `${year}-${String(month).padStart(2, '0')}-${String(day).padStart(2, '0')}`,
    phase,
    nextEvent,
    daylightMin,
    daylightText,
    civilDawn,
    sunrise,
    solarNoon,
    sunset,
    civilDusk,
    nightCurrencyStart,
    nightCurrencyEnd,
    bar: {
      nowPct: hhmmToDayPct(formatHHMM(date, timeZone)),
      civilDawnPct: hhmmToDayPct(civilDawn?.localHHMM),
      sunrisePct: hhmmToDayPct(sunrise?.localHHMM),
      sunsetPct: hhmmToDayPct(sunset?.localHHMM),
      civilDuskPct: hhmmToDayPct(civilDusk?.localHHMM)
    }
  };
}
