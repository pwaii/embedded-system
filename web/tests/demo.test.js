import test from 'node:test';
import assert from 'node:assert/strict';
import { connectDemo } from '../src/demo.js';

test('demo configures, records turns, pauses and ends a game', async () => {
  const data = {};
  const demo = connectDemo((key, value) => { data[key] = value; });
  try {
    await demo.saveConfig({ players: 2, limit_s: 20, names: { 1: 'A', 2: 'B' } });
    assert.equal(data.status.state, 'READY');
    await demo.command('START');
    await demo.command('NEXT');
    assert.equal(data.status.player, 2);
    await demo.command('PAUSE');
    assert.equal(data.status.state, 'PAUSE');
    await assert.rejects(demo.command('NEXT'), /not available in the current state/);
    await demo.command('END');
    assert.equal(data.status.state, 'OVER');
    const game = data.games[data.status.game_id];
    assert.equal(Object.keys(game.turns).length, 2);
    assert.equal(game.turns.t002.player, 2);
    assert.equal(game.meta.end_reason, 'USER');
  } finally { demo.close(); }
});
