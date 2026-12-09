/**
 * FAA Temporary Flight Restriction (TFR) fetcher & spatial proximity filter.
 * Uses FAA GeoServer WFS (`TFR:V_TFR_LOC`) as primary polygon source and falls
 * back to `tfrapi/exportTfrList` by state if WFS is temporarily unreachable.
 */

import { distanceAndBearingNm } from './runway-calc.js';

const TFR_WFS_URL =
  'https://tfr.faa.gov/geoserver/TFR/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=TFR:V_TFR_LOC&outputFormat=application/json';
const TFR_LIST_URL = 'https://tfr.faa.gov/tfrapi/exportTfrList';
const USER_AGENT = 'mini-metar/1.0 (+https://metar.n890gf.com)';
const TFR_TTL_MS = 5 * 60 * 1000;
const TFR_STALE_MAX_MS = 60 * 60 * 1000;

const tfrCache = {
  data: null,
  expiresAt: 0
};
let tfrRefreshPromise = null;

function bearingToCardinal(deg) {
  if (!Number.isFinite(deg)) return '';
  const dirs = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
  return dirs[Math.round((((deg % 360) + 360) % 360) / 45) % 8];
}

function cleanNotamId(rawKey, fallbackId = '') {
  const src = String(rawKey || fallbackId || '').replace(/^V_TFR_LOC\./i, '');
  const m = src.match(/^(\d+\/\d+)/);
  return m ? m[1] : src;
}

/**
 * Ray-casting point-in-polygon check against a GeoJSON [lon, lat] ring.
 *
 * @param {number} lat
 * @param {number} lon
 * @param {Array<[number, number]>} ring
 * @returns {boolean}
 */
export function pointInPolygon(lat, lon, ring) {
  if (!Number.isFinite(lat) || !Number.isFinite(lon) || !Array.isArray(ring) || ring.length < 3) {
    return false;
  }

  let inside = false;
  for (let i = 0, j = ring.length - 1; i < ring.length; j = i++) {
    const xi = ring[i][0];
    const yi = ring[i][1];
    const xj = ring[j][0];
    const yj = ring[j][1];

    const intersects =
      yi > lat !== yj > lat &&
      lon < ((xj - xi) * (lat - yi)) / (yj - yi || 1e-12) + xi;
    if (intersects) inside = !inside;
  }
  return inside;
}

/**
 * Extract rings, centroid, and approximate bounding radius (NM) from GeoJSON Polygon/MultiPolygon.
 *
 * @param {object | null | undefined} geometry
 */
export function computePolygonBounds(geometry) {
  if (!geometry || !Array.isArray(geometry.coordinates)) return null;

  let rings = [];
  if (geometry.type === 'Polygon') {
    if (Array.isArray(geometry.coordinates[0])) rings = [geometry.coordinates[0]];
  } else if (geometry.type === 'MultiPolygon') {
    for (const poly of geometry.coordinates) {
      if (Array.isArray(poly?.[0])) rings.push(poly[0]);
    }
  } else if (geometry.type === 'Point' && Array.isArray(geometry.coordinates)) {
    const [lon, lat] = geometry.coordinates;
    if (Number.isFinite(lat) && Number.isFinite(lon)) {
      return { centroidLat: lat, centroidLon: lon, radiusNm: 0, rings: [] };
    }
  }

  const allPts = rings.flat();
  if (allPts.length === 0) return null;

  let sumLon = 0;
  let sumLat = 0;
  for (const pt of allPts) {
    sumLon += pt[0];
    sumLat += pt[1];
  }
  const centroidLon = sumLon / allPts.length;
  const centroidLat = sumLat / allPts.length;

  let maxDistNm = 0;
  for (const pt of allPts) {
    const { distanceNm } = distanceAndBearingNm(centroidLat, centroidLon, pt[1], pt[0]);
    if (distanceNm > maxDistNm) maxDistNm = distanceNm;
  }

  return {
    centroidLat,
    centroidLon,
    radiusNm: Number(maxDistNm.toFixed(1)),
    rings
  };
}

async function fetchJsonWithRetry(url, maxAttempts = 2) {
  let lastErr = null;
  for (let attempt = 0; attempt < maxAttempts; attempt++) {
    try {
      const res = await fetch(url, {
        headers: {
          'User-Agent': USER_AGENT,
          Accept: 'application/json'
        },
        signal: AbortSignal.timeout(4500)
      });
      if (!res.ok) {
        throw new Error(`TFR feed HTTP ${res.status}`);
      }
      return await res.json();
    } catch (err) {
      lastErr = err;
      if (attempt + 1 < maxAttempts) {
        await new Promise((resolve) => setTimeout(resolve, 350));
      }
    }
  }
  throw lastErr;
}

async function refreshTfrFeed() {
  if (tfrRefreshPromise) {
    return tfrRefreshPromise;
  }

  tfrRefreshPromise = (async () => {
    try {
      const geo = await fetchJsonWithRetry(TFR_WFS_URL, 1);
      const features = Array.isArray(geo?.features) ? geo.features : [];
      const data = { source: 'faa-wfs', features, listFallback: null };
      tfrCache.data = data;
      tfrCache.expiresAt = Date.now() + TFR_TTL_MS;
      return { ...data, stale: false };
    } catch (wfsErr) {
      const list = await fetchJsonWithRetry(TFR_LIST_URL, 2);
      const rows = Array.isArray(list) ? list : [];
      const data = { source: 'faa-list', features: null, listFallback: rows };
      tfrCache.data = data;
      tfrCache.expiresAt = Date.now() + TFR_TTL_MS;
      return { ...data, stale: false };
    }
  })().finally(() => {
    tfrRefreshPromise = null;
  });

  return tfrRefreshPromise;
}

