/**
 * Aviation Weather Center (FAA/NOAA) client, caching, station resolution,
 * nearest-METAR fallback, demo fixtures, and compact ESP32 serialization.
 */

import { resolveUsTimezone, getTimezoneInfo } from './timezones.js';
import { decodeMetar } from './metar-decoder.js';
import { analyzeRunways, distanceAndBearingNm, formatDMS, parseFrequencies } from './runway-calc.js';
import { decodeTaf } from './taf-decoder.js';
import { computeSolarTimes } from './solar.js';
import { getNearbyTfrs } from './tfr.js';
import { lookupFallbackFrequencies } from './frequencies.js';

const AWC_BASE = 'https://aviationweather.gov/api/data';
const USER_AGENT = 'mini-metar/1.0 (+https://metar.n890gf.com)';
const METAR_TTL_MS = 60 * 1000;
const METAR_SWR_MS = 5 * 60 * 1000;
const METAR_STALE_MAX_MS = 30 * 60 * 1000;
const TAF_TTL_MS = 5 * 60 * 1000;
const TAF_SWR_MS = 15 * 60 * 1000;
const TAF_STALE_MAX_MS = 30 * 60 * 1000;
const AIRPORT_TTL_MS = 24 * 60 * 60 * 1000;
const AIRPORT_STALE_MAX_MS = 7 * 24 * 60 * 60 * 1000;
const METERS_TO_FEET = 3.280839895;

const metarCache = new Map();
const tafCache = new Map();
const airportCache = new Map();
const swrInflight = new Map();

const QUICK_US_AIRPORTS = [
  { id: 'KPAO', faaId: 'PAO', name: 'Palo Alto', state: 'CA' },
  { id: 'KSFO', faaId: 'SFO', name: 'San Francisco Intl', state: 'CA' },
  { id: 'KSJC', faaId: 'SJC', name: 'Norman Y Mineta San Jose Intl', state: 'CA' },
  { id: 'KOAK', faaId: 'OAK', name: 'San Francisco Bay Oakland Intl', state: 'CA' },
  { id: 'KSQL', faaId: 'SQL', name: 'San Carlos', state: 'CA' },
  { id: 'KHWD', faaId: 'HWD', name: 'Hayward Executive', state: 'CA' },
  { id: 'KLAX', faaId: 'LAX', name: 'Los Angeles Intl', state: 'CA' },
  { id: 'KSAN', faaId: 'SAN', name: 'San Diego Intl', state: 'CA' },
  { id: 'KDEN', faaId: 'DEN', name: 'Denver Intl', state: 'CO' },
  { id: 'KBJC', faaId: 'BJC', name: 'Rocky Mountain Metropolitan', state: 'CO' },
  { id: 'KASE', faaId: 'ASE', name: 'Aspen-Pitkin Co/Sardy Fld', state: 'CO' },
  { id: 'KJFK', faaId: 'JFK', name: 'John F Kennedy Intl', state: 'NY' },
  { id: 'KLGA', faaId: 'LGA', name: 'LaGuardia', state: 'NY' },
  { id: 'KORD', faaId: 'ORD', name: "Chicago O'Hare Intl", state: 'IL' },
  { id: 'KOSH', faaId: 'OSH', name: 'Wittman Regional', state: 'WI' },
  { id: 'KSEA', faaId: 'SEA', name: 'Seattle-Tacoma Intl', state: 'WA' },
  { id: 'KBFI', faaId: 'BFI', name: 'Boeing Fld/King Co Intl', state: 'WA' },
  { id: 'KATL', faaId: 'ATL', name: 'Hartsfield-Jackson Atlanta Intl', state: 'GA' },
  { id: 'KDFW', faaId: 'DFW', name: 'Dallas/Fort Worth Intl', state: 'TX' },
  { id: 'KAUS', faaId: 'AUS', name: 'Austin-Bergstrom Intl', state: 'TX' },
  { id: 'KMIA', faaId: 'MIA', name: 'Miami Intl', state: 'FL' },
  { id: 'KBOS', faaId: 'BOS', name: 'Gen Edward Lawrence Logan Intl', state: 'MA' },
  { id: 'KPHX', faaId: 'PHX', name: 'Phoenix Sky Harbor Intl', state: 'AZ' },
  { id: 'KLAS', faaId: 'LAS', name: 'Harry Reid Intl', state: 'NV' },
  { id: 'PANC', faaId: 'ANC', name: 'Ted Stevens Anchorage Intl', state: 'AK' },
  { id: 'PHNL', faaId: 'HNL', name: 'Daniel K Inouye Intl', state: 'HI' },
  { id: 'TJSJ', faaId: 'SJU', name: 'Luis Munoz Marin Intl', state: 'PR' },
  { id: '0O4', faaId: '0O4', name: 'Corning Municipal', state: 'CA' }
];

