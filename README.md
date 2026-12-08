# Telemetria da qualidade do ar em ambientes com impressoras 3D (ESP32)

Sistema de telemetria de baixo custo, baseado em IoT e computação de borda,
para monitorar continuamente a qualidade do ar no ambiente de uso de impressoras
3D FDM: material particulado (PM1,0, PM2,5 e PM10), contagem de partículas,
formaldeído (HCHO) e um índice agregado de compostos orgânicos voláteis (VOC).

## Visão geral da arquitetura

```
 [PMS5003ST]--UART--+
                    +--> ESP32 (borda: envio bruto, deadband e SDT)
 [SGP41]-----I2C----+          |
                               | Wi-Fi / MQTT
                               v
                     Mosquitto (broker MQTT)
                               |
                               v
                     Serviço de ingestão em Python (paho-mqtt, psycopg)
                        |                    |
                        v                    v
          PostgreSQL 16 + TimescaleDB    alertas por e-mail (SMTP)
                        |
                        v
                  Grafana OSS (dashboards provisionados)
```

- **Nó sensor (firmware):** um ESP32 lê o PMS5003ST e o SGP41 a cada 10 s e
  executa, sobre as mesmas amostras, três modos de envio: o envio periódico de
  todas as leituras (bruto) e dois algoritmos de redução de dados na borda,
  o *deadband* e o *Swinging Door Trending* (SDT). Cada modo publica como um
  dispositivo próprio, para que os três possam ser comparados.
- **Broker MQTT:** Mosquitto, com usuários e ACL.
- **Serviço de ingestão:** consome as mensagens, grava no banco e avalia as
  regras de alerta sobre o fluxo bruto, com envio por e-mail.
- **Banco:** PostgreSQL 16 com a extensão TimescaleDB. A versão 17 tem
  incompatibilidade conhecida com o TimescaleDB no Azure Flexible Server.
- **Visualização:** Grafana OSS, com dashboards e fontes de dados provisionados
  a partir de arquivos, e formulários para registrar impressões e ventilações.
- **Hospedagem:** uma máquina virtual do Azure com o mesmo Docker Compose do
  ambiente local (broker, serviço de ingestão e Grafana atrás de HTTPS, pelo
  Caddy) e o banco no Azure Database for PostgreSQL Flexible Server. Ver
  `infra/README.md`.

## Estrutura do repositório

```
firmware-v2/        # firmware do ESP32, PlatformIO (ver firmware-v2/README.md)
  tools/simulador/  # simulador do processamento de borda, com o mesmo código do firmware
backend/            # serviço Python de ingestão e alertas
db/                 # esquema e migrações SQL (TimescaleDB)
mqtt/               # configuração do Mosquitto
grafana/            # imagem, provisionamento e geradores dos dashboards
infra/              # scripts do Azure (VM e PostgreSQL Flexible) e Caddyfile
tools/              # registro de impressões e ventilações, simulação e consultas
docker-compose.yml        # ambiente local: broker, banco, backend e Grafana
docker-compose.azure.yml  # ambiente em nuvem (sem o banco, que é gerenciado)
.env.example        # variáveis de ambiente (copiar para .env)
logs/               # log do backend (ignorado pelo git)
```

## Como executar, do sensor ao painel

O caminho completo é: montar o nó sensor, subir o servidor (broker, banco,
backend e Grafana), gravar o firmware com o endereço do broker, conferir a
chegada dos dados e, então, registrar as impressões e analisar os dados.

### O que é preciso

- **Hardware:** ESP32 DevKit (ESP32-WROOM-32), PMS5003ST (com o adaptador do
  conector de 8 pinos), módulo SGP41, jumpers e um cabo USB de dados.
- **Software:** Docker Compose (no Windows, dentro do WSL2) e o
  PlatformIO Core (`pio`). A IDE do Arduino também serve para gravar o firmware.

### 1. Montar o nó sensor

