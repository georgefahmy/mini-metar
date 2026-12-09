/**
 * Mini-METAR zero-dependency HTTP server.
 * Serves the static landscape Web UI and JSON API endpoints.
 */

import http from 'node:http';
import fsSync from 'node:fs';
import fs from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  getStationData,
  toCompactEsp32Payload,
  searchAirports
} from './aviation.js';
import { handleAdminInsights } from './admin-insights.js';
import { warmTfrCache } from './tfr.js';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const PUBLIC_DIR = path.resolve(__dirname, '../public');
const LOG_FILE = process.env.LOG_FILE || path.resolve(__dirname, '../data/mini_metar.log');
const MAX_LOG_BYTES = 5 * 1024 * 1024;
const MAX_LOG_BACKUPS = 3;
const STATIC_ASSET_EXTS = new Set(['.css', '.js', '.svg', '.png', '.ico', '.map', '.txt', '.xml']);
const SECURITY_HEADERS = {
  'X-Content-Type-Options': 'nosniff',
  'X-Frame-Options': 'SAMEORIGIN',
  'Referrer-Policy': 'strict-origin-when-cross-origin',
  'Permissions-Policy': 'geolocation=(), microphone=(), camera=()'
};

const FLASH_LOG_EVENTS = new Set([
  'web_flash_click',
  'download_factory',
  'download_ota',
  'download_source',
  'store_click',
  'copy_cli'
]);
const FLASH_LOG_BOARDS = new Set(['crowpanel7', 'waveshare2', 'source', 'all']);
const FLASH_PATHS = new Map([
  ['/flash', 'page'],
  ['/downloads/manifest-crowpanel7.json', 'manifest:crowpanel7'],
  ['/downloads/manifest-waveshare2.json', 'manifest:waveshare2'],
  ['/downloads/mini-metar-crowpanel7-factory.bin', 'bin:crowpanel7-factory'],
  ['/downloads/mini-metar-crowpanel7-ota.bin', 'bin:crowpanel7-ota'],
  ['/downloads/mini-metar-waveshare2-factory.bin', 'bin:waveshare2-factory'],
  ['/downloads/mini-metar-waveshare2-ota.bin', 'bin:waveshare2-ota'],
  ['/downloads/mini-metar-source.zip', 'zip:source']
]);

const readyLogDirs = new Set();
let logWriteCount = 0;

function rotateLogsIfNeeded(targetLogFile = LOG_FILE) {
  try {
    if (!fsSync.existsSync(targetLogFile)) return;
    if (fsSync.statSync(targetLogFile).size < MAX_LOG_BYTES) return;
    for (let i = MAX_LOG_BACKUPS; i >= 1; i--) {
      const src = i === 1 ? targetLogFile : `${targetLogFile}.${i - 1}`;
      const dst = `${targetLogFile}.${i}`;
      if (fsSync.existsSync(src)) {
        fsSync.renameSync(src, dst);
      }
    }
  } catch {
    // Never let log rotation affect requests
  }
}

function writeLogLine(line, targetLogFile = LOG_FILE) {
  console.log(line);
  try {
    const dir = path.dirname(targetLogFile);
    if (!readyLogDirs.has(dir)) {
      fsSync.mkdirSync(dir, { recursive: true });
      readyLogDirs.add(dir);
    }
    if (++logWriteCount % 200 === 0) {
      rotateLogsIfNeeded(targetLogFile);
    }
    fsSync.appendFileSync(targetLogFile, `${line}\n`, 'utf8');
  } catch {
    // Ignore file write errors
  }
}

function classifyFlashPath(pathname) {
  return FLASH_PATHS.get(pathname) || '';
}

function extractClientIp(req) {
  const cfIp = req.headers?.['cf-connecting-ip'];
  const xff = req.headers?.['x-forwarded-for'];
  const firstXff = Array.isArray(xff) ? xff[0] : typeof xff === 'string' ? xff.split(',')[0] : '';
  const raw =
    (Array.isArray(cfIp) ? cfIp[0] : cfIp) ||
    firstXff ||
    req.socket?.remoteAddress ||
    'unknown';
  return String(raw).trim().replace(/^::ffff:/, '') || 'unknown';
}

