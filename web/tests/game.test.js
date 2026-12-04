import test from 'node:test';
import assert from 'node:assert/strict';
import { formatTime, statsForGame, timerTone, validateConfig } from '../src/game.js';

test('timer thresholds and overtime match the device contract', () => {
  assert.equal(timerTone('RUN', 6001, 20), 'good');
  assert.equal(timerTone('RUN', 6000, 20), 'warning');
  assert.equal(timerTone('RUN', 2000, 20), 'warning');
  assert.equal(timerTone('RUN', 1999, 20), 'danger');
  assert.equal(timerTone('RUN', -1, 20), 'overtime');
  assert.equal(timerTone('PAUSE', -1, 20), 'paused');
  assert.equal(formatTime(-1200), '+00:02');
});

test('statistics handle missing turns, array names and overtime', () => {
  const result = statsForGame({ meta: { players: 2, names: [null, 'A', 'B'] }, turns: {
    t001: { player: 1, duration_ms: 10000, overtime_ms: 0 },
    t002: { player: 1, duration_ms: 30000, overtime_ms: 10000 },
  } });
  assert.equal(result[0].name, 'A');
  assert.equal(result[0].mean, 20000);
  assert.equal(result[0].median, 20000);
  assert.equal(result[0].overtimeRate, 0.5);
  assert.equal(result[0].totalOvertime, 10000);
  assert.equal(result[1].mean, null);
});

test('configuration obeys the cloud and protocol ranges', () => {
  const valid = { players: 2, limit_s: 20, names: { 1: 'A', 2: 'B' } };
  assert.equal(validateConfig(valid), '');
  assert.equal(validateConfig({ ...valid, limit_s: 21 }), 'The time limit must be 10–300 seconds in increments of 5 seconds.');
  assert.notEqual(validateConfig({ ...valid, players: 7 }), '');
  assert.notEqual(validateConfig({ ...valid, names: { 1: ' ', 2: 'B' } }), '');
  assert.notEqual(validateConfig({ ...valid, names: { 1: 'x'.repeat(17), 2: 'B' } }), '');
});
