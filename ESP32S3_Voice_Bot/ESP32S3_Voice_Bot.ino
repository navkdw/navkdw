// ESP32-S3 Super Mini AI 음성 챗봇
//
// 버튼을 누르면 3초간 녹음해 PC 중계 서버로 보내고, 돌아온 음성을 재생합니다.
// 서버 규격: POST 16kHz 16비트 모노 raw PCM -> 응답 24kHz 16비트 모노 raw PCM
//
// 배선, 보드 설정, 실기 확인 항목은 README.md를 보세요.

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP_I2S.h>

#if !__has_include("config.h")
#error "config.example.h를 config.h로 복사하고 Wi-Fi 정보와 서버 주소를 입력하세요."
#endif
#include "config.h"
#include "audio_utils.h"
#include "faces.h"

// ---------- 핀맵 ----------
const int MIC_WS_PIN = 4;
const int MIC_SCK_PIN = 5;
const int MIC_SD_PIN = 6;
const int SPK_BCLK_PIN = 9;
const int SPK_LRC_PIN = 10;
const int SPK_DIN_PIN = 11;
const int OLED_SDA_PIN = 7;
const int OLED_SCL_PIN = 8;
const int BUTTON_PIN = 2;  // 다른 쪽은 GND

// ---------- 오디오 ----------
const uint32_t MIC_SAMPLE_RATE = 16000;
const uint32_t SPK_SAMPLE_RATE = 24000;
const size_t RECORD_SAMPLES = MIC_SAMPLE_RATE * 3;      // 3초
const size_t MIN_RECORD_SAMPLES = MIC_SAMPLE_RATE * 1;  // 메모리가 부족할 때의 하한
const size_t MIC_DMA_FRAMES = 6 * 240;                  // ESP_I2S 기본 DMA 버퍼 크기
const size_t CHUNK_SAMPLES = 480;

// ---------- 통신 ----------
const uint32_t WIFI_TIMEOUT_MS = 15000;
const uint16_t SERVER_TIMEOUT_MS = 30000;  // STT + LLM + TTS 처리 시간
const uint32_t STREAM_STALL_MS = 5000;     // 재생 중 데이터가 끊긴 것으로 보는 시간

const uint8_t OLED_ADDRESS = 0x3C;
const uint32_t FRAME_MS = 40;

Adafruit_SSD1306 display(128, 64, &Wire, -1, 400000, 400000);
I2SClass mic;
I2SClass speaker;
MicConverter micConverter(MIC_GAIN_BITS);

int16_t *recordBuffer = nullptr;
size_t recordCapacity = 0;
bool audioReady = false;

// 화면 태스크와 공유하는 값
volatile BotState botState = STATE_IDLE;
volatile int mouthLevel = 0;

// ---------- 화면 ----------
// 녹음, 서버 대기, 재생이 loop()를 막아도 표정이 움직이도록 별도 태스크에서 그립니다.
// 초기화 이후 display 객체는 이 태스크만 사용합니다.
void displayTask(void *) {
  BotState shown = STATE_IDLE;
  uint32_t stateStart = millis();
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    BotState current = botState;
    if (current != shown) {
      shown = current;
      stateStart = millis();
    }
    display.clearDisplay();
    drawFace(display, shown, millis() - stateStart, mouthLevel);
    display.display();
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS));
  }
}

void setupDisplay() {
  Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
  // 마지막 인자 false: 위에서 지정한 핀을 라이브러리가 다시 초기화하지 않게 합니다.
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, true, false)) {
    Serial.println("오류: OLED 버퍼 할당 실패. 화면 없이 계속합니다.");
    return;
  }
  Wire.beginTransmission(OLED_ADDRESS);
  if (Wire.endTransmission() != 0) {
    Serial.println("경고: OLED가 0x3C에서 응답하지 않습니다. 화면 없이 계속합니다.");
    return;
  }
  xTaskCreatePinnedToCore(displayTask, "display", 4096, nullptr, 1, nullptr, 0);
}

