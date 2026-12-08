// Swinging Door Trending (SDT): compressão de séries temporais usada em
// historiadores de processo industrial.
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native -f test_swinging_door
//
// Ideia: a partir do último ponto guardado ("âncora"), cada amostra nova abre
// duas "portas" (retas que passam a ±E dela). Enquanto existir uma reta saindo
// da âncora que passe a no máximo E de TODAS as amostras desde então, nenhuma
// precisa ser guardada: elas são bem representadas pela reta. Quando a amostra
// nova torna isso impossível ou deixa as portas paralelas (soma dos ângulos
// internos de pelo menos 180°, como na definição clássica), a amostra
// ANTERIOR é guardada e vira a nova âncora.
//
// Diferenças em relação ao deadband, importantes para a análise:
//   - Uma rampa (subida ou descida constante) não gera envios no meio: só os
//     pontos onde a tendência muda. O deadband enviaria a cada `limiar`.
//   - O ponto guardado é o da amostra anterior, com o horário DELA: o envio sai
//     uma amostra atrasado (10 s, no envio a cada 10 s), e o payload precisaria
//     levar o horário do ponto (hoje o backend usa o horário de recebimento).
//   - Também há um intervalo máximo (heartbeat): passado esse tempo desde a
//     âncora, a amostra atual é guardada mesmo sem mudança de tendência.
// A primeira amostra é sempre guardada.
#pragma once

#include <stdint.h>

namespace edge {

struct SdtConfig {
  float deviation;         // E: desvio de compressão, na unidade do sensor
  uint32_t maxIntervalMs;  // tempo máximo entre pontos guardados (0 = desligado)
};

struct Point {
  uint32_t tMs;
  float value;
};

class SwingingDoor {
 public:
  explicit SwingingDoor(const SdtConfig& config) : cfg_(config) {}

  // Processa uma amostra. Retorna true se um ponto foi guardado (deve ser
  // enviado); ele fica em archived(). Amostras com horário repetido são
  // ignoradas.
  bool update(uint32_t tMs, float value);

  // Esquece o histórico: a próxima amostra é guardada como a primeira. Usado
  // quando o sensor volta de uma falha (não faz sentido ligar os pontos de
  // antes e depois do buraco).
  void reset() {
    started_ = false;
    hasPrev_ = false;
  }

  Point archived() const { return archived_; }

  // Última amostra recebida ainda não guardada (útil para fechar a série no
  // fim de uma simulação). Só é válida se hasPending().
  bool hasPending() const { return hasPrev_; }
  Point pending() const { return prev_; }

 private:
  void archive(const Point& p);
  void openDoors(const Point& p);

  SdtConfig cfg_;
  bool started_ = false;
  bool hasPrev_ = false;
  Point anchor_ = {0, 0.0f};
  Point prev_ = {0, 0.0f};
  Point archived_ = {0, 0.0f};
  float slopeUpper_ = 0.0f;  // menor inclinação da porta de cima (unidade/s)
  float slopeLower_ = 0.0f;  // maior inclinação da porta de baixo (unidade/s)
};

}  // namespace edge
