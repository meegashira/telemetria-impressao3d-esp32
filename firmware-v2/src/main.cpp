// Firmware do nó sensor: PMS5003ST (UART) + SGP41 (I2C) + Wi-Fi/MQTT.
//
// Este arquivo é só a ponte com o hardware (UART, I2C, Wi-Fi, MQTT e serial).
// A lógica pura fica em src/core/ e é testada no PC (pio test -e native):
//   core/pms5003st     parser do quadro do PMS5003ST, com ressincronização
//   core/iqar          IQAr (CONAMA 506/2024)
//   core/publish_timer cadência exata de envio
//   core/payload       JSON publicado no tópico state
//   core/edge_modes    deadband e SDT (processamento de borda)
// Pinos e intervalos: config.h. Credenciais: secrets.h.
//
// Os três modos de envio rodam ao mesmo tempo, sobre as mesmas amostras (uma a
// cada 10 s), e cada um publica como um dispositivo diferente:
//   <id>           envio periódico bruto (todas as amostras)
//   <id>-deadband  só quando PM2,5, HCHO ou VOC saem da banda morta (+ heartbeat)
//   <id>-sdt       só os pontos guardados pelo Swinging Door (+ heartbeat)
#include <Arduino.h>
#include <HardwareSerial.h>
#include <Wire.h>
#include <Adafruit_SGP41.h>
#include <VOCGasIndexAlgorithm.h>
#include <NOxGasIndexAlgorithm.h>
#include <WiFi.h>
#include <mqtt_client.h>  // esp-mqtt, já incluído no core ESP32
#include <esp_mac.h>      // esp_read_mac(): MAC gravado no chip (eFuse)

#include "config.h"
#include "secrets.h"
#include "core/edge_modes.h"
#include "core/iqar.h"
#include "core/payload.h"
#include "core/pms5003st.h"
#include "core/publish_timer.h"

