# Integração ESP32 ↔ PX4: guia para o colega

A recepção de telemetria e o envio MAVLink **não estão implementados**. O arquivo `firmware/esp32-diagnostic/src/vehicle_integration.cpp` contém apenas hooks vazios e exemplos comentados. Não há leitura UART nem sensores fictícios na ESP.

## Onde trabalhar

| Arquivo | Responsabilidade |
| --- | --- |
| `src/vehicle_integration.cpp` | **Implemente aqui** a UART e MAVLink em `setupVehicleIntegration()` / `loopVehicleIntegration()` |
| `src/vehicle_bridge.h` | Estruturas públicas, consumo de comandos e timeout local |
| `src/main.cpp` | MQTT, portal Wi-Fi, validação de mensagens e publicação para o site |

Os caminhos `src/` desta seção são relativos a `firmware/esp32-diagnostic/`.

## Comandos do site: onde ficam?

Sim: são variáveis atualizadas pelo callback MQTT após validar tipo, relógio, TTL, sequência, sessão e valores. A instância global é **`vehicle`**.

| Variável | Significado |
| --- | --- |
| `vehicle.commands.armRequested` | Último pedido: `true` armar, `false` desarmar. Não é o estado real da PX4 |
| `vehicle.commands.armCommandId` | Identificador do pedido de arm/disarm |
| `vehicle.commands.throttle` | Tração normalizada: −1 ré, 0 neutro, +1 frente |
| `vehicle.commands.steering` | Direção normalizada: −1 esquerda, 0 centro, +1 direita |
| `vehicle.commands.controlValid` | Se `false`, transmitir neutro; nunca repetir um setpoint antigo |
| `vehicle.commands.lastControlId` | Identificador do último joystick aceito |
| `vehicle.commands.lastControlReceivedMs` | Instante de recepção em `millis()`; não é Unix |
| `vehicle.commands.sessionId` | Sessão que armou e pode enviar joystick |

Preferencialmente use os métodos que entregam cada atualização uma vez:

```cpp
rover::ArmRequest request;
if (vehicle.takeArmRequest(request)) {
  // Traduzir request.arm para a solicitação MAVLink apropriada.
  // Guardar request.id caso precise correlacionar o resultado da controladora.
}
rover::ManualControl control;
if (vehicle.takeManualControl(control)) {
  // Mapear control.throttle / control.steering para o modo PX4 escolhido.
  // control.valid == false traz zeros: enviar também esse neutro à PX4.
}
```

É uma caixa com o **último valor**, não uma fila: comandos intermediários podem ser substituídos antes do consumo. Isso evita reproduzir movimento atrasado. Se a PX4 exigir envio periódico, leia o estado atual; não copie um comando e continue transmitindo-o depois do timeout. O mapeamento MAVLink, escala, modo de operação e failsafe da PX4 ficam com o responsável pela integração.

O site envia joystick a cerca de 6,7 Hz (intervalo de 150 ms) durante o acionamento e neutro ao soltar, perder foco ou trocar de tela. A ponte 0.9 usa o TTL de até 400 ms para aceitar o pacote e mantém os eixos aceitos por até 2 s após a recepção. O firmware zera os eixos ao desarmar, detectar desconexão ou vencer esse prazo. O hook de integração roda mesmo sem MQTT. Não coloque esperas bloqueantes nesse hook. Falha de UART/ESP também precisa ser tratada pelo failsafe da própria PX4.

O GPIO 23 acompanha `armRequested`: armar liga, desarmar/desconexão/configuração apagam. Ele é apenas um indicador do pedido. O timeout do joystick zera os eixos, mas não modifica o pedido de armar.

## Telemetria: apenas preparada para receber

Seu parser futuro preenche **`vehicle.telemetry`**. A publicação MQTT já sabe ler estas estruturas; nenhum campo PX4 é preenchido hoje.

| Grupo | Campos | Unidades |
| --- | --- | --- |
| `vehicle.telemetry.px4` | `armed` | booleano, somente do estado real da PX4 |
| `vehicle.telemetry.imu` | `roll`, `pitch`, `yaw`; `ax`, `ay`, `az`; `gx`, `gy`, `gz` | graus; m/s²; rad/s |
| `vehicle.telemetry.gps` | `lat`, `lon`, `satellites`, `fix` | graus decimais; contagem; texto |
| `vehicle.telemetry.battery` | `percent`, `voltage`, `current` | %, V, A |
| `vehicle.telemetry.motion` | `speed` | m/s |

Depois de preencher um grupo com uma amostra real, atualize `grupo.updatedMs = millis()` e `grupo.valid = true`. Os números começam em `NAN` e são omitidos do JSON até existirem. Cada grupo vence após 3 segundos; atualizar GPS não renova IMU. Ao agregar mensagens diferentes em um mesmo grupo, mantenha uma amostra coerente ou limpe para `NAN` os campos que não foram renovados. Converta unidades explicitamente e documente o referencial dos eixos.

Exemplo **comentado, para quando implementar o parser**, não código em execução:

```cpp
// auto& gps = vehicle.telemetry.gps;
// gps.lat = latitudeEmGraus;
// gps.lon = longitudeEmGraus;
// gps.satellites = numeroSatelites;
// gps.fix = descricaoDoFix;
// gps.updatedMs = millis(); gps.valid = true;
```

`main.cpp` publica automaticamente esses campos em `/telemetry` a 2 Hz; `/status` também sai a 2 Hz. Publicações de ACK, pong e mudanças de estado são adicionais. Os nomes JSON são os do [contrato MQTT](MQTT_PROTOCOL.md). O site mostra `—` para campos ausentes. RSSI, uptime e memória da ESP continuam disponíveis como antes.

## Confirmação de comandos

`/ack` com `stage: "esp_received"` significa **pedido validado e armazenado na ESP**. Não representa ACK MAVLink nem sucesso da ação física. `/status.arm_requested` mostra a intenção; `/status.armed` permanece `null` até seu código alimentar `vehicle.telemetry.px4` com um heartbeat real. O site mostra esses estados separadamente.

Sem PX4, o joystick pode transmitir e verificar os eixos recebidos na ESP. Após a primeira amostra real da PX4, `px4_required` permanece ativo durante esse boot: a interface e o receptor exigem estado conectado e armado para aceitar movimento. A perda do heartbeat não volta ao modo sem PX4. Outra sessão não pode tomar o joystick enquanto houver um pedido ativo; qualquer cliente MQTT autorizado a comandar pode pedir desarmar, permitindo transferência explícita.

Tudo roda no loop principal. Se usar tarefas FreeRTOS, use mutex/fila e evite concorrência direta nessas variáveis. A aplicação não define pinos da UART, modo PX4 ou mensagens MAVLink porque isso depende da controladora e do rover.
