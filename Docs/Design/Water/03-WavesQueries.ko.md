# 3. 파도와 질의

[목차](README.ko.md)

## 3.1 파도의 설정

- `WaterWaves`는 파도의 바탕 타입이고, 지금은 `GerstnerWaterWaves` 하나다. `WaterWavesAsset`이 그것을 담아 여러 바디가 나눠 쓴다. 바디는 에셋을 가리키거나 자기 것을 안에 담는다.
- `GerstnerWaterWaves`는 생성기 하나를 갖는다. 생성기는 파도 목록(파장, 진폭, 뾰족함, 방향)을 만든다. `WaterWaveGenerator`를 상속해 C++로 새 생성기를 더할 수 있다.

기본 생성기 `SimpleWaveGenerator`의 값은 UE와 같다.

| 필드 | 기본 |
|---|---|
| `waveCount`, `seed`, `randomness` | 16, 0, 0 |
| `minWavelength`, `maxWavelength`, `wavelengthFalloff` | 521 cm, 6000 cm, 2 |
| `minAmplitude`, `maxAmplitude`, `amplitudeFalloff` | 4 cm, 80 cm, 2 |
| `windAngle`, `directionSpread` | 0도, 1325도 |
| `smallWaveSteepness`, `largeWaveSteepness`, `steepnessFalloff` | 0.4, 0.2, 1 |

i번째 파도(N개 가운데)는 이렇게 정한다.

- `a = clamp(1 − i/N + r, 0, 1)`, r은 seed로 정한 [−randomness/N, randomness/N]의 난수다.
- 파장은 `lerp(min, max, a^wavelengthFalloff)`, 진폭은 `max(lerp(min, max, a^amplitudeFalloff), 0.0001)`이다.
- 뾰족함은 `lerp(large, small, (i/N)^steepnessFalloff)`이다.
- 첫 파도(가장 큰 것)의 방향은 바람 각도 그대로다. 나머지는 바람 각도에서 `directionSpread` 안으로 벌린다. 1325도는 한 바퀴를 넘어, 파도마다 방향이 고르게 흩어진다.

난수는 Core의 `RandomStream`을 쓴다. UE의 생성기와 다른 수를 내고, 방향은 `randomness`가 0이어도 난수라서, 같은 seed라도 UE와 파도가 다르다. UE에서 가져올 때는 생성기 설정과 함께 UE가 만든 파도 목록을 받아, 사용자가 "그대로 쓰기"와 "다시 만들기" 가운데 고른다.

**만든 목록을 저장한다.** 생성은 편집기에서 하고, 결과(파장, 진폭, 뾰족함, 방향)를 설정과 함께 에셋에 둔다. 게임은 목록만 읽는다. `pow`와 난수의 마지막 비트가 플랫폼마다 달라, Linux 서버와 Windows 클라이언트가 따로 만들면 파도가 어긋날 수 있다. 실행 중에 C++로 만든 파도는 서버가 목록을 복제한다.

바디 하나가 가질 수 있는 파도는 4096개다. 넘으면 생성이 실패하고 편집기가 알린다. UE는 목록만 자르고 GPU에는 자르기 전의 수를 넘겨, 셰이더가 이웃 바디의 파도를 읽는다.

## 3.2 파도의 식

파도 하나의 파수는 `k = 2π/λ`, 각속도는 `ω = √(k·980)`이다. 위상은 `φ = k·(d·x) − ω·t`다.

- 수평 이동은 `−(s/k)·sin φ·d`, 높이는 `A·cos φ`다. `s`는 뾰족함이다.
- 법선의 재료는 xy가 `A·k·sin φ·d`, z가 `cos φ·s·saturate(50·A/λ)`이고, 모두 더한 뒤 `normalize(xy, 1 − z)`다.

CPU와 셰이더는 같은 헤더(`Water/Shaders/Shared/WaterWaves.h`)를 쓴다. UE는 둘을 따로 구현해 법선의 z가 다르다(CPU는 0). 그래서 모양 부력이 쓰는 수면의 기울기가 눈에 보이는 것과 다르다. 구 부력은 높이만 쓰므로 상관없다.

### 위상을 CPU에서 계산한다

UE는 셰이더에 시각을 넘기고 위상을 float으로 계산한다. 서버가 오래 돌면 `ω·t`가 커져 파도가 떨린다. 위치는 큰 월드의 타일을 기준으로 계산하므로 타일이 바뀌는 곳에서 위상이 끊기고, 그 이음매를 400 cm 폭으로 섞어 감춘다.

Rocks는 파도마다 `φ0 = mod(k·(d·구역 중심) − ω·t, 2π)`를 double로 계산해 프레임마다 올린다. 셰이더는 `φ = k·(d·(x − 구역 중심)) + φ0`만 계산한다. 지난 프레임의 `φ0`도 함께 올려 velocity를 정확히 낸다. 프레임마다 올리는 양은 파도 하나에 8 byte다(16파도 바디 100개면 12.5 KB).

