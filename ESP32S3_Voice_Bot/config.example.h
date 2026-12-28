// 이 파일을 config.h로 복사한 뒤 값을 바꾸세요. config.h는 git에 올라가지 않습니다.
#pragma once

// ESP32-S3는 2.4GHz Wi-Fi만 지원합니다.
#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// PC 중계 서버 주소 (PC의 로컬 IP로 수정)
#define SERVER_URL "http://192.168.0.10:5000/chat_voice"

// 스피커 음량 (0~100)
#define SPEAKER_VOLUME_PERCENT 70

// 마이크 증폭 단계 (0~8). 1 올릴 때마다 2배(+6dB)입니다.
// 시리얼 모니터의 peak 값이 말할 때 5000~25000 정도면 적당합니다.
#define MIC_GAIN_BITS 4
