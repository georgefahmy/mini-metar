import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {
  parseOurAirportsFrequenciesCsv,
  lookupFallbackFrequencies
} from '../server/frequencies.js';

const SAMPLE_CSV = [
  '"id","airport_ref","airport_ident","type","description","frequency_mhz"',
  '65800,19688,"KE16","A/D","NORCAL APP/DEP",120.1',
  '354947,19688,"KE16","AWOS",,118.35',
  '65801,19688,"KE16","UNIC","CTAF/UNICOM",122.7',
  '58936,20805,"KPAO","APP","NORCAL APP",33.82',
  '58935,20805,"KPAO","APP","NORCAL APP",121.3',
  '58937,20805,"KPAO","ATIS","ATIS",135.275',
  '58938,20805,"KPAO","CTAF","CTAF",118.6',
  '58940,20805,"KPAO","GND","GND",125',
  '58941,20805,"KPAO","TWR","TWR",118.6',
  '58942,20805,"KPAO","UNIC","UNICOM",122.95'
].join('\n');

test('parseOurAirportsFrequenciesCsv orders KE16 CTAF/AWOS/A/D and normalizes labels', () => {
  const map = parseOurAirportsFrequenciesCsv(SAMPLE_CSV);
  const ke16 = map.get('KE16');
  assert.deepEqual(ke16, [
    { label: 'CTAF', freq: '122.7' },
    { label: 'AWOS', freq: '118.35' },
    { label: 'A/D', freq: '120.1' }
  ]);
});

test('parseOurAirportsFrequenciesCsv filters out non-VHF and deduplicates frequencies', () => {
  const map = parseOurAirportsFrequenciesCsv(SAMPLE_CSV);
  const kpao = map.get('KPAO');
  assert.equal(kpao.some((f) => f.freq === '33.82'), false);
  assert.equal(kpao.filter((f) => f.freq === '118.6').length, 1);
  assert.equal(kpao[0].freq, '118.6');
  assert.ok(kpao.some((f) => f.label === 'GND' && f.freq === '125.0'));
});

test('lookupFallbackFrequencies resolves 3-char FAA IDs like E16 and handles missing CSV gracefully', async () => {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'mm-freq-'));
  const csvPath = path.join(dir, 'airport-frequencies.csv');
  await fs.writeFile(csvPath, SAMPLE_CSV, 'utf8');

  const fromE16 = lookupFallbackFrequencies(['E16'], csvPath);
  assert.deepEqual(fromE16, [
    { label: 'CTAF', freq: '122.7' },
    { label: 'AWOS', freq: '118.35' },
    { label: 'A/D', freq: '120.1' }
  ]);

  const missing = lookupFallbackFrequencies(['KE16'], path.join(dir, 'does-not-exist.csv'));
  assert.deepEqual(missing, []);
});
