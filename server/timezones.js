/**
 * US airport IANA timezone resolution and offset helpers.
 */

const SINGLE_TZ_STATES = {
  CT: 'America/New_York',
  DE: 'America/New_York',
  DC: 'America/New_York',
  GA: 'America/New_York',
  ME: 'America/New_York',
  MD: 'America/New_York',
  MA: 'America/New_York',
  NH: 'America/New_York',
  NJ: 'America/New_York',
  NY: 'America/New_York',
  NC: 'America/New_York',
  OH: 'America/New_York',
  PA: 'America/New_York',
  RI: 'America/New_York',
  SC: 'America/New_York',
  VT: 'America/New_York',
  VA: 'America/New_York',
  WV: 'America/New_York',

  AL: 'America/Chicago',
  AR: 'America/Chicago',
  IL: 'America/Chicago',
  IA: 'America/Chicago',
  LA: 'America/Chicago',
  MN: 'America/Chicago',
  MS: 'America/Chicago',
  MO: 'America/Chicago',
  OK: 'America/Chicago',
  WI: 'America/Chicago',

  AZ: 'America/Phoenix',
  CO: 'America/Denver',
  MT: 'America/Denver',
  NM: 'America/Denver',
  UT: 'America/Denver',
  WY: 'America/Denver',

  CA: 'America/Los_Angeles',
  WA: 'America/Los_Angeles',

  HI: 'Pacific/Honolulu',
  PR: 'America/Puerto_Rico',
  VI: 'America/St_Thomas',
  GU: 'Pacific/Guam',
  MP: 'Pacific/Saipan',
  AS: 'Pacific/Pago_Pago'
};

/**
 * Resolve an IANA timezone ID for a US state/territory and coordinates.
 * Handles split-timezone states using approximate geographic boundaries.
 *
 * @param {string | null | undefined} state
 * @param {number | null | undefined} lat
 * @param {number | null | undefined} lon
 * @returns {string}
 */
export function resolveUsTimezone(state, lat, lon) {
  const st = typeof state === 'string' ? state.trim().toUpperCase() : '';
  const hasCoords = Number.isFinite(lat) && Number.isFinite(lon);

  if (st && SINGLE_TZ_STATES[st]) {
    return SINGLE_TZ_STATES[st];
  }

  if (st && hasCoords) {
    switch (st) {
      case 'FL':
        // Apalachicola / Panhandle west of ~85.2W is Central
        return lon < -85.2 ? 'America/Chicago' : 'America/New_York';
      case 'TN':
        // Eastern TN roughly east of ~85.3W
        return lon > -85.3 ? 'America/New_York' : 'America/Chicago';
      case 'KY':
        // Western KY roughly west of ~85.9W
        return lon < -85.9 ? 'America/Chicago' : 'America/New_York';
      case 'IN':
        // NW Indiana near Chicago & SW corner near Evansville
        if (lon < -86.9 && (lat > 41.1 || lat < 38.3)) {
          return 'America/Chicago';
        }
        return 'America/Indiana/Indianapolis';
      case 'MI':
        // Western Upper Peninsula bordering WI
        return lon < -87.7 && lat > 45.2 ? 'America/Menominee' : 'America/Detroit';
      case 'TX':
        // El Paso / Hudspeth far west Texas
        return lon < -104.85 ? 'America/Denver' : 'America/Chicago';
      case 'ND':
        // SW North Dakota west of Missouri River / ~101.2W (south of ~47.4N)
        return lon < -101.2 && lat < 47.4 ? 'America/Denver' : 'America/Chicago';
      case 'SD':
        // Western half of South Dakota
        return lon < -100.3 ? 'America/Denver' : 'America/Chicago';
      case 'NE':
        // Western Nebraska Panhandle / ~100.5W
        return lon < -100.5 ? 'America/Denver' : 'America/Chicago';
      case 'KS':
        // Far western counties along CO border
        return lon < -101.5 ? 'America/Denver' : 'America/Chicago';
      case 'ID':
        // Northern Panhandle north of Salmon River (~45.5N)
        return lat > 45.5 ? 'America/Los_Angeles' : 'America/Boise';
      case 'OR':
        // Malheur County (Ontario) in far eastern OR
        return lon > -118.1 && lat < 44.5 ? 'America/Boise' : 'America/Los_Angeles';
      case 'NV':
        // West Wendover on UT border
        return lon > -114.3 && lat > 40.5 ? 'America/Denver' : 'America/Los_Angeles';
      case 'AK':
        // Aleutian Islands west of 169.5W
        return lon < -169.5 ? 'America/Adak' : 'America/Anchorage';
      default:
        break;
    }
  }

  // Fallback by state when coordinates are absent
  if (st === 'FL' || st === 'KY' || st === 'IN' || st === 'MI') return 'America/New_York';
  if (st === 'TN' || st === 'TX' || st === 'ND' || st === 'SD' || st === 'NE' || st === 'KS') {
    return 'America/Chicago';
  }
  if (st === 'ID') return 'America/Boise';
  if (st === 'OR' || st === 'NV') return 'America/Los_Angeles';
  if (st === 'AK') return 'America/Anchorage';

  // Longitude-band fallback for CONUS/AK/HI/PR
  if (hasCoords) {
    if (lon < -150) return lat < 30 ? 'Pacific/Honolulu' : 'America/Anchorage';
    if (lon < -115) return 'America/Los_Angeles';
    if (lon < -102) return 'America/Denver';
    if (lon < -86) return 'America/Chicago';
    if (lon < -68) return 'America/New_York';
    return 'America/Puerto_Rico';
  }

  return 'America/New_York';
}

/**
 * Compute short timezone abbreviation and UTC offset in seconds for a given IANA zone.
 *
 * @param {string} timeZone
 * @param {Date} [date]
 * @returns {{ timeZone: string, abbr: string, offsetSec: number }}
 */
export function getTimezoneInfo(timeZone, date = new Date()) {
  let abbr = 'UTC';
  try {
    const parts = new Intl.DateTimeFormat('en-US', {
      timeZone,
      timeZoneName: 'short'
    }).formatToParts(date);
    abbr = parts.find((p) => p.type === 'timeZoneName')?.value ?? 'UTC';
  } catch {
    abbr = 'UTC';
  }

  let offsetSec = 0;
  try {
    const utcParts = new Intl.DateTimeFormat('en-US', {
      timeZone: 'UTC',
      year: 'numeric',
      month: '2-digit',
      day: '2-digit',
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      hour12: false
    }).formatToParts(date);

    const tzParts = new Intl.DateTimeFormat('en-US', {
      timeZone,
      year: 'numeric',
      month: '2-digit',
      day: '2-digit',
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      hour12: false
    }).formatToParts(date);

    const toEpoch = (parts) => {
      const get = (t) => Number(parts.find((p) => p.type === t)?.value ?? 0);
      const hr = get('hour') === 24 ? 0 : get('hour');
      return Date.UTC(get('year'), get('month') - 1, get('day'), hr, get('minute'), get('second'));
    };

    offsetSec = Math.round((toEpoch(tzParts) - toEpoch(utcParts)) / 1000);
  } catch {
    offsetSec = 0;
  }

  return { timeZone, abbr, offsetSec };
}
