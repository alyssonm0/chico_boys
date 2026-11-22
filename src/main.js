import './style.css';
import { MqttSession } from './session.js';
import { isBridge, supportsArm, controlState, commandConfirmed, canDrive, canRequestDisarm, envelope, isFresh, isStatus, normalizeAxes, TOPIC_SUFFIXES, CONTROL_INTERVAL_MS } from './protocol.js';

const icons = {
  rover: '<rect x="5" y="7" width="14" height="10" rx="3"/><path d="M9 7V4h6v3M3 9v6m18-6v6M8 17v3m8-3v3"/>',
  control: '<circle cx="12" cy="12" r="8"/><path d="M12 7v10M7 12h10"/>',
  wave: '<path d="M2 12h4l3-8 5 16 3-8h5"/>',
  plug: '<path d="M8 3v5m8-5v5M6 8h12v3a6 6 0 0 1-12 0V8Zm6 9v4"/>',
  log: '<rect x="5" y="3" width="14" height="18" rx="2"/><path d="M9 8h6m-6 4h6m-6 4h3"/>',
  arrow: '<path d="m8 5 7 7-7 7"/>',
  battery: '<rect x="3" y="7" width="16" height="10" rx="2"/><path d="M22 10v4M6 10v4m4-4v4m4-4v4"/>',
  link: '<path d="m10 13 4-4m-6 6-2 2a4 4 0 0 1-6-6l4-4a4 4 0 0 1 6 0m4 2 2-2a4 4 0 0 1 6 6l-4 4a4 4 0 0 1-6 0" transform="translate(1 0) scale(.9)"/>',
  gps: '<circle cx="12" cy="12" r="7"/><circle cx="12" cy="12" r="2"/><path d="M12 2v3m0 14v3M2 12h3m14 0h3"/>',
  speed: '<path d="M4 18a9 9 0 1 1 16 0M12 13l5-6"/><circle cx="12" cy="13" r="2"/>',
  stop: '<rect x="5" y="5" width="14" height="14" rx="3"/>',
  power: '<path d="M12 2v10M6 5a9 9 0 1 0 12 0"/>',
  check: '<path d="m5 12 4 4L19 6"/>',
};
const icon = name => `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${icons[name] || icons.rover}</svg>`;
const nav = [['control','control','Operação'],['telemetry','wave','Telemetria'],['mqtt','plug','Conexão MQTT'],['events','log','Eventos']];
document.querySelector('#app').innerHTML = `
  <aside class="sidebar">
    <a class="brand" href="#control"><span class="brand-mark">${icon('rover')}</span><span>rover<span class="brand-light">lab</span><small>ESTAÇÃO DE CONTROLE</small></span></a>
    <p class="nav-caption">ROVER / 01</p>
    <nav aria-label="Navegação principal">${nav.map(([id,i,label])=>`<button data-page="${id}" class="nav-item ${id==='control'?'active':''}" ${id==='control'?'aria-current="page"':''}>${icon(i)}<span>${label}</span>${icon('arrow')}</button>`).join('')}</nav>
    <div class="sidebar-bottom"><span class="small-dot"></span><div>Projeto de embarcados<small>ESP32 · MQTT · PX4</small></div></div>
  </aside>
  <div class="workspace">
    <header class="topbar"><div class="breadcrumb">Rover Lab <span>/</span> <strong id="page-title">Operação</strong></div><div class="top-status"><span class="pill" id="broker-pill">Broker desconectado</span><span class="version">v0.4</span></div></header>
    <main>
      <section id="page-control" class="page">
        <div class="page-heading"><div><div class="eyebrow">PAINEL DO VEÍCULO</div><h1>Central de operação.</h1><p>Movimento, conexão e telemetria em um só lugar.</p></div><button class="button secondary" data-go="mqtt">${icon('plug')} Configurar conexão</button></div>
        <div class="notice" id="welcome-notice"><span>${icon('plug')}</span><div><strong>Vamos conectar sua ESP32</strong><p>Configure o broker na aba Conexão MQTT. Nenhum comando é enviado automaticamente.</p></div><button class="text-button" data-go="mqtt">Começar →</button></div>
        <article class="panel arming-panel" aria-label="Ativação do veículo"><div class="arming-copy"><div class="eyebrow">ATIVAÇÃO DO VEÍCULO</div><h2>Arme para iniciar a operação</h2><div class="control-gate"><label><input type="checkbox" id="enable-control" disabled> Habilitar controle nesta sessão</label><p id="control-reason">Conecte um dispositivo para verificar as capacidades.</p></div></div><div class="arming-buttons"><div class="arm-actions"><button id="arm" class="button primary" disabled>${icon('power')} Armar</button><button id="disarm" class="button secondary" disabled>Desarmar</button></div><p id="command-result" class="footnote" role="status">Acompanhe a confirmação do comando e o estado da PX4.</p></div></article>
        <div class="metrics">
          <article class="metric"><div class="metric-label">Velocidade medida ${icon('speed')}</div><div class="metric-value"><span data-value="speed">—</span><small>m/s</small></div><div class="metric-caption" data-freshness>Aguardando telemetria</div></article>
          <article class="metric"><div class="metric-label">Bateria ${icon('battery')}</div><div class="metric-value"><span data-value="battery_pct">—</span><small>%</small></div><div class="metric-caption"><span data-value="battery_v">—</span> V · tensão</div></article>
          <article class="metric"><div class="metric-label">Latência de ida e volta ${icon('link')}</div><div class="metric-value"><span id="rtt">—</span><small>ms</small></div><div class="metric-caption">Tempo de resposta do dispositivo</div></article>
          <article class="metric"><div class="metric-label">GPS ${icon('gps')}</div><div class="metric-value"><span data-value="satellites">—</span><small>satélites</small></div><div class="metric-caption" id="gps-fix">Aguardando posição</div></article>
        </div>
        <div class="control-layout">
          <article class="panel joystick-panel"><div class="panel-heading"><h2>${icon('control')} Controle de movimento</h2><span class="label">MANUAL</span></div>
            <div class="control-mode"><span>Joystick virtual</span><span class="muted">Mouse, toque ou setas</span></div>
            <div id="joystick" class="joystick" aria-label="Área do joystick"><div class="joy-ring"></div><div class="joy-axis horizontal"></div><div class="joy-axis vertical"></div><span class="joy-label front">FRENTE</span><span class="joy-label back">RÉ</span><span class="joy-label left">E</span><span class="joy-label right">D</span><button id="joystick-handle" class="joystick-handle" aria-label="Joystick: use as setas do teclado" disabled>${icon('control')}</button></div>
            <p id="joystick-status" class="joystick-status" role="status">Aguardando conexão</p><div class="axis-readings"><div><span>TRAÇÃO</span><strong id="throttle">0<small>%</small></strong></div><div><span>DIREÇÃO</span><strong id="steering">0<small>%</small></strong></div></div>
            <div class="received-control"><span>Recebido na ESP32</span><strong id="received-axes">—</strong><small id="received-state">Aguardando comandos</small></div>
            <div class="dpad" aria-label="Botões direcionais"><button data-direction="left" aria-label="Virar à esquerda" disabled>←</button><button data-direction="forward" aria-label="Avançar" disabled>↑</button><button data-direction="backward" aria-label="Recuar" disabled>↓</button><button data-direction="right" aria-label="Virar à direita" disabled>→</button></div>
            <div class="slider-label"><label for="command-limit">Limite de comando</label><strong id="limit-label">30%</strong></div><input id="command-limit" type="range" min="10" max="100" step="5" value="30"><p class="footnote">Solte o controle para enviar neutro. O limite é de comando, não de velocidade.</p>
          </article>
          <div class="right-column"><article class="panel"><div class="panel-heading"><h2>${icon('rover')} Estado do veículo</h2><span class="pill" id="armed-pill">Desconhecido</span></div><div class="device-name"><span class="device-symbol">${icon('rover')}</span><div><strong id="device-name">ESP32 · aguardando</strong><span id="source-label">Sem dados de um dispositivo</span></div></div><dl class="status-list"><div><dt>Broker MQTT</dt><dd id="broker-state">Desconectado</dd></div><div><dt>Dispositivo</dt><dd id="device-state">Aguardando</dd></div><div><dt>Integração PX4</dt><dd id="px4-state">Não informada</dd></div><div><dt>Último heartbeat</dt><dd id="heartbeat-age">—</dd></div></dl></article>
          <article class="stop-panel"><div><h2>Parar movimento</h2><p>Zera o comando e bloqueia o joystick.</p></div><button id="stop" class="button danger" disabled>${icon('stop')} Parar</button><small>A parada remota depende da conexão. O veículo precisa de timeout local.</small></article></div>
        </div>
      </section>
      <section id="page-telemetry" class="page" hidden><div class="page-heading"><div><div class="eyebrow">DADOS DO DISPOSITIVO</div><h1>Telemetria.</h1><p id="telemetry-summary">Nenhuma telemetria recebida nesta sessão.</p></div><span class="pill" id="telemetry-source">Sem dados</span></div><div class="sensor-grid">
        <article class="panel"><div class="panel-heading"><h2>Orientação</h2><span class="label">GRAUS</span></div><dl class="sensor-list"><div><dt>Roll</dt><dd data-value="roll">—</dd></div><div><dt>Pitch</dt><dd data-value="pitch">—</dd></div><div><dt>Yaw</dt><dd data-value="yaw">—</dd></div></dl></article>
        <article class="panel"><div class="panel-heading"><h2>Aceleração</h2><span class="label">m/s²</span></div><dl class="sensor-list"><div><dt>Eixo X</dt><dd data-value="ax">—</dd></div><div><dt>Eixo Y</dt><dd data-value="ay">—</dd></div><div><dt>Eixo Z</dt><dd data-value="az">—</dd></div></dl></article>
        <article class="panel"><div class="panel-heading"><h2>Giroscópio</h2><span class="label">rad/s</span></div><dl class="sensor-list"><div><dt>Eixo X</dt><dd data-value="gx">—</dd></div><div><dt>Eixo Y</dt><dd data-value="gy">—</dd></div><div><dt>Eixo Z</dt><dd data-value="gz">—</dd></div></dl></article>
        <article class="panel"><div class="panel-heading"><h2>Posição GPS</h2>${icon('gps')}</div><dl class="sensor-list"><div><dt>Latitude</dt><dd data-value="lat">—</dd></div><div><dt>Longitude</dt><dd data-value="lon">—</dd></div><div><dt>Satélites</dt><dd data-value="satellites">—</dd></div></dl></article>
        <article class="panel"><div class="panel-heading"><h2>Energia</h2>${icon('battery')}</div><dl class="sensor-list"><div><dt>Carga (%)</dt><dd data-value="battery_pct">—</dd></div><div><dt>Tensão (V)</dt><dd data-value="battery_v">—</dd></div><div><dt>Corrente (A)</dt><dd data-value="current_a">—</dd></div></dl></article>
        <article class="panel"><div class="panel-heading"><h2>ESP32</h2>${icon('plug')}</div><dl class="sensor-list"><div><dt>Wi-Fi (dBm)</dt><dd data-value="wifi_rssi">—</dd></div><div><dt>Tempo ligada (s)</dt><dd data-value="uptime_s">—</dd></div><div><dt>Memória livre (bytes)</dt><dd data-value="free_heap">—</dd></div></dl></article>
      </div><details class="panel raw-panel"><summary>Inspecionar mensagem de telemetria <span class="label">JSON</span></summary><pre id="telemetry-json">Aguardando dados. Campos ausentes permanecem vazios.</pre></details></section>
      <section id="page-mqtt" class="page" hidden><div class="page-heading"><div><div class="eyebrow">CONEXÃO & DIAGNÓSTICO</div><h1>Conexão do veículo.</h1><p>Conecte o broker e confirme o caminho com uma resposta do dispositivo.</p></div></div><div class="connection-layout"><article class="panel"><div class="panel-heading"><h2>${icon('plug')} Configuração MQTT</h2><span class="label">MQTT 3.1.1</span></div><form id="connection-form"><label>Endereço WebSocket do broker<input id="broker-url" type="url" placeholder="wss://seu-broker:8084/mqtt" required spellcheck="false"><small>Use o endereço WSS do seu broker para acessar pela internet.</small></label><label>Prefixo de tópicos<input id="topic-prefix" required spellcheck="false" placeholder="roverlab/esp32-01"><small>Precisa ser o mesmo configurado na ESP32.</small></label><div class="form-columns"><label>Usuário MQTT<input id="mqtt-user" autocomplete="off"></label><label>Senha MQTT<input id="mqtt-password" type="password" autocomplete="off"><small>Mantida apenas nesta sessão.</small></label></div><div class="form-actions"><button class="button primary" type="submit" id="connect">Conectar ao broker</button><button class="button secondary" type="button" id="disconnect" disabled>Desconectar</button></div><p id="connection-feedback" class="form-feedback" role="status">Configure os dados para começar.</p></form></article>
        <article class="panel"><div class="panel-heading"><h2>Diagnóstico de conexão</h2><span id="ping-status" class="pill">Não testado</span></div><div class="connection-path"><span>Navegador</span><b>↔</b><span>Broker</span><b>↔</b><span>ESP32</span></div><p class="description">Verifique se a ESP32 está respondendo e meça o tempo de ida e volta da conexão.</p><button id="ping" class="button primary full" disabled>${icon('wave')} Enviar ping ao dispositivo</button><p id="ping-result" class="form-feedback" role="status">Nenhum teste realizado.</p><hr><details><summary>Ambiente de simulação</summary><p class="description">Use um simulador local para explorar a interface sem conectar um veículo.</p><button id="use-simulator" class="button secondary full">Usar perfil do simulador local</button><p class="footnote">O simulador precisa estar em execução no computador.</p></details></article></div>
        <article class="panel topics-panel"><div class="panel-heading"><h2>Tópicos desta conexão</h2><span class="label">PROTOCOLO V1</span></div><div id="topics"></div></article>

      </section>
      <section id="page-events" class="page" hidden><div class="page-heading"><div><div class="eyebrow">REGISTRO DA SESSÃO</div><h1>Registro de eventos.</h1><p>Conexões, testes, comandos e mensagens inválidas. Até 200 eventos locais.</p></div><button class="button secondary" id="export-events">Exportar JSON</button></div><article class="panel"><div class="panel-heading"><h2>Atividade recente</h2><span id="event-count" class="label">0 EVENTOS</span></div><ol id="event-list" class="event-list"><li class="empty-state">Os eventos aparecerão aqui.</li></ol></article></section>
      <div class="toast" id="toast" role="status" hidden></div>
    </main>
    <footer><span><span class="small-dot"></span> Sistemas embarcados · Rover Lab</span><span id="footer-prefix">Nenhuma sessão ativa</span></footer>
  </div>`;

