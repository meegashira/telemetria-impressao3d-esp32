// Testes unitários do parser do PMS5003ST (ambiente native, sem hardware).
// Rodar com: pio test -e native
#include <string.h>
#include <unity.h>

#include "core/pms5003st.h"

namespace {

// Valores dos 17 campos de 16 bits ("Dado 1" a "Dado 17") usados nos testes.
struct Fields {
  uint16_t d[17];
};

Fields defaultFields() {
  Fields f = {{
      11, 22, 33,           // PM1.0/2.5/10 CF=1
      10, 20, 30,           // PM1.0/2.5/10 atmosférico
      1500, 400, 90, 12, 3, 1,  // contagens > 0,3/0,5/1/2,5/5/10 um
      45,                   // HCHO = 0,045 mg/m3
      253,                  // T = 25,3 °C
      587,                  // UR = 58,7 %
      0,                    // reservado
      0x9100,               // versão 0x91, erro 0x00
  }};
  return f;
}

// Monta um quadro de 40 bytes no formato do datasheet. O checksum é calculado
// aqui de forma independente do código de produção (soma simples dos 38 bytes).
void buildFrame(const Fields& f, uint8_t out[pms::kFrameSize]) {
  out[0] = 0x42;
  out[1] = 0x4D;
  out[2] = 0x00;
  out[3] = 0x24;  // 36
  for (int i = 0; i < 17; ++i) {
    out[4 + 2 * i] = static_cast<uint8_t>(f.d[i] >> 8);
    out[5 + 2 * i] = static_cast<uint8_t>(f.d[i] & 0xFF);
  }
  unsigned sum = 0;
  for (int i = 0; i < 38; ++i) sum += out[i];
  out[38] = static_cast<uint8_t>((sum >> 8) & 0xFF);
  out[39] = static_cast<uint8_t>(sum & 0xFF);
}

// Alimenta o parser com um bloco de bytes e devolve quantos quadros válidos saíram.
int feedAll(pms::Parser& p, const uint8_t* data, size_t n) {
  int ok = 0;
  for (size_t i = 0; i < n; ++i) {
    if (p.feed(data[i]) == pms::Status::kFrameOk) ++ok;
  }
  return ok;
}

}  // namespace

void setUp() {}
void tearDown() {}

// Checksum de um quadro escrito à mão byte a byte (vetor de referência fixo).
void test_checksum_vetor_fixo() {
  uint8_t frame[pms::kFrameSize] = {0};
  frame[0] = 0x42;
  frame[1] = 0x4D;
  frame[2] = 0x00;
  frame[3] = 0x24;
  frame[5] = 0x05;   // Dado 1 = 5
  frame[29] = 0x64;  // Dado 13 (HCHO) = 100
  // 0x42 + 0x4D + 0x24 + 0x05 + 0x64 = 66 + 77 + 36 + 5 + 100 = 284 = 0x011C
  TEST_ASSERT_EQUAL_HEX16(0x011C, pms::computeChecksum(frame));
}

void test_quadro_valido_decodifica_todos_os_campos() {
  uint8_t frame[pms::kFrameSize];
  buildFrame(defaultFields(), frame);

  pms::Parser p;
  for (size_t i = 0; i < pms::kFrameSize - 1; ++i) {
    TEST_ASSERT_EQUAL(pms::Status::kIncomplete, p.feed(frame[i]));
  }
  TEST_ASSERT_EQUAL(pms::Status::kFrameOk, p.feed(frame[pms::kFrameSize - 1]));

  const pms::Reading& r = p.reading();
  TEST_ASSERT_EQUAL_UINT16(11, r.pm1_0_cf1);
  TEST_ASSERT_EQUAL_UINT16(22, r.pm2_5_cf1);
  TEST_ASSERT_EQUAL_UINT16(33, r.pm10_cf1);
  TEST_ASSERT_EQUAL_UINT16(10, r.pm1_0_atm);
  TEST_ASSERT_EQUAL_UINT16(20, r.pm2_5_atm);
  TEST_ASSERT_EQUAL_UINT16(30, r.pm10_atm);
  TEST_ASSERT_EQUAL_UINT16(1500, r.count_0_3um);
  TEST_ASSERT_EQUAL_UINT16(400, r.count_0_5um);
  TEST_ASSERT_EQUAL_UINT16(90, r.count_1_0um);
  TEST_ASSERT_EQUAL_UINT16(12, r.count_2_5um);
  TEST_ASSERT_EQUAL_UINT16(3, r.count_5_0um);
  TEST_ASSERT_EQUAL_UINT16(1, r.count_10um);
  TEST_ASSERT_EQUAL_UINT16(45, r.hcho_raw);
  TEST_ASSERT_EQUAL_INT16(253, r.temperature_deci_c);
  TEST_ASSERT_EQUAL_UINT16(587, r.humidity_deci_pct);
  TEST_ASSERT_EQUAL_HEX8(0x91, r.firmware_version);
  TEST_ASSERT_EQUAL_HEX8(0x00, r.error_code);

  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.045f, pms::hchoMgPerM3(r));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 25.3f, pms::temperatureC(r));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 58.7f, pms::humidityPct(r));
  TEST_ASSERT_EQUAL_UINT32(1, p.framesOk());
}