function shouldLogAccess(pathname, statusCode) {
  if (pathname.startsWith('/api/admin/') && statusCode < 400) return false;
  if (pathname === '/api/flash-event' && statusCode < 400) return false;
  if (statusCode >= 400) return true;
  if (pathname === '/api/health') return false;
  const ext = path.extname(pathname).toLowerCase();
  if (STATIC_ASSET_EXTS.has(ext)) return false;
  return true;
}

function classifyClient(reqUrl, ua) {
  if (reqUrl.pathname === '/api/station' && reqUrl.searchParams.get('compact') === '1') {
    return 'esp32';
  }
  return /esp32/i.test(ua) ? 'esp32' : 'web';
}

const MIME_TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.txt': 'text/plain; charset=utf-8',
  '.xml': 'application/xml; charset=utf-8',
  '.bin': 'application/octet-stream',
  '.zip': 'application/zip'
};

function getPublicBaseUrl(req) {
  const configured = String(process.env.PUBLIC_BASE_URL || '').trim().replace(/\/+$/, '');
  if (configured) return configured;
  const host = String(req.headers?.host || 'metar.n890gf.com').trim() || 'metar.n890gf.com';
  const rawProto = req.headers?.['x-forwarded-proto'];
  const xfp = (Array.isArray(rawProto) ? rawProto[0] : String(rawProto || ''))
    .split(',')[0]
    .trim()
    .toLowerCase();
  const isLocal = host.startsWith('localhost') || host.startsWith('127.0.0.1');
  const proto = xfp === 'http' || xfp === 'https' ? xfp : isLocal ? 'http' : 'https';
  return `${proto}://${host}`;
}

function escapeXml(str) {
  return String(str)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&apos;');
}

function sendText(res, statusCode, contentType, body, cacheControl = 'public, max-age=300') {
  res.writeHead(statusCode, {
    ...SECURITY_HEADERS,
    'Content-Type': contentType,
    'Cache-Control': cacheControl
  });
  res.end(body);
}

function sendJson(res, statusCode, payload, extraHeaders = {}) {
  const body = JSON.stringify(payload);
  res.writeHead(statusCode, {
    ...SECURITY_HEADERS,
    'Content-Type': 'application/json; charset=utf-8',
    'Access-Control-Allow-Origin': '*',
    'Cache-Control': 'no-store',
    ...extraHeaders
  });
  res.end(body);
}

async function serveStaticFile(res, reqPath) {
  let cleanPath = reqPath === '/' ? '/index.html' : reqPath;
  try {
    cleanPath = decodeURIComponent(cleanPath);
  } catch {
    sendText(res, 400, 'text/plain; charset=utf-8', 'Bad Request', 'no-store');
    return;
  }

  const resolved = path.resolve(PUBLIC_DIR, `.${cleanPath}`);
  // Path traversal guard
  if (resolved !== PUBLIC_DIR && !resolved.startsWith(`${PUBLIC_DIR}${path.sep}`)) {
    sendText(res, 403, 'text/plain; charset=utf-8', 'Forbidden', 'no-store');
    return;
  }

  try {
    const stat = await fs.stat(resolved);
    if (!stat.isFile()) {
      sendText(res, 404, 'text/plain; charset=utf-8', 'Not Found', 'no-store');
      return;
    }

    const ext = path.extname(resolved).toLowerCase();
    const contentType = MIME_TYPES[ext] || 'application/octet-stream';
    const data = await fs.readFile(resolved);

    const isDownloadManifest = cleanPath.startsWith('/downloads/') && ext === '.json';
    const cacheHeader =
      process.env.NODE_ENV === 'production' && ext !== '.html' && !isDownloadManifest
        ? 'public, max-age=300'
        : 'no-cache';

    res.writeHead(200, {
      ...SECURITY_HEADERS,
      'Content-Type': contentType,
      'Content-Length': String(stat.size),
      'Cache-Control': cacheHeader
    });
    res.end(data);
  } catch {
    sendText(res, 404, 'text/plain; charset=utf-8', 'Not Found', 'no-store');
  }
}