const DEMO_STATIONS = {
  KPAO: {
    airport: {
      id: 'KPAO',
      icaoId: 'KPAO',
      faaId: 'PAO',
      iataId: null,
      name: 'Palo Alto',
      state: 'CA',
      country: 'US',
      type: 'SMALL_AIRPORT',
      lat: 37.4611,
      lon: -122.115,
      elev: 2,
      magdec: '13E',
      freqs: 'TWR 118.6 GND 125.0 ATIS 135.275',
      runways: [
        { id: '13/31', dimension: '2443x70', surface: 'ASP' }
      ]
    },
    metar: {
      icaoId: 'KPAO',
      metarType: 'METAR',
      temp: 19,
      dewp: 11,
      wdir: 320,
      wspd: 11,
      wgst: 17,
      visib: '10+',
      altim: 1017.3,
      wxString: '',
      rawOb: 'KPAO 032347Z 32011G17KT 10SM FEW035 SCT120 19/11 A3004 RMK AO2',
      lat: 37.4611,
      lon: -122.115,
      elev: 2,
      clouds: [
        { cover: 'FEW', base: 3500 },
        { cover: 'SCT', base: 12000 }
      ],
      fltCat: 'VFR'
    }
  },
  KDEN: {
    airport: {
      id: 'KDEN',
      icaoId: 'KDEN',
      faaId: 'DEN',
      iataId: 'DEN',
      name: 'Denver Intl',
      state: 'CO',
      country: 'US',
      type: 'LARGE_AIRPORT',
      lat: 39.8617,
      lon: -104.6732,
      elev: 1656,
      magdec: '8E',
      freqs: 'ATIS 125.6 TWR 132.35 GND 121.85',
      runways: [
        { id: '16R/34L', dimension: '16000x200', surface: 'CON' },
        { id: '16L/34R', dimension: '12000x150', surface: 'CON' },
        { id: '17R/35L', dimension: '12000x150', surface: 'CON' },
        { id: '07/25', dimension: '12000x150', surface: 'CON' }
      ]
    },
    metar: {
      icaoId: 'KDEN',
      metarType: 'METAR',
      temp: 28,
      dewp: 2,
      wdir: 210,
      wspd: 14,
      wgst: 22,
      visib: '10+',
      altim: 1009.8,
      wxString: '',
      rawOb: 'KDEN 032353Z 21014G22KT 10SM FEW090 SCT150 28/02 A2982 RMK AO2',
      lat: 39.8617,
      lon: -104.6732,
      elev: 1656,
      clouds: [
        { cover: 'FEW', base: 9000 },
        { cover: 'SCT', base: 15000 }
      ],
      fltCat: 'VFR'
    }
  },
  KJFK: {
    airport: {
      id: 'KJFK',
      icaoId: 'KJFK',
      faaId: 'JFK',
      iataId: 'JFK',
      name: 'John F Kennedy Intl',
      state: 'NY',
      country: 'US',
      type: 'LARGE_AIRPORT',
      lat: 40.6399,
      lon: -73.7787,
      elev: 4,
      magdec: '13W',
      freqs: 'ATIS 128.725 TWR 119.1 GND 121.9',
      runways: [
        { id: '04L/22R', dimension: '12079x200', surface: 'ASP' },
        { id: '04R/22L', dimension: '8400x200', surface: 'ASP' },
        { id: '13L/31R', dimension: '10000x150', surface: 'ASP' },
        { id: '13R/31L', dimension: '14511x200', surface: 'CON' }
      ]
    },
    metar: {
      icaoId: 'KJFK',
      metarType: 'SPECI',
      temp: 8,
      dewp: 7,
      wdir: 60,
      wspd: 16,
      wgst: 24,
      visib: 2,
      altim: 1004.7,
      wxString: '-RA BR',
      rawOb: 'KJFK 032351Z 06016G24KT 2SM -RA BR BKN008 OVC015 08/07 A2967 RMK AO2',
      lat: 40.6399,
      lon: -73.7787,
      elev: 4,
      clouds: [
        { cover: 'BKN', base: 800 },
        { cover: 'OVC', base: 1500 }
      ],
      fltCat: 'IFR'
    }
  }
};

const NEGATIVE_CACHE_SENTINEL = Symbol('NO_DATA');

function getCached(cache, key) {
  const entry = cache.get(key);
  if (!entry) return null;
  if (Date.now() > entry.expiresAt) {
    return null;
  }
  return entry.data;
}

function getStaleCached(cache, key, maxStaleMs) {
  const entry = cache.get(key);
  if (!entry) return null;
  if (Date.now() > entry.expiresAt + maxStaleMs) {
    cache.delete(key);
    return null;
  }
  return entry.data;
}

