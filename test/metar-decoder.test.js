import test from 'node:test';
import assert from 'node:assert/strict';

import {
  decodeWeatherCodes,
  parseAltimeter,
  parseVisibility,
  decodeClouds,
  decodeWind,
  computeFlightRules,
  computeDensityAltitude,
  decodeMetar
} from '../server/metar-decoder.js';

test('decodeWeatherCodes translates intensity, descriptors, and phenomena', () => {
  assert.equal(decodeWeatherCodes('-RA BR'), 'Light Rain, Mist');
  assert.equal(decodeWeatherCodes('+TSRA'), 'Heavy Thunderstorm Rain');
  assert.equal(decodeWeatherCodes('VCSH'), 'Showers (in vicinity)');
  assert.equal(decodeWeatherCodes(''), 'None reported');
});

test('parseAltimeter prefers exact FAA Axxxx token over rounded hPa', () => {
  const res = parseAltimeter('KPAO 032347Z 32011KT 10SM CLR 19/11 A2992 RMK AO2', 1013.2);
  assert.equal(res.inHg, 29.92);
  assert.ok(Math.abs(res.hPa - 1013.2) < 0.2);

  const fallback = parseAltimeter('NO_TOKEN', 1016.3);
  assert.equal(fallback.inHg, 30.01);
});

test('parseVisibility handles 10+, integers, and fractions', () => {
  assert.deepEqual(parseVisibility('10+').sm, 10);
  assert.equal(parseVisibility('10+').isPlus, true);
  assert.equal(parseVisibility('1 1/2').sm, 1.5);
  assert.equal(parseVisibility('M1/4').sm, 0.25);
  assert.equal(parseVisibility(3).sm, 3);
});

test('decodeClouds interprets AWC feet AGL without double-multiplying', () => {
  const res = decodeClouds(
    [
      { cover: 'FEW', base: 3500 },
      { cover: 'BKN', base: 4500 },
      { cover: 'OVC', base: 8000 }
    ],
    ''
  );
  assert.equal(res.ceilingFt, 4500);
  assert.equal(res.layers[0].baseFt, 3500);
  assert.match(res.summary, /FEW 3,500 ft/);

  // Fallback to rawOb when clouds array is omitted
  const fromRaw = decodeClouds([], 'KORD 032151Z 23006KT 10SM BKN012 OVC025 14/03 A3000');
  assert.equal(fromRaw.ceilingFt, 1200);
});

test('decodeWind handles calm, variable, gusts, and direction span', () => {
  const calm = decodeWind(0, 0, null, 'KPAO 032347Z 00000KT 10SM CLR');
  assert.equal(calm.isCalm, true);
  assert.equal(calm.plain, 'Calm');

  const vrb = decodeWind('VRB', 5, null, 'KPAO 032347Z VRB05KT 10SM CLR');
  assert.equal(vrb.isVariable, true);
  assert.equal(vrb.plain, 'Variable at 5 kt');

  const gustSpan = decodeWind(310, 12, 20, 'KPAO 032347Z 31012G20KT 280V340 10SM');
  assert.equal(gustSpan.dirTrue, 310);
  assert.equal(gustSpan.gustKt, 20);
  assert.equal(gustSpan.varFrom, 280);
  assert.equal(gustSpan.varTo, 340);
  assert.match(gustSpan.plain, /From 310° true at 12 kt, gusting 20 kt/);
});

test('computeFlightRules applies FAA thresholds when fltCat absent', () => {
  assert.equal(computeFlightRules('VFR', 200, 0.5).code, 'VFR');
  assert.equal(computeFlightRules(null, 400, 10).code, 'LIFR');
  assert.equal(computeFlightRules(null, 800, 5).code, 'IFR');
  assert.equal(computeFlightRules(null, 2500, 10).code, 'MVFR');
  assert.equal(computeFlightRules(null, 5000, 4).code, 'MVFR');
  assert.equal(computeFlightRules(null, 5000, 10).code, 'VFR');
});

test('computeDensityAltitude matches standard day and high/hot day', () => {
  const stdDay = computeDensityAltitude(0, 29.92, 1013.25, 15);
  assert.equal(stdDay.pressureAltitudeFt, 0);
  assert.equal(stdDay.densityAltitudeFt, 0);
  assert.equal(stdDay.isaDevC, 0);

  // KDEN ~5433 ft, 29.82 inHg, 28°C should produce DA > 8000 ft
  const hotHigh = computeDensityAltitude(5433, 29.82, 1009.8, 28);
  assert.ok(hotHigh.pressureAltitudeFt > 5500);
  assert.ok(hotHigh.densityAltitudeFt > 8000);
  assert.ok(hotHigh.isaDevC > 20);
});

test('decodeMetar converts AWC elev meters to feet when airport elev omitted', () => {
  const decoded = decodeMetar({
    icaoId: 'KPAO',
    obsTime: 1700000000,
    temp: 20,
    dewp: 10,
    wdir: 310,
    wspd: 10,
    visib: '10+',
    altim: 1016.0,
    elev: 100, // 100 m = 328 ft
    rawOb: 'KPAO 142247Z 31010KT 10SM CLR 20/10 A3000',
    fltCat: 'VFR'
  });
  assert.equal(decoded.elevationFt, 328);
  assert.equal(decoded.altimeter.inHg, 30.0);
  assert.equal(decoded.flightRules.code, 'VFR');
});
