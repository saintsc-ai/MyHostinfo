# Smart Weather Clock 신판(SDC2, ESP32-C2) 설치 방법

같은 이름("Smart Weather Clock", SD Pro)으로 팔리는 날씨 시계 중에 **칩이 ESP32-C2(ESP8684)로 바뀐 신판**이 있습니다. 이 판은 [SmallTV 설치 방법](smalltv.md)의 `SDP-hostinfo-smalltv.bin`(ESP8266용)이 **돌지 않습니다.** 이 문서의 `SDC2_hostinfo_v1.0.bin`을 씁니다.

> **아직 실물에서 시험하지 않은 첫 판입니다.** 아래 '안전장치' 덕분에 잘못돼도 원래 펌웨어로 돌아갈 수 있도록 만들었지만, 펌웨어를 바꾸는 일은 각자 판단해서 진행하세요. 결과(잘 됨·안 됨, 화면 사진)를 이슈로 남겨 주시면 고치겠습니다.

## 내 시계가 어느 판인가

원래 펌웨어 설정 페이지의 **Firmware Update (OTA)** 안내 문구, 또는 `http://<시계 주소>/version`을 봅니다.

| 안내 문구 / `/version` | 기판 | 올릴 파일 |
|---|---|---|
| `SDC2`로 시작하는 파일을 쓰라고 함 / `SDC2 V1.2.x` | 가운데 작은 검은 칩 `ESP8684`, 기판에 새긴 꼬불꼬불한 안테나 | **[`bin/SDC2_hostinfo_v1.0.bin`](../bin/SDC2_hostinfo_v1.0.bin)** (이 문서) |
| `SDP`로 시작하는 파일을 쓰라고 함 / `SD Pro V1.x` | 은색 금속 뚜껑을 씌운 모듈(ESP-12F) | [`bin/SDP-hostinfo-smalltv.bin`](../bin/SDP-hostinfo-smalltv.bin) ([smalltv.md](smalltv.md)) |

| 구판 — ESP8266 ([smalltv.md](smalltv.md)) | 신판 — ESP32-C2 (이 문서) |
|---|---|
| <img src="images/ultra/6-board-esp12f.jpg" width="260" alt="구판 기판: 은색 금속 뚜껑 모듈 ESP-12F"> | <img src="images/sdc2/1-board.jpg" width="260" alt="신판 기판: 작은 검은 칩과 기판에 새긴 꼬불꼬불한 안테나"> |
| **은색 금속 뚜껑을 씌운 네모 모듈**(ESP-12F) | **작은 검은 칩**(`ESP8684`) + 기판에 새긴 **꼬불꼬불한 금색 안테나** |
| 업데이트 안내: 파일 이름 `SDP…` | 업데이트 안내: 파일 이름 `SDC2…` |
| `bin/SDP-hostinfo-smalltv.bin` | `bin/SDC2_hostinfo_v1.0.bin` |

<img src="images/sdc2/3-ota-sdc2.png" width="360" alt="신판 업데이트 화면: Please use firmware starting with SDC2"> <img src="images/sdc2/2-chip-esp8684.jpg" width="220" alt="신판 칩 확대: ESP8684">

*왼쪽: 신판의 업데이트 화면 — `SDC2`로 시작하는 파일을 요구합니다(그림의 `SDP_V1.1.8…bin`은 순정 화면 Firmware github 버튼에서 받은 구판용 파일이라 **올리면 안 되는** 예). 오른쪽: 신판 칩 `ESP8684` 확대.*

