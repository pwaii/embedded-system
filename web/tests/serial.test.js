import test from 'node:test';
import assert from 'node:assert/strict';
import { connectSerial, createSerialReceiver, parseSerialLine } from '../src/serial.js';

test('parse board snapshots with strict ranges and field count', () => {
  const { status } = parseSerialLine('STATE,1a2b3c4d,RUN,4,60,7,3,-2100');
  assert.equal(status.remaining_ms, -2100);
  assert.equal(status.player, 3);
  assert.throws(() => parseSerialLine('STATE,-,RUN,4,60,0,0,1000'));
  assert.throws(() => parseSerialLine('STATE,-,SETUP,4,61,0,0,1000'), /increments of 5 seconds/);
  assert.throws(() => parseSerialLine('STATE,-,SETUP,4,60,0,0,1000,extra'));
});

test('receive fragmented lines, deduplicate turns, and reject overlong lines', () => {
  const data = {};
  const errors = [];
  const receive = createSerialReceiver((key, value) => { data[key] = value; }, (error) => errors.push(error.message));
  receive('START,1a2b3c4d,2,20\r\nSTATE,1a2b');
  receive('3c4d,RUN,2,20,1,1,19500\nTURN,1a2b3c4d,1,1,21000,1000\n');
  receive('TURN,1a2b3c4d,1,1,21000,1000\n' + 'x'.repeat(64) + '\nEND,1a2b3c4d,1,USER\n');
  assert.equal(data.status.remaining_ms, 19500);
  assert.equal(data.games['1a2b3c4d'].turns.t001.overtime_ms, 1000);
  assert.equal(Object.keys(data.games['1a2b3c4d'].turns).length, 1);
  assert.equal(data.games['1a2b3c4d'].meta.end_reason, 'USER');
  assert.equal(errors.length, 1);
});

test('joining an existing game marks statistics as partial', () => {
  const data = {};
  const errors = [];
  const receive = createSerialReceiver((key, value) => { data[key] = value; }, (error) => errors.push(error));
  receive('STATE,1a2b3c4d,RUN,2,20,5,1,10000\nTURN,1a2b3c4d,5,1,18000,0\n');
  assert.equal(data.games['1a2b3c4d'].meta.partial, true);
  assert.equal(data.games['1a2b3c4d'].turns.t005.duration_ms, 18000);
  assert.deepEqual(errors, []);
});

test('USB session only reads and releases the port on close', async () => {
  let controller;
  const readable = new ReadableStream({ start(c) { controller = c; } });
  let closed = false;
  const port = {
    readable,
    async open(options) { assert.equal(options.baudRate, 115200); },
    async close() { closed = true; this.readable = null; },
  };
  const data = {};
  const errors = [];
  const client = await connectSerial(port, (key, value) => { data[key] = value; }, (error) => errors.push(error));
  controller.enqueue(new TextEncoder().encode('STATE,-,SETUP,2,20,0,0,20000\n'));
  await new Promise((resolve) => setTimeout(resolve, 0));
  assert.equal(data.status.players, 2);
  await client.close();
  assert.equal(data.connected, false);
  assert.equal(closed, true);
  assert.deepEqual(errors, []);
});