void test_temperatura_negativa() {
  Fields f = defaultFields();
  f.d[13] = static_cast<uint16_t>(-53);  // -5,3 °C em complemento de dois (0xFFCB)
  uint8_t frame[pms::kFrameSize];
  buildFrame(f, frame);

  pms::Reading r;
  TEST_ASSERT_TRUE(pms::decodeFrame(frame, r));
  TEST_ASSERT_EQUAL_INT16(-53, r.temperature_deci_c);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, -5.3f, pms::temperatureC(r));
}

void test_codigo_de_erro_do_sensor() {
  Fields f = defaultFields();
  f.d[16] = 0x91A5;
  uint8_t frame[pms::kFrameSize];
  buildFrame(f, frame);

  pms::Reading r;
  TEST_ASSERT_TRUE(pms::decodeFrame(frame, r));
  TEST_ASSERT_EQUAL_HEX8(0x91, r.firmware_version);
  TEST_ASSERT_EQUAL_HEX8(0xA5, r.error_code);
}

void test_checksum_invalido_e_rejeitado() {
  uint8_t frame[pms::kFrameSize];
  buildFrame(defaultFields(), frame);
  frame[39] ^= 0x01;  // corrompe o checksum

  pms::Reading r;
  memset(&r, 0, sizeof(r));
  TEST_ASSERT_FALSE(pms::decodeFrame(frame, r));
  TEST_ASSERT_EQUAL_UINT16(0, r.pm2_5_atm);  // saída intacta

  pms::Parser p;
  pms::Status last = pms::Status::kIncomplete;
  for (size_t i = 0; i < pms::kFrameSize; ++i) last = p.feed(frame[i]);
  TEST_ASSERT_EQUAL(pms::Status::kBadChecksum, last);
  TEST_ASSERT_EQUAL_UINT32(0, p.framesOk());
  TEST_ASSERT_EQUAL_UINT32(1, p.checksumErrors());
}

