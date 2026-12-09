/**
 * Admin Insights v1 endpoints for Mini-METAR.
 */

import crypto from 'node:crypto';
import fsSync from 'node:fs';
import path from 'node:path';

const VIEWS = [
  {
    id: 'access',
    label: 'Access Logs',
    type: 'logs',
    default_lines: 100,
    supports_follow: false,
    supports_search: true
  },
  {
    id: 'web',
    label: 'Web UI',
    type: 'logs',
    default_lines: 100,
    supports_follow: false,
    supports_search: true
  },
  {
    id: 'esp32',
    label: 'ESP32 Devices',
    type: 'logs',
    default_lines: 100,
    supports_follow: false,
    supports_search: true
  },
  {
    id: 'errors',
    label: 'Errors (4xx/5xx)',
    type: 'logs',
    default_lines: 100,
    supports_follow: false,
    supports_search: true
  },
  {
    id: 'all',
    label: 'All Logs',
    type: 'logs',
    default_lines: 100,
    supports_follow: false,
    supports_search: true
  },
  {
    id: 'airports',
    label: 'Airports',
    type: 'table'
  },
  {
    id: 'ips',
    label: 'IP Stats',
    type: 'table'
  }
];

const LOG_FILTERS = {
  access: /\[ACCESS\]/,
  web: /client=web\b/,
  esp32: /client=esp32\b/,
  errors: /\|\s*[45]\d{2}\s*\||\[ERROR\]/,
  all: null
};

function _getProxySecret() {
  const envVal = String(process.env.PORTAL_PROXY_SECRET || '').trim();
  if (envVal) return envVal;
  const candidates = [
    String(process.env.PORTAL_PROXY_SECRET_FILE || '').trim(),
    '/app/.proxy_secret',
    '/app/hub/.proxy_secret'
  ];
  for (const p of candidates) {
    if (!p) continue;
    try {
      if (fsSync.existsSync(p) && fsSync.statSync(p).isFile()) {
        const val = fsSync.readFileSync(p, 'utf8').trim();
        if (val) return val;
      }
    } catch {
      // Ignore unreadable candidates
    }
  }
  return '';
}

export function verifyPortalAdmin(req) {
  const expected = _getProxySecret();
  if (!expected) return false;
  const provided = String(req.headers?.['x-auth-proxy-secret'] || '');
  const role = String(req.headers?.['x-auth-user-role'] || '');
  if (role !== 'admin') return false;
  const expectedBuf = Buffer.from(expected, 'utf8');
  const providedBuf = Buffer.from(provided, 'utf8');
  if (expectedBuf.length !== providedBuf.length || expectedBuf.length === 0) {
    return false;
  }
  return crypto.timingSafeEqual(expectedBuf, providedBuf);
}

function _allLogFiles(logFile) {
  const files = [];
  if (fsSync.existsSync(logFile)) files.push(logFile);
  for (let i = 1; i <= 5; i++) {
    const rotated = `${logFile}.${i}`;
    if (fsSync.existsSync(rotated)) files.push(rotated);
  }
  return files;
}

function _readLogTail(logFile, regex, q, limit) {
  if (!logFile || !fsSync.existsSync(logFile)) {
    return { lines: [], total: 0 };
  }
  const needle = String(q || '').trim().toLowerCase();
  const raw = fsSync.readFileSync(logFile, 'utf8');
  const matched = [];
  for (const line of raw.split(/\r?\n/)) {
    if (!line) continue;
    if (regex && !regex.test(line)) continue;
    if (needle && !line.toLowerCase().includes(needle)) continue;
    matched.push(line);
  }
  return {
    lines: matched.slice(-limit),
    total: matched.length
  };
}

function _fmtTs(raw) {
  if (!raw) return '-';
  const d = new Date(raw);
  if (Number.isNaN(d.getTime())) {
    return String(raw).slice(0, 19).replace('T', ' ');
  }
  return d.toISOString().slice(0, 19).replace('T', ' ') + 'Z';
}