## 3.3 얕은 곳에서 줄이기

파도의 세기에 `clamp(1 − exp(−max(깊이, 0)/(targetWaveMaskDepth/2)), 0, 1)`을 곱한다. 셰이더는 깊이를 물 정보 텍스처에서, CPU는 구역에 구운 바닥(3.5절)에서 읽는다. 텍스처의 해상도만큼 둘이 다를 수 있고, 물가에서만 생기는 차이라 그대로 둔다.

## 3.4 물의 시각

`WaterWorldSubsystem::WaterTime()`이 하나뿐인 시각이다. 그리기, 질의, 부력이 모두 이것을 쓴다.

- 기본은 고정 스텝의 수 × 스텝 길이다(아래). UE는 프레임의 시간을 float으로 쌓은 값이라 프레임률과 돈 시간에 따라 조금씩 어긋난다. 일시 정지하면 멈추고 시간 배율을 따른다.
- 게임이 시각을 직접 줄 수 있다(`SetWaterTimeOverride`, UE `SetOverrideSmoothedWorldTimeSeconds`). 재생, 컷씬, 서버 맞추기에 쓴다.
- 콘솔로 멈추거나 정한 시각에 둘 수 있다(`water.freeze_waves`, `water.override_time_ms`).
- **고정 스텝**: 부력과 수영은 프레임의 시각이 아니라 그 스텝의 시각으로 파도를 계산한다. 한 프레임에 스텝이 둘이면 파도도 둘로 나뉘어 움직인다.
- 머티리얼이 읽을 수 있게 시각과 지난 프레임의 시각을 parameter collection에도 쓴다(UE와 같다).

### 네트워크에서는 시각이 둘이다

서버가 움직인 배를 클라이언트는 받은 값 사이를 보간해 그린다. 그래서 화면의 배는 서버보다 조금 **과거**에 있다. 반대로 내 캐릭터는 입력이 제때 닿도록 서버보다 **앞선** tick을 계산한다. 시각 하나로 모두 그리면 배가 파도에서 늘 떠 있거나 잠겨 보인다.

| 시각 | 값 | 쓰는 곳 |
|---|---|---|
| 스텝의 시각 | 그 스텝의 서버 tick × 스텝 길이 | 서버의 부력, 클라이언트가 예측하는 내 캐릭터의 수영 |
| 화면의 시각 | 남의 물체를 보간해 그리는 서버 tick × 스텝 길이 | 클라이언트의 수면, 수중 화면, 물보라 |

- 두 tick을 읽는 API가 공개돼 있지 않다. 네트워킹에 요청한다(WE14). 서버 시각을 새로 추정하지 않고 예측과 보간이 이미 쓰는 tick을 내놓는 것이다.
- 화면의 시각은 뒤로 가지 않는다. 보간 지연이 바뀌면 실제 시간의 90–110% 빠르기로 따라간다. 1초 넘게 벌어지면 한 번에 맞춘다.
- 내가 헤엄치는 동안 내 캐릭터의 화면 자리는 두 시각의 수면 높이 차이만큼 위아래로 옮겨 그린다. 계산하는 자리는 바꾸지 않는다.
- 혼자 하는 게임과 서버에서는 두 시각이 같다.

UE는 게임이 시각을 직접 맞추게 두고, 이 차이를 다루지 않는다.

## 3.5 질의

```cpp
// World 좌표 position에서 가장 가까운 수면을 묻는다. flags에 든 것만 계산한다.
Result<WaterSample> QueryWater(const Vec3d& position, WaterQueryFlags flags) const noexcept;
```

| 플래그 | 얻는 값 |
|---|---|
| `Location` | 수면의 위치 |
| `Normal` | 수면의 법선 |
| `Velocity` | 유속(cm/s). 강은 spline 방향 × 그 점의 유속이다 |
| `Depth` | 물의 깊이(수면에서 바닥까지) |
| `Immersion` | 잠긴 깊이(수면 − position.z). 물 밖이면 음수다 |
| `Waves`, `SimpleWaves` | 파도를 넣는다. 둘째는 높이만 싸게 계산한다 |
| `IgnoreExclusion` | 제외 볼륨을 무시한다 |

규칙은 UE의 `TryQueryWaterInfoClosestToWorldLocation`을 따른다.

