// IQAr - Índice de Qualidade do Ar (Resolução CONAMA nº 506/2024).
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native
//
// Faixas do Quadro 1 de "Índice de qualidade do ar (IQAr)", orientação técnica
// do MMA (jan/2025). As concentrações de referência são médias de 24 h; o
// firmware aplica o cálculo à leitura instantânea, então o valor é indicativo.
//
// Equação 1: IQAr = Iini + (Ifin - Iini) / (Cfin - Cini) * (C - Cini)
// As concentrações são inteiras (o PMS entrega µg/m³ inteiros), por isso o
// início de cada faixa é o fim da anterior + 1, como no exemplo do documento
// (faixa ">150 - 250" usa Cini = 151).
#pragma once

#include <stdint.h>

namespace iqar {

// Índice de um poluente (0 a 400). Acima do fim da última faixa o documento
// não define valor; o índice é limitado a 400 (fim da faixa N5 - Péssima).
int forPM25(uint16_t ugm3);
int forPM10(uint16_t ugm3);

// IQAr divulgado: o maior índice entre os poluentes medidos.
int calculate(uint16_t pm25, uint16_t pm10);

// Nome da classe ("N1 - Boa" ... "N5 - Pessima"; sem acento para o serial).
const char* category(int index);

}  // namespace iqar