namespace {

// --- PMS5003ST ---------------------------------------------------------------
HardwareSerial pmsSerial(config::kPmsUartNum);
pms::Parser pmsParser;
bool hasPMSData = false;          // já chegou um quadro válido (T/UR para o SGP41)?
uint32_t pmsBytesReceived = 0;    // para distinguir "nenhum byte" de "bytes sem quadro"
uint32_t pmsLastFrameMs = 0;      // millis() do último quadro válido

// --- SGP41 -------------------------------------------------------------------
Adafruit_SGP41 sgp41;
VOCGasIndexAlgorithm vocAlgorithm;
NOxGasIndexAlgorithm noxAlgorithm;
bool sgpOk = false;
uint32_t sgpStartMs = 0;
uint16_t currentSrawVOC = 0;
uint16_t currentSrawNOx = 0;
int32_t currentVOCIndex = 0;  // 1–500, 100 = média do ambiente; 0 = aprendendo
int32_t currentNOxIndex = 0;  // 1–500, 1 = ar limpo; 0 = aprendendo

// --- Wi-Fi / MQTT ------------------------------------------------------------
esp_mqtt_client_handle_t mqttClient = nullptr;
volatile bool mqttConnected = false;
bool mqttStarted = false;
char deviceId[24];
char topicState[72];          // bruto
char topicStateDeadband[72];  // deadband
char topicStateSdt[72];       // SDT
char topicStatus[72];
PublishTimer publishTimer(config::kPublishIntervalMs);

// --- Processamento de borda (parâmetros PROVISÓRIOS em config.h) ------------
edge::DeadbandMode deadbandMode(
    edge::DeadbandConfig{config::edge::kPm25Threshold, config::edge::kEmaAlpha, config::edge::kConfirmSamples, 0},
    edge::DeadbandConfig{config::edge::kHchoThreshold, config::edge::kEmaAlpha, config::edge::kConfirmSamples, 0},
    edge::DeadbandConfig{config::edge::kVocThreshold, config::edge::kEmaAlpha, config::edge::kConfirmSamples, 0},
    config::edge::kHeartbeatMs);
edge::SdtMode sdtMode(config::edge::kPm25Threshold, config::edge::kHchoThreshold,
                      config::edge::kVocThreshold, config::edge::kHeartbeatMs);
// O SDT envia a amostra anterior: guarda-se a última amostra publicada no bruto.
Telemetry previousSample = {};
bool hasPreviousSample = false;

// =============================================================================
// PMS5003ST
// =============================================================================

void printReading(const pms::Reading& r) {
  const int i25 = iqar::forPM25(r.pm2_5_atm);
  const int i10 = iqar::forPM10(r.pm10_atm);
  const int index = (i25 >= i10) ? i25 : i10;

  Serial.println("\n=== SENSOR READINGS ===");
  Serial.printf("PM1.0:       %u ug/m3\n", r.pm1_0_atm);
  Serial.printf("PM2.5:       %u ug/m3\n", r.pm2_5_atm);
  Serial.printf("PM10:        %u ug/m3\n", r.pm10_atm);
  Serial.printf("Temperature: %.1f C\n", pms::temperatureC(r));
  Serial.printf("Humidity:    %.1f %%\n", pms::humidityPct(r));
  Serial.printf("HCHO:        %.3f mg/m3\n", pms::hchoMgPerM3(r));
  Serial.printf("Firmware:    0x%02X   Error code: 0x%02X\n", r.firmware_version, r.error_code);

  Serial.println("\n=== SGP41 (VOC / NOx) ===");
  if (!sgpOk) {
    Serial.println("Not available");
  } else if (millis() - sgpStartMs < config::kSgpConditioningMs) {
    Serial.println("Conditioning...");
  } else {
    Serial.printf("Raw VOC: %u   Raw NOx: %u\n", currentSrawVOC, currentSrawNOx);
    if (currentVOCIndex == 0) {
      Serial.println("VOC Index:   learning...");
    } else {
      Serial.printf("VOC Index:   %ld  (100 = typical baseline)\n", (long)currentVOCIndex);
    }
    if (currentNOxIndex == 0) {
      Serial.println("NOx Index:   learning...");
    } else {
      Serial.printf("NOx Index:   %ld  (1 = clean air)\n", (long)currentNOxIndex);
    }
  }

  Serial.println("\n=== PARTICLE COUNTS (per 0.1 L) ===");
  Serial.printf(">0.3um: %u\n", r.count_0_3um);
  Serial.printf(">0.5um: %u\n", r.count_0_5um);
  Serial.printf(">1.0um: %u\n", r.count_1_0um);
  Serial.printf(">2.5um: %u\n", r.count_2_5um);
  Serial.printf(">5.0um: %u\n", r.count_5_0um);
  Serial.printf(">10um:  %u\n", r.count_10um);

  Serial.println("\n--- IQAr (CONAMA 506/2024) ---");
  Serial.printf("IQAr: %d - %s (poluente: %s)\n", index, iqar::category(index),
                (i25 >= i10) ? "MP2,5" : "MP10");
  Serial.printf("  indice MP2,5 = %d | indice MP10 = %d (leitura instantanea, indicativo)\n",
                i25, i10);
  Serial.println("========================================\n");
}

// Lê todos os bytes disponíveis e entrega ao parser. Todo quadro válido
// atualiza a leitura; só a impressão no serial é limitada.
void pollPMS() {
  static uint32_t lastPrintMs = 0;
  while (pmsSerial.available() > 0) {
    const uint8_t byte = static_cast<uint8_t>(pmsSerial.read());
    pmsBytesReceived++;
    switch (pmsParser.feed(byte)) {
      case pms::Status::kFrameOk:
        hasPMSData = true;
        pmsLastFrameMs = millis();
        if (pmsLastFrameMs - lastPrintMs >= config::kPmsPrintIntervalMs) {
          lastPrintMs = pmsLastFrameMs;
          printReading(pmsParser.reading());
        }
        break;
      case pms::Status::kBadChecksum:
        Serial.println("[PMS] aviso: quadro descartado (checksum invalido)");
        break;
      case pms::Status::kBadLength:
        Serial.println("[PMS] aviso: cabecalho com comprimento inesperado (descartado)");
        break;
      case pms::Status::kIncomplete:
        break;
    }
  }
}

// Avisa, a cada kPmsNoDataWarnMs, enquanto nenhum quadro válido chegar, e diz
// se os bytes nem chegam (alimentação/fiação) ou chegam sem formar quadros
// (falha de comunicação, ruído).
void checkPMSHealth() {
  static uint32_t lastWarnMs = 0;
  static uint32_t bytesAtLastWarn = 0;

  const uint32_t now = millis();
  const uint32_t sinceFrame = now - pmsLastFrameMs;
  if (sinceFrame < config::kPmsNoDataWarnMs || now - lastWarnMs < config::kPmsNoDataWarnMs) return;
  lastWarnMs = now;

  const uint32_t newBytes = pmsBytesReceived - bytesAtLastWarn;
  bytesAtLastWarn = pmsBytesReceived;

  Serial.printf("[PMS] aviso: nenhum quadro valido ha %lu ms.\n", (unsigned long)sinceFrame);
  if (newBytes == 0) {
    Serial.println("[PMS]   nenhum byte recebido: verifique 5 V no VCC, GND comum e TX do sensor no GPIO18.");
  } else {
    Serial.printf("[PMS]   %lu bytes chegaram sem formar quadro: provavel falha de comunicacao ou ruido no TX do sensor.\n",
                  (unsigned long)newBytes);
  }
  Serial.printf("[PMS]   total: bytes=%lu quadros_ok=%lu erros_checksum=%lu erros_comprimento=%lu descartados=%lu\n",
                (unsigned long)pmsBytesReceived, (unsigned long)pmsParser.framesOk(),
                (unsigned long)pmsParser.checksumErrors(), (unsigned long)pmsParser.lengthErrors(),
                (unsigned long)pmsParser.bytesDiscarded());
}

// =============================================================================
// SGP41
// =============================================================================

void setupSGP41() {
  Wire.begin(config::kSgpSdaPin, config::kSgpSclPin);

  if (!sgp41.begin()) {
    Serial.println("SGP41 not found on I2C - continuing with PMS only.");
    return;
  }

  uint16_t serial_number[3];
  if (sgp41.getSerialNumber(serial_number)) {
    Serial.printf("SGP41 serial: 0x%04X%04X%04X\n",
                  serial_number[0], serial_number[1], serial_number[2]);
  }

  const uint16_t self_test = sgp41.executeSelfTest();
  if (self_test != SGP41_SELF_TEST_OK) {
    Serial.printf("SGP41 self test failed (0x%04X):%s%s - continuing with PMS only.\n",
                  self_test,
                  (self_test & SGP41_SELF_TEST_VOC_FAIL_MASK) ? " VOC pixel" : "",
                  (self_test & SGP41_SELF_TEST_NOX_FAIL_MASK) ? " NOx pixel" : "");
    return;
  }

  Serial.println("SGP41 OK - conditioning for 10 s...");
  sgpOk = true;
  sgpStartMs = millis();
}

// Uma medição por segundo, sem bloquear a leitura do PMS.
void updateSGP41() {
  if (!sgpOk) return;

  static uint32_t lastMeasure = 0;
  const uint32_t now = millis();
  if (now - lastMeasure < config::kSgpIntervalMs) return;
  lastMeasure = now;

  // Compensação com T/UR do PMS5003ST (padrão 50 %/25 °C até a 1ª leitura).
  // Se o PMS parar, usa a última T/UR conhecida, que muda devagar.
  const pms::Reading& r = pmsParser.reading();
  const float rh = hasPMSData ? pms::humidityPct(r) : 50.0f;
  const float t = hasPMSData ? pms::temperatureC(r) : 25.0f;

  if (now - sgpStartMs < config::kSgpConditioningMs) {
    // Durante o condicionamento só o VOC é medido; o índice ainda não é atualizado.
    if (!sgp41.executeConditioning(&currentSrawVOC, rh, t)) {
      Serial.println("SGP41 conditioning failed!");
    }
    return;
  }

  if (sgp41.measureRawSignals(&currentSrawVOC, &currentSrawNOx, rh, t)) {
    currentVOCIndex = vocAlgorithm.process(currentSrawVOC);
    currentNOxIndex = noxAlgorithm.process(currentSrawNOx);
  } else {
    Serial.println("SGP41 measurement failed!");
  }
}

// =============================================================================
// Wi-Fi / MQTT
// =============================================================================

void mqttEventHandler(void* /*args*/, esp_event_base_t /*base*/, int32_t event_id, void* /*event_data*/) {
  switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
      mqttConnected = true;
      Serial.println("MQTT connected");
      // qos = 1, retain = 1 (o status fica retido, como o LWT "offline"), store = true
      esp_mqtt_client_enqueue(mqttClient, topicStatus, "online", 0, 1, 1, true);
      break;
    case MQTT_EVENT_DISCONNECTED:
      if (mqttConnected) Serial.println("MQTT disconnected - retrying...");
      mqttConnected = false;
      break;
    default:
      break;
  }
}