function getSwrCached(cache, key, swrMs) {
  const entry = cache.get(key);
  if (!entry) return null;
  if (Date.now() > entry.expiresAt + swrMs) {
    return null;
  }
  return entry.data;
}

function scheduleSwr(key, fn) {
  if (swrInflight.has(key)) return;
  const p = Promise.resolve()
    .then(fn)
    .catch(() => {})
    .finally(() => {
      swrInflight.delete(key);
    });
  swrInflight.set(key, p);
}

function setCached(cache, key, data, ttlMs) {
  cache.set(key, { data, expiresAt: Date.now() + ttlMs });
}

/**
 * Fetch JSON from AWC Data API with 1 automatic retry for transient upstream errors.
 *
 * @param {string} pathAndQuery
 * @returns {Promise<Array<any>>}
 */
async function fetchAwcJson(pathAndQuery) {
  const url = `${AWC_BASE}${pathAndQuery}`;
  let lastErr = null;

  for (let attempt = 0; attempt < 2; attempt++) {
    try {
      const res = await fetch(url, {
        headers: {
          'User-Agent': USER_AGENT,
          Accept: 'application/json'
        },
        signal: AbortSignal.timeout(4000)
      });

      if (res.status === 204 || res.status === 404) {
        return [];
      }
      if (res.status >= 500) {
        throw new Error(`AWC API error ${res.status} for ${pathAndQuery}`);
      }
      if (!res.ok) {
        const err = new Error(`AWC API error ${res.status} for ${pathAndQuery}`);
        err.noRetry = true;
        throw err;
      }

      const text = await res.text();
      if (!text || !text.trim()) {
        return [];
      }

      const parsed = JSON.parse(text);
      return Array.isArray(parsed) ? parsed : [parsed];
    } catch (err) {
      lastErr = err;
      if (err?.noRetry || attempt === 1) break;
      await new Promise((resolve) => setTimeout(resolve, 400));
    }
  }

  throw lastErr;
}

/**
 * Normalize an airport code query (3–4 alphanumeric chars).
 *
 * @param {string} rawQuery
 * @returns {string}
 */
export function normalizeAirportQuery(rawQuery) {
  if (typeof rawQuery !== 'string') return '';
  return rawQuery.trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
}

/**
 * Pick the best US airport match from an array of AWC airport records.
 */
function pickBestAirportMatch(records, query) {
  if (!Array.isArray(records) || records.length === 0) return null;

  const candidates = [`K${query}`, query, `P${query}`, `T${query}`];
  const score = (rec) => {
    const isUs = rec.country === 'US' || ['PR', 'VI', 'GU', 'AS', 'MP'].includes(rec.state);
    const id = String(rec.icaoId || rec.id || '').toUpperCase();
    const faa = String(rec.faaId || '').toUpperCase();
    const iata = String(rec.iataId || '').toUpperCase();

    let s = isUs ? 100 : 0;
    if (id === query) s += 50;
    else if (id === `K${query}`) s += 45;
    else if (candidates.includes(id)) s += 35;
    if (faa === query) s += 30;
    if (iata === query) s += 15;
    if (Array.isArray(rec.runways) && rec.runways.length > 0) s += 10;
    return s;
  };

  return [...records].sort((a, b) => score(b) - score(a))[0];
}

/**
 * Resolve airport metadata for any US airport code (ICAO or 3/4-char FAA ID).
 */
async function resolveAirport(query) {
  const cached = getCached(airportCache, query);
  if (cached) return { airport: cached, cached: true, stale: false };

  let idsParam = query;
  if (query.length === 3 && /^[A-Z]{3}$/.test(query)) {
    idsParam = `${query},K${query},P${query},T${query}`;
  } else if (query.length === 3) {
    idsParam = `${query},K${query}`;
  }

  try {
    const records = await fetchAwcJson(`/airport?ids=${encodeURIComponent(idsParam)}&format=json`);
    const best = pickBestAirportMatch(records, query);
    if (best) {
      setCached(airportCache, query, best, AIRPORT_TTL_MS);
      const primaryId = String(best.icaoId || best.id || query).toUpperCase();
      setCached(airportCache, primaryId, best, AIRPORT_TTL_MS);
      return { airport: best, cached: false, stale: false };
    }
    return { airport: null, cached: false, stale: false };
  } catch (err) {
    const stale = getStaleCached(airportCache, query, AIRPORT_STALE_MAX_MS);
    if (stale) {
      return { airport: stale, cached: true, stale: true };
    }
    throw err;
  }
}

