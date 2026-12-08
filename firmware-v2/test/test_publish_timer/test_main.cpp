// Testes da cadência de envio. Rodar com: pio test -e native -f test_publish_timer
#include <stdint.h>
#include <unity.h>

#include "core/publish_timer.h"

void setUp() {}
void tearDown() {}

// O primeiro envio sai imediatamente (assim que há dado e conexão).
void test_primeiro_envio_imediato() {
  PublishTimer t(10000);
  TEST_ASSERT_TRUE(t.due(3500));
  TEST_ASSERT_FALSE(t.due(3501));
  TEST_ASSERT_FALSE(t.due(13499));
  TEST_ASSERT_TRUE(t.due(13500));
}

// Atrasos do laço não se acumulam: com o laço atrasando 10 a 59 ms por volta,
// o envio número N sai sempre entre o horário previsto e 60 ms depois.
void test_cadencia_sem_deriva() {
  PublishTimer t(10000);
  uint32_t now = 1000;
  uint32_t sent = 0;
  uint32_t step = 10;
  for (; sent < 360;) {  // 1 hora de envios
    if (t.due(now)) {
      const uint32_t expected = 1000 + sent * 10000;
      TEST_ASSERT_UINT32_WITHIN(30, expected + 30, now);  // [expected, expected + 60]
      sent++;
    }
    step = 10 + (step * 7 + 3) % 50;  // atraso pseudoaleatório de 10 a 59 ms
    now += step;
  }
}

// Depois de ficar mais de um intervalo sem enviar (queda do Wi-Fi), realinha
// em "agora" e não dispara envios atrasados em sequência.
void test_realinha_depois_de_queda() {
  PublishTimer t(10000);
  TEST_ASSERT_TRUE(t.due(0));
  TEST_ASSERT_TRUE(t.due(10000));
  TEST_ASSERT_TRUE(t.due(65000));    // voltou depois de 55 s
  TEST_ASSERT_FALSE(t.due(65010));   // sem rajada
  TEST_ASSERT_FALSE(t.due(74999));
  TEST_ASSERT_TRUE(t.due(75000));    // nova cadência a partir de 65 s
}

// Um atraso menor que dois intervalos mantém a grade original.
void test_atraso_curto_mantem_a_grade() {
  PublishTimer t(10000);
  TEST_ASSERT_TRUE(t.due(0));
  TEST_ASSERT_TRUE(t.due(15000));    // 5 s atrasado
  TEST_ASSERT_FALSE(t.due(19999));
  TEST_ASSERT_TRUE(t.due(20000));    // volta para a grade de 10 em 10 s
}

// millis() dá a volta em ~49,7 dias; a cadência continua certa.
void test_volta_do_contador() {
  PublishTimer t(10000);
  const uint32_t nearWrap = 0xFFFFFFFFu - 4999u;  // 5 s antes da volta
  TEST_ASSERT_TRUE(t.due(nearWrap));
  TEST_ASSERT_FALSE(t.due(nearWrap + 9999u));     // já deu a volta
  TEST_ASSERT_TRUE(t.due(nearWrap + 10000u));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_primeiro_envio_imediato);
  RUN_TEST(test_cadencia_sem_deriva);
  RUN_TEST(test_realinha_depois_de_queda);
  RUN_TEST(test_atraso_curto_mantem_a_grade);
  RUN_TEST(test_volta_do_contador);
  return UNITY_END();
}
