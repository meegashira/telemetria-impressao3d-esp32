// Cenário sintético de uma impressão, para comparar envio bruto, deadband e
// SDT sobre a MESMA série. Rodar com: pio test -e native -f test_edge_scenario
//
// 3 h de PM2,5 a cada 10 s (1080 amostras): fundo de ~10 µg/m³ com ruído de
// ±2, e uma impressão de 40 min (1h às 1h40) em que o PM2,5 sobe até ~60 e
// depois decai. Parâmetros provisórios (os de config.h).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <unity.h>

#include "core/deadband.h"
#include "core/swinging_door.h"

using namespace edge;

void setUp() {}
void tearDown() {}

const uint32_t T = 10000;
const int N = 1080;
const int INICIO = 360, FIM = 600;  // impressão: amostras 360 a 600

// Ruído determinístico em [-2, 2] (o teste dá sempre o mesmo resultado).
float ruido(int i) {
  uint32_t x = static_cast<uint32_t>(i) * 2654435761u + 12345u;
  x ^= x >> 13;
  x *= 0x5bd1e995u;
  x ^= x >> 15;
  return (x % 4001) / 1000.0f - 2.0f;
}

float pm25(int i) {
  float base = 10.0f;
  if (i >= INICIO && i < FIM) {
    base += 50.0f * (1.0f - expf(-(i - INICIO) / 30.0f));  // sobe para ~60
  } else if (i >= FIM) {
    const float topo = 50.0f * (1.0f - expf(-(FIM - INICIO) / 30.0f));
    base += topo * expf(-(i - FIM) / 40.0f);                // decai depois
  }
  return base + ruido(i);
}

void test_deadband_reduz_e_preserva_o_pico() {
  Deadband d(DeadbandConfig{5.0f, 0.5f, 1, 600000});
  int envios = 0;
  float maiorEnviadoNaImpressao = 0;
  for (int i = 0; i < N; i++) {
    if (d.update(i * T, pm25(i)) != SendReason::kNone) {
      envios++;
      if (i >= INICIO && i < FIM && d.lastSent() > maiorEnviadoNaImpressao) {
        maiorEnviadoNaImpressao = d.lastSent();
      }
    }
  }
  printf("deadband: %d de %d amostras (%.1f %%), maior enviado na impressao = %.1f\n",
         envios, N, 100.0 * envios / N, maiorEnviadoNaImpressao);
  TEST_ASSERT_LESS_THAN_INT(N / 10, envios);              // menos de 10 % do bruto
  TEST_ASSERT_GREATER_THAN_FLOAT(50.0f, maiorEnviadoNaImpressao);  // pico chegou
}

void test_sdt_reduz_e_preserva_o_pico() {
  SwingingDoor s(SdtConfig{5.0f, 600000});
  int guardados = 0;
  float maiorGuardadoNaImpressao = 0;
  for (int i = 0; i < N; i++) {
    if (s.update(i * T, pm25(i))) {
      guardados++;
      const Point p = s.archived();
      const int idx = static_cast<int>(p.tMs / T);
      if (idx >= INICIO && idx < FIM && p.value > maiorGuardadoNaImpressao) {
        maiorGuardadoNaImpressao = p.value;
      }
    }
  }
  printf("SDT:      %d de %d amostras (%.1f %%), maior guardado na impressao = %.1f\n",
         guardados, N, 100.0 * guardados / N, maiorGuardadoNaImpressao);
  TEST_ASSERT_LESS_THAN_INT(N / 10, guardados);
  TEST_ASSERT_GREATER_THAN_FLOAT(50.0f, maiorGuardadoNaImpressao);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_deadband_reduz_e_preserva_o_pico);
  RUN_TEST(test_sdt_reduz_e_preserva_o_pico);
  return UNITY_END();
}
