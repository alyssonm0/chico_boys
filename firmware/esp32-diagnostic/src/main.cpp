#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <sys/time.h>
#include "emqx_ca.h"
#include "vehicle_bridge.h"
#include <WebServer.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <esp_system.h>

// Estado compartilhado com vehicle_integration.cpp (ponte MAVLink).
rover::VehicleBridge vehicle;
// Indicador acompanha o pedido de armar, sem substituir o estado real da PX4.
constexpr uint8_t LED_PIN = 23;
bool ledOn = false;


void setLed(bool on) {
  ledOn = on;
  digitalWrite(LED_PIN, on ? HIGH : LOW);
}
WiFiClient network;
WiFiClientSecure secureNetwork;
PubSubClient mqtt(network);
bool brokerTls = false;
bool timeSyncStarted = false;
bool setupPending = false;
uint32_t mqttDisconnectedSince = 0, lastTimeNotice = 0;
WebServer portal(80);
Preferences preferences;
String ssid, wifiPassword, brokerHost, mqttUser, mqttPassword, topicPrefix;
uint16_t brokerPort = 1883;
bool portalRunning = false;
// 2 Hz por tópico: 4 publicações/s da ESP, com margem para ACK e pong.
constexpr uint32_t STATUS_INTERVAL_MS = 500;
constexpr uint32_t TELEMETRY_INTERVAL_MS = 500;
uint32_t lastMqttAttempt = 0, lastHeartbeat = 0, lastTelemetry = 0, lastWifiAttempt = 0, disconnectedSince = 0;
String serialLine;
String clientId;
char apName[32], apPassword[20];

const char SETUP_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="pt-BR"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Rover Lab · ESP32</title>
<style>body{font:16px system-ui;background:#f2f6f4;color:#193b30;max-width:480px;margin:32px auto;padding:20px}h1{font-size:28px}label{display:block;margin:18px 0}input,select{display:block;width:100%;box-sizing:border-box;padding:12px;border:1px solid #ccdcd4;border-radius:7px;margin-top:7px;font:inherit}button{width:100%;padding:14px;background:#18785f;color:white;border:0;border-radius:7px;font:inherit}small{color:#60776c}p{line-height:1.6}</style>
<h1>Conecte sua ESP32.</h1><p>Use Wi-Fi de 2,4 GHz. Para o site na Vercel, escolha EMQX com TLS.</p>
<form action="/save" method="post">
<label>Nome do Wi-Fi<input name="ssid" maxlength="32" autocomplete="off"><small>Deixe vazio para manter o Wi-Fi já salvo.</small></label>
<label>Senha do Wi-Fi<input name="wifi_password" type="password" maxlength="64" autocomplete="off"><small>Preencha ao trocar o Wi-Fi.</small></label>
<label>Tipo de broker<select name="transport" id="transport"><option value="tls">EMQX Serverless · TLS seguro</option><option value="local">Broker local · sem TLS</option></select></label>
<label>IP ou domínio do broker<input name="host" required placeholder="seu-endereco.emqxsl.com" maxlength="200" autocapitalize="none" spellcheck="false"><small>Somente o domínio: sem wss://, porta ou /mqtt.</small></label>
<label>Porta MQTT da ESP32<input name="port" id="port" type="number" value="8883" min="1" max="65535" required><small>EMQX: 8883. Broker local: 1883.</small></label>
<label>Prefixo dos tópicos<input name="prefix" value="roverlab/esp32-01" required maxlength="100" autocapitalize="none" spellcheck="false"></label>
<label>Usuário MQTT<input name="user" id="user" required maxlength="100" autocomplete="off" autocapitalize="none"></label>
<label>Senha MQTT<input name="password" id="password" type="password" required maxlength="200" autocomplete="off"><small>Credenciais MQTT criadas no EMQX; não é o login da sua conta.</small></label>
<button>Salvar e conectar</button></form>
<p><small>As credenciais ficam na memória da placa. A conexão TLS valida o certificado do servidor.</small></p>
<script>document.getElementById('transport').addEventListener('change',e=>{const tls=e.target.value==='tls';document.getElementById('port').value=tls?'8883':'1883';document.getElementById('user').required=tls;document.getElementById('password').required=tls;});</script>
</html>
)HTML";

void startPortal();
void beginWifi();

bool clockReady() { return time(nullptr) >= 1704067200; }

