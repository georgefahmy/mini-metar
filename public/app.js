const PAGE_COUNT = 5;
const SVG_NS = 'http://www.w3.org/2000/svg';
const PREVIEW_MODES = ['desk', 'full', '480x320'];
const REFRESH_INTERVAL_MS = 120_000;
const CYCLE_INTERVAL_SEC = 15;
const CYCLE_INTERVAL_MS = CYCLE_INTERVAL_SEC * 1000;
const MAX_ROTATION_AIRPORTS = 20;
const AIRPORT_ROTATE_OPTIONS = [0, 1, 30, 60, 75, 150];
const DEFAULT_PAGE_MASK = 0x1f;
const PAGE_DEFS = [
  { num: 1, bit: 1, short: 'METAR', locked: true },
  { num: 2, bit: 2, short: 'APT', locked: false },
  { num: 3, bit: 4, short: 'TAF', locked: false },
  { num: 4, bit: 8, short: 'TFR', locked: false },
  { num: 5, bit: 16, short: 'SUN', locked: false }
];

const CLOUD_PLAIN_WORDS = {
  SKC: 'Sky Clear',
  CLR: 'Clear below 12,000',
  FEW: 'Few',
  SCT: 'Scattered',
  BKN: 'Broken',
  OVC: 'Overcast',
  VV: 'Indefinite Ceiling'
};

const state = {
  airportId: 'KPAO',
  page: 1,
  demo: false,
  tempUnit: 'F',
  autoCycle: false,
  airportRotateSec: 0,
  dialogMode: 'switch',
  previewIdx: 0,
  data: null,
  cycleTimer: null,
  airportRotateTimer: null,
  pagesShownForAirport: 0,
  retryTimer: null,
  hintTimer: null,
  rotationList: [],
  airportPages: {},
  recentAirports: []
};

const els = {
  stage: document.getElementById('device-stage'),
  sidePageBtn: document.getElementById('side-page-btn'),
  hdrAirportBlock: document.getElementById('hdr-airport-block'),
  hdrAirportId: document.getElementById('hdr-airport-id'),
  hdrLocalWrap: document.getElementById('hdr-local-wrap'),
  hdrLocalTime: document.getElementById('hdr-local-time'),
  hdrLocalTz: document.getElementById('hdr-local-tz'),
  hdrMetarWrap: document.getElementById('hdr-metar-wrap'),
  hdrMetarTime: document.getElementById('hdr-metar-time'),
  hdrMetarAge: document.getElementById('hdr-metar-age'),
  hdrFlightRules: document.getElementById('hdr-flight-rules'),
  hdrFltCode: document.getElementById('hdr-flt-code'),
  statusBanner: document.getElementById('status-banner'),
  pages: [...document.querySelectorAll('.page')],
  tab1: document.getElementById('tab-page-1'),
  tab2: document.getElementById('tab-page-2'),
  tab3: document.getElementById('tab-page-3'),
  tab4: document.getElementById('tab-page-4'),
  tab5: document.getElementById('tab-page-5'),
  tabs: [...document.querySelectorAll('.tab-btn')],
  prevPageBtn: document.getElementById('prev-page-btn'),
  nextPageBtn: document.getElementById('next-page-btn'),
  unitToggleBtn: document.getElementById('unit-toggle-btn'),
  autoCycleBtn: document.getElementById('auto-cycle-btn'),
  airportListBtn: document.getElementById('airport-list-btn'),
  airportRotateBtn: document.getElementById('airport-rotate-btn'),
  previewSizeBtn: document.getElementById('preview-size-btn'),
  demoBtn: document.getElementById('demo-btn'),
  refreshBtn: document.getElementById('refresh-btn'),
  // Page 1
  mAptName: document.getElementById('m-apt-name'),
  mWindMain: document.getElementById('m-wind-main'),
  mWxPill: document.getElementById('m-wx-pill'),
  mCloudsMain: document.getElementById('m-clouds-main'),
  mVisMain: document.getElementById('m-vis-main'),
  mAltimMain: document.getElementById('m-altim-main'),
  mTempMain: document.getElementById('m-temp-main'),
  mElevMain: document.getElementById('m-elev-main'),
  mDaMain: document.getElementById('m-da-main'),
  mDewpMain: document.getElementById('m-dewp-main'),
  // Page 2
  aName: document.getElementById('a-name'),
  aCodes: document.getElementById('a-codes'),
  aFavSummary: document.getElementById('a-fav-summary'),
  aRunwaysList: document.getElementById('a-runways-list'),
  aDms: document.getElementById('a-dms'),
  aElev: document.getElementById('a-elev'),
  aMag: document.getElementById('a-mag'),
  aFreqs: document.getElementById('a-freqs'),
  runwayDiagramSvg: document.getElementById('runway-diagram-svg'),
  diagramCaption: document.getElementById('diagram-caption'),
  // Page 3 (TAF)
  tSrc: document.getElementById('t-src'),
  tValid: document.getElementById('t-valid'),
  tafRows: document.getElementById('taf-rows'),
  // Page 4 (TFR)
  tfrSummary: document.getElementById('tfr-summary'),
  tfrMeta: document.getElementById('tfr-meta'),
  tfrRows: document.getElementById('tfr-rows'),
  // Page 5 (Solar)
  sPhase: document.getElementById('s-phase'),
  sNext: document.getElementById('s-next'),
  sDaylight: document.getElementById('s-daylight'),
  sDawn: document.getElementById('s-dawn'),
  sRise: document.getElementById('s-rise'),
  sNoon: document.getElementById('s-noon'),
  sDusk: document.getElementById('s-dusk'),
  sSet: document.getElementById('s-set'),
  sNight: document.getElementById('s-night'),
  sunBar: document.getElementById('sun-bar'),
  // Dialog
  dialog: document.getElementById('airport-dialog'),
  dialogTitle: document.getElementById('dialog-title'),
  dialogCloseBtn: document.getElementById('dialog-close-btn'),
  dialogDoneBtn: document.getElementById('dialog-done-btn'),
  dialogHelperNote: document.getElementById('dialog-helper-note'),
  searchForm: document.getElementById('airport-search-form'),
  airportInput: document.getElementById('airport-input'),
  airportAddRotBtn: document.getElementById('airport-add-rot-btn'),
  addPageChecks: [...document.querySelectorAll('#add-pages-bar input[type="checkbox"]')],
  rotationHeading: document.getElementById('rotation-heading'),
  rotationHint: document.getElementById('rotation-hint'),
  rotationClearBtn: document.getElementById('rotation-clear-btn'),
  rotationAddCurrentBtn: document.getElementById('rotation-add-current-btn'),
  speedPills: [...document.querySelectorAll('.speed-pill')],
  rotationChips: document.getElementById('rotation-chips'),
  recentSection: document.getElementById('recent-section'),
  recentChips: document.getElementById('recent-chips'),
  searchResults: document.getElementById('search-results')
};

function createSvgEl(tag, attrs = {}) {
  const node = document.createElementNS(SVG_NS, tag);
  for (const [k, v] of Object.entries(attrs)) {
    node.setAttribute(k, String(v));
  }
  return node;
}

function sanitizeRotationIds(list) {
  const seen = new Set();
  const cleaned = [];
  for (const raw of list || []) {
    const id = String(raw || '').trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
    if (id.length >= 3 && id.length <= 4 && !seen.has(id)) {
      seen.add(id);
      cleaned.push(id);
      if (cleaned.length >= MAX_ROTATION_AIRPORTS) break;
    }
  }
  return cleaned;
}

function sanitizePageMask(mask) {
  const n = Number(mask);
  if (!Number.isFinite(n) || n <= 0) return DEFAULT_PAGE_MASK;
  return (Math.trunc(n) & DEFAULT_PAGE_MASK) | 1;
}