async function fetchLiveMetarByIds(idsList, key) {
  const records = await fetchAwcJson(`/metar?ids=${encodeURIComponent(key)}&format=json`);
  if (records.length > 0) {
    // Sort most recent obsTime first
    records.sort((a, b) => (b.obsTime ?? 0) - (a.obsTime ?? 0));
    const latest = records[0];
    setCached(metarCache, key, latest, METAR_TTL_MS);
    if (latest.icaoId) {
      setCached(metarCache, String(latest.icaoId).toUpperCase(), latest, METAR_TTL_MS);
    }
    return { metar: latest, cached: false, stale: false };
  }

  setCached(metarCache, key, NEGATIVE_CACHE_SENTINEL, METAR_TTL_MS);
  return { metar: null, cached: false, stale: false };
}

/**
 * Fetch METAR for an exact ID (or candidate IDs) with 60s caching, 5m SWR, and 30m stale fallback.
 */
async function fetchMetarByIds(idsList) {
  const key = idsList.join(',');
  const cached = getCached(metarCache, key);
  if (cached === NEGATIVE_CACHE_SENTINEL) return { metar: null, cached: true, stale: false };
  if (cached) return { metar: cached, cached: true, stale: false };

  const swr = getSwrCached(metarCache, key, METAR_SWR_MS);
  if (swr) {
    scheduleSwr(`metar:${key}`, () => fetchLiveMetarByIds(idsList, key));
    if (swr === NEGATIVE_CACHE_SENTINEL) return { metar: null, cached: true, stale: true };
    return { metar: swr, cached: true, stale: true };
  }

  try {
    return await fetchLiveMetarByIds(idsList, key);
  } catch (err) {
    const stale = getStaleCached(metarCache, key, METAR_STALE_MAX_MS);
    if (stale === NEGATIVE_CACHE_SENTINEL) {
      return { metar: null, cached: true, stale: true };
    }
    if (stale) {
      return { metar: stale, cached: true, stale: true };
    }
    throw err;
  }
}

async function fetchLiveNearestMetarRecords(bbox, cacheKey) {
  const records = await fetchAwcJson(`/metar?bbox=${bbox}&format=json`);
  if (records.length > 0) {
    setCached(metarCache, cacheKey, records, METAR_TTL_MS);
  }
  return records;
}

/**
 * Fetch nearest METAR via AWC bbox (minLat,minLon,maxLat,maxLon) when airport has no on-field report.
 */
async function fetchNearestMetar(lat, lon) {
  if (!Number.isFinite(lat) || !Number.isFinite(lon)) return null;

  const delta = 0.6;
  const minLat = (lat - delta).toFixed(4);
  const minLon = (lon - delta).toFixed(4);
  const maxLat = (lat + delta).toFixed(4);
  const maxLon = (lon + delta).toFixed(4);

  const bbox = `${minLat},${minLon},${maxLat},${maxLon}`;
  const cacheKey = `BBOX:${bbox}`;
  let records = getCached(metarCache, cacheKey);

  if (!records) {
    records = getSwrCached(metarCache, cacheKey, METAR_SWR_MS);
    if (records) {
      scheduleSwr(`metar-bbox:${cacheKey}`, () => fetchLiveNearestMetarRecords(bbox, cacheKey));
    }
  }

  if (!records) {
    try {
      records = await fetchLiveNearestMetarRecords(bbox, cacheKey);
    } catch (err) {
      records = getStaleCached(metarCache, cacheKey, METAR_STALE_MAX_MS);
      if (!records) throw err;
    }
  }

  if (records.length === 0) return null;

  let best = null;
  for (const rec of records) {
    if (!Number.isFinite(rec.lat) || !Number.isFinite(rec.lon)) continue;
    const { distanceNm, bearing } = distanceAndBearingNm(lat, lon, rec.lat, rec.lon);
    if (!best || distanceNm < best.distanceNm) {
      best = { metar: rec, distanceNm, bearing };
    }
  }
  return best;
}

async function fetchLiveTafByIds(idsList, key) {
  const records = await fetchAwcJson(`/taf?ids=${encodeURIComponent(key)}&format=json`);
  if (records.length > 0) {
    records.sort((a, b) => (b.validTimeFrom ?? 0) - (a.validTimeFrom ?? 0));
    const latest = records[0];
    setCached(tafCache, key, latest, TAF_TTL_MS);
    return { taf: latest, cached: false, stale: false };
  }
  setCached(tafCache, key, NEGATIVE_CACHE_SENTINEL, TAF_TTL_MS);
  return { taf: null, cached: false, stale: false };
}

/**
 * Fetch TAF for candidate station IDs with 5m caching, 15m SWR, and 30m stale fallback.
 */
