# ESP32-S3 Super Mini AI 음성 챗봇

버튼을 누르면 3초간 녹음해 PC 중계 서버로 보내고, 돌아온 음성을 재생합니다. OLED에는 대기, 듣기, 생각, 말하기 표정이 움직입니다.

## 배선

| 부품 | 핀 | ESP32-S3 |
|---|---|---|
| INMP441 마이크 | WS / SCK / SD | GPIO 4 / 5 / 6 |
| | VDD / GND / L/R | 3V3 / GND / **GND** |
| MAX98357A 앰프 | BCLK / LRC / DIN | GPIO 9 / 10 / 11 |
| | VIN / GND | 5V / GND |
| SSD1306 OLED (0x3C) | SDA / SCL | GPIO 7 / 8 |
| | VCC / GND | 3V3 / GND |
| 버튼 | 양쪽 | GPIO 2 / GND |

## 설정과 업로드

1. `config.example.h`를 `config.h`로 복사하고 Wi-Fi 정보와 PC 서버 주소를 입력합니다. `config.h`는 git에 올라가지 않습니다.
2. Arduino IDE에서 `esp32` 보드 패키지 3.3.x와 `Adafruit SSD1306`, `Adafruit GFX Library`를 설치합니다.
3. 보드 옵션을 다음과 같이 고릅니다.

| 항목 | 값 |
|---|---|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Enabled (꺼져 있으면 시리얼 로그가 USB로 나오지 않습니다) |
| Flash Size / Mode | 4MB / DIO |
| PSRAM | **QSPI PSRAM** (OPI 아님) |
| Partition Scheme | Huge APP (3MB No OTA/1MB SPIFFS) |

arduino-cli를 쓰면 위 옵션과 라이브러리 버전이 `sketch.yaml`에 고정되어 있습니다.

```
arduino-cli compile --profile supermini ESP32S3_Voice_Bot
arduino-cli upload --profile supermini -p COM3 ESP32S3_Voice_Bot
```

포트가 보이지 않으면 BOOT를 누른 채 USB를 꽂아 업로드하고, 끝나면 RESET을 누르세요.

## 서버 규격

`POST /chat_voice`에 16kHz 16비트 모노 raw PCM을 보내고, 24kHz 16비트 모노 raw PCM을 200 응답으로 받습니다.

## 실기 확인 항목

- [ ] 부팅 로그의 PSRAM 값이 약 2MB이고 녹음 버퍼가 96000 bytes(3.0초)인지. PSRAM이 0이면 보드 옵션이나 칩 표기를 확인합니다.
- [ ] 대기 표정이 나오고 약 4초마다 눈을 깜빡이는지. 화면이 밀리거나 깨지면 SH1106 OLED일 수 있으며, 이 스케치는 SSD1306만 지원합니다.
- [ ] 버튼을 누르면 듣기, 생각, 말하기, 대기 순서로 바뀌는지.
- [ ] 말할 때 로그의 peak가 5000~25000 정도인지. 0이면 마이크 배선을, 32767이면 `MIC_GAIN_BITS`를 낮춥니다.
- [ ] 재생 속도와 음높이가 자연스러운지, 끊김이나 잡음이 없는지.
- [ ] 말하는 동안 입이 음량에 따라 움직이는지.
- [ ] 큰 소리에서 보드가 재시작하지 않는지. 재시작하면 `SPEAKER_VOLUME_PERCENT`를 낮추거나 앰프 전원을 분리합니다.
- [ ] 서버를 끈 상태와 Wi-Fi가 끊긴 상태에서 버튼을 눌러도 대기 표정으로 돌아오는지.
