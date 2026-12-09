# Rover Lab — controle web para ESP32 e PX4

Site de operação de um veículo terrestre. O navegador troca mensagens MQTT com a ESP32; a ESP32 valida os comandos e oferece uma ponte para a integração MAVLink com a PX4. A integração MAVLink **ainda precisa ser implementada**. Até lá, Armar representa um pedido recebido pela ESP, não a confirmação de que a PX4 armou.

## Arquitetura

```text
Navegador (site estático na Vercel)
    │ MQTT via WebSocket seguro (WSS)
    ▼
Broker MQTT (EMQX Cloud ou broker local)
    │ MQTT via TLS (ou TCP na bancada)
    ▼
ESP32 ── UART + MAVLink [a implementar] ── PX4 ── veículo
```

A Vercel hospeda apenas o frontend; não mantém a conexão MQTT nem executa o firmware. A página tem Operação (armar, desarmar, joystick e estado), Telemetria (campos recebidos), Conexão MQTT (configuração e ping/pong) e Eventos (registro da sessão).

| Caminho | Responsabilidade |
| --- | --- |
| `src/main.js` | Interface, joystick, estado, ACKs e bloqueios de controle |
| `src/protocol.js` / `src/session.js` | Contrato de mensagens, validações e cliente MQTT do navegador |
| `firmware/esp32-diagnostic/src/main.cpp` | Portal de configuração, Wi-Fi/TLS/MQTT, validação dos comandos, publicação de status/telemetria |
| `firmware/esp32-diagnostic/src/vehicle_bridge.h` | Variáveis compartilhadas, consumo dos comandos e watchdog de movimento |
| `firmware/esp32-diagnostic/src/vehicle_integration.cpp` | **Ponto de entrada para o colega implementar UART e MAVLink**; os hooks estão vazios |
| `scripts/broker.mjs` / `scripts/simulator.mjs` | Broker de bancada e simulador, sem PX4 |
| `docs/MQTT_PROTOCOL.md` / `docs/ESP32_INTEGRATION.md` | Formato das mensagens e guia detalhado da ponte PX4 |

## Rodar e verificar

Requer Node.js 22.12+ e, para os testes C++, `g++`.

```bash
npm install
npm run lab:lan
```

Abre o site em `http://localhost:5173`, o broker local em TCP `1883` e WebSocket `9001`, e o simulador. Para acessar só pelo próprio computador, use `npm run lab`; neste computador também existe `bash dev.sh --lan`. O simulador usa o prefixo `roverlab/simulador` e não representa hardware real.

```bash
npm test
npm run build
```

## ESP32 e broker

O firmware usa PlatformIO, ambiente `esp32dev`, para ESP-WROOM-32. Grave e acompanhe a serial com a porta correspondente à sua placa:

```bash
pio run -d firmware/esp32-diagnostic
pio run -d firmware/esp32-diagnostic -t upload --upload-port /dev/ttyUSB0
pio device monitor --port /dev/ttyUSB0 --baud 115200
```

Se o `pio` do sistema não reconhecer `espressif32`, ative o PlatformIO atualizado (`source ~/.platformio/penv/bin/activate`, se estiver instalado nesse caminho) ou use a extensão PlatformIO IDE. Feche o monitor serial antes de gravar para liberar a porta. Uma gravação normal preserva as credenciais salvas na NVS; apagar toda a flash exige configurar novamente.

No primeiro boot, a placa anuncia uma rede `RoverLab-XXXX`; a senha e o endereço `http://192.168.4.1` aparecem na serial. Configure Wi-Fi **2,4 GHz**, broker, prefixo e credenciais MQTT. Para reabrir o portal, envie `SETUP` seguido de Enter pela serial. O portal também reaparece após 45 segundos sem conexão. Credenciais ficam na NVS da ESP; a senha inserida no site fica só na memória da sessão do navegador.

| Ambiente | Na ESP32 | No site |
| --- | --- | --- |
| Bancada local | IP do computador, TCP `1883`, sem TLS | `ws://localhost:9001/mqtt` no próprio computador; use o IP do computador se abrir de outro dispositivo |
| Vercel + EMQX Serverless | Domínio `*.emqxsl.com`, TLS `8883` | `wss://DOMINIO:8084/mqtt` |

Nos dois lados, use o **mesmo prefixo**, por exemplo `roverlab/esp32-01`, e credenciais MQTT autorizadas para os tópicos. O domínio da ESP é informado sem `wss://`, porta ou `/mqtt`. O modo TLS valida a CA e o nome do servidor; o relógio da placa sincroniza por NTP. `MQTT_CONNECTED tls=verified` na serial confirma a conexão TLS/MQTT. O site mostra o estado do broker separado do heartbeat da ESP; ping/pong testa o caminho completo. No modo remoto, configure permissões de tópico (ACL) e não use credenciais administrativas no navegador.

## Comandos, taxas e segurança

Os tópicos ficam sob o prefixo configurado: site → ESP `/command` (`arm`, `disarm`), `/control` (`manual_control`) e `/diagnostics/ping`; ESP → site `/ack`, `/status`, `/telemetry` e `/diagnostics/pong`. Mensagens são JSON v1, QoS 0, sem `retain` ou fila de comandos offline. Veja exemplos e validações em [docs/MQTT_PROTOCOL.md](docs/MQTT_PROTOCOL.md).