export function createServer({ enableLogging = false, logFile = LOG_FILE } = {}) {
  return http.createServer(async (req, res) => {
    if (enableLogging && typeof res.on === 'function') {
      const startMs = Date.now();
      let capturedStatus = 200;
      const origWriteHead = res.writeHead.bind(res);
      res.writeHead = (code, ...rest) => {
        if (typeof code === 'number') capturedStatus = code;
        return origWriteHead(code, ...rest);
      };
      res.on('finish', () => {
        const finalStatus = res.statusCode || capturedStatus;
        let parsedUrl;
        try {
          parsedUrl = new URL(req.url || '/', `http://${req.headers?.host || 'localhost'}`);
        } catch {
          parsedUrl = new URL('/', 'http://localhost');
        }
        const pathname = parsedUrl.pathname;
        if (!shouldLogAccess(pathname, finalStatus)) return;
        const durationMs = Date.now() - startMs;
        const ip = extractClientIp(req);
        const method = req.method || 'GET';
        const rawUa = String(req.headers?.['user-agent'] || '');
        const client = classifyClient(parsedUrl, rawUa);
        const ua = rawUa.replace(/[|\r\n]+/g, ' ').trim().slice(0, 80) || '-';
        let aptPart = '';
        if (pathname === '/api/station') {
          const rawId = (parsedUrl.searchParams.get('id') || 'KPAO')
            .trim()
            .toUpperCase()
            .replace(/[^A-Z0-9]/g, '');
          if (rawId.length >= 3 && rawId.length <= 4) {
            aptPart = ` | apt=${rawId}`;
          }
        }
        const flashTag = classifyFlashPath(pathname);
        const flashPart = flashTag ? ` | flash=${flashTag}` : '';
        const line = `${new Date().toISOString()} [ACCESS] IP: ${ip} | ${method} ${parsedUrl.pathname}${parsedUrl.search} | ${finalStatus} | ${durationMs}ms | client=${client}${aptPart}${flashPart} | ua=${ua}`;
        writeLogLine(line, logFile);
      });
    }

    const method = req.method || 'GET';
    const reqUrl = new URL(req.url || '/', `http://${req.headers.host || 'localhost'}`);
    const pathname = reqUrl.pathname;

    if (method === 'OPTIONS') {
      res.writeHead(204, {
        'Access-Control-Allow-Origin': '*',
        'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
        'Access-Control-Allow-Headers': 'Content-Type'
      });
      res.end();
      return;
    }

    if (method === 'POST' && pathname === '/api/flash-event') {
      let totalBytes = 0;
      let tooLarge = false;
      const chunks = [];
      req.on('data', (chunk) => {
        totalBytes += chunk.length;
        if (totalBytes > 512) {
          tooLarge = true;
          chunks.length = 0;
          return;
        }
        chunks.push(chunk);
      });
      req.on('end', () => {
        if (tooLarge) {
          sendJson(res, 413, { error: 'Payload Too Large' });
          return;
        }
        let body;
        try {
          body = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}');
        } catch {
          sendJson(res, 400, { error: 'Invalid flash event' });
          return;
        }
        const event = typeof body?.event === 'string' ? body.event.trim() : '';
        if (!FLASH_LOG_EVENTS.has(event)) {
          sendJson(res, 400, { error: 'Invalid flash event' });
          return;
        }
        const rawBoard = typeof body?.board === 'string' ? body.board.trim() : 'all';
        const board = FLASH_LOG_BOARDS.has(rawBoard) ? rawBoard : 'all';
        const rawDetail = typeof body?.detail === 'string' ? body.detail.trim() : '';
        const detail = /^[a-z0-9_.:-]{1,32}$/i.test(rawDetail) ? rawDetail : '';

        if (enableLogging || logFile !== LOG_FILE) {
          const ip = extractClientIp(req);
          const rawUa = String(req.headers?.['user-agent'] || '');
          const ua = rawUa.replace(/[|\r\n]+/g, ' ').trim().slice(0, 80) || '-';
          const detailPart = detail ? ` | detail=${detail}` : '';
          writeLogLine(
            `${new Date().toISOString()} [FLASH] IP: ${ip} | event=${event} | board=${board}${detailPart} | ua=${ua}`,
            logFile
          );
        }

        res.writeHead(204, {
          ...SECURITY_HEADERS,
          'Cache-Control': 'no-store'
        });
        res.end();
      });
      return;
    }

    if (method !== 'GET' && method !== 'HEAD') {
      sendJson(res, 405, { error: 'Method Not Allowed' });
      return;
    }

    if (pathname === '/api/health') {
      sendJson(res, 200, {
        status: 'ok',
        service: 'mini-metar',
        uptimeSec: Math.round(process.uptime()),
        timeUtc: new Date().toISOString()
      });
      return;
    }

    if (pathname === '/api/admin/views' || pathname.startsWith('/api/admin/views/')) {
      handleAdminInsights(req, res, reqUrl, logFile, sendJson);
      return;
    }

    if (pathname === '/api/station') {
      const id = reqUrl.searchParams.get('id') || 'KPAO';
      const compact = reqUrl.searchParams.get('compact') === '1';
      const demo = reqUrl.searchParams.get('demo') === '1';

      try {
        const data = await getStationData(id, { demo });
        const payload = compact ? toCompactEsp32Payload(data) : data;
        sendJson(res, 200, payload, {
          'Cache-Control': demo ? 'no-store' : 'public, max-age=60'
        });
      } catch (err) {
        const status = err.statusCode || 503;
        sendJson(res, status, {
          error: err.message || 'Unable to load station data'
        });
      }
      return;
    }

    if (pathname === '/api/search') {
      const q = reqUrl.searchParams.get('q') || '';
      const results = await searchAirports(q);
      sendJson(res, 200, { results });
      return;
    }

    if (pathname === '/flash') {
      await serveStaticFile(res, '/flash.html');
      return;
    }

    if (pathname === '/terms') {
      await serveStaticFile(res, '/terms.html');
      return;
    }

    if (pathname === '/privacy') {
      await serveStaticFile(res, '/privacy.html');
      return;
    }

    if (pathname === '/favicon.ico') {
      await serveStaticFile(res, '/favicon.svg');
      return;
    }

    if (pathname === '/robots.txt') {
      const base = getPublicBaseUrl(req);
      sendText(
        res,
        200,
        'text/plain; charset=utf-8',
        `User-agent: *\nAllow: /\nDisallow: /api/\nSitemap: ${base}/sitemap.xml\n`
      );
      return;
    }

    if (pathname === '/sitemap.xml') {
      const base = getPublicBaseUrl(req);
      const urls = [
        [`${base}/`, 'hourly', '1.0'],
        [`${base}/flash`, 'weekly', '0.8'],
        [`${base}/terms`, 'monthly', '0.3'],
        [`${base}/privacy`, 'monthly', '0.3']
      ];
      const items = urls
        .map(
          ([loc, freq, prio]) =>
            `<url><loc>${escapeXml(loc)}</loc><changefreq>${freq}</changefreq><priority>${prio}</priority></url>`
        )
        .join('');
      const xml =
        `<?xml version="1.0" encoding="UTF-8"?>\n` +
        `<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">${items}</urlset>\n`;
      sendText(res, 200, 'application/xml; charset=utf-8', xml);
      return;
    }

    if (pathname === '/sitemap_index.xml') {
      const base = getPublicBaseUrl(req);
      const xml =
        `<?xml version="1.0" encoding="UTF-8"?>\n` +
        `<sitemapindex xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">` +
        `<sitemap><loc>${escapeXml(`${base}/sitemap.xml`)}</loc></sitemap>` +
        `</sitemapindex>\n`;
      sendText(res, 200, 'application/xml; charset=utf-8', xml);
      return;
    }

    if (pathname === '/ads.txt') {
      sendText(
        res,
        200,
        'text/plain; charset=utf-8',
        '# Mini-METAR does not sell programmatic advertising.\n'
      );
      return;
    }

    await serveStaticFile(res, pathname);
  });
}

// Start server when run directly
const isDirectRun =
  process.argv[1] && path.resolve(process.argv[1]) === __filename;

if (isDirectRun) {
  const PORT = Number(process.env.PORT) || 3000;
  const HOST = process.env.HOST || '0.0.0.0';
  const server = createServer({ enableLogging: true });
  server.listen(PORT, HOST, () => {
    writeLogLine(`${new Date().toISOString()} [SERVER] mini-metar listening on http://${HOST}:${PORT}`);
    warmTfrCache();
  });
}
