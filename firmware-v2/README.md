# Firmware v2 do nó sensor (ESP32)

Firmware do nó sensor, em PlatformIO, com a lógica pura separada do hardware e
testada no PC. Também abre direto na IDE do Arduino.

- **PMS5003ST** via UART2 (RX = GPIO18, TX = GPIO19), 9600 8N1, quadros de 40 bytes,
  lidos byte a byte por um parser que se ressincroniza depois de qualquer quadro
  inválido. Se nenhum quadro válido chegar em 5 s, o serial mostra um aviso a cada
  5 s, dizendo se nenhum byte chega (alimentação/fiação) ou se os bytes chegam sem
  formar quadros (falha de comunicação ou ruído), com contadores de bytes, quadros e erros.
  Depois de 30 s sem quadro válido (`kPmsStaleMs`), os campos do PMS são
  publicados como `null` em vez de repetir a última leitura (assim, uma falha do
  sensor não gera valores congelados que pareceriam ar estável).
- **SGP41** via I2C (SDA = GPIO21, SCL = GPIO22), 1 Hz, com compensação de T/UR pelo PMS.
- **Wi-Fi + MQTT** (esp-mqtt do core): JSON em `<prefixo>/<id>/state` a cada 10 s
  exatos e status `online`/`offline` (LWT) em `<prefixo>/<id>/status`. O `<id>` é
  `esp32-` + os 3 últimos bytes do MAC Wi-Fi, lido do chip com `esp_read_mac()`.
