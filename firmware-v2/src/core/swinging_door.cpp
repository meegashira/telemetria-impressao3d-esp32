#include "swinging_door.h"

namespace edge {

namespace {

float seconds(uint32_t fromMs, uint32_t toMs) { return (toMs - fromMs) / 1000.0f; }

}  // namespace

void SwingingDoor::archive(const Point& p) {
  archived_ = p;
  anchor_ = p;
  hasPrev_ = false;
}

// Primeiras portas a partir da âncora, passando a ±E da amostra p.
void SwingingDoor::openDoors(const Point& p) {
  const float dt = seconds(anchor_.tMs, p.tMs);
  slopeUpper_ = (p.value + cfg_.deviation - anchor_.value) / dt;
  slopeLower_ = (p.value - cfg_.deviation - anchor_.value) / dt;
  prev_ = p;
  hasPrev_ = true;
}

bool SwingingDoor::update(uint32_t tMs, float value) {
  const Point p = {tMs, value};

  if (!started_) {
    started_ = true;
    archive(p);
    return true;
  }
  if (tMs == anchor_.tMs || (hasPrev_ && tMs == prev_.tMs)) return false;

  if (cfg_.maxIntervalMs > 0 && tMs - anchor_.tMs >= cfg_.maxIntervalMs) {
    archive(p);
    return true;
  }

  if (!hasPrev_) {
    openDoors(p);
    return false;
  }

  // Estreita as portas com a amostra nova.
  const float dt = seconds(anchor_.tMs, tMs);
  const float upper = (value + cfg_.deviation - anchor_.value) / dt;
  const float lower = (value - cfg_.deviation - anchor_.value) / dt;
  if (upper < slopeUpper_) slopeUpper_ = upper;
  if (lower > slopeLower_) slopeLower_ = lower;

  if (slopeLower_ >= slopeUpper_) {  // portas paralelas ou cruzadas (soma dos ângulos >= 180°)
    // Nenhuma reta saindo da âncora cobre todas as amostras: guarda a
    // anterior e recomeça as portas a partir dela, com a amostra atual.
    archive(prev_);
    openDoors(p);
    return true;
  }

  prev_ = p;
  return false;
}

}  // namespace edge
