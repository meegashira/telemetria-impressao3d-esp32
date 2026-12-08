#include "edge_modes.h"

namespace edge {

namespace {

// O heartbeat é do modo: os sensores individuais não têm o seu.
DeadbandConfig withoutHeartbeat(DeadbandConfig c) {
  c.heartbeatMs = 0;
  return c;
}

}  // namespace

// --- Deadband ----------------------------------------------------------------

DeadbandMode::DeadbandMode(const DeadbandConfig& pm25, const DeadbandConfig& hcho,
                           const DeadbandConfig& voc, uint32_t heartbeatMs)
    : pm25_(withoutHeartbeat(pm25)),
      hcho_(withoutHeartbeat(hcho)),
      voc_(withoutHeartbeat(voc)),
      heartbeatMs_(heartbeatMs) {}

void DeadbandMode::markAllSent(uint32_t nowMs) {
  // A mensagem leva todos os campos: o receptor passa a conhecer o valor
  // atual de cada sensor, que vira a nova referência de cada banda.
  pm25_.markSent(nowMs);
  hcho_.markSent(nowMs);
  voc_.markSent(nowMs);
  lastSentMs_ = nowMs;
}

SendReason DeadbandMode::update(uint32_t nowMs, const EdgeSample& s) {
  // PMS sem leitura: PM2,5 e HCHO ficam de fora. Quando ele volta, começam do
  // zero (a primeira leitura nova é kFirst e dispara o envio).
  const bool pmsLost = started_ && pmsWasValid_ && !s.pmsValid;
  if (started_ && !pmsWasValid_ && s.pmsValid) {
    pm25_.reset();
    hcho_.reset();
  }
  pmsWasValid_ = s.pmsValid;
  const SendReason rPm25 = s.pmsValid ? pm25_.update(nowMs, s.pm25) : SendReason::kNone;
  const SendReason rHcho = s.pmsValid ? hcho_.update(nowMs, s.hcho) : SendReason::kNone;
  // VOC só entra quando é válido. A primeira leitura válida (kFirst) é uma
  // informação nova e também dispara o envio.
  const SendReason rVoc = s.vocValid ? voc_.update(nowMs, s.voc) : SendReason::kNone;

  if (!started_) {
    started_ = true;
    markAllSent(nowMs);
    return SendReason::kFirst;
  }
  // kFirst depois do início: VOC ficou válido ou o PMS voltou.
  if (pmsLost || rPm25 == SendReason::kChange || rHcho == SendReason::kChange ||
      rVoc == SendReason::kChange || rPm25 == SendReason::kFirst ||
      rHcho == SendReason::kFirst || rVoc == SendReason::kFirst) {
    markAllSent(nowMs);
    return SendReason::kChange;
  }
  if (heartbeatMs_ > 0 && nowMs - lastSentMs_ >= heartbeatMs_) {
    markAllSent(nowMs);
    return SendReason::kHeartbeat;
  }
  return SendReason::kNone;
}

// --- SDT ---------------------------------------------------------------------

SdtMode::SdtMode(float deviationPm25, float deviationHcho, float deviationVoc, uint32_t heartbeatMs)
    : pm25_(SdtConfig{deviationPm25, 0}),
      hcho_(SdtConfig{deviationHcho, 0}),
      voc_(SdtConfig{deviationVoc, 0}),
      heartbeatMs_(heartbeatMs) {}

SendReason SdtMode::sendPoint(uint32_t pointMs, bool previous, SendReason reason, uint32_t nowMs) {
  pointMs_ = pointMs;
  pointIsPrevious_ = previous;
  lastPointMs_ = pointMs;
  lastSentMs_ = nowMs;
  return reason;
}

SendReason SdtMode::update(uint32_t nowMs, const EdgeSample& s) {
  const uint32_t prevMs = prevSampleMs_;
  prevSampleMs_ = nowMs;

  // Cada sensor diz se guardou um ponto: a amostra atual (só na primeira vez)
  // ou a anterior (mudança de tendência).
  bool archivedCurrent = false;
  bool archivedPrevious = false;
  auto feed = [&](SwingingDoor& sdt, float value) {
    if (sdt.update(nowMs, value)) {
      if (sdt.archived().tMs == nowMs) {
        archivedCurrent = true;
      } else {
        archivedPrevious = true;
      }
    }
  };
  // PMS sem leitura: PM2,5 e HCHO ficam de fora. Quando ele volta, as portas
  // recomeçam na amostra atual (não se liga o antes e o depois do buraco).
  const bool pmsLost = started_ && pmsWasValid_ && !s.pmsValid;
  if (started_ && !pmsWasValid_ && s.pmsValid) {
    pm25_.reset();
    hcho_.reset();
  }
  pmsWasValid_ = s.pmsValid;
  if (s.pmsValid) {
    feed(pm25_, s.pm25);
    feed(hcho_, s.hcho);
  }
  if (s.vocValid) feed(voc_, s.voc);

  if (!started_) {
    started_ = true;
    return sendPoint(nowMs, false, SendReason::kFirst, nowMs);
  }
  // O PMS acabou de cair: envia a amostra atual (com os campos dele null) para
  // o receptor não continuar a reta. Tem prioridade porque só sai uma
  // mensagem por amostra; um ponto do VOC guardado no mesmo instante se perde
  // (coincidência rara).
  if (pmsLost) return sendPoint(nowMs, false, SendReason::kChange, nowMs);
  // A amostra anterior já pode ter sido enviada (ex.: pelo heartbeat): não
  // repete a mesma mensagem.
  if (archivedPrevious && prevMs != lastPointMs_) {
    return sendPoint(prevMs, true, SendReason::kChange, nowMs);
  }
  if (archivedCurrent) {  // VOC ficou válido ou o PMS voltou: primeira leitura
    return sendPoint(nowMs, false, SendReason::kChange, nowMs);
  }
  if (heartbeatMs_ > 0 && nowMs - lastSentMs_ >= heartbeatMs_) {
    return sendPoint(nowMs, false, SendReason::kHeartbeat, nowMs);
  }
  return SendReason::kNone;
}

}  // namespace edge