// ---------- 메모리 ----------
void allocateRecordBuffer() {
  // 조각나기 전에 부팅 시 한 번만 할당합니다. PSRAM이 없으면 내부 RAM을 쓰고,
  // 그래도 부족하면 녹음 시간을 0.5초씩 줄입니다.
  for (size_t n = RECORD_SAMPLES; n >= MIN_RECORD_SAMPLES; n -= MIC_SAMPLE_RATE / 2) {
    size_t bytes = n * sizeof(int16_t);
    recordBuffer = psramFound() ? (int16_t *)ps_malloc(bytes) : nullptr;
    if (!recordBuffer) recordBuffer = (int16_t *)malloc(bytes);
    if (recordBuffer) {
      recordCapacity = n;
      break;
    }
  }
  Serial.printf("PSRAM: %u bytes, 녹음 버퍼: %u bytes (%.1f초)\n", (unsigned)ESP.getPsramSize(),
                (unsigned)(recordCapacity * sizeof(int16_t)), (float)recordCapacity / MIC_SAMPLE_RATE);
}

// ---------- I2S ----------
bool setupAudio() {
  // INMP441은 32비트 슬롯에 24비트 데이터를 보냅니다. L/R 핀이 GND이면 왼쪽 슬롯입니다.
  mic.setPins(MIC_SCK_PIN, MIC_WS_PIN, -1, MIC_SD_PIN);
  if (!mic.begin(I2S_MODE_STD, MIC_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO,
                 I2S_STD_SLOT_LEFT)) {
    Serial.println("오류: 마이크 I2S 초기화 실패");
    return false;
  }
  // 모노 음성을 좌우에 복사해 보내므로 스테레오로 엽니다.
  speaker.setPins(SPK_BCLK_PIN, SPK_LRC_PIN, SPK_DIN_PIN);
  if (!speaker.begin(I2S_MODE_STD, SPK_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
                     I2S_STD_SLOT_BOTH)) {
    Serial.println("오류: 스피커 I2S 초기화 실패");
    return false;
  }
  return true;
}

// ---------- Wi-Fi ----------
bool ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  Serial.print("Wi-Fi 연결 중");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > WIFI_TIMEOUT_MS) {
      Serial.println("\n오류: Wi-Fi 연결 실패. 버튼을 누르면 다시 시도합니다.");
      return false;
    }
    delay(250);
    Serial.print(".");
  }
  Serial.printf("\nWi-Fi 연결 완료, IP: %s\n", WiFi.localIP().toString().c_str());
  return true;
}

// ---------- 녹음 ----------
// 녹음한 샘플 수를 반환합니다. 실패하면 0입니다.
size_t recordVoice() {
  static int32_t raw[CHUNK_SAMPLES];

  // 버튼을 누르기 전에 DMA에 쌓인 오래된 소리를 버립니다.
  for (size_t dropped = 0; dropped < MIC_DMA_FRAMES; dropped += CHUNK_SAMPLES) {
    if (mic.readBytes((char *)raw, sizeof(raw)) != sizeof(raw)) return 0;
  }

  micConverter.reset();
  size_t count = 0;
  int32_t peak = 0;
  while (count < recordCapacity) {
    size_t want = min(CHUNK_SAMPLES, recordCapacity - count);
    size_t bytes = want * sizeof(int32_t);
    if (mic.readBytes((char *)raw, bytes) != bytes) return 0;
    for (size_t i = 0; i < want; i++) {
      int16_t s = micConverter.convert(raw[i]);
      recordBuffer[count++] = s;
      peak = max(peak, abs((int32_t)s));
    }
  }
  Serial.printf("녹음 완료: %u bytes, peak %ld\n", (unsigned)(count * sizeof(int16_t)), (long)peak);
  if (peak == 0) Serial.println("경고: 마이크 신호가 0입니다. SD, SCK, WS, L/R 배선을 확인하세요.");
  return count;
}

