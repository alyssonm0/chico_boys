#include "../firmware/esp32-diagnostic/src/vehicle_bridge.h"
#include <cassert>
#include <iostream>
int main() {
  rover::VehicleBridge b;
  assert(b.commands.throttle == 0 && !b.commands.armRequested);
  assert(b.receiveControl(.3, -.2, "a", 1, "a:1", 1000, 400));
  assert(!b.requestArm(true, "a", 2, "a:2"));
  rover::ArmRequest arm;
  assert(b.takeArmRequest(arm) && arm.arm && arm.id == "a:2");
  assert(!b.takeArmRequest(arm));
  assert(b.requestArm(true, "a", 2, "a:2")); // duplicado
  assert(b.requestArm(true, "b", 1, "b:1")); // outro operador
  assert(b.receiveControl(.3, -.2, "b", 3, "b:3", 1000, 400));
  assert(b.receiveControl(NAN, 0, "a", 3, "a:3", 1000, 400));
  assert(b.receiveControl(1.1, 0, "a", 3, "a:3", 1000, 400));
  assert(!b.receiveControl(.3, -.2, "a", 3, "a:3", 1000, 300));
  rover::ManualControl control;
  assert(b.takeManualControl(control) && control.valid && control.throttle == .3f && control.steering == -.2f);
  assert(!b.takeManualControl(control));
  b.tick(1299, true); assert(b.commands.controlValid);
  b.tick(1300, true); assert(!b.commands.controlValid);
  assert(b.takeManualControl(control) && !control.valid && control.throttle == 0 && control.steering == 0);
  assert(b.receiveControl(.5, 0, "a", 3, "a:3", 1400, 400)); // não reativar pacote repetido
  assert(!b.receiveControl(.5, 0, "a", 4, "a:4", 1400, 400));
  b.tick(1401, false);
  assert(b.takeArmRequest(arm) && !arm.arm);
  assert(b.takeManualControl(control) && !control.valid && control.throttle == 0);
  assert(!b.requestArm(true, "a", 5, "a:5"));
  assert(!b.receiveControl(.5, 0, "a", 6, "a:6", UINT32_MAX-100, 400));
  b.tick(298, true); assert(b.commands.controlValid);
  b.tick(299, true); assert(!b.commands.controlValid); // millis wrap-around
  assert(!b.requestArm(false, "b", 7, "b:7")); // desarmar disponível a outro cliente autorizado
  assert(b.receiveControl(.5, 0, "a", 8, "a:8", 1500, 400));
  assert(!b.requestArm(true, "b", 8, "b:8"));
  assert(!b.receiveControl(-.2, .1, "b", 9, "b:9", 1500, 400));
  assert(!rover::recent(1000, 900, false));
  assert(rover::recent(1000, 900, true));
  assert(!rover::recent(3900, 900, true));
  assert(!b.telemetry.px4.valid && std::isnan(b.telemetry.imu.roll));
  std::cout << "Bridge: comandos, sessao, sequencia, neutro, desconexao e wrap-around OK\n";
}
