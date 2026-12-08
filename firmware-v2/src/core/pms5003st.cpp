#include "pms5003st.h"

#include <string.h>

namespace pms {

namespace {

// Lê um campo de 16 bits big-endian (byte alto primeiro, conforme o datasheet).
uint16_t readU16(const uint8_t* p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

// Lê o "Dado N" (N de 1 a 17) do quadro: começa no byte 4, 2 bytes por campo.
uint16_t dataField(const uint8_t* frame, int n) {
  return readU16(frame + 4 + 2 * (n - 1));
}

}  // namespace

uint16_t computeChecksum(const uint8_t* frame) {
  uint16_t sum = 0;
  for (size_t i = 0; i < kFrameSize - 2; ++i) {
    sum = static_cast<uint16_t>(sum + frame[i]);
  }
  return sum;
}

bool decodeFrame(const uint8_t* frame, Reading& out) {
  if (frame[0] != kStartByte1 || frame[1] != kStartByte2) return false;
  if (readU16(frame + 2) != kFrameLengthField) return false;
  if (computeChecksum(frame) != readU16(frame + kFrameSize - 2)) return false;

  Reading r;
  r.pm1_0_cf1 = dataField(frame, 1);
  r.pm2_5_cf1 = dataField(frame, 2);
  r.pm10_cf1 = dataField(frame, 3);
  r.pm1_0_atm = dataField(frame, 4);
  r.pm2_5_atm = dataField(frame, 5);
  r.pm10_atm = dataField(frame, 6);
  r.count_0_3um = dataField(frame, 7);
  r.count_0_5um = dataField(frame, 8);
  r.count_1_0um = dataField(frame, 9);
  r.count_2_5um = dataField(frame, 10);
  r.count_5_0um = dataField(frame, 11);
  r.count_10um = dataField(frame, 12);
  r.hcho_raw = dataField(frame, 13);
  // A temperatura é um inteiro de 16 bits com sinal (complemento de dois).
  r.temperature_deci_c = static_cast<int16_t>(dataField(frame, 14));
  r.humidity_deci_pct = dataField(frame, 15);
  // Dado 16 é reservado e ignorado.
  const uint16_t versionAndError = dataField(frame, 17);
  r.firmware_version = static_cast<uint8_t>(versionAndError >> 8);
  r.error_code = static_cast<uint8_t>(versionAndError & 0xFF);

  out = r;
  return true;
}

void Parser::reset() {
  memset(buffer_, 0, sizeof(buffer_));
  length_ = 0;
  memset(&reading_, 0, sizeof(reading_));
  frames_ok_ = 0;
  checksum_errors_ = 0;
  length_errors_ = 0;
  bytes_discarded_ = 0;
}

Parser::Prefix Parser::checkPrefix() const {
  if (buffer_[0] != kStartByte1) return Prefix::kNotStart;
  if (length_ >= 2 && buffer_[1] != kStartByte2) return Prefix::kNotStart;
  if (length_ >= 4 && readU16(buffer_ + 2) != kFrameLengthField) return Prefix::kBadLength;
  if (length_ == kFrameSize) {
    if (computeChecksum(buffer_) != readU16(buffer_ + kFrameSize - 2)) {
      return Prefix::kBadChecksum;
    }
    return Prefix::kComplete;
  }
  return Prefix::kPlausible;
}

void Parser::dropFirstByte() {
  memmove(buffer_, buffer_ + 1, length_ - 1);
  --length_;
  ++bytes_discarded_;
}

Status Parser::feed(uint8_t byte) {
  buffer_[length_++] = byte;

  Status result = Status::kIncomplete;
  // Enquanto o início do buffer não for um começo de quadro plausível,
  // descarta o primeiro byte e reavalia o que sobrou. O laço só diminui
  // length_, então um quadro só pode ficar completo na primeira iteração.
  while (length_ > 0) {
    const Prefix p = checkPrefix();
    if (p == Prefix::kPlausible) break;
    if (p == Prefix::kComplete) {
      decodeFrame(buffer_, reading_);  // já validado por checkPrefix()
      ++frames_ok_;
      length_ = 0;
      return Status::kFrameOk;
    }
    if (p == Prefix::kBadLength) {
      ++length_errors_;
      result = Status::kBadLength;
    } else if (p == Prefix::kBadChecksum) {
      ++checksum_errors_;
      result = Status::kBadChecksum;
    }
    dropFirstByte();
  }
  return result;
}

}  // namespace pms