// ---------- 재생 ----------
void playResponse(HTTPClient &http) {
  // 샘플이 홀수 바이트로 끊겨 오면 남은 1바이트를 버퍼 맨 앞에 두고 이어 받습니다.
  static int16_t mono[CHUNK_SAMPLES];
  static int16_t stereo[CHUNK_SAMPLES * 2];
  uint8_t *bytes = (uint8_t *)mono;

  NetworkClient *stream = http.getStreamPtr();
  if (!stream) return;
  int expected = http.getSize();  // 길이를 모르면 -1
  size_t received = 0;
  size_t carried = 0;
  uint32_t lastData = millis();

  while (expected < 0 || received < (size_t)expected) {
    int available = stream->available();
    if (available <= 0) {
      if (!stream->connected()) break;
      if (millis() - lastData > STREAM_STALL_MS) {
        Serial.println("오류: 음성 수신이 중단되었습니다.");
        break;
      }
      delay(1);
      continue;
    }

    size_t want = min((size_t)available, sizeof(mono) - carried);
    if (expected >= 0) want = min(want, (size_t)expected - received);
    int got = stream->read(bytes + carried, want);
    if (got <= 0) {
      delay(1);
      continue;
    }
    lastData = millis();
    received += got;

    size_t total = carried + got;
    size_t samples = total / sizeof(int16_t);
    if (samples > 0) {
      int32_t peak = monoToStereo(mono, samples, SPEAKER_VOLUME_PERCENT, stereo);
      mouthLevel = min((int32_t)100, peak * 100 / 16000);
      botState = STATE_SPEAKING;
      speaker.write((const uint8_t *)stereo, samples * 2 * sizeof(int16_t));
    }
    carried = total % sizeof(int16_t);
    if (carried) bytes[0] = bytes[total - 1];
  }

  mouthLevel = 0;
  delay(80);  // DMA에 남은 약 60ms 분량이 모두 재생될 때까지 말하기 표정을 유지합니다.
  Serial.printf("재생 완료: %u bytes (%.1f초)\n", (unsigned)received,
                (float)received / (SPK_SAMPLE_RATE * sizeof(int16_t)));
}

// ---------- 대화 1회 ----------
void runConversation() {
  if (!audioReady || !recordBuffer) {
    Serial.println("오류: 오디오 또는 녹음 버퍼가 준비되지 않았습니다.");
    return;
  }
  if (!ensureWiFi()) return;

  botState = STATE_LISTENING;
  Serial.println("녹음 시작 (말씀하세요)");
  size_t samples = recordVoice();
  if (samples == 0) {
    Serial.println("오류: 마이크 읽기 실패");
    return;
  }

  botState = STATE_THINKING;
  Serial.println("서버로 전송하고 응답을 기다립니다.");
  HTTPClient http;
  // HTTP/1.0으로 요청해 청크 길이 문자열이 음성에 섞이지 않게 합니다.
  http.useHTTP10(true);
  http.setConnectTimeout(5000);
  http.setTimeout(SERVER_TIMEOUT_MS);
  if (!http.begin(SERVER_URL)) {
    Serial.println("오류: SERVER_URL 형식이 잘못되었습니다.");
    return;
  }
  http.addHeader("Content-Type", "application/octet-stream");
  int code = http.POST((uint8_t *)recordBuffer, samples * sizeof(int16_t));
  if (code == HTTP_CODE_OK) {
    playResponse(http);
  } else {
    Serial.printf("오류: 서버 응답 실패 (%d %s)\n", code, http.errorToString(code).c_str());
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  allocateRecordBuffer();
  setupDisplay();
  audioReady = setupAudio();

  WiFi.mode(WIFI_STA);
  ensureWiFi();
}

void loop() {
  if (digitalRead(BUTTON_PIN) == LOW) {
    delay(50);  // 디바운스
    if (digitalRead(BUTTON_PIN) == LOW) {
      runConversation();
      botState = STATE_IDLE;
      while (digitalRead(BUTTON_PIN) == LOW) delay(10);
    }
  }
  delay(20);
}
