#include "publish_timer.h"

bool PublishTimer::due(uint32_t nowMs) {
  if (!started_) {
    started_ = true;
    last_ = nowMs;
    return true;
  }
  const uint32_t elapsed = nowMs - last_;
  if (elapsed < interval_) return false;
  if (elapsed >= 2 * interval_) {
    last_ = nowMs;  // atrasou mais de um intervalo: realinha
  } else {
    last_ += interval_;  // mantém a cadência exata
  }
  return true;
}
