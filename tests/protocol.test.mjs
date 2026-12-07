import test from 'node:test';
import assert from 'node:assert/strict';
import { DeviceClock, isStatus, isBridge, supportsArm, controlState, commandConfirmed, canDrive, canRequestDisarm, isFresh, normalizeAxes, parsePayload, validateConfig, DEVICE_TIMEOUT, CONTROL_INTERVAL_MS, envelope } from '../src/protocol.js';

test('controle exige conexão, heartbeat atual, confirmação de armado e habilitação do operador',()=>{
  const state={connected:true,lastStatus:1000,operatorEnabled:true,pending:null,device:{online:true,armed:true,capabilities:['manual_control']}};
  assert.equal(canDrive(state,1100),true);
  for(const changed of [{connected:false},{lastStatus:null},{operatorEnabled:false},{pending:{id:'1'}},{device:{...state.device,armed:false}},{device:{...state.device,capabilities:['diagnostics']}}])assert.equal(canDrive({...state,...changed},1100),false);
  assert.equal(isFresh(state,1000+DEVICE_TIMEOUT),false);
  assert.equal(canDrive(state,1000+DEVICE_TIMEOUT),false);
});
test('desarme pode ser solicitado com heartbeat vencido, mas exige broker conectado',()=>{
  const state={connected:true,lastStatus:0,device:{online:true,armed:true}};
  assert.equal(isFresh(state,DEVICE_TIMEOUT),false);
  assert.equal(canRequestDisarm(state),true);
  assert.equal(canRequestDisarm({...state,connected:false}),false);
  assert.ok(CONTROL_INTERVAL_MS>=125); // abaixo de 10 publicações/s, com margem para desarmar
});
test('joystick limita diagonais e entradas inválidas e aplica zona morta',()=>{
  const diagonal=normalizeAxes(4,4,.3);assert.ok(Math.hypot(diagonal.throttle,diagonal.steering)<=.301);
  assert.deepEqual(normalizeAxes(.01,.01,.3),{throttle:0,steering:0});
  assert.deepEqual(normalizeAxes(NaN,1,.3),{throttle:0,steering:0});
});
test('HTTPS rejeita MQTT sem WSS, credenciais na URL e curingas em tópicos',()=>{
  assert.throws(()=>validateConfig({url:'ws://localhost:9001/mqtt',prefix:'roverlab/test'},true),/HTTPS/);
  assert.throws(()=>validateConfig({url:'mqtt://localhost',prefix:'roverlab/test'}),/navegador/);
  assert.throws(()=>validateConfig({url:'wss://user:pass@host/mqtt',prefix:'roverlab/test'}),/credenciais/);
  assert.throws(()=>validateConfig({url:'wss://host/mqtt',prefix:'roverlab/#'}),/Prefixo/);
  assert.equal(validateConfig({url:'wss://host/mqtt',prefix:'roverlab/esp32-01'},true).prefix,'roverlab/esp32-01');
});
test('mensagens malformadas ou incompatíveis não são aceitas',()=>{
  for(const raw of ['null','[]','{"v":2}','{oops}','x'.repeat(17000)])assert.throws(()=>parsePayload(raw));
  assert.equal(parsePayload('{"v":1,"online":true}').online,true);
});
test('envelope identifica sessão e sequência e possui prazo de validade',()=>{
  const payload=envelope('manual_control','session',42,{throttle:.3});
  assert.equal(payload.id,'session:42');assert.equal(payload.ttl_ms,400);assert.equal(payload.v,1);
  assert.equal(envelope('arm','session',43,{},1795313180000).sent_at,1795313180000);
});

test('um status atrasado não faz o joystick parecer vencido na ESP32', () => {
  const clock = new DeviceClock();
  const epoch = 1796671738000;
  clock.observe(epoch, 20); // 20 ms da ESP ao navegador.
  const first = clock.sentAt(500, epoch + 500);
  clock.observe(epoch + 500, 730); // O status seguinte levou 230 ms.
  const second = clock.sentAt(800, epoch - 200); // O relógio local também foi ajustado.
  assert.equal(second - first, 300);
  const command = envelope('manual_control', 'session', 1, { throttle: .3 }, second);
  const receivedAtEsp = epoch + 1000;
  assert.equal(receivedAtEsp - command.sent_at, 220);
  assert.equal(command.ttl_ms, 400);
  assert.ok(receivedAtEsp - command.sent_at < command.ttl_ms);
});

test('relógio do dispositivo descarta amostras antigas, mantém a ordem e reinicia na troca de sessão', () => {
  const clock = new DeviceClock();
  const epoch = 1796671738000;
  assert.equal(clock.sentAt(0, epoch), epoch);
  clock.observe(epoch, 20);
  clock.observe(epoch + 9500, 9730);
  const before = clock.sentAt(10_190);
  clock.observe(epoch + 10_000, 10_230);
  assert.equal(clock.sentAt(10_240), before);
  assert.equal(clock.sentAt(10_450), epoch + 10_220);
  clock.reset();
  assert.equal(clock.sentAt(10_460, epoch + 123), epoch + 123);
  clock.observe(epoch + 10_000, 10_465);
  clock.observe(undefined, 10_466);
  assert.equal(clock.sentAt(10_467, epoch + 456), epoch + 456);
});


test('firmware antigo não anuncia suporte ao joystick na interface nova',()=>{
  const device={online:true,simulated:false,armed:null,px4_connected:false,control_mode:'led_test',led_on:false,capabilities:['diagnostics','led_test']};
  assert.equal(isStatus(device),true);
  assert.equal(supportsArm(device),false);
  assert.equal(canDrive({connected:true,lastStatus:1000,operatorEnabled:true,pending:null,device},1100),false);
});

test('ponte libera joystick da sessão dona e distingue pedido de estado PX4',()=>{
  const device={online:true,simulated:false,armed:null,px4_connected:false,control_mode:'bridge',arm_requested:true,operator_session:'a',capabilities:['arm','manual_control'],last_command_id:'a:1'};
  const state={connected:true,lastStatus:1000,operatorEnabled:true,pending:null,device,sessionId:'a'};
  assert.equal(isStatus(device),true); assert.equal(isBridge(device),true);
  assert.equal(supportsArm(device),true); assert.equal(controlState(device),true);
  assert.equal(canDrive(state,1100),true);
  assert.equal(canDrive({...state,device:{...device,px4_required:true,px4_connected:false}},1100),false);
  assert.equal(device.armed,null); // ESP recebendo não é PX4 armada.
  assert.equal(canDrive({...state,sessionId:'b'},1100),false);
  assert.equal(canDrive({...state,device:{...device,px4_connected:true,armed:false}},1100),false);
  assert.equal(canDrive({...state,device:{...device,px4_connected:true,armed:true}},1100),true);
  assert.equal(canDrive({...state,device:{...device,arm_requested:false}},1100),false);
  assert.equal(isStatus({...device,arm_requested:undefined}),false);
  const pending={id:'a:1',target:true,mode:'bridge',accepted:true};
  assert.equal(commandConfirmed(device,pending),true);
  assert.equal(commandConfirmed(device,{...pending,target:false,mode:null,id:'a:2'}),false);
  assert.equal(commandConfirmed({...device,arm_requested:false,last_command_id:'a:2'},{...pending,target:false,mode:null,id:'a:2'}),true);
  assert.equal(commandConfirmed({...device,last_command_id:'old'},pending),false);
  assert.equal(commandConfirmed(device,{...pending,accepted:false}),false);
  assert.equal(commandConfirmed({...device,armed:true,control_mode:'vehicle'},pending),false);
});