function getAirportPageMask(id) {
  const cleanId = String(id || state.airportId || '').trim().toUpperCase();
  if (cleanId && Object.prototype.hasOwnProperty.call(state.airportPages, cleanId)) {
    return sanitizePageMask(state.airportPages[cleanId]);
  }
  return DEFAULT_PAGE_MASK;
}

function getEnabledPages(id) {
  const mask = getAirportPageMask(id);
  return PAGE_DEFS.filter((p) => (mask & p.bit) !== 0).map((p) => p.num);
}

function getDraftPageMask() {
  let mask = 1;
  for (const chk of els.addPageChecks) {
    const bit = Number(chk.dataset.pageBit);
    if (chk.checked && Number.isFinite(bit)) mask |= bit;
  }
  return sanitizePageMask(mask);
}

function maxEnabledPagesInRotation() {
  if (state.rotationList.length < 2) {
    return getEnabledPages(state.airportId).length;
  }
  return Math.max(1, ...state.rotationList.map((id) => getEnabledPages(id).length));
}

function updatePageTabStates() {
  const enabled = getEnabledPages(state.airportId);
  els.tabs.forEach((tab, idx) => {
    const pageNum = idx + 1;
    const isIncluded = enabled.includes(pageNum);
    tab.classList.toggle('page-excluded', !isIncluded);
    tab.title = isIncluded
      ? `Show page ${pageNum}`
      : `Page ${pageNum} excluded for ${state.airportId} in auto-cycle (click to preview)`;
  });
}

function setAirportPageBit(id, bit, enabled) {
  if (bit === 1) return;
  const cur = getAirportPageMask(id);
  const next = sanitizePageMask(enabled ? (cur | bit) : (cur & ~bit));
  if (next === DEFAULT_PAGE_MASK) {
    delete state.airportPages[id];
  } else {
    state.airportPages[id] = next;
  }
  if (id === state.airportId) {
    updatePageTabStates();
    if (!getEnabledPages(id).includes(state.page)) {
      setPage(1, { fromAuto: true });
    }
  }
  if (state.autoCycle && state.airportRotateSec > 1) {
    state.airportRotateSec = normalizeAirportRotateSec(state.airportRotateSec);
  }
  updateAirportRotateButton();
  rescheduleRotationTimers();
  syncUrlAndStorage();
}

function loadPreferences() {
  const params = new URLSearchParams(window.location.search);
  const urlId = params.get('id');
  const urlIds = params.get('ids');
  const urlPm = params.get('pm');
  const urlRot = Number(params.get('rot'));
  const urlPage = Number(params.get('page'));
  const urlDemo = params.get('demo');

  let savedAirport = null;
  try {
    savedAirport = localStorage.getItem('miniMetarAirport');
    const savedRecents = JSON.parse(localStorage.getItem('miniMetarRecents') || '[]');
    if (Array.isArray(savedRecents)) state.recentAirports = savedRecents.slice(0, 8);
    const savedUnit = localStorage.getItem('miniMetarTempUnit');
    if (savedUnit === 'C' || savedUnit === 'F') state.tempUnit = savedUnit;
    const savedRot = JSON.parse(localStorage.getItem('miniMetarRotationList') || '[]');
    if (Array.isArray(savedRot)) state.rotationList = sanitizeRotationIds(savedRot);
    const savedPages = JSON.parse(localStorage.getItem('miniMetarAirportPages') || '{}');
    if (savedPages && typeof savedPages === 'object' && !Array.isArray(savedPages)) {
      for (const [k, v] of Object.entries(savedPages)) {
        const cleanId = String(k || '').trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
        const mask = sanitizePageMask(v);
        if (cleanId.length >= 3 && cleanId.length <= 4 && mask !== DEFAULT_PAGE_MASK) {
          state.airportPages[cleanId] = mask;
        }
      }
    }
    const savedRotSec = Number(localStorage.getItem('miniMetarAirportRotateSec'));
    if (AIRPORT_ROTATE_OPTIONS.includes(savedRotSec)) state.airportRotateSec = savedRotSec;
    const savedAutoCycle = localStorage.getItem('miniMetarAutoCycle');
    if (savedAutoCycle === '1') state.autoCycle = true;
    const savedPreview = localStorage.getItem('miniMetarPreviewMode');
    const pIdx = PREVIEW_MODES.indexOf(savedPreview);
    if (pIdx >= 0) state.previewIdx = pIdx;
  } catch {
    state.recentAirports = [];
  }

  if (urlIds) {
    state.rotationList = sanitizeRotationIds(urlIds.split(','));
  }
  if (urlPm) {
    for (const pair of urlPm.split(',')) {
      const [rawId, rawMask] = pair.split(':');
      const cleanId = String(rawId || '').trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
      const mask = sanitizePageMask(rawMask);
      if (cleanId.length >= 3 && cleanId.length <= 4) {
        if (mask === DEFAULT_PAGE_MASK) delete state.airportPages[cleanId];
        else state.airportPages[cleanId] = mask;
      }
    }
  }
  if (AIRPORT_ROTATE_OPTIONS.includes(urlRot)) {
    state.airportRotateSec = urlRot;
  }
  if (state.rotationList.length < 2) {
    state.airportRotateSec = 0;
  }
  if (state.autoCycle && state.airportRotateSec > 1) {
    state.airportRotateSec = normalizeAirportRotateSec(state.airportRotateSec);
  }

  const fallbackId = state.rotationList[0] || 'KPAO';
  state.airportId = (urlId || savedAirport || fallbackId).toUpperCase();
  state.page = urlPage >= 1 && urlPage <= PAGE_COUNT ? urlPage : 1;
  state.demo = urlDemo === '1';
}

function syncUrlAndStorage() {
  const url = new URL(window.location.href);
  url.searchParams.set('id', state.airportId);
  url.searchParams.set('page', String(state.page));
  if (state.rotationList.length > 0) url.searchParams.set('ids', state.rotationList.join(','));
  else url.searchParams.delete('ids');

  const customMasks = Object.entries(state.airportPages)
    .filter(([, mask]) => sanitizePageMask(mask) !== DEFAULT_PAGE_MASK)
    .map(([id, mask]) => `${id}:${sanitizePageMask(mask)}`);
  if (customMasks.length > 0) url.searchParams.set('pm', customMasks.join(','));
  else url.searchParams.delete('pm');

  if (state.airportRotateSec > 0) url.searchParams.set('rot', String(state.airportRotateSec));
  else url.searchParams.delete('rot');
  if (state.demo) url.searchParams.set('demo', '1');
  else url.searchParams.delete('demo');
  window.history.replaceState({}, '', url);

  try {
    localStorage.setItem('miniMetarAirport', state.airportId);
    localStorage.setItem('miniMetarRecents', JSON.stringify(state.recentAirports));
    localStorage.setItem('miniMetarTempUnit', state.tempUnit);
    localStorage.setItem('miniMetarRotationList', JSON.stringify(state.rotationList));
    localStorage.setItem('miniMetarAirportPages', JSON.stringify(state.airportPages));
    localStorage.setItem('miniMetarAirportRotateSec', String(state.airportRotateSec));
    localStorage.setItem('miniMetarAutoCycle', state.autoCycle ? '1' : '0');
    localStorage.setItem('miniMetarPreviewMode', PREVIEW_MODES[state.previewIdx] || 'desk');
  } catch {
    // Ignore storage quota errors
  }
}

function recordRecent(id) {
  state.recentAirports = [id, ...state.recentAirports.filter((x) => x !== id)].slice(0, 8);
}

