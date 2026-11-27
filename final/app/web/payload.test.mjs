import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  parseEvent, parseStatus, eventText, createEventFilter, linkState, coneSectors, angleText,
  sector360, bearingText,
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
    { uptimeS: 0x1234, state: 'listening', flags: 0, bLinked: false });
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
    { mode: 'mirrored', center: 30, left: 10, right: 50 });
});

test('parseEvent 7-byte cone, negative angles are int8', () => {
  assert.deepEqual(parseEvent(dv(7, 0, 83, 2, i8(-30), i8(-60), i8(-10))).cone,
    { mode: 'mirrored', center: -30, left: -60, right: -10 });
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

// ---- 11-byte events (dual-board firmware) ----------------------------------

test('parseEvent 11-byte mirrored cone (int16 LE)', () => {
  assert.deepEqual(parseEvent(dv(3, 0, 90, 2, 0, 0xE2, 0xFF, 0xD3, 0xFF, 0xF4, 0xFF)).cone,
    { mode: 'mirrored', center: -30, left: -45, right: -12 });
});

test('parseEvent 11-byte 360 cone across the back', () => {
  const ev = parseEvent(dv(4, 2, 70, 2, 1, 0xB2, 0x00, 0xA5, 0x00, 0x56, 0xFF));
  assert.deepEqual(ev.cone, { mode: '360', center: 178, left: 165, right: -170 });
  assert.deepEqual(sector360(ev.cone), { from: 165, to: 190, center: 178 });
});

test('sector360 keeps an ordinary cone as is', () => {
  assert.deepEqual(sector360({ center: 40, left: 25, right: 55 }), { from: 25, to: 55, center: 40 });
  assert.deepEqual(sector360({ center: -170, left: 170, right: -150 }), { from: 170, to: 210, center: 190 });
});

test('parseEvent 11-byte unknown angles -> no cone', () => {
  const ev = parseEvent(dv(5, 2, 0, 2, 1, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80));
  assert.equal(ev.cone, null);
  assert.equal(ev.direction, 'U');
});

test('parseEvent 11-byte rejects bad mode, angle and length', () => {
  assert.throws(() => parseEvent(dv(5, 2, 0, 2, 1, 200, 0, 0, 0, 0, 0)));     // 200 > 180
  assert.throws(() => parseEvent(dv(5, 2, 0, 2, 2, 0, 0, 0, 0, 0, 0)));       // mode 2
  assert.throws(() => parseEvent(dv(5, 2, 0, 2, 1, 0, 0, 0, 0)));             // 9 bytes
});

test('bearingText names the sector and range', () => {
  assert.equal(bearingText({ center: 40, left: 25, right: 55 }), '右前方 40°（範圍 右25°～右55°）');
  assert.equal(bearingText({ center: -40, left: -55, right: -25 }), '左前方 40°（範圍 左55°～左25°）');
  assert.equal(bearingText({ center: 0, left: -10, right: 12 }), '正前方（範圍 左10°～右12°）');
  assert.equal(bearingText({ center: 90, left: 80, right: 100 }), '右方 90°（範圍 右80°～右100°）');
  assert.equal(bearingText({ center: 135, left: 120, right: 150 }), '右後方 135°（範圍 右120°～右150°）');
  assert.equal(bearingText({ center: 180, left: 165, right: -170 }), '正後方（範圍 右165°～左170°）');
  assert.equal(bearingText({ center: -180, left: 170, right: -175 }), '正後方（範圍 右170°～左175°）');
});

test('eventText in 360 mode does not say uncertain behind', () => {
  const ev = parseEvent(dv(4, 2, 70, 2, 1, 0xB2, 0x00, 0xA5, 0x00, 0x56, 0xFF));
  assert.equal(eventText(ev), '聽到『小明』');
});

test('parseStatus bLinked from fw_flags bit0', () => {
  assert.equal(parseStatus(dv(0, 0, 1, 1)).bLinked, true);
  assert.equal(parseStatus(dv(0, 0, 1, 0)).bLinked, false);
});

// ---- test mode: ground-truth marking ---------------------------------------
import { bearingFromXY, angleDiff, coneError, coneContains, recordsCsv } from './payload.js';

test('bearingFromXY: up is 0, clockwise, (-180, 180]', () => {
  assert.equal(bearingFromXY(0, -10), 0);
  assert.equal(bearingFromXY(10, 0), 90);
  assert.equal(bearingFromXY(0, 10), 180);
  assert.equal(bearingFromXY(-10, 0), -90);
  assert.equal(bearingFromXY(10, -10), 45);
});

test('angleDiff wraps across the back', () => {
  assert.equal(angleDiff(170, -170), -20);
  assert.equal(angleDiff(-170, 170), 20);
  assert.equal(angleDiff(30, 10), 20);
  assert.equal(angleDiff(180, -180), 0);
});

test('coneError and coneContains, 360 mode', () => {
  const c = { mode: '360', center: 178, left: 165, right: -170 };
  assert.equal(coneError(c, -175), 7);
  assert.equal(coneContains(c, -175), true);
  assert.equal(coneContains(c, 150), false);
  assert.equal(coneError({ mode: '360', center: 40, left: 25, right: 55 }, 90), 50);
});

test('mirrored cone counts the front/back mirror as a hit', () => {
  const c = { mode: 'mirrored', center: 30, left: 10, right: 50 };
  assert.equal(coneError(c, 150), 0);          // mirror of 30 is 150
  assert.equal(coneContains(c, 150), true);
  assert.equal(coneContains(c, 140), true);
  assert.equal(coneContains(c, -30), false);
});

test('recordsCsv has a header and one line per record', () => {
  const csv = recordsCsv([{ t: '15:03:21', seq: 5, mode: '360', center: 40, left: 25, right: 55,
                            conf: 80, truth: 45, err: 5, hit: true, note: '' }]);
  const lines = csv.trim().split('\n');
  assert.equal(lines.length, 2);
  assert.equal(lines[0], 'time,seq,mode,center,left,right,conf,truth,err,hit,note');
  assert.equal(lines[1], '15:03:21,5,360,40,25,55,80,45,5,1,');
});