| Sensor | Pino do sensor | Pino do ESP32 |
|---|---|---|
| PMS5003ST | VCC (1) | 5V / VIN |
| PMS5003ST | GND (2) | GND |
| PMS5003ST | RX (4) | GPIO19 |
| PMS5003ST | TX (5) | GPIO18 |
| SGP41 | VCC | 3V3 |
| SGP41 | GND | GND |
| SGP41 | SDA | GPIO21 |
| SGP41 | SCL | GPIO22 |

Os pinos ficam em `firmware-v2/src/config.h`. Atenção: o PMS5003ST usa a UART2
remapeada para o **GPIO18 e o GPIO19**, e não os pinos marcados como RX2 e TX2
na placa (GPIO16 e GPIO17).

### 2. Subir o servidor

Na raiz do repositório:

```bash
cp .env.example .env     # preencha as senhas (ex.: openssl rand -hex 16 para cada uma)
docker compose up -d --build
docker compose ps        # mosquitto, db, backend e grafana devem estar "running"
```

No `.env`, confira também `APP_UID` e `APP_GID` (`id -u` e `id -g`), para que
o backend consiga escrever em `logs/`. O banco é criado com o esquema de
`db/migrations` na primeira subida.

Se o Docker roda no **WSL2**, o ESP32 só alcança o broker depois de expor a
porta 1883 na rede, com o `mqtt/expor-broker-windows.ps1` rodado no PowerShell
como administrador (ver `mqtt/README.md`). Repita depois de cada reinício do
WSL ou do Windows.

### 3. Configurar e gravar o firmware

```bash
cd firmware-v2
cp src/secrets.example.h src/secrets.h
```

Preencha o `src/secrets.h`:

| Campo | Valor |
|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | rede Wi-Fi de 2,4 GHz |
| `MQTT_BROKER_URI` | `mqtt://<IP do computador na rede>:1883` (ex.: `mqtt://192.168.1.10:1883`) |
| `MQTT_USERNAME`, `MQTT_PASSWORD` | `MQTT_DEVICE_USER` e `MQTT_DEVICE_PASSWORD` do `.env` |
| `MQTT_TOPIC_PREFIX` | o mesmo `MQTT_TOPIC_PREFIX` do `.env` (ex.: `esp32`) |

Com a placa ligada pela USB:

```bash
pio run -t upload               # compila e grava
tools/serial-monitor.sh         # monitor serial a 115200 (no WSL2; fora dele, pio device monitor)
```

No monitor serial, o esperado é: o SGP41 encontrado, `Wi-Fi connected`,
`MQTT connected` e, em poucos segundos, blocos `=== SENSOR READINGS ===` com as
leituras do PMS5003ST. O índice de VOC leva alguns minutos para se estabilizar.
Se aparecer `[PMS] aviso: nenhum quadro valido`, confira a ligação do TX do
sensor no GPIO18 e o GND comum. Detalhes em
[firmware-v2/README.md](firmware-v2/README.md).

### 4. Conferir a chegada dos dados

```bash
docker compose logs -f backend   # ou: tail -f logs/backend.log
```

A cada 10 s aparece `leitura de esp32-XXXXXX: pm1=... pm25=...`, e, quando os
modos de borda decidem enviar, também `leitura de esp32-XXXXXX-deadband` e
`-sdt`. O nó é cadastrado no banco na primeira mensagem.

O painel fica em <http://localhost:3000> (login do administrador no `.env`),
no dashboard **Telemetria (nó sensor)**. No topo, escolha o **Nó** e o **Modo
de envio** (bruto, deadband ou SDT). O dashboard **Guia de leitura** explica os
valores esperados de cada painel.

Para testar o servidor sem o ESP32, publique uma leitura simulada:

```bash
set -a; . ./.env; set +a
docker compose exec mosquitto mosquitto_pub -h localhost \
  -u "$MQTT_DEVICE_USER" -P "$MQTT_DEVICE_PASSWORD" -i "$MQTT_TOPIC_PREFIX-SIM001" \
  -t "$MQTT_TOPIC_PREFIX/$MQTT_TOPIC_PREFIX-SIM001/state" -m '{"pm1":3,"pm25":5,"pm10":6}'
```

