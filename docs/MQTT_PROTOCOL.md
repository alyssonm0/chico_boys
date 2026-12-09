# Contrato MQTT v1

JSON UTF-8, `v: 1`, MQTT 3.1.1, QoS 0, `retain: false`, sessão limpa, sem fila offline. Prefixo real: `roverlab/esp32-01`; simulador: `roverlab/simulador`.

| Sufixo | Origem | Conteúdo |
| --- | --- | --- |
| `/command` | Site | `arm` / `disarm` |
| `/control` | Site | `manual_control`, cerca de 6,7 Hz durante movimento |
| `/ack` | ESP | Recepção ou rejeição de pedido identificado |
| `/status` | ESP | Heartbeat e estado da ponte a 2 Hz |
| `/telemetry` | ESP | Snapshot dos campos disponíveis a 2 Hz |
| `/diagnostics/ping` | Site | Ping com `id` |
| `/diagnostics/pong` | ESP | Pong com o mesmo `id` |

## Armar/desarmar

```json
{"v":1,"type":"arm","id":"sessao:2","session_id":"sessao","seq":2,"sent_at":1700000000100,"ttl_ms":2000}
```

Para desarmar use `type: "disarm"` e uma nova sequência. `sent_at` é Unix em ms; os horários nos exemplos são ilustrativos e precisam ser gerados no momento do envio.

```json
{"v":1,"id":"sessao:2","simulated":false,"result":"accepted","stage":"esp_received"}
```

Esse ACK confirma validação e armazenamento na ESP. **Não confirma execução na PX4**. Em rejeição, `result: "rejected"` e `reason` explicam o motivo. O site correlaciona ACK e `last_command_id` no status e espera até 4 s. Se o status ficar indisponível, o navegador ainda permite solicitar desarme enquanto sua sessão MQTT com o broker estiver conectada; sem nova confirmação, o resultado é desconhecido.

## Joystick

```json
{"v":1,"type":"manual_control","id":"sessao:3","session_id":"sessao","seq":3,"sent_at":1700000000200,"ttl_ms":400,"throttle":0.3,"steering":-0.2}
```

`throttle`: −1 ré a +1 frente. `steering`: −1 esquerda a +1 direita. Não são velocidades nem valores MAVLink. O site limita inicialmente a 30%, normaliza diagonais e aplica zona morta de 0,08. Envia enquanto acionado, e neutro ao soltar, perder foco ou trocar de tela. O firmware assina `/control` e atualiza `vehicle.commands`.

Validações em ambos os transportes (local e TLS): relógio sincronizado, TTL positivo até 2000 ms para arm/disarm ou 400 ms para controle, timestamp não vencido e no máximo 1 s no futuro, sequência crescente, sessão e eixos válidos. O firmware publica `clock_unix_ms` no status para o site corrigir a diferença entre o relógio do navegador e o da ESP sem ampliar o TTL. A ESP mantém sequência das últimas 8 sessões em RAM; reinício limpa esse histórico. O MQTT deve usar ACLs e nunca reter comandos: PubSubClient não expõe o bit retain ao callback, então a validade temporal também limita mensagens retidas, mas não substitui a política do broker.

A sessão que arma é a dona do joystick. Outra sessão é rejeitada enquanto houver pedido ativo de armar. Desarmar é permitido a qualquer cliente autorizado e zera os eixos. Cada comando precisa de uma sequência nova. No firmware 0.9, a ESP mantém o último joystick aceito por até 2 s a partir do recebimento, medidos com `millis()`. O TTL de até 400 ms vale para a aceitação do pacote MQTT. O comando seguinte aceito substitui o anterior, inclusive ao soltar o joystick. Ao expirar um movimento sem substituição, a ESP zera os eixos e suspende o envio, com tentativa de enviar neutro antes da suspensão nos perfis bidirecionais. Configure também o failsafe na PX4.

## Status

```json
{"v":1,"online":true,"simulated":false,"control_mode":"bridge","armed":null,"px4_connected":false,"arm_requested":true,"operator_session":"sessao","last_command_id":"sessao:2","last_control_id":"sessao:3","received_throttle":0.3,"received_steering":-0.2,"control_valid":true,"capabilities":["diagnostics","arm","manual_control"]}
```

`arm_requested` é a intenção recebida. `armed` é o estado real informado pela integração; fica `null` enquanto desconhecido ou vencido. `px4_connected` depende de amostra real e recente. O firmware 0.4 não implementa essa recepção: veja [ESP32_INTEGRATION.md](ESP32_INTEGRATION.md).

Sem PX4, a interface permite testar o transporte do joystick à ESP e identifica que aguarda a PX4. Após a primeira amostra da PX4, `px4_required: true` exige confirmação recente de conexão e armado, inclusive depois de uma perda de heartbeat. Capacidades de controle ficam indisponíveis durante configuração ou enquanto o relógio não sincronizar. Heartbeat perdido por 3,5 s bloqueia a interface. O site ignora snapshots retidos. Last Will avisa offline; o timeout cobre atrasos na detecção.

## Telemetria preparada

Nenhum receptor MAVLink foi implementado. Campos PX4 ficam ausentes até o colega preencher `vehicle.telemetry`. Cada grupo tem validade de 3 s e só envia números finitos. O frontend trata cada mensagem como snapshot e nunca preenche lacunas com valores antigos; sem mensagem por 3,5 s esvazia os indicadores.

| Campos JSON | Unidade |
| --- | --- |
| `speed` | m/s |
| `battery_pct`, `battery_v`, `current_a` | %, V, A |
| `roll`, `pitch`, `yaw` | graus |
| `ax`, `ay`, `az` | m/s² |
| `gx`, `gy`, `gz` | rad/s |
| `lat`, `lon`, `satellites`, `gps_fix` | graus decimais, contagem, descrição |
| `wifi_rssi`, `uptime_s`, `free_heap` | dBm, s, bytes (medidos na ESP) |

## Conexão e diagnóstico

ESP: domínio simples EMQX + TLS porta 8883. Navegador: `wss://DOMINIO:8084/mqtt`. Mesmo prefixo e credenciais autorizadas nos dois lados. CA oficial embutida, validação do certificado e relógio NTP. Credenciais ficam na NVS; senha do site fica somente na sessão. Broker local TCP 1883 e WS 9001 serve desenvolvimento, sem autenticação por padrão.

Ping usa envelope `type: "ping"`; pong devolve `v`, `id`, `simulated`, `uptime_ms`. O site mede RTT e espera até 3 s. Ping não altera comandos nem exige sincronização de relógio. No EMQX Serverless, o limite de 10 publicações/s por cliente exige margem para ACK/pong: joystick a cada 150 ms, status e telemetria a cada 500 ms.
