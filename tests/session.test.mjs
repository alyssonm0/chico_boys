import test from 'node:test';
import assert from 'node:assert/strict';
import { startBroker } from '../scripts/broker.mjs';
import { MqttSession } from '../src/session.js';

test('trocar conexão não deixa eventos antigos invalidarem a sessão nova', {timeout:10000}, async t => {
  const broker = await startBroker({tcpPort:0,wsPort:0});
  t.after(() => broker.close());
  let resolveConnected;
  const session = new MqttSession(event => { if (event.type === 'connected') resolveConnected?.(); });
  t.after(() => session.disconnect());
  const connect = () => new Promise(resolve => {
    resolveConnected = resolve;
    session.connect({url:`ws://127.0.0.1:${broker.wsPort}/mqtt`,prefix:'roverlab/test'});
  });
  await connect();
  const oldClient = session.client;
  await connect();
  oldClient.emit('close');
  assert.equal(session.ready,true);
  session.disconnect();
  assert.throws(() => session.publish('control',{v:1,throttle:1}),/desconectado/);
});
