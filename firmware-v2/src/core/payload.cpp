#include "payload.h"

#include <stdio.h>

namespace {

// Escreve o inteiro em out, ou "null" se não for positivo.
void intOrNull(char* out, size_t size, int32_t value) {
  if (value > 0) {
    snprintf(out, size, "%ld", static_cast<long>(value));
  } else {
    snprintf(out, size, "null");
  }
}

}  // namespace

int buildPayload(char* buf, size_t size, const Telemetry& t) {
  // Campos do PMS5003ST: valores, ou null se ele está sem leitura recente.
  char pms[160];
  if (t.pms_missing) {
    snprintf(pms, sizeof(pms),
             "\"pm1\":null,\"pm25\":null,\"pm10\":null,\"count_03um\":null,"
             "\"temperature\":null,\"humidity\":null,\"hcho\":null,\"iqar\":null");
  } else {
    snprintf(pms, sizeof(pms),
             "\"pm1\":%u,\"pm25\":%u,\"pm10\":%u,\"count_03um\":%u,"
             "\"temperature\":%.1f,\"humidity\":%.1f,\"hcho\":%.3f,\"iqar\":%d",
             t.pm1, t.pm25, t.pm10, t.count_03um,
             static_cast<double>(t.temperature), static_cast<double>(t.humidity),
             static_cast<double>(t.hcho), t.iqar);
  }
  char voc[12], nox[12], srawVoc[12], srawNox[12];
  intOrNull(voc, sizeof(voc), t.voc_index);
  intOrNull(nox, sizeof(nox), t.nox_index);
  intOrNull(srawVoc, sizeof(srawVoc), t.sraw_voc);
  intOrNull(srawNox, sizeof(srawNox), t.sraw_nox);
  char age[24] = "";
  if (t.age_ms > 0) snprintf(age, sizeof(age), ",\"age_ms\":%lu", static_cast<unsigned long>(t.age_ms));

  const int n = snprintf(buf, size,
      "{%s,"
      "\"voc_index\":%s,\"nox_index\":%s,\"sraw_voc\":%s,\"sraw_nox\":%s,"
      "\"uptime_s\":%lu,\"rssi\":%d%s}",
      pms, voc, nox, srawVoc, srawNox,
      static_cast<unsigned long>(t.uptime_s), t.rssi, age);
  if (n < 0 || static_cast<size_t>(n) >= size) return -1;
  return n;
}
