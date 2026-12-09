import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { createServer } from '../server/index.js';

test('mini-metar admin insights enforces secret and parses logs/stats', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mini-metar-insights-'));
  const logFile = path.join(tmpDir, 'mini_metar.log');
  fs.writeFileSync(
    logFile,
    [
      '2026-12-04T16:10:00.000Z [ACCESS] IP: 192.168.1.50 | GET /api/station?id=KPAO&compact=1 | 200 | 12ms | client=esp32 | apt=KPAO | ua=ESP32HTTPClient',
      '2026-12-04T16:11:00.000Z [ACCESS] IP: 203.0.113.10 | GET /api/station?id=KSJC | 200 | 15ms | client=web | apt=KSJC | ua=Mozilla/5.0',
      '2026-12-04T16:12:00.000Z [ACCESS] IP: 203.0.113.10 | GET /missing | 404 | 2ms | client=web | ua=Mozilla/5.0',
    ].join('\n') + '\n',
    'utf8'
  );

  const prevSecret = process.env.PORTAL_PROXY_SECRET;
  process.env.PORTAL_PROXY_SECRET = 'test-portal-secret';

  const server = createServer({ enableLogging: false, logFile });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const addr = server.address();
  const baseUrl = `http://127.0.0.1:${addr.port}`;

  try {
    // 403 without headers or wrong role
    const unauth = await fetch(`${baseUrl}/api/admin/views`);
    assert.equal(unauth.status, 403);

    const wrongRole = await fetch(`${baseUrl}/api/admin/views`, {
      headers: { 'X-Auth-Proxy-Secret': 'test-portal-secret', 'X-Auth-User-Role': 'member' },
    });
    assert.equal(wrongRole.status, 403);

    const authHeaders = {
      'X-Auth-Proxy-Secret': 'test-portal-secret',
      'X-Auth-User-Role': 'admin',
    };

    const viewsResp = await fetch(`${baseUrl}/api/admin/views`, { headers: authHeaders });
    assert.equal(viewsResp.status, 200);
    const viewsJson = await viewsResp.json();
    assert.deepEqual(
      viewsJson.views.map((v) => v.id),
      ['access', 'web', 'esp32', 'errors', 'all', 'airports', 'ips']
    );

    const espResp = await fetch(`${baseUrl}/api/admin/views/esp32`, { headers: authHeaders });
    const espJson = await espResp.json();
    assert.equal(espJson.type, 'logs');
    assert.equal(espJson.lines.length, 1);
    assert.match(espJson.lines[0], /apt=KPAO/);

    const errResp = await fetch(`${baseUrl}/api/admin/views/errors`, { headers: authHeaders });
    const errJson = await errResp.json();
    assert.equal(errJson.lines.length, 1);
    assert.match(errJson.lines[0], /\| 404 \|/);

    const aptResp = await fetch(`${baseUrl}/api/admin/views/airports`, { headers: authHeaders });
    const aptJson = await aptResp.json();
    assert.equal(aptJson.type, 'table');
    assert.equal(aptJson.rows.length, 2);

    const ipsResp = await fetch(`${baseUrl}/api/admin/views/ips`, { headers: authHeaders });
    const ipsJson = await ipsResp.json();
    assert.equal(ipsJson.type, 'table');
    assert.equal(ipsJson.rows[0].ip, '203.0.113.10');
    assert.equal(ipsJson.rows[0].requests, 2);
  } finally {
    await new Promise((resolve) => server.close(resolve));
    if (prevSecret === undefined) delete process.env.PORTAL_PROXY_SECRET;
    else process.env.PORTAL_PROXY_SECRET = prevSecret;
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
