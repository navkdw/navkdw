// 오디오 샘플 변환 함수. 하드웨어에 의존하지 않습니다.
#pragma once

#include <stddef.h>
#include <stdint.h>

inline int16_t clampToInt16(int32_t v) {
  if (v > INT16_MAX) return INT16_MAX;
  if (v < INT16_MIN) return INT16_MIN;
  return (int16_t)v;
}

// INMP441의 32비트 슬롯(상위 24비트가 유효)을 16비트로 바꾸면서
// 직류 성분을 제거하고 증폭합니다.
class MicConverter {
public:
  explicit MicConverter(int gainBits) : _scale((float)(1 << gainBits) / 65536.0f) {}

  void reset() {
    _started = false;
    _prevOut = 0;
  }

  int16_t convert(int32_t raw) {
    float in = (float)raw * _scale;
    if (!_started) {
      _started = true;
      _prevIn = in;
    }
    // 1차 고역 통과 필터 (16kHz에서 차단 주파수 약 13Hz)
    float out = in - _prevIn + 0.995f * _prevOut;
    _prevIn = in;
    _prevOut = out;
    if (out > 32767.0f) return INT16_MAX;
    if (out < -32768.0f) return INT16_MIN;
    return (int16_t)out;
  }

private:
  float _scale;
  float _prevIn = 0;
  float _prevOut = 0;
  bool _started = false;
};

// 모노 샘플을 좌우 채널에 똑같이 복사합니다. out에는 count * 2개가 들어갑니다.
// 반환값은 이 구간의 최대 진폭(0~32768)이며, 입 모양 크기에 사용합니다.
inline int32_t monoToStereo(const int16_t *in, size_t count, int volumePercent, int16_t *out) {
  int32_t peak = 0;
  for (size_t i = 0; i < count; i++) {
    int32_t s = in[i];
    int32_t mag = s < 0 ? -s : s;
    if (mag > peak) peak = mag;
    int16_t v = clampToInt16(s * volumePercent / 100);
    out[i * 2] = v;
    out[i * 2 + 1] = v;
  }
  return peak;
}
