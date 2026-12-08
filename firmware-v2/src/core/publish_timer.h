// Cadência de envio a intervalo fixo (ex.: a cada 10 s exatos).
//
// Lógica pura (sem Arduino), testada no PC com: pio test -e native
//
// O próximo envio é marcado a partir do horário previsto, não do real, para os
// atrasos do laço (alguns ms por ciclo) não se acumularem. Se ficou mais de um
// intervalo para trás (primeiro envio, Wi-Fi ou MQTT fora do ar), realinha em
// "agora" em vez de disparar envios atrasados em sequência.
//
// Os tempos são em ms, como millis(); as contas com unsigned continuam certas
// quando o contador dá a volta (a cada ~49,7 dias).
#pragma once

#include <stdint.h>

class PublishTimer {
 public:
  explicit PublishTimer(uint32_t intervalMs) : interval_(intervalMs) {}

  // Retorna true se é hora de enviar; nesse caso já agenda o próximo envio.
  bool due(uint32_t nowMs);

 private:
  uint32_t interval_;
  uint32_t last_ = 0;
  bool started_ = false;
};