export function warmTfrCache() {
  return refreshTfrFeed().catch(() => {});
}

async function loadNationalTfrFeed() {
  const now = Date.now();
  if (tfrCache.data && now < tfrCache.expiresAt) {
    return { ...tfrCache.data, stale: false };
  }

  if (tfrCache.data && now < tfrCache.expiresAt + TFR_STALE_MAX_MS) {
    refreshTfrFeed().catch(() => {});
    return { ...tfrCache.data, stale: true };
  }

  try {
    return await refreshTfrFeed();
  } catch (err) {
    if (tfrCache.data) {
      return { ...tfrCache.data, stale: true };
    }
    throw err;
  }
}

function buildDemoTfrs() {
  return {
    checkedIso: new Date().toISOString(),
    radiusNm: 100,
    totalActiveUs: 42,
    nearbyCount: 1,
    source: 'demo',
    stale: false,
    unavailable: false,
    items: [
      {
        notamId: '6/4321',
        type: 'STADIUM',
        title: 'Levi Stadium, Santa Clara, CA',
        state: 'CA',
        facility: 'NCT',
        distanceNm: 8.4,
        edgeDistanceNm: 5.4,
        radiusNm: 3.0,
        bearing: 132,
        cardinal: 'SE',
        isInside: false,
        severity: 'warning',
        url: 'https://tfr.faa.gov/tfr3/?page=detail_6_4321'
      }
    ]
  };
}

/**
 * Retrieve active FAA TFRs within `radiusNm` of an airport (or state fallback if WFS is down).
 *
 * @param {number | null | undefined} lat
 * @param {number | null | undefined} lon
 * @param {string | null | undefined} state
 * @param {{ radiusNm?: number, demo?: boolean }} [options]
 */
export async function getNearbyTfrs(lat, lon, state, { radiusNm = 100, demo = false } = {}) {
  if (demo) {
    return buildDemoTfrs();
  }

  const checkedIso = new Date().toISOString();

  try {
    const feed = await loadNationalTfrFeed();

    if (Array.isArray(feed.features)) {
      const byNotam = new Map();

      for (const feat of feed.features) {
        const props = feat?.properties || {};
        const notamId = cleanNotamId(props.NOTAM_KEY, feat?.id);
        const type = String(props.LEGAL || props.TYPE || 'TFR').toUpperCase();
        const title = String(props.TITLE || '').trim() || `NOTAM ${notamId}`;
        const bounds = computePolygonBounds(feat?.geometry);
        if (!notamId || !bounds || !Number.isFinite(lat) || !Number.isFinite(lon)) continue;

        const { distanceNm, bearing } = distanceAndBearingNm(
          lat,
          lon,
          bounds.centroidLat,
          bounds.centroidLon
        );
        const insidePoly = bounds.rings.some((ring) => pointInPolygon(lat, lon, ring));
        const edgeDistanceNm = insidePoly
          ? 0
          : Number(Math.max(0, distanceNm - bounds.radiusNm).toFixed(1));
        const isInside = insidePoly || edgeDistanceNm === 0;

        if (!isInside && edgeDistanceNm > radiusNm) continue;

        const severity = isInside ? 'critical' : edgeDistanceNm <= 30 ? 'warning' : 'info';
        const candidate = {
          notamId,
          type,
          title,
          state: props.STATE || '',
          facility: props.CNS_LOCATION_ID || '',
          distanceNm,
          edgeDistanceNm,
          radiusNm: bounds.radiusNm,
          bearing,
          cardinal: bearingToCardinal(bearing),
          isInside,
          severity,
          url: `https://tfr.faa.gov/tfr3/?page=detail_${notamId.replace('/', '_')}`
        };

        const prev = byNotam.get(notamId);
        if (!prev || candidate.edgeDistanceNm < prev.edgeDistanceNm) {
          byNotam.set(notamId, candidate);
        }
      }

      const items = [...byNotam.values()]
        .sort((a, b) => (a.isInside ? -1 : a.edgeDistanceNm) - (b.isInside ? -1 : b.edgeDistanceNm))
        .slice(0, 8);

      return {
        checkedIso,
        radiusNm,
        totalActiveUs: feed.features.length,
        nearbyCount: items.length,
        source: feed.source,
        stale: feed.stale,
        unavailable: false,
        items
      };
    }

    // List fallback (state match only when WFS polygon endpoint failed)
    const stUpper = typeof state === 'string' ? state.trim().toUpperCase() : '';
    const rows = Array.isArray(feed.listFallback) ? feed.listFallback : [];
    const items = rows
      .filter((r) => !stUpper || String(r.state || '').toUpperCase() === stUpper)
      .slice(0, 8)
      .map((r) => {
        const notamId = String(r.notam_id || '').trim();
        return {
          notamId,
          type: String(r.type || 'TFR').toUpperCase(),
          title: String(r.description || `NOTAM ${notamId}`).trim(),
          state: r.state || '',
          facility: r.facility || '',
          distanceNm: null,
          edgeDistanceNm: null,
          radiusNm: null,
          bearing: null,
          cardinal: '',
          isInside: false,
          severity: 'warning',
          url: `https://tfr.faa.gov/tfr3/?page=detail_${notamId.replace('/', '_')}`
        };
      });

    return {
      checkedIso,
      radiusNm,
      totalActiveUs: rows.length,
      nearbyCount: items.length,
      source: feed.source,
      stale: feed.stale,
      unavailable: false,
      items
    };
  } catch {
    return {
      checkedIso,
      radiusNm,
      totalActiveUs: 0,
      nearbyCount: 0,
      source: 'unavailable',
      stale: false,
      unavailable: true,
      items: []
    };
  }
}
