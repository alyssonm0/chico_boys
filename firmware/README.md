# Rover Lab — firmware ESP32 ↔ PX4

Esta pasta contém o firmware da ponte 1.0. Guarde uma cópia
de alterações locais, se houver, e substitua apenas essa pasta na raiz de
`chico_boys`. O site, o broker, os tópicos e o JSON MQTT v1 continuam iguais.
Uma gravação normal preserva os dados do portal que estão na ESP32.

## 1. Conferir a FCU e a conexão

1. Consulte a pinagem do carrier usado com a FCU, inclusive no caso da
   ARKV6X. A ordem dos pinos da Pixhawk anterior não serve de referência
   para outro modelo. Mantenha o airframe e as calibrações no PX4.
2. Em `firmware/esp32-diagnostic/src/px4_config.h`, confira UART, GPIOs e baud.
   Os padrões são UART1, RX **GPIO16**, TX **GPIO17**, **115200**, 8N1, sem
   controle de fluxo. O GPIO23 é usado pelo LED. Os GPIOs são números da ESP,
   não da TELEM2.
3. Com as placas desligadas, remova o jumper de loopback. Para uma TELEM2 com
   nível UART de **3,3 V**, ligue **TX da FCU → RX da ESP**, **RX da FCU ← TX
   da ESP** e **GND comum**. Alimente cada placa pela entrada apropriada;
   neste teste deixe o pino de alimentação da TELEM2 isolado. Se o nível
   elétrico não for compatível, adapte antes de ligar.
4. No QGroundControl, reserve a TELEM2 para **uma** instância MAVLink. Exemplo
   se usar a instância 1: `MAV_1_CONFIG = TELEM 2`,
   `SER_TEL2_BAUD = 115200`, `MAV_1_MODE = Normal`,
   `MAV_1_FLOW_CTRL = Force off` (se disponível). Use MAVLink 2 para o
   enlace e reinicie o PX4 após alterar a porta. Verifique `mavlink status`
   no console do QGC; o caminho interno do dispositivo depende da FCU.

## 2. Gravar e testar telemetria

A partir da raiz do repositório:

```sh
pio run -d firmware/esp32-diagnostic -e esp32dev
pio run -d firmware/esp32-diagnostic -e esp32dev -t upload --upload-port /dev/ttyUSB0
pio device monitor --port /dev/ttyUSB0 --baud 115200
```

Ajuste a porta USB e feche o monitor antes de gravar. `esp32dev` é o perfil
padrão de telemetria: transmite o heartbeat da ESP e solicita streams,
com armamento e joystick desabilitados. A biblioteca MAVLink vem incluída;
PlatformIO baixa as dependências ArduinoJson e PubSubClient já usadas no
projeto. Configure Wi-Fi e MQTT pelo portal existente (`SETUP` + Enter na
serial). Em bancada, use `npm run lab:lan` na raiz do repositório, o IP do
computador e porta 1883 na ESP, e `ws://localhost:9001/mqtt` no navegador
do computador. Use o mesmo prefixo nos dois (ex.: `roverlab/esp32-01`),
diferente de `roverlab/simulador`. Para o site HTTPS/Vercel, use o broker
TLS/WSS conforme a configuração original.

No serial, espere `PX4_LINK_UP`. Se `PX4_DIAG` mostrar bytes zerados,
verifique TX/RX/GND e a associação MAVLink da TELEM2. Se há bytes mas nenhum
quadro, confira baud e sinais. Se há quadros sem heartbeat, confira a
origem PX4 e o ID. Por padrão, o primeiro heartbeat de autopiloto PX4 fixa
o alvo até o reinício; configure `TARGET_SYSTEM` se houver mais de um
autopiloto no enlace. A ESP usa system ID 42, diferente do PX4.

No site confira **Integração PX4: Conectado** e incline a placa para
ver roll e pitch variarem. A origem dos dados no painel é:

| Dados | MAVLink recebido |
| --- | --- |
| Estado armado/desarmado | `HEARTBEAT` do autopiloto |
| Roll, pitch, yaw em graus | `ATTITUDE`, originalmente em radianos |
| Aceleração em m/s², giro em rad/s | `HIGHRES_IMU`, em eixos de corpo do PX4 |
| Coordenadas, satélites e fix | `GPS_RAW_INT` |
| Tensão em V, corrente em A e carga em % | `BATTERY_STATUS`, bateria ID 0 |
| Velocidade em m/s | `VFR_HUD.groundspeed` |

