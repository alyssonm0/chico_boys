import { spawn } from 'node:child_process';
import { startBroker } from './broker.mjs';
import { startSimulator } from './simulator.mjs';
import { networkInterfaces } from 'node:os';
const lan=process.argv.includes('--lan');
const broker=await startBroker({host:lan?'0.0.0.0':'127.0.0.1',username:process.env.MQTT_USER,password:process.env.MQTT_PASSWORD});
const simulator=startSimulator({username:process.env.MQTT_USER,password:process.env.MQTT_PASSWORD});
const vite=spawn(process.execPath,['node_modules/vite/bin/vite.js','--host',lan?'0.0.0.0':'127.0.0.1','--port','5173','--strictPort'],{stdio:'inherit'});
console.log(`MQTT local: ws://localhost:${broker.wsPort}/mqtt · TCP ${broker.tcpPort}`);
if(lan)for(const addresses of Object.values(networkInterfaces()))for(const entry of addresses||[])if(entry.family==='IPv4'&&!entry.internal)console.log(`Rede local: site http://${entry.address}:5173 · ESP32 broker ${entry.address}:1883`);
let closed=false;
async function close(){if(closed)return;closed=true;vite.kill('SIGTERM');await simulator.close();await broker.close();}
vite.on('exit',async code=>{await close();process.exit(code||0);});
for(const signal of ['SIGINT','SIGTERM'])process.on(signal,async()=>{await close();process.exit(0);});