void setupNetwork() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  // MAC da interface Wi-Fi lido direto do chip: WiFi.macAddress() logo após
  // WiFi.mode() ainda devolve zeros no core 3.x, e todo nó ficaria com o id
  // "<prefixo>-000000".
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(deviceId, sizeof(deviceId), "%s-%02X%02X%02X", config::kDeviceIdPrefix, mac[3], mac[4], mac[5]);
  snprintf(topicState, sizeof(topicState), "%s/%s/state", MQTT_TOPIC_PREFIX, deviceId);
  snprintf(topicStateDeadband, sizeof(topicStateDeadband), "%s/%s-deadband/state", MQTT_TOPIC_PREFIX, deviceId);
  snprintf(topicStateSdt, sizeof(topicStateSdt), "%s/%s-sdt/state", MQTT_TOPIC_PREFIX, deviceId);
  snprintf(topicStatus, sizeof(topicStatus), "%s/%s/status", MQTT_TOPIC_PREFIX, deviceId);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("Wi-Fi: connecting to %s...\n", WIFI_SSID);
  Serial.printf("MQTT topics: %s , %s\n", topicState, topicStatus);
  Serial.printf("MQTT topics (borda): %s , %s\n", topicStateDeadband, topicStateSdt);

  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.uri = MQTT_BROKER_URI;
  cfg.credentials.client_id = deviceId;
  if (strlen(MQTT_USERNAME) > 0) cfg.credentials.username = MQTT_USERNAME;
  if (strlen(MQTT_PASSWORD) > 0) cfg.credentials.authentication.password = MQTT_PASSWORD;
  // "offline" retido é publicado pelo broker se o ESP32 cair
  cfg.session.last_will.topic = topicStatus;
  cfg.session.last_will.msg = "offline";
  cfg.session.last_will.qos = 1;
  cfg.session.last_will.retain = 1;
  cfg.session.keepalive = config::kMqttKeepaliveS;

  mqttClient = esp_mqtt_client_init(&cfg);
  if (mqttClient == nullptr) {
    Serial.println("MQTT client init failed (check MQTT_BROKER_URI)");
    return;
  }
  esp_mqtt_client_register_event(mqttClient, MQTT_EVENT_ANY, mqttEventHandler, nullptr);
}

