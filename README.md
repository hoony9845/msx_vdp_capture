# MSX VDP 캡쳐 카트리지 (RP2350B)

**한국어** · [English](#english)

![MSX VDP Capture 카트리지 (rev 0.5)](docs/images/msx_vdp_capture.jpg)

*사진은 rev 0.5. rev 0.6은 스위치(SW1–SW3)가 뒷면이고 VDP LED가 세로로 놓인다([hardware/](hardware/README.md)).*

MSX1 / MSX2 / MSX2+ / turbo R의 **실행 중인 화면을 PNG 스크린샷이나 AVI 동영상(소리 포함)으로 SD 카드에 저장**하는 카트리지.
버튼 두 개(SHOT, REC)는 위쪽 가장자리(rev 0.6은 뒷면 실장), 상태 LED는 위쪽 가장자리, VDP 선택 DIP 스위치는 왼쪽 옆면, 오디오 입력 단자는 오른쪽 옆면에 있다.

MSX 슬롯에는 영상 신호가 없다. 그래서 이 카트리지는 CPU가 VDP 포트(98h–9Bh)에 보내는 I/O를 **엿들어서**
RP2350 안에 MSX의 VDP(V9958 호환, V9938/TMS9918 포함)를 똑같이 다시 만들고, 각 줄을 그 줄이 화면에 나갈 때의 레지스터로 그린다.
버스에는 아무것도 내보내지 않는다. 자세한 원리는 [docs/hardware.md](docs/hardware.md).

**외장 VDP**도 같은 방법으로 캡쳐한다: **V9968 + geo3d**(HRA!의 V9968 카트리지, 88h–8Fh)와 **V9990**(GFX9000/PowerGraph, 60h–6Fh).
카트리지 왼쪽 옆면의 **VDP 선택 DIP 스위치**로 한 칩을 고른다. 자세한 내용은 [docs/external_vdp.md](docs/external_vdp.md).

- 보드: **Waveshare Core2350B B1/B2** (RP2350B, PSRAM 필요). 참조 설계: msx_v9990 `fab_core2350b`
- 카트리지 PCB (KiCad 8, JLCPCB 주문용 거버 포함): [hardware/](hardware/README.md)
- VDP 코어: msx_v9990의 V9968 코어(V9958 상위 호환, openMSX·RTL과 비교 검증됨)를 본체 VDP에는 V9958 호환 모드로,
  외장 V9968에는 그대로(geo3d 포함) 재사용. V9990 코어도 msx_v9990에서 가져옴

## 녹화 영상 예

실기에서 이 카트리지로 녹화한 영상 (AVI를 MP4로 바꿔 올림). 이미지를 누르면 YouTube로 간다.

| | |
|---|---|
| [![YS II 오프닝 (내장 VDP)](https://img.youtube.com/vi/6sjP2bkIOPU/hqdefault.jpg)](https://youtu.be/6sjP2bkIOPU)<br>YS II 오프닝 (내장 VDP) | [![Ghost'n Goblins (V9990)](https://img.youtube.com/vi/6Yu6_PPEtHw/hqdefault.jpg)](https://youtu.be/6Yu6_PPEtHw)<br>Ghost'n Goblins (V9990) |
| [![Bubble Bobble (내장 VDP)](https://img.youtube.com/vi/qD-gF-cv8OA/hqdefault.jpg)](https://youtu.be/qD-gF-cv8OA)<br>Bubble Bobble (내장 VDP) | [![Night Raven (V9968 + geo3D)](https://img.youtube.com/vi/ChTLJFS5o1I/hqdefault.jpg)](https://youtu.be/ChTLJFS5o1I)<br>Night Raven (V9968 + geo3D) |

## 사용법

1. MSX 전원을 끈 상태에서 카트리지를 꽂는다. micro SD 카드(FAT32 또는 exFAT)를 넣는다.
   소리도 녹음하려면 MSX의 오디오 출력을 카트리지의 **AUDIO IN**(3.5mm)에 케이블로 연결한다.
   캡쳐할 VDP는 먼저 **DIP 스위치(VDP SEL)**로 고른다: 1 = V9968, 2 = V9990, 3 = MSX(98h의 V9968, 본체 내장).
   스위치가 모두 OFF이면 `CAPTURE.INI`의 `chip=`을 본다. 숫자는 스위치와 같다: 1 = 외장 V9968 카트리지(88h), 2 = V9990, 3 = 본체에 내장된 V9968(98h). 그 밖의 값이거나 줄이 없으면 3.
   파란 LED(rev 0.6은 위에서부터 9968 / 9990 / MSX)가 지금 따라가는 칩을 보여 준다: 98h(DIP 3, `chip=3`, 기본)는 MSX, 88h의 V9968(DIP 1, `chip=1`)은 9968, V9990(DIP 2, `chip=2`)은 9990. 부팅 직후 INI를 읽기 전에도 MSX가 켜진다. `stat`의 칩 줄도 같은 이름과 포트(`MSX VDP at 98h`)로 시작한다.
2. 전원을 켠다. STAT LED(녹색)가 켜지면 준비 완료.
3. **SHOT** 버튼: 다음 프레임을 `MSXCAP/SHOTnnnn.PNG`로 저장 (저장되면 STAT LED가 잠깐 깜빡임)
4. **REC** 버튼: 녹화 시작/정지 → `MSXCAP/VIDnnnn.AVI` (누르는 즉시 REC LED 켜짐, 1GB마다, 그리고 화면의 도트 폭이 바뀌면 다음 파일로 이어짐)

**SD 카드**: 녹화는 소리까지 합쳐 약 300KB/s(한 시간에 약 1GB)를 쓴다. **정품 Class 10 이상 32GB**(FAT32)를 권한다.
이 보드는 SD를 SPI 24MHz로 쓰므로 UHS 속도 등급(U3, V30, A2)은 이점이 없고, 중요한 것은 쓰기 중 멈추지 않는 것이다.
- Samsung 32GB UHS-I: 60fps 36초 녹화에서 프레임 손실 0 (4MB 쓰기 속도 약 2.1MB/s, `bench` 명령).
- 브랜드 없는 4GB(HC): 쓰기 중 0.5초 넘게 멈춘다. 대기 한도가 짧던 때는 녹화가 몇 초 만에 `FR_DISK_ERR`로 끝났고,
  한도를 늘린 뒤에는 끝나지만 프레임을 많이 놓쳤다(파일 미리 확보와 384MHz 이전 측정, 이후 재측정 안 함).
- 에러가 나면 STAT LED가 빠르게 깜박인다. 카드를 한 번 뺐다 꽂으면 풀린다.
- 녹화 중에 전원이 꺼지거나 보드가 다시 시작되면 그 `VIDnnnn.AVI`는 닫히지 못한 채 남는다(재생할 수 없으니 지워도 된다).
  (카드에 큰 파일이 많이 남아 있으면 첫 REC가 느려질 수 있다고 본다.)

설정은 SD 카드의 `MSXCAP/CAPTURE.INI` (처음 켤 때 기본값으로 만들어짐):

| 키 | 기본값 | 설명 |
|---|---|---|
| `chip` | `3` | DIP 스위치가 모두 OFF일 때 캡쳐할 칩. 숫자는 DIP 스위치와 같다: `1` = 외장 V9968 카트리지 (88h), `2` = V9990, `3` = 본체 내장 V9968 (98h). 그 밖의 값이나 줄이 없으면 `3`. DIP 스위치가 하나라도 켜져 있으면 스위치가 먼저다 |
| `vdp` | `auto` | `auto` (V9938/V9958, 대부분의 MSX1 소프트웨어도 맞음) / `tms9918` (레지스터 번호 3비트) |
| `palette` | `auto` | `auto`: 소프트웨어가 팔레트를 쓰기 전까지 TMS9918 색 (MSX1), 이후 팔레트 / `msx2` / `tms` |
| `width` | `auto` | 동영상 폭: `auto` (화면 모드를 따라간다: 512도트 모드면 512, 아니면 256. 모드가 0.3초 넘게 다른 폭으로 바뀌면 그 파일을 닫고 새 폭으로 다음 `VIDnnnn.AVI`를 이어서 연다. V9990은 그 화면 폭, 512를 넘으면 절반), `256`, `512` (고정) |
| `fps` | `full` | `full` = 매 프레임 (59.92/50.16fps), `half` = 한 프레임 걸러 |
| `keyframe` | `120` | 키 프레임 간격 (플레이어에서 탐색 단위) |
| `shot` | `native` | `native` (256/512 × 192/212, V9990은 화면 그대로) / `double` (256도트 이하 가로 2배, 240줄 이하 세로 2배: 4:3에 가까움) |
| `ctrl_port` | `none` | MSX 프로그램에서 제어: `OUT (port),1` = 스크린샷, `OUT (port),2` = 녹화 시작/정지 |
| `audio` | `stereo` | AUDIO IN의 소리: `stereo` / `mono` (왼쪽=팁 채널만, 모노 케이블용) / `off` |

USB(모듈 FFC + Waveshare USB 어댑터)를 연결하면 시리얼 콘솔에서 `shot`, `rec`, `stat`, `bench` 명령을 쓸 수 있다.
- `stat`: SD 상태(녹화 중 프레임 수, 놓친 프레임 `lost`, 빈 슬롯), 이벤트 수, 줄 드롭(`lines dropped`), 링 최대치,
  줄 처리 시간(`line cost`: 녹화·스크린샷 프레임의 한 줄 평균/최대 µs, 한 줄은 63µs), 소리 샘플 수, R#0-27.
  - `overload`: 처리 시간이 모자라 아래쪽 줄을 건너뛴 프레임 수와 줄 수 (아래 "동작 방식")
  - `us per frame`, `encode split`, `render split`: 프레임 하나에 드는 시간을 단계별로(레지스터 반영, 렌더, 인코딩, 프레임 마무리 / 색 매핑, 행 코딩, 슬롯 복사 / 배경, 스프라이트, 합성). 녹화를 시작할 때마다 0에서 센다
  - `time per recorded frame`: 녹화한 프레임이 줄 처리에 쓴 시간의 분포(1ms 단위)와, 온전한 프레임과 줄을 건너뛴 프레임 각각의 렌더·인코딩 평균
  - `slow lines`: 한 줄이 400µs를 넘은 횟수(프레임의 첫 줄, 마지막 줄, 나머지)와 최근 8건의 단계별 시간
  - `command engine waits`: VDP 커맨드 때문에 이벤트가 밀린 횟수와 시간, 인코딩한 프레임의 평균·최대 바이트
  - `last restart`: 워치독이 보드를 다시 시작한 적이 있으면 멈춘 곳("HARD FAULT at PC ..." 또는 단계)
  녹화 직후 `closed ...`와 `SD ... lost N`은 다음 녹화 때까지 남는다.
- `bench`: SD에 4MB를 일반 쓰기와 미리 확보(`f_expand`)로 두 번씩 쓰고 KB/s와 가장 느린 32KB 쓰기를 출력한다(녹화 중에는 못 쓴다).
- 바쁠 때는 REC 버튼 입력이 늦거나 놓칠 수 있으니, 안 꺼지면 `rec` 명령으로 끈다.

## 출력 형식

- **스크린샷**: PNG, 24비트 RGB, VDP의 실제 해상도 (256×192/212, 512×212, 인터레이스는 ×424). 색은 VDP 팔레트 값 그대로(감마 보정 없음).
- **동영상**: AVI, **Microsoft RLE8** (`mrle`) + 팔레트 변경 청크, 소리는 **16비트 PCM**(46.875kHz 근처, 실측 레이트로 기록).
  - 녹화를 시작할 때 AUDIO IN에 ADC 신호가 없으면(PCM1808 미장착 등) 소리 트랙 없이 녹화한다.
  - 소리는 MSX가 실제로 내는 것 전부다(PSG, SCC, FM, PCM). 자세한 내용은 [docs/hardware.md](docs/hardware.md#오디오-입력).
  - 화면 크기 256×212 또는 512×212 (192줄 모드는 위아래 테두리색으로 채워 가운데). 프레임 속도는 VDP와 같다(NTSC 59.92, PAL 50.16).
  - 폭은 `width=auto`에서 **화면 모드를 따라간다**. AVI는 파일마다 크기가 고정이라, 모드가 0.3초 넘게 다른 폭으로 바뀌면
    파일을 닫고 새 폭으로 다음 `VIDnnnn.AVI`를 이어서 연다(전환 공백은 약 70ms). 메뉴(TEXT 2, 512)에서 REC를 누르고 SCREEN 2 영상을
    틀면 512폭 파일 뒤에 256폭 파일이 이어진다. 폭을 정해 두면(`width=256`/`512`) 나뉘지 않는다.
  - 키 프레임 사이에 나오는 색이 256색 이하면 **원본과 색까지 똑같다** (YJK/YAE 화면을 빼면 항상). 넘치면 6×7×6 색 큐브로 바꾼다.
  - 바뀐 부분만 저장하므로 보통 게임 화면은 1–20KB/프레임이다.
  - 소리와 영상은 같은 길이로 기록된다. 둘의 길이가 크게 다르면 ffmpeg/VLC가 non-interleaved AVI로 보고
    팔레트 변경을 놓쳐서 첫 장면 뒤로 색이 틀어진다(실제로 겪음). 펌웨어는 줄마다 ADC 링을 비워 소리를 끝까지 담는다.
  - 재생: **ffmpeg**로 색까지 맞게 재생·변환되는 것을 실기 파일로 확인했다(우리 디코더와 110/110 프레임 일치).
    윈도우 기본 플레이어에서는 재생되지 않았다(RLE8 + 팔레트 변경 청크). VLC는 옛 파일(소리가 짧은 것)에서 색이 틀어졌고,
    새 파일은 확인하지 못했다. 바로 보기, 또는 MP4로 바꾸기 (256폭 영상을 도트 그대로 4배 확대):
    ```sh
    ffplay -vf "scale=1024:848:flags=neighbor,setsar=1" VID0001.AVI
    ffmpeg -i VID0001.AVI -vf "scale=1024:848:flags=neighbor,setsar=1" -c:v libx264 -crf 12 -pix_fmt yuv420p out.mp4
    ```
    512폭 영상은 `scale=1024:848`이 가로 2배·세로 4배가 되어 같은 화면비가 나온다.
  - ffmpeg가 없으면 `python3 tools/avi_decode.py VID0001.AVI frames/`로 PNG 프레임을 뽑을 수 있다.

### 윈도우 변환기

AVI를 MP4로 바꾸는 윈도우 프로그램이 [tools/windows/](tools/windows/README.md)에 있다(설치 없음, PowerShell GUI + ffmpeg).
`MSXCapConvert.bat`을 더블클릭하고 AVI를 끌어다 놓으면 된다.

![윈도우 AVI → MP4 변환기](docs/images/video_conversion_tool.png)

## 구조

```
core/        이식 가능한 C (Pico SDK 의존성 없음, PC 테스트와 펌웨어가 공유)
  v9968*.c     V9968 코어 (msx_v9990에서 가져옴, 15비트 색 렌더러 추가, VRAM 크기·geo3d를 실행 중에 지정)
  geo3d.c      geo3d v2.0 (msx_v9990에서 가져옴)
  v9990*.c     V9990 코어 (msx_v9990 2026-11-21 버전: 명령 전부, YJK/YUV, 커서. 렌더 버퍼만 펌웨어 풀에 둠)
  snoop.c      I/O 엿듣기 → VDP 상태 (본체 VDP / V9968 / V9990), 주사 타이밍(CLOCK, /INT 동기), 줄별 레지스터 스냅샷
  capture.c    스냅샷 → 렌더 → 스크린샷 버퍼 / 동영상 인코더
  videnc.c     RLE8 프레임 인코더 + 적응형 팔레트
  avi.c png.c  파일 형식
firmware/    RP2350 펌웨어 (pico-sdk 2.1, FatFs R0.15a)
  src/bus.pio    I/O 사이클 스누퍼 (/IORQ마다 A0-A7, D0-D7, /RD, /WR 샘플)
  src/bus.c      core1: DMA 링버퍼 → snoop, CLOCK 계수(PWM), /INT 동기, 줄 대기열
  src/audio.pio  PCM1808 I2S 수신, audio.c: DMA 링 → PSRAM FIFO (줄 인터럽트에서)
  src/main.c     core0: 줄 인터럽트에서 렌더/인코드, 메인 루프에서 버튼·LED·SD
  src/storage.c  SD 마운트, PNG/AVI 쓰기, PSRAM 프레임 슬롯
  src/sd_spi.c   SD SPI 드라이버 (DMA)
host/        PC 도구: replay (트레이스 → PNG/AVI), test_capture (단위 테스트)
tools/       avi_decode.py, test/ (openMSX 종단 간 테스트)
hardware/    카트리지 PCB 생성 스크립트, 거버/BOM/CPL
docs/        하드웨어 문서
```

## 동작 방식

```
MSX I/O ─► PIO ─► DMA ─► 32KB 링 ─► core1: snoop_io() ─► VDP 상태 (VRAM 128KB, 레지스터, 커맨드 엔진)
CLOCK  ─► PWM 계수 ─► core1: 228클럭마다 한 줄 ─► 줄 스냅샷 (레지스터 + 팔레트) ─► 대기열
/INT   ─► core1: 수직 귀선 위상 맞춤                                        │ SIO FIFO 인터럽트
                                                                            ▼
core0 인터럽트: 스냅샷 + 현재 VRAM으로 한 줄 렌더 ─► 스크린샷 버퍼 (PSRAM)
                                                └► RLE8 인코더 ─► 프레임 슬롯 (PSRAM)
core0 메인 루프: 슬롯 ─► AVI 파일, 스크린샷 ─► PNG 파일 (FatFs, SPI DMA)
AUDIO IN ─► PCM1808 ─► PIO(I2S) ─► DMA ─► 8KB 링 ─► core0 인터럽트(줄마다 비움) ─► PSRAM FIFO ─► AVI (프레임마다)
```

- core1이 줄 경계마다 레지스터를 찍어 두므로, 줄 인터럽트로 레지스터를 바꾸는 화면 분할이 정확히 그 줄에서 바뀐다.
- 커맨드 엔진은 실제보다 2배 빠르게 돌린다. 소프트웨어가 다음 커맨드 레지스터를 쓰는데 아직 끝나지 않았으면,
  이벤트 처리를 잠시 멈추고(링버퍼에 쌓아 둠) 남은 일을 먼저 끝낸다.
- core1과 렌더 인터럽트는 SRAM에서 돈다(`copy_to_ram`). 플래시가 PSRAM과 QMI를 나눠 쓰기 때문이다.
  메인 루프만 쓰는 코드(FatFs, 파일 쓰기, 설정, PNG/AVI, printf)는 플래시에 둔다(`firmware/memmap_capture.ld`).
  DMA 링버퍼 두 개는 정렬 때문에 생기는 빈 공간을 없애려고 RAM 끝에 고정했다.
- clk_sys **384MHz (1.30V)**, msx_v9990과 같은 Core2350B. `pll_sys`를 직접 384MHz로 올리고(1536MHz / 4) USB용 `pll_usb`는 48MHz 그대로다.
  녹화 중에는 줄 인터럽트가 한 줄(63µs)마다 렌더와 인코딩을 하는데, 240MHz에서는 따라가지 못해 프레임을 절반 놓쳤다.
  지금은 한 줄에 평균 약 49µs(최대 약 180µs)로, `stat`의 `line cost`에서 볼 수 있다.
  클럭에 묶인 것: ADC의 SCKI는 clk_sys/32(12MHz), 버스 PIO의 분주는 클럭비(384/240)라서 /IORQ 뒤 샘플 지연 137ns가 그대로다.
- 녹화 줄 처리를 가볍게 하려고: 같은 색이 이어지면 팔레트를 한 번만 찾고, 렌더러는 화면 아래를 테두리색으로 한 번 더 칠하지 않으며,
  스크린 5/6은 바이트 하나로 두 도트를 읽고, 스프라이트는 걸친 도트만 훑는다(화면은 도트 단위로 그대로).
- AVI는 열 때 처음 64MB(안 되면 16MB)를 연속으로 미리 확보하고(`f_expand`) 닫을 때 실제 길이로 자른다. 새 파일의 첫 쓰기와
  클러스터 할당 때문에 카드가 멈추는 것을 피한다. 1GB 전체를 확보하면 이 카드에서 8.6초 걸려 REC가 먹통처럼 보였다.
  처음 REC만 5.5초 걸렸고 둘째부터는 60ms였다. FatFs가 FAT을 앞에서부터 훑어 빈 공간을 찾는 비용으로 보고(확인하지는 못했다),
  마운트 직후 한 번 1MB를 확보해 보고 지워서 그 비용을 미리 치른다. 처음 REC는 0.7초로 줄었다.
- **과부하**: 줄 인터럽트는 줄이 큐에 있는 동안 계속 돈다. 한 프레임에 쓴 시간이 프레임 길이를 넘거나 **줄 큐에 128줄 넘게 밀려 있으면**
  그 프레임의 남은 줄은 그리지도 인코딩하지도 않고 넘어가서(`overload`) 메인 루프(SD, USB, 버튼)가 굶지 않게 한다. 인코더는 받지 못한 줄을
  안 바뀐 줄로 보므로 그 프레임의 아래쪽은 앞 프레임 그대로다. 같은 화면이 여러 프레임 이어지는 영상이면 다음 프레임이 채울 것으로 본다.
  예전에는 프레임 길이의 83%에서 잘랐다. 24fps 영상은 2.5프레임마다 화면 전체가 바뀌어 그 프레임이 줄당 81µs(렌더 37 + 인코딩 44)로
  63µs를 넘지만 사이 프레임은 거의 공짜라 평균은 예산 안이었다. 줄 큐(256줄)가 그 초과분을 받아 두면 다음 프레임에서 따라잡는다.
  **빈 슬롯이 12개보다 적으면(SD 쓰기가 밀리면) 예산은 프레임 길이의 75%다.** 줄 인터럽트가 프레임 시간을 거의 다 쓰면 메인 루프가 슬롯을
  비울 틈이 없다. SCREEN 7 세로 스크롤(줄당 92µs)에서는 슬롯이 1~3개만 남고 프레임의 17%를 놓쳤고(`lost`), 이 규칙을 넣은 뒤에는 0이다.
  대신 그 그림은 모든 프레임에서 아래쪽 평균 51줄(24%)을 못 그린다.
- 스프라이트 플레인 훑기는 Y 바이트만 먼저 읽고, 그 줄에 걸린 플레인만 나머지 3바이트를 읽는다. VRAM이 PSRAM이라 읽기가 느려서
  스프라이트 구간이 프레임당 1226에서 594µs로 줄었다(그림과 상태 비트는 같다: 이전 렌더러와 무작위 VRAM·레지스터 4000세트, 84만 줄 비교).
- **워치독**: 메인 루프가 8초 돌지 않거나 CPU 폴트가 나면 보드가 스스로 다시 시작하고, 어디서 멈췄는지(`last restart`)를 남긴다.
  녹화가 먹통이 된 원인(인코더의 한 줄 버퍼 초과)도 이 폴트 PC로 찾았다.
- 인코더의 한 줄 버퍼(`VIDENC_ROW_MAX`)는 최악의 줄(바뀐 3도트 + 안 바뀐 4도트의 반복: 7도트에 10바이트)로 정한다.
  PSRAM 프레임 슬롯이 그만큼 커져 42개가 들어간다.

## 빌드

툴체인 경로(이 머신 기준):

```sh
export PICO_SDK_PATH=~/tools/pico/pico-sdk
export PICO_TOOLCHAIN_PATH=~/tools/pico/toolchain
export PATH=~/tools/pico/cmake/bin:$PATH
```

### 펌웨어

```sh
cmake -S firmware -B build-fw -G Ninja && ninja -C build-fw
# Waveshare USB 어댑터의 BOOTSEL을 누른 채 연결 → build-fw/msx_vdp_capture.uf2 복사
```

### PC 테스트

```sh
cmake -S host -B build-host -G Ninja && ninja -C build-host
./build-host/test_capture                   # 인코더 왕복, 팔레트/큐브 전환, 프레임 동기 단위 테스트
tools/test/run_selftest.sh                  # openMSX 종단 간 테스트 (아래)
tools/test/run_v9990_test.sh                # 외장 V9990: Chase H.Q. (+ Another World)
tools/test/run_v9968_test.sh                # 외장 V9968 + geo3d: openMSX V9968 포크
tools/test/run_v9968_rom.sh <rom>            # ROM 하나(Geo3D 데모, V9968 게임)를 포크로 녹화해 재생과 비교
```

`run_selftest.sh`는 Z80 테스트 프로그램(SCREEN 5, 커맨드 엔진, 스프라이트, 팔레트 순환, 줄 인터럽트로 스크롤 분할)을
openMSX(C-BIOS MSX2+)에서 실행하면서 VDP 포트 접근을 **실제 CPU 타이밍과 함께** 기록하고,
그 기록을 펌웨어와 같은 코드(snoop → capture → videnc/avi/png)로 재생해 openMSX 화면과 도트 단위로 비교한다.
openMSX 16 설치는 msx_v9990의 `tools/compare/openmsx_env.sh` 머리말 참고.

## 검증 결과 (2026-10-25, 외장 VDP 2026-11-05, 본체 VDP 실기 2026-12-05)

| 항목 | 결과 |
|---|---|
| openMSX 종단 간 (줄 인터럽트 분할, 스프라이트, HMMV/LMMV XOR, 팔레트 순환) | 스크린샷 9/9 **도트 단위 일치** |
| 같은 실행의 AVI (390프레임) | 재생 화면 13/13 프레임 일치, ffmpeg 7.0 디코딩 결과와 우리 디코더 결과 일치 |
| openMSX C-BIOS MSX1 부팅 화면 (TMS9929 PAL, 팔레트 미설정 → TMS 색, `/INT` 주기로 50Hz 판정) | 스크린샷 5/5 도트 단위 일치 |
| 인코더 단위 테스트 | 16색/256색 정확, 변경 없는 프레임 2바이트, 오버플로 → 큐브 → 복귀 |
| 소리가 든 AVI (`test_capture`) | ffmpeg 7.0: 영상 59.92fps + PCM 46870Hz 스테레오로 인식, 두 스트림 길이 일치(2.003초), 440/880Hz 그대로 |
| I2S 수신 비트 정렬 (PIO 프로그램과 같은 순서의 모델) | PCM1808 규격 파형 49프레임 24→16비트 변환 일치 |
| 외장 V9990: Chase H.Q. / Another World (실제 게임) | 스크린샷 78/78, 113/113 일치, AVI 89/89 ([docs/external_vdp.md](docs/external_vdp.md#검증)) |
| 외장 V9968 + geo3d (장면 12개) | openMSX 포크와 8/12, 나머지 4개는 msx_v9990 코어(RTL과 일치)와 일치 |
| 펌웨어 | 경고 없이 빌드. **SRAM 여유 약 0.2KB**(V9968 명령 엔진 코드가 30KB 늘어 `-Os`, SD 쓰기 버퍼 16KB, G7 인터리브 빠른 경로 제거로 맞춤). RAM을 더 쓰면 링크가 실패한다 |
| PCB | ERC 0, DRC 0 (회로도 일치 검사 포함), 미연결 0, 자동 배선 100% |
| 실기: 본체 VDP, MSX 게임(256도트), Samsung 32GB | 스크린샷 저장(줄 드롭 0). 60fps 36.6초 녹화: 프레임 손실 0, 줄 드롭 0, 소리·영상 모두 36.58초, ffmpeg 디코딩과 우리 디코더 110/110 프레임 일치, 팔레트 변경 28개 반영 |
| 실기: SD/MMC 영상 재생(SCREEN 2, 거의 매 프레임 전체가 바뀜), 2분, 메뉴에서 REC | 512폭으로 시작한 파일은 줄당 75µs로 63µs를 넘어 프레임 19% 손실. 별개로 인코더의 한 줄 버퍼 초과로 보드가 죽은 적이 있다(고침). 화면 모드를 따라 256폭으로 바뀐 뒤: 7115프레임 **손실 0**, 아래쪽 줄 건너뜀 15%(평균 21줄), 줄당 57µs, ffmpeg와 우리 디코더 48/48 프레임 일치, 세 파일 모두 에러 없이 닫힘 |
| 실기: 같은 영상, 건너뜀 규칙을 큐 기준(128줄)으로 바꾼 뒤, 2분 32초 | 건너뛴 프레임 894/5514(16%) → 194/5352(3.6%), 건너뛴 줄 20060 → 516(프레임당 평균 2.7줄), 손실 0, 줄 드롭 0. 9083프레임, ffmpeg 디코딩 에러 없음, 600프레임마다 13장이 우리 디코더와 일치 |
| 실기: 실제 512도트 화면, SCREEN 7 세로 스크롤(BASIC에서 R#23을 계속 바꿈), 규칙 변경 전과 후 | 줄당 92µs. 빈 슬롯 규칙 전: 2831프레임 중 502 놓침(17%), 슬롯 1~3/40, 프레임당 데이터는 평균 315바이트라 SD 속도가 아니라 메인 루프가 굶은 것. 빈 슬롯이 12개 미만이면 예산 75%: 2785프레임 **손실 0**, 슬롯 16/40, 줄 드롭 0. 대신 모든 프레임이 평균 159줄까지만 그려진다(51줄 건너뜀) |
| 실기: 외장 V9990, Chase H.Q. 60fps 녹화(256폭), 새 V9990 코어와 동기 수정 뒤 | 프레임 손실 0, 잘림 0, `resyncs` 6. 화면이 세로로 말리던 것과 아래 줄에 HUD가 비치던 것이 없어짐(2336프레임 중 0). 원인은 프레임 길이(R#7 PAL이 아니라 261.6줄)와 `/INT` 엣지 시각 오차였다: [docs/external_vdp.md](docs/external_vdp.md#검증) |
| 실기: 외장 V9968, NIGHT RAVEN V9968+GEO3D 녹화(AVI 2504프레임) | 화면 정상. msx_v9990의 최적화 코어로 `command engine waits` 21645회 75.9초 → 684회 0.24초(최장 0.96ms), 링 최대 8191 → 79, 프레임 손실·줄 드롭·잘림 0. 원인은 geo3d가 명령 사이에 쉴 때 CPU의 명령 레지스터 쓰기가 통과해 나중에 덮어써진 것: [docs/external_vdp.md](docs/external_vdp.md#검증) |
| 실기: DIP 스위치 3(본체 VDP, MSX2 내장 V9968), Bubble Bobble 녹화, INTA 프레임 동기 | 줄 드롭 0, 프레임 잘림 0, 스테이지 전환의 가로줄 없어짐 (프레임 전체 건너뛰기). 외장 V9968/V9990를 DIP 스위치 1/2로 고르는 것은 **미검증** (LED 표시만 확인) |

## 다음 단계

실기에서 확인한 것: `stat`의 이벤트·동기·CLOCK 감지·링 최대치, 스크린샷, 60fps 녹화, 소리(ADC 동작, 측정 46.88kHz, 영상과 같은 길이).

1. 실제 512도트 화면의 60fps 녹화: SCREEN 7 세로 스크롤(R#23을 계속 바꿈)은 줄당 92µs(렌더 61 + 인코딩 31)로 63µs를 넘는다. 손실은 0이지만 모든 프레임에서 아래쪽 51줄(24%)이 앞 프레임 그대로다. 줄당 비용을 약 30% 줄여야 다 그린다. TEXT 2(글자 스크롤)와, 정지하거나 가끔 바뀌는 512도트 화면(편집기, 메뉴)은 아직 재지 않았다
2. MSX2 BIOS 부팅 화면 스크린샷 → 실제 화면과 비교
3. 외장 V9968의 다른 데모·게임 실기 확인(G7 인터리브 화면은 일반 코드로 돌아 느릴 수 있음), DIP 스위치로 칩 고르기, 512폭 V9990 녹화(줄당 약 85µs, 프레임 23% 손실)
4. 브랜드 없는 4GB 카드로 파일 미리 확보 이후 다시 측정, 다른 카드와 비교
   (Samsung 32GB는 시작이 0.7초, 둘째 시작부터는 60ms)
5. VLC에서 새 AVI 확인, 소리 싱크를 귀로 확인
6. 프레임의 3.6%는 아직 아래쪽 줄이 잘린다(무거운 프레임이 연달아 오면 큐가 찬다). 줄여 보려면 배경 그리기(프레임당 약 6ms)와 인코딩(무거운 프레임에서 약 7.5ms)이다. 배경 그리기가 PSRAM 읽기 때문에 느린지는 아직 재 보지 않았다
7. 게임 중에 CLOCK 핀이 `timer (no CLOCK)`로 떨어지는 일이 있다(Chase H.Q. 일부 녹화). 원인은 모른다. 줄 간격은 그동안 마이크로초 타이머로 센다
8. V9968 행 읽기(`53f874a`)가 SCREEN 7 스크롤에 주는 효과, 그 뒤 G5/G6 전용 빠른 경로

## 라이선스

저장소는 MIT([LICENSE](LICENSE)), `hardware/`는 CERN-OHL-P v2([hardware/LICENSE](hardware/LICENSE))다.
단 V9968 코어(`core/v9968*.c/.h`)는 HRA! V9968 RTL의 조건을 따르며 **비상업 조항**이 있다: 카트리지를 판매하거나 상업 제품·활동에 쓰려면
저작권자의 서면 허락이 필요하다. geo3d는 MIT(Alex Moncks), FatFs는 자체 라이선스다. 자세한 내용은 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## 참고

- msx_v9990 (같이 진행 중인 프로젝트): VDP 코어, Core2350B 풋프린트, PCB 생성 파이프라인
- Yamaha V9938/V9958 Technical Data Book, openMSX (비교 기준)
- FatFs R0.15a (ChaN, BSD 형식 라이선스: `firmware/lib/fatfs/LICENSE.txt`)

---

<a id="english"></a>

# MSX VDP Capture Cartridge (RP2350B)

[한국어](#msx-vdp-캡쳐-카트리지-rp2350b) · **English**

![MSX VDP Capture cartridge (rev 0.5)](docs/images/msx_vdp_capture.jpg)

*Photo is rev 0.5. On rev 0.6 the switches (SW1–SW3) are mounted on the back and the VDP LEDs form a vertical column ([hardware/](hardware/README.md)).*

A cartridge for MSX1 / MSX2 / MSX2+ / turbo R that **saves what is running on screen as PNG screenshots or AVI video (with sound) on a microSD card**. It needs no video cable and no capture card.
Two buttons (SHOT, REC) and the status LEDs are on the top edge (the buttons are on the back side on rev 0.6), the VDP-select DIP switch is on the left edge, and the audio input jack is on the right edge.

The MSX slot carries no video signal. So the cartridge **snoops** the I/O the CPU sends to the VDP ports (98h–9Bh), re-creates the MSX's VDP
(V9958-compatible, including V9938/TMS9918) inside the RP2350, and draws each line with the registers that were in effect when that line was displayed.
It never drives the bus, and raster splits and palette tricks come out right because every line is drawn with the registers active at that moment.
Sound comes from the 3.5 mm AUDIO IN jack through a PCM1808 ADC, so everything the MSX plays (PSG, SCC, FM, PCM) is captured. Details: [docs/hardware.md](docs/hardware.md) (Korean).

**External VDPs** are captured the same way: **V9968 + geo3d** (HRA! V9968 cartridge, ports 88h–8Fh) and **V9990** (GFX9000 / PowerGraph, 60h–6Fh).
A **3-position DIP switch**, or a line in `CAPTURE.INI`, picks one chip. See [docs/external_vdp.md](docs/external_vdp.md) (Korean).

- Board: **Waveshare Core2350B B1/B2** (RP2350B, PSRAM version required). Reference design: msx_v9990 `fab_core2350b`
- Cartridge PCB (KiCad 8, with JLCPCB-ready Gerbers): [hardware/](hardware/README.md)
- VDP cores come from the msx_v9990 project (V9968 core, a V9958 superset verified against openMSX and RTL; V9990 core).

## Demo videos

Recorded on real hardware with this cartridge (AVI converted to MP4). Click a thumbnail to open YouTube.

| | |
|---|---|
| [![YS II opening (internal VDP)](https://img.youtube.com/vi/6sjP2bkIOPU/hqdefault.jpg)](https://youtu.be/6sjP2bkIOPU)<br>YS II opening (internal VDP) | [![Ghost'n Goblins (V9990)](https://img.youtube.com/vi/6Yu6_PPEtHw/hqdefault.jpg)](https://youtu.be/6Yu6_PPEtHw)<br>Ghost'n Goblins (V9990) |
| [![Bubble Bobble (internal VDP)](https://img.youtube.com/vi/qD-gF-cv8OA/hqdefault.jpg)](https://youtu.be/qD-gF-cv8OA)<br>Bubble Bobble (internal VDP) | [![Night Raven (V9968 + geo3D)](https://img.youtube.com/vi/ChTLJFS5o1I/hqdefault.jpg)](https://youtu.be/ChTLJFS5o1I)<br>Night Raven (V9968 + geo3D) |

## Usage

1. With the MSX off, insert the cartridge and a microSD card (FAT32 or exFAT).
   To record sound, connect the MSX audio output to the cartridge's **AUDIO IN** (3.5 mm) with a cable.
   Choose the VDP with the **DIP switch (VDP SEL)**: 1 = V9968 (external, 88h), 2 = V9990, 3 = MSX (built-in V9968 at 98h).
   If all switches are OFF, `chip=` in `CAPTURE.INI` decides (same numbers; anything else or no line means 3).
   The blue LEDs show which chip is followed (rev 0.6, top to bottom: 9968 / 9990 / MSX).
2. Power on. The green STAT LED lights when ready.
3. **SHOT**: saves the next frame as `MSXCAP/SHOTnnnn.PNG` (STAT blinks once when saved).
4. **REC**: starts/stops recording to `MSXCAP/VIDnnnn.AVI` (REC LED lights immediately; the file rolls over every 1 GB and when the dot width of the screen changes).

**SD card**: recording with sound writes about 300 KB/s (about 1 GB per hour). A **genuine Class 10 or better 32 GB** card (FAT32) is recommended.
The board runs the SD bus at 24 MHz SPI, so UHS grades (U3, V30, A2) give no advantage; what matters is not stalling while writing.
On error the STAT LED blinks fast; remove and reinsert the card to clear it. A recording cut off by power loss leaves an unclosed `VIDnnnn.AVI` that cannot be played (delete it).

Settings live in `MSXCAP/CAPTURE.INI` on the card (created with defaults at first boot):

| Key | Default | Meaning |
|---|---|---|
| `chip` | `3` | Chip to capture when all DIP switches are OFF: `1` = external V9968 (88h), `2` = V9990, `3` = built-in V9968 (98h). Any switch ON overrides it |
| `vdp` | `auto` | `auto` (V9938/V9958, fine for most MSX1 software too) / `tms9918` (3-bit register numbers) |
| `palette` | `auto` | `auto`: TMS9918 colors until software writes the palette (MSX1), then the palette / `msx2` / `tms` |
| `width` | `auto` | Video width: `auto` follows the screen mode (512 for 512-dot modes, else 256; if the mode stays at another width for over 0.3 s the file is closed and continued in a new one; V9990 uses its screen width, halved above 512), `256`, `512` (fixed) |
| `fps` | `full` | `full` = every frame (59.92/50.16 fps), `half` = every other frame |
| `keyframe` | `120` | Key frame interval (seek unit in players) |
| `shot` | `native` | `native` (256/512 × 192/212, V9990 as is) / `double` (horizontally ×2 up to 256 dots, vertically ×2 up to 240 lines: close to 4:3) |
| `ctrl_port` | `none` | Control from an MSX program: `OUT (port),1` = screenshot, `OUT (port),2` = start/stop recording |
| `audio` | `stereo` | AUDIO IN sound: `stereo` / `mono` (left = tip only, for mono cables) / `off` |

With USB (module FFC + Waveshare USB adapter) the serial console accepts `shot`, `rec`, `stat` and `bench`.
`stat` shows SD state, lost frames, event/line drop counts, per-line cost, audio samples and VDP registers; `bench` measures SD write speed.

## Output formats

- **Screenshots**: PNG, 24-bit RGB, at the VDP's real resolution (256×192/212, 512×212, ×424 when interlaced). Colors are the raw VDP palette values (no gamma).
- **Video**: AVI, **Microsoft RLE8** (`msrle`) with palette-change chunks, **16-bit PCM** sound (about 46.875 kHz, written at the measured rate).
  - Without an ADC signal on AUDIO IN at start (e.g. no PCM1808 fitted) it records without a sound track.
  - The sound is everything the MSX plays (PSG, SCC, FM, PCM).
  - Frame size 256×212 or 512×212 (192-line modes are centered with border color). Frame rate equals the VDP's (NTSC 59.92, PAL 50.16).
  - Colors are **exactly the original** while 256 or fewer colors appear between key frames (always, except YJK/YAE screens); beyond that a 6×7×6 color cube is used.
  - Only changed parts are stored; typical game frames are 1–20 KB.
  - Playback works in **ffmpeg** (verified bit-exact against our decoder). The Windows default player cannot play it. Quick view, or convert to MP4 with 4× dot-exact scaling:
    ```sh
    ffplay -vf "scale=1024:848:flags=neighbor,setsar=1" VID0001.AVI
    ffmpeg -i VID0001.AVI -vf "scale=1024:848:flags=neighbor,setsar=1" -c:v libx264 -crf 12 -pix_fmt yuv420p out.mp4
    ```
  - Without ffmpeg, `python3 tools/avi_decode.py VID0001.AVI frames/` extracts PNG frames.

### Windows converter

[tools/windows/](tools/windows/README.md) holds a Windows program that converts AVI to MP4 (no install; PowerShell GUI around ffmpeg).
Double-click `MSXCapConvert.bat` and drop AVI files into the window (the UI is in Korean).

![Windows AVI to MP4 converter](docs/images/video_conversion_tool.png)

## Layout

```
core/        portable C (no Pico SDK dependency; shared by PC tests and firmware): V9968, geo3d, V9990 cores,
             snoop.c (I/O snooping → VDP state), capture.c (render), videnc.c (RLE8 encoder), avi.c, png.c
firmware/    RP2350 firmware (pico-sdk 2.1, FatFs R0.15a): bus.pio/bus.c (I/O snooper on core1), audio.pio (PCM1808 I2S),
             main.c (core0: per-line render/encode in an interrupt, buttons, LEDs, SD), storage.c, sd_spi.c
host/        PC tools: replay (trace → PNG/AVI), test_capture (unit tests)
tools/       avi_decode.py, windows/ (AVI → MP4), test/ (openMSX end-to-end tests)
hardware/    cartridge PCB generator scripts, Gerbers/BOM/CPL
docs/        hardware docs (Korean)
```

How it works, in short: core1 snoops every I/O cycle through a PIO + DMA ring, updates the VDP model and takes a register snapshot per scanline
(timed by the CLOCK pin and synchronized to vertical blanking from the interrupt acknowledge). A core0 interrupt renders each line from its snapshot and
the current VRAM into the screenshot buffer and the RLE8 encoder; the main loop writes frame slots to the SD card. When a frame takes too long,
the rest of that frame is skipped (and a heavy frame is dropped whole) so the SD/USB/button loop never starves.
clk_sys runs at 384 MHz (1.30 V). A watchdog restarts the board if the main loop stalls or a CPU fault occurs and records where.

## Build

```sh
export PICO_SDK_PATH=~/tools/pico/pico-sdk
export PICO_TOOLCHAIN_PATH=~/tools/pico/toolchain
export PATH=~/tools/pico/cmake/bin:$PATH

# firmware: hold BOOTSEL on the Waveshare USB adapter while connecting, then copy build-fw/msx_vdp_capture.uf2
cmake -S firmware -B build-fw -G Ninja && ninja -C build-fw

# PC tests
cmake -S host -B build-host -G Ninja && ninja -C build-host
./build-host/test_capture
tools/test/run_selftest.sh        # openMSX end-to-end test (compares screenshots dot by dot)
```

PCB: see [hardware/README.md](hardware/README.md) (generate with `hardware/build.sh`; order with `hardware/fab/msx_vdp_capture_gerbers_jlcpcb.zip`,
2 layers, 1.6 mm, gold fingers with 45° chamfer, ENIG recommended).

## Status

Verified on real hardware: built-in VDP (DIP 3) on an MSX2, screenshots, 60 fps recording without lost frames, sound (46.88 kHz, same length as video),
external V9990 (Chase H.Q.) and external V9968 + geo3d (Night Raven). Dot-exact against openMSX in end-to-end tests.
In my tests, 60 fps game recordings ran without lost frames.
Still open:
- Heavy 512-dot screens, such as SCREEN 7 vertical scrolling, are too slow at full speed (92 µs per line against the 63 µs budget): no frames are lost, but the bottom ~24% of each frame is skipped.
- Choosing the external chips with DIP switches 1/2 is not verified on real hardware (only the LED indication was checked).
- The AVI files don't play in the Windows default player; ffmpeg plays them, and the Windows converter above makes MP4.

The full test table and to-do list are in the Korean section above.

## License

The repository is MIT ([LICENSE](LICENSE)); `hardware/` is CERN-OHL-P v2 ([hardware/LICENSE](hardware/LICENSE)).
The exception is the V9968 core (`core/v9968*.c/.h`), which follows HRA!'s V9968 RTL and carries its **non-commercial clause**: selling the cartridge
or using it in a commercial product or activity needs the copyright holder's written permission. geo3d is MIT (Alex Moncks); FatFs has its own licence.
See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## References

- msx_v9990 (sibling project): VDP cores, Core2350B footprint, PCB generation pipeline
- Yamaha V9938/V9958 Technical Data Book, openMSX (comparison reference)
- FatFs R0.15a (ChaN, BSD-style license: `firmware/lib/fatfs/LICENSE.txt`)
