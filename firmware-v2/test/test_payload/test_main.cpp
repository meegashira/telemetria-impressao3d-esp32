// Testes do JSON publicado no tópico state (contrato com o backend, ver
// README.md). Rodar com: pio test -e native -f test_payload
#include <string.h>
#include <unity.h>

#include "core/payload.h"

void setUp() {}
void tearDown() {}

Telemetry exemplo() {
  Telemetry t = {};
  t.pm1 = 3; t.pm25 = 5; t.pm10 = 6; t.count_03um = 612;
  t.temperature = 24.8f; t.humidity = 55.2f; t.hcho = 0.012f; t.iqar = 13;
  t.voc_index = 102; t.nox_index = 1; t.sraw_voc = 29871; t.sraw_nox = 15320;
  t.uptime_s = 3605; t.rssi = -61;
  return t;
}

// Mesmo exemplo do README.md.
void test_payload_completo() {
  char buf[384];
  const int n = buildPayload(buf, sizeof(buf), exemplo());
  TEST_ASSERT_EQUAL_STRING(
      "{\"pm1\":3,\"pm25\":5,\"pm10\":6,\"count_03um\":612,"
      "\"temperature\":24.8,\"humidity\":55.2,\"hcho\":0.012,\"iqar\":13,"
      "\"voc_index\":102,\"nox_index\":1,\"sraw_voc\":29871,\"sraw_nox\":15320,"
      "\"uptime_s\":3605,\"rssi\":-61}",
      buf);
  TEST_ASSERT_EQUAL_INT((int)strlen(buf), n);
}

// Sem SGP41, ou com o algoritmo aprendendo (valor <= 0), os campos saem null.
void test_sgp41_indisponivel_vira_null() {
  Telemetry t = exemplo();
  t.voc_index = 0; t.nox_index = 0; t.sraw_voc = 0; t.sraw_nox = -1;
  char buf[384];
  TEST_ASSERT_GREATER_THAN(0, buildPayload(buf, sizeof(buf), t));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"voc_index\":null,\"nox_index\":null,\"sraw_voc\":null,\"sraw_nox\":null"));
}

// Temperatura negativa e arredondamentos.
void test_numeros_decimais() {
  Telemetry t = exemplo();
  t.temperature = -3.25f; t.humidity = 100.0f; t.hcho = 0.0f;
  char buf[384];
  buildPayload(buf, sizeof(buf), t);
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"temperature\":-3.2,"));  // -3.25 em float arredonda para -3.2
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"humidity\":100.0,"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"hcho\":0.000,"));
}

// Valores máximos cabem no buffer de 384 bytes usado no firmware.
void test_valores_maximos_cabem() {
  Telemetry t = {};
  t.pm1 = t.pm25 = t.pm10 = t.count_03um = 65535;
  t.temperature = -999.9f; t.humidity = 999.9f; t.hcho = 65.535f; t.iqar = 400;
  t.voc_index = t.nox_index = t.sraw_voc = t.sraw_nox = 2147483647;
  t.uptime_s = 4294967295u; t.rssi = -127; t.age_ms = 4294967295u;
  char buf[384];
  TEST_ASSERT_GREATER_THAN(0, buildPayload(buf, sizeof(buf), t));
}

// Buffer pequeno demais: retorna -1 (o firmware não publica JSON cortado).
void test_buffer_pequeno() {
  char buf[32];
  TEST_ASSERT_EQUAL_INT(-1, buildPayload(buf, sizeof(buf), exemplo()));
}

// age_ms > 0 (amostra anterior, no SDT) vai no fim do JSON; 0 não aparece.
void test_age_ms() {
  Telemetry t = exemplo();
  char buf[384];
  buildPayload(buf, sizeof(buf), t);
  TEST_ASSERT_NULL(strstr(buf, "age_ms"));
  t.age_ms = 10012;
  buildPayload(buf, sizeof(buf), t);
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"rssi\":-61,\"age_ms\":10012}"));
}

// PMS sem leitura recente: os campos dele saem null (não a última leitura);
// SGP41, uptime e RSSI continuam.
void test_pms_sem_leitura_vira_null() {
  Telemetry t = exemplo();
  t.pms_missing = true;
  char buf[384];
  const int n = buildPayload(buf, sizeof(buf), t);
  TEST_ASSERT_EQUAL_STRING(
      "{\"pm1\":null,\"pm25\":null,\"pm10\":null,\"count_03um\":null,"
      "\"temperature\":null,\"humidity\":null,\"hcho\":null,\"iqar\":null,"
      "\"voc_index\":102,\"nox_index\":1,\"sraw_voc\":29871,\"sraw_nox\":15320,"
      "\"uptime_s\":3605,\"rssi\":-61}",
      buf);
  TEST_ASSERT_EQUAL_INT((int)strlen(buf), n);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_payload_completo);
  RUN_TEST(test_sgp41_indisponivel_vira_null);
  RUN_TEST(test_numeros_decimais);
  RUN_TEST(test_valores_maximos_cabem);
  RUN_TEST(test_buffer_pequeno);
  RUN_TEST(test_age_ms);
  RUN_TEST(test_pms_sem_leitura_vira_null);
  return UNITY_END();
}