const $ = selector => document.querySelector(selector);
const $$ = selector => [...document.querySelectorAll(selector)];
const now = () => performance.now();
const state = { connected: false, device: null, lastStatus: null, lastTelemetry: null, telemetry: null, clockOffsetMs: null, operatorEnabled: false, pending: null };
let seq = 0, activePage = 'control', dragging = false, axes = { throttle: 0, steering: 0 }, commandActive = false;
let sessionId = crypto.randomUUID(), pingRequest = null, connectionLabel = 'Desconectado', previousFresh = false, toastTimer;
state.sessionId = sessionId;
const events = [], samples = [];
const defaultConfig = { url: location.protocol === 'https:' ? '' : `ws://${location.hostname || 'localhost'}:9001/mqtt`, prefix: 'roverlab/esp32-01', username: '' };
let saved = {};
try { saved = JSON.parse(localStorage.getItem('roverlab-config') || '{}'); } catch { /* Storage may be unavailable. */ }
$('#broker-url').value = typeof saved.url === 'string' ? saved.url : defaultConfig.url;
$('#topic-prefix').value = typeof saved.prefix === 'string' ? saved.prefix : defaultConfig.prefix;
$('#mqtt-user').value = typeof saved.username === 'string' ? saved.username : '';

function notify(message) { $('#toast').textContent = message; $('#toast').hidden = false; clearTimeout(toastTimer); toastTimer = setTimeout(() => $('#toast').hidden = true, 5000); }
function log(message, level = 'info', data) {
  const item = { time: new Date().toISOString(), level, message, ...(data ? { data } : {}) };
  events.unshift(item); events.splice(200);
  $('#event-count').textContent = `${events.length} EVENTOS`;
  $('#event-list').replaceChildren(...events.map(event => {
    const li = document.createElement('li'); li.className = `event ${event.level}`;
    const time = document.createElement('time'); time.textContent = new Date(event.time).toLocaleTimeString('pt-BR');
    const text = document.createElement('span'); text.textContent = event.message;
    li.append(time, text); return li;
  }));
}
function selectPage(page) {
  if (!nav.some(([id]) => id === page)) return;
  release(); activePage = page;
  $$('.page').forEach(el => el.hidden = el.id !== `page-${page}`);
  $$('[data-page]').forEach(button => { button.classList.toggle('active', button.dataset.page === page); if(button.dataset.page===page)button.setAttribute('aria-current','page');else button.removeAttribute('aria-current'); });
  $('#page-title').textContent = nav.find(([id]) => id === page)[2];
  history.replaceState(null, '', `#${page}`);
}
$$('[data-page]').forEach(button => button.addEventListener('click', () => selectPage(button.dataset.page)));
$$('[data-go]').forEach(button => button.addEventListener('click', () => selectPage(button.dataset.go)));
$('.brand').addEventListener('click', e => { e.preventDefault(); selectPage('control'); });

