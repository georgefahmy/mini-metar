import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

import { createServer } from '../server/index.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const DOWNLOADS_DIR = path.resolve(__dirname, '../public/downloads');

async function startTestServer() {
  const server = createServer({ enableLogging: false });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const addr = server.address();
  return {
    server,
    baseUrl: `http://127.0.0.1:${addr.port}`
  };
}

test('GET /flash serves web flasher page and hardware links', async () => {
  const { server, baseUrl } = await startTestServer();
  try {
    const res = await fetch(`${baseUrl}/flash`);
    assert.equal(res.status, 200);
    assert.match(res.headers.get('content-type') || '', /text\/html/);
    const html = await res.text();
    assert.match(html, /esp-web-install-button/);
    assert.match(html, /amazon\.com\/dp\/B0F8NFFH29/);
    assert.match(html, /elecrow\.com\/esp32-display-7-inch-hmi-display-rgb-tft-lcd-touch-screen-support-lvgl\.html/);
    assert.match(html, /waveshare\.com\/esp32-s3-touch-lcd-2\.htm/);
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
});

test('packaged release manifests and binaries are served cleanly when present', async (t) => {
  let hasRelease = false;
  try {
    await fs.access(path.join(DOWNLOADS_DIR, 'release.json'));
    hasRelease = true;
  } catch {
    hasRelease = false;
  }
  if (!hasRelease) {
    t.skip('Run ./scripts/package-release.sh to generate firmware artifacts');
    return;
  }

  const { server, baseUrl } = await startTestServer();
  try {
    const relRes = await fetch(`${baseUrl}/downloads/release.json`);
    assert.equal(relRes.status, 200);
    const rel = await relRes.json();
    assert.ok(rel.version);
    assert.ok(rel.files);

    for (const manifestName of ['manifest-crowpanel7.json', 'manifest-waveshare2.json']) {
      const mRes = await fetch(`${baseUrl}/downloads/${manifestName}`);
      assert.equal(mRes.status, 200);
      const manifest = await mRes.json();
      assert.equal(manifest.builds[0].chipFamily, 'ESP32-S3');
      assert.equal(manifest.builds[0].parts[0].offset, 0);
    }

    for (const entry of Object.values(rel.files)) {
      const headRes = await fetch(`${baseUrl}${entry.path}`, { method: 'HEAD' });
      assert.equal(headRes.status, 200, `HEAD ${entry.path}`);
      const cl = Number(headRes.headers.get('content-length'));
      assert.equal(cl, entry.bytes, `Content-Length mismatch for ${entry.path}`);
      const ct = headRes.headers.get('content-type') || '';
      if (entry.file.endsWith('.bin')) {
        assert.match(ct, /application\/octet-stream/);
      } else if (entry.file.endsWith('.zip')) {
        assert.match(ct, /application\/zip/);
      }
    }
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
});
