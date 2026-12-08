#include "deadband.h"

#include <math.h>

namespace edge {

SendReason Deadband::send(uint32_t nowMs, SendReason reason) {
  lastSent_ = ema_;
  lastSentMs_ = nowMs;
  outside_ = 0;
  return reason;
}

void Deadband::markSent(uint32_t nowMs) {
  if (started_) send(nowMs, SendReason::kNone);
}

SendReason Deadband::update(uint32_t nowMs, float reading) {
  if (!started_) {
    started_ = true;
    ema_ = reading;
    return send(nowMs, SendReason::kFirst);
  }

  ema_ = cfg_.emaAlpha * reading + (1.0f - cfg_.emaAlpha) * ema_;

  if (fabsf(ema_ - lastSent_) >= cfg_.threshold) {
    const uint8_t needed = cfg_.confirmSamples > 0 ? cfg_.confirmSamples : 1;
    if (outside_ < 255) outside_++;
    if (outside_ >= needed) return send(nowMs, SendReason::kChange);
  } else {
    outside_ = 0;
  }

  if (cfg_.heartbeatMs > 0 && nowMs - lastSentMs_ >= cfg_.heartbeatMs) {
    return send(nowMs, SendReason::kHeartbeat);
  }
  return SendReason::kNone;
}

}  // namespace edge
