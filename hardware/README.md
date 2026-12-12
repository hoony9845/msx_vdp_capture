# MSX VDP 캡쳐 카트리지 PCB (KiCad 8)

Waveshare Core2350B(B1/B2)를 얹는 MSX 카트리지 기판. 회로 설명은 [../docs/hardware.md](../docs/hardware.md).
생성 파이프라인, 외곽선(Overrich 케이스용), 엣지 커넥터, Core2350B 풋프린트는 msx_v9990 `fab_core2350b`(rev 0.3)와 같다.

- 2층, 1.6mm, 101.09 × 65.77 mm, micro SD 돌출부 포함 67.77 mm (엣지 탭 64.79 × 11.89 mm)
- 왼쪽 옆면 위쪽: SW3 VDP 선택 DIP 스위치(3극 피아노형, **뒷면**, 90° 돌려서 레버가 옆으로, 위에서부터 1·2·3). 범례(`1: 9968 / 2: 9990 / 3: MSX`)도 뒷면 실크
- 위쪽 가장자리: 가운데 LED 3개(STAT/REC/SD, 앞면) → SW1 SHOT → SW2 REC (90° 택트, **뒷면**, 버튼이 위로). VDP 표시 LED 3개(파랑)는 왼쪽 위에 세로로, 위에서부터 9968 / 9990 / MSX (DIP 범례와 같은 순서, 각 스위치와 같은 줄)
- 오른쪽 옆면 위쪽: J3 AUDIO IN (3.5mm 스루홀 CUI SJ1-3523N, 90° 돌려서 플러그가 옆에서 꽂힘). 가장자리 앞쪽에 잭 노즈용 홈
- **micro SD는 뒷면**, 앞면 LED 바로 뒤쪽(기판 폭의 가운데쯤, x 63–79mm)에 있다. 카드 입구가 위쪽 가장자리를 향한다
- 가운데: Core2350B(핀헤더로 띄워서), LED 아래쪽에 SD 풀업과 3.3V 레귤레이터, 오디오 잭 아래에 오디오 ADC(U5 PCM1808)
- **rev 0.6**: SW1/SW2를 **뒷면**으로 옮기고 1mm 위로 올렸다(SD 돌출부 오른쪽에서 SW2 오른쪽까지 위쪽 가장자리가 1mm 더 올라감, SD 돌출부와는 1mm 단차). SW3(DIP)도 뒷면으로 옮기고 관련 실크를 뒷면으로 보냈다. VDP 표시 LED를 DIP 범례 순서(9968, 9990, MSX)로 세로 한 줄에 놓고 각 DIP 레버와 같은 줄에 맞췄다(LED 이름은 앞면 실크). 잭 J3을 3mm 오른쪽으로 옮기고 그 옆 오른쪽 가장자리를 1mm 내밀었다(캐패시터 C11/C12도 2mm 오른쪽). 잭 앞쪽 가장자리에 노즈용 홈(입구 4.4mm, 바닥 3.6mm). Core2350B 실크의 1번 핀 모서리를 잘라 내고 "1"을 넣었다. 택트 스위치 풋프린트는 뒷면 실장이라 핀 1/2 위치를 맞바꿈(핀 2 = GND가 앞에서 볼 때 오른쪽). 자동 배선 뒤 U5(PCM1808)의 +3V3 출구를 고정 트랙으로 넣는다(`adc_power_tracks`)
- **rev 0.5**: 위쪽 가장자리를 1mm 내림(rev 0.4보다; Overrich 케이스 외곽선보다는 1mm 높음). micro SD(J2)는 제자리에 두고 소켓 폭만큼의 기판 돌출부(x 62.9–79.1mm, 가장자리 위로 2mm)에 얹음. SW1/SW2, SW3(VDP 선택 DIP), J3(오디오 잭)는 1mm 내려감
- **rev 0.4**: 위쪽 가장자리를 2mm 올림(micro SD와 오디오 잭도 같이 2mm 위로). SW1/SW2를 12mm 택트에서 90° 꺾인 7mm 택트(KLT-1105VE)로 바꿔 위쪽 가장자리에 둠(멀티 슬롯에서 앞 카트리지에 가려도 누를 수 있게). VDP 선택을 SD 카드 설정(`chip=`) 대신 SW3 DIP 스위치(KSP 03H, 왼쪽 옆면)로: GPIO 43/31/30. 오디오 잭 J3을 90° 돌려 오른쪽 옆면으로
- **rev 0.3**: VDP 표시 LED 3개 추가 (D5–D7 파랑, R12–R14 220Ω, 왼쪽 위). GPIO 45/46/44 사용 (모듈의 왼쪽 위 모서리)
- **rev 0.2**: 오디오 입력 추가 (J3, U5 PCM1808, C11–C13, C15–C17, R10, R11). GPIO 24/26/27/28 사용
  - PCM1808(0.65mm 피치) 주변의 짧은 전원 배선은 자동 배선 전에 고정 트랙으로 넣는다(`gen_pcb.py`의 `adc_power_tracks`)