A ESP solicita os streams no enlace UART e publica os snapshots MQTT a
2 Hz. Campos indisponíveis ou vencidos são omitidos. A atitude, o acelerômetro
e o giroscópio vencem separadamente. A telemetria que chegar depende dos
sensores, do estimador, da versão do PX4 e de quais streams estão disponíveis.

## 3. Escolher o mapeamento e gravar

Os perfis de controle aceitam **o mesmo conjunto de tipos de veículo**.
O firmware usa o `HEARTBEAT` para identificar o PX4 e ler o estado de
armamento. Ele não filtra pelo tipo de veículo, modo ou estado de pouso.
Cada perfil define o mapeamento dos eixos e o significado do repouso.

| Perfil PlatformIO | Mapeamento MAVLink | Uso no projeto |
| --- | --- | --- |
| `esp32dev-control` | Centro e para baixo: `z=0`; para cima: acelera. | Demonstração com airframe de quadcopter em bancada **sem hélices**. |
| `esp32dev-control-centered` | Centro: `z=500`; acima: tração positiva; abaixo: tração negativa. | Mesmo mapeamento bidirecional do rover anterior. |
| `esp32dev-control-aux` | Vertical em `aux1`, horizontal em `aux2`, ambos com zero no centro. | Duas saídas PWM de tração e rotação mapeadas no PX4. |
| `esp32dev` | Sem joystick nem armamento. | Teste inicial da telemetria. |

Exemplo de gravação para a demonstração com quadcopter:

```sh
pio run -d firmware/esp32-diagnostic -e esp32dev-control -t upload --upload-port /dev/ttyUSB0
pio device monitor --port /dev/ttyUSB0 --baud 115200 --eol LF
```

Para manter frente e ré, troque `esp32dev-control` por
`esp32dev-control-centered`. Os nomes antigos `esp32dev-quad-bench` e
`esp32dev-rover` continuam como aliases, respectivamente. Nos perfis com
acelerador em `z`, o eixo horizontal vira `MANUAL_CONTROL.y` (roll no PX4); `x` (pitch) e
`r` (yaw) ficam em zero. O site continua com dois eixos: isso demonstra a
troca de comandos com o quadcopter em bancada e não fornece controle completo
de voo. Nesses perfis a ponte limita os dois eixos a ±0,30 e envia até 20 Hz no UART.
O limite se aplica aos eixos, não à velocidade nem à potência dos motores.
Se necessário, ajuste os sinais em `px4_config.h` e valide as saídas na FCU.

Para a instalação com tração no PWM 1 e rotação no PWM 2, grave o perfil
`esp32dev-control-aux` e confira `profile=aux_drive` na serial. Use MAVLink 2.
No PX4 1.17, associe a saída física 1 à função `RC AUX 1` (407) e a saída 2
à função `RC AUX 2` (408). Configure em ambas `Disarmed` e `Failsafe` em
1500 µs para os ESCs desta instalação e escolha limites `Min` e `Max`
simétricos em torno desse neutro dentro da faixa confirmada dos ESCs.
Use `COM_PREARM_MODE=0` para manter essas saídas inativas até o armamento.
Valide com os motores sem alimentação. Em `listener manual_control_setpoint`,
o movimento vertical deve variar apenas `aux1` e o horizontal apenas `aux2`.
No repouso espere zero nos dois AUX e 1500 µs nas duas saídas PWM em
`listener actuator_outputs`. O acelerador principal fica no mínimo para o
armamento, e os campos `aux3` a `aux6` ficam desabilitados neste perfil.
Os canais de tração AUX 1 e de rotação AUX 2 aceitam até 100% conforme o
controle **Limite de comando** do site, que inicia em 30%. Teste a saída
PWM com aumentos graduais e confira o retorno ao neutro.

## 4. Validar pelo site e pelo QGroundControl

1. Retire as hélices e impeça os atuadores de moverem o veículo durante
   o teste. No QGroundControl, confira se o PX4 aceita o controle manual
   via MAVLink (veja `COM_RC_IN_MODE` na sua versão) e está em um modo
   que use essa entrada. Evite um segundo joystick MAVLink disputando
   a entrada durante o teste e confira a ação de perda de controle da FCU.
2. No monitor, confirme `ROVERLAB_BRIDGE_READY firmware=1.0`,
   `PX4_LINK_UP` e `MQTT_CONNECTED`. Se o site ainda acusar controle
   indisponível, confira o perfil em `PX4_UART` e digite `TIME` na serial
   para ver se o relógio está pronto (`ready=1`). Se aparecer
   `link=no_heartbeat`, volte ao passo 1 da seção de conexão.
