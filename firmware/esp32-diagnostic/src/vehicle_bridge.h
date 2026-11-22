#pragma once
#include <cmath>
#include <cstdint>
#include <string>

// CONTRATO COM A INTEGRAÇÃO MAVLINK — leia também docs/ESP32_INTEGRATION.md.
// Todos os acessos ocorrem no loop principal. Se usar outra tarefa FreeRTOS,
// proteja estas estruturas com mutex ou use uma fila entre as tarefas.
namespace rover {
constexpr uint32_t CONTROL_TIMEOUT_MS = 400;
constexpr uint32_t TELEMETRY_TIMEOUT_MS = 3000;
inline bool recent(uint32_t now, uint32_t updated, bool valid) {
  return valid && uint32_t(now - updated) < TELEMETRY_TIMEOUT_MS;
}
struct ArmRequest { bool arm; std::string id; };
struct ManualControl {
  float throttle;  // -1 = ré, 0 = neutro, +1 = frente (NÃO é m/s).
  float steering;  // -1 = esquerda, 0 = centro, +1 = direita.
  bool valid;      // false: timeout/desarmar/desconexão; enviar neutro à PX4.
};
struct Commands {
  // ENTRADA DO SITE: atualizada SOMENTE após validação da mensagem MQTT.
  bool armRequested = false; // intenção do operador; NÃO confirma PX4 armada.
  bool armRequestPending = false;
  std::string armCommandId;
  float throttle = 0, steering = 0;
  bool controlPending = false, controlValid = false;
  uint32_t lastControlReceivedMs = 0, controlLifetimeMs = CONTROL_TIMEOUT_MS;
  std::string lastControlId;
  std::string sessionId; // sessão que armou e pode transmitir joystick.
};
struct TimedSample { bool valid = false; uint32_t updatedMs = 0; };
struct Imu : TimedSample {
  float roll = NAN, pitch = NAN, yaw = NAN; // graus
  float ax = NAN, ay = NAN, az = NAN;       // m/s²
  float gx = NAN, gy = NAN, gz = NAN;       // rad/s
};
struct Gps : TimedSample {
  double lat = NAN, lon = NAN; // graus decimais
  int satellites = -1;
  std::string fix;
};
struct Battery : TimedSample { float percent = NAN, voltage = NAN, current = NAN; };
struct Motion : TimedSample { float speed = NAN; }; // m/s medidos/estimados
struct Px4State : TimedSample { bool armed = false; };
struct Telemetry {
  // SAÍDA PARA O SITE: seu parser MAVLink preenche o grupo correspondente.
  // Depois de preencher: grupo.updatedMs = millis(); grupo.valid = true.
  // Cada grupo tem seu próprio prazo: GPS novo não renova uma IMU antiga.
  Px4State px4; Imu imu; Gps gps; Battery battery; Motion motion;
};
class VehicleBridge {
 public:
  Commands commands;
  Telemetry telemetry;
  std::string lastCommandId;

  // Retorna nullptr quando aceito; caso contrário, motivo para /ack.
  const char* requestArm(bool arm, const std::string& session, uint32_t seq,
                         const std::string& id) {
    if (arm && commands.armRequested && commands.sessionId != session)
      return "Outra sessao possui o controle. Desarme antes de transferir.";
    if (!ordered(session, seq)) return "Sequencia repetida ou fora de ordem.";
    commands.armRequested = arm;
    commands.armRequestPending = true;
    commands.armCommandId = id;
    if (arm) commands.sessionId = session;
    neutral();
    lastCommandId = id;
    return nullptr;
  }
  const char* receiveControl(float throttle, float steering,
      const std::string& session, uint32_t seq, const std::string& id,
      uint32_t now, uint32_t lifetime) {
    if (!std::isfinite(throttle) || !std::isfinite(steering) ||
        std::abs(throttle) > 1 || std::abs(steering) > 1)
      return "Eixos devem estar entre -1 e 1.";
    if (!commands.armRequested || commands.sessionId != session)
      return "Joystick exige armar nesta sessao.";
    if (!ordered(session, seq)) return "Sequencia repetida ou fora de ordem.";
    commands.throttle = throttle; commands.steering = steering;
    commands.lastControlReceivedMs = now;
    commands.controlLifetimeMs = lifetime < CONTROL_TIMEOUT_MS ? lifetime : CONTROL_TIMEOUT_MS;
    commands.lastControlId = id;
    commands.controlValid = true; commands.controlPending = true;
    return nullptr;
  }
  // Chamado em TODO loop, mesmo quando MQTT/Wi-Fi caem.
  void tick(uint32_t now, bool connected) {
    if (!connected) { reset(); return; }
    if (commands.controlValid && uint32_t(now - commands.lastControlReceivedMs) >= commands.controlLifetimeMs)
      neutral();
  }
  void stopControl() { if (commands.controlValid) neutral(); }
  void reset() {
    if (commands.armRequested) {
      commands.armRequested = false; commands.armRequestPending = true;
      commands.armCommandId.clear();
    }
    if (commands.controlValid || commands.throttle != 0 || commands.steering != 0) neutral();
  }
  // PONTO 1: consuma pedidos de arm/disarm no adaptador MAVLink.
  bool takeArmRequest(ArmRequest& out) {
    if (!commands.armRequestPending) return false;
    out = {commands.armRequested, commands.armCommandId};
    commands.armRequestPending = false; return true;
  }
  // PONTO 2: consuma o último joystick ou o neutro produzido pelo watchdog.
  // Pode repetir o setpoint na frequência exigida pela PX4, mas sempre lendo
  // commands.controlValid. Nunca guarde/reenvie um setpoint antigo em outra variável.
  bool takeManualControl(ManualControl& out) {
    if (!commands.controlPending) return false;
    out = {commands.throttle, commands.steering, commands.controlValid};
    commands.controlPending = false; return true;
  }
 private:
  struct Sequence { std::string session; uint32_t seq = 0; } seen[8];
  uint8_t nextSequence = 0;
  bool ordered(const std::string& session, uint32_t seq) {
    for (auto& entry : seen) if (entry.session == session) {
      if (seq <= entry.seq) return false;
      entry.seq = seq; return true;
    }
    seen[nextSequence].session = session; seen[nextSequence].seq = seq; nextSequence = (nextSequence + 1) % 8;
    return true;
  }
  void neutral() {
    commands.throttle = 0; commands.steering = 0;
    commands.controlValid = false; commands.controlPending = true;
  }
};
} // namespace rover

extern rover::VehicleBridge vehicle;
void setupVehicleIntegration();
void loopVehicleIntegration();
