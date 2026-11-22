import mqtt from 'mqtt';
import { pathToFileURL } from 'node:url';

export function startSimulator({url='mqtt://127.0.0.1:1883',prefix='roverlab/simulador',username,password}={}) {
  const client=mqtt.connect(url,{clientId:`rover-simulator-${process.pid}-${Date.now()}`,protocolVersion:4,clean:true,queueQoSZero:false,reconnectPeriod:1000,username,password});
  let armed=false,throttle=0,steering=0,lastControl=0,heading=0;
  const seen=new Map();
  const publish=(suffix,value)=>{if(client.connected)client.publish(`${prefix}/${suffix}`,JSON.stringify({v:1,...value}),{qos:0,retain:false});};
  const status=()=>publish('status',{online:true,simulated:true,armed,px4_connected:false,capabilities:['diagnostics','arm','manual_control']});
  client.on('connect',()=>{armed=false;throttle=0;steering=0;seen.clear();client.subscribe([`${prefix}/command`,`${prefix}/control`,`${prefix}/diagnostics/ping`]);status();});
  client.on('error',()=>{});
  client.on('offline',()=>{armed=false;throttle=0;steering=0;});
  client.on('message',(topic,raw,packet)=>{
    let value;try{value=JSON.parse(raw);}catch{return;}
    if(!value||value.v!==1||packet.retain||typeof value.id!=='string')return;
    if(topic===`${prefix}/diagnostics/ping`&&value.type==='ping'){publish('diagnostics/pong',{id:value.id,simulated:true,uptime_ms:Math.round(process.uptime()*1000)});return;}
    if(!Number.isFinite(value.sent_at)||!Number.isFinite(value.ttl_ms)||value.ttl_ms<=0||Date.now()-value.sent_at>Math.min(value.ttl_ms,2000)||value.sent_at>Date.now()+1000)return;
    if(typeof value.session_id!=='string'||!Number.isInteger(value.seq))return;
    const previous=seen.get(value.session_id)||-1;if(value.seq<=previous)return;
    if(seen.size>50)seen.clear();seen.set(value.session_id,value.seq);
    if(topic===`${prefix}/command`){
      if(value.type==='arm')armed=true;else if(value.type==='disarm'){armed=false;throttle=0;steering=0;}else return;
      publish('ack',{id:value.id,result:'accepted',simulated:true});status();
    }else if(topic===`${prefix}/control`&&value.type==='manual_control'&&armed){
      if(!Number.isFinite(value.throttle)||!Number.isFinite(value.steering))return;
      throttle=Math.max(-1,Math.min(1,value.throttle));steering=Math.max(-1,Math.min(1,value.steering));lastControl=Date.now();
    }
  });
  const heartbeat=setInterval(status,1000);
  const telemetry=setInterval(()=>{
    if(Date.now()-lastControl>400){throttle=0;steering=0;}
    heading=(heading+steering*3+360)%360;
    publish('telemetry',{simulated:true,speed:Math.abs(throttle)*1.5,battery_pct:84,battery_v:12.3,current_a:.4+Math.abs(throttle)*2,roll:0,pitch:0,yaw:heading,ax:0,ay:0,az:-9.81,gx:0,gy:0,gz:steering*.5,satellites:12,gps_fix:'3D · simulado',wifi_rssi:-50,uptime_s:Math.round(process.uptime())});
  },200);
  return {client,async close(){clearInterval(heartbeat);clearInterval(telemetry);publish('status',{online:false,simulated:true,armed:false,capabilities:[]});await client.endAsync();}};
}
if(import.meta.url===pathToFileURL(process.argv[1]||'').href){
  const sim=startSimulator({url:process.env.MQTT_URL||'mqtt://127.0.0.1:1883',username:process.env.MQTT_USER,password:process.env.MQTT_PASSWORD});
  console.log('Simulador MQTT: roverlab/simulador. Não representa uma ESP32 física.');
  for(const signal of ['SIGINT','SIGTERM'])process.on(signal,async()=>{await sim.close();process.exit(0);});
}