3. No site, habilite a sessão e clique **Armar**. A ESP envia neutro e
   solicita Stabilized. No serial, procure `PX4_MODE_TX`, `PX4_MODE_ACK`
   e `PX4_MODE_CONFIRMED`. Após o ACK aceito e um novo heartbeat em
   Stabilized, a ponte envia o pedido normal `MAV_CMD_COMPONENT_ARM_DISARM`,
   sem forçar a ação. Confirme `PX4_COMMAND_TX`, `PX4_ACK` e
   `PX4_COMMAND_RESULT ... result=confirmed_by_heartbeat`. `stabilized_rejected`
   e `stabilized_timeout` encerram a tentativa antes do armamento. O
   `esp_received` do MQTT confirma recebimento na ESP32. Verifique recusas
   e avisos de pré-armamento no QGC.
4. Depois do ACK aceito e do heartbeat confirmando que armou, mova o
   joystick da mesma sessão. No console MAVLink do QGC, use
   `listener manual_control_setpoint` para observar os campos disponíveis
   na sua versão do PX4. Confira o repouso, o eixo lateral e o acelerador.
   Clique **Desarmar** ao final e confirme a mudança de estado no painel
   ou no QGC.

O MQTT descarta comandos do joystick que chegam após o TTL de até 400 ms.
A ESP mantém os eixos de um comando aceito por até 2 s após o recebimento.
O próximo comando válido, inclusive o repouso ao soltar, substitui os eixos.
Se o repouso se perder, o último movimento pode durar até o fim dos 2 s.
Ao expirar um movimento, a ESP suspende os setpoints até receber outro comando
válido. Na tração bidirecional ela tenta enviar um quadro em neutro antes de
suspender. Perder MQTT ou heartbeat revoga a sessão e a ponte não envia
desarme automático nem rearma na reconexão. A UART roda em tarefa própria.
Se a tarefa de rede ficar sem progredir
por 750 ms, a ESP também revoga a sessão. A reação física depende do
failsafe no PX4. Com o broker ainda
conectado e o joystick já em repouso, o site atual não permite à ESP
distinguir o navegador ocioso de um navegador que fechou. Valide esse
comportamento na bancada antes de qualquer uso com atuadores.

Para investigar queda em repouso, arme sem tocar no joystick e acompanhe
`PX4_DIAG`: `manual=idle` com `manual_tx` aumentando indica que a ESP
continua enfileirando quadros na UART. `max_tx_gap_ms` é o maior intervalo
entre envios consecutivos no período do diagnóstico. Para confirmar chegada,
compare com `timestamp_sample` de `manual_control_input` no PX4. Se parar:

- `CONTROL_RESET reason=network_stalled`: o loop de rede não progrediu no prazo.
- `CONTROL_RESET reason=connection_lost`: Wi-Fi ou MQTT foi dado como desconectado.
- `PX4_LINK_LOST`: a ESP deixou de receber heartbeat recente do PX4.
- `PX4_CONTROL_RELEASED reason=px4_disarmed`: o heartbeat informou que o PX4 já desarmou. Isso também pode acontecer em bancada por desarme automático pré-decolagem.
- `PX4_MANUAL_SUSPENDED reason=joystick_expired`: o último movimento venceu sem substituição; não deve aparecer se você armou e deixou o joystick intocado.

## Código e testes

- `src/main.cpp`: portal, MQTT, validação e tarefas de UART e rede.
- `src/vehicle_bridge.h`: sessão, sequência, prazos e telemetria.
- `src/vehicle_integration.cpp`: UART, parser, eixos, comandos e ACK.
- `src/px4_config.h`: GPIOs, baud, IDs, limites e intervalo dos eixos.
- `lib/MAVLink/`: headers do dialeto common, com standard e minimal.
- `sh firmware/esp32-diagnostic/host-tests/run.sh`: testa quadros MAVLink
  e confirma a mesma lógica para rover, quadcopter e asa fixa nos dois
  mapeamentos, além de telemetria, ACK, expiração e repouso durante uma pausa de rede simulada.

Referências: [portas MAVLink](https://docs.px4.io/main/en/peripherals/mavlink_peripherals),
[controle manual](https://docs.px4.io/main/en/config/manual_control),
[failsafe do PX4](https://docs.px4.io/main/en/config/safety) e
[mensagens MAVLink](https://mavlink.io/en/messages/common.html).