async function fetchTafByIds(idsList) {
  const key = idsList.join(',');
  const cached = getCached(tafCache, key);
  if (cached === NEGATIVE_CACHE_SENTINEL) return { taf: null, cached: true, stale: false };
  if (cached) return { taf: cached, cached: true, stale: false };

  const swr = getSwrCached(tafCache, key, TAF_SWR_MS);
  if (swr) {
    scheduleSwr(`taf:${key}`, () => fetchLiveTafByIds(idsList, key));
    if (swr === NEGATIVE_CACHE_SENTINEL) return { taf: null, cached: true, stale: true };
    return { taf: swr, cached: true, stale: true };
  }

  try {
    return await fetchLiveTafByIds(idsList, key);
  } catch (err) {
    const stale = getStaleCached(tafCache, key, TAF_STALE_MAX_MS);
    if (stale === NEGATIVE_CACHE_SENTINEL) {
      return { taf: null, cached: true, stale: true };
    }
    if (stale) {
      return { taf: stale, cached: true, stale: true };
    }
    throw err;
  }
}

async function fetchLiveNearestTafRecords(bbox, cacheKey) {
  const records = await fetchAwcJson(`/taf?bbox=${bbox}&format=json`);
  if (records.length > 0) {
    setCached(tafCache, cacheKey, records, TAF_TTL_MS);
  }
  return records;
}

/**
 * Fetch nearest TAF via AWC bbox when airport has no on-field TAF.
 */
async function fetchNearestTaf(lat, lon) {
  if (!Number.isFinite(lat) || !Number.isFinite(lon)) return null;

  const delta = 0.65;
  const minLat = (lat - delta).toFixed(4);
  const minLon = (lon - delta).toFixed(4);
  const maxLat = (lat + delta).toFixed(4);
  const maxLon = (lon + delta).toFixed(4);

  const bbox = `${minLat},${minLon},${maxLat},${maxLon}`;
  const cacheKey = `TAF_BBOX:${bbox}`;
  let records = getCached(tafCache, cacheKey);

  if (!records) {
    records = getSwrCached(tafCache, cacheKey, TAF_SWR_MS);
    if (records) {
      scheduleSwr(`taf-bbox:${cacheKey}`, () => fetchLiveNearestTafRecords(bbox, cacheKey));
    }
  }

  if (!records) {
    try {
      records = await fetchLiveNearestTafRecords(bbox, cacheKey);
    } catch (err) {
      records = getStaleCached(tafCache, cacheKey, TAF_STALE_MAX_MS);
      if (!records) throw err;
    }
  }

  if (!Array.isArray(records) || records.length === 0) return null;

  let best = null;
  for (const rec of records) {
    if (!Number.isFinite(rec.lat) || !Number.isFinite(rec.lon)) continue;
    const { distanceNm, bearing } = distanceAndBearingNm(lat, lon, rec.lat, rec.lon);
    if (!best || distanceNm < best.distanceNm) {
      best = { taf: rec, distanceNm, bearing };
    }
  }
  return best;
}

function buildDemoTaf(airport, nowSec) {
  const id = String(airport.icaoId || airport.id || 'KSFO').toUpperCase();
  const baseHour = Math.floor(nowSec / 3600) * 3600;
  return {
    icaoId: id === 'KPAO' ? 'KSFO' : id,
    name: id === 'KPAO' ? 'San Francisco Intl' : airport.name,
    issueTime: new Date(baseHour * 1000).toISOString(),
    validTimeFrom: baseHour,
    validTimeTo: baseHour + 24 * 3600,
    rawTAF: `TAF ${id === 'KPAO' ? 'KSFO' : id} DEMO 33010KT P6SM SCT035 FM0400 31008KT P6SM FEW025 FM1000 VRB04KT 5SM BR BKN012`,
    fcsts: [
      {
        timeFrom: baseHour,
        timeTo: baseHour + 4 * 3600,
        fcstChange: null,
        wdir: 330,
        wspd: 10,
        wgst: 16,
        visib: '6+',
        wxString: null,
        clouds: [{ cover: 'SCT', base: 3500 }]
      },
      {
        timeFrom: baseHour + 4 * 3600,
        timeTo: baseHour + 10 * 3600,
        fcstChange: 'FM',
        wdir: 310,
        wspd: 8,
        wgst: null,
        visib: '6+',
        wxString: null,
        clouds: [{ cover: 'FEW', base: 2500 }]
      },
      {
        timeFrom: baseHour + 10 * 3600,
        timeTo: baseHour + 18 * 3600,
        fcstChange: 'FM',
        wdir: 'VRB',
        wspd: 4,
        wgst: null,
        visib: 5,
        wxString: 'BR',
        clouds: [{ cover: 'BKN', base: 1200 }]
      },
      {
        timeFrom: baseHour + 18 * 3600,
        timeTo: baseHour + 24 * 3600,
        fcstChange: 'FM',
        wdir: 290,
        wspd: 11,
        wgst: null,
        visib: '6+',
        wxString: null,
        clouds: [{ cover: 'SKC', base: null }]
      }
    ]
  };
}

/**
 * Build unified station payload from airport + METAR + TAF + TFR + Solar records.
 */
