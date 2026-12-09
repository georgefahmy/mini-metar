function formatBytes(bytes) {
  if (!Number.isFinite(bytes) || bytes <= 0) return '';
  if (bytes >= 1024 * 1024) {
    return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  }
  return `${Math.round(bytes / 1024)} KB`;
}

function initWebSerialNotice() {
  const banner = document.getElementById('webserial-banner');
  if (!banner) return;
  if (!('serial' in navigator)) {
    banner.hidden = false;
  }
}

function reportFlashEvent(event, board = 'all', detail = '') {
  try {
    const payload = JSON.stringify({ event, board, detail });
    if (navigator.sendBeacon) {
      const sent = navigator.sendBeacon(
        '/api/flash-event',
        new Blob([payload], { type: 'application/json' })
      );
      if (sent) return;
    }
    fetch('/api/flash-event', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: payload,
      keepalive: true
    }).catch(() => {});
  } catch {
    // Never disrupt navigation or flashing
  }
}

function initFlashTracking() {
  document.querySelectorAll('[data-flash-event]').forEach((el) => {
    el.addEventListener('click', () => {
      const event = el.getAttribute('data-flash-event') || '';
      const board = el.getAttribute('data-flash-board') || 'all';
      const detail = el.getAttribute('data-flash-detail') || '';
      if (event) reportFlashEvent(event, board, detail);
    });
  });
}

function initCopyButtons() {
  document.querySelectorAll('[data-copy-target]').forEach((btn) => {
    btn.addEventListener('click', async () => {
      const targetId = btn.getAttribute('data-copy-target');
      const target = targetId ? document.getElementById(targetId) : null;
      const text = target ? target.textContent.trim() : '';
      if (!text || !navigator.clipboard) return;
      reportFlashEvent('copy_cli', 'all', targetId || '');
      const orig = btn.textContent;
      try {
        await navigator.clipboard.writeText(text);
        btn.textContent = 'Copied';
        setTimeout(() => {
          btn.textContent = orig;
        }, 1500);
      } catch {
        btn.textContent = 'Copy failed';
      }
    });
  });
}

async function hydrateReleaseMetadata() {
  const badge = document.getElementById('release-badge');
  const meta = document.getElementById('checksums-meta');
  const list = document.getElementById('checksums-list');

  try {
    const res = await fetch('/downloads/release.json', { cache: 'no-store' });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    const data = await res.json();

    if (badge) {
      badge.textContent = `v${data.version}`;
    }

    const files = data.files || {};
    document.querySelectorAll('[data-size-key]').forEach((el) => {
      const key = el.getAttribute('data-size-key');
      const entry = key ? files[key] : null;
      if (entry && entry.bytes) {
        el.textContent = formatBytes(entry.bytes);
      }
    });

    if (meta) {
      meta.textContent = `Release ${data.version} · Built ${data.builtAtUtc}`;
    }

    if (list) {
      list.textContent = '';
      for (const entry of Object.values(files)) {
        if (!entry || !entry.file) continue;
        const li = document.createElement('li');
        const label = document.createElement('strong');
        label.textContent = `${entry.file} (${formatBytes(entry.bytes)})`;
        const hash = document.createElement('span');
        hash.className = 'checksum-hash';
        hash.textContent = `sha256:${entry.sha256}`;
        li.appendChild(label);
        li.appendChild(hash);
        list.appendChild(li);
      }
    }
  } catch {
    if (badge) {
      badge.textContent = 'Checksums unavailable';
    }
  }
}

initWebSerialNotice();
initFlashTracking();
initCopyButtons();
hydrateReleaseMetadata();