function setBanner(text, isError = false) {
  if (!text) {
    els.statusBanner.classList.add('hidden');
    els.statusBanner.classList.remove('error');
    els.statusBanner.textContent = '';
    return;
  }
  els.statusBanner.textContent = text;
  els.statusBanner.classList.remove('hidden');
  els.statusBanner.classList.toggle('error', isError);
}

function formatClockHHMM(date, timeZone) {
  try {
    return new Intl.DateTimeFormat('en-US', {
      timeZone,
      hour: '2-digit',
      minute: '2-digit',
      hour12: false
    }).format(date);
  } catch {
    return date.toISOString().slice(11, 16);
  }
}

function formatRelativeAge(obsIso) {
  if (!obsIso) return { text: 'NO DATA', stale: true };
  const diffMin = Math.max(0, Math.round((Date.now() - Date.parse(obsIso)) / 60000));
  if (diffMin < 1) return { text: 'JUST NOW', stale: false };
  if (diffMin < 60) return { text: `${diffMin}M AGO`, stale: false };
  const hrs = Math.floor(diffMin / 60);
  const mins = diffMin % 60;
  return { text: `${hrs}H${mins}M AGO`, stale: diffMin > 70 };
}

function updateClocks() {
  const data = state.data;
  const tz = data?.time?.timeZone || 'UTC';
  const abbr = data?.time?.abbr || 'UTC';
  const now = new Date();

  els.hdrLocalTime.textContent = formatClockHHMM(now, tz);
  els.hdrLocalTz.textContent = 'LOCAL';
  els.hdrLocalWrap.title = `${data?.airport?.name || ''} Local Time (${abbr}, ${tz})`;

  if (data?.metar?.obsTimeIso) {
    const obsDate = new Date(data.metar.obsTimeIso);
    const localObs = formatClockHHMM(obsDate, tz);
    const zuluObs = `${String(obsDate.getUTCHours()).padStart(2, '0')}${String(obsDate.getUTCMinutes()).padStart(2, '0')}Z`;
    const age = formatRelativeAge(data.metar.obsTimeIso);

    els.hdrMetarTime.textContent = localObs;
    els.hdrMetarAge.textContent = 'METAR';
    els.hdrMetarWrap.classList.toggle('stale', age.stale);
    els.hdrMetarWrap.title = `METAR issued ${localObs} ${abbr} (${zuluObs}, ${age.text})`;
  } else {
    els.hdrMetarTime.textContent = '--:--';
    els.hdrMetarAge.textContent = 'NO METAR';
    els.hdrMetarWrap.classList.add('stale');
  }
}

function formatLedWind(wind) {
  if (!wind) return '--';
  if (wind.isCalm) return 'Calm';
  const dir = wind.isVariable
    ? 'VRB'
    : wind.dirTrue !== null
      ? `${String(wind.dirTrue === 0 ? 360 : wind.dirTrue).padStart(3, '0')}`
      : '---';
  const gust = wind.gustKt ? `G${wind.gustKt}` : '';
  const span =
    wind.varFrom !== null && wind.varTo !== null
      ? ` (${String(wind.varFrom).padStart(3, '0')}–${String(wind.varTo).padStart(3, '0')})`
      : '';
  return `${dir} @ ${wind.speedKt}${gust} kt${span}`;
}

function formatLedClouds(clouds) {
  if (!clouds || !Array.isArray(clouds.layers) || clouds.layers.length === 0) {
    return clouds?.summary || 'Sky Clear';
  }
  if (clouds.layers.length === 1) {
    const l = clouds.layers[0];
    if (l.cover === 'SKC' || l.cover === 'CLR' || l.cover === 'NSC' || l.cover === 'NCD') {
      return CLOUD_PLAIN_WORDS[l.cover] || l.plain;
    }
    const word = CLOUD_PLAIN_WORDS[l.cover] || l.cover;
    return l.baseFt !== null ? `${word} at ${l.baseFt.toLocaleString('en-US')}` : word;
  }
  return clouds.layers
    .slice(0, 3)
    .map((l) => {
      const word = CLOUD_PLAIN_WORDS[l.cover] || l.cover;
      return l.baseFt !== null ? `${word} at ${l.baseFt.toLocaleString('en-US')}` : word;
    })
    .join(', ');
}

function formatLedVisibility(vis) {
  if (!vis) return '--';
  if (vis.sm === null) return vis.plain || '--';
  if (vis.isPlus) return `${vis.sm}+SM`;
  return `${vis.sm}SM`;
}

function formatLedTemp(tempObj, keyC, keyF) {
  if (!tempObj) return '--';
  const val = state.tempUnit === 'C' ? tempObj[keyC] : tempObj[keyF];
  if (val === null || val === undefined) return '--';
  return `${val.toFixed(1)}${state.tempUnit}`;
}

function formatLedDa(daObj) {
  if (!daObj || daObj.densityAltitudeFt === null) return 'Unavailable';
  const ft = daObj.densityAltitudeFt;
  const sign = ft > 0 ? '+' : '';
  return `${sign}${ft.toLocaleString('en-US')}FT`;
}

function renderRunwayDiagram(data) {
  const svg = els.runwayDiagramSvg;
  svg.textContent = '';

  const cx = 90;
  const cy = 90;
  const radius = 66;

  svg.appendChild(
    createSvgEl('circle', {
      cx, cy, r: radius,
      fill: '#020305', stroke: '#1f2d40', 'stroke-width': 1.5
    })
  );

  for (const [label, angle] of [['N', 0], ['E', 90], ['S', 180], ['W', 270]]) {
    const rad = ((angle - 90) * Math.PI) / 180;
    const tx = cx + (radius + 11) * Math.cos(rad);
    const ty = cy + (radius + 11) * Math.sin(rad) + 3.5;
    const t = createSvgEl('text', {
      x: tx, y: ty, 'text-anchor': 'middle', fill: '#7f91a8',
      'font-size': '9', 'font-weight': '700'
    });
    t.textContent = label;
    svg.appendChild(t);
  }

  const favId = data.favorable?.id || null;
  const fixedRunways = (data.runways || []).filter((r) => !r.isHelipad && r.ends.length > 0);
  const maxLen = Math.max(1, ...fixedRunways.map((r) => r.lengthFt || 4000));

  const renderOrder = fixedRunways
    .map((rwy, idx) => ({ rwy, idx, isFav: rwy.ends.some((e) => e.id === favId) }))
    .sort((a, b) => Number(a.isFav) - Number(b.isFav));

  renderOrder.forEach(({ rwy, idx, isFav }) => {
    const endA = rwy.ends[0];
    const heading = endA?.headingMag ?? 0;
    const halfLen = 28 + ((rwy.lengthFt || 4000) / maxLen) * 22;

    const offset = fixedRunways.length > 1 ? (idx - (fixedRunways.length - 1) / 2) * 7 : 0;
    const perpRad = (heading * Math.PI) / 180;
    const ox = offset * Math.cos(perpRad);
    const oy = offset * Math.sin(perpRad);

    const g = createSvgEl('g', {
      transform: `translate(${ox}, ${oy}) rotate(${heading} ${cx} ${cy})`
    });

    g.appendChild(
      createSvgEl('rect', {
        x: cx - 3.5, y: cy - halfLen, width: 7, height: halfLen * 2, rx: 1.5,
        fill: isFav ? '#24ec52' : '#4b5563',
        stroke: isFav ? '#86efac' : '#9ca3af',
        'stroke-width': 0.8
      })
    );
    svg.appendChild(g);

    for (const end of rwy.ends) {
      if (end.headingMag === null) continue;
      const angleDeg = (end.headingMag + 180) % 360;
      const rad = ((angleDeg - 90) * Math.PI) / 180;
      const lx = cx + ox + (halfLen + 9) * Math.cos(rad);
      const ly = cy + oy + (halfLen + 9) * Math.sin(rad) + 3;
      const lbl = createSvgEl('text', {
        x: lx, y: ly, 'text-anchor': 'middle',
        fill: end.id === favId ? '#24ec52' : '#cbd5e1',
        'font-size': '8.5', 'font-weight': '700'
      });
      lbl.textContent = end.id;
      svg.appendChild(lbl);
    }
  });

  const wind = data.metar?.wind;
  if (data.windDirMag !== null && wind && !wind.isCalm) {
    const wg = createSvgEl('g', {
      transform: `rotate(${data.windDirMag} ${cx} ${cy})`
    });
    wg.appendChild(
      createSvgEl('line', {
        x1: cx, y1: cy - radius + 3, x2: cx, y2: cy - 22,
        stroke: '#4da3ff', 'stroke-width': 2.5, 'stroke-linecap': 'round'
      })
    );
    wg.appendChild(
      createSvgEl('polygon', {
        points: `${cx},${cy - 17} ${cx - 4.5},${cy - 27} ${cx + 4.5},${cy - 27}`,
        fill: '#4da3ff'
      })
    );
    svg.appendChild(wg);
    els.diagramCaption.textContent = `${String(data.windDirMag).padStart(3, '0')}°M @ ${wind.speedKt}kt`;
  } else if (wind?.isCalm) {
    els.diagramCaption.textContent = 'Calm winds';
  } else {
    els.diagramCaption.textContent = 'Variable wind';
  }
}

