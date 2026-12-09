#include "../firmware/esp32-diagnostic/src/vehicle_bridge.h"
#include <cassert>
#include <iostream>
int main() {
  rover::VehicleBridge b;
  assert(b.commands.throttle == 0 && !b.commands.armRequested);
  assert(b.receiveControl(.3, -.2, "a", 1, "a:1", 1000));
  assert(!b.requestArm(true, "a", 2, "a:2"));
  rover::ArmRequest arm;
  assert(b.takeArmRequest(arm) && arm.arm && arm.id == "a:2");
  assert(!b.takeArmRequest(arm));
  assert(b.requestArm(true, "a", 2, "a:2")); // duplicado
  assert(b.requestArm(true, "b", 1, "b:1")); // outro operador
  assert(b.receiveControl(.3, -.2, "b", 3, "b:3", 1000));
  assert(b.receiveControl(NAN, 0, "a", 3, "a:3", 1000));
  assert(b.receiveControl(1.1, 0, "a", 3, "a:3", 1000));
  assert(!b.receiveControl(.3, -.2, "a", 3, "a:3", 1000));
  b.tick(2999, true);
  assert(b.commands.controlValid && b.commands.throttle == .3f && b.commands.steering == -.2f);
  b.tick(3000, true);
  assert(!b.commands.controlValid && b.commands.throttle == 0 && b.commands.steering == 0);
  assert(b.receiveControl(.5, 0, "a", 3, "a:3", 3100)); // não reativar pacote repetido
  assert(!b.receiveControl(.5, 0, "a", 4, "a:4", 3100));
  b.tick(3101, false);
  assert(!b.takeArmRequest(arm) && !b.commands.armRequested);
  assert(!b.commands.controlValid && b.commands.throttle == 0);
  assert(!b.requestArm(true, "a", 5, "a:5"));
  assert(!b.receiveControl(.5, 0, "a", 6, "a:6", UINT32_MAX - 100));
  b.tick(1898, true); assert(b.commands.controlValid);
  b.tick(1899, true); assert(!b.commands.controlValid); // millis wrap-around
  assert(!b.requestArm(false, "b", 7, "b:7")); // desarmar disponível a outro cliente autorizado
  assert(b.receiveControl(.5, 0, "a", 8, "a:8", 1900));
  assert(!b.requestArm(true, "b", 8, "b:8"));
  assert(!b.receiveControl(-.2, .1, "b", 9, "b:9", 1900));
  assert(!rover::recent(1000, 900, false));
  assert(rover::recent(1000, 900, true));
  assert(!rover::recent(3900, 900, true));
  assert(!b.telemetry.px4.valid && std::isnan(b.telemetry.imu.roll));
  std::cout << "Bridge: comandos, sessao, sequencia, neutro, desconexao e wrap-around OK\n";
}
