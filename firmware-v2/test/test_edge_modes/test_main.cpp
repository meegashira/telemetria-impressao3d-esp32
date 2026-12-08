// Testes dos modos de envio (vários sensores, mensagem completa).
// Rodar com: pio test -e native -f test_edge_modes
#include <stdint.h>
#include <unity.h>

#include "core/edge_modes.h"

using namespace edge;

void setUp() {}
void tearDown() {}

const uint32_t T = 10000;
const uint32_t HB = 600000;  // heartbeat de 10 min

// Sem suavização nem histerese: limiares 5 (PM2,5), 0,01 (HCHO) e 10 (VOC).
DeadbandMode deadband() {
  return DeadbandMode(DeadbandConfig{5.0f, 1.0f, 1, 0}, DeadbandConfig{0.01f, 1.0f, 1, 0},
                      DeadbandConfig{10.0f, 1.0f, 1, 0}, HB);
}
SdtMode sdt() { return SdtMode(5.0f, 0.01f, 10.0f, HB); }

EdgeSample amostra(float pm25, float hcho = 0.010f, float voc = 100.0f, bool vocValid = true) {
  return EdgeSample{pm25, hcho, voc, vocValid};
}

// PMS sem leitura recente (falha de comunicação): PM2,5 e HCHO não valem.
EdgeSample semPms(float voc = 100.0f) {
  EdgeSample s = amostra(0, 0, voc);
  s.pmsValid = false;
  return s;
}

// --- Deadband ------------------------------------------------------------------

void test_deadband_primeira_amostra() {
  DeadbandMode m = deadband();
  TEST_ASSERT_EQUAL(SendReason::kFirst, m.update(0, amostra(20)));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(T, amostra(21)));
}

// Basta um sensor sair da banda para enviar.
void test_deadband_um_sensor_dispara() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(T, amostra(20, 0.025f)));  // só o HCHO mudou
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(20, 0.025f, 120)));  // só o VOC
}

// Quando um sensor dispara, a mensagem leva todos: a referência dos outros
// também é atualizada (não dispara de novo por uma variação já enviada).
void test_deadband_referencia_de_todos_atualiza() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(T, amostra(24)));          // PM2,5 +4: fica
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(24, 0.03f)));  // HCHO dispara; PM2,5 = 24 vai junto
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(3 * T, amostra(26, 0.03f)));    // |26 - 24| < 5
}

// VOC inválido (aprendendo) não dispara; a primeira leitura válida dispara.
void test_deadband_voc_valido_depois() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20, 0.01f, 0, false));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(T, amostra(20, 0.01f, 0, false)));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(20, 0.01f, 95, true)));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(3 * T, amostra(20, 0.01f, 99, true)));
}

void test_deadband_heartbeat_do_modo() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20));
  for (uint32_t t = T; t < HB; t += T) TEST_ASSERT_EQUAL(SendReason::kNone, m.update(t, amostra(20)));
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, m.update(HB, amostra(20)));
}

// --- SDT -----------------------------------------------------------------------

void test_sdt_primeira_amostra_e_atual() {
  SdtMode m = sdt();
  TEST_ASSERT_EQUAL(SendReason::kFirst, m.update(0, amostra(20)));
  TEST_ASSERT_FALSE(m.pointIsPrevious());
  TEST_ASSERT_EQUAL_UINT32(0, m.pointMs());
}

// Degrau no PM2,5: envia a amostra ANTERIOR ao degrau, com o horário dela.
void test_sdt_degrau_envia_anterior() {
  SdtMode m = sdt();
  m.update(0, amostra(20));
  for (int i = 1; i <= 5; i++) TEST_ASSERT_EQUAL(SendReason::kNone, m.update(i * T, amostra(20)));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(6 * T, amostra(40)));
  TEST_ASSERT_TRUE(m.pointIsPrevious());
  TEST_ASSERT_EQUAL_UINT32(5 * T, m.pointMs());
}

// Um sensor qualquer basta (aqui o HCHO).
void test_sdt_um_sensor_dispara() {
  SdtMode m = sdt();
  m.update(0, amostra(20));
  m.update(T, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(20, 0.05f)));
  TEST_ASSERT_EQUAL_UINT32(T, m.pointMs());
}

// Dois sensores mudando juntos geram UMA mensagem (a mesma amostra anterior).
void test_sdt_dois_sensores_uma_mensagem() {
  SdtMode m = sdt();
  m.update(0, amostra(20));
  m.update(T, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(40, 0.05f)));
  TEST_ASSERT_EQUAL_UINT32(T, m.pointMs());
}