- 제외 볼륨 안이면 `excluded`가 참이고 잠긴 깊이는 0이다. 잠긴 깊이는 0보다 커야 물속이다.
- 구운 얕은 물을 쓰는 강과 사용자 메시는 구운 값이 먼저다(9.3절). 평평한 바디는 유속과 깊이만 구운 값을 쓰고, 높이와 법선은 쓰지 않는다.
- 평평한 바디의 수면은 컴포넌트의 Z(바다는 `heightOffset`을 더함)이고, 강은 spline에서 가장 가까운 점이다.
- 깊이는 바다와 호수에서 아래의 구운 바닥으로 재고, 강은 spline의 깊이를 쓴다. 바닥이 없거나 수면보다 높으면 호수는 spline의 깊이, 바다는 설정 `water.ocean_fallback_depth`(기본 3000 cm)를 쓴다. 사용자 메시는 강처럼 spline의 깊이다. 지형보다 낮은 바다는 파도를 0으로 둔다.
- `WaterWorldSubsystem::QueryWaterAt(position)`은 그 자리의 바디를 먼저 고른다. 겹치면 `overlapMaterialPriority`가 큰 것, 같으면 잠긴 깊이가 큰 것이다.

### 파도가 있는 수면의 높이

Gerstner 파도는 점을 옆으로도 민다. 그래서 어떤 xy의 수면 높이를 알려면 그곳으로 밀려 온 점을 찾아야 한다. UE는 파도마다 앞뒤 두 점을 보간한 근삿값을 더한다.

Rocks는 `p ← xy − D(p)`를 되풀이해 찾는다(`D`는 수평 이동). 최대 4번, 1 cm 안이면 멈춘다. 뾰족함의 합이 1을 넘으면 수렴하지 않을 수 있는데, 기본 설정(16파도, 0.2–0.4)의 합은 약 4.8이라 그런 자리가 실제로 생긴다. 그래서 나머지가 줄지 않으면 가장 작았던 점을 쓴다. 정확도와 시간은 WAT2에서 잰다: 그려진 메시와의 차이가 진폭의 5% 안이어야 한다. 넘으면 번수를 늘리지 않고 UE의 방법과 비교해 정한다.

### 바닥의 높이

UE는 바디가 처음 만난 지형 하나를 기억해 두고 거기서만 높이를 읽는다. 바디가 별개의 지형 둘에 걸치거나 그 지형이 스트리밍으로 빠지면 틀린다.

Rocks의 질의는 **늘 구역에 구운 바닥**을 읽는다. 로드된 지형을 먼저 보는 방법은 쓸 수 없다. 서버는 셀을 모두 가지고 클라이언트는 일부만 가지므로 둘의 답이 달라지고, 파도의 감쇠와 예측한 수영이 어긋난다.

- 편집기가 지형과 `WaterTerrainComponent`가 붙은 물체에서 CPU로 굽는다. 겹친 지형이 여럿이면 가장 높은 것을 쓰고, 지형의 구멍은 바닥이 없는 것으로 친다.
- 칸은 400 cm다. 한 변이 1024칸을 넘으면 칸을 키운다. 16×16칸 블록마다 물이 닿지 않으면 저장하지 않는다. 가장 커도 2 MB다.
- 결과는 에셋 `WaterFloorAsset`이고, 구역은 그 에셋과 **내용 해시**를 저장 필드로 갖는다. 쿠킹한 레벨의 부가 데이터에 두면 접속할 때 견주지 않아 서버와 클라이언트가 달라도 붙는다(`LevelComponentDataCooker.h`).
- 지형이나 물이 바뀌면 다시 굽고, 저장할 때까지 끝내지 못하면 낡은 것으로 적는다. Map Check가 알린다.
- 실행 중에 움직이는 바닥은 들어가지 않는다. 지금 로드된 지형의 정확한 높이가 필요한 게임은 지형에 직접 묻는다.

## 3.6 어느 바디에 있는가

`WaterWorldSubsystem`이 바디마다 상자를 공간 색인에 둔다. 들어옴과 나감은 겹침 이벤트로 시작하고, 윤곽과 제외 볼륨으로 한 번 더 거른 뒤 `OnEnteredWater`, `OnExitedWater`로 알린다.

- `BuoyancyComponent`, 수중 화면, 수영이 이것을 함께 쓴다. 각자 겹침을 세지 않는다.
- 소리: 강의 `audioIntensity`는 질의로 읽는다. 물가의 소리를 내는 컴포넌트는 UE에도 없어 넣지 않는다.

## 3.7 스크립트와 AI

- Sparks에 `QueryWater`, `WaterTime`, 들어옴과 나감 이벤트, `SetFloodHeight`를 내놓는다.
- EQS 시험 `EnvQueryTestInsideWater`: 점이 물 안인지 묻고, 파도를 넣을지와 제외 볼륨을 볼지를 고른다(UE `UEnvQueryTest_InsideWaterBody`).
- AI 모듈은 물을 모른다. 이 시험은 `Water` 플러그인이 등록한다.
