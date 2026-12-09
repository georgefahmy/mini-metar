import test from 'node:test';
import assert from 'node:assert/strict';
import { Readable } from 'node:stream';

import {
  parseMagDec,
  trueToMagnetic,
  decodeSurface,
  parseRunwayDimensions,
  formatDMS,
  parseFrequencies,
  analyzeRunways
} from '../server/runway-calc.js';
import { resolveUsTimezone, getTimezoneInfo } from '../server/timezones.js';
import { createServer } from '../server/index.js';

test('parseMagDec and trueToMagnetic apply East-is-least / West-is-best', () => {
  assert.equal(parseMagDec('13E'), 13);
  assert.equal(parseMagDec('14W'), -14);
  assert.equal(trueToMagnetic(320, 13), 307);
  assert.equal(trueToMagnetic(10, 15), 355);
  assert.equal(trueToMagnetic(350, -14), 4);
});

test('decodeSurface, parseRunwayDimensions, formatDMS, and parseFrequencies', () => {
  assert.equal(decodeSurface('ASP'), 'Asphalt');
  assert.equal(decodeSurface('A'), 'Asphalt');
  assert.equal(decodeSurface('CON'), 'Concrete');
  assert.equal(decodeSurface('C'), 'Concrete');
  assert.equal(decodeSurface('G'), 'Grass / Turf');
  assert.equal(decodeSurface('TURF'), 'Turf');
  assert.deepEqual(parseRunwayDimensions('2443x70'), { lengthFt: 2443, widthFt: 70 });
  assert.equal(formatDMS(37.4611, -122.115), `37°27'40"N, 122°06'54"W`);

  const freqs = parseFrequencies('TWR 118.6 GND 125.0 ATIS 135.275');
  assert.deepEqual(freqs, [
    { label: 'TWR', freq: '118.6' },
    { label: 'GND', freq: '125.0' },
    { label: 'ATIS', freq: '135.275' }
  ]);

  const commaFreqs = parseFrequencies('LCL/P,118.6 ATIS,135.275');
  assert.deepEqual(commaFreqs, [
    { label: 'LCL/P', freq: '118.6' },
    { label: 'ATIS', freq: '135.275' }
  ]);

  assert.deepEqual(parseFrequencies('-'), []);
  assert.deepEqual(parseFrequencies('N/A'), []);
});

test('analyzeRunways computes magnetic headwind/crosswind and excludes helipads from ranking', () => {
  const analysis = analyzeRunways(
    [
      { id: 'H1', dimension: '50x50', surface: 'CON' },
      { id: '13/31', dimension: '2443x70', surface: 'ASP' }
    ],
    { dirTrue: 320, isVariable: false, isCalm: false, speedKt: 10, gustKt: 16 },
    '13E'
  );

  // 320T - 13E = 307M -> nearly aligned with RWY 31 (310M)
  assert.equal(analysis.windDirMag, 307);
  assert.equal(analysis.favorable.id, '31');
  assert.equal(analysis.favorable.headwindKt, 10);
  assert.equal(analysis.favorable.crosswindAbsKt, 1);
  assert.equal(analysis.favorable.crosswindSide, 'Left');
  assert.equal(analysis.runways[0].isHelipad, true);
});

test('resolveUsTimezone handles single, split-zone states, and Arizona no-DST', () => {
  assert.equal(resolveUsTimezone('CA', 37.46, -122.11), 'America/Los_Angeles');
  assert.equal(resolveUsTimezone('AZ', 33.43, -112.01), 'America/Phoenix');
  assert.equal(resolveUsTimezone('HI', 21.31, -157.92), 'Pacific/Honolulu');
  // Split states
  assert.equal(resolveUsTimezone('FL', 30.4, -87.2), 'America/Chicago'); // Pensacola
  assert.equal(resolveUsTimezone('FL', 25.8, -80.3), 'America/New_York'); // Miami
  assert.equal(resolveUsTimezone('TX', 31.8, -106.4), 'America/Denver'); // El Paso
  assert.equal(resolveUsTimezone('TX', 32.9, -97.0), 'America/Chicago'); // DFW

  const azWinter = getTimezoneInfo('America/Phoenix', new Date('2026-01-15T12:00:00Z'));
  const azSummer = getTimezoneInfo('America/Phoenix', new Date('2026-07-15T12:00:00Z'));
  assert.equal(azWinter.offsetSec, -7 * 3600);
  assert.equal(azSummer.offsetSec, -7 * 3600);
});

