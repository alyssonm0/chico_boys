#pragma once
#include <stdint.h>

#ifndef ROVERLAB_ENABLE_ACTUATION
#define ROVERLAB_ENABLE_ACTUATION 0
#endif
#ifndef ROVERLAB_CENTERED_THROTTLE
#define ROVERLAB_CENTERED_THROTTLE 0
#endif
#ifndef ROVERLAB_AUX_DRIVE
#define ROVERLAB_AUX_DRIVE 0
#endif

namespace px4config {
// Estes números são GPIOs da ESP32, não pinos numerados da TELEM2.
constexpr int UART = 1, RX = 16, TX = 17;
constexpr uint32_t BAUD = 115200;
constexpr uint8_t SOURCE_SYSTEM = 42;
constexpr uint8_t TARGET_SYSTEM = 0;  // 0 aprende do primeiro HEARTBEAT PX4; fixar para bancada com roteadores.
constexpr bool ACTUATION = ROVERLAB_ENABLE_ACTUATION == 1;
// Escolha do mapeamento dos eixos; independe do tipo informado pelo PX4.
constexpr bool CENTERED_THROTTLE = ROVERLAB_CENTERED_THROTTLE == 1;
constexpr bool AUX_DRIVE = ROVERLAB_AUX_DRIVE == 1;
constexpr float AXIS_LIMIT = 0.30f;  // Limite de comando, não de velocidade.
constexpr float AUX_AXIS_LIMIT = 1.0f;  // Tração e rotação disponíveis no controle de limite do site.
constexpr int THROTTLE_SIGN = 1, STEERING_SIGN = 1;
constexpr uint32_t MANUAL_PERIOD_MS = 50;  // 20 Hz no enlace UART.
constexpr uint32_t PREARM_NEUTRAL_MS = 250;
constexpr uint32_t COMMAND_RESULT_MS = 3000;
static_assert(RX != TX && RX != 23 && TX != 23, "GPIO23 e reservado para o LED do firmware");
static_assert(SOURCE_SYSTEM != 0 && SOURCE_SYSTEM != TARGET_SYSTEM, "IDs MAVLink invalidos");
static_assert(!AUX_DRIVE || (ACTUATION && !CENTERED_THROTTLE), "AUX exige atuacao e acelerador principal minimo");
static_assert(AXIS_LIMIT > 0.f && AXIS_LIMIT <= 1.f, "Limite fora de escala");
static_assert(AUX_AXIS_LIMIT > 0.f && AUX_AXIS_LIMIT <= 1.f, "Limite AUX fora de escala");
static_assert((THROTTLE_SIGN == 1 || THROTTLE_SIGN == -1) &&
              (STEERING_SIGN == 1 || STEERING_SIGN == -1), "Sinais devem ser +1 ou -1");
}
