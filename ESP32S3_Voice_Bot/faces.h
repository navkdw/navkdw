// 상태별 로봇 표정. 시간(ms)과 음량(0~100)만으로 한 프레임을 그립니다.
#pragma once

#include <stdint.h>

enum BotState : uint8_t { STATE_IDLE, STATE_LISTENING, STATE_THINKING, STATE_SPEAKING };

const uint16_t FACE_ON = 1;  // SSD1306_WHITE와 같은 값

// 0 -> range -> 0 으로 왕복하는 삼각파
inline int triangleWave(uint32_t ms, uint32_t periodMs, int range) {
  uint32_t t = ms % periodMs;
  uint32_t half = periodMs / 2;
  return (int)((t < half ? t : periodMs - t) * range / half);
}

// (cx, cy)를 중심으로 눈 하나를 그립니다.
template <typename Gfx>
void drawEye(Gfx &g, int cx, int cy, int w, int h, int r) {
  int maxR = (w < h ? w : h) / 2;
  g.fillRoundRect(cx - w / 2, cy - h / 2, w, h, r < maxR ? r : maxR, FACE_ON);
}

template <typename Gfx>
void drawFace(Gfx &g, BotState state, uint32_t ms, int level) {
  switch (state) {
    case STATE_IDLE: {  // 평온한 직사각형 눈, 약 4초마다 깜빡임
      int h = (ms % 4000) >= 3850 ? 4 : 26;
      drawEye(g, 40, 33, 20, h, 6);
      drawEye(g, 88, 33, 20, h, 6);
      break;
    }
    case STATE_LISTENING: {  // 크고 동그란 눈이 천천히 커졌다 작아짐
      int d = triangleWave(ms, 900, 4);
      drawEye(g, 40, 32, 26 + d, 30 + d, 12);
      drawEye(g, 88, 32, 26 + d, 30 + d, 12);
      break;
    }
    case STATE_THINKING: {  // 갸우뚱한 비대칭 눈이 좌우로 움직임
      int dx = triangleWave(ms, 1600, 12) - 6;
      drawEye(g, 41 + dx, 31, 22, 10, 3);
      drawEye(g, 88 + dx, 28, 24, 28, 8);
      break;
    }
    case STATE_SPEAKING: {  // 음량에 맞춰 입이 벌어지고 눈이 살짝 흔들림
      if (level < 0) level = 0;
      if (level > 100) level = 100;
      int bob = triangleWave(ms, 600, 2);
      drawEye(g, 40, 24 + bob, 20, 24, 6);
      drawEye(g, 88, 24 + bob, 20, 24, 6);
      drawEye(g, 64, 53, 20 - level * 6 / 100, 3 + level * 15 / 100, 7);
      break;
    }
  }
}