function renderStation(data) {
  state.data = data;
  const a = data.airport;
  const m = data.metar;

  // Header Top Bar
  els.hdrAirportId.textContent = a.displayId;
  els.hdrAirportBlock.title = `${a.name}${a.state ? `, ${a.state}` : ''}`;

  const fltCode = m?.flightRules?.code || 'UNK';
  els.hdrFlightRules.setAttribute('data-cat', fltCode);
  els.hdrFltCode.textContent = fltCode;
  els.hdrFlightRules.title = m?.flightRules?.plain || 'Flight category unavailable';

  // Status banner (nearby METAR, stale cache, or Demo)
  const notices = [];
  if (data.demo) notices.push('DEMO MODE (offline sample data)');
  if (data.stale) notices.push('Showing cached weather (upstream delay)');
  if (data.metarSource?.isNearby) {
    notices.push(
      `No on-field METAR at ${a.displayId}; using ${data.metarSource.icaoId} (${data.metarSource.distanceNm} nm, ${data.metarSource.bearing}°)`
    );
  }
  setBanner(notices.join(' · '), false);

  const aptDisplayName = a.state ? `${a.name}, ${a.state}` : a.name;
  if (els.mAptName) els.mAptName.textContent = aptDisplayName;

  // Page 1: Airport Name + 4 LED Rows
  if (m) {
    els.mWindMain.textContent = formatLedWind(m.wind);
    if (m.weather?.raw) {
      els.mWxPill.textContent = m.weather.plain;
      els.mWxPill.classList.remove('hidden');
    } else {
      els.mWxPill.classList.add('hidden');
    }

    const cloudText = formatLedClouds(m.clouds);
    els.mCloudsMain.textContent = cloudText;
    els.mCloudsMain.classList.toggle('compact-val', cloudText.length > 34);
    els.mVisMain.textContent = formatLedVisibility(m.visibility);
    els.mAltimMain.textContent =
      m.altimeter?.inHg !== null ? m.altimeter.inHg.toFixed(2) : '--';
    els.mTempMain.textContent = formatLedTemp(m.temperature, 'tempC', 'tempF');
    els.mDewpMain.textContent = formatLedTemp(m.temperature, 'dewpC', 'dewpF');
    els.mElevMain.textContent =
      a.elevationFt !== null ? `${a.elevationFt.toLocaleString('en-US')}FT` : '--';
    els.mDaMain.textContent = formatLedDa(m.densityAltitude);
  } else {
    els.mWindMain.textContent = 'No METAR';
    els.mWxPill.classList.add('hidden');
    els.mCloudsMain.textContent = '--';
    els.mVisMain.textContent = '--';
    els.mAltimMain.textContent = '--';
    els.mTempMain.textContent = '--';
    els.mDewpMain.textContent = '--';
    els.mElevMain.textContent =
      a.elevationFt !== null ? `${a.elevationFt.toLocaleString('en-US')}FT` : '--';
    els.mDaMain.textContent = '--';
  }

  // Page 2: Airport Info
  els.aName.textContent = aptDisplayName;
  const codeList = [];
  if (a.icaoId) codeList.push(a.icaoId);
  if (a.faaId && a.faaId !== a.icaoId) codeList.push(`FAA:${a.faaId}`);
  els.aCodes.textContent = codeList.length ? `(${codeList.join(' / ')})` : '';

  els.aFavSummary.textContent = data.favorableSummary || '--';
  els.aDms.textContent = a.dms || '--';
  els.aElev.textContent =
    a.elevationFt !== null ? `${a.elevationFt.toLocaleString('en-US')}FT` : '--';
  els.aMag.textContent = a.magdec || '--';
  els.aFreqs.textContent =
    a.frequencies && a.frequencies.length > 0
      ? a.frequencies.map((f) => `${f.label} ${f.freq}`).join(' · ')
      : 'N/A';

  els.aRunwaysList.textContent = '';
  const favId = data.favorable?.id || null;
  const visibleRwys = (data.runways || []).slice(0, 6);
  const p2Rows = els.aRunwaysList.closest('.led-p2-rows');
  if (p2Rows) {
    const n = visibleRwys.length;
    p2Rows.dataset.rwyDensity = n >= 5 ? 'dense' : n === 4 ? 'high' : n === 3 ? 'med' : 'norm';
  }
  if (visibleRwys.length === 0) {
    els.aRunwaysList.textContent = 'No runway records available';
  } else {
    for (const rwy of visibleRwys) {
      const chip = document.createElement('span');
      const hasFav = rwy.ends.some((e) => e.id === favId);
      chip.className = hasFav ? 'rwy-chip favored' : 'rwy-chip';

      const dim = rwy.lengthFt && rwy.widthFt ? `${rwy.lengthFt}x${rwy.widthFt}` : (rwy.dimension || '');
      let windTxt = '';
      if (!rwy.isHelipad && rwy.ends.length > 0) {
        const bestEnd = rwy.ends.find((e) => e.id === favId) || rwy.ends[0];
        if (bestEnd.headwindKt !== null) {
          const hw = bestEnd.headwindKt >= 0 ? `${bestEnd.headwindKt}HW` : `${Math.abs(bestEnd.headwindKt)}TW`;
          const xw = bestEnd.crosswindAbsKt > 0 ? `/${bestEnd.crosswindAbsKt}${bestEnd.crosswindSide[0]}XW` : '';
          windTxt = ` [${bestEnd.id}${bestEnd.id === favId ? '★' : ''} ${hw}${xw}]`;
        }
      }
      chip.textContent = `${rwy.id} ${dim} ${rwy.surfacePlain}${windTxt}`;
      els.aRunwaysList.appendChild(chip);
    }
  }

  renderRunwayDiagram(data);
  renderTaf(data);
  renderTfrs(data);
  renderSolar(data);
  updateClocks();
}