void configureMqtt() {
  mqtt.disconnect(); network.stop(); secureNetwork.stop();
  vehicle.reset(); setLed(false);
  if (brokerTls) {
    secureNetwork.setCACert(EMQX_ROOT_CA);
    secureNetwork.setHandshakeTimeout(8);
    secureNetwork.setTimeout(8);
    mqtt.setClient(secureNetwork);
  } else mqtt.setClient(network);
  mqtt.setServer(brokerHost.c_str(), brokerPort);
  mqttDisconnectedSince = millis(); lastMqttAttempt = 0;
}


bool validPrefix(const String &value) {
  if (!value.startsWith("roverlab/") || value.length() > 100 || value.endsWith("/") || value.indexOf("//") >= 0) return false;
  for (size_t i = 0; i < value.length(); i++) {
    char c = value[i];
    if (!isalnum(static_cast<unsigned char>(c)) && c != '/' && c != '-' && c != '_') return false;
  }
  return true;
}

void saveConfig() {
  preferences.begin("roverlab", false);
  preferences.putString("ssid", ssid); preferences.putString("wifi_pass", wifiPassword);
  preferences.putString("host", brokerHost); preferences.putUShort("port", brokerPort); preferences.putBool("tls", brokerTls);
  preferences.putString("prefix", topicPrefix); preferences.putString("user", mqttUser); preferences.putString("pass", mqttPassword);
  preferences.end();
}

void publish(const char *suffix, JsonDocument &doc) {
  String payload;
  serializeJson(doc, payload);
  mqtt.publish((topicPrefix + "/" + suffix).c_str(), payload.c_str(), false);
}

bool px4Fresh() {
  const auto& px4 = vehicle.telemetry.px4;
  return rover::recent(millis(), px4.updatedMs, px4.valid);
}

void heartbeat() {
  JsonDocument doc;
  doc["v"] = 1; doc["online"] = true; doc["simulated"] = false;
  doc["armed"] = nullptr;
  if (px4Fresh()) doc["armed"] = vehicle.telemetry.px4.armed;
  doc["px4_required"] = vehicle.telemetry.px4.valid;
  doc["px4_connected"] = px4Fresh(); doc["firmware"] = "roverlab-bridge-0.4";
  doc["mqtt_tls"] = brokerTls; doc["control_mode"] = "bridge";
  doc["arm_requested"] = vehicle.commands.armRequested;
  doc["operator_session"] = vehicle.commands.sessionId;
  doc["last_command_id"] = vehicle.lastCommandId;
  doc["last_control_id"] = vehicle.commands.lastControlId;
  doc["control_valid"] = vehicle.commands.controlValid;
  doc["received_throttle"] = vehicle.commands.throttle;
  doc["received_steering"] = vehicle.commands.steering;
  JsonArray capabilities = doc["capabilities"].to<JsonArray>();
  capabilities.add("diagnostics");
  if (clockReady() && !setupPending) { capabilities.add("arm"); capabilities.add("manual_control"); }
  if (clockReady()) { timeval tv; gettimeofday(&tv, nullptr); doc["clock_unix_ms"] = static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000; }
  publish("status", doc);
}

// PONTO 3: a integração preenche vehicle.telemetry; esta função envia ao site.
// Nunca enviar valores antigos como novos. Cada grupo expira independentemente.
void publishTelemetry() {
  JsonDocument doc;
  doc["v"] = 1; doc["simulated"] = false;
  doc["wifi_rssi"] = WiFi.RSSI(); doc["uptime_s"] = millis() / 1000;
  doc["free_heap"] = ESP.getFreeHeap();
  const auto& t = vehicle.telemetry;
  auto number = [&](const char* key, double value) { if (std::isfinite(value)) doc[key] = value; };
  if (rover::recent(millis(), t.imu.updatedMs, t.imu.valid)) {
    number("roll", t.imu.roll); number("pitch", t.imu.pitch); number("yaw", t.imu.yaw);
    number("ax", t.imu.ax); number("ay", t.imu.ay); number("az", t.imu.az);
    number("gx", t.imu.gx); number("gy", t.imu.gy); number("gz", t.imu.gz);
  }
  if (rover::recent(millis(), t.gps.updatedMs, t.gps.valid)) {
    number("lat", t.gps.lat); number("lon", t.gps.lon);
    if (t.gps.satellites >= 0) doc["satellites"] = t.gps.satellites;
    if (!t.gps.fix.empty()) doc["gps_fix"] = t.gps.fix;
  }
  if (rover::recent(millis(), t.battery.updatedMs, t.battery.valid)) {
    number("battery_pct", t.battery.percent); number("battery_v", t.battery.voltage); number("current_a", t.battery.current);
  }
  if (rover::recent(millis(), t.motion.updatedMs, t.motion.valid)) number("speed", t.motion.speed);
  publish("telemetry", doc);
}