function buildStationResponse(airportRaw, metarRaw, metarSource, cached, stale = false, extras = {}) {
  const lat = airportRaw?.lat ?? metarRaw?.lat ?? null;
  const lon = airportRaw?.lon ?? metarRaw?.lon ?? null;
  const state = airportRaw?.state || null;

  // AWC `elev` is in meters for both airport and metar endpoints
  const elevMeters = Number.isFinite(airportRaw?.elev)
    ? airportRaw.elev
    : Number.isFinite(metarRaw?.elev)
      ? metarRaw.elev
      : null;
  const elevFt = elevMeters !== null ? Math.round(elevMeters * METERS_TO_FEET) : null;

  const timeZone = resolveUsTimezone(state, lat, lon);
  const now = new Date();
  const tzInfo = getTimezoneInfo(timeZone, now);

  const decodedMetar = decodeMetar(metarRaw, elevFt);
  const runwayAnalysis = analyzeRunways(
    airportRaw?.runways || [],
    decodedMetar?.wind || null,
    airportRaw?.magdec || null
  );

  const icaoId = String(
    airportRaw?.icaoId || airportRaw?.id || metarRaw?.icaoId || ''
  ).toUpperCase();
  const faaId = airportRaw?.faaId && airportRaw.faaId !== '-'
    ? String(airportRaw.faaId).toUpperCase()
    : null;
  const iataId = airportRaw?.iataId && airportRaw.iataId !== '-'
    ? String(airportRaw.iataId).toUpperCase()
    : null;
  const rawName = airportRaw?.name || metarRaw?.name || '';
  const displayId = icaoId || faaId || 'UNKNOWN';
  const solar = extras.solar ?? computeSolarTimes(lat, lon, now, tzInfo.timeZone);

  let frequencies = parseFrequencies(airportRaw?.freqs);
  if (frequencies.length === 0) {
    frequencies = lookupFallbackFrequencies([icaoId, displayId, faaId]);
  }

  return {
    airport: {
      displayId,
      icaoId: icaoId || null,
      faaId,
      iataId,
      name: rawName.trim() || displayId,
      state,
      country: airportRaw?.country || 'US',
      type: airportRaw?.type || null,
      lat,
      lon,
      dms: formatDMS(lat, lon),
      elevationFt: elevFt,
      elevationM: elevMeters !== null ? Math.round(elevMeters) : null,
      magdec: airportRaw?.magdec || null,
      magdecEast: runwayAnalysis.magdecEast,
      frequencies
    },
    time: {
      ...tzInfo,
      serverUtcIso: now.toISOString()
    },
    metar: decodedMetar,
    metarSource,
    windDirMag: runwayAnalysis.windDirMag,
    runways: runwayAnalysis.runways,
    favorable: runwayAnalysis.favorable,
    favorableSummary: runwayAnalysis.favorableSummary,
    taf: extras.taf ?? null,
    tfrs: extras.tfrs ?? null,
    solar,
    cached,
    stale
  };
}

/**
 * Retrieve complete station data (or demo fixture when `demo === true`).
 *
 * @param {string} rawId
 * @param {{ demo?: boolean }} [options]
 */
