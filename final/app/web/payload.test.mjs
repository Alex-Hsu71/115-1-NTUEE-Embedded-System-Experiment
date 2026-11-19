import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  parseEvent, parseStatus, eventText, createEventFilter, linkState, coneSectors, angleText,
} from './payload.js';

const dv = (...bytes) => new DataView(Uint8Array.of(...bytes).buffer);

test('parseEvent right', () => {
  assert.deepEqual(parseEvent(dv(7, 1, 83, 2)),
    { seq: 7, direction: 'R', confidence: 83, keywordId: 2, name: '小明', cone: null });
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

const i8 = (v) => v & 0xff;

test('parseEvent 4-byte has no cone', () => {
  assert.equal(parseEvent(dv(7, 1, 83, 2)).cone, null);
});

test('parseEvent 7-byte cone, positive angles', () => {
  assert.deepEqual(parseEvent(dv(7, 1, 83, 2, 30, 10, 50)).cone,
    { center: 30, left: 10, right: 50 });
});

test('parseEvent 7-byte cone, negative angles are int8', () => {
  assert.deepEqual(parseEvent(dv(7, 0, 83, 2, i8(-30), i8(-60), i8(-10))).cone,
    { center: -30, left: -60, right: -10 });
});

test('parseEvent rejects 5/6-byte events and bad cones', () => {
  assert.throws(() => parseEvent(dv(7, 1, 83, 2, 30)));
  assert.throws(() => parseEvent(dv(7, 1, 83, 2, 30, 10)));
  assert.throws(() => parseEvent(dv(7, 1, 83, 2, 91, 10, 95)));       // > +90
  assert.throws(() => parseEvent(dv(7, 1, 83, 2, 30, 40, 50)));       // left edge > center
  assert.throws(() => parseEvent(dv(7, 1, 83, 2, 30, 10, 20)));       // right edge < center
});

test('coneSectors mirrors the front fan to the back', () => {
  // bearing: 0 = front, clockwise, so +90 = right, 180 = back
  assert.deepEqual(coneSectors({ center: 30, left: 10, right: 50 }),
    { front: { from: 10, to: 50, center: 30 }, back: { from: 130, to: 170, center: 150 } });
  assert.deepEqual(coneSectors({ center: -45, left: -90, right: 0 }),
    { front: { from: -90, to: 0, center: -45 }, back: { from: 180, to: 270, center: 225 } });
});

test('angleText', () => {
  assert.equal(angleText({ center: 30, left: 10, right: 50 }), '右前或右後 30°（範圍 10°～50°）');
  assert.equal(angleText({ center: -45, left: -60, right: -30 }), '左前或左後 45°（範圍 30°～60°）');
  assert.equal(angleText({ center: 0, left: -20, right: 20 }), '正前或正後（範圍 左20°～右20°）');
});

test('parseEvent 7-byte with unknown angles (-128) has no cone but is still an event', () => {
  const ev = parseEvent(dv(9, 2, 100, 2, 0x80, 0x80, 0x80));
  assert.equal(ev.direction, 'U');
  assert.equal(ev.cone, null);
});