- 핑거 위: 버스 버퍼 U2(D0–D7), U1(A0–A7), U3(제어, CLOCK)
- 홀수 핀은 뒷면(B.Cu), 짝수 핀은 앞면(F.Cu), 앞면에서 볼 때 1·2번 핀이 오른쪽 끝

## 파일

```
hardware/
  build.sh                 전체 재생성: 회로도 → PCB → 자동 배선 → GND 면 → ERC/DRC → 제조 파일
  gen/design.py            ★ 넷리스트의 원본. 회로를 바꿀 때는 여기만 수정
  gen/gen_schematic.py     회로도(.kicad_sch)와 프로젝트 심볼 라이브러리
  gen/gen_pcb.py           배치, 외곽선, 실크, 금지 영역
  gen/route.py             Freerouting 자동 배선
  gen/finish_pcb.py        GND 팬아웃, 앞뒷면 GND 면, 스티칭 비아
  gen/export_fab.py        거버, 드릴, BOM, CPL, 회로도 PDF
  gen/export_hole_check.py 구멍 위치 확인용 1:1 인쇄 PDF (부품 배치도 PDF 앞/뒤는 build.sh가 kicad-cli로 만든다)
  msx_vdp_capture/         KiCad 프로젝트
  fab/                     ★ JLCPCB 주문용 출력물
  reports/                 ERC / DRC 보고서
```

```sh
cd hardware && ./build.sh      # 수 분 (자동 배선 포함)
```

필요한 것: KiCad 8 (`kicad-cli`, pcbnew 파이썬 모듈), `~/tools/freerouting/freerouting-2.4.1.jar`, Java (`~/tools/jre25`).

## JLCPCB 주문

업로드: `fab/msx_vdp_capture_gerbers_jlcpcb.zip`

| 항목 | 값 |
|---|---|
| Layers | 2 |
| PCB Thickness | **1.6 mm** |
| Surface Finish | ENIG 권장 |
| **Gold Fingers** | **Yes**, **45° finger chamfer** |
| Min via hole / track | 0.3 mm / 0.15 mm |

SMT 조립: `fab/*_bom_jlcpcb.csv`, `fab/*_cpl_jlcpcb.csv`. LCSC 번호 칸은 비워 두었다(MPN으로 검색해 채울 것).
M1(Core2350B), SW1/SW2(90° 택트, 스루홀, **뒷면**), SW3(DIP 스위치, 스루홀, **뒷면**), J3(오디오 잭, 스루홀)은 손으로 장착한다.
J2(micro SD)는 **뒷면(Bottom)** 부품이다. JLC에 맡기면 양면 조립 비용이 붙으므로, 앞면만 조립을 맡기고 J2를 손으로 납땜하는 편이 싸다.

## 조립 순서

1. 앞면 SMD: U1–U5, R1–R14, C1–C13, C15–C17, D1(캐소드 띠가 모듈 쪽), D2–D7(LED 방향 확인)
2. 뒷면 SMD: J2(micro SD, 카드 입구가 위쪽 가장자리)
3. SW1, SW2 (90° 택트, **뒷면에서** 꽂음, 버튼이 위쪽 가장자리로), SW3 (DIP 스위치, **뒷면에서** 꽂음, 레버가 왼쪽 가장자리로), J3 (3.5mm 오디오 잭, 입구가 오른쪽 가장자리로)
4. M1: 2×8 핀헤더 4개로 띄워서 장착 (모듈 뒷면에 PSRAM, 모듈 아래로 배선이 지나감)
5. 펌웨어 기록(USB 어댑터 + BOOTSEL) 후 MSX 전원을 끄고 삽입. "LABEL SIDE / PINS 2-50" 면이 라벨 방향

주문 전 확인 사항은 [../docs/hardware.md](../docs/hardware.md#주문-전에-직접-확인할-것).