function renderTaf(data) {
  const taf = data.taf;
  els.tafRows.textContent = '';

  if (!taf || !Array.isArray(taf.periods) || taf.periods.length === 0) {
    els.tSrc.textContent = `${data.airport.displayId} (None)`;
    els.tValid.textContent = '';
    const empty = document.createElement('div');
    empty.className = 'subpage-empty';
    empty.textContent = 'No TAF available near this airport';
    els.tafRows.appendChild(empty);
    return;
  }

  els.tSrc.textContent = taf.isNearby
    ? `${taf.icaoId} (${taf.distanceNm} nm ${taf.bearing}°)`
    : taf.icaoId || data.airport.displayId;
  els.tValid.textContent = taf.validWindowLocal ? `Valid ${taf.validWindowLocal}` : '';

  for (const p of taf.periods.slice(0, 5)) {
    const row = document.createElement('div');
    row.className = 'taf-row';

    const pill = document.createElement('span');
    pill.className = 'taf-flt-pill';
    pill.dataset.cat = p.flightRules?.code || 'UNK';
    pill.textContent = p.flightRules?.code || 'UNK';

    const timeEl = document.createElement('span');
    timeEl.className = 'taf-time';
    timeEl.textContent = p.windowLabel;

    const windEl = document.createElement('span');
    windEl.className = 'taf-wind';
    windEl.textContent = p.windShort === 'Calm' ? 'Calm' : `${p.windShort} kt`;

    const skyEl = document.createElement('span');
    skyEl.className = 'taf-sky truncate';
    const wxPart = p.weather?.raw ? `${p.weather.plain} · ` : '';
    const cloudPart = p.clouds?.summary || p.cloudsShort || 'SKC';
    skyEl.textContent = `${p.visShort} · ${wxPart}${cloudPart}`;

    row.append(pill, timeEl, windEl, skyEl);
    els.tafRows.appendChild(row);
  }
}

function renderTfrs(data) {
  const tfrs = data.tfrs;
  els.tfrRows.textContent = '';

  if (!tfrs || tfrs.unavailable) {
    els.tfrSummary.textContent = 'UNAVAILABLE';
    els.tfrSummary.className = 'tfr-status-pill warning';
    els.tfrMeta.textContent = 'FAA feed unreachable';
    const empty = document.createElement('div');
    empty.className = 'subpage-empty';
    empty.textContent = 'FAA TFR service temporarily unavailable';
    els.tfrRows.appendChild(empty);
    return;
  }

  els.tfrMeta.textContent = `${tfrs.totalActiveUs} active US`;

  if (!tfrs.items || tfrs.items.length === 0) {
    els.tfrSummary.textContent = 'CLEAR';
    els.tfrSummary.className = 'tfr-status-pill clear';

    const card = document.createElement('div');
    card.className = 'tfr-clear-card';
    const title = document.createElement('div');
    title.className = 'tfr-clear-title';
    title.textContent = `NO ACTIVE TFRs WITHIN ${tfrs.radiusNm || 100} NM`;
    const sub = document.createElement('div');
    sub.className = 'tfr-clear-sub';
    sub.textContent = `Checked FAA active TFR feed (${tfrs.totalActiveUs} nationwide)`;
    card.append(title, sub);
    els.tfrRows.appendChild(card);
    return;
  }

  const hasCritical = tfrs.items.some((t) => t.isInside || t.severity === 'critical');
  els.tfrSummary.textContent = `${tfrs.nearbyCount} ACTIVE`;
  els.tfrSummary.className = `tfr-status-pill ${hasCritical ? 'critical' : 'warning'}`;

  for (const item of tfrs.items.slice(0, 4)) {
    const row = document.createElement('a');
    row.className = `tfr-row ${item.severity || 'warning'}`;
    row.href = item.url || 'https://tfr.faa.gov/';
    row.target = '_blank';
    row.rel = 'noopener noreferrer';

    const typePill = document.createElement('span');
    typePill.className = `tfr-type-pill ${item.severity || 'warning'}`;
    typePill.textContent = item.isInside ? 'OVER FIELD' : (item.type || 'TFR');

    const distEl = document.createElement('span');
    distEl.className = 'tfr-dist';
    if (item.edgeDistanceNm !== null && item.edgeDistanceNm !== undefined) {
      distEl.textContent = item.isInside
        ? '0 nm'
        : `${item.edgeDistanceNm} nm ${item.cardinal || ''}`.trim();
    } else {
      distEl.textContent = item.state || '';
    }

    const idEl = document.createElement('span');
    idEl.className = 'tfr-id';
    idEl.textContent = item.notamId;

    const titleEl = document.createElement('span');
    titleEl.className = 'tfr-title truncate';
    titleEl.textContent = item.title;

    row.append(typePill, distEl, idEl, titleEl);
    els.tfrRows.appendChild(row);
  }
}

function renderSolar(data) {
  const s = data.solar;
  els.sunBar.textContent = '';

  if (!s) {
    els.sPhase.textContent = '--';
    els.sNext.textContent = 'Unavailable';
    els.sDaylight.textContent = '';
    els.sDawn.textContent = '--:--';
    els.sRise.textContent = '--:--';
    els.sNoon.textContent = '--:--';
    els.sDusk.textContent = '--:--';
    els.sSet.textContent = '--:--';
    els.sNight.textContent = '--:--';
    return;
  }

  els.sPhase.textContent = s.phase || 'NIGHT';
  els.sPhase.dataset.phase = s.phase || 'NIGHT';
  els.sNext.textContent = s.nextEvent?.text || '';
  els.sDaylight.textContent = s.daylightText ? `Daylight ${s.daylightText}` : '';

  els.sDawn.textContent = s.civilDawn?.localHHMM || '--:--';
  els.sRise.textContent = s.sunrise?.localHHMM || '--:--';
  els.sNoon.textContent = s.solarNoon?.localHHMM || '--:--';
  els.sSet.textContent = s.sunset?.localHHMM || '--:--';
  els.sDusk.textContent = s.civilDusk?.localHHMM || '--:--';
  els.sNight.textContent = s.nightCurrencyStart?.localHHMM || '--:--';

  const b = s.bar;
  if (b && b.civilDawnPct !== null && b.sunrisePct !== null && b.sunsetPct !== null && b.civilDuskPct !== null) {
    const addSeg = (cls, startPct, endPct) => {
      const w = Math.max(0, endPct - startPct);
      if (w <= 0) return;
      const seg = document.createElement('div');
      seg.className = `sun-bar-seg ${cls}`;
      seg.style.left = `${startPct}%`;
      seg.style.width = `${w}%`;
      els.sunBar.appendChild(seg);
    };
    addSeg('sun-bar-twilight', b.civilDawnPct, b.sunrisePct);
    addSeg('sun-bar-day', b.sunrisePct, b.sunsetPct);
    addSeg('sun-bar-twilight', b.sunsetPct, b.civilDuskPct);

    if (b.nowPct !== null) {
      const marker = document.createElement('div');
      marker.className = 'sun-bar-now';
      marker.style.left = `${Math.max(1, Math.min(99, b.nowPct))}%`;
      els.sunBar.appendChild(marker);
    }
  }
}

