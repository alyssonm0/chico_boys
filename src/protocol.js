export const VERSION = 1;
export const DEVICE_TIMEOUT = 3500;
export const COMMAND_TTL = 400;
// Cerca de 6,7 publicações/s; reserva espaço para desarmar e diagnóstico no EMQX Serverless.
export const CONTROL_INTERVAL_MS = 150;
export const TOPIC_SUFFIXES = ['status', 'telemetry', 'ack', 'diagnostics/pong'];

const CLOCK_SAMPLE_WINDOW_MS = 10_000;
const MIN_DEVICE_CLOCK_MS = 1704067200000;

export class DeviceClock {
  #samples = [];
  #lastSentAt = 0;

  reset() {
    this.#samples = [];
    this.#lastSentAt = 0;
  }

  observe(clockUnixMs, receivedAt) {
    if (!Number.isSafeInteger(clockUnixMs) || clockUnixMs < MIN_DEVICE_CLOCK_MS) {
      this.reset();
      return;
    }
    this.#samples = this.#samples.filter(sample => receivedAt - sample.receivedAt < CLOCK_SAMPLE_WINDOW_MS);
    this.#samples.push({ receivedAt, offset: clockUnixMs - receivedAt });
  }

  sentAt(now, wallTime = Date.now()) {
    if (!this.#samples.length) return wallTime;
    // O maior offset corresponde ao status com menor atraso de entrega.
    // Avance com o relógio monotônico do navegador entre os status da ESP.
    const offset = Math.max(...this.#samples.map(sample => sample.offset));
    this.#lastSentAt = Math.max(this.#lastSentAt, Math.round(now + offset));
    return this.#lastSentAt;
  }
}

export function validateConfig({ url, prefix }, secure = false) {
  let parsed;
  try { parsed = new URL(url); } catch { throw new Error('Informe uma URL WebSocket válida.'); }
  if (!['ws:', 'wss:'].includes(parsed.protocol)) throw new Error('O navegador usa ws:// ou wss://, não mqtt://.');
  if (parsed.username || parsed.password) throw new Error('Use os campos de usuário e senha, sem credenciais na URL.');
  if (secure && parsed.protocol !== 'wss:') throw new Error('Um site HTTPS precisa de um broker wss:// com certificado válido.');
  if (!/^[a-zA-Z0-9_-]+(?:\/[a-zA-Z0-9_-]+)*$/.test(prefix)) throw new Error('Prefixo inválido. Use letras, números, /, _ e -, sem curingas.');
  if (prefix.length > 128) throw new Error('O prefixo deve ter até 128 caracteres.');
  return { url: parsed.href, prefix };
}

export function parsePayload(raw) {
  if (String(raw).length > 16384) throw new Error('Mensagem maior que 16 KB.');
  const value = JSON.parse(String(raw));
  if (!value || typeof value !== 'object' || Array.isArray(value)) throw new Error('A mensagem deve ser um objeto JSON.');
  if (value.v !== VERSION) throw new Error('Versão do protocolo ausente ou incompatível (esperado v: 1).');
  return value;
}

export function isStatus(value) {
  return typeof value.online === 'boolean' && typeof value.simulated === 'boolean' &&
    (value.armed === null || typeof value.armed === 'boolean') &&
    Array.isArray(value.capabilities) && value.capabilities.every(v => typeof v === 'string') &&
    (value.control_mode !== 'bridge' || (typeof value.arm_requested === 'boolean' && typeof value.operator_session === 'string' && typeof value.px4_connected === 'boolean')) &&
    (value.control_mode !== 'led_test' || (typeof value.led_on === 'boolean' && value.armed === null && value.px4_connected === false));
}

export function isFresh(state, now) {
  return state.connected && state.device?.online === true && state.lastStatus !== null && now - state.lastStatus < DEVICE_TIMEOUT;
}

// Permite solicitar desarme mesmo sem heartbeat recente; a ação permanece sem confirmação até ACK/status.
export function canRequestDisarm(state) { return state.connected; }

// bridge: intenção recebida na ESP; armed continua reservado ao estado real da PX4.
export function isBridge(device) { return device?.control_mode === 'bridge'; }

export function supportsArm(device) {
  return device?.control_mode !== 'led_test' && device?.capabilities?.includes('arm') === true;
}

export function controlState(device) {
  return isBridge(device) ? device.arm_requested : device?.armed;
}

export function commandConfirmed(device, pending) {
  return !!pending?.accepted && device?.online === true &&
    (pending.mode === null || (device.control_mode || 'vehicle') === pending.mode) &&
    controlState(device) === pending.target &&
    (!isBridge(device) || device.last_command_id === pending.id);
}

export function canDrive(state, now) {
  const device = state.device;
  const permitted = isBridge(device)
    ? device.arm_requested === true && device.operator_session === state.sessionId &&
      ((!device.px4_required && device.px4_connected !== true) || (device.px4_connected === true && device.armed === true))
    : device?.armed === true;
  return isFresh(state, now) && device.control_mode !== 'led_test' && permitted &&
    device.capabilities.includes('manual_control') && state.operatorEnabled && !state.pending;
}

export function normalizeAxes(x, y, limit) {
  if (![x, y, limit].every(Number.isFinite)) return { throttle: 0, steering: 0 };
  const mag = Math.max(1, Math.hypot(x, y));
  const scale = Math.max(0, Math.min(1, limit));
  const deadzone = n => Math.abs(n) < 0.08 ? 0 : n;
  return { throttle: Number((deadzone(y / mag) * scale).toFixed(3)), steering: Number((deadzone(x / mag) * scale).toFixed(3)) };
}

export function envelope(type, sessionId, seq, extra = {}, sentAt = Date.now()) {
  return { ...extra, v: VERSION, type, id: `${sessionId}:${seq}`, session_id: sessionId, seq, sent_at: sentAt, ttl_ms: type === 'manual_control' ? COMMAND_TTL : 2000 };
}
