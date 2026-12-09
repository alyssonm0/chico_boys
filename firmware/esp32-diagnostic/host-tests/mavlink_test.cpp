#include "Arduino.h"
#include "vehicle_bridge.h"
#include "px4_config.h"
#include <common/mavlink.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iostream>

uint32_t fakeNow = 100;
std::deque<uint8_t> uartIn;
std::vector<uint8_t> uartOut;
MockSerial Serial;
rover::VehicleBridge vehicle;

void inject(const mavlink_message_t& m) {
  uint8_t bytes[MAVLINK_MAX_PACKET_LEN];
  const auto count = mavlink_msg_to_send_buffer(bytes, &m);
  uartIn.insert(uartIn.end(), bytes, bytes + count);
}

void heartbeat(bool armed = false, uint8_t type = MAV_TYPE_GROUND_ROVER,
               uint8_t mode = 1, uint8_t system = 7) {
  mavlink_message_t m{};
  mavlink_msg_heartbeat_pack(system, 1, &m, type, MAV_AUTOPILOT_PX4,
      MAV_MODE_FLAG_CUSTOM_MODE_ENABLED | (armed ? MAV_MODE_FLAG_SAFETY_ARMED : 0),
      uint32_t(mode) << 16, MAV_STATE_STANDBY);
  inject(m);
}

void ack(uint8_t result, uint8_t destination = px4config::SOURCE_SYSTEM,
         uint16_t command = MAV_CMD_COMPONENT_ARM_DISARM) {
  mavlink_message_t m{};
  mavlink_msg_command_ack_pack(7, 1, &m, command, result,
      0, 0, destination, MAV_COMP_ID_ONBOARD_COMPUTER);
  inject(m);
}

void modeAck(uint8_t result, uint8_t destination = px4config::SOURCE_SYSTEM) {
  ack(result, destination, MAV_CMD_DO_SET_MODE);
}

struct Sent {
  std::vector<mavlink_command_long_t> arm;
  std::vector<mavlink_command_long_t> mode;
  std::vector<mavlink_manual_control_t> joystick;
  unsigned interval = 0;
};

Sent tick(uint32_t time, bool network = true) {
  fakeNow = time;
  vehicle.tick(time, network);
  loopVehicleIntegration();
  Sent sent;
  mavlink_status_t status{};
  mavlink_message_t frame{};
  for (uint8_t byte : uartOut) {
    if (mavlink_parse_char(MAVLINK_COMM_0, byte, &frame, &status) != MAVLINK_FRAMING_OK) continue;
    assert(frame.sysid == px4config::SOURCE_SYSTEM);
    if (frame.msgid == MAVLINK_MSG_ID_COMMAND_LONG) {
      mavlink_command_long_t c{};
      mavlink_msg_command_long_decode(&frame, &c);
      assert(c.target_system == 7 && c.target_component == 1);
      if (c.command == MAV_CMD_COMPONENT_ARM_DISARM) sent.arm.push_back(c);
      if (c.command == MAV_CMD_DO_SET_MODE) sent.mode.push_back(c);
      if (c.command == MAV_CMD_SET_MESSAGE_INTERVAL) ++sent.interval;
    } else if (frame.msgid == MAVLINK_MSG_ID_MANUAL_CONTROL) {
      mavlink_manual_control_t control{};
      mavlink_msg_manual_control_decode(&frame, &control);
      assert(control.target == 7 && control.x == 0 && control.r == 0);
      if (px4config::AUX_DRIVE) assert(frame.magic == MAVLINK_STX);
      sent.joystick.push_back(control);
    }
  }
  uartOut.clear();
  return sent;
}

void request(bool arm, unsigned seq, uint32_t now, uint32_t lifetime = 2000) {
  assert(!vehicle.requestArm(arm, "op", seq, "request", now, lifetime));
}

void checkAxes(const Sent& sent, int throttle, int turn) {
  assert(sent.joystick.size() == 1);
  const auto& control = sent.joystick[0];
  if (px4config::AUX_DRIVE) {
    assert(control.y == 0 && control.z == 0);
    assert(control.enabled_extensions == 0x0c);
    assert(control.aux1 == throttle && control.aux2 == turn);
    assert(control.aux3 == 0 && control.aux4 == 0 && control.aux5 == 0 && control.aux6 == 0);
  } else {
    const int z = px4config::CENTERED_THROTTLE ? std::lround(500.f + throttle * .5f) : std::max(0, throttle);
    assert(control.y == turn && control.z == z && control.enabled_extensions == 0);
  }
}

