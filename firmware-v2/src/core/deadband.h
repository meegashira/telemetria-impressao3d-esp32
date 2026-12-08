// Deadband com suavização (EMA), histerese por confirmação e heartbeat.
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native -f test_deadband
//
// Decide, a cada leitura de UM sensor, se ela deve ser enviada:
//   1. Suaviza a leitura com uma média móvel exponencial (EMA):
//        filtrado = alfa * leitura + (1 - alfa) * filtrado_anterior
//      alfa = 1 desliga a suavização.
//   2. Compara o valor filtrado com o ÚLTIMO VALOR ENVIADO. Se a diferença for
//      maior ou igual ao limiar ("banda morta"), houve mudança relevante.
//   3. Histerese por confirmação: a mudança só é enviada se ficar fora da banda
//      por `confirmSamples` amostras seguidas. Evita disparos repetidos quando o
//      ruído oscila em torno do limiar, ao custo de atrasar a detecção em
//      (confirmSamples - 1) amostras e de ignorar picos mais curtos que isso.
//      confirmSamples = 1 desliga a histerese.
//   4. Heartbeat: se nada for enviado por `heartbeatMs`, envia mesmo sem
//      variação, para o sistema saber que o nó continua ativo.
// A primeira leitura é sempre enviada.
//
// Os tempos são em ms, como millis(); as contas continuam certas quando o
// contador dá a volta (a cada ~49,7 dias).
#pragma once

#include <stdint.h>

namespace edge {

// Por que uma leitura foi (ou não) enviada.
enum class SendReason : uint8_t {
  kNone,       // não enviar
  kFirst,      // primeira leitura
  kChange,     // saiu da banda morta (mudança relevante)
  kHeartbeat,  // tempo máximo sem envio
};

struct DeadbandConfig {
  float threshold;          // limiar, na unidade do sensor (ex.: 5 µg/m³)
  float emaAlpha;           // 0 < alfa <= 1 (1 = sem suavização)
  uint8_t confirmSamples;   // amostras seguidas fora da banda (1 = sem histerese)
  uint32_t heartbeatMs;     // envio forçado sem variação (0 = desligado)
};

class Deadband {
 public:
  explicit Deadband(const DeadbandConfig& config) : cfg_(config) {}

  // Processa uma leitura. Se o retorno for diferente de kNone, o valor a
  // enviar é filtered() (igual a lastSent() logo após o envio).
  SendReason update(uint32_t nowMs, float reading);

  // Registra que o valor atual foi enviado por outro motivo (ex.: outro
  // sensor disparou e a mensagem levou todos os campos). A referência da
  // banda passa a ser o valor filtrado atual, e a contagem do heartbeat
  // recomeça. Não faz nada antes da primeira leitura.
  void markSent(uint32_t nowMs);

  // Esquece o histórico: a próxima leitura é tratada como a primeira (kFirst),
  // sem filtro do valor antigo. Usado quando o sensor volta de uma falha.
  void reset() {
    started_ = false;
    outside_ = 0;
  }

  float filtered() const { return ema_; }
  float lastSent() const { return lastSent_; }

 private:
  SendReason send(uint32_t nowMs, SendReason reason);

  DeadbandConfig cfg_;
  bool started_ = false;
  float ema_ = 0.0f;
  float lastSent_ = 0.0f;
  uint32_t lastSentMs_ = 0;
  uint8_t outside_ = 0;  // amostras seguidas fora da banda
};

}  // namespace edge
