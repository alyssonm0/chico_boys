#include <Arduino.h>
#include "vehicle_bridge.h"

// ESTE É O ARQUIVO PARA SEU COLEGA IMPLEMENTAR MAVLINK.
// MQTT, JSON, Wi-Fi e atualização do site já ficam em main.cpp.
// Não há transmissão MAVLink enquanto estes dois hooks estiverem vazios.
void setupVehicleIntegration() {
  // Inicialize aqui a UART da PX4, escolhendo pinos e baud com o hardware real.
  // Não use GPIO 23: reservado ao indicador de armar.
}

void loopVehicleIntegration() {
  // 1. SITE -> ESP -> PX4: pedido discreto de armar/desarmar.
  // rover::ArmRequest request;
  // if (vehicle.takeArmRequest(request)) {
  //   enviarPedidoMavlinkArmar(request.arm);  // função a implementar
  //   // request.id correlaciona o pedido. Isto NÃO confirma que a PX4 armou.
  // }

  // 2. SITE -> ESP -> PX4: joystick (último valor recebido, cerca de 6,7 Hz).
  // rover::ManualControl control;
  // if (vehicle.takeManualControl(control)) {
  //   enviarControleMavlink(control.throttle, control.steering); // implementar
  //   // control.valid == false => neutro do watchdog/desconexão/desarmar.
  // }
  // A mensagem MAVLink e o mapeamento dos eixos dependem do modo PX4 do rover.
  // O adaptador deve processar o neutro também quando não há MQTT conectado.

  // 3. PX4 -> ESP -> SITE: no parser de cada mensagem MAVLink recebida:
  // auto& imu = vehicle.telemetry.imu;
  // imu.roll = rollEmGraus; imu.pitch = pitchEmGraus; imu.yaw = yawEmGraus;
  // imu.ax = axEmMetrosPorSegundo2; ... (campos que você realmente recebeu)
  // imu.updatedMs = millis(); imu.valid = true;
  // Se atualizar só parte do grupo, limpe os demais campos para NAN ou
  // agregue um snapshot completo antes de marcar valid; não renove dados antigos.

  // Em HEARTBEAT da PX4:
  // auto& px4 = vehicle.telemetry.px4;
  // px4.armed = estadoArmadoReal; px4.updatedMs = millis(); px4.valid = true;
  // Outros grupos: vehicle.telemetry.gps / battery / motion.
  // main.cpp publica os campos válidos em /telemetry e /status automaticamente.
  // Campos/grupos ausentes ou antigos ficam vazios no site, sem inventar valores.

  // Mantenha este loop sem delay/esperas bloqueantes. Configure também o failsafe
  // da PX4 para perda da UART/ESP: o watchdog MQTT não cobre falhas do adaptador.
}