async function fetchAndRenderStation(id, { silent = false, resetToPage1 = false } = {}) {
  const cleanId = (id || state.airportId || 'KPAO').trim().toUpperCase();
  clearTimeout(state.retryTimer);
  state.retryTimer = null;

  try {
    const query = `/api/station?id=${encodeURIComponent(cleanId)}${state.demo ? '&demo=1' : ''}`;
    const res = await fetch(query);
    const contentType = res.headers.get('content-type') || '';
    const payload = contentType.includes('application/json') ? await res.json() : null;

    if (!res.ok || !payload) {
      const msg =
        payload?.error ||
        (res.ok
          ? `Unexpected response format for ${cleanId}`
          : `Temporarily unable to reach server (HTTP ${res.status}).`);

      if (silent && state.data) {
        setBanner('Refresh delayed — retrying…', false);
        state.retryTimer = setTimeout(() => fetchAndRenderStation(cleanId, { silent: true }), 5000);
        return false;
      }

      setBanner(`${msg} Please retry.`, true);
      if (!silent) rescheduleRotationTimers();
      return false;
    }

    state.airportId = payload.airport.displayId;
    if (!silent) {
      state.pagesShownForAirport = 0;
    }
    if (resetToPage1 || !getEnabledPages(state.airportId).includes(state.page)) {
      setPage(1, { fromAuto: true });
    }
    recordRecent(state.airportId);
    syncUrlAndStorage();
    renderStation(payload);
    updatePageTabStates();
    updateAirportRotateButton();
    if (els.dialog.open) renderRotationChips();
    if (!silent) rescheduleRotationTimers();
    return true;
  } catch (err) {
    if (silent && state.data) {
      setBanner('Refresh delayed — retrying…', false);
      state.retryTimer = setTimeout(() => fetchAndRenderStation(cleanId, { silent: true }), 5000);
      return false;
    }
    setBanner(`Network error loading ${cleanId}: ${err.message}`, true);
    if (!silent) rescheduleRotationTimers();
    return false;
  }
}

function stepPage(delta, opts = {}) {
  const enabled = getEnabledPages(state.airportId);
  if (enabled.length <= 1) {
    if (state.page !== 1) setPage(1, opts);
    return;
  }
  const curIdx = enabled.indexOf(state.page);
  let targetPage;
  if (curIdx >= 0) {
    targetPage = enabled[(curIdx + delta + enabled.length) % enabled.length];
  } else if (delta >= 0) {
    targetPage = enabled.find((p) => p > state.page) ?? enabled[0];
  } else {
    const rev = [...enabled].reverse();
    targetPage = rev.find((p) => p < state.page) ?? enabled[enabled.length - 1];
  }
  setPage(targetPage, opts);
}

function setPage(pageNum, { fromAuto = false } = {}) {
  state.page = pageNum >= 1 && pageNum <= PAGE_COUNT ? pageNum : 1;
  for (const pageEl of els.pages) {
    const isMatch = Number(pageEl.dataset.page) === state.page;
    pageEl.hidden = !isMatch;
    pageEl.classList.toggle('active', isMatch);
  }
  els.tabs.forEach((tab, idx) => {
    const active = state.page === idx + 1;
    tab.classList.toggle('active', active);
    tab.setAttribute('aria-selected', String(active));
  });
  syncUrlAndStorage();
  if (!fromAuto) {
    rescheduleRotationTimers();
  }
}

function formatDuration(sec) {
  if (!sec || sec <= 0) return 'Off';
  if (sec === 1) return '1 Loop';
  const m = Math.floor(sec / 60);
  const s = sec % 60;
  if (m === 0) return `${s}s`;
  return s === 0 ? `${m}m` : `${m}m${s}s`;
}

function minAirportRotateSec() {
  return state.autoCycle ? maxEnabledPagesInRotation() * CYCLE_INTERVAL_SEC : 0;
}

function normalizeAirportRotateSec(sec) {
  if (!sec || sec <= 0) return 0;
  if (sec === 1) return 1;
  const minSec = minAirportRotateSec();
  return minSec > 0 && sec < minSec ? minSec : sec;
}

function toggleTempUnit() {
  state.tempUnit = state.tempUnit === 'F' ? 'C' : 'F';
  els.unitToggleBtn.textContent = `°${state.tempUnit}`;
  syncUrlAndStorage();
  if (state.data) renderStation(state.data);
}

function toggleAutoCycle() {
  state.autoCycle = !state.autoCycle;
  els.autoCycleBtn.classList.toggle('active', state.autoCycle);
  els.autoCycleBtn.textContent = state.autoCycle ? `Pages: ${CYCLE_INTERVAL_SEC}s` : 'Pages: Off';

  if (state.autoCycle && state.airportRotateSec > 1) {
    state.airportRotateSec = normalizeAirportRotateSec(state.airportRotateSec);
  }
  state.pagesShownForAirport = 0;
  rescheduleRotationTimers();
  updateAirportRotateButton();
  syncUrlAndStorage();
}

function showRotationHint(msg) {
  els.rotationHint.textContent = msg;
  clearTimeout(state.hintTimer);
  if (msg) {
    state.hintTimer = setTimeout(() => {
      els.rotationHint.textContent = '';
    }, 2800);
  }
}

function updateAirportRotateButton() {
  const count = state.rotationList.length;
  const minSec = minAirportRotateSec();
  const active = state.airportRotateSec > 0 && count >= 2;
  els.airportRotateBtn.classList.toggle('active', active);
  els.airportListBtn.classList.toggle('active', count >= 2);
  els.airportListBtn.textContent = `Airports (${count}/${MAX_ROTATION_AIRPORTS})`;

  if (active) {
    const idx = state.rotationList.indexOf(state.airportId);
    const pos = idx >= 0 ? `${idx + 1}/${count}` : `${count}`;
    els.airportRotateBtn.textContent = `Rotate: ${formatDuration(state.airportRotateSec)} (${pos})`;
  } else {
    els.airportRotateBtn.textContent = 'Rotate: Off';
  }

  for (const pill of els.speedPills) {
    const sec = Number(pill.dataset.rotSec);
    pill.classList.toggle('active', sec === state.airportRotateSec);
    const tooShort = sec > 1 && sec < minSec;
    pill.disabled = tooShort;
    pill.title = tooShort
      ? `Minimum ${formatDuration(minSec)} (${maxEnabledPagesInRotation()} pages x ${CYCLE_INTERVAL_SEC}s) while page auto-cycle is on`
      : '';
  }
}

function rescheduleRotationTimers() {
  if (state.cycleTimer) {
    clearTimeout(state.cycleTimer);
    state.cycleTimer = null;
  }
  if (state.airportRotateTimer) {
    clearTimeout(state.airportRotateTimer);
    state.airportRotateTimer = null;
  }

  const rotActive = state.airportRotateSec > 0 && state.rotationList.length >= 2;
  const curEnabled = getEnabledPages(state.airportId);

  if (state.autoCycle && rotActive) {
    const pagesPerAirport = state.airportRotateSec === 1
      ? curEnabled.length
      : Math.max(curEnabled.length, Math.round(state.airportRotateSec / CYCLE_INTERVAL_SEC));
    state.cycleTimer = setTimeout(async () => {
      state.pagesShownForAirport += 1;
      if (state.pagesShownForAirport >= pagesPerAirport) {
        state.pagesShownForAirport = 0;
        await advanceRotation(1, { resetToPage1: true });
      } else {
        if (curEnabled.length > 1) {
          stepPage(1, { fromAuto: true });
        }
        rescheduleRotationTimers();
      }
    }, CYCLE_INTERVAL_MS);
  } else if (state.autoCycle) {
    state.cycleTimer = setTimeout(() => {
      if (curEnabled.length > 1) {
        stepPage(1, { fromAuto: true });
      }
      rescheduleRotationTimers();
    }, CYCLE_INTERVAL_MS);
  } else if (rotActive) {
    const waitSec = state.airportRotateSec === 1 ? 30 : state.airportRotateSec;
    state.airportRotateTimer = setTimeout(async () => {
      await advanceRotation(1, { resetToPage1: true });
    }, waitSec * 1000);
  }
}

async function advanceRotation(step = 1, { resetToPage1 = false } = {}) {
  const list = state.rotationList;
  if (list.length < 2) return;
  const idx = list.indexOf(state.airportId);
  const nextIdx = idx === -1 ? 0 : (idx + step + list.length) % list.length;
  await fetchAndRenderStation(list[nextIdx], { resetToPage1 });
}