**주의**
- **SDC2 시계에 `SDP…`로 시작하는 파일을 올리지 마세요.** 제조사 저장소([JUZIPi-tech/SD_PRO](https://github.com/JUZIPi-tech/SD_PRO))에 있는 `SDP_V1.1.8_….bin`도 ESP8266용이라 SDC2 시계에는 맞지 않습니다. 원래 펌웨어의 업데이트 화면은 파일 이름만 보고 받아 쓰기 때문에, 잘못 올리면 시계가 켜지지 않을 수 있습니다. 이 시계는 USB가 전원 전용이라, 그렇게 되면 케이스를 열고 기판에 선을 연결해야 고칠 수 있습니다.
- 반대로 `SDC2_hostinfo_v1.0.bin`을 ESP8266 판(SDP)에 올려도 안 됩니다.

## 안전장치

- 원래 펌웨어는 **지워지지 않습니다.** 원래 펌웨어 칸(`app0`)은 그대로 두고, 이 펌웨어는 업데이트가 쓰는 다른 칸(`app1`)에 들어갑니다.
- 이 펌웨어는 다음 경우에 **원래 펌웨어로 다시 켭니다.**

| 상황 | 동작 |
|---|---|
| 처음 올린 뒤 10분 안에 '일을 한 번' 못 함(Wi-Fi 주소를 받고, 설정 페이지가 한 번 열리거나 서버 정보를 한 번 받아야 함) | 10분 뒤 원래 펌웨어로 |
| 고장으로 다시 켜지기가 3번 연속 | 원래 펌웨어로 |
| **전원을 꽂고 10초 안에 뽑기를 3번 연속** | 원래 펌웨어로(네트워크·비밀번호 없이 되는 비상 탈출구) |
| 60초 넘게 Wi-Fi에 못 붙음 | 열린 Wi-Fi `hostinfo-rescue`가 뜸 → 휴대폰으로 붙어 `http://192.168.4.1`에서 원래 펌웨어로 돌아가기 |
| 설정 페이지의 **순정 펌웨어로 돌아가기** 버튼 | 원래 펌웨어로 |

- 안전장치는 이 시계를 실물로 분석한 [sdc2-desk-clock](https://github.com/andrewng77/sdc2-desk-clock)(MIT)의 것을 가져왔습니다. 화면 핀·파티션·업데이트 방식도 그 프로젝트의 기록을 따랐습니다.

## 설치

1. **원래 펌웨어로 Wi-Fi에 붙입니다.** 이 펌웨어는 원래 펌웨어가 저장한 Wi-Fi 이름·비밀번호를 그대로 읽어 씁니다(2.4GHz, WPA2).
2. 서버 쪽 프로그램을 설치합니다 → [server.md](server.md). 같은 LAN에서 `--broadcast`로 돌고 있으면 시계가 저절로 받습니다.
3. (권장) sdc2-desk-clock README의 '2. Make a backup first'로 시계 플래시 전체(4MB)를 백업합니다. SDC2 원래 펌웨어 파일은 제조사가 공개하지 않았습니다.
4. 원래 펌웨어 설정 페이지 → **Firmware Update (OTA)** → 파일 선택에서 `SDC2_hostinfo_v1.0.bin`을 고르고 **Start Update**.
   - **파일 이름을 바꾸지 마세요.** `SDC2`로 시작해야 받습니다.
   - PC에서 올리려면: `curl -F "update=@SDC2_hostinfo_v1.0.bin" http://<시계 주소>/update_ota`
5. 1분쯤 뒤 화면에 **Wi-Fi 이름과 주소가 15초 동안 크게** 나옵니다.
6. **10분 안에** 휴대폰이나 PC 브라우저로 그 주소(`http://<주소>/`)를 한 번 엽니다. 서버 정보가 이미 화면에 들어오고 있다면 열지 않아도 됩니다. 그러면 펌웨어가 자리를 잡고, 그 뒤로는 10분 제한이 없습니다.
7. 설정 페이지에서 날씨 위치, 시간대, 관리 비밀번호를 넣고 **저장하고 다시 켜기**를 누릅니다.

## 설정 페이지

| 항목 | 내용 |
|---|---|
| SSID | 비우면 원래 펌웨어의 Wi-Fi를 씁니다. 쉼표로 4개까지 넣으면 돌아가며 붙고, 다 안 되면 원래 펌웨어의 Wi-Fi로도 붙어 봅니다(잘못 넣어도 갇히지 않음) |
| 날씨 위치 | `위도,경도[,이름]`. 비우면 서버가 알려 준 위치, 그것도 없으면 IP로 대략 찾습니다. `off`면 날씨를 끕니다 |
| 시간대 | POSIX 형식. 기본 `KST-9`(한국). 예: 중부 유럽 `CET-1CEST,M3.5.0,M10.5.0/3` |
| 보일 서버 | `all` 또는 서버 이름 하나 |
| 알림 보낼 서버 주소 | Wi-Fi로 브로드캐스트가 넘어가지 않는 곳에서 서버 주소를 쉼표로 적습니다 |
| 화면 뒤집기, 글자색, 배경 | 투명·거울 케이스면 좌우 뒤집기. 배경은 검정 또는 단색(이미지 배경은 이 판에서 지원하지 않음) |
| 관리 비밀번호 | 넣으면 저장과 '순정으로 돌아가기'에 필요합니다 |

- 상태(JSON): `http://<주소>/safety/status` — 시험 중인지(`kept`), 남은 시간, 남은 메모리 등.

## 새 판으로 올리기·원래 펌웨어로 되돌리기

- 이 펌웨어에는 Wi-Fi 업데이트(OTA)가 없습니다. 설정 페이지에서 **순정 펌웨어로 돌아가기**를 누른 뒤, 원래 펌웨어의 **Firmware Update (OTA)**에서 새 `SDC2_…bin`을 올립니다.
- 원래 펌웨어만 쓰려면 **순정 펌웨어로 돌아가기**를 누르면 끝입니다.

## SmallTV(ESP8266) 판과 다른 점

- 화면 종류 고르기 없음(1.54" 240×240 고정), 이미지 배경 없음, `hostinfo-xxxxxx.local` 이름 없음(주소로 접속), OTA 없음
- 시간대를 고를 수 있음

## 참고

- 화면 연결: SCLK GPIO1, MOSI GPIO2, DC GPIO0, RST GPIO3, CS 없음(SPI 모드 3), 백라이트 GPIO5(LOW일 때 켜짐), 26MHz 크리스털, 4MB 플래시.
- 소스: [`firmware/sdc2/`](../firmware/sdc2/) — ESP-IDF 5.5.1. Arduino는 ESP32-C2를 빌드하지 못해 ESP-IDF로 만들었고, 화면 그리기는 SmallTV 판과 같은 Adafruit GFX를 씁니다.
