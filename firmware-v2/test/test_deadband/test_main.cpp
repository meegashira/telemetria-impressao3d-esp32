// Testes do deadband. Rodar com: pio test -e native -f test_deadband
#include <stdint.h>
#include <unity.h>

#include "core/deadband.h"

using edge::Deadband;
using edge::DeadbandConfig;
using edge::SendReason;

void setUp() {}
void tearDown() {}

// Sem suavização, sem histerese e sem heartbeat: só a banda morta.
DeadbandConfig simples(float limiar) { return DeadbandConfig{limiar, 1.0f, 1, 0}; }

void test_primeira_leitura_e_enviada() {
  Deadband d(simples(5));
  TEST_ASSERT_EQUAL(SendReason::kFirst, d.update(0, 20));
  TEST_ASSERT_EQUAL_FLOAT(20, d.lastSent());
}

// O exemplo da explicação: limiar 5 em torno do último valor ENVIADO.
void test_banda_morta_em_torno_do_ultimo_enviado() {
  Deadband d(simples(5));
  d.update(0, 20);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(10000, 21));
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(20000, 23));
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(30000, 27));  // |27 - 20| >= 5
  TEST_ASSERT_EQUAL_FLOAT(27, d.lastSent());
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(40000, 26));    // |26 - 27| < 5
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(50000, 21));  // queda também conta
}

// Exatamente no limiar já conta como mudança.
void test_limiar_inclusivo() {
  Deadband d(simples(5));
  d.update(0, 20);
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(10000, 25));
}

// Variação lenta: pequenas mudanças que se acumulam acabam sendo enviadas,
// porque a comparação é com o último enviado, não com a leitura anterior.
void test_deriva_lenta_e_detectada() {
  Deadband d(simples(5));
  d.update(0, 20);
  int envios = 0;
  for (int i = 1; i <= 10; i++) {
    if (d.update(i * 10000, 20 + i) != SendReason::kNone) envios++;  // +1 por amostra
  }
  TEST_ASSERT_EQUAL_INT(2, envios);  // em 25 e em 30
}

// EMA com alfa 0,5: um degrau de 0 para 10 aparece aos poucos (5; 7,5; 8,75...).
void test_ema_suaviza_o_degrau() {
  Deadband d(DeadbandConfig{6.0f, 0.5f, 1, 0});
  d.update(0, 0);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(10000, 10));    // filtrado = 5
  TEST_ASSERT_EQUAL_FLOAT(5.0f, d.filtered());
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(20000, 10));  // filtrado = 7,5
  TEST_ASSERT_EQUAL_FLOAT(7.5f, d.lastSent());                  // envia o valor filtrado
}

// Ruído menor que o limiar em torno de um nível constante: nenhum envio.
void test_ruido_abaixo_do_limiar_nao_envia() {
  Deadband d(simples(5));
  d.update(0, 20);
  const float ruido[] = {21.5f, 18.7f, 22.1f, 19.0f, 23.9f, 16.2f, 20.4f, 18.1f};
  for (int i = 0; i < 8; i++) {
    TEST_ASSERT_EQUAL(SendReason::kNone, d.update((i + 1) * 10000, ruido[i]));
  }
}

// Histerese por confirmação (3 amostras): um pico isolado não é enviado...
void test_confirmacao_ignora_pico_isolado() {
  Deadband d(DeadbandConfig{5.0f, 1.0f, 3, 0});
  d.update(0, 20);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(10000, 40));  // 1ª fora
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(20000, 20));  // voltou: zera
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(30000, 40));  // 1ª fora de novo
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(40000, 40));  // 2ª
}

// ...mas uma mudança que se mantém é enviada na 3ª amostra seguida.
void test_confirmacao_envia_mudanca_sustentada() {
  Deadband d(DeadbandConfig{5.0f, 1.0f, 3, 0});
  d.update(0, 20);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(10000, 40));
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(20000, 41));
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(30000, 42));
  TEST_ASSERT_EQUAL_FLOAT(42, d.lastSent());
}

// Sem histerese, ruído que cruza o limiar dispara a cada oscilação; com
// confirmação de 2 amostras, não.
void test_confirmacao_evita_disparos_repetidos() {
  const float oscila[] = {25.2f, 19.8f, 25.1f, 20.0f, 25.3f, 19.9f};
  Deadband sem(simples(5));
  Deadband com(DeadbandConfig{5.0f, 1.0f, 2, 0});
  sem.update(0, 20);
  com.update(0, 20);
  int enviosSem = 0, enviosCom = 0;
  for (int i = 0; i < 6; i++) {
    if (sem.update((i + 1) * 10000, oscila[i]) != SendReason::kNone) enviosSem++;
    if (com.update((i + 1) * 10000, oscila[i]) != SendReason::kNone) enviosCom++;
  }
  TEST_ASSERT_EQUAL_INT(6, enviosSem);
  TEST_ASSERT_EQUAL_INT(0, enviosCom);
}

// Heartbeat: sem variação, envia a cada 10 min.
void test_heartbeat() {
  Deadband d(DeadbandConfig{5.0f, 1.0f, 1, 600000});
  d.update(0, 20);
  for (uint32_t t = 10000; t < 600000; t += 10000) {
    TEST_ASSERT_EQUAL(SendReason::kNone, d.update(t, 20));
  }
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, d.update(600000, 20));
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(610000, 20));       // contagem recomeça
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, d.update(1200000, 20));
}

// Um envio por mudança também reinicia a contagem do heartbeat.
void test_mudanca_reinicia_heartbeat() {
  Deadband d(DeadbandConfig{5.0f, 1.0f, 1, 600000});
  d.update(0, 20);
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(500000, 30));
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(600000, 30));
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, d.update(1100000, 30));
}

// Heartbeat continua certo quando millis() dá a volta.
void test_heartbeat_na_volta_do_contador() {
  Deadband d(DeadbandConfig{5.0f, 1.0f, 1, 600000});
  const uint32_t t0 = 0xFFFFFFFFu - 299999u;  // 5 min antes da volta
  d.update(t0, 20);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(t0 + 599999u, 20));
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, d.update(t0 + 600000u, 20));
}

// Valores negativos (ex.: temperatura) funcionam do mesmo jeito.
void test_valores_negativos() {
  Deadband d(simples(1.0f));
  d.update(0, -3.0f);
  TEST_ASSERT_EQUAL(SendReason::kNone, d.update(10000, -3.5f));
  TEST_ASSERT_EQUAL(SendReason::kChange, d.update(20000, -4.2f));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_primeira_leitura_e_enviada);
  RUN_TEST(test_banda_morta_em_torno_do_ultimo_enviado);
  RUN_TEST(test_limiar_inclusivo);
  RUN_TEST(test_deriva_lenta_e_detectada);
  RUN_TEST(test_ema_suaviza_o_degrau);
  RUN_TEST(test_ruido_abaixo_do_limiar_nao_envia);
  RUN_TEST(test_confirmacao_ignora_pico_isolado);
  RUN_TEST(test_confirmacao_envia_mudanca_sustentada);
  RUN_TEST(test_confirmacao_evita_disparos_repetidos);
  RUN_TEST(test_heartbeat);
  RUN_TEST(test_mudanca_reinicia_heartbeat);
  RUN_TEST(test_heartbeat_na_volta_do_contador);
  RUN_TEST(test_valores_negativos);
  return UNITY_END();
}