void checkArm(const Sent& sent, bool arm) {
  assert(sent.mode.empty());
  assert(sent.arm.size() == 1 && sent.arm[0].param1 == (arm ? 1.f : 0.f));
  assert(sent.arm[0].param2 == 0.f && sent.arm[0].confirmation == 0); // Sem força.
}

void checkModeRequest(const Sent& sent) {
  assert(sent.arm.empty() && sent.mode.size() == 1);
  const auto& mode = sent.mode.front();
  assert(mode.param1 == MAV_MODE_FLAG_CUSTOM_MODE_ENABLED && mode.param2 == 7.f && mode.param3 == 0.f);
}

int main(int argc, char** argv) {
  assert(argc == 3);
  const auto type = static_cast<uint8_t>(std::atoi(argv[1]));
  const auto mode = static_cast<uint8_t>(std::atoi(argv[2]));
  const auto hb = [=](bool armed) { heartbeat(armed, type, mode); };
  const auto confirmStabilized = [=](uint32_t now) {
    modeAck(MAV_RESULT_ACCEPTED);
    heartbeat(false, type, 7);
    checkArm(tick(now), true);
  };
  const bool bidirectional = px4config::CENTERED_THROTTLE || px4config::AUX_DRIVE;
  const int axisMax = px4config::AUX_DRIVE ? 1000 : 300;
  setupVehicleIntegration();
  assert(!vehicleControlReady() && vehicleArmError() && vehicleDisarmError());
  hb(false);
  tick(100);
  assert(vehicle.telemetry.px4.valid);
  assert((vehicleArmError() == nullptr) == px4config::ACTUATION);
  assert((vehicleDisarmError() == nullptr) == px4config::ACTUATION);
  assert(tick(401).interval == 1);
  {
    mavlink_message_t m{};
    mavlink_msg_attitude_pack(7, 1, &m, 42, 1.0f, 0, 0, 0, 0, 0);
    inject(m);
    mavlink_highres_imu_t imu{};
    imu.xacc = 1.25f; imu.xgyro = 55; imu.fields_updated = 0x07;
    mavlink_msg_highres_imu_encode(7, 1, &m, &imu);
    inject(m);
    mavlink_gps_raw_int_t gps{};
    gps.fix_type = GPS_FIX_TYPE_3D_FIX; gps.satellites_visible = 12;
    gps.lat = -71234567; gps.lon = -348765432;
    mavlink_msg_gps_raw_int_encode(7, 1, &m, &gps);
    inject(m);
    mavlink_battery_status_t batt{};
    batt.id = 0; batt.voltages[0] = 12000; batt.voltages[1] = UINT16_MAX;
    batt.battery_remaining = 87; batt.current_battery = -1;
    mavlink_msg_battery_status_encode(7, 1, &m, &batt);
    inject(m);
    mavlink_vfr_hud_t hud{};
    hud.groundspeed = 2.25f;
    mavlink_msg_vfr_hud_encode(7, 1, &m, &hud);
    inject(m);
    tick(450);
    assert(std::abs(vehicle.telemetry.imu.roll - 57.2958f) < 0.001f);
    assert(vehicle.telemetry.imu.acceleration.valid &&
           vehicle.telemetry.imu.ax == 1.25f && !vehicle.telemetry.imu.angularVelocity.valid);
    assert(std::abs(vehicle.telemetry.gps.lat + 7.1234567) < 1e-8);
    assert(vehicle.telemetry.gps.satellites == 12);
    assert(vehicle.telemetry.battery.voltage == 12.f &&
           vehicle.telemetry.battery.percent == 87 && std::isnan(vehicle.telemetry.battery.current));
    assert(vehicle.telemetry.motion.speed == 2.25f);
  }

  if (!px4config::ACTUATION) {
    assert(vehicleArmError());
    request(true, 1, 500);
    const auto s = tick(500);
    assert(s.arm.empty() && s.joystick.empty() && !vehicle.commands.armRequested);
    std::cout << "OK: telemetria e perfil sem atuacao\n";
    return 0;
  }

  // Não transmitimos um pedido já expirado nem usamos o joystick antes de armar.
  request(true, 1, 551, 30);
  auto sent = tick(600);
  assert(sent.joystick.empty() && sent.arm.empty() && !vehicle.commands.armRequested);
  request(true, 2, 650);
  sent = tick(650);
  checkAxes(sent, 0, 0);
  assert(sent.arm.empty() && !vehicleControlReady());
  checkModeRequest(tick(651));
  modeAck(MAV_RESULT_ACCEPTED, 99);
  heartbeat(false, type, 7);
  assert(tick(700).arm.empty());  // Heartbeat em Stabilized sem ACK para esta ESP.
  modeAck(MAV_RESULT_ACCEPTED);
  heartbeat(false, type, 3);
  assert(tick(750).arm.empty());  // ACK correto, mas a PX4 informou Position.
  heartbeat(false, type, 7);
  assert(tick(800).arm.empty());  // Aguarda o tempo de pré-armamento em neutro.
  checkArm(tick(900), true);

  ack(MAV_RESULT_ACCEPTED, 99); // ACK para outra ESP/GCS.
  heartbeat(true, type, 7);
  tick(950);
  assert(!vehicleControlReady());
  ack(MAV_RESULT_ACCEPTED);
  tick(1000);
  assert(vehicleControlReady());
  assert(vehicle.receiveControl(.15f, -.2f, "other", 3, "foreign", 1010));
  assert(!vehicle.receiveControl(1.f, -.2f, "op", 3, "move", 1010));
  checkAxes(tick(1050), axisMax, -200);

  // Mudar o modo informado não desliga a sessão, nem descarta eixos.
  heartbeat(true, type, 6);
  assert(!vehicle.receiveControl(-1.f, 1.f, "op", 4, "move", 1100));
  checkAxes(tick(1100), -axisMax, axisMax);
  assert(vehicleControlReady());
  assert(!vehicle.receiveControl(0.f, 0.f, "op", 5, "release", 1101));
  checkAxes(tick(1101), 0, 0);
  checkAxes(tick(1501), 0, 0);  // Soltar o joystick mantém a entrada no repouso.

  // Um novo comando substitui a rotação pelo avanço.
  assert(!vehicle.receiveControl(0.f, -1.f, "op", 6, "move", 1510));
  checkAxes(tick(1551), 0, -axisMax);
  assert(!vehicle.receiveControl(.1f, 0.f, "op", 7, "fresh", 1700));
  checkAxes(tick(1710), 100, 0);

  // Perda do MQTT apaga a autorização, não envia ARM/DISARM nem reativa ao voltar.
  sent = tick(1760, false);
  if (bidirectional) checkAxes(sent, 0, 0); else assert(sent.joystick.empty());
  assert(sent.arm.empty() && !vehicle.commands.armRequested && !vehicleControlReady());
  hb(true);
  sent = tick(1850);
  assert(sent.arm.empty() && sent.joystick.empty() && !vehicleControlReady());
  assert(vehicleArmError() && !vehicleDisarmError()); // Desarme explícito ainda permitido.
  request(false, 8, 1850);
  checkArm(tick(1850), false);
  ack(MAV_RESULT_ACCEPTED);
  hb(false);
  tick(1900);

  // ACK negativo revoga a sessão.
  request(true, 9, 1950);
  tick(1950);
  checkModeRequest(tick(2200));
  confirmStabilized(2201);
  ack(MAV_RESULT_DENIED);
  tick(2250);
  assert(!vehicle.commands.armRequested && !vehicleControlReady());

  // Cair a rede após envio mas antes da confirmação não libera o joystick.
  request(true, 10, 2300);
  tick(2300);
  checkModeRequest(tick(2550));
  confirmStabilized(2551);
  ack(MAV_RESULT_ACCEPTED);
  hb(true);
  sent = tick(2600, false);
  assert(sent.joystick.empty() && sent.arm.empty() && !vehicleControlReady());
  assert(!vehicle.commands.armRequested && !vehicleControlReady());

  // Heartbeat que mostra armado após o envio, sem ACK aceito, não basta.
  hb(false);
  tick(2650);
  request(true, 11, 2700);
  tick(2700);
  checkModeRequest(tick(2950));
  confirmStabilized(2951);
  hb(true);
  tick(3000);
  assert(!vehicleControlReady());
  hb(true);
  tick(4500);
  sent = tick(5951);
  assert(sent.arm.empty() && sent.joystick.empty() && !vehicle.commands.armRequested);

  // Link perdido bloqueia joystick e não troca o alvo pelo heartbeat de outro sistema.
  hb(false);
  tick(6000);
  request(true, 12, 6100);
  tick(6100);
  checkModeRequest(tick(6350));
  confirmStabilized(6351);
  ack(MAV_RESULT_ACCEPTED);
  hb(true);
  tick(6400);
  assert(vehicleControlReady());
  heartbeat(true, type, mode, 8);
  tick(8000);
  sent = tick(9400);
  assert(sent.arm.empty() && sent.joystick.empty() && vehicleArmError() &&
         !vehicleControlReady() && !vehicle.commands.armRequested);
  hb(true);
  sent = tick(9450);
  assert(sent.arm.empty() && sent.joystick.empty() && !vehicleControlReady());

  // A UART segue emitindo repouso a cada 50 ms mesmo sem rodar o loop MQTT.
  hb(false);
  tick(9500);
  request(true, 13, 9500);
  tick(9500);
  checkModeRequest(tick(9750));
  confirmStabilized(9751);
  ack(MAV_RESULT_ACCEPTED);
  hb(true);
  tick(9800);
  rover::TransportActivity transport;
  transport.feed(9800);
  for (uint32_t t = 9850; t < 9800 + rover::TRANSPORT_STALL_MS; t += 50) {
    sent = tick(t, transport.ready(t));
    checkAxes(sent, 0, 0);
    assert(sent.arm.empty() && vehicleControlReady());
  }
  // Uma parada longa da rede revoga a sessão; voltar à rede não rearma.
  const uint32_t stalled = 9800 + rover::TRANSPORT_STALL_MS;
  sent = tick(stalled, transport.ready(stalled));
  assert(sent.arm.empty() && sent.joystick.empty() && !vehicleControlReady());
  transport.feed(stalled + 50);
  sent = tick(stalled + 50, transport.ready(stalled + 50));
  assert(sent.arm.empty() && sent.joystick.empty() && !vehicleControlReady());

  // Com MQTT ativo, uma lacuna no joystick mantém o último comando até o prazo local.
  hb(false);
  tick(10600);
  request(true, 14, 10600);
  tick(10600);
  checkModeRequest(tick(10850));
  confirmStabilized(10851);
  ack(MAV_RESULT_ACCEPTED);
  hb(true);
  tick(10900);
  assert(vehicleControlReady());
  assert(!vehicle.receiveControl(.2f, -.15f, "op", 15, "move", 10950));
  checkAxes(tick(10950), 200, -150);
  checkAxes(tick(11450), 200, -150);
  assert(vehicle.receiveControl(.2f, -.15f, "op", 15, "move", 12949));
  checkAxes(tick(12949), 200, -150);
  sent = tick(12950);
  if (bidirectional) checkAxes(sent, 0, 0); else assert(sent.joystick.empty());
  assert(sent.arm.empty() && tick(13000).joystick.empty() && vehicleControlReady());
  assert(!vehicle.receiveControl(.1f, 0.f, "op", 16, "fresh", 13001));
  checkAxes(tick(13001), 100, 0);

  // A recusa de modo encerra a tentativa antes de enviar o armamento.
  hb(false);
  tick(13100);
  request(true, 17, 13100);
  tick(13100);
  checkModeRequest(tick(13350));
  modeAck(MAV_RESULT_TEMPORARILY_REJECTED);
  assert(tick(13360).arm.empty() && !vehicle.commands.armRequested);

  // Mesmo já em Stabilized, a confirmação depende de heartbeat posterior ao pedido.
  heartbeat(false, type, 7);
  tick(13400);
  request(true, 18, 13400, 1000);
  tick(13400);
  checkModeRequest(tick(13650));
  modeAck(MAV_RESULT_ACCEPTED);
  assert(tick(13660).arm.empty() && vehicle.commands.armRequested);
  assert(tick(14400).arm.empty() && !vehicle.commands.armRequested);
  heartbeat(false, type, 7);
  assert(tick(14410).arm.empty());

  // Desarmar durante a troca de modo cancela o armamento pendente.
  request(true, 19, 14500);
  tick(14500);
  checkModeRequest(tick(14750));
  modeAck(MAV_RESULT_ACCEPTED);
  heartbeat(false, type, 7);
  request(false, 20, 14760);
  checkArm(tick(14760), false);
  ack(MAV_RESULT_ACCEPTED);
  heartbeat(false, type, 7);
  assert(tick(14800).arm.empty() && !vehicleControlReady());

  std::cout << "OK: tipo " << unsigned(type) << ", modo " << unsigned(mode)
            << ", perfil " << (px4config::AUX_DRIVE ? "AUX" : (bidirectional ? "centrado" : "minimo"))
            << ", Stabilized antes de armar, repouso, joystick, desarme e pausa/perda de link\n";
}
