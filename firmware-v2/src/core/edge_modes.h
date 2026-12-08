// Modos de envio por evento: aplicam o deadband ou o SDT a VÁRIOS sensores e
// decidem quando enviar a mensagem completa (o JSON com todos os campos).
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native -f test_edge_modes
//
// Os sensores que disparam envios são os do plano: PM2,5, HCHO e o índice de
// VOC (este só quando já é válido; enquanto o algoritmo da Sensirion aprende,
// ele fica de fora). Cada um tem sua própria decisão; basta UM decidir para a
// mensagem inteira ser enviada. O heartbeat é do modo, não de cada sensor.
//
// As amostras chegam na mesma cadência do envio bruto (a cada 10 s), então os
// três modos (bruto, deadband e SDT) veem exatamente as mesmas leituras.
#pragma once

#include <stdint.h>

#include "deadband.h"
#include "swinging_door.h"

namespace edge {

// Valores dos sensores que disparam envio, numa amostra.
struct EdgeSample {
  float pm25;     // µg/m³
  float hcho;     // mg/m³
  float voc;      // índice de VOC
  bool vocValid;  // false enquanto o algoritmo aprende ou sem SGP41
  // false quando o PMS5003ST está sem leitura recente: PM2,5 e HCHO ficam de
  // fora. A queda e a volta do PMS disparam um envio, para o receptor saber
  // que os valores pararam (null) e quando voltaram.
  bool pmsValid = true;
};

// Deadband: envia a amostra ATUAL quando um sensor sai da sua banda morta.
class DeadbandMode {
 public:
  // Os configs por sensor usam threshold, emaAlpha e confirmSamples; o
  // heartbeatMs deles é ignorado (o heartbeat é o do modo).
  DeadbandMode(const DeadbandConfig& pm25, const DeadbandConfig& hcho,
               const DeadbandConfig& voc, uint32_t heartbeatMs);

  SendReason update(uint32_t nowMs, const EdgeSample& s);

 private:
  void markAllSent(uint32_t nowMs);

  Deadband pm25_, hcho_, voc_;
  uint32_t heartbeatMs_;
  uint32_t lastSentMs_ = 0;
  bool started_ = false;
  bool pmsWasValid_ = true;
};

// SDT: envia a amostra que o SDT guardou. Quase sempre é a ANTERIOR à atual
// (pointIsPrevious() == true): quem chama deve enviar a amostra anterior, com
// age_ms = agora - pointMs().
class SdtMode {
 public:
  SdtMode(float deviationPm25, float deviationHcho, float deviationVoc, uint32_t heartbeatMs);

  SendReason update(uint32_t nowMs, const EdgeSample& s);

  // Horário da amostra a enviar (válido quando update() != kNone).
  uint32_t pointMs() const { return pointMs_; }
  bool pointIsPrevious() const { return pointIsPrevious_; }

 private:
  SendReason sendPoint(uint32_t pointMs, bool previous, SendReason reason, uint32_t nowMs);

  SwingingDoor pm25_, hcho_, voc_;
  uint32_t heartbeatMs_;
  bool started_ = false;
  uint32_t prevSampleMs_ = 0;   // horário da amostra anterior
  uint32_t lastSentMs_ = 0;     // quando a última mensagem saiu
  uint32_t lastPointMs_ = 0;    // horário da última amostra enviada
  uint32_t pointMs_ = 0;
  bool pointIsPrevious_ = false;
  bool pmsWasValid_ = true;
};

}  // namespace edge