// Leituras atuais de todos os sensores, no formato do JSON.
// O PMS está com leitura recente? Sem quadro válido há kPmsStaleMs (mau
// contato, sensor sem alimentação), os campos dele vão null no JSON, em vez
// de repetir a última leitura como se fosse nova.
bool pmsFresh(uint32_t nowMs) {
  return hasPMSData && nowMs - pmsLastFrameMs < config::kPmsStaleMs;
}

Telemetry currentTelemetry(uint32_t nowMs) {
  const pms::Reading& r = pmsParser.reading();
  Telemetry t = {};
  t.pms_missing = !pmsFresh(nowMs);
  t.pm1 = r.pm1_0_atm;
  t.pm25 = r.pm2_5_atm;
  t.pm10 = r.pm10_atm;
  t.count_03um = r.count_0_3um;
  t.temperature = pms::temperatureC(r);
  t.humidity = pms::humidityPct(r);
  t.hcho = pms::hchoMgPerM3(r);
  t.iqar = iqar::calculate(r.pm2_5_atm, r.pm10_atm);
  t.voc_index = sgpOk ? currentVOCIndex : 0;
  t.nox_index = sgpOk ? currentNOxIndex : 0;
  t.sraw_voc = sgpOk ? currentSrawVOC : 0;
  t.sraw_nox = sgpOk ? currentSrawNOx : 0;
  t.uptime_s = nowMs / 1000;
  t.rssi = WiFi.RSSI();
  t.age_ms = 0;
  return t;
}

