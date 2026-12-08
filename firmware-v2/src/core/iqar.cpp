#include "iqar.h"

namespace iqar {

namespace {

struct Band {
  uint16_t cIni;  // concentração inicial da faixa (µg/m³)
  uint16_t cFin;  // concentração final da faixa (µg/m³)
  uint16_t iIni;  // índice no início da faixa
  uint16_t iFin;  // índice no fim da faixa
};

constexpr int kNumBands = 5;

const Band kPM25[kNumBands] = {  // MP2,5, média de 24 h
    {0, 15, 0, 40},              // N1 - Boa
    {16, 50, 41, 80},            // N2 - Moderada
    {51, 75, 81, 120},           // N3 - Ruim
    {76, 125, 121, 200},         // N4 - Muito Ruim
    {126, 300, 201, 400},        // N5 - Péssima
};

const Band kPM10[kNumBands] = {  // MP10, média de 24 h
    {0, 45, 0, 40},
    {46, 100, 41, 80},
    {101, 150, 81, 120},
    {151, 250, 121, 200},
    {251, 600, 201, 400},
};

int forPollutant(const Band* bands, uint16_t c) {
  for (int i = 0; i < kNumBands; i++) {
    const Band& b = bands[i];
    if (c <= b.cFin) {
      float index = b.iIni + static_cast<float>(b.iFin - b.iIni) / (b.cFin - b.cIni) * (c - b.cIni);
      return static_cast<int>(index + 0.5f);  // arredonda para o inteiro mais próximo
    }
  }
  return bands[kNumBands - 1].iFin;  // acima da última faixa: limitado a 400
}

}  // namespace

int forPM25(uint16_t ugm3) { return forPollutant(kPM25, ugm3); }
int forPM10(uint16_t ugm3) { return forPollutant(kPM10, ugm3); }

int calculate(uint16_t pm25, uint16_t pm10) {
  const int i25 = forPM25(pm25);
  const int i10 = forPM10(pm10);
  return (i25 >= i10) ? i25 : i10;
}

const char* category(int index) {
  if (index <= 40) return "N1 - Boa";
  if (index <= 80) return "N2 - Moderada";
  if (index <= 120) return "N3 - Ruim";
  if (index <= 200) return "N4 - Muito Ruim";
  return "N5 - Pessima";
}

}  // namespace iqar