void onMessage(char *topic, byte *payload, unsigned int length) {
  if (length > 1024) return;
  JsonDocument incoming;
  if (deserializeJson(incoming, payload, length)) return;
  if (incoming["v"].as<int>() != 1 || !incoming["id"].is<const char *>()) return;
  String id = incoming["id"].as<String>();
  if (id.isEmpty() || id.length() > 128) return;
  String suffix = String(topic).substring(topicPrefix.length() + 1);
  JsonDocument answer;
  answer["v"] = 1; answer["id"] = id; answer["simulated"] = false;
  if (suffix == "diagnostics/ping" && incoming["type"] == "ping") {
    answer["uptime_ms"] = millis(); publish("diagnostics/pong", answer);
    Serial.println("MQTT_PING_OK"); return;
  }
  if (suffix != "command" && suffix != "control") return;
  auto reject = [&](const char* reason) { answer["result"] = "rejected"; answer["reason"] = reason; publish("ack", answer); };
  if (setupPending) { reject("Finalize a configuracao antes de controlar."); return; }
  // Validação antes de atualizar QUALQUER variável de comando.
  if (!incoming["session_id"].is<const char*>() || !incoming["seq"].is<uint32_t>() || incoming["seq"].as<uint32_t>() == 0) {
    reject("Sessao ou sequencia invalida."); return;
  }
  std::string session = incoming["session_id"].as<std::string>();
  if (session.empty() || session.size() > 64) { reject("Sessao invalida."); return; }
  timeval tv; gettimeofday(&tv, nullptr);
  int64_t nowMs = static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
  int64_t sent = incoming["sent_at"].as<int64_t>();
  int64_t ttl = incoming["ttl_ms"].as<int64_t>();
  const int64_t maxTtl = suffix == "control" ? rover::CONTROL_TIMEOUT_MS : 2000;
  if (!clockReady() || !incoming["sent_at"].is<int64_t>() || !incoming["ttl_ms"].is<int64_t>() ||
      ttl <= 0 || ttl > maxTtl || sent <= 0 || sent > nowMs + 1000 || nowMs - sent >= ttl) {
    Serial.printf("COMMAND_TIME_REJECT now_ms=%lld sent_ms=%lld ttl_ms=%lld clock_ready=%d sent_type=%d ttl_type=%d\n",
      static_cast<long long>(nowMs), static_cast<long long>(sent), static_cast<long long>(ttl),
      clockReady(), incoming["sent_at"].is<int64_t>(), incoming["ttl_ms"].is<int64_t>());
    reject("Comando expirado ou horario invalido. Confira o relogio do navegador."); return;
  }
  uint32_t seq = incoming["seq"].as<uint32_t>();
  const char* error = nullptr;
  if (suffix == "command") {
    if (incoming["type"] != "arm" && incoming["type"] != "disarm") { reject("Comando desconhecido."); return; }
    // A variável armRequested muda aqui. O hook MAVLink consome o pedido no loop.
    error = vehicle.requestArm(incoming["type"] == "arm", session, seq, id.c_str());
    if (error) { reject(error); return; }
    setLed(vehicle.commands.armRequested);
    answer["result"] = "accepted"; answer["stage"] = "esp_received";
    publish("ack", answer); heartbeat();
    Serial.printf("COMMAND_RECEIVED type=%s id=%s\n", incoming["type"].as<const char*>(), id.c_str());
  } else {
    if (incoming["type"] != "manual_control" || !incoming["throttle"].is<float>() || !incoming["steering"].is<float>()) {
      reject("Joystick invalido."); return;
    }
    if (vehicle.telemetry.px4.valid && (!px4Fresh() || !vehicle.telemetry.px4.armed)) {
      vehicle.stopControl(); reject("PX4 sem confirmacao de conectado e armado."); return;
    }
    // Desconta o tempo de trânsito: pacote atrasado não ganha mais 400 ms.
    uint32_t lifetime = static_cast<uint32_t>(ttl - (nowMs > sent ? nowMs - sent : 0));
    error = vehicle.receiveControl(incoming["throttle"].as<float>(), incoming["steering"].as<float>(), session, seq, id.c_str(), millis(), lifetime);
    if (error) reject(error);
    // Sem ACK para cada joystick: /status devolve last_control_id e os eixos recebidos.
  }
}