- **IQAr** (Resolução CONAMA nº 506/2024): o maior índice entre MP2,5 e MP10, com
  as faixas do Quadro 1 da orientação técnica do MMA
  ["Índice de qualidade do ar (IQAr)"](https://www.gov.br/mma/pt-br/assuntos/meio-ambiente-urbano-recursos-hidricos-qualidade-ambiental/qualidade-do-ar/indice-de-qualidade-do-ar-iqar/orientacao-tecnica-indice-de-qualidade-do-ar-jan-25.pdf) (jan/2025).

## Organização

```
firmware-v2/
  firmware-v2.ino        # vazio: só para a IDE do Arduino abrir a pasta como sketch
  platformio.ini         # ambientes esp32dev (placa) e native (testes no PC)
  src/
    main.cpp             # ponte com o hardware: UART, I2C, Wi-Fi, MQTT, serial
    config.h             # ÚNICO lugar com pinos, intervalos e parâmetros
    secrets.h            # credenciais (ignorado pelo git; modelo: secrets.example.h)
    core/                # lógica pura, sem Arduino.h, testada no PC
      pms5003st.h/.cpp   # parser do quadro (validado no hardware)
      iqar.h/.cpp        # IQAr
      publish_timer.h/.cpp  # cadência exata de envio
      payload.h/.cpp     # JSON do tópico state (contrato com o backend)
      deadband.h/.cpp    # processamento de borda: EMA + banda morta + histerese + heartbeat
      swinging_door.h/.cpp  # processamento de borda: Swinging Door Trending (SDT)
  test/                  # testes Unity, um por módulo de core/ (+ cenário de impressão)
  tools/
    serial-monitor.sh/.ps1  # monitor serial no WSL2, pela COM do Windows (sem linhas duplicadas)
    simulador/           # simulação do deadband e do SDT sobre as leituras gravadas
```

A separação é proposital: tudo o que é lógica pura (parser, IQAr, cadência,
JSON e, depois, o processamento de borda) fica em `src/core/`, sem incluir
`Arduino.h`, e é testado no PC. O `main.cpp` só faz a ponte com o hardware.

## Como usar

### PlatformIO

```bash
cp src/secrets.example.h src/secrets.h   # e preencha
pio run                    # compila para o ESP32
pio test -e native         # roda os testes no PC
pio run -t upload          # grava na placa
tools/serial-monitor.sh                  # monitor serial (115200), até Ctrl+C
tools/serial-monitor.sh 120 captura.log  # captura de 120 s salva em arquivo
```

Um teste só: `pio test -e native -f test_iqar` (nome da pasta em `test/`).

### IDE do Arduino

Abra `firmware-v2/firmware-v2.ino` (Arquivo > Abrir). O `.ino` fica vazio: a IDE
compila também a pasta `src/`, onde estão o `setup()` e o `loop()`. Não é mais
preciso copiar o código para outro sketch. Bibliotecas, pelo Gerenciador de
Bibliotecas: **Adafruit SGP41** e **Sensirion Gas Index Algorithm**. A placa é a
"ESP32 Dev Module", com o núcleo Arduino-ESP32 3.x.

## Testes (`pio test -e native`)

| Pasta | O que cobre |
|---|---|
| `test_pms5003st` | decodificação de todos os campos, checksum, ressincronização depois de lixo, quadro truncado, cabeçalho falso e comprimento de outro modelo (13 testes) |
| `test_iqar` | exemplo do documento do MMA, limites de todas as faixas, valores reais, limite de 400, maior entre MP2,5 e MP10, classes |
| `test_publish_timer` | primeiro envio, 1 h sem deriva com atrasos no laço, realinhamento depois de queda, volta do `millis()` |
| `test_payload` | JSON idêntico ao exemplo do `../README.md`, `null` do SGP41, `null` do PMS sem leitura, decimais e negativos, buffer pequeno |
| `test_deadband` | banda morta em torno do último enviado, limiar inclusivo, deriva lenta, EMA, ruído, histerese por confirmação (pico isolado x mudança sustentada x oscilação), heartbeat, volta do `millis()`, negativos |
| `test_swinging_door` | sinal constante, rampa, ruído menor que E, degrau (guarda o ponto anterior), pico isolado preservado, intervalo máximo, horário repetido |
| `test_edge_modes` | vários sensores, mensagem completa: um sensor basta, referência de todos atualizada, VOC entrando depois, heartbeat do modo, SDT enviando a amostra anterior sem repetir a do heartbeat, PMS caindo e voltando (envio na queda e na volta, VOC continuando sozinho) |
| `test_edge_scenario` | 3 h sintéticas com uma impressão de 40 min: os dois algoritmos enviam menos de 10 % das amostras e preservam o pico (com os parâmetros provisórios: deadband 3,1 %, SDT 1,8 %) |

## Processamento de borda (deadband e SDT)

Os dois algoritmos estão em `src/core/`, com testes, e **rodam ao vivo junto
com o envio bruto**, sobre as mesmas amostras (uma a cada 10 s). Cada modo
publica como um dispositivo: `<id>` (bruto, todas as amostras), `<id>-deadband`
e `<id>-sdt`. O deadband e o SDT acompanham PM2,5, HCHO e o índice de VOC (este
só depois de válido); basta um deles decidir para a mensagem completa sair
(`core/edge_modes`). O SDT envia a amostra anterior, com `age_ms`. Os
parâmetros provisórios ficam em `config.h` (`config::edge`), marcados como tal.

- **Deadband:** a cada leitura de um sensor, suaviza com EMA (`filtrado = alfa *
  leitura + (1 - alfa) * anterior`) e envia quando o filtrado se afasta do
  **último valor enviado** por pelo menos o limiar. A histerese é por
  confirmação: a mudança precisa se manter por N amostras seguidas (N = 1
  desliga). Heartbeat: envia mesmo sem variação depois de um tempo máximo.
- **SDT:** a partir do último ponto guardado, mantém uma "faixa" de retas que
  passam a no máximo E de todas as amostras; guarda um ponto só quando a
  tendência muda. Uma rampa não gera envios no meio. Ele só sabe que um ponto
  era necessário quando chega a amostra seguinte, então envia o ponto
  **anterior**, uma amostra atrasado e com o horário dele (o payload precisaria
  levar esse horário). Também tem intervalo máximo (heartbeat).

Para escolher os parâmetros definitivos, o simulador em `tools/simulador/`
aplica os dois algoritmos às leituras brutas gravadas no banco, com o mesmo
código (`../tools/simular.sh`; ver `tools/simulador/README.md`).

## Limitações conhecidas

- **IQAr calculado sobre a leitura instantânea.** As faixas oficiais do MP2,5 e do MP10 se referem
  a **médias de 24 h**, então o valor publicado é só indicativo. Acima de 300 µg/m³ (MP2,5) ou
  600 µg/m³ (MP10) o documento não define índice, e o firmware limita a 400.
- **MQTT sem TLS.** Usar `mqtts://` exige o certificado raiz no firmware.
- **Sem relógio de referência e sem armazenamento local.** O nó não sincroniza o relógio por NTP e
  não guarda leituras durante as quedas de conexão, que viram lacunas nos dados. O horário de cada
  leitura é o de recebimento no backend.
- **Parâmetros do processamento de borda provisórios** (`config::edge` em `src/config.h`).
