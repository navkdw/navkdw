/*************************************************************************************************
 * 주행 기능 단독 테스트 스케치 (OpenRB-150)
 *
 * OpenRB150_Full_Control.ino 에서 주행 관련 부분만 분리했습니다.
 *   - RC 수신기: Radiolink R8FM PPM (Pin 6, 외부 인터럽트)
 *   - ESC 출력: 주행 (Pin 4), 조향 (Pin 5)
 *   - Failsafe: PPM 100ms 끊김 또는 CH6 범위 밖이면 즉시 중립
 *
 * 제외한 것: 다이나믹셀, 그라인더/펌프, VL6180X, BMI160, HC-12
 * (그라인더·펌프 핀은 안전을 위해 LOW로 고정만 합니다)
 *
 * 사용법
 *   1) 바퀴를 바닥에서 띄운 상태로 전원 투입 → ESC 중립 신호 3초 (ESC 아밍)
 *   2) 시리얼 모니터 115200bps 로 채널값/출력값 확인 (200ms 주기)
 *   3) 조종기 CH6 스위치를 정상 위치로 → "LINK OK" 확인 후 스틱 조작
 *   4) 처음에는 DRIVE_LIMIT 를 낮게 두고 시험 (기본 ±30%)
 *************************************************************************************************/

#include <Arduino.h>
#include <Servo.h>

// ---------------- 핀 ----------------
#define GRIND_PIN         2     // 사용 안 함 (LOW 고정)
#define PUMP_PIN          3     // 사용 안 함 (LOW 고정)
#define ESC_DRIVE_PIN     4
#define ESC_STEER_PIN     5
#define PPM_PIN           6

// ---------------- 설정 ----------------
#define PPM_CH_NUM        8
#define PPM_SYNC_US       4000      // 이보다 긴 간격 = 프레임 시작
#define PPM_TIMEOUT_US    100000UL  // 100ms 프레임 없음 → 수신 끊김

#define LOOP_PERIOD_MS    20        // 50Hz
#define PRINT_PERIOD_MS   200
#define ARM_TIME_MS       3000      // 부팅 후 ESC 중립 유지 시간

#define DZ2               10        // 주행 데드존 (fv 단위, ±400 기준)
#define DZ4               10        // 조향 데드존

#define DRIVE_LIMIT       30        // 주행 출력 제한 (%), 시험 후 100까지 올리세요
#define STEER_LIMIT       100       // 조향 출력 제한 (%)
#define DRIVE_REVERSE     0         // 1: 주행 방향 반전
#define STEER_REVERSE     0         // 1: 조향 방향 반전

// ---------------- 객체/변수 ----------------
Servo mservoD;
Servo mservoS;

volatile uint16_t      ppm_ch[PPM_CH_NUM + 1] = { 0, 1500, 1500, 1500, 1500, 1500, 0, 1500, 1500 };
volatile uint8_t       ppm_idx = PPM_CH_NUM + 1;
volatile unsigned long ppm_last_frame_us = 0;

int   valueCH[PPM_CH_NUM + 1];
float avgCH2 = 1500, avgCH4 = 1500;
float fvCH2 = 0, fvCH4 = 0;
byte  Ocu = 0;

int drive_out = 90, steer_out = 90;
unsigned long loop_timer = 0, print_timer = 0, boot_ms = 0;

// ---------------- PPM ISR ----------------
void read_me() {
  static unsigned long t_prev = 0;
  unsigned long t  = micros();
  unsigned long iv = t - t_prev;
  t_prev = t;

  if (iv > PPM_SYNC_US) {
    ppm_idx = 1;
    ppm_last_frame_us = t;
    return;
  }
  if (ppm_idx >= 1 && ppm_idx <= PPM_CH_NUM) {
    if (iv >= 800 && iv <= 2200) ppm_ch[ppm_idx] = (uint16_t)iv;
    ppm_idx++;
  }
}

// ---------------- RC 입력 처리 ----------------
float applyDeadzone(float v, int dz) {
  if (v <= -dz) return v + dz;
  if (v >=  dz) return v - dz;
  return 0;
}

void GetvalCH() {
  uint16_t c[PPM_CH_NUM + 1];
  unsigned long last;
  noInterrupts();
  for (int i = 0; i <= PPM_CH_NUM; i++) c[i] = ppm_ch[i];
  last = ppm_last_frame_us;
  interrupts();

  for (int i = 1; i <= PPM_CH_NUM; i++) valueCH[i] = c[i];

  bool link_alive = (last != 0) && ((micros() - last) < PPM_TIMEOUT_US);
  Ocu = (link_alive && valueCH[6] > 1100 && valueCH[6] < 1900) ? 1 : 0;

  avgCH2 = avgCH2 * 0.5 + valueCH[2] * 0.5;
  avgCH4 = avgCH4 * 0.5 + valueCH[4] * 0.5;

  fvCH2 = applyDeadzone(map(int(avgCH2), 1000, 2000, -400, 400), DZ2);
  fvCH4 = applyDeadzone(map(int(avgCH4), 1000, 2000, -400, 400), DZ4);
}

// fv(-390~390) → 서보 각도(0~180), 제한·반전 적용
int toAngle(float fv, int limit_pct, bool reverse) {
  if (reverse) fv = -fv;
  float span = 90.0f * limit_pct / 100.0f;           // 중립 90 기준 최대 편차
  float a = 90.0f + (fv / 390.0f) * span;
  return constrain((int)a, (int)(90 - span), (int)(90 + span));
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);

  pinMode(GRIND_PIN, OUTPUT);
  pinMode(PUMP_PIN, OUTPUT);
  digitalWrite(GRIND_PIN, LOW);
  digitalWrite(PUMP_PIN, LOW);

  mservoD.attach(ESC_DRIVE_PIN);
  mservoS.attach(ESC_STEER_PIN);
  mservoD.write(90);
  mservoS.write(90);

  pinMode(PPM_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PPM_PIN), read_me, FALLING);

  boot_ms = millis();
  Serial.println(F("Drive test start - ESC arming (neutral)"));
}

void loop() {
  if ((millis() - loop_timer) < LOOP_PERIOD_MS) return;
  loop_timer = millis();

  GetvalCH();

  bool arming = (millis() - boot_ms) < ARM_TIME_MS;

  if (Ocu == 1 && !arming) {
    drive_out = toAngle(fvCH2, DRIVE_LIMIT, DRIVE_REVERSE);
    steer_out = toAngle(fvCH4, STEER_LIMIT, STEER_REVERSE);
  } else {
    drive_out = 90;     // Failsafe / 아밍 중: 중립
    steer_out = 90;
  }
  mservoD.write(drive_out);
  mservoS.write(steer_out);

  if ((millis() - print_timer) >= PRINT_PERIOD_MS) {
    print_timer = millis();
    Serial.print(arming ? F("ARMING  ") : (Ocu ? F("LINK OK ") : F("FAILSAFE")));
    Serial.print(F(" | CH1-8:"));
    for (int i = 1; i <= PPM_CH_NUM; i++) { Serial.print(' '); Serial.print(valueCH[i]); }
    Serial.print(F(" | fv2=")); Serial.print((int)fvCH2);
    Serial.print(F(" fv4="));   Serial.print((int)fvCH4);
    Serial.print(F(" | drive=")); Serial.print(drive_out);
    Serial.print(F(" steer="));   Serial.println(steer_out);
  }
}