void beginWifi() {
  if (ssid.isEmpty()) return;
  WiFi.begin(ssid.c_str(), wifiPassword.c_str());
  lastWifiAttempt = millis();
  Serial.println("WIFI_CONNECTING");
}

void startPortal() {
  if (portalRunning) {
    Serial.printf("SETUP_SSID=%s\nSETUP_PASSWORD=%s\nSETUP_URL=http://192.168.4.1\n", apName, apPassword);
    return;
  }
  setupPending = true; vehicle.reset(); setLed(false);
  snprintf(apName, sizeof(apName), "RoverLab-%04X", static_cast<unsigned int>(ESP.getEfuseMac() & 0xffff));
  snprintf(apPassword, sizeof(apPassword), "RL%08lX", static_cast<unsigned long>(esp_random()));
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName, apPassword);
  portal.on("/", HTTP_GET, []() { portal.sendHeader("Cache-Control", "no-store"); portal.send(200, "text/html; charset=utf-8", SETUP_PAGE); });
  portal.on("/save", HTTP_POST, []() {
    String newSsid = portal.arg("ssid"), host = portal.arg("host"), prefix = portal.arg("prefix");
    long port = portal.arg("port").toInt();
    bool tls = portal.arg("transport") == "tls";
    bool knownTransport = tls || portal.arg("transport") == "local";
    String user = portal.arg("user"), password = portal.arg("password");
    host.trim(); prefix.trim();
    bool validHost = !host.isEmpty() && host.length() <= 200;
    for (size_t i = 0; i < host.length(); i++) {
      char c = host[i];
      if (!isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-') validHost = false;
    }
    if ((newSsid.isEmpty() && ssid.isEmpty()) || newSsid.length() > 32 || portal.arg("wifi_password").length() > 64 ||
        !knownTransport || !validHost || port < 1 || port > 65535 || !validPrefix(prefix) || user.length() > 100 || password.length() > 200 ||
        (tls && (!host.endsWith(".emqxsl.com") || port != 8883 || user.isEmpty() || password.isEmpty())) ||
        (!tls && host.endsWith(".emqxsl.com"))) {
      portal.send(400, "text/plain; charset=utf-8", "Configuracao invalida. EMQX exige dominio terminado em .emqxsl.com, TLS, porta 8883 e usuario/senha MQTT. Deixe Wi-Fi vazio somente se ja houver uma rede salva."); return;
    }
    if (!newSsid.isEmpty()) { ssid = newSsid; wifiPassword = portal.arg("wifi_password"); }
    brokerHost = host; brokerPort = static_cast<uint16_t>(port); brokerTls = tls;
    topicPrefix = prefix; mqttUser = user; mqttPassword = password;
    saveConfig();
    portal.sendHeader("Cache-Control", "no-store");
    portal.send(200, "text/html; charset=utf-8", "<meta name='viewport' content='width=device-width'><h2>Configuracao salva.</h2><p>Volte a sua rede Wi-Fi e abra o site Rover Lab. A ESP32 esta tentando conectar. Se falhar, a rede de configuracao continua disponivel.</p>");
    setupPending = false; configureMqtt(); beginWifi();
  });
  portal.begin(); portalRunning = true;
  Serial.printf("SETUP_SSID=%s\nSETUP_PASSWORD=%s\nSETUP_URL=http://192.168.4.1\n", apName, apPassword);
}

void setup() {
  pinMode(LED_PIN, OUTPUT); setLed(false);
  Serial.begin(115200); delay(200);
  Serial.println("\nROVERLAB_BRIDGE_READY firmware=0.4");
  preferences.begin("roverlab", true);
  ssid = preferences.getString("ssid", ""); wifiPassword = preferences.getString("wifi_pass", "");
  brokerHost = preferences.getString("host", ""); brokerPort = preferences.getUShort("port", 1883); brokerTls = preferences.getBool("tls", false);
  topicPrefix = preferences.getString("prefix", "roverlab/esp32-01");
  mqttUser = preferences.getString("user", ""); mqttPassword = preferences.getString("pass", ""); preferences.end();
  clientId = "roverlab-esp32-" + String(static_cast<uint32_t>(ESP.getEfuseMac()), HEX);
  WiFi.setHostname("roverlab-esp32"); WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true);
  mqtt.setBufferSize(2048); mqtt.setKeepAlive(10); mqtt.setSocketTimeout(2); mqtt.setCallback(onMessage);
  configureMqtt(); setupVehicleIntegration();
  if (ssid.isEmpty() || brokerHost.isEmpty()) startPortal(); else beginWifi();
  Serial.println("Digite SETUP seguido de Enter para abrir a configuracao Wi-Fi.");
}

