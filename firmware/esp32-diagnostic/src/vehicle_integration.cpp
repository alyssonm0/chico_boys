#include <Arduino.h>
#include <cmath>
#include <utility>
#include "vehicle_bridge.h"
#include "px4_config.h"
#include <common/mavlink.h>

namespace {
constexpr uint8_t kComponent = MAV_COMP_ID_ONBOARD_COMPUTER;
constexpr uint8_t kStabilizedMode = 7;  // PX4_CUSTOM_MAIN_MODE_STABILIZED
constexpr float kDeg = 180.f / 3.14159265358979323846f;
constexpr unsigned kRxBudget = 4096;
const char* const kLocalRequest = "local";

HardwareSerial fcu(px4config::UART);
mavlink_message_t rx{};
mavlink_status_t parser{};
uint8_t target = 0, mainMode = 0;
uint32_t heartbeatSeq = 0, lastHeartbeatTx = 0;
uint32_t rxBytes = 0, rxFrames = 0, lastDiag = 0, lastLoop = 0;
uint32_t lastControlTx = 0, streamAt = 0;
uint32_t manualTxCount = 0, manualMaxGap = 0;
const char* manualPhase = "inactive";
bool hadLink = false, ownsControl = false, lastWasMoving = false;
bool controlSent = false, streamSuspended = false;
uint8_t streamIndex = 0;
struct Stream {
  uint16_t message;
  uint32_t intervalUs;
};
constexpr Stream kStreams[] = {
  {MAVLINK_MSG_ID_ATTITUDE, 200000},
  {MAVLINK_MSG_ID_HIGHRES_IMU, 200000},
  {MAVLINK_MSG_ID_GPS_RAW_INT, 500000},
  {MAVLINK_MSG_ID_BATTERY_STATUS, 1000000},
  {MAVLINK_MSG_ID_VFR_HUD, 500000}
};
constexpr unsigned kStreamCount = sizeof(kStreams) / sizeof(kStreams[0]);

struct Transaction {
  bool active = false, arm = false, sent = false, ackAccepted = false;
  bool modeSent = false, modeAckAccepted = false;
  std::string id;
  uint32_t started = 0, requestTime = 0, lifetime = 0, sentAt = 0;
  uint32_t heartbeatAtSend = 0, heartbeatAtModeSend = 0, neutralSince = 0;
};
Transaction txn;

uint32_t elapsed(uint32_t now, uint32_t past) { return uint32_t(now - past); }
bool fresh(uint32_t now) {
  const auto& p = vehicle.telemetry.px4;
  return target != 0 && rover::recent(now, p.updatedMs, p.valid);
}
bool armSessionActive(uint32_t now) {
  return px4config::ACTUATION && fresh(now) && vehicle.telemetry.px4.armed && ownsControl &&
         vehicle.commands.armRequested;
}

bool sendFrame(const mavlink_message_t& m) {
  uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
  const auto length = mavlink_msg_to_send_buffer(buffer, &m);
  if (fcu.availableForWrite() < length) return false;
  return fcu.write(buffer, length) == length;
}

bool sendCommand(uint16_t command, float p1, float p2) {
  mavlink_message_t m{};
  mavlink_msg_command_long_pack(px4config::SOURCE_SYSTEM, kComponent, &m,
      target, MAV_COMP_ID_AUTOPILOT1, command, 0, p1, p2, 0, 0, 0, 0, 0);
  return sendFrame(m);
}

void sendHeartbeat(uint32_t now) {
  if (elapsed(now, lastHeartbeatTx) < 1000) return;
  mavlink_message_t m{};
  mavlink_msg_heartbeat_pack(px4config::SOURCE_SYSTEM, kComponent, &m,
      MAV_TYPE_ONBOARD_CONTROLLER, MAV_AUTOPILOT_INVALID, 0, 0, MAV_STATE_ACTIVE);
  if (sendFrame(m)) lastHeartbeatTx = now;
}

float limited(float value, float limit) {
  if (!std::isfinite(value)) return 0.f;
  if (value > limit) return limit;
  if (value < -limit) return -limit;
  return value;
}

bool sendManual(float throttle, float steering, uint32_t now) {
  const float axisLimit = px4config::AUX_DRIVE ? px4config::AUX_AXIS_LIMIT : px4config::AXIS_LIMIT;
  const float scaled = limited(throttle, axisLimit) * px4config::THROTTLE_SIGN;
  const int16_t turn = static_cast<int16_t>(
      std::lround(1000.f * limited(steering, axisLimit) * px4config::STEERING_SIGN));
  mavlink_manual_control_t control{};
  control.target = target;
  if (px4config::AUX_DRIVE) {
    // Bits de validade do MANUAL_CONTROL para AUX1 e AUX2, inclusive no repouso.
    // Os eixos principais ficam em repouso para preservar o armamento do PX4.
    control.enabled_extensions = (1u << 2) | (1u << 3);
    control.aux1 = static_cast<int16_t>(std::lround(1000.f * scaled));
    control.aux2 = turn;
  } else {
    // O acelerador principal z usa [0, 1000] no PX4.
    control.z = static_cast<int16_t>(std::lround(px4config::CENTERED_THROTTLE
        ? 500.f + 500.f * scaled : 1000.f * (scaled > 0.f ? scaled : 0.f)));
    control.y = turn;
  }
  mavlink_message_t m{};
  mavlink_msg_manual_control_encode(px4config::SOURCE_SYSTEM, kComponent, &m, &control);
  if (!sendFrame(m)) return false;
  if (controlSent) {
    const uint32_t gap = elapsed(now, lastControlTx);
    if (gap > manualMaxGap) manualMaxGap = gap;
  }
  ++manualTxCount;
  return true;
}

void mark(rover::TimedSample& sample, uint32_t now) {
  sample.updatedMs = now;
  sample.valid = true;
}

float finiteOrNan(float value) { return std::isfinite(value) ? value : NAN; }

const char* gpsFix(uint8_t fix) {
  switch (fix) {
    case GPS_FIX_TYPE_NO_GPS: return "Sem GPS";
    case GPS_FIX_TYPE_NO_FIX: return "Sem fix";
    case GPS_FIX_TYPE_2D_FIX: return "2D";
    case GPS_FIX_TYPE_3D_FIX: return "3D";
    case GPS_FIX_TYPE_DGPS: return "DGPS";
    case GPS_FIX_TYPE_RTK_FLOAT: return "RTK float";
    case GPS_FIX_TYPE_RTK_FIXED: return "RTK fixo";
    case GPS_FIX_TYPE_STATIC: return "Estático";
    case GPS_FIX_TYPE_PPP: return "PPP";
    default: return "Desconhecido";
  }
}

void finishTransaction(const char* result, bool success) {
  Serial.printf("PX4_COMMAND_RESULT id=%s action=%s result=%s\n",
      txn.id.c_str(), txn.arm ? "arm" : "disarm", result);
  if (txn.arm) {
    ownsControl = success;
    if (!success) vehicle.revokeArmIntent();
  }
  txn = Transaction{};
}

void handleHeartbeat(const mavlink_message_t& msg, uint32_t now) {
  if (msg.compid != MAV_COMP_ID_AUTOPILOT1 || msg.sysid == 0 ||
      msg.sysid == px4config::SOURCE_SYSTEM ||
      (px4config::TARGET_SYSTEM && msg.sysid != px4config::TARGET_SYSTEM) ||
      (target && msg.sysid != target)) return;
  mavlink_heartbeat_t hb{};
  mavlink_msg_heartbeat_decode(&msg, &hb);
  if (hb.autopilot != MAV_AUTOPILOT_PX4) return;

  target = msg.sysid;
  const bool custom = (hb.base_mode & MAV_MODE_FLAG_CUSTOM_MODE_ENABLED) != 0;
  mainMode = custom ? (hb.custom_mode >> 16) & 0xff : 0;
  auto& p = vehicle.telemetry.px4;
  const bool wasArmed = p.armed;
  p.armed = (hb.base_mode & MAV_MODE_FLAG_SAFETY_ARMED) != 0;
  mark(p, now);
  ++heartbeatSeq;
  if (!hadLink) {
    hadLink = true;
    streamIndex = 0;
    streamAt = now;
    Serial.printf("PX4_LINK_UP sys=%u comp=%u mode=%u armed=%u\n",
        unsigned(target), unsigned(msg.compid), unsigned(mainMode), unsigned(p.armed));
  } else if (wasArmed != p.armed) {
    Serial.printf("PX4_ARMED state=%u mode=%u\n", unsigned(p.armed), unsigned(mainMode));
  }
}

void handleAck(const mavlink_message_t& msg) {
  mavlink_command_ack_t ack{};
  mavlink_msg_command_ack_decode(&msg, &ack);
  if ((ack.target_system && ack.target_system != px4config::SOURCE_SYSTEM) ||
      (ack.target_component && ack.target_component != kComponent)) return;
  if (ack.command == MAV_CMD_SET_MESSAGE_INTERVAL) {
    if (ack.result != MAV_RESULT_ACCEPTED)
      Serial.printf("PX4_STREAM_ACK result=%u (perfis padrao podem continuar ativos)\n", unsigned(ack.result));
    return;
  }
  if (!txn.active) return;
  if (ack.command == MAV_CMD_DO_SET_MODE && txn.arm && txn.modeSent && !txn.sent) {
    Serial.printf("PX4_MODE_ACK id=%s result=%u detail=%ld\n",
                  txn.id.c_str(), unsigned(ack.result), static_cast<long>(ack.result_param2));
    if (ack.result == MAV_RESULT_ACCEPTED) txn.modeAckAccepted = true;
    else if (ack.result != MAV_RESULT_IN_PROGRESS) finishTransaction("stabilized_rejected", false);
    return;
  }
  if (!txn.sent || ack.command != MAV_CMD_COMPONENT_ARM_DISARM) return;
  Serial.printf("PX4_ACK id=%s command=%u result=%u detail=%ld\n", txn.id.c_str(),
                unsigned(ack.command), unsigned(ack.result), static_cast<long>(ack.result_param2));
  if (ack.result == MAV_RESULT_ACCEPTED) txn.ackAccepted = true;
  else if (ack.result != MAV_RESULT_IN_PROGRESS) finishTransaction("px4_rejected", false);
}

void handleTelemetry(const mavlink_message_t& msg, uint32_t now) {
  if (msg.msgid == MAVLINK_MSG_ID_HEARTBEAT) {
    handleHeartbeat(msg, now);
    return;
  }
  if (!fresh(now) || msg.sysid != target || msg.compid != MAV_COMP_ID_AUTOPILOT1) return;
  auto& t = vehicle.telemetry;
  switch (msg.msgid) {
    case MAVLINK_MSG_ID_ATTITUDE: {
      mavlink_attitude_t a{};
      mavlink_msg_attitude_decode(&msg, &a);
      t.imu.roll = finiteOrNan(a.roll * kDeg);
      t.imu.pitch = finiteOrNan(a.pitch * kDeg);
      t.imu.yaw = finiteOrNan(a.yaw * kDeg);
      mark(t.imu, now);
      break;
    }
    case MAVLINK_MSG_ID_HIGHRES_IMU: {
      mavlink_highres_imu_t imu{};
      mavlink_msg_highres_imu_decode(&msg, &imu);
      // Três primeiros bits: acelerômetro; três seguintes: giroscópio.
      // Renove cada sensor apenas quando o trio correspondente tiver sido atualizado.
      if ((imu.fields_updated & 0x07) == 0x07) {
        t.imu.ax = finiteOrNan(imu.xacc);
        t.imu.ay = finiteOrNan(imu.yacc);
        t.imu.az = finiteOrNan(imu.zacc);
        mark(t.imu.acceleration, now);
      }
      if ((imu.fields_updated & 0x38) == 0x38) {
        t.imu.gx = finiteOrNan(imu.xgyro);
        t.imu.gy = finiteOrNan(imu.ygyro);
        t.imu.gz = finiteOrNan(imu.zgyro);
        mark(t.imu.angularVelocity, now);
      }
      break;
    }
    case MAVLINK_MSG_ID_GPS_RAW_INT: {
      mavlink_gps_raw_int_t gps{};
      mavlink_msg_gps_raw_int_decode(&msg, &gps);
      const bool hasFix = gps.fix_type >= GPS_FIX_TYPE_2D_FIX && gps.fix_type <= GPS_FIX_TYPE_PPP;
      t.gps.lat = hasFix && gps.lat >= -900000000 && gps.lat <= 900000000 ? gps.lat / 1e7 : NAN;
      t.gps.lon = hasFix && gps.lon >= -1800000000 && gps.lon <= 1800000000 ? gps.lon / 1e7 : NAN;
      t.gps.satellites = gps.satellites_visible == UINT8_MAX ? -1 : gps.satellites_visible;
      t.gps.fix = gpsFix(gps.fix_type);
      mark(t.gps, now);
      break;
    }
    case MAVLINK_MSG_ID_BATTERY_STATUS: {
      mavlink_battery_status_t b{};
      mavlink_msg_battery_status_decode(&msg, &b);
      if (b.id != 0) break;  // O painel tem somente um indicador de bateria.
      uint32_t millivolts = 0;
      for (unsigned i = 0; i < 10; ++i) {
        const uint16_t v = b.voltages[i];
        if (v != 0 && v != UINT16_MAX) millivolts += v;
      }
      for (unsigned i = 0; i < 4; ++i) {
        const uint16_t v = b.voltages_ext[i];
        if (v != 0 && v != UINT16_MAX) millivolts += v;
      }
      t.battery.voltage = millivolts ? millivolts / 1000.f : NAN;
      t.battery.current = b.current_battery == -1 ? NAN : b.current_battery / 100.f;
      t.battery.percent = b.battery_remaining >= 0 && b.battery_remaining <= 100 ? b.battery_remaining : NAN;
      mark(t.battery, now);
      break;
    }
    case MAVLINK_MSG_ID_VFR_HUD: {
      mavlink_vfr_hud_t hud{};
      mavlink_msg_vfr_hud_decode(&msg, &hud);
      t.motion.speed = hud.groundspeed >= 0.f ? finiteOrNan(hud.groundspeed) : NAN;
      mark(t.motion, now);
      break;
    }
    case MAVLINK_MSG_ID_COMMAND_ACK:
      handleAck(msg);
      break;
    default:
      break;
  }
}

void readUart(uint32_t now) {
  for (unsigned i = 0; i < kRxBudget; ++i) {
    const int value = fcu.read();
    if (value < 0) break;
    ++rxBytes;
    if (mavlink_parse_char(MAVLINK_COMM_0, static_cast<uint8_t>(value), &rx, &parser) == MAVLINK_FRAMING_OK) {
      ++rxFrames;
      handleTelemetry(rx, now);
    }
  }
}

void onLinkLost() {
  if (hadLink) Serial.println("PX4_LINK_LOST");
  hadLink = false;
  if (txn.active) finishTransaction("link_lost_unknown", false);
  ownsControl = false;
  vehicle.revokeArmIntent();
  lastWasMoving = false;
  streamSuspended = false;
  controlSent = false;
  auto& t = vehicle.telemetry;
  t.px4.valid = t.imu.valid = t.imu.acceleration.valid = t.imu.angularVelocity.valid = false;
  t.gps.valid = t.battery.valid = t.motion.valid = false;
}

void consumeRequest(uint32_t now) {
  rover::ArmRequest request;
  if (!vehicle.takeArmRequest(request)) return;
  const bool expired = request.lifetimeMs && elapsed(now, request.receivedMs) >= request.lifetimeMs;
  const char* error = nullptr;
  if (!px4config::ACTUATION) error = "telemetry_only";
  else if (!fresh(now)) error = "no_heartbeat";
  else if (expired) error = "expired";
  else if (request.arm && (vehicle.telemetry.px4.armed || txn.active))
    error = "already_armed_or_command_pending";
  if (error) {
    Serial.printf("PX4_COMMAND_RESULT id=%s action=%s result=%s\n",
        request.id.empty() ? kLocalRequest : request.id.c_str(), request.arm ? "arm" : "disarm", error);
    if (request.arm) { ownsControl = false; vehicle.revokeArmIntent(); }
    return;
  }
  // Um pedido de desarme pode interromper qualquer armamento pendente.
  if (txn.active) finishTransaction("superseded_by_disarm", false);
  ownsControl = false;
  lastWasMoving = false;
  streamSuspended = false;
  txn.active = true;
  txn.arm = request.arm;
  txn.id = request.id.empty() ? kLocalRequest : std::move(request.id);
  txn.started = now;
  txn.requestTime = request.receivedMs;
  txn.lifetime = request.lifetimeMs;
  controlSent = false;
}

void serviceManual(uint32_t now) {
  if (!px4config::ACTUATION || !fresh(now)) {
    manualPhase = "inactive";
    return;
  }
  const bool active = armSessionActive(now);
  const bool prearm = txn.active && txn.arm && vehicle.commands.armRequested;
  const auto& cmd = vehicle.commands;
  const bool valid = active && cmd.controlFresh(now);
  const bool moving = valid && (cmd.throttle != 0.f || cmd.steering != 0.f);
  if (valid) streamSuspended = false;
  // Uma posição central recebida do site é diferente de perder os pacotes em movimento.
  if (active && lastWasMoving && !valid && !streamSuspended) {
    Serial.println("PX4_MANUAL_SUSPENDED reason=joystick_expired");
    streamSuspended = true;
  }
  manualPhase = prearm ? "prearm" : (!active ? "inactive" :
      (streamSuspended ? "suspended" : (moving ? "moving" : "idle")));
  if (!prearm && (!active || streamSuspended)) {
    // Para tração bidirecional, tente enviar um neutro antes de parar o stream.
    // Com acelerador mínimo, parar o stream permite o failsafe sem mandar corte.
    if ((px4config::CENTERED_THROTTLE || px4config::AUX_DRIVE) &&
        lastWasMoving && vehicle.telemetry.px4.armed) {
      if (!sendManual(0.f, 0.f, now)) return;
      lastControlTx = now;
      controlSent = true;
    }
    lastWasMoving = false;
    controlSent = false;
    return;
  }
  if (controlSent && elapsed(now, lastControlTx) < px4config::MANUAL_PERIOD_MS &&
      !(lastWasMoving && !moving)) return;
  if (sendManual(valid ? cmd.throttle : 0.f, valid ? cmd.steering : 0.f, now)) {
    if (prearm && !controlSent) txn.neutralSince = now;
    lastWasMoving = moving;
    lastControlTx = now;
    controlSent = true;
  }
}

void serviceCommand(uint32_t now) {
  if (!txn.active) return;
  if (!fresh(now)) {
    finishTransaction("link_lost_unknown_if_sent", false);
    return;
  }
  if (txn.arm && !vehicle.commands.armRequested) {
    finishTransaction(txn.sent ? "session_lost_unknown" : "arm_cancelled_before_tx", false);
    return;
  }
  if (txn.sent) {
    const bool observed = heartbeatSeq != txn.heartbeatAtSend &&
        vehicle.telemetry.px4.armed == txn.arm;
    if (observed && (!txn.arm || txn.ackAccepted)) {
      finishTransaction("confirmed_by_heartbeat", true);
    } else if (elapsed(now, txn.sentAt) >= px4config::COMMAND_RESULT_MS) {
      // Repetição exige novo pedido; não arma novamente após um ACK perdido.
      finishTransaction("timeout_unknown", false);
    }
    return;
  }
  const bool stabilized = txn.modeAckAccepted && heartbeatSeq != txn.heartbeatAtModeSend &&
      mainMode == kStabilizedMode;
  if ((txn.lifetime && elapsed(now, txn.requestTime) >= txn.lifetime) ||
      elapsed(now, txn.started) >= px4config::COMMAND_RESULT_MS) {
    finishTransaction(txn.modeSent && !stabilized ? "stabilized_timeout" : "expired_before_tx", false);
    return;
  }
  if (txn.arm && vehicle.telemetry.px4.armed) {
    finishTransaction("arm_cancelled_before_tx", false);
    return;
  }
  if (txn.arm) {
    if (!controlSent) return;
    if (!txn.modeSent) {
      if (sendCommand(MAV_CMD_DO_SET_MODE, MAV_MODE_FLAG_CUSTOM_MODE_ENABLED, kStabilizedMode)) {
        txn.modeSent = true;
        txn.heartbeatAtModeSend = heartbeatSeq;
        Serial.printf("PX4_MODE_TX id=%s mode=stabilized target=%u\n", txn.id.c_str(), unsigned(target));
      }
      return;
    }
    if (!stabilized || elapsed(now, txn.neutralSince) < px4config::PREARM_NEUTRAL_MS) return;
  }
  if (sendCommand(MAV_CMD_COMPONENT_ARM_DISARM, txn.arm ? 1.f : 0.f, 0.f)) {
    txn.sent = true;
    txn.sentAt = now;
    txn.heartbeatAtSend = heartbeatSeq;
    if (txn.arm) Serial.printf("PX4_MODE_CONFIRMED id=%s mode=stabilized\n", txn.id.c_str());
    Serial.printf("PX4_COMMAND_TX id=%s action=%s target=%u\n",
        txn.id.c_str(), txn.arm ? "arm" : "disarm", unsigned(target));
  }
}

void configureStreams(uint32_t now) {
  if (!fresh(now) || txn.active || streamIndex >= kStreamCount || elapsed(now, streamAt) < 300) return;
  const auto& stream = kStreams[streamIndex];
  if (sendCommand(MAV_CMD_SET_MESSAGE_INTERVAL, stream.message, stream.intervalUs)) {
    ++streamIndex;
    streamAt = now;
  }
}
}  // namespace

