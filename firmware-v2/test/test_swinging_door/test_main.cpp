// Testes do Swinging Door Trending. Rodar com: pio test -e native -f test_swinging_door
#include <stdint.h>
#include <unity.h>

#include "core/swinging_door.h"

using edge::Point;
using edge::SdtConfig;
using edge::SwingingDoor;

void setUp() {}
void tearDown() {}

const uint32_t T = 10000;  // uma amostra a cada 10 s

void test_primeira_amostra_e_guardada() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  TEST_ASSERT_TRUE(s.update(0, 20));
  TEST_ASSERT_EQUAL_UINT32(0, s.archived().tMs);
  TEST_ASSERT_EQUAL_FLOAT(20, s.archived().value);
}

// Sinal constante: nada é guardado depois do primeiro ponto.
void test_constante_nao_guarda() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 20);
  for (int i = 1; i <= 100; i++) TEST_ASSERT_FALSE(s.update(i * T, 20));
}

// Rampa reta: a tendência não muda, nada é guardado no meio (o deadband com
// limiar 1 enviaria a cada 1 unidade). Diferença central entre os dois.
void test_rampa_nao_guarda() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 0);
  for (int i = 1; i <= 100; i++) TEST_ASSERT_FALSE(s.update(i * T, 0.5f * i));
}

// Ruído menor que E em torno de um nível: nada é guardado.
void test_ruido_menor_que_e_nao_guarda() {
  SwingingDoor s(SdtConfig{3.0f, 0});
  s.update(0, 20);
  const float ruido[] = {21.5f, 18.7f, 22.1f, 19.0f, 21.9f, 18.2f, 20.4f, 19.1f};
  for (int i = 0; i < 8; i++) TEST_ASSERT_FALSE(s.update((i + 1) * T, ruido[i]));
}

// Degrau: quando a amostra depois do degrau chega, o ponto guardado é o ANTERIOR
// a ela (o último antes do degrau), com o horário dele.
void test_degrau_guarda_ponto_anterior() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 20);
  for (int i = 1; i <= 5; i++) TEST_ASSERT_FALSE(s.update(i * T, 20));
  TEST_ASSERT_TRUE(s.update(6 * T, 40));
  TEST_ASSERT_EQUAL_UINT32(5 * T, s.archived().tMs);
  TEST_ASSERT_EQUAL_FLOAT(20, s.archived().value);
  // O nível novo (40) é guardado quando a tendência muda de novo.
  TEST_ASSERT_TRUE(s.update(7 * T, 40));
  TEST_ASSERT_EQUAL_UINT32(6 * T, s.archived().tMs);
  TEST_ASSERT_EQUAL_FLOAT(40, s.archived().value);
}

// Pico de uma única amostra: o valor do pico é guardado (com uma amostra de
// atraso, quando o sinal volta).
void test_pico_isolado_e_preservado() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 20);
  for (int i = 1; i <= 5; i++) s.update(i * T, 20);
  s.update(6 * T, 60);                    // pico: guarda o ponto antes dele
  TEST_ASSERT_TRUE(s.update(7 * T, 20));  // voltou: guarda o pico
  TEST_ASSERT_EQUAL_UINT32(6 * T, s.archived().tMs);
  TEST_ASSERT_EQUAL_FLOAT(60, s.archived().value);
}

// Intervalo máximo: sem mudança de tendência, guarda a amostra atual a cada 10 min.
void test_intervalo_maximo() {
  SwingingDoor s(SdtConfig{1.0f, 600000});
  s.update(0, 20);
  for (uint32_t t = T; t < 600000; t += T) TEST_ASSERT_FALSE(s.update(t, 20));
  TEST_ASSERT_TRUE(s.update(600000, 20));
  TEST_ASSERT_EQUAL_UINT32(600000, s.archived().tMs);
  TEST_ASSERT_FALSE(s.update(610000, 20));
}

// A última amostra não guardada fica disponível como pendente.
void test_pendente() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 20);
  TEST_ASSERT_FALSE(s.hasPending());
  s.update(T, 20.5f);
  TEST_ASSERT_TRUE(s.hasPending());
  TEST_ASSERT_EQUAL_FLOAT(20.5f, s.pending().value);
}

// Horário repetido é ignorado (evita divisão por zero).
void test_horario_repetido() {
  SwingingDoor s(SdtConfig{1.0f, 0});
  s.update(0, 20);
  TEST_ASSERT_FALSE(s.update(0, 99));
  s.update(T, 20);
  TEST_ASSERT_FALSE(s.update(T, 99));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_primeira_amostra_e_guardada);
  RUN_TEST(test_constante_nao_guarda);
  RUN_TEST(test_rampa_nao_guarda);
  RUN_TEST(test_ruido_menor_que_e_nao_guarda);
  RUN_TEST(test_degrau_guarda_ponto_anterior);
  RUN_TEST(test_pico_isolado_e_preservado);
  RUN_TEST(test_intervalo_maximo);
  RUN_TEST(test_pendente);
  RUN_TEST(test_horario_repetido);
  return UNITY_END();
}