const transport = new MqttSession(onTransport);
function publish(type, suffix = 'command', extra = {}) {
  // A ESP informa seu relógio em /status. Ajustar o timestamp mantém o TTL curto
  // mesmo quando o NTP da placa difere alguns segundos do navegador.
  const sentAt = Date.now() + (state.clockOffsetMs ?? 0);
  const payload = envelope(type, sessionId, ++seq, extra, Math.round(sentAt));
  transport.publish(suffix, payload);
  return payload;
}
function clearInput() { dragging = false; commandActive = false; axes = { throttle: 0, steering: 0 }; $('#joystick-handle').style.transform = ''; renderAxes(); }
function release() {
  const wasActive = commandActive;
  clearInput();
  if (wasActive && state.connected) {
    try { publish('manual_control', 'control', axes); } catch { /* Local timeout is still required on the receiver. */ }
  }
}
function lockControls(reason) {
  release(); state.operatorEnabled = false; state.pending = null;
  $('#enable-control').checked = false;
  if (reason) $('#command-result').textContent = reason;
}
function resetDevice() {
  state.device = null; state.lastStatus = null; state.lastTelemetry = null; state.telemetry = null; state.clockOffsetMs = null;
  pingRequest = null; previousFresh = false; samples.length = 0;
  $('#rtt').textContent = '—'; $('#ping-status').textContent = 'Não testado'; $('#ping-result').textContent = 'Nenhum teste realizado nesta conexão.';
  $('#telemetry-json').textContent = 'Aguardando dados. Campos ausentes permanecem vazios.';
}
function onTransport(event) {
  if (event.type === 'message') {
    const { suffix, payload: value, retained } = event;
    // Retained snapshots cannot establish liveness, confirm a command or answer a new ping.
    if (retained) return;
    if (suffix === 'status') {
      if (!isStatus(value)) { log('Status inválido: confira o contrato do protocolo.', 'warning'); return; }
      state.device = value; state.lastStatus = now();
      state.clockOffsetMs = Number.isSafeInteger(value.clock_unix_ms) && value.clock_unix_ms >= 1704067200000
        ? value.clock_unix_ms - Date.now() : null;
      if (!canDrive(state, now())) release();
      if (commandConfirmed(value, state.pending)) {
        const result = isBridge(value) ? `Pedido de ${value.arm_requested ? 'armar' : 'desarmar'} recebido pela ESP32. O estado da PX4 é mostrado separadamente.` : `${value.armed ? 'Armado' : 'Desarmado'} confirmado pelo dispositivo.`;
        log(result, 'success');
        $('#command-result').textContent = result;
        state.pending = null;
      }
    } else if (suffix === 'telemetry') {
      state.telemetry = value; state.lastTelemetry = now(); samples.push(value); if(samples.length>60)samples.shift();
      $('#telemetry-json').textContent = JSON.stringify(value, null, 2);
    } else if (suffix === 'diagnostics/pong') {
      if (pingRequest && value.id === pingRequest.id) {
        const rtt = Math.round(now() - pingRequest.started);
        $('#rtt').textContent = rtt; $('#ping-status').textContent = 'Resposta recebida';
        $('#ping-result').textContent = `Pong recebido em ${rtt} ms. Origem: ${value.simulated === true ? 'simulador' : 'dispositivo'}.`;
        log(`Teste MQTT concluído: pong correspondente em ${rtt} ms.`, 'success'); pingRequest = null;
      }
    } else if (suffix === 'ack') {
      if (state.pending && value.id === state.pending.id) {
        if (value.result === 'accepted') {
          state.pending.accepted = true;
          $('#command-result').textContent = 'Solicitação aceita. Aguardando confirmação do estado.';
        } else if (value.result === 'rejected') {
          $('#command-result').textContent = `Rejeitado: ${String(value.reason || 'sem motivo informado').slice(0, 200)}`;
          log($('#command-result').textContent, 'warning'); state.pending = null;
        }
      }
    }
    render(); return;
  }
  if (event.type === 'connected') {
    state.connected = true; connectionLabel = 'Conectado';
    $('#connection-feedback').textContent = 'Broker conectado e tópicos assinados. Envie um ping para testar o dispositivo.';
    log('Broker conectado. Assinatura dos tópicos confirmada.', 'success');
  } else if (['connecting', 'reconnecting', 'disconnected'].includes(event.type)) {
    lockControls('Conexão alterada. Habilite o controle novamente após reconectar.');
    state.connected = false; resetDevice();
    connectionLabel = { connecting: 'Conectando…', reconnecting: 'Reconectando…', disconnected: 'Desconectado' }[event.type];
    $('#connection-feedback').textContent = connectionLabel;
    if(event.type!=='reconnecting')log(`Broker: ${connectionLabel.toLowerCase()}`, event.type==='disconnected'?'warning':'info');
  } else if (event.type === 'error' || event.type === 'invalid') {
    const message = event.message.slice(0, 250);
    log(message, 'warning'); if(event.type==='error')$('#connection-feedback').textContent = message;
  }
  render();
}
function topics() {
  const prefix = $('#topic-prefix').value.trim();
  $('#topics').replaceChildren(...[...TOPIC_SUFFIXES, 'diagnostics/ping', 'command', 'control'].map(suffix=>{
    const row=document.createElement('div');const direction=document.createElement('span');direction.textContent=TOPIC_SUFFIXES.includes(suffix)?'RECEBE':'ENVIA';direction.className='label';const code=document.createElement('code');code.textContent=`${prefix}/${suffix}`;row.append(direction,code);return row;
  }));
}
$('#topic-prefix').addEventListener('input',topics);
$('#connection-form').addEventListener('submit', event => {
  event.preventDefault();
  const config = { url: $('#broker-url').value.trim(), prefix: $('#topic-prefix').value.trim(), username: $('#mqtt-user').value, password: $('#mqtt-password').value };
  try {
    release(); lockControls(); resetDevice(); sessionId = crypto.randomUUID(); state.sessionId = sessionId; seq = 0;
    transport.connect(config, location.protocol === 'https:');
    try { localStorage.setItem('roverlab-config', JSON.stringify({ url: config.url, prefix: config.prefix, username: config.username })); } catch { /* Optional preference persistence. */ }
    topics();
  } catch(error) { $('#connection-feedback').textContent = error.message; log(error.message, 'warning'); }
});
$('#disconnect').addEventListener('click',()=>{release();transport.disconnect();});
$('#use-simulator').addEventListener('click',()=>{
  release();transport.disconnect();
  $('#broker-url').value = 'ws://localhost:9001/mqtt'; $('#topic-prefix').value='roverlab/simulador';
  $('#mqtt-user').value='';$('#mqtt-password').value='';topics();
  $('#connection-feedback').textContent='Perfil simulado selecionado. Inicie o simulador e clique em Conectar.';
});
$('#ping').addEventListener('click',()=>{
  try { const payload = publish('ping','diagnostics/ping'); pingRequest = { id:payload.id, started:now() }; $('#ping-status').textContent='Aguardando pong';$('#ping-result').textContent='Ping enviado. Aguardando até 3 segundos…';log('Ping enviado ao tópico de diagnóstico.'); }
  catch(error){notify(error.message);} render();
});
$('#enable-control').addEventListener('change',()=>{release();state.operatorEnabled=$('#enable-control').checked;$('#command-result').textContent=state.operatorEnabled?(controlState(state.device)?'Sessão habilitada. Acompanhe o estado do veículo.':'Sessão habilitada. Clique em Armar para iniciar.'):'Controles bloqueados nesta sessão.';render();});
function arm(target) {
  if (target ? (!isFresh(state,now()) || !supportsArm(state.device) || state.pending || !state.operatorEnabled) : !canRequestDisarm(state)) return;
  release();
  try { const payload=publish(target?'arm':'disarm');state.pending={id:payload.id,target,mode:state.device?.control_mode ?? null,accepted:false,started:now()};$('#command-result').textContent=!target&&!isFresh(state,now())?'Desarme solicitado sem heartbeat recente. Aguarde confirmação; o estado real é desconhecido.':'Solicitação enviada. Aguardando resposta do dispositivo…';log(`Solicitação de ${target?'armar':'desarmar'} enviada.`, 'info'); }
  catch(error){notify(error.message);} render();
}
$('#arm').addEventListener('click',()=>arm(true));$('#disarm').addEventListener('click',()=>arm(false));
$('#stop').addEventListener('click',()=>{
  release();
  try {publish('manual_control','control',{throttle:0,steering:0});log('Comando neutro enviado. Controle bloqueado; parada física não confirmada.', 'warning');}catch(error){log(error.message,'warning');}
  lockControls('Comando neutro solicitado. Habilite o controle para retomar.');render();
});
function renderAxes(){ $('#throttle').textContent=`${Math.round(axes.throttle*100)}%`;$('#steering').textContent=`${Math.round(axes.steering*100)}%`; }
function input(x,y) {
  if(!canDrive(state,now()) || activePage!=='control')return;
  const firstInput = !commandActive;
  axes=normalizeAxes(x,y,Number($('#command-limit').value)/100);commandActive=true;
  if (firstInput) { try { publish('manual_control','control',axes); } catch { lockControls('Falha ao enviar movimento.'); return; } }
  const norm=Math.max(1,Math.hypot(x,y));$('#joystick-handle').style.transform=`translate(${x/norm*68}px,${-y/norm*68}px)`;renderAxes();
}
function drag(event){if(!dragging)return;const r=$('#joystick').getBoundingClientRect();input((event.clientX-r.left-r.width/2)/68,-(event.clientY-r.top-r.height/2)/68);}
$('#joystick').addEventListener('pointerdown',event=>{if(event.button!==0||!canDrive(state,now()))return;dragging=true;$('#joystick').setPointerCapture(event.pointerId);drag(event);});
$('#joystick').addEventListener('pointermove',drag);
['pointerup','pointercancel','lostpointercapture'].forEach(name=>$('#joystick').addEventListener(name,release));
const vectors={left:[-1,0],right:[1,0],forward:[0,1],backward:[0,-1]};
$$('[data-direction]').forEach(button=>{button.addEventListener('pointerdown',event=>{if(event.button!==0)return;button.setPointerCapture(event.pointerId);input(...vectors[button.dataset.direction]);});['pointerup','pointercancel','lostpointercapture','blur'].forEach(name=>button.addEventListener(name,release));button.addEventListener('keydown',e=>{if([' ','Enter'].includes(e.key)){e.preventDefault();input(...vectors[button.dataset.direction]);}});button.addEventListener('keyup',release);});
$('#joystick-handle').addEventListener('keydown',e=>{const keys={ArrowUp:[0,1],ArrowDown:[0,-1],ArrowLeft:[-1,0],ArrowRight:[1,0]};if(keys[e.key]){e.preventDefault();input(...keys[e.key]);}});
$('#joystick-handle').addEventListener('keyup',release);$('#joystick-handle').addEventListener('blur',release);
$('#command-limit').addEventListener('input',()=>{release();$('#limit-label').textContent=$('#command-limit').value+'%';});
window.addEventListener('blur',()=>{lockControls('Controle pausado ao sair da janela. Habilite novamente para retomar.');render();});
document.addEventListener('visibilitychange',()=>{if(document.hidden){lockControls('Controle pausado ao ocultar a página.');render();}});
window.addEventListener('pagehide',()=>{release();transport.disconnect();});
$('#export-events').addEventListener('click',()=>{const blob=new Blob([JSON.stringify(events,null,2)],{type:'application/json'});const url=URL.createObjectURL(blob);const a=document.createElement('a');a.href=url;a.download='roverlab-eventos.json';a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);});
function format(value,key) {return typeof value==='number'&&Number.isFinite(value)?value.toLocaleString('pt-BR',{maximumFractionDigits:['lat','lon'].includes(key)?6:2}):'—';}
function render() {
  const fresh=isFresh(state,now()), device=state.device;
  const bridge=fresh&&isBridge(device), supported=fresh&&supportsArm(device), output=controlState(device);
  $('#broker-pill').textContent=`Broker ${connectionLabel.toLowerCase()}`;$('#broker-pill').classList.toggle('online',state.connected);
  $('#broker-state').textContent=connectionLabel;$('#broker-state').className=state.connected?'good':'';
  $('#device-state').textContent=fresh?'Online':device?'Sem heartbeat recente':'Aguardando';$('#device-state').className=fresh?'good':'';
  $('#device-name').textContent=fresh?(device.simulated?'Rover simulado':'ESP32 conectada'):'ESP32 · aguardando';
  $('#source-label').textContent=fresh?(device.simulated?'SIMULADOR · nenhum hardware real':bridge?'PONTE ESP32 · MQTT':'DISPOSITIVO REAL · MQTT'):'Sem dados recentes de um dispositivo';
  $('#source-label').className=device?.simulated?'simulated':'';
  $('#px4-state').textContent=fresh?(device.px4_connected===true?'Conectado':device.px4_connected===false?'Não conectado':'Não informado'):'Não informado';
  $('#heartbeat-age').textContent=state.lastStatus===null?'—':`${((now()-state.lastStatus)/1000).toFixed(1)} s`;
  $('#armed-pill').textContent=!fresh?'Sem conexão':device.armed===true?(device.simulated?'Simulado · armado':'PX4 armada'):device.armed===false?(device.simulated?'Simulado · desarmado':'PX4 desarmada'):bridge?(output?'Armar solicitado':device.last_command_id?'Desarmar solicitado':'Em espera'):'Desconhecido';$('#armed-pill').classList.toggle('online',fresh&&device.armed===true);
  $('#arm').textContent='Armar';$('#disarm').textContent='Desarmar';
  $('#enable-control').disabled=!supported;
  $('#control-reason').textContent=!fresh?'Aguardando comunicação com o dispositivo.':!supported?'Controle indisponível. Verifique a versão do firmware e a sincronização do relógio.':device.simulated?'Você está operando um veículo simulado.':bridge&&!device.px4_connected?'A ESP32 recebe os comandos. Aguardando conexão e confirmação da PX4.':'Habilite a sessão e arme para liberar o movimento.';
  $('#arm').disabled=!supported||!state.operatorEnabled||output!==false||!!state.pending;
  $('#disarm').disabled=!canRequestDisarm(state);
  $('#joystick-handle').disabled=!canDrive(state,now());$$('[data-direction]').forEach(b=>b.disabled=!canDrive(state,now()));
  const driveReady = canDrive(state,now());
  $('#joystick').classList.toggle('enabled',driveReady);
  $('#joystick-status').textContent=driveReady?'Controle disponível':!fresh?'Conecte o dispositivo':!supported?'Atualize ou configure o firmware':!state.operatorEnabled?'Habilite o controle nesta sessão':state.pending?'Aguardando confirmação':!output?'Arme para liberar o joystick':bridge&&device.operator_session!==sessionId?'Outra sessão está no controle':'Aguardando PX4 conectada e armada';
  $('#joystick-status').classList.toggle('ready',driveReady);
  $('#received-axes').textContent=bridge&&Number.isFinite(device.received_throttle)&&Number.isFinite(device.received_steering)?`Tração ${Math.round(device.received_throttle*100)}% · Direção ${Math.round(device.received_steering*100)}%`:'—';
  $('#received-state').textContent=!bridge?'Aguardando confirmação da ESP32':device.control_valid?'Comando recebido':'Neutro · sem comando ativo';
  $('#stop').disabled=!fresh||output!==true||!device?.capabilities.includes('manual_control');
  $('#command-limit').disabled=!driveReady;
  $('#disconnect').disabled=!transport.client;$('#connect').disabled=!!transport.client;
  ['#broker-url','#topic-prefix','#mqtt-user','#mqtt-password'].forEach(id=>$(id).disabled=!!transport.client);
  $('#ping').disabled=!state.connected||!!pingRequest;
  $('#welcome-notice').hidden=fresh;
  const telemetryFresh=state.connected&&state.lastTelemetry!==null&&now()-state.lastTelemetry<3500;
  $$('[data-value]').forEach(el=>el.textContent=format(telemetryFresh?state.telemetry?.[el.dataset.value]:null,el.dataset.value));
  $$('[data-freshness]').forEach(el=>el.textContent=telemetryFresh?'Dados recebidos via MQTT':state.telemetry?'Telemetria desatualizada':'Aguardando telemetria');
  $('#gps-fix').textContent=telemetryFresh&&typeof state.telemetry.gps_fix==='string'?state.telemetry.gps_fix.slice(0,30):'Aguardando posição';
  $('#telemetry-summary').textContent=state.lastTelemetry===null?'Nenhuma telemetria recebida nesta sessão.':`Última mensagem há ${((now()-state.lastTelemetry)/1000).toFixed(1)} s${telemetryFresh?'':' · dados desatualizados'}.`;
  $('#telemetry-source').textContent=!fresh?'Sem dispositivo ativo':device.simulated?'SIMULADO':'DISPOSITIVO REAL';
  $('#footer-prefix').textContent=state.connected?transport.prefix:'Nenhuma sessão ativa';
}
setInterval(()=>{
  const fresh=isFresh(state,now());
  if(previousFresh&&!fresh){lockControls('Heartbeat perdido. Controle bloqueado.');log('Heartbeat do dispositivo expirou. Controle bloqueado.','warning');}
  previousFresh=fresh;
  if(state.pending&&now()-state.pending.started>4000){log('Comando sem confirmação: resultado desconhecido.','warning');lockControls('Sem confirmação do comando. Confira o estado antes de tentar novamente.');}
  if(pingRequest&&now()-pingRequest.started>3000){pingRequest=null;$('#ping-status').textContent='Sem resposta';$('#ping-result').textContent='Nenhum pong correspondente. Confira o prefixo, o firmware e a conexão da ESP32.';log('Ping expirou sem resposta do dispositivo.','warning');}
  render();
},250);
setInterval(()=>{if(!commandActive)return;if(!canDrive(state,now())){release();return;}try{publish('manual_control','control',axes);}catch{lockControls('Falha no envio. Controle bloqueado.');}},CONTROL_INTERVAL_MS);
topics();render();selectPage(location.hash.slice(1)||'control');