void loop() {
  // Watchdog e integração rodam ANTES de tentativas de rede potencialmente lentas.
  vehicle.tick(millis(), WiFi.status() == WL_CONNECTED && mqtt.connected() && !setupPending);
  if (vehicle.telemetry.px4.valid && (!px4Fresh() || !vehicle.telemetry.px4.armed)) vehicle.stopControl();
  setLed(vehicle.commands.armRequested);
  loopVehicleIntegration();
  if (portalRunning) portal.handleClient();
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') { serialLine.trim(); if (serialLine == "SETUP") startPortal(); else if (serialLine == "TIME") { timeval tv; gettimeofday(&tv, nullptr); Serial.printf("CLOCK unix_ms=%lld ready=%d\n", static_cast<long long>(static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000), clockReady()); } serialLine = ""; }
    else if (serialLine.length() < 32) serialLine += c;
  }
  const uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED || !mqtt.connected()) {
    if (ledOn) Serial.println("CONTROL_RESET connection_lost");
    vehicle.reset(); setLed(false);
  }
  if (WiFi.status() != WL_CONNECTED) {
    if (!disconnectedSince) disconnectedSince = now;
    if (!ssid.isEmpty() && now - lastWifiAttempt > 15000) beginWifi();
    if (now - disconnectedSince > 45000 && !portalRunning) startPortal();
    delay(2); return;
  }
  if (!timeSyncStarted) {
    configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
    timeSyncStarted = true;
  }
  if (brokerTls && !clockReady()) {
    if (now - lastTimeNotice >= 10000) { lastTimeNotice = now; Serial.println("TLS_WAITING_FOR_CLOCK"); }
    delay(2); return;
  }
  if (!mqtt.connected()) {
    if (!mqttDisconnectedSince) mqttDisconnectedSince = now;
    if (now - mqttDisconnectedSince > 45000 && !portalRunning) startPortal();
  } else mqttDisconnectedSince = 0;
  if (disconnectedSince) { Serial.print("WIFI_CONNECTED ip="); Serial.println(WiFi.localIP()); disconnectedSince = 0; }
  if (!mqtt.connected() && !brokerHost.isEmpty() && now - lastMqttAttempt > (brokerTls ? 10000u : 3000u)) {
    lastMqttAttempt = now;
    const char *will = "{\"v\":1,\"online\":false,\"simulated\":false,\"armed\":null,\"capabilities\":[\"diagnostics\"]}";
    if (mqtt.connect(clientId.c_str(), mqttUser.isEmpty() ? nullptr : mqttUser.c_str(), mqttPassword.isEmpty() ? nullptr : mqttPassword.c_str(), (topicPrefix + "/status").c_str(), 0, false, will)) {
      mqtt.subscribe((topicPrefix + "/diagnostics/ping").c_str()); mqtt.subscribe((topicPrefix + "/command").c_str());
      mqtt.subscribe((topicPrefix + "/control").c_str());
      Serial.printf("MQTT_CONNECTED tls=%s\n", brokerTls ? "verified" : "local"); heartbeat();
      if (portalRunning && !setupPending) { portal.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA); portalRunning = false; }
    } else {
      Serial.printf("MQTT_CONNECT_FAILED state=%d\n", mqtt.state());
      if (brokerTls && mqtt.state() == -2) {
        char error[160]; secureNetwork.lastError(error, sizeof(error));
        Serial.printf("TLS_ERROR %s\n", error);
      }
    }
  }
  mqtt.loop();
  if (mqtt.connected() && now - lastHeartbeat >= STATUS_INTERVAL_MS) {
    lastHeartbeat = now; heartbeat();
  }
  if (mqtt.connected() && now - lastTelemetry >= TELEMETRY_INTERVAL_MS) {
    lastTelemetry = now; publishTelemetry();
  }
  delay(2);
}