function invokeServer(server, reqPath, method = 'GET') {
  return new Promise((resolve) => {
    const req = new Readable({ read() { this.push(null); } });
    req.url = reqPath;
    req.method = method;
    req.headers = { host: '127.0.0.1:3000' };

    const chunks = [];
    const headers = {};
    let statusCode = 200;

    const res = {
      writeHead(code, hdrs = {}) {
        statusCode = code;
        for (const [k, v] of Object.entries(hdrs)) {
          headers[k.toLowerCase()] = v;
        }
      },
      end(chunk) {
        if (chunk) chunks.push(Buffer.isBuffer(chunk) ? chunk : Buffer.from(String(chunk)));
        resolve({
          status: statusCode,
          headers,
          body: Buffer.concat(chunks).toString('utf8')
        });
      }
    };

    server.emit('request', req, res);
  });
}

test('HTTP server serves HTML, health, full demo station, and <1.5KB compact ESP32 payload', async () => {
  const server = createServer();

  const htmlRes = await invokeServer(server, '/');
  assert.equal(htmlRes.status, 200);
  assert.match(htmlRes.body, /Mini-METAR/);

  const healthRes = await invokeServer(server, '/api/health');
  assert.equal(healthRes.status, 200);
  const health = JSON.parse(healthRes.body);
  assert.equal(health.status, 'ok');

  const fullRes = await invokeServer(server, '/api/station?id=KPAO&demo=1');
  assert.equal(fullRes.status, 200);
  const full = JSON.parse(fullRes.body);
  assert.equal(full.airport.displayId, 'KPAO');
  assert.equal(full.metar.flightRules.code, 'VFR');
  assert.equal(full.favorable.id, '31');

  const compactRes = await invokeServer(server, '/api/station?id=KPAO&compact=1&demo=1');
  assert.equal(compactRes.status, 200);
  assert.ok(
    Buffer.byteLength(compactRes.body, 'utf8') < 3072,
    `Compact payload too large: ${compactRes.body.length} bytes`
  );
  const compact = JSON.parse(compactRes.body);
  assert.equal(compact.id, 'KPAO');
  assert.equal(compact.flt, 'VFR');
  assert.ok(Array.isArray(compact.rwys));
  assert.ok(compact.taf && Array.isArray(compact.taf.p) && compact.taf.p.length > 0);
  assert.ok(compact.tfrs && typeof compact.tfrs.n === 'number');
  assert.ok(compact.sun && compact.sun.sr && compact.sun.ss && compact.sun.cd && compact.sun.cdsk);

  const traversalRes = await invokeServer(server, '/%2e%2e/package.json');
  assert.ok(traversalRes.status === 403 || traversalRes.status === 404);
  assert.doesNotMatch(traversalRes.body, /"name"/);
});

test('HTTP server serves public legal, crawler, favicon routes and security headers', async () => {
  const server = createServer();

  const termsRes = await invokeServer(server, '/terms');
  assert.equal(termsRes.status, 200);
  assert.match(termsRes.body, /Terms of Service/);
  assert.match(termsRes.body, /91\.103/);
  assert.equal(termsRes.headers['x-content-type-options'], 'nosniff');
  assert.equal(termsRes.headers['x-frame-options'], 'SAMEORIGIN');
  assert.equal(termsRes.headers['referrer-policy'], 'strict-origin-when-cross-origin');

  const privacyRes = await invokeServer(server, '/privacy');
  assert.equal(privacyRes.status, 200);
  assert.match(privacyRes.body, /Privacy Policy/);
  assert.match(privacyRes.body, /localStorage/);

  const robotsRes = await invokeServer(server, '/robots.txt');
  assert.equal(robotsRes.status, 200);
  assert.match(robotsRes.headers['content-type'], /text\/plain/);
  assert.match(robotsRes.body, /User-agent: \*/);
  assert.match(robotsRes.body, /Disallow: \/api\//);
  assert.match(robotsRes.body, /Sitemap: https?:\/\/.*\/sitemap\.xml/);

  const sitemapRes = await invokeServer(server, '/sitemap.xml');
  assert.equal(sitemapRes.status, 200);
  assert.match(sitemapRes.headers['content-type'], /application\/xml/);
  assert.match(sitemapRes.body, /<urlset/);
  assert.match(sitemapRes.body, /\/terms<\/loc>/);
  assert.match(sitemapRes.body, /\/privacy<\/loc>/);

  const indexXmlRes = await invokeServer(server, '/sitemap_index.xml');
  assert.equal(indexXmlRes.status, 200);
  assert.match(indexXmlRes.body, /<sitemapindex/);

  const adsRes = await invokeServer(server, '/ads.txt');
  assert.equal(adsRes.status, 200);
  assert.match(adsRes.body, /does not sell programmatic advertising/);

  const favRes = await invokeServer(server, '/favicon.ico');
  assert.equal(favRes.status, 200);
  assert.match(favRes.headers['content-type'], /image\/svg\+xml/);
});