// A amostra enviada pelo heartbeat não é enviada de novo quando o SDT a guarda
// em seguida.
void test_sdt_nao_repete_amostra_do_heartbeat() {
  SdtMode m = sdt();
  m.update(0, amostra(20));
  for (uint32_t t = T; t < HB; t += T) m.update(t, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kHeartbeat, m.update(HB, amostra(20)));
  TEST_ASSERT_FALSE(m.pointIsPrevious());
  // Degrau logo depois: a "anterior" seria a do heartbeat, já enviada.
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(HB + T, amostra(40)));
}

// VOC ficando válido: a primeira leitura válida é enviada (amostra atual).
void test_sdt_voc_valido_depois() {
  SdtMode m = sdt();
  m.update(0, amostra(20, 0.01f, 0, false));
  m.update(T, amostra(20, 0.01f, 0, false));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(20, 0.01f, 95, true)));
  TEST_ASSERT_FALSE(m.pointIsPrevious());
  TEST_ASSERT_EQUAL_UINT32(2 * T, m.pointMs());
}

// --- PMS caindo e voltando ---------------------------------------------------

// Deadband: a queda do PMS dispara um envio (o receptor recebe os null);
// durante a falha, nada; a volta dispara outro, mesmo com o valor igual ao de
// antes (o receptor não sabe disso).
void test_deadband_pms_cai_e_volta() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20));
  m.update(T, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, semPms()));
  for (uint32_t t = 3 * T; t < 10 * T; t += T) TEST_ASSERT_EQUAL(SendReason::kNone, m.update(t, semPms()));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(10 * T, amostra(20)));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(11 * T, amostra(21)));
  // A nova referência é a da volta: 20 + 5 dispara.
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(12 * T, amostra(25)));
}

// Deadband: durante a falha do PMS o VOC continua disparando sozinho.
void test_deadband_sem_pms_voc_continua() {
  DeadbandMode m = deadband();
  m.update(0, amostra(20));
  m.update(T, semPms(100));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(2 * T, semPms(105)));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(3 * T, semPms(115)));
}

// Deadband: PMS sem leitura desde o início; a primeira leitura dele é enviada.
void test_deadband_pms_chega_depois() {
  DeadbandMode m = deadband();
  TEST_ASSERT_EQUAL(SendReason::kFirst, m.update(0, semPms()));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(T, semPms()));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, amostra(20)));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(3 * T, amostra(20)));
}

// SDT: a queda envia a amostra ATUAL (com os null), não a anterior; a volta
// envia a primeira amostra nova, e as portas recomeçam nela.
void test_sdt_pms_cai_e_volta() {
  SdtMode m = sdt();
  m.update(0, amostra(20));
  m.update(T, amostra(20));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(2 * T, semPms()));
  TEST_ASSERT_FALSE(m.pointIsPrevious());
  TEST_ASSERT_EQUAL_UINT32(2 * T, m.pointMs());
  for (uint32_t t = 3 * T; t < 10 * T; t += T) TEST_ASSERT_EQUAL(SendReason::kNone, m.update(t, semPms()));
  TEST_ASSERT_EQUAL(SendReason::kChange, m.update(10 * T, amostra(30)));
  TEST_ASSERT_FALSE(m.pointIsPrevious());
  TEST_ASSERT_EQUAL_UINT32(10 * T, m.pointMs());
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(11 * T, amostra(30)));
  TEST_ASSERT_EQUAL(SendReason::kNone, m.update(12 * T, amostra(30)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_deadband_primeira_amostra);
  RUN_TEST(test_deadband_um_sensor_dispara);
  RUN_TEST(test_deadband_referencia_de_todos_atualiza);
  RUN_TEST(test_deadband_voc_valido_depois);
  RUN_TEST(test_deadband_heartbeat_do_modo);
  RUN_TEST(test_sdt_primeira_amostra_e_atual);
  RUN_TEST(test_sdt_degrau_envia_anterior);
  RUN_TEST(test_sdt_um_sensor_dispara);
  RUN_TEST(test_sdt_dois_sensores_uma_mensagem);
  RUN_TEST(test_sdt_nao_repete_amostra_do_heartbeat);
  RUN_TEST(test_sdt_voc_valido_depois);
  RUN_TEST(test_deadband_pms_cai_e_volta);
  RUN_TEST(test_deadband_sem_pms_voc_continua);
  RUN_TEST(test_deadband_pms_chega_depois);
  RUN_TEST(test_sdt_pms_cai_e_volta);
  return UNITY_END();
}
