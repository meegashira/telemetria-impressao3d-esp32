// Configuração de hardware do nó sensor: ÚNICO lugar com pinos e parâmetros.
// Para mudar a fiação ou um intervalo, altere só este arquivo.
#pragma once

#include <stdint.h>

namespace config {

// Monitor serial (USB) para depuração.
constexpr uint32_t kSerialBaud = 115200;

// ---------------------------------------------------------------------------
// PMS5003ST (UART2; alimentação 5 V, lógica 3,3 V)
//   GPIO18 (RX) do ESP32  <-  pino 5 (TX) do PMS5003ST
//   GPIO19 (TX) do ESP32  ->  pino 4 (RX) do PMS5003ST
// GPIO18/19 são os pinos padrão do VSPI; um periférico SPI precisaria de outros.
// ---------------------------------------------------------------------------
constexpr int kPmsUartNum = 2;
constexpr int kPmsRxPin = 18;
constexpr int kPmsTxPin = 19;
constexpr uint32_t kPmsBaud = 9600;            // fixo pelo datasheet (9600 8N1)
constexpr uint32_t kPmsPrintIntervalMs = 2000; // só limita a impressão no serial
constexpr uint32_t kPmsStaleMs = 30000;       // sem quadro válido há mais que isso: campos do PMS vão null
constexpr uint32_t kPmsNoDataWarnMs = 5000;    // aviso se nenhum quadro válido chegar

// ---------------------------------------------------------------------------
// SGP41 (I2C, 3,3 V)
// ---------------------------------------------------------------------------
constexpr int kSgpSdaPin = 21;
constexpr int kSgpSclPin = 22;
constexpr uint32_t kSgpIntervalMs = 1000;       // o algoritmo de índice espera 1 amostra/s
constexpr uint32_t kSgpConditioningMs = 10000;  // condicionamento do pixel NOx (máx. 10 s)

// ---------------------------------------------------------------------------
// MQTT
// ---------------------------------------------------------------------------
constexpr uint32_t kPublishIntervalMs = 10000;  // envio periódico bruto
constexpr int kMqttKeepaliveS = 30;
// Prefixo do id do dispositivo: <prefixo>-<3 últimos bytes do MAC>.
constexpr const char* kDeviceIdPrefix = "esp32";

// ---------------------------------------------------------------------------
// Processamento de borda (core/deadband e core/swinging_door)
//
// PROVISÓRIO: valores escolhidos no planejamento do trabalho. Os três modos rodam juntos
// (bruto, <id>-deadband e <id>-sdt); os limiares do deadband também são usados
// como desvio E do SDT. Os definitivos saem da análise dos dados coletados
// (ruído de fundo e amplitude dos picos de impressão).
// ---------------------------------------------------------------------------
namespace edge {
constexpr float kPm25Threshold = 5.0f;    // µg/m³ (plano: 5 a 10)
constexpr float kHchoThreshold = 0.01f;   // mg/m³ (plano: 0,01 a 0,02)
constexpr float kVocThreshold = 10.0f;    // pontos do índice (plano: 10 a 15 %, em torno de 100)
constexpr float kEmaAlpha = 0.5f;         // a definir com os dados
constexpr uint8_t kConfirmSamples = 1;    // histerese desligada até medir o ruído
constexpr uint32_t kHeartbeatMs = 600000; // 10 min (plano: 5 a 15 min)
}  // namespace edge

}  // namespace config
