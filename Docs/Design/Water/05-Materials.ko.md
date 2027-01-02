# 5. 머티리얼과 기본 콘텐츠

[목차](README.ko.md)

UE의 물 머티리얼은 플러그인의 콘텐츠(uasset)다. 클론에는 내용을 읽을 수 있는 형식으로 들어 있지 않고, 라이선스로도 옮겨 담을 수 없다. 그래서 노드는 UE의 C++에 맞추고, 머티리얼 자체는 새로 만든다.

## 5.1 노드

`WaterMaterial` 모듈이 등록한다.

| 노드 | 입력 | 출력 |
|---|---|---|
| Water Body | — | 바디 번호, 구역 번호, 고정 깊이, 물이 있는지 |
| Water Info | 월드 위치(없으면 픽셀의 위치) | 유속, 수면 높이, 바닥 높이, 깊이 |
| Water Waves | 월드 위치, 깊이(없으면 Water Info), 파도 수의 상한 | 이동(WPO), 법선, 감쇠 |
| Water Time | — | 시각, 지난 프레임의 시각 |
| Shallow Water | 월드 위치 | 9장의 법선, 높이, 거품, 유속, 유효한지 |
| Flow Map | 텍스처, UV, 유속, 주기 | 유속을 따라 흐르는 표본. 위상 둘이나 셋을 섞음(UE `WaterAdvanced.ush`의 이류) |

- 이 노드를 쓰면 `MaterialContextFeature::Water`가 켜진다. 렌더러는 그 비트가 켜진 머티리얼에만 WE3의 자원을 건다. 비트만으로는 되지 않고, 정점을 계산하는 pass마다 공급을 켜야 한다(6.3절).
- 자원이 없는 view(머티리얼 미리보기, 썸네일)는 빈 버퍼를 읽는다. 물이 있는지가 거짓이고 깊이는 `fixedWaterDepth`, 파도는 없다. 미리보기가 검게 나오지 않게 기본 머티리얼은 이 값으로도 물처럼 보여야 한다.
- Ignis는 `Water` 문맥을 구울 수 없다고 이미 답한다(`BakeMaterialContextValues.cpp`). 물 머티리얼은 라이트맵을 받지 않으므로 그대로 둔다.
- 물 바디가 아닌 메시에 붙이면 바디 번호가 없다. 편집기가 경고 `This material reads a water body, but the mesh has none.`을 낸다.

## 5.2 바디가 머티리얼에 주는 값

바디마다 다른 값은 material instance가 아니라 바디 번호로 구조 버퍼에서 읽는다(4.7절). 바디마다 dynamic material instance를 만들지 않으므로, 같은 머티리얼의 타일이 한 번의 그리기에 묶인다.

UE는 바디마다 `UMaterialInstanceDynamic`을 만들어 `WaterBodyIndex` 등 몇 개를 넣고, 그래서 바디마다 그리기가 나뉜다. 사용자가 바디마다 파라미터를 바꾸는 길은 남긴다: 바디에 material instance를 지정하면 된다.

## 5.3 기본 머티리얼

`Water` 플러그인의 `Content/Materials`에 둔다. 수면을 그리는 것은 모두 Single Layer Water이고, `WaterUnderwater`는 후처리, `WaterInfo`는 Unlit이다.

| 이름 | 쓰는 곳 | 하는 일 |
|---|---|---|
| `WaterRiver` | 강 | Flow Map 법선, 물가 거품, 유속에 따른 거친 물 |
| `WaterLake` | 호수 | 낮은 파도, 법선 둘을 어긋나게 흘림 |
| `WaterOcean` | 바다 | Gerstner 파도, 마루의 거품, 먼 곳은 잔물결 텍스처(9.6절) |
| `WaterRiverToLake`, `WaterRiverToOcean` | 전환 칸 | 두 물의 법선과 색을 깊이로 섞음 |
| `WaterUnderwater` | 수중 화면 | 6.5절 |
| `WaterInfo` | 물 정보 텍스처 | 유속과 높이 |
| `WaterFar` | 먼 메시, HLOD | 파도 없이 법선만 |

- 흡수와 산란의 기본값은 맑은 바닷물의 측정값(적색이 가장 빨리 흡수됨)에서 정하고, 출처를 머티리얼의 주석에 적는다.
- 법선과 거품 텍스처는 저장소의 텍스처 도구로 새로 만든다. 밖에서 가져오면 라이선스가 CC0인 것만 쓰고 출처를 적는다.
- 화면 확인은 정지 화면이 아니라 움직이는 연속 프레임으로 한다.

## 5.4 기본 파도와 커브

- `Content/Waves`: `Calm`(진폭 0.5–6 cm), `Breeze`(생성기 기본값), `Storm`(진폭 20–250 cm). 수치는 WAT2의 화면 확인에서 다듬는다.
- `Content/Curves`: 강과 호수의 바닥 모양을 정하는 높이 커브(7.3절).