### 5. Registrar impressões e ventilações

No dashboard **Registrar eventos** do Grafana, registre o início de cada
impressão (filamento e duração informada pelo fatiador) e cada vez que a
janela for aberta e fechada. Os eventos aparecem como faixas nos gráficos e
delimitam, na análise, os trechos com impressão e os trechos sem evento. Os
mesmos registros podem ser feitos pelos scripts `tools/impressao.sh` e
`tools/ventilacao.sh` (ver abaixo).

### 6. Ligar os alertas por e-mail (opcional)

Os alertas são sempre registrados no log, na tabela `alerts` e no Grafana. Para
enviá-los por e-mail, preencha `SMTP_HOST`, `SMTP_PORT`, `SMTP_USER`,
`SMTP_PASSWORD` e `ALERTA_EMAIL_PARA` no `.env` (no Gmail, com uma senha de
app), recrie o backend e envie uma mensagem de teste:

```bash
docker compose up -d backend
docker compose exec backend python -m telemetria.alerta_teste
```

Com o teste funcionando, mude `ALERTAS_ENVIAR=sim` no `.env` e recrie o backend
de novo. As regras e os limiares estão em `backend/README.md`.

### 7. Analisar os dados

O simulador aplica o deadband e o SDT às leituras brutas gravadas, com o mesmo
código do firmware, e calcula as métricas da comparação (mensagens, bytes,
fidelidade, detecção das impressões, perda de pico e atraso):

```bash
tools/simular.sh --banco local --de "2026-11-30 00:00" --ate "2026-12-04 00:00"
```

Os resultados ficam em `analise/<data-hora>/`. Sem `--banco local`, o script lê
o banco da nuvem. As consultas sobre as mensagens gravadas de cada modo estão
em `tools/consultas_resultados.sql` (uso no cabeçalho do arquivo). Detalhes em
`firmware-v2/tools/simulador/README.md`.

### Na nuvem (Azure)

Para a coleta contínua, o mesmo conjunto roda em uma máquina virtual do Azure,
com o banco em um PostgreSQL gerenciado. Os scripts e o passo a passo estão em
`infra/README.md`. No firmware, muda apenas o `MQTT_BROKER_URI`, que passa a
apontar para o endereço da máquina virtual.

### Testes

Testes da lógica pura do firmware, no computador, sem a placa:

```bash
cd firmware-v2
pio test -e native                       # 71 testes
cd tools/simulador && make teste         # autoteste do simulador
```

Testes do backend, sem instalar nada no computador (na raiz do repositório):

```bash
docker run --rm -v "$PWD/backend":/src:ro python:3.12.7-slim sh -c \
  'cp -r /src /tmp/app && cd /tmp/app && pip install -q ".[dev]" && pytest -q'
```

### Scripts de registro

```bash
tools/impressao.sh inicio PETG "suporte" --duracao 2h15   # com o tempo do fatiador
tools/impressao.sh lista
tools/ventilacao.sh abrir "janela toda aberta"
tools/ventilacao.sh fechar
```

Mais detalhes em `mqtt/README.md`, `db/README.md`, `backend/README.md`,
`grafana/README.md` e `infra/README.md`.

## Segredos e configuração

Nenhuma credencial é versionada:

- **Firmware:** credenciais de Wi-Fi e MQTT em `firmware-v2/src/secrets.h`
  (ignorado pelo git), criado a partir de `firmware-v2/src/secrets.example.h`.
- **Backend e infraestrutura:** variáveis de ambiente em `.env` e
  `infra/azure.env` (ignorados pelo git), criados a partir dos arquivos
  `.example`.

## Formato das mensagens MQTT

Os tópicos e o payload JSON são definidos uma única vez nesta seção e seguidos
igualmente pelo firmware e pelo backend.

