/**
 * Fallback lookup for airport radio frequencies from an OurAirports
 * `airport-frequencies.csv` file when NOAA/FAA AWC omits frequencies
 * (typically non-towered fields such as KE16 / E16).
 */

import fs from 'node:fs';
import path from 'node:path';

const DEFAULT_FREQUENCIES_CSV = () =>
  process.env.AIRPORT_FREQUENCIES_CSV ||
  path.resolve(process.cwd(), 'data', 'airport-frequencies.csv');

const LABEL_PRIORITY = new Map([
  ['CTAF', 0],
  ['TWR', 0],
  ['ATIS', 1],
  ['AWOS', 1],
  ['ASOS', 1],
  ['GND', 2],
  ['UNIC', 3],
  ['MULT', 3],
  ['CLD', 4],
  ['A/D', 4],
  ['APP', 4],
  ['DEP', 4]
]);

const cacheByPath = new Map();

function labelPriority(label) {
  return LABEL_PRIORITY.has(label) ? LABEL_PRIORITY.get(label) : 5;
}

/**
 * Parse a single CSV line supporting RFC-4180 double-quoted fields.
 *
 * @param {string} line
 * @returns {string[]}
 */
function parseCsvRow(line) {
  const fields = [];
  let cur = '';
  let inQuotes = false;

  for (let i = 0; i < line.length; i++) {
    const ch = line[i];
    if (inQuotes) {
      if (ch === '"') {
        if (i + 1 < line.length && line[i + 1] === '"') {
          cur += '"';
          i++;
        } else {
          inQuotes = false;
        }
      } else {
        cur += ch;
      }
    } else if (ch === '"') {
      inQuotes = true;
    } else if (ch === ',') {
      fields.push(cur);
      cur = '';
    } else if (ch !== '\r') {
      cur += ch;
    }
  }
  fields.push(cur);
  return fields;
}

function formatVhfMhz(raw, mhz) {
  const trimmed = String(raw || '').trim();
  if (/^\d{3}$/.test(trimmed)) return `${trimmed}.0`;
  if (/^\d{3}\.\d+$/.test(trimmed)) {
    const stripped = trimmed.replace(/0+$/, '');
    return stripped.endsWith('.') ? `${stripped}0` : stripped;
  }
  return String(mhz);
}

/**
 * Parse OurAirports `airport-frequencies.csv` text into a lookup Map keyed by uppercase ident.
 *
 * @param {string} csvText
 * @returns {Map<string, Array<{ label: string, freq: string }>>}
 */
export function parseOurAirportsFrequenciesCsv(csvText) {
  const map = new Map();
  if (!csvText) return map;

  const lines = String(csvText).split('\n');
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i].trim();
    if (!line || (i === 0 && line.toLowerCase().includes('airport_ident'))) continue;

    const cols = parseCsvRow(line);
    if (cols.length < 6) continue;

    const ident = (cols[2] || '').trim().toUpperCase();
    const typeUp = (cols[3] || '').trim().toUpperCase();
    const descUp = (cols[4] || '').trim().toUpperCase();
    const freqRaw = (cols[5] || '').trim();
    if (!ident || !typeUp || !freqRaw) continue;

    const mhz = Number(freqRaw);
    if (!Number.isFinite(mhz) || mhz < 108.0 || mhz > 137.0) continue;

    const label = typeUp === 'UNIC' && descUp.includes('CTAF') ? 'CTAF' : typeUp;
    const freq = formatVhfMhz(freqRaw, mhz);
    const rank = labelPriority(label);

    let list = map.get(ident);
    if (!list) {
      list = [];
      map.set(ident, list);
    }
    list.push({ label, freq, rank, seq: list.length });
  }

  for (const [ident, rawList] of map.entries()) {
    const byFreq = new Map();
    for (const item of rawList) {
      const prev = byFreq.get(item.freq);
      if (!prev || item.rank < prev.rank) {
        byFreq.set(item.freq, {
          label: item.label,
          freq: item.freq,
          rank: item.rank,
          seq: prev ? Math.min(prev.seq, item.seq) : item.seq
        });
      }
    }
    const sorted = Array.from(byFreq.values())
      .sort((a, b) => (a.rank !== b.rank ? a.rank - b.rank : a.seq - b.seq))
      .map(({ label, freq }) => ({ label, freq }));
    map.set(ident, sorted);
  }

  return map;
}

function loadFrequenciesMap(csvPath) {
  let stat;
  try {
    stat = fs.statSync(csvPath);
  } catch {
    cacheByPath.delete(csvPath);
    return null;
  }
  if (!stat.isFile()) {
    cacheByPath.delete(csvPath);
    return null;
  }

  const cached = cacheByPath.get(csvPath);
  if (cached && cached.mtimeMs === stat.mtimeMs) {
    return cached.map;
  }

  try {
    const text = fs.readFileSync(csvPath, 'utf8');
    const map = parseOurAirportsFrequenciesCsv(text);
    cacheByPath.set(csvPath, { mtimeMs: stat.mtimeMs, map });
    return map;
  } catch {
    return cached?.map || null;
  }
}

/**
 * Look up fallback VHF frequencies for an airport given candidate identifiers (e.g. `['KE16', 'E16']`).
 *
 * @param {Array<string | null | undefined>} candidates
 * @param {string} [csvPathOverride]
 * @returns {Array<{ label: string, freq: string }>}
 */
export function lookupFallbackFrequencies(candidates = [], csvPathOverride) {
  const csvPath = csvPathOverride || DEFAULT_FREQUENCIES_CSV();
  const map = loadFrequenciesMap(csvPath);
  if (!map || map.size === 0) return [];

  const tried = new Set();
  const expanded = [];
  for (const c of candidates) {
    const up = String(c || '').trim().toUpperCase();
    if (!up || tried.has(up)) continue;
    tried.add(up);
    expanded.push(up);
  }
  for (const c of [...expanded]) {
    if (/^[A-Z0-9]{3}$/.test(c)) {
      const kId = `K${c}`;
      if (!tried.has(kId)) {
        tried.add(kId);
        expanded.push(kId);
      }
    }
  }

  for (const ident of expanded) {
    const list = map.get(ident);
    if (list && list.length > 0) {
      return list.map((f) => ({ ...f }));
    }
  }
  return [];
}