function setAirportRotateSec(sec) {
  if (!AIRPORT_ROTATE_OPTIONS.includes(sec)) return;
  if (sec > 0 && state.rotationList.length < 2) {
    showRotationHint('Pick at least 2 airports first');
    return;
  }
  const normalized = normalizeAirportRotateSec(sec);
  if (normalized !== sec) {
    showRotationHint(`Min ${formatDuration(normalized)} while page cycle is on`);
  }
  state.airportRotateSec = normalized;
  state.pagesShownForAirport = 0;
  rescheduleRotationTimers();
  updateAirportRotateButton();
  syncUrlAndStorage();
}

function cycleAirportRotate() {
  if (state.rotationList.length < 2) {
    openAirportDialog('rotation');
    showRotationHint('Pick 2–20 airports to rotate');
    return;
  }
  const minSec = minAirportRotateSec();
  const allowed = AIRPORT_ROTATE_OPTIONS.filter((s) => s === 0 || s === 1 || s >= minSec);
  const curIdx = allowed.indexOf(state.airportRotateSec);
  const nextIdx = (curIdx + 1) % allowed.length;
  setAirportRotateSec(allowed[nextIdx]);
}

function renderRotationChips() {
  const list = state.rotationList;
  els.rotationHeading.textContent = `AIRPORT ROTATION (${list.length} / ${MAX_ROTATION_AIRPORTS})`;
  els.rotationClearBtn.classList.toggle('hidden', list.length === 0);
  els.rotationChips.textContent = '';

  if (list.length === 0) {
    const empty = document.createElement('span');
    empty.className = 'rot-empty';
    empty.textContent = 'Add 2–20 airports to rotate automatically';
    els.rotationChips.appendChild(empty);
    return;
  }

  for (const id of list) {
    const row = document.createElement('div');
    row.className = id === state.airportId ? 'rot-row current' : 'rot-row';

    const goBtn = document.createElement('button');
    goBtn.type = 'button';
    goBtn.className = 'rot-chip-go';
    goBtn.textContent = id;
    goBtn.title = `View ${id}`;
    goBtn.addEventListener('click', () => {
      els.dialog.close();
      fetchAndRenderStation(id);
    });

    const mask = getAirportPageMask(id);
    const pgGroup = document.createElement('div');
    pgGroup.className = 'rot-pg-group';
    for (const def of PAGE_DEFS) {
      const lbl = document.createElement('label');
      lbl.className = def.locked ? 'rot-pg-chk locked' : 'rot-pg-chk';
      lbl.title = def.locked ? `${def.short} is always enabled` : `Toggle ${def.short} page for ${id}`;
      const chk = document.createElement('input');
      chk.type = 'checkbox';
      chk.checked = (mask & def.bit) !== 0;
      chk.disabled = def.locked;
      if (!def.locked) {
        chk.addEventListener('change', () => setAirportPageBit(id, def.bit, chk.checked));
      }
      const txt = document.createElement('span');
      txt.textContent = def.short;
      lbl.append(chk, txt);
      pgGroup.appendChild(lbl);
    }

    const delBtn = document.createElement('button');
    delBtn.type = 'button';
    delBtn.className = 'rot-chip-del';
    delBtn.textContent = '×';
    delBtn.title = `Remove ${id} from rotation`;
    delBtn.setAttribute('aria-label', `Remove ${id}`);
    delBtn.addEventListener('click', () => removeFromRotation(id));

    row.append(goBtn, pgGroup, delBtn);
    els.rotationChips.appendChild(row);
  }
}

function addToRotation(rawId, customMask = null) {
  const id = String(rawId || '').trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
  if (id.length < 3 || id.length > 4) {
    showRotationHint('Enter a 3–4 char airport ID');
    return;
  }
  if (state.rotationList.includes(id)) {
    showRotationHint(`${id} already in rotation`);
    return;
  }
  if (state.rotationList.length >= MAX_ROTATION_AIRPORTS) {
    showRotationHint(`Max ${MAX_ROTATION_AIRPORTS} airports reached`);
    return;
  }

  const mask = sanitizePageMask(customMask !== null ? customMask : getDraftPageMask());
  if (mask === DEFAULT_PAGE_MASK) delete state.airportPages[id];
  else state.airportPages[id] = mask;

  state.rotationList.push(id);
  if (id === state.airportId) {
    updatePageTabStates();
    if (!getEnabledPages(id).includes(state.page)) {
      setPage(1, { fromAuto: true });
    }
  }
  showRotationHint(`Added ${id}`);
  renderRotationChips();
  updateAirportRotateButton();
  rescheduleRotationTimers();
  syncUrlAndStorage();
  if (els.dialog.open) {
    refreshSearchResults(els.airportInput.value.trim());
    renderRecentChips();
  }
}

function removeFromRotation(id) {
  state.rotationList = state.rotationList.filter((x) => x !== id);
  if (state.rotationList.length < 2) {
    state.airportRotateSec = 0;
  }
  renderRotationChips();
  updateAirportRotateButton();
  rescheduleRotationTimers();
  syncUrlAndStorage();
  if (els.dialog.open) {
    refreshSearchResults(els.airportInput.value.trim());
    renderRecentChips();
  }
}

function clearRotation() {
  state.rotationList = [];
  state.airportRotateSec = 0;
  showRotationHint('');
  renderRotationChips();
  updateAirportRotateButton();
  rescheduleRotationTimers();
  syncUrlAndStorage();
  if (els.dialog.open) {
    refreshSearchResults(els.airportInput.value.trim());
    renderRecentChips();
  }
}

function applyPreviewMode() {
  const mode = PREVIEW_MODES[state.previewIdx] || 'desk';
  els.stage.setAttribute('data-preview', mode);
  const label = mode === 'desk' ? 'Desk' : mode === 'full' ? 'Full' : '480×320';
  els.previewSizeBtn.textContent = `View: ${label}`;
}

function cyclePreviewSize() {
  state.previewIdx = (state.previewIdx + 1) % PREVIEW_MODES.length;
  applyPreviewMode();
  syncUrlAndStorage();
}

async function refreshSearchResults(query = '') {
  try {
    const res = await fetch(`/api/search?q=${encodeURIComponent(query)}`);
    const { results } = await res.json();
    els.searchResults.textContent = '';

    for (const item of results || []) {
      const inRot = state.rotationList.includes(item.id);
      const row = document.createElement('div');
      row.className = inRot ? 'result-item in-rotation' : 'result-item';

      const mainBtn = document.createElement('button');
      mainBtn.type = 'button';
      mainBtn.className = 'result-main-btn';

      const codeEl = document.createElement('span');
      codeEl.className = 'result-code';
      codeEl.textContent =
        item.faaId && item.faaId !== item.id ? `${item.id} (${item.faaId})` : item.id;

      const nameEl = document.createElement('span');
      nameEl.className = 'result-name';
      nameEl.textContent = item.state ? `${item.name}, ${item.state}` : item.name;

      mainBtn.append(codeEl, nameEl);
      mainBtn.addEventListener('click', () => {
        if (state.dialogMode === 'rotation') {
          if (state.rotationList.includes(item.id)) removeFromRotation(item.id);
          else addToRotation(item.id);
        } else {
          els.dialog.close();
          fetchAndRenderStation(item.id);
        }
      });

      const rotBtn = document.createElement('button');
      rotBtn.type = 'button';
      rotBtn.className = inRot ? 'result-rot-btn in-rotation' : 'result-rot-btn';
      rotBtn.textContent = inRot ? '✓' : '+';
      rotBtn.title = inRot ? `Remove ${item.id} from rotation` : `Add ${item.id} to rotation`;
      rotBtn.setAttribute('aria-label', rotBtn.title);
      rotBtn.addEventListener('click', () => {
        if (state.rotationList.includes(item.id)) removeFromRotation(item.id);
        else addToRotation(item.id);
      });

      row.append(mainBtn, rotBtn);
      els.searchResults.appendChild(row);
    }
  } catch {
    // Ignore transient search error
  }
}