void test_dado_corrompido_e_rejeitado() {
  uint8_t frame[pms::kFrameSize];
  buildFrame(defaultFields(), frame);
  frame[13] ^= 0x10;  // corrompe um byte de dado (PM2.5 atm), checksum original

  pms::Parser p;
  TEST_ASSERT_EQUAL(0, feedAll(p, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_UINT32(1, p.checksumErrors());
}

void test_recupera_apos_checksum_invalido() {
  uint8_t bad[pms::kFrameSize];
  uint8_t good[pms::kFrameSize];
  buildFrame(defaultFields(), bad);
  bad[20] ^= 0xFF;
  Fields f = defaultFields();
  f.d[4] = 77;
  buildFrame(f, good);

  pms::Parser p;
  TEST_ASSERT_EQUAL(0, feedAll(p, bad, sizeof(bad)));
  TEST_ASSERT_EQUAL(1, feedAll(p, good, sizeof(good)));
  TEST_ASSERT_EQUAL_UINT16(77, p.reading().pm2_5_atm);
}

void test_lixo_antes_do_quadro_e_ignorado() {
  uint8_t frame[pms::kFrameSize];
  buildFrame(defaultFields(), frame);
  // Inclui um 0x42 solto e um 0x42 0x42 para exercitar a busca do cabeçalho.
  const uint8_t junk[] = {0x00, 0xFF, 0x42, 0x13, 0x4D, 0x42, 0x42};

  pms::Parser p;
  TEST_ASSERT_EQUAL(0, feedAll(p, junk, sizeof(junk)));
  TEST_ASSERT_EQUAL(1, feedAll(p, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_UINT16(20, p.reading().pm2_5_atm);
}

// Quadro truncado (ex.: sensor reiniciado ou bytes perdidos na UART) seguido de
// um quadro completo: o parser deve ressincronizar e aproveitar o segundo.
void test_quadro_truncado_seguido_de_quadro_valido() {
  uint8_t first[pms::kFrameSize];
  uint8_t second[pms::kFrameSize];
  buildFrame(defaultFields(), first);
  Fields f = defaultFields();
  f.d[4] = 123;
  f.d[12] = 80;
  buildFrame(f, second);

  pms::Parser p;
  TEST_ASSERT_EQUAL(0, feedAll(p, first, 25));  // só 25 dos 40 bytes
  TEST_ASSERT_EQUAL(1, feedAll(p, second, sizeof(second)));
  TEST_ASSERT_EQUAL_UINT16(123, p.reading().pm2_5_atm);
  TEST_ASSERT_EQUAL_UINT16(80, p.reading().hcho_raw);
  TEST_ASSERT_EQUAL_UINT32(1, p.checksumErrors());
}

// Truncado logo após o cabeçalho: o 0x42 do quadro seguinte cai no campo de
// comprimento, que fica inválido — deve ser detectado já no 4º byte.
void test_truncado_no_cabecalho_detecta_comprimento() {
  uint8_t first[pms::kFrameSize];
  uint8_t second[pms::kFrameSize];
  buildFrame(defaultFields(), first);
  buildFrame(defaultFields(), second);

  pms::Parser p;
  TEST_ASSERT_EQUAL(0, feedAll(p, first, 2));  // só 0x42 0x4D
  TEST_ASSERT_EQUAL(1, feedAll(p, second, sizeof(second)));
  TEST_ASSERT_EQUAL_UINT32(1, p.lengthErrors());
  TEST_ASSERT_EQUAL_UINT32(1, p.framesOk());
}

// Quadro de outro modelo (ex.: PMS5003 comum, comprimento 28) não deve ser
// aceito como PMS5003ST.
void test_comprimento_de_outro_modelo_e_rejeitado() {
  uint8_t other[32] = {0x42, 0x4D, 0x00, 0x1C};  // comprimento 28
  uint8_t frame[pms::kFrameSize];
  buildFrame(defaultFields(), frame);

  pms::Parser p;
  pms::Status s = pms::Status::kIncomplete;
  for (int i = 0; i < 4; ++i) s = p.feed(other[i]);
  TEST_ASSERT_EQUAL(pms::Status::kBadLength, s);
  feedAll(p, other + 4, sizeof(other) - 4);
  TEST_ASSERT_EQUAL(1, feedAll(p, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_UINT32(1, p.framesOk());
}

// Bytes 0x42 0x4D dentro dos dados não podem ser confundidos com um novo início
// quando o parser já está sincronizado.
void test_cabecalho_falso_dentro_dos_dados() {
  Fields f = defaultFields();
  f.d[6] = 0x424D;
  f.d[7] = 0x0024;
  uint8_t frame[pms::kFrameSize];
  buildFrame(f, frame);

  pms::Parser p;
  TEST_ASSERT_EQUAL(1, feedAll(p, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_UINT16(0x424D, p.reading().count_0_3um);
}

void test_quadros_consecutivos() {
  uint8_t stream[3 * pms::kFrameSize];
  for (int k = 0; k < 3; ++k) {
    Fields f = defaultFields();
    f.d[4] = static_cast<uint16_t>(100 + k);
    buildFrame(f, stream + k * pms::kFrameSize);
  }

  pms::Parser p;
  TEST_ASSERT_EQUAL(3, feedAll(p, stream, sizeof(stream)));
  TEST_ASSERT_EQUAL_UINT16(102, p.reading().pm2_5_atm);
  TEST_ASSERT_EQUAL_UINT32(3, p.framesOk());
  TEST_ASSERT_EQUAL_UINT32(0, p.checksumErrors());
  TEST_ASSERT_EQUAL_UINT32(0, p.bytesDiscarded());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_checksum_vetor_fixo);
  RUN_TEST(test_quadro_valido_decodifica_todos_os_campos);
  RUN_TEST(test_temperatura_negativa);
  RUN_TEST(test_codigo_de_erro_do_sensor);
  RUN_TEST(test_checksum_invalido_e_rejeitado);
  RUN_TEST(test_dado_corrompido_e_rejeitado);
  RUN_TEST(test_recupera_apos_checksum_invalido);
  RUN_TEST(test_lixo_antes_do_quadro_e_ignorado);
  RUN_TEST(test_quadro_truncado_seguido_de_quadro_valido);
  RUN_TEST(test_truncado_no_cabecalho_detecta_comprimento);
  RUN_TEST(test_comprimento_de_outro_modelo_e_rejeitado);
  RUN_TEST(test_cabecalho_falso_dentro_dos_dados);
  RUN_TEST(test_quadros_consecutivos);
  return UNITY_END();
}
