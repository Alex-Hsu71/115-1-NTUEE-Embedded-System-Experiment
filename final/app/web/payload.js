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

// Event is 4 bytes (seq, dir, conf, kw); 7 bytes with the single-board cone appended
// (center, left, right as int8 degrees -90 left .. 0 front .. +90 right, front/back mirrored);
// or 11 bytes (dual-board firmware): mode (0 mirrored, 1 = 360) then center, left, right
// as int16 LE. In 360 mode angles are bearings -180..180, 0 front, clockwise; left is the
// counter-clockwise edge and may be numerically above right when the cone crosses the back.
export function parseEvent(dv) {
  if (![4, 7, 11].includes(dv.byteLength)) {
    throw new Error(`Event 長度 ${dv.byteLength}，應為 4、7 或 11`);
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
    cone: dv.byteLength === 7 ? parseCone(dv) : dv.byteLength === 11 ? parseCone16(dv) : null,
  };
}

// Firmware sends all three angles as INT8_MIN (FUSION_ANGLE_UNKNOWN) when it can't estimate a cone.
const ANGLE_UNKNOWN = -128;

const ANGLE_UNKNOWN_16 = -32768;

function parseCone(dv) {
  return checkMirrored({ center: dv.getInt8(4), left: dv.getInt8(5), right: dv.getInt8(6) }, ANGLE_UNKNOWN);
}

function parseCone16(dv) {
  const mode = dv.getUint8(4);
  if (mode > 1) throw new Error(`未知模式 ${mode}`);
  const a = { center: dv.getInt16(5, true), left: dv.getInt16(7, true), right: dv.getInt16(9, true) };
  if (mode === 0) return checkMirrored(a, ANGLE_UNKNOWN_16);
  if (Object.values(a).every((v) => v === ANGLE_UNKNOWN_16)) return null;
  for (const v of Object.values(a)) {
    if (v < -180 || v > 180) throw new Error(`方位 ${v}° 超出 ±180°`);
  }
  return { mode: '360', ...a };
}

function checkMirrored(angles, unknown) {
  const cone = angles;
  if (Object.values(cone).every((v) => v === unknown)) return null;
  for (const v of Object.values(cone)) {
    if (v < -90 || v > 90) throw new Error(`角度 ${v}° 超出 ±90°`);
  }
  if (!(cone.left <= cone.center && cone.center <= cone.right)) {
    throw new Error(`扇形邊界錯誤 ${cone.left}/${cone.center}/${cone.right}`);
  }
  return { mode: 'mirrored', ...cone };
}

// 360 cone as a clockwise sweep from the left edge: to (and center) are unwrapped so
// that from <= center <= to.
export function sector360({ center, left, right }) {
  const to = right < left ? right + 360 : right;
  const c = center < left ? center + 360 : center;
  return { from: left, to, center: c };
}

const sideLabel = (b) => (Math.abs(b) >= 180 ? '正後' : b === 0 ? '正前' : b > 0 ? `右${b}°` : `左${-b}°`);

function sectorName(c) {
  const a = Math.abs(c);
  const side = c > 0 ? '右' : '左';
  if (a <= 15) return '正前方';
  if (a >= 165) return '正後方';
  if (a < 75) return `${side}前方 ${a}°`;
  if (a <= 105) return `${side}方 ${a}°`;
  return `${side}後方 ${a}°`;
}

export function bearingText({ center, left, right }) {
  return `${sectorName(center)}（範圍 ${sideLabel(left)}～${sideLabel(right)}）`;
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
  const flags = dv.getUint8(3);
  return { uptimeS: dv.getUint16(0, true), state: STATES[s], flags, bLinked: (flags & 1) !== 0 };
}

export function eventText(ev) {
  if (ev.cone && ev.cone.mode === '360') return `聽到『${ev.name}』`;   // direction is in bearingText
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

// ---- test mode: compare events with the direction the user marks -----------
// Bearings: degrees, 0 = front (up on the compass), clockwise, (-180, 180].

const wrap180 = (d) => {
  let x = ((d % 360) + 360) % 360;        // [0, 360)
  if (x > 180) x -= 360;
  return x === -180 ? 180 : x;
};

// SVG point (x right, y down) relative to the centre -> bearing.
export function bearingFromXY(x, y) {
  return wrap180(Math.round(Math.atan2(x, -y) * 180 / Math.PI));
}

// Signed a - b, wrapped to (-180, 180].
export function angleDiff(a, b) {
  return wrap180(a - b);
}

const absDiff = (a, b) => Math.abs(angleDiff(a, b));

// Degrees between the cone centre and the true bearing. A mirrored (single-board)
// cone also stands for its front/back mirror 180 - centre, so the nearer one counts.
export function coneError(cone, truth) {
  const e = absDiff(cone.center, truth);
  return cone.mode === 'mirrored' ? Math.min(e, absDiff(180 - cone.center, truth)) : e;
}

function inSweep(from, to, truth) {           // clockwise sweep from -> to
  const span = ((to - from) % 360 + 360) % 360;
  const off = ((truth - from) % 360 + 360) % 360;
  return off <= span;
}

export function coneContains(cone, truth) {
  if (inSweep(cone.left, cone.right, truth)) return true;
  return cone.mode === 'mirrored' && inSweep(180 - cone.right, 180 - cone.left, truth);
}

const CSV_COLS = ['time', 'seq', 'mode', 'center', 'left', 'right', 'conf', 'truth', 'err', 'hit', 'note'];

export function recordsCsv(records) {
  const cell = (v) => (typeof v === 'boolean' ? (v ? '1' : '0') : String(v ?? '').replace(/[,\n]/g, ' '));
  const t = (r) => ({ time: r.t, ...r });
  return [CSV_COLS.join(','), ...records.map((r) => CSV_COLS.map((k) => cell(t(r)[k])).join(','))].join('\n') + '\n';
}
