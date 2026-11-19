import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  parseEvent, parseStatus, eventText, createEventFilter, linkState,
} from './payload.js';

const dv = (...bytes) => new DataView(Uint8Array.of(...bytes).buffer);

test('parseEvent right', () => {
  assert.deepEqual(parseEvent(dv(7, 1, 83, 2)),
    { seq: 7, direction: 'R', confidence: 83, keywordId: 2, name: '小明' });
});

test('parseEvent uncertain keeps direction U even at confidence 100', () => {
  const ev = parseEvent(dv(255, 2, 100, 2));
  assert.equal(ev.direction, 'U');
  assert.equal(eventText(ev), '聽到『小明』，方向不確定');
});

test('parseEvent rejects bad length and direction', () => {
  assert.throws(() => parseEvent(dv(1, 0, 50)));
  assert.throws(() => parseEvent(dv(1, 3, 50, 0)));
});

test('parseStatus little endian', () => {
  assert.deepEqual(parseStatus(dv(0x34, 0x12, 1, 0)),
    { uptimeS: 0x1234, state: 'listening', flags: 0 });
  assert.throws(() => parseStatus(dv(0, 0, 3, 0)));
  assert.throws(() => parseStatus(dv(0, 0, 1)));
});

test('eventText left and right', () => {
  assert.equal(eventText(parseEvent(dv(1, 0, 90, 0))), '← 左側聽到『小明』');
  assert.equal(eventText(parseEvent(dv(1, 1, 90, 0))), '右側聽到『小明』 →');
});

test('filter dedups same seq', () => {
  const f = createEventFilter();
  assert.equal(f.isNew(5), true);
  assert.equal(f.isNew(5), false);
  assert.equal(f.isNew(6), true);
});

test('filter wrap', () => {
  const f = createEventFilter();
  assert.equal(f.isNew(255), true);
  assert.equal(f.isNew(0), true);
});

test('filter reset', () => {
  const f = createEventFilter();
  assert.equal(f.isNew(9), true);
  f.reset();
  assert.equal(f.isNew(9), true);
});

test('linkState', () => {
  assert.equal(linkState({ gattConnected: false, lastStatusMs: 1000, nowMs: 1500, lastState: 'listening' }), 'disconnected');
  assert.equal(linkState({ gattConnected: true, lastStatusMs: null, nowMs: 1500, lastState: null }), 'stale');
  assert.equal(linkState({ gattConnected: true, lastStatusMs: 0, nowMs: 5001, lastState: 'listening' }), 'stale');
  assert.equal(linkState({ gattConnected: true, lastStatusMs: 0, nowMs: 2000, lastState: 'cooldown' }), 'cooldown');
});