function renderRecentChips() {
  els.recentChips.textContent = '';
  if (state.recentAirports.length === 0) {
    els.recentSection.classList.add('hidden');
    return;
  }
  els.recentSection.classList.remove('hidden');
  for (const id of state.recentAirports) {
    const inRot = state.rotationList.includes(id);
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = inRot ? 'chip-btn in-rotation' : 'chip-btn';
    btn.textContent = state.dialogMode === 'rotation' ? (inRot ? `✓ ${id}` : `+ ${id}`) : id;
    btn.addEventListener('click', () => {
      if (state.dialogMode === 'rotation') {
        if (state.rotationList.includes(id)) removeFromRotation(id);
        else addToRotation(id);
      } else {
        els.dialog.close();
        fetchAndRenderStation(id);
      }
    });
    els.recentChips.appendChild(btn);
  }
}

function closeAirportDialog() {
  els.dialog.close();
  if (
    state.airportRotateSec > 0 &&
    state.rotationList.length >= 2 &&
    !state.rotationList.includes(state.airportId)
  ) {
    fetchAndRenderStation(state.rotationList[0]);
  }
}

function openAirportDialog(mode = 'switch') {
  state.dialogMode = mode === 'rotation' ? 'rotation' : 'switch';
  els.dialog.setAttribute('data-mode', state.dialogMode);

  if (state.dialogMode === 'rotation') {
    els.dialogTitle.textContent = 'Airports to Rotate';
    els.airportInput.placeholder = 'Type ID & press Enter to add (e.g. KPAO, SFO, 0O4)…';
    els.dialogHelperNote.textContent = 'Click airports or press Enter to add/remove (max 20)';
  } else {
    els.dialogTitle.textContent = 'Select US Airport';
    els.airportInput.placeholder = 'Enter ICAO or FAA ID (e.g. KPAO, KFMY, SFO, 0O4)…';
    els.dialogHelperNote.textContent = 'Click an airport to load, or + to add to rotation';
  }

  els.rotationAddCurrentBtn.textContent = `+ ${state.airportId}`;
  renderRotationChips();
  renderRecentChips();
  updateAirportRotateButton();
  els.airportInput.value = '';
  refreshSearchResults('');
  els.dialog.showModal();
  els.airportInput.focus();
}

function bindEvents() {
  els.tabs.forEach((tab, idx) => {
    tab.addEventListener('click', () => setPage(idx + 1));
  });
  els.prevPageBtn.addEventListener('click', () => stepPage(-1));
  els.nextPageBtn.addEventListener('click', () => stepPage(1));
  els.sidePageBtn.addEventListener('click', () => stepPage(1));

  els.unitToggleBtn.addEventListener('click', toggleTempUnit);
  els.autoCycleBtn.addEventListener('click', toggleAutoCycle);
  els.airportListBtn.addEventListener('click', () => openAirportDialog('switch'));
  els.airportRotateBtn.addEventListener('click', cycleAirportRotate);
  els.previewSizeBtn.addEventListener('click', cyclePreviewSize);
  els.demoBtn.addEventListener('click', () => {
    state.demo = !state.demo;
    els.demoBtn.classList.toggle('active', state.demo);
    els.demoBtn.textContent = state.demo ? 'Demo' : 'Live';
    fetchAndRenderStation(state.airportId);
  });
  els.refreshBtn.addEventListener('click', () => fetchAndRenderStation(state.airportId));

  els.dialogCloseBtn.addEventListener('click', closeAirportDialog);
  els.dialogDoneBtn.addEventListener('click', closeAirportDialog);
  els.dialog.addEventListener('click', (e) => {
    if (e.target === els.dialog) closeAirportDialog();
  });
  els.rotationClearBtn.addEventListener('click', clearRotation);
  els.rotationAddCurrentBtn.addEventListener('click', () => addToRotation(state.airportId));
  for (const pill of els.speedPills) {
    pill.addEventListener('click', () => {
      setAirportRotateSec(Number(pill.dataset.rotSec));
    });
  }
  els.airportAddRotBtn.addEventListener('click', () => {
    const val = els.airportInput.value.trim().toUpperCase();
    if (val) {
      addToRotation(val);
      els.airportInput.value = '';
      els.airportInput.focus();
    } else {
      addToRotation(state.airportId);
    }
  });

  let searchTimer = null;
  els.airportInput.addEventListener('input', () => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => {
      refreshSearchResults(els.airportInput.value.trim());
    }, 180);
  });

  els.searchForm.addEventListener('submit', (e) => {
    e.preventDefault();
    const val = els.airportInput.value.trim().toUpperCase();
    if (!val) return;
    if (state.dialogMode === 'rotation') {
      addToRotation(val);
      els.airportInput.value = '';
      refreshSearchResults('');
      els.airportInput.focus();
    } else {
      const cleanId = val.replace(/[^A-Z0-9]/g, '');
      if (cleanId.length >= 3 && cleanId.length <= 4 && !state.rotationList.includes(cleanId)) {
        const draftMask = getDraftPageMask();
        if (draftMask !== DEFAULT_PAGE_MASK) state.airportPages[cleanId] = draftMask;
        else delete state.airportPages[cleanId];
      }
      els.dialog.close();
      fetchAndRenderStation(val);
    }
  });

  window.addEventListener('keydown', (e) => {
    if (els.dialog.open) {
      if (e.key === 'Escape') els.dialog.close();
      return;
    }
    if (e.key >= '1' && e.key <= String(PAGE_COUNT)) {
      setPage(Number(e.key));
    } else if (e.key === 'ArrowLeft') {
      stepPage(-1);
    } else if (e.key === 'ArrowRight') {
      stepPage(1);
    } else if (e.key === '[' || e.key === 'ArrowUp') {
      if (state.rotationList.length >= 2) {
        e.preventDefault();
        advanceRotation(-1);
      }
    } else if (e.key === ']' || e.key === 'ArrowDown') {
      if (state.rotationList.length >= 2) {
        e.preventDefault();
        advanceRotation(1);
      }
    } else if (e.key === '/') {
      e.preventDefault();
      openAirportDialog();
    } else if (e.key.toLowerCase() === 'r') {
      fetchAndRenderStation(state.airportId);
    }
  });

  let touchStartX = null;
  window.addEventListener('touchstart', (e) => {
    touchStartX = e.changedTouches?.[0]?.clientX ?? null;
  }, { passive: true });
  window.addEventListener('touchend', (e) => {
    if (touchStartX === null) return;
    const dx = (e.changedTouches?.[0]?.clientX ?? touchStartX) - touchStartX;
    touchStartX = null;
    if (Math.abs(dx) > 55) {
      stepPage(dx < 0 ? 1 : -1);
    }
  }, { passive: true });
}

function init() {
  loadPreferences();
  els.unitToggleBtn.textContent = `°${state.tempUnit}`;
  els.autoCycleBtn.classList.toggle('active', state.autoCycle);
  els.autoCycleBtn.textContent = state.autoCycle ? `Pages: ${CYCLE_INTERVAL_SEC}s` : 'Pages: Off';
  applyPreviewMode();
  els.demoBtn.classList.toggle('active', state.demo);
  els.demoBtn.textContent = state.demo ? 'Demo' : 'Live';
  setPage(state.page);
  updatePageTabStates();
  updateAirportRotateButton();
  rescheduleRotationTimers();
  bindEvents();
  fetchAndRenderStation(state.airportId);
  setInterval(updateClocks, 1000);
  setInterval(() => fetchAndRenderStation(state.airportId, { silent: true }), REFRESH_INTERVAL_MS);
}

init();