export async function getStationData(rawId, options = {}) {
  const query = normalizeAirportQuery(rawId || 'KPAO');
  if (!query || query.length < 3 || query.length > 4) {
    const err = new Error('Please enter a valid 3- or 4-character US airport identifier (e.g. KPAO, SFO, 0O4).');
    err.statusCode = 400;
    throw err;
  }

  if (options.demo) {
    const demoKey =
      DEMO_STATIONS[query]
        ? query
        : DEMO_STATIONS[`K${query}`]
          ? `K${query}`
          : 'KPAO';
    const fixture = DEMO_STATIONS[demoKey];
    const nowEpoch = Math.floor(Date.now() / 1000) - 9 * 60;
    const metarCopy = { ...fixture.metar, obsTime: nowEpoch };
    const tz = resolveUsTimezone(fixture.airport.state, fixture.airport.lat, fixture.airport.lon);
    const demoTafRaw = buildDemoTaf(fixture.airport, nowEpoch);
    const demoTaf = decodeTaf(demoTafRaw, tz, {
      isNearby: demoTafRaw.icaoId !== fixture.airport.id,
      icaoId: demoTafRaw.icaoId,
      distanceNm: demoTafRaw.icaoId !== fixture.airport.id ? 9.8 : 0,
      bearing: demoTafRaw.icaoId !== fixture.airport.id ? 309 : null
    });
    const demoTfrs = await getNearbyTfrs(fixture.airport.lat, fixture.airport.lon, fixture.airport.state, {
      demo: true
    });
    const result = buildStationResponse(
      fixture.airport,
      metarCopy,
      { isNearby: false, icaoId: fixture.metar.icaoId, distanceNm: 0, bearing: null },
      false,
      false,
      { taf: demoTaf, tfrs: demoTfrs }
    );
    result.demo = true;
    return result;
  }

  const { airport: airportRaw, cached: airportCached, stale: airportStale } = await resolveAirport(query);

  const candidateIds = [];
  if (airportRaw?.icaoId) candidateIds.push(String(airportRaw.icaoId).toUpperCase());
  if (airportRaw?.id) candidateIds.push(String(airportRaw.id).toUpperCase());
  if (airportRaw?.faaId && /^[A-Z]{3}$/.test(airportRaw.faaId)) {
    candidateIds.push(`K${String(airportRaw.faaId).toUpperCase()}`);
  }
  candidateIds.push(query);
  if (query.length === 3 && /^[A-Z]{3}$/.test(query)) {
    candidateIds.push(`K${query}`, `P${query}`, `T${query}`);
  }
  const uniqueIds = [...new Set(candidateIds.filter(Boolean))];

  const hasAirportCoords = Number.isFinite(airportRaw?.lat) && Number.isFinite(airportRaw?.lon);
  const tfrPromise = hasAirportCoords
    ? getNearbyTfrs(airportRaw.lat, airportRaw.lon, airportRaw.state).catch(() => null)
    : Promise.resolve(null);
  const tafPromise = fetchTafByIds(uniqueIds).catch(() => ({ taf: null }));

  let [{ metar: metarRaw, cached: metarCached, stale: metarStale }, tafRes, tfrs] =
    await Promise.all([fetchMetarByIds(uniqueIds), tafPromise, tfrPromise]);

  let metarSource = {
    isNearby: false,
    icaoId: metarRaw?.icaoId || null,
    distanceNm: 0,
    bearing: null
  };

  let tafRaw = tafRes?.taf || null;
  let tafSource = {
    isNearby: false,
    icaoId: tafRaw?.icaoId || null,
    distanceNm: 0,
    bearing: null
  };

  const preLat = airportRaw?.lat ?? metarRaw?.lat ?? null;
  const preLon = airportRaw?.lon ?? metarRaw?.lon ?? null;
  const [nearestMetarRes, nearestTafRes] = await Promise.all([
    !metarRaw && hasAirportCoords ? fetchNearestMetar(airportRaw.lat, airportRaw.lon) : null,
    !tafRaw && Number.isFinite(preLat) && Number.isFinite(preLon)
      ? fetchNearestTaf(preLat, preLon).catch(() => null)
      : null
  ]);

  if (!metarRaw && nearestMetarRes) {
    metarRaw = nearestMetarRes.metar;
    metarSource = {
      isNearby: true,
      icaoId: nearestMetarRes.metar.icaoId || null,
      distanceNm: nearestMetarRes.distanceNm,
      bearing: nearestMetarRes.bearing
    };
  }

  if (!airportRaw && !metarRaw) {
    const err = new Error(`Airport or METAR station "${query}" was not found.`);
    err.statusCode = 404;
    throw err;
  }

  const finalLat = airportRaw?.lat ?? metarRaw?.lat ?? null;
  const finalLon = airportRaw?.lon ?? metarRaw?.lon ?? null;
  const finalState = airportRaw?.state || null;

  if (!tafRaw && nearestTafRes) {
    tafRaw = nearestTafRes.taf;
    tafSource = {
      isNearby: true,
      icaoId: nearestTafRes.taf.icaoId || null,
      distanceNm: nearestTafRes.distanceNm,
      bearing: nearestTafRes.bearing
    };
  } else if (!tafRaw && !Number.isFinite(preLat) && Number.isFinite(finalLat) && Number.isFinite(finalLon)) {
    const nearestTaf = await fetchNearestTaf(finalLat, finalLon).catch(() => null);
    if (nearestTaf) {
      tafRaw = nearestTaf.taf;
      tafSource = {
        isNearby: true,
        icaoId: nearestTaf.taf.icaoId || null,
        distanceNm: nearestTaf.distanceNm,
        bearing: nearestTaf.bearing
      };
    }
  }

  if (!tfrs && Number.isFinite(finalLat) && Number.isFinite(finalLon)) {
    tfrs = await getNearbyTfrs(finalLat, finalLon, finalState).catch(() => null);
  }

  const finalTz = resolveUsTimezone(finalState, finalLat, finalLon);
  const decodedTaf = tafRaw ? decodeTaf(tafRaw, finalTz, tafSource) : null;

  return buildStationResponse(
    airportRaw,
    metarRaw,
    metarSource,
    Boolean(airportCached && metarCached),
    Boolean(airportStale || metarStale),
    { taf: decodedTaf, tfrs }
  );
}

/**
 * Flatten full station JSON into a compact JSON payload for ESP32 devices.
 */
