import mqtt from 'mqtt';
import { TOPIC_SUFFIXES, parsePayload, validateConfig } from './protocol.js';

// Transport only. No automatic command queue, no retained commands, no persistent session.
export class MqttSession {
  constructor(onEvent) { this.onEvent = onEvent; this.client = null; this.ready = false; }
  connect(config, secure = false) {
    const validated = validateConfig(config, secure);
    this.disconnect();
    this.prefix = validated.prefix;
    const client = mqtt.connect(validated.url, {
      clientId: `rover-web-${crypto.randomUUID().slice(0, 12)}`,
      protocolVersion: 4, clean: true, keepalive: 15, connectTimeout: 8000,
      reconnectPeriod: 2000, queueQoSZero: false, resubscribe: false,
      username: config.username || undefined, password: config.password || undefined,
    });
    this.client = client;
    const emit = event => { if (this.client === client) this.onEvent(event); };
    emit({ type: 'connecting' });
    client.on('connect', () => {
      if (this.client !== client) return;
      client.subscribe(TOPIC_SUFFIXES.map(suffix => `${this.prefix}/${suffix}`), { qos: 0 }, (err, grants) => {
        if (this.client !== client || !client.connected) return;
        if (err || !grants || grants.some(grant => grant.qos === 128)) {
          emit({ type: 'error', message: 'O broker recusou a assinatura dos tópicos.' });
          this.disconnect(); return;
        }
        this.ready = true;
        emit({ type: 'connected' });
      });
    });
    client.on('reconnect', () => { if (this.client !== client) return; this.ready = false; emit({ type: 'reconnecting' }); });
    client.on('close', () => { if (this.client !== client) return; this.ready = false; emit({ type: 'disconnected' }); });
    client.on('error', error => emit({ type: 'error', message: error.message || 'Falha MQTT.' }));
    client.on('message', (topic, payload, packet) => {
      if (this.client !== client) return;
      const suffix = topic.slice(this.prefix.length + 1);
      if (!topic.startsWith(`${this.prefix}/`) || !TOPIC_SUFFIXES.includes(suffix)) return;
      try { emit({ type: 'message', suffix, topic, payload: parsePayload(payload), retained: packet.retain === true }); }
      catch (error) { emit({ type: 'invalid', topic, message: error.message }); }
    });
  }
  publish(suffix, payload) {
    if (!this.ready || !this.client?.connected) throw new Error('Broker desconectado. Comando não enviado.');
    this.client.publish(`${this.prefix}/${suffix}`, JSON.stringify(payload), { qos: 0, retain: false }, err => {
      if (err) this.onEvent({ type: 'error', message: `Falha no envio: ${err.message}` });
    });
  }
  disconnect() {
    const client = this.client;
    this.client = null; this.ready = false;
    if (client) { client.end(true); this.onEvent({ type: 'disconnected' }); }
  }
}
