// BLE contract with the NameAlert firmware (firmware/App/Inc/ble_app.h, ble_payload.h).
// Pure logic only: no DOM, shared by index.html and the Node tests.

export const DEVICE_NAME = 'NameAlert';
export const SERVICE_UUID = 'f2269328-c07c-4116-9918-222d1069d3ba';
export const EVENT_UUID = 'dba22a1d-d8db-48b8-afc5-974ffe7f5dc5';
export const STATUS_UUID = 'de38e7d1-3c2c-41b1-b1a7-10cb9877633f';
export const HEARTBEAT_TIMEOUT_MS = 5000;

const DIRECTIONS = ['L', 'R', 'U'];
const STATES = ['idle', 'listening', 'cooldown'];
// keyword_id -> displayed name; any id not listed shows DEFAULT_NAME.
const KEYWORD_NAMES = {};
const DEFAULT_NAME = '小明';

// Event is 4 bytes (seq, dir, conf, kw), or 7 bytes with the DOA cone appended:
// center, left edge, right edge as int8 degrees, -90 (left) .. 0 (front) .. +90 (right).
export function parseEvent(dv) {
  if (dv.byteLength !== 4 && dv.byteLength !== 7) {
    throw new Error(`Event 長度 ${dv.byteLength}，應為 4 或 7`);
  }
  const d = dv.getUint8(1);
  if (d >= DIRECTIONS.length) throw new Error(`未知方向值 ${d}`);
  const keywordId = dv.getUint8(3);
  return {
    seq: dv.getUint8(0),
    direction: DIRECTIONS[d],
    confidence: dv.getUint8(2),
    keywordId,
    name: KEYWORD_NAMES[keywordId] ?? DEFAULT_NAME,
    cone: dv.byteLength === 7 ? parseCone(dv) : null,
  };
}

// Firmware sends all three angles as INT8_MIN (FUSION_ANGLE_UNKNOWN) when it can't estimate a cone.
const ANGLE_UNKNOWN = -128;

function parseCone(dv) {
  const cone = { center: dv.getInt8(4), left: dv.getInt8(5), right: dv.getInt8(6) };
  if (Object.values(cone).every((v) => v === ANGLE_UNKNOWN)) return null;
  for (const v of Object.values(cone)) {
    if (v < -90 || v > 90) throw new Error(`角度 ${v}° 超出 ±90°`);
  }
  if (!(cone.left <= cone.center && cone.center <= cone.right)) {
    throw new Error(`扇形邊界錯誤 ${cone.left}/${cone.center}/${cone.right}`);
  }
  return cone;
}

// Two mics can't tell front from back, so the cone is drawn twice: in front and mirrored behind.
// Bearings: 0 = front, clockwise (+90 = right, 180 = back). Mirror of θ is 180 − θ.
export function coneSectors({ center, left, right }) {
  return {
    front: { from: left, to: right, center },
    back: { from: 180 - right, to: 180 - left, center: 180 - center },
  };
}

export function angleText({ center, left, right }) {
  const side = center > 0 ? '右' : center < 0 ? '左' : '正';
  const range = left < 0 && right > 0
    ? `左${-left}°～右${right}°`
    : `${Math.min(Math.abs(left), Math.abs(right))}°～${Math.max(Math.abs(left), Math.abs(right))}°`;
  const where = center === 0 ? '正前或正後' : `${side}前或${side}後 ${Math.abs(center)}°`;
  return `${where}（範圍 ${range}）`;
}

export function parseStatus(dv) {
  if (dv.byteLength !== 4) throw new Error(`Status 長度 ${dv.byteLength}，應為 4`);
  const s = dv.getUint8(2);
  if (s >= STATES.length) throw new Error(`未知狀態值 ${s}`);
  return { uptimeS: dv.getUint16(0, true), state: STATES[s], flags: dv.getUint8(3) };
}

export function eventText(ev) {
  if (ev.direction === 'L') return `← 左側聽到『${ev.name}』`;
  if (ev.direction === 'R') return `右側聽到『${ev.name}』 →`;
  return `聽到『${ev.name}』，方向不確定`;
}

// Firmware seq is u8 and wraps; only an exact repeat of the previous seq is a duplicate.
export function createEventFilter() {
  let last = null;
  return {
    isNew(seq) {
      if (seq === last) return false;
      last = seq;
      return true;
    },
    reset() { last = null; },
  };
}

export function linkState({ gattConnected, lastStatusMs, nowMs, lastState }) {
  if (!gattConnected) return 'disconnected';
  if (lastStatusMs == null || nowMs - lastStatusMs > HEARTBEAT_TIMEOUT_MS) return 'stale';
  return lastState;
}