bool vehicleControlReady() { return armSessionActive(millis()); }

const char* vehicleDisarmError() {
  if (!px4config::ACTUATION) return "Firmware em modo somente telemetria.";
  if (!fresh(millis())) return "Aguardando HEARTBEAT recente do PX4.";
  return nullptr;
}

const char* vehicleArmError() {
  if (const char* reason = vehicleDisarmError()) return reason;
  if (txn.active) return "Aguarde o resultado da solicitacao anterior.";
  if (vehicle.telemetry.px4.armed) return "PX4 ja armada. Desarme antes de iniciar outra sessao.";
  return nullptr;
}

void setupVehicleIntegration() {
  fcu.setRxBufferSize(kRxBudget);
  fcu.setTxBufferSize(512);
  fcu.begin(px4config::BAUD, SERIAL_8N1, px4config::RX, px4config::TX);
  lastLoop = millis();
  const char* profile = px4config::CENTERED_THROTTLE ? "centered_throttle" : "minimum_throttle";
  if (px4config::AUX_DRIVE) profile = "aux_drive";
  Serial.printf("PX4_UART uart=%d rx=%d tx=%d baud=%lu profile=%s\n",
      px4config::UART, px4config::RX, px4config::TX, static_cast<unsigned long>(px4config::BAUD),
      px4config::ACTUATION ? profile : "telemetry_only");
}