function _parseTrafficStats(logFile) {
  const ipStats = new Map();
  const aptStats = new Map();
  let totalReq = 0;
  let totalWeb = 0;
  let totalEsp32 = 0;

  for (const fpath of _allLogFiles(logFile)) {
    const content = fsSync.readFileSync(fpath, 'utf8');
    for (const line of content.split(/\r?\n/)) {
      if (!line.includes('[ACCESS] IP: ')) continue;
      const spaceIdx = line.indexOf(' ');
      const tsRaw = spaceIdx > 0 ? line.slice(0, spaceIdx).trim() : '';
      const parts = line.split(' | ').map((p) => p.trim());
      const ipMatch = parts[0]?.match(/\[ACCESS\] IP:\s*(\S+)/);
      if (!ipMatch) continue;
      const ip = ipMatch[1];

      let client = 'web';
      let apt = '';
      for (const p of parts.slice(1)) {
        if (p.startsWith('client=')) {
          client = p.slice('client='.length).trim() || 'web';
        } else if (p.startsWith('apt=')) {
          apt = p.slice('apt='.length).trim().toUpperCase();
        }
      }

      totalReq += 1;
      if (client === 'esp32') {
        totalEsp32 += 1;
      } else {
        totalWeb += 1;
      }

      let rec = ipStats.get(ip);
      if (!rec) {
        rec = { ip, requests: 0, web: 0, esp32: 0, lastRaw: '' };
        ipStats.set(ip, rec);
      }
      rec.requests += 1;
      if (client === 'esp32') rec.esp32 += 1;
      else rec.web += 1;
      if (tsRaw > rec.lastRaw) rec.lastRaw = tsRaw;

      if (apt) {
        let arec = aptStats.get(apt);
        if (!arec) {
          arec = { airport: apt, requests: 0, web: 0, esp32: 0, ips: new Set(), lastRaw: '' };
          aptStats.set(apt, arec);
        }
        arec.requests += 1;
        arec.ips.add(ip);
        if (client === 'esp32') arec.esp32 += 1;
        else arec.web += 1;
        if (tsRaw > arec.lastRaw) arec.lastRaw = tsRaw;
      }
    }
  }

  return { ipStats, aptStats, totalReq, totalWeb, totalEsp32 };
}

export function handleAdminInsights(req, res, reqUrl, logFile, sendJson) {
  const pathname = reqUrl.pathname;
  if (pathname !== '/api/admin/views' && !pathname.startsWith('/api/admin/views/')) {
    return false;
  }

  if (!verifyPortalAdmin(req)) {
    sendJson(res, 403, { error: 'Forbidden' }, { 'Access-Control-Allow-Origin': 'null' });
    return true;
  }

  const adminHeaders = { 'Access-Control-Allow-Origin': 'null' };

  if (pathname === '/api/admin/views') {
    sendJson(res, 200, { views: VIEWS }, adminHeaders);
    return true;
  }

  const viewId = pathname.slice('/api/admin/views/'.length);
  if (!/^[a-z0-9][a-z0-9_-]{0,48}$/.test(viewId)) {
    sendJson(res, 400, { error: 'Invalid view identifier' }, adminHeaders);
    return true;
  }

  const rawLines = Number(reqUrl.searchParams.get('lines') || 100);
  const lines = Number.isFinite(rawLines) ? Math.max(1, Math.min(5000, Math.trunc(rawLines))) : 100;
  const q = reqUrl.searchParams.get('q') || '';

  if (Object.prototype.hasOwnProperty.call(LOG_FILTERS, viewId)) {
    const result = _readLogTail(logFile, LOG_FILTERS[viewId], q, lines);
    sendJson(res, 200, { type: 'logs', lines: result.lines, total: result.total }, adminHeaders);
    return true;
  }

  if (viewId === 'airports') {
    const { aptStats } = _parseTrafficStats(logFile);
    const rows = Array.from(aptStats.values())
      .sort((a, b) => b.requests - a.requests || b.ips.size - a.ips.size || a.airport.localeCompare(b.airport))
      .map((a) => ({
        airport: a.airport,
        requests: a.requests,
        unique_ips: a.ips.size,
        web: a.web,
        esp32: a.esp32,
        last_seen: _fmtTs(a.lastRaw)
      }));
    sendJson(
      res,
      200,
      {
        type: 'table',
        columns: [
          { key: 'airport', label: 'Airport' },
          { key: 'requests', label: 'Requests' },
          { key: 'unique_ips', label: 'Unique IPs' },
          { key: 'web', label: 'Web' },
          { key: 'esp32', label: 'ESP32' },
          { key: 'last_seen', label: 'Last Seen' }
        ],
        rows,
        summary: `${rows.length} airport(s)`
      },
      adminHeaders
    );
    return true;
  }

  if (viewId === 'ips') {
    const { ipStats, totalReq, totalWeb, totalEsp32 } = _parseTrafficStats(logFile);
    const rows = Array.from(ipStats.values())
      .sort((a, b) => b.requests - a.requests || a.ip.localeCompare(b.ip))
      .map((r) => ({
        ip: r.ip,
        requests: r.requests,
        web: r.web,
        esp32: r.esp32,
        share: totalReq > 0 ? `${((r.requests * 100) / totalReq).toFixed(1)}%` : '0.0%',
        last_seen: _fmtTs(r.lastRaw)
      }));
    sendJson(
      res,
      200,
      {
        type: 'table',
        columns: [
          { key: 'ip', label: 'IP Address' },
          { key: 'requests', label: 'Requests' },
          { key: 'web', label: 'Web' },
          { key: 'esp32', label: 'ESP32' },
          { key: 'share', label: 'Share' },
          { key: 'last_seen', label: 'Last Seen' }
        ],
        rows,
        summary: `${rows.length} unique IP(s) · ${totalReq} requests (${totalWeb} Web, ${totalEsp32} ESP32)`
      },
      adminHeaders
    );
    return true;
  }

  sendJson(res, 404, { error: 'Unknown view' }, adminHeaders);
  return true;
}
