import aedes from 'aedes';
import net from 'node:net';
import http from 'node:http';
import { WebSocketServer, createWebSocketStream } from 'ws';
import { networkInterfaces } from 'node:os';
import { pathToFileURL } from 'node:url';

export async function startBroker({ host = '127.0.0.1', tcpPort = 1883, wsPort = 9001, username, password } = {}) {
  if (!!username !== !!password) throw new Error('Configure MQTT_USER e MQTT_PASSWORD juntos.');
  const broker = aedes();
  broker.authenticate = (_client, user, pass, callback) => callback(null, !username || (user === username && pass?.toString() === password));
  broker.authorizePublish = (_client, packet, callback) => {
    if (!packet.topic.startsWith('roverlab/')) return callback(new Error('Use o namespace roverlab/.'));
    if (packet.retain && /\/(command|control|diagnostics\/ping)$/.test(packet.topic)) return callback(new Error('Comandos retidos não são permitidos.'));
    callback(null);
  };
  broker.authorizeSubscribe = (_client, subscription, callback) => callback(null, subscription.topic.startsWith('roverlab/') ? subscription : null);
  const tcp = net.createServer({ noDelay: true }, broker.handle);
  const server = http.createServer((req, res) => {
    if (req.url !== '/health') { res.writeHead(404); res.end(); return; }
    res.writeHead(200, { 'Content-Type': 'application/json' }); res.end(JSON.stringify({ ok: true, service: 'roverlab-dev-broker' }));
  });
  const wss = new WebSocketServer({ server, path: '/mqtt', maxPayload: 32768 });
  wss.on('connection', ws => { const stream = createWebSocketStream(ws); stream.on('error',()=>{});broker.handle(stream); });
  const listen = (server, port) => new Promise((resolve,reject) => {server.once('error',reject);server.listen(port,host,()=>{server.off('error',reject);resolve();});});
  try { await listen(tcp,tcpPort);await listen(server,wsPort); }
  catch(error) {tcp.close();server.close();wss.close();broker.close();throw error;}
  return { broker, tcpPort: tcp.address().port, wsPort: server.address().port,
    async close(){for(const client of wss.clients)client.terminate();await new Promise(resolve=>broker.close(resolve));await Promise.all([new Promise(resolve=>tcp.close(resolve)),new Promise(resolve=>server.close(resolve))]);wss.close();}
  };
}
if (import.meta.url === pathToFileURL(process.argv[1] || '').href) {
  const lan = process.argv.includes('--lan');
  const server = await startBroker({host:lan?'0.0.0.0':'127.0.0.1',username:process.env.MQTT_USER,password:process.env.MQTT_PASSWORD});
  console.log(`Broker local: ws://localhost:${server.wsPort}/mqtt | MQTT TCP: ${server.tcpPort}`);
  if(lan){
    for(const entries of Object.values(networkInterfaces()))for(const entry of entries||[])if(entry.family==='IPv4'&&!entry.internal)console.log(`ESP32 na mesma rede: ${entry.address}:${server.tcpPort} | site: ws://${entry.address}:${server.wsPort}/mqtt`);
    console.log('Modo LAN: broker de bancada sem TLS. Não exponha estas portas à internet.');
  }
  let closing=false;
  for(const signal of ['SIGINT','SIGTERM'])process.on(signal,async()=>{if(closing)return;closing=true;await server.close();process.exit(0);});
}
