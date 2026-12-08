// Testes do IQAr (CONAMA 506/2024). Rodar com: pio test -e native -f test_iqar
#include <string.h>
#include <unity.h>

#include "core/iqar.h"

void setUp() {}
void tearDown() {}

// Exemplo do próprio documento do MMA (jan/2025): MP10 = 210 µg/m³ -> 168.
void test_exemplo_do_documento_mma() { TEST_ASSERT_EQUAL_INT(168, iqar::forPM10(210)); }

// Fim e início de cada faixa do MP2,5 (0-15, 16-50, 51-75, 76-125, 126-300).
void test_limites_das_faixas_pm25() {
  TEST_ASSERT_EQUAL_INT(0, iqar::forPM25(0));
  TEST_ASSERT_EQUAL_INT(40, iqar::forPM25(15));
  TEST_ASSERT_EQUAL_INT(41, iqar::forPM25(16));
  TEST_ASSERT_EQUAL_INT(80, iqar::forPM25(50));
  TEST_ASSERT_EQUAL_INT(81, iqar::forPM25(51));
  TEST_ASSERT_EQUAL_INT(120, iqar::forPM25(75));
  TEST_ASSERT_EQUAL_INT(121, iqar::forPM25(76));
  TEST_ASSERT_EQUAL_INT(200, iqar::forPM25(125));
  TEST_ASSERT_EQUAL_INT(201, iqar::forPM25(126));
  TEST_ASSERT_EQUAL_INT(400, iqar::forPM25(300));
}

// Fim e início de cada faixa do MP10 (0-45, 46-100, 101-150, 151-250, 251-600).
void test_limites_das_faixas_pm10() {
  TEST_ASSERT_EQUAL_INT(40, iqar::forPM10(45));
  TEST_ASSERT_EQUAL_INT(41, iqar::forPM10(46));
  TEST_ASSERT_EQUAL_INT(80, iqar::forPM10(100));
  TEST_ASSERT_EQUAL_INT(120, iqar::forPM10(150));
  TEST_ASSERT_EQUAL_INT(200, iqar::forPM10(250));
  TEST_ASSERT_EQUAL_INT(400, iqar::forPM10(600));
}

// Valores reais medidos pelo nó (conferidos à mão com a Equação 1).
void test_valores_intermediarios() {
  TEST_ASSERT_EQUAL_INT(47, iqar::forPM25(21));  // 41 + 39/34 * 5  = 46,7
  TEST_ASSERT_EQUAL_INT(56, iqar::forPM25(29));  // 41 + 39/34 * 13 = 55,9
  TEST_ASSERT_EQUAL_INT(58, iqar::forPM25(31));  // 41 + 39/34 * 15 = 58,2
}

// Acima da última faixa o índice fica limitado a 400.
void test_acima_da_ultima_faixa() {
  TEST_ASSERT_EQUAL_INT(400, iqar::forPM25(500));
  TEST_ASSERT_EQUAL_INT(400, iqar::forPM10(1000));
  TEST_ASSERT_EQUAL_INT(400, iqar::forPM25(65535));
}

// O IQAr divulgado é o maior entre MP2,5 e MP10.
void test_maior_entre_os_poluentes() {
  TEST_ASSERT_EQUAL_INT(iqar::forPM25(20), iqar::calculate(20, 30));   // MP2,5 domina
  TEST_ASSERT_EQUAL_INT(iqar::forPM10(140), iqar::calculate(10, 140)); // MP10 domina
}

void test_classes() {
  TEST_ASSERT_EQUAL_STRING("N1 - Boa", iqar::category(0));
  TEST_ASSERT_EQUAL_STRING("N1 - Boa", iqar::category(40));
  TEST_ASSERT_EQUAL_STRING("N2 - Moderada", iqar::category(41));
  TEST_ASSERT_EQUAL_STRING("N3 - Ruim", iqar::category(120));
  TEST_ASSERT_EQUAL_STRING("N4 - Muito Ruim", iqar::category(121));
  TEST_ASSERT_EQUAL_STRING("N4 - Muito Ruim", iqar::category(200));
  TEST_ASSERT_EQUAL_STRING("N5 - Pessima", iqar::category(201));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_exemplo_do_documento_mma);
  RUN_TEST(test_limites_das_faixas_pm25);
  RUN_TEST(test_limites_das_faixas_pm10);
  RUN_TEST(test_valores_intermediarios);
  RUN_TEST(test_acima_da_ultima_faixa);
  RUN_TEST(test_maior_entre_os_poluentes);
  RUN_TEST(test_classes);
  return UNITY_END();
}