Para respeitar o limite de **10 publicações/s por cliente** do [EMQX Serverless](https://docs.emqx.com/en/cloud/latest/create/restriction.html), o site envia joystick a cada **150 ms** (≈6,7/s) enquanto acionado. A ESP publica `/status` a cada **500 ms** (2/s) e `/telemetry` a cada **500 ms** (2/s), deixando margem para ACK e pong. O simulador local tem sua própria frequência. Uma conexão de internet instável ainda pode atrasar ou perder comandos; QoS 0 não garante entrega.

Armar e desarmar recebem ACK de validação da ESP e confirmação no status. **ACK `esp_received` não confirma ação da PX4.** Sem status recente, o site bloqueia armar e movimentar, mas ainda permite **solicitar desarme enquanto o broker estiver conectado**; sem ACK/status, o resultado continua desconhecido. Quando o broker desconecta, o site não pode entregar o desarme. O botão Parar solicita neutro, mas não é uma parada de emergência independente.

O pacote do joystick tem validade máxima de **400 ms** para ser aceito. Desde a ponte 0.9, os eixos do comando aceito valem por até **2 s após a recepção** e são substituídos pelo próximo comando válido. O watchdog da ESP zera os eixos ao vencer esse prazo, ao desarmar ou quando a conexão da ESP cai. O movimento depende de heartbeat recente da PX4, estado armado e autorização da sessão. Antes de acionar motores, teste o failsafe na PX4 e um meio físico de parada/desarme independente da internet e do site.

## Integração MAVLink/PX4

O colega deve implementar `setupVehicleIntegration()` e `loopVehicleIntegration()` em [`vehicle_integration.cpp`](firmware/esp32-diagnostic/src/vehicle_integration.cpp). `main.cpp` já recebe/valida MQTT e publica os dados preenchidos pela integração; não é necessário alterar o protocolo do site para começar. A instância global compartilhada é `vehicle`, definida em `main.cpp` e declarada em `vehicle_bridge.h`.

**Entrada do site, atualizada após validação MQTT:**

| Variável em `vehicle.commands` | Conteúdo |
| --- | --- |
| `armRequested` | `true` = pedido de armar; `false` = pedido de desarmar. Não é o estado real da PX4 |
| `armRequestPending`, `armCommandId` | Indicam pedido novo e seu ID |
| `throttle` | Tração normalizada: −1 ré, 0 neutro, +1 frente |
| `steering` | Direção normalizada: −1 esquerda, 0 centro, +1 direita |
| `controlValid`, `controlPending` | Indicam se o último joystick ainda vale e se há atualização a consumir |
| `lastControlReceivedMs`, `lastControlId` | Instante local (`millis()`) e ID do último controle aceito |
| `sessionId` | Sessão autorizada a enviar o joystick depois de armar |

Consuma as mudanças com `vehicle.takeArmRequest(request)` e `vehicle.takeManualControl(control)` no loop, em vez de copiar os campos para outra fila. `control.valid == false` pede **neutro** à PX4. Se a PX4 exigir setpoints periódicos, reenvie apenas o estado *atual* da ponte; nunca mantenha o último movimento após o watchdog zerá-lo. O mapeamento de `throttle`/`steering` para mensagens MAVLink, escala, modo de operação, UART e pinos dependem da controladora e devem ser definidos/testados pelo colega. GPIO 23 está reservado ao indicador do pedido de armar.

**Saída da PX4, ainda sem parser implementado:** o código MAVLink deve preencher `vehicle.telemetry` com amostras reais. Depois de atualizar cada grupo, defina `grupo.updatedMs = millis()` e `grupo.valid = true`; campos não recebidos devem continuar ausentes. Cada grupo vence após 3 segundos.

| Grupo | Campos e unidades |
| --- | --- |
| `vehicle.telemetry.px4` | `armed` (booleano do estado **real** da PX4) |
| `vehicle.telemetry.imu` | `roll`, `pitch`, `yaw` (graus); `ax`, `ay`, `az` (m/s²); `gx`, `gy`, `gz` (rad/s) |
| `vehicle.telemetry.gps` | `lat`, `lon` (graus decimais), `satellites`, `fix` |
| `vehicle.telemetry.battery` | `percent` (%), `voltage` (V), `current` (A) |
| `vehicle.telemetry.motion` | `speed` (m/s) |

Por exemplo, após receber um heartbeat MAVLink válido da PX4, atualize `vehicle.telemetry.px4.armed`, `updatedMs` e `valid`. O site só mostrará “PX4 armada” com essa informação recente; até lá, `armed` permanece desconhecido. Não há receptor MAVLink nem valores de IMU/GPS inventados no firmware atual. O passo a passo e o contrato de cada estrutura estão em [docs/ESP32_INTEGRATION.md](docs/ESP32_INTEGRATION.md).

## Publicar o site

O projeto Vercel existente é [chico-boys.vercel.app](https://chico-boys.vercel.app). Após validar o build, publique o frontend com o CLI autenticado:

```bash
npx vercel deploy --prod --scope alyssonm0s-projects
```

O projeto está vinculado ao repositório GitHub `alyssonm0/chico_boys`; enviar um commit ao branch configurado também pode atualizar o site. **Publicar o site não atualiza a ESP32:** mudanças em `firmware/` exigem nova gravação. O broker EMQX continua sendo um serviço separado da Vercel.
