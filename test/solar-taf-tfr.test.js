import test from 'node:test';
import assert from 'node:assert/strict';

import { computeSolarTimes } from '../server/solar.js';
import { decodeTaf } from '../server/taf-decoder.js';
import { pointInPolygon, computePolygonBounds } from '../server/tfr.js';

function hhmmToMin(hhmm) {
  const [h, m] = hhmm.split(':').map(Number);
  return h * 60 + m;
}

test('computeSolarTimes calculates accurate Palo Alto sunrise, sunset, and civil twilight on Dec 4', () => {
  // 2026-12-04 14:30 PST = 22:30Z
  const date = new Date('2026-12-04T22:30:00Z');
  const solar = computeSolarTimes(37.4611, -122.115, date, 'America/Los_Angeles');

  assert.equal(solar.dateLocal, '2026-12-04');
  assert.equal(solar.phase, 'DAYLIGHT');

  const dawnMin = hhmmToMin(solar.civilDawn.localHHMM);
  const riseMin = hhmmToMin(solar.sunrise.localHHMM);
  const setMin = hhmmToMin(solar.sunset.localHHMM);
  const duskMin = hhmmToMin(solar.civilDusk.localHHMM);
  const nightStartMin = hhmmToMin(solar.nightCurrencyStart.localHHMM);

  // Palo Alto Dec 4: Dawn ~06:40, Sunrise ~07:09, Sunset ~16:49, Dusk ~17:19
  assert.ok(dawnMin >= 398 && dawnMin <= 403, `Unexpected dawn ${solar.civilDawn.localHHMM}`);
  assert.ok(riseMin >= 427 && riseMin <= 432, `Unexpected sunrise ${solar.sunrise.localHHMM}`);
  assert.ok(setMin >= 1007 && setMin <= 1012, `Unexpected sunset ${solar.sunset.localHHMM}`);
  assert.ok(duskMin >= 1037 && duskMin <= 1042, `Unexpected dusk ${solar.civilDusk.localHHMM}`);
  assert.equal(nightStartMin, setMin + 60);
  assert.ok(solar.daylightMin >= 575 && solar.daylightMin <= 588, `Unexpected daylightMin ${solar.daylightMin}`);
});

test('decodeTaf decodes periods, flight rules, wind, visibility, and clouds', () => {
  const base = Math.floor(Date.parse('2026-12-04T22:00:00Z') / 1000);
  const taf = decodeTaf(
    {
      icaoId: 'KSFO',
      issueTime: '2026-12-04T21:52:00.000Z',
      validTimeFrom: base,
      validTimeTo: base + 24 * 3600,
      rawTAF: 'TAF KSFO 042152Z ...',
      fcsts: [
        {
          timeFrom: base,
          timeTo: base + 4 * 3600,
          fcstChange: null,
          wdir: 10,
          wspd: 9,
          wgst: 15,
          visib: '6+',
          clouds: [
            { cover: 'SCT', base: 3000 },
            { cover: 'BKN', base: 4000 }
          ]
        },
        {
          timeFrom: base + 4 * 3600,
          timeTo: base + 8 * 3600,
          fcstChange: 'FM',
          wdir: 'VRB',
          wspd: 4,
          visib: 2,
          wxString: '-RA BR',
          clouds: [{ cover: 'BKN', base: 800 }]
        },
        {
          timeFrom: base + 8 * 3600,
          timeTo: base + 12 * 3600,
          fcstChange: 'TEMPO',
          wdir: 330,
          wspd: 12,
          visib: 4,
          clouds: [{ cover: 'BKN', base: 1800 }]
        }
      ]
    },
    'America/Los_Angeles',
    { isNearby: false },
    (base + 1800) * 1000
  );

  assert.equal(taf.icaoId, 'KSFO');
  assert.equal(taf.periods.length, 3);
  assert.equal(taf.periods[0].flightRules.code, 'VFR');
  assert.equal(taf.periods[0].windShort, '010@9G15');
  assert.equal(taf.periods[0].visShort, '6+SM');

  assert.equal(taf.periods[1].flightRules.code, 'IFR');
  assert.equal(taf.periods[1].windShort, 'VRB@4');
  assert.equal(taf.periods[1].cloudsShort, 'BKN008');

  assert.equal(taf.periods[2].change, 'TEMPO');
  assert.equal(taf.periods[2].flightRules.code, 'MVFR');
});

test('pointInPolygon and computePolygonBounds evaluate FAA TFR geometry accurately', () => {
  const squareRing = [
    [-122.2, 37.4],
    [-122.0, 37.4],
    [-122.0, 37.5],
    [-122.2, 37.5],
    [-122.2, 37.4]
  ];

  assert.equal(pointInPolygon(37.45, -122.1, squareRing), true);
  assert.equal(pointInPolygon(37.6, -122.1, squareRing), false);

  const bounds = computePolygonBounds({
    type: 'Polygon',
    coordinates: [squareRing]
  });
  assert.ok(Math.abs(bounds.centroidLat - 37.44) < 0.03);
  assert.ok(Math.abs(bounds.centroidLon - (-122.12)) < 0.03);
  assert.ok(bounds.radiusNm > 2 && bounds.radiusNm < 10);
});