void publish(const char* topic, const Telemetry& t) {
  char payload[384];
  const int n = buildPayload(payload, sizeof(payload), t);
  if (n > 0) {
    // qos = 0, retain = 0 (leitura não fica retida no broker), store = true
    esp_mqtt_client_enqueue(mqttClient, topic, payload, n, 0, 0, true);
  }
}

const char* reasonName(edge::SendReason r) {
  switch (r) {
    case edge::SendReason::kFirst: return "primeira";
    case edge::SendReason::kChange: return "mudanca";
    case edge::SendReason::kHeartbeat: return "heartbeat";
    default: return "-";
  }
}

// Inicia o MQTT quando o Wi-Fi conecta e publica um JSON a cada
// kPublishIntervalMs. O esp-mqtt roda em sua própria task e reconecta sozinho.
void updateMQTT() {
  if (mqttClient == nullptr) return;

  if (!mqttStarted) {
    if (WiFi.status() != WL_CONNECTED) return;
    Serial.printf("Wi-Fi connected, IP %s\n", WiFi.localIP().toString().c_str());
    esp_mqtt_client_start(mqttClient);
    mqttStarted = true;
    return;
  }

  // Publica mesmo sem o PMS (campos dele null): o SGP41 e a saúde do nó
  // continuam chegando, e a falta do PMS fica registrada.
  if (!mqttConnected) return;
  const uint32_t now = millis();
  if (!publishTimer.due(now)) return;

  // Amostra atual, vista igualmente pelos três modos.
  const Telemetry sample = currentTelemetry(now);
  publish(topicState, sample);  // bruto: sempre

  const edge::EdgeSample edgeSample = {
      static_cast<float>(sample.pm25), sample.hcho,
      static_cast<float>(sample.voc_index), sample.voc_index > 0, !sample.pms_missing};
  if (sample.pms_missing) Serial.println("[PMS] sem leitura recente: campos do PMS publicados como null");

  const edge::SendReason db = deadbandMode.update(now, edgeSample);
  if (db != edge::SendReason::kNone) {
    publish(topicStateDeadband, sample);
    Serial.printf("[BORDA] deadband: envio (%s)\n", reasonName(db));
  }

  const edge::SendReason sd = sdtMode.update(now, edgeSample);
  if (sd != edge::SendReason::kNone) {
    if (sdtMode.pointIsPrevious() && hasPreviousSample) {
      Telemetry point = previousSample;  // a amostra guardada é a anterior
      point.age_ms = now - sdtMode.pointMs();
      publish(topicStateSdt, point);
    } else {
      publish(topicStateSdt, sample);
    }
    Serial.printf("[BORDA] SDT: envio (%s%s)\n", reasonName(sd),
                  sdtMode.pointIsPrevious() ? ", amostra anterior" : "");
  }

  previousSample = sample;
  hasPreviousSample = true;
}

}  // namespace

void setup() {
  Serial.begin(config::kSerialBaud);

  pmsSerial.begin(config::kPmsBaud, SERIAL_8N1, config::kPmsRxPin, config::kPmsTxPin);

  setupSGP41();
  setupNetwork();

  delay(3000);

  Serial.println("PMS5003ST + SGP41 - IQAr Monitor");
  Serial.println("==========================================");
  Serial.println("Based on PMS5003ST datasheet v2.6");
  Serial.println("Waiting for sensor data (stable after ~30 s)...\n");
}

void loop() {
  pollPMS();
  checkPMSHealth();
  updateSGP41();
  updateMQTT();
  delay(10);
}