export function toCompactEsp32Payload(data) {
  const m = data.metar;
  const a = data.airport;
  const s = data.solar;

  const rwys = (data.runways || []).slice(0, 6).map((r) => ({
    id: r.id,
    dim: r.dimension || '',
    sfc: r.surfacePlain
  }));

  return {
    id: a.displayId,
    name: a.name,
    st: a.state || '',
    tzAbbr: data.time.abbr,
    tzOff: data.time.offsetSec,
    obsIso: m?.obsTimeIso || '',
    flt: m?.flightRules?.code || 'UNK',
    wind: m?.wind?.plain || 'Unavailable',
    vis: m?.visibility?.plain || 'Unavailable',
    wx: m?.weather?.plain || 'None reported',
    clouds: m?.clouds?.summary || 'Unavailable',
    ceil: m?.clouds?.ceilingFt ?? -1,
    temp: m?.temperature?.plain || 'Unavailable',
    altim: m?.altimeter?.plain || 'Unavailable',
    elev: a.elevationFt !== null ? `${a.elevationFt.toLocaleString('en-US')} ft MSL` : 'Unknown',
    da: m?.densityAltitude?.plain || 'Unavailable',
    raw: m?.rawOb || '',
    src: data.metarSource?.isNearby
      ? `${data.metarSource.icaoId} (${data.metarSource.distanceNm} nm)`
      : a.displayId,
    dms: a.dms,
    mag: a.magdec || '',
    fav: data.favorableSummary || '',
    freqs: (a.frequencies || [])
      .slice(0, 4)
      .map((f) => `${f.label} ${f.freq}`)
      .join(' · '),
    rwys,
    taf: data.taf
      ? {
          src: data.taf.isNearby
            ? `${data.taf.icaoId} (${data.taf.distanceNm}nm)`
            : data.taf.icaoId || a.displayId,
          valid: data.taf.validWindowLocal || '',
          p: (data.taf.periods || []).slice(0, 4).map((p) => ({
            t: p.shortWindow,
            flt: p.flightRules?.code || 'UNK',
            w: p.windShort,
            v: p.visShort,
            c: p.cloudsShort
          }))
        }
      : null,
    tfrs: {
      n: data.tfrs?.nearbyCount ?? 0,
      us: data.tfrs?.totalActiveUs ?? 0,
      items: (data.tfrs?.items || []).slice(0, 3).map((t) => ({
        id: t.notamId,
        typ: String(t.type || 'TFR').slice(0, 10),
        d: t.edgeDistanceNm ?? 0,
        brg: t.cardinal || '',
        in: Boolean(t.isInside),
        txt: String(t.title || '').slice(0, 42)
      }))
    },
    sun: s
      ? {
          ph: s.phase,
          nxt: s.nextEvent?.text || '',
          cd: s.civilDawn?.localHHMM || '--:--',
          sr: s.sunrise?.localHHMM || '--:--',
          sn: s.solarNoon?.localHHMM || '--:--',
          ss: s.sunset?.localHHMM || '--:--',
          cdsk: s.civilDusk?.localHHMM || '--:--',
          nc: s.nightCurrencyStart?.localHHMM || '--:--',
          dl: s.daylightText || '--',
          b: [
            s.bar?.civilDawnPct ?? 25,
            s.bar?.sunrisePct ?? 29,
            s.bar?.sunsetPct ?? 71,
            s.bar?.civilDuskPct ?? 75,
            s.bar?.nowPct ?? 50
          ]
        }
      : null
  };
}

/**
 * Search US airports by prefix/name against built-in quick list + live AWC lookup for 3-4 char codes.
 *
 * @param {string} rawQuery
 */
export async function searchAirports(rawQuery) {
  const q = String(rawQuery || '').trim();
  const qUpper = normalizeAirportQuery(q);
  const qLower = q.toLowerCase();

  if (!q) {
    return QUICK_US_AIRPORTS.slice(0, 12);
  }

  const localMatches = QUICK_US_AIRPORTS.filter(
    (a) =>
      a.id.includes(qUpper) ||
      a.faaId.includes(qUpper) ||
      a.name.toLowerCase().includes(qLower) ||
      a.state.toLowerCase() === qLower
  );

  if (qUpper.length >= 3 && qUpper.length <= 4) {
    try {
      const { airport } = await resolveAirport(qUpper);
      if (airport) {
        const liveId = String(airport.icaoId || airport.id || qUpper).toUpperCase();
        const exists = localMatches.some((item) => item.id === liveId);
        if (!exists) {
          localMatches.unshift({
            id: liveId,
            faaId: airport.faaId ? String(airport.faaId).toUpperCase() : liveId,
            name: airport.name || liveId,
            state: airport.state || ''
          });
        }
      }
    } catch {
      // Ignore upstream search errors and return local matches
    }
  }

  return localMatches.slice(0, 12);
}