void loopVehicleIntegration() {
  const uint32_t now = millis();
  if (elapsed(now, lastLoop) >= rover::TELEMETRY_TIMEOUT_MS) {
    // Bytes enfileirados durante uma pausa longa não devem renovar um heartbeat antigo.
    onLinkLost();
    for (unsigned i = 0; i < kRxBudget && fcu.read() >= 0; ++i) {}
    mavlink_reset_channel_status(MAVLINK_COMM_0);
  }
  lastLoop = now;
  if (hadLink && !fresh(now)) onLinkLost();
  readUart(now);

  if (ownsControl && !armSessionActive(now) && !vehicle.commands.armRequestPending) {
    const char* reason = !vehicle.commands.armRequested ? "session_revoked" :
        (vehicle.telemetry.px4.armed ? "heartbeat_lost" : "px4_disarmed");
    ownsControl = false;
    vehicle.revokeArmIntent();
    Serial.printf("PX4_CONTROL_RELEASED reason=%s\n", reason);
  }
  consumeRequest(now);
  serviceCommand(now); // Valida prazo/resultado antes de renovar a entrada manual.
  serviceManual(now);  // Fornece entrada em repouso antes do pedido de armar.
  sendHeartbeat(now);
  configureStreams(now);
  if (elapsed(now, lastDiag) >= 3000) {
    lastDiag = now;
    Serial.printf("PX4_DIAG rx_bytes=%lu frames=%lu link=%s armed=%s mode=%u manual=%s manual_tx=%lu max_tx_gap_ms=%lu\n",
        static_cast<unsigned long>(rxBytes), static_cast<unsigned long>(rxFrames),
        fresh(now) ? "ok" : "no_heartbeat",
        fresh(now) ? (vehicle.telemetry.px4.armed ? "yes" : "no") : "unknown", unsigned(mainMode),
        manualPhase, static_cast<unsigned long>(manualTxCount), static_cast<unsigned long>(manualMaxGap));
    manualMaxGap = 0;
  }
}