### Tópicos

| Tópico | Conteúdo | QoS | Retido |
|---|---|---|---|
| `<prefixo>/<id>/state` | leitura em JSON, a cada 10 s | 0 | não |
| `<prefixo>/<id>/status` | `online` ao conectar; `offline` via LWT, se o ESP32 cair | 1 | sim |
| `<prefixo>/<id>-deadband/state` | mesmo JSON, só quando o deadband decide enviar (+ heartbeat) | 0 | não |
| `<prefixo>/<id>-sdt/state` | mesmo JSON, só nos pontos guardados pelo SDT (+ heartbeat) | 0 | não |

Os três fluxos `state` vêm do mesmo ESP32, sobre as mesmas amostras (uma a cada
10 s). No **banco**, o backend separa o nó do modo de envio: `node_id` (o
`<id>`, sem sufixo; chave estrangeira para a tabela `sensor_node`, cadastrada
automaticamente na primeira mensagem) e `stream` (`bruto`, `deadband` ou
`sdt`). No Grafana, há um seletor para cada um. Só existe um `status`, o do nó.

- `<prefixo>`: `MQTT_TOPIC_PREFIX` em `secrets.h`.
- `<id>`: `esp32-XXXXXX`, onde `XXXXXX` são os 3 últimos bytes do MAC Wi-Fi
  em hexadecimal (lido do chip com `esp_read_mac()`).
  Também é o `client_id` MQTT.

### Payload de `state`

```json
{"pm1":3,"pm25":5,"pm10":6,"count_03um":612,"temperature":24.8,"humidity":55.2,
 "hcho":0.012,"iqar":13,"voc_index":102,"nox_index":1,"sraw_voc":29871,
 "sraw_nox":15320,"uptime_s":3605,"rssi":-61}
```

| Campo | Tipo | Unidade / significado |
|---|---|---|
| `pm1`, `pm25`, `pm10` | inteiro ou `null`* | µg/m³, condição atmosférica. Sempre presentes no JSON |
| `count_03um` | inteiro ou `null`* | nº de partículas > 0,3 µm em 0,1 L |
| `temperature` | número (1 casa) ou `null`* | °C, do PMS5003ST |
| `humidity` | número (1 casa) ou `null`* | % UR, do PMS5003ST |
| `hcho` | número (3 casas) ou `null`* | mg/m³ |
| `iqar` | inteiro 0–400 ou `null`* | IQAr (CONAMA 506/2024): maior índice entre MP2,5 e MP10, calculado sobre a leitura instantânea (indicativo; o oficial usa média de 24 h) |
| `voc_index` | inteiro 1–500 ou `null` | índice de VOC (100 = média do ambiente); `null` enquanto o algoritmo aprende ou sem SGP41 |
| `nox_index` | inteiro 1–500 ou `null` | índice de NOx (1 = ar limpo); idem |
| `sraw_voc`, `sraw_nox` | inteiro ou `null` | sinais brutos do SGP41 |
| `uptime_s` | inteiro | segundos desde o boot |
| `rssi` | inteiro | dBm do Wi-Fi |
| `age_ms` | inteiro (opcional) | há quanto tempo a leitura foi feita, em ms. Só aparece no fluxo `-sdt`, que envia a amostra anterior; o backend grava o horário como "recebimento − age_ms" |

\* **PMS sem leitura:** se o PMS5003ST fica 30 s (`kPmsStaleMs`) sem mandar um
quadro válido (falha de comunicação, sensor sem alimentação), os campos dele
(`pm1` a `iqar`) vão `null`, em vez de repetir a última leitura como se fosse
nova. O SGP41, o `uptime_s` e o `rssi` continuam. O nó também publica antes da
primeira leitura do PMS, com esses campos `null`. Nos fluxos `-deadband` e
`-sdt`, a queda e a volta do PMS disparam um envio.

A mensagem não tem timestamp: o backend usa o horário de recebimento, menos o
`age_ms` quando ele existe.