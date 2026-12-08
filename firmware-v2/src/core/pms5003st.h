// Parser do quadro serial do sensor Plantower PMS5003ST.
//
// Este módulo é lógica pura (sem Arduino, sem UART): recebe bytes um a um e
// devolve leituras decodificadas. Assim ele pode ser testado no PC
// (pio test -e native) e reaproveitado no ESP32 sem alteração. Validado no hardware.
//
// Formato do quadro em modo ativo (padrão de fábrica), 9600 bps 8N1, nível 3,3 V:
//
//   byte  0      0x42  caractere inicial 1 (fixo)
//   byte  1      0x4D  caractere inicial 2 (fixo)
//   bytes 2-3    comprimento do quadro = 2*17 + 2 = 36 (dados + checksum)
//   bytes 4-37   17 campos de 16 bits, big-endian (byte alto primeiro):
//     Dado  1-3   PM1.0 / PM2.5 / PM10, CF=1 ("partícula padrão"), ug/m3
//     Dado  4-6   PM1.0 / PM2.5 / PM10, condição atmosférica, ug/m3
//     Dado  7-12  nº de partículas > 0,3 / 0,5 / 1,0 / 2,5 / 5,0 / 10 um em 0,1 L
//     Dado 13     formaldeído (HCHO); valor real em mg/m3 = valor / 1000
//     Dado 14     temperatura; valor real em °C = valor / 10 (com sinal)
//     Dado 15     umidade relativa; valor real em % = valor / 10
//     Dado 16     reservado
//     Dado 17     byte alto = versão de firmware, byte baixo = código de erro
//   bytes 38-39  checksum = soma (16 bits) de todos os bytes de 0 a 37
//
// Fontes: manual oficial Plantower "PMS5003 series data manual" (V2.3, 2016),
// Apêndice I (cabeçalho, ordem big-endian, definição do checksum, 9600 8N1) e
// Apêndice II (comandos); posições dos campos 13-17 específicas do modelo ST
// conferidas com os drivers ESPHome (pmsx003) e PyPMS. Ver README do firmware.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pms {

constexpr uint8_t kStartByte1 = 0x42;
constexpr uint8_t kStartByte2 = 0x4D;
// Valor esperado no campo "comprimento do quadro" (2*17 dados + 2 checksum).
constexpr uint16_t kFrameLengthField = 36;
// Tamanho total do quadro: 2 (início) + 2 (comprimento) + 36.
constexpr size_t kFrameSize = 40;

// Leitura decodificada. Os valores são mantidos inteiros, exatamente como o
// sensor os envia, para evitar ponto flutuante no parser; as funções auxiliares
// abaixo convertem para as unidades usuais.
struct Reading {
  // Concentração mássica com CF=1 (calibração de fábrica), ug/m3.
  uint16_t pm1_0_cf1;
  uint16_t pm2_5_cf1;
  uint16_t pm10_cf1;
  // Concentração mássica em condição atmosférica (ambiente), ug/m3.
  uint16_t pm1_0_atm;
  uint16_t pm2_5_atm;
  uint16_t pm10_atm;
  // Número de partículas com diâmetro acima de X um em 0,1 L de ar.
  uint16_t count_0_3um;
  uint16_t count_0_5um;
  uint16_t count_1_0um;
  uint16_t count_2_5um;
  uint16_t count_5_0um;
  uint16_t count_10um;
  // Formaldeído em milésimos de mg/m3 (numericamente igual a ug/m3).
  uint16_t hcho_raw;
  // Temperatura em décimos de °C (pode ser negativa).
  int16_t temperature_deci_c;
  // Umidade relativa em décimos de %.
  uint16_t humidity_deci_pct;
  uint8_t firmware_version;
  uint8_t error_code;
};

inline float hchoMgPerM3(const Reading& r) { return r.hcho_raw / 1000.0f; }
inline float temperatureC(const Reading& r) { return r.temperature_deci_c / 10.0f; }
inline float humidityPct(const Reading& r) { return r.humidity_deci_pct / 10.0f; }

// Soma de verificação: soma de 16 bits dos bytes [0, kFrameSize - 2).
uint16_t computeChecksum(const uint8_t* frame);

// Decodifica um quadro completo de kFrameSize bytes. Retorna false se o
// cabeçalho, o comprimento ou o checksum forem inválidos (out fica intacto).
bool decodeFrame(const uint8_t* frame, Reading& out);

// Resultado de Parser::feed() para o byte recebido.
enum class Status {
  kIncomplete,   // quadro ainda em montagem (ou bytes descartados fora de sincronia)
  kFrameOk,      // quadro completo e válido; leitura disponível em reading()
  kBadLength,    // cabeçalho com comprimento diferente de 36 (outro modelo?)
  kBadChecksum,  // quadro completo, mas checksum não confere
};

// Máquina de estados que monta quadros a partir de um fluxo de bytes.
//
// Ressincronização: o buffer guarda os bytes do quadro em montagem. Sempre que o
// início do buffer deixa de ser um começo de quadro plausível (caractere inicial
// errado, comprimento errado ou checksum inválido), o primeiro byte é descartado
// e o restante é reavaliado. Assim, se um quadro chegar truncado e o próximo
// começar no meio dele, o parser encontra o novo 0x42 0x4D dentro do buffer e
// não perde o quadro seguinte.
class Parser {
 public:
  Parser() { reset(); }

  // Processa um byte recebido da UART.
  Status feed(uint8_t byte);

  // Última leitura válida (só tem significado após um kFrameOk).
  const Reading& reading() const { return reading_; }

  // Descarta o quadro em montagem e zera os contadores.
  void reset();

  // Contadores para diagnóstico (úteis no monitor serial e nos experimentos).
  uint32_t framesOk() const { return frames_ok_; }
  uint32_t checksumErrors() const { return checksum_errors_; }
  uint32_t lengthErrors() const { return length_errors_; }
  uint32_t bytesDiscarded() const { return bytes_discarded_; }

 private:
  enum class Prefix { kPlausible, kComplete, kNotStart, kBadLength, kBadChecksum };

  Prefix checkPrefix() const;
  void dropFirstByte();

  uint8_t buffer_[kFrameSize];
  size_t length_;  // nº de bytes válidos em buffer_
  Reading reading_;
  uint32_t frames_ok_;
  uint32_t checksum_errors_;
  uint32_t length_errors_;
  uint32_t bytes_discarded_;
};

}  // namespace pms
