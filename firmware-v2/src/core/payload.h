// Montagem do JSON publicado no tópico <prefixo>/<id>/state.
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native
//
// O formato é o contrato com o backend, documentado em README.md
// ("Formato das mensagens MQTT"). Ao mudar um campo aqui, atualize o README e
// o backend (backend/src/telemetria/payload.py).
#pragma once

#include <stddef.h>
#include <stdint.h>

struct Telemetry {
  uint16_t pm1;          // µg/m³, condição atmosférica
  uint16_t pm25;
  uint16_t pm10;
  uint16_t count_03um;   // partículas > 0,3 µm em 0,1 L
  float temperature;     // °C
  float humidity;        // % UR
  float hcho;            // mg/m³
  int iqar;              // IQAr instantâneo (indicativo)
  // Valores do SGP41: <= 0 significa indisponível (sem sensor ou algoritmo
  // ainda aprendendo) e é publicado como null.
  int32_t voc_index;
  int32_t nox_index;
  int32_t sraw_voc;
  int32_t sraw_nox;
  uint32_t uptime_s;
  int rssi;              // dBm
  // Há quanto tempo a leitura foi feita, em ms. 0 = agora (o campo não vai
  // para o JSON). O SDT envia a amostra anterior: aí o backend usa
  // "horário de recebimento - age_ms" como horário da leitura.
  uint32_t age_ms;
  // true quando o PMS5003ST está sem leitura recente (falha de comunicação,
  // sensor desligado): os campos dele (pm1 a iqar) são publicados como null, em vez
  // de repetir a última leitura como se fosse nova.
  bool pms_missing;
};

// Escreve o JSON em buf. Retorna o tamanho escrito, ou -1 se não couber.
int buildPayload(char* buf, size_t size, const Telemetry& t);
