import test from 'node:test';
import assert from 'node:assert/strict';
import mqtt from 'mqtt';
import { startBroker } from '../scripts/broker.mjs';
import { startSimulator } from '../scripts/simulator.mjs';
import { envelope } from '../src/protocol.js';

function message(client,topic,predicate=()=>true,timeout=4000){return new Promise((resolve,reject)=>{const timer=setTimeout(()=>{client.off('message',listener);reject(new Error(`Timeout: ${topic}`));},timeout);const listener=(t,raw)=>{if(t!==topic)return;let v;try{v=JSON.parse(raw);}catch{return;}if(predicate(v)){clearTimeout(timer);client.off('message',listener);resolve(v);}};client.on('message',listener);});}
test('WebSocket ↔ broker ↔ cliente TCP: ping, confirmação, movimento e timeout', {timeout:15000}, async t=>{
  const broker=await startBroker({tcpPort:0,wsPort:0});
  t.after(()=>broker.close());
  const sim=startSimulator({url:`mqtt://127.0.0.1:${broker.tcpPort}`});t.after(()=>sim.close());
  const browser=await mqtt.connectAsync(`ws://127.0.0.1:${broker.wsPort}/mqtt`,{protocolVersion:4,reconnectPeriod:0,queueQoSZero:false});
  t.after(()=>browser.endAsync(true));
  await browser.subscribeAsync('roverlab/simulador/#');
  await message(browser,'roverlab/simulador/status',v=>v.online===true);
  const publish=(suffix,value)=>browser.publishAsync(`roverlab/simulador/${suffix}`,JSON.stringify(value),{qos:0,retain:false});
  const ping=envelope('ping','test',1);const pong=message(browser,'roverlab/simulador/diagnostics/pong',v=>v.id===ping.id);await publish('diagnostics/ping',ping);assert.equal((await pong).simulated,true);
  const arm=envelope('arm','test',2);const ack=message(browser,'roverlab/simulador/ack',v=>v.id===arm.id);const armed=message(browser,'roverlab/simulador/status',v=>v.armed===true);await publish('command',arm);assert.equal((await ack).result,'accepted');await armed;
  const moving=message(browser,'roverlab/simulador/telemetry',v=>v.speed>0);await publish('control',envelope('manual_control','test',3,{throttle:.3,steering:0}));await moving;
  await message(browser,'roverlab/simulador/telemetry',v=>v.speed===0);
  const stale=envelope('manual_control','test',4,{throttle:1,steering:0});stale.sent_at-=5000;await publish('control',stale);assert.equal((await message(browser,'roverlab/simulador/telemetry')).speed,0);
});
