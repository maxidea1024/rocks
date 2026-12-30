# Ignis — 7. 추정식

[목차](README.ko.md)

## 7. 추정식

GPU Lightmass와 같은 계열의 경로 추적이다(2.2절). photon map·radiosity·irradiance cache(CPU Lightmass)는 쓰지 않는다. 이 장의 식이 두 백엔드의 공통 정의다(8.1절).

### 7.1 항과 Mobility

| 광원·하늘 | 라이트맵(HQ) | 라이트맵(LQ) | shadow mask | 하늘 가림 | 볼륨 라이트맵 | 런타임 |
| --- | --- | --- | --- | --- | --- | --- |
| Static 광원 | 직접 + 간접 | 직접 + 간접 | — | — | 직접 + 간접 | 없음 |
| Stationary 광원 | 간접만 | 간접만 | 채널 하나(SDF) | — | 간접만 + directional이면 가림 | 직접광 × mask |
| Movable 광원 | — | — | — | — | — | 전부 |
| Static sky light | 직접 + 간접 | 직접 + 간접 | — | — | 직접 + 간접 | 없음 |
| Stationary sky light | 간접(반사)만 | 직접 + 간접 | — | bent normal·가림 | SkyBentNormal | 직접 × 가림 |
| 발광 표면(`useEmissiveForStaticLighting`) | 간접 | 간접 | — | — | 간접 | — |

- 정의는 GPU Lightmass와 같다: 첫 정점(bounce 0)에서 NEE로 얻은 직접광은 Static 광원만 기록한다(`GLS/LightmapPathTracing.usf:608–626`). 둘째 정점부터는 모든 Static·Stationary 광원이 간접광으로 들어간다.
- Stationary sky light의 HQ·LQ 차이는 CPU Lightmass와 같다(9.1절). HQ는 하늘 직접광을 런타임 sky light + 하늘 가림으로 그린다.
- 발광 표면은 UE처럼 primitive `useEmissiveForStaticLighting`(기본 거짓)이 켜진 것만 광원으로 친다. 꺼져 있으면 경로가 그 표면에 닿아도 emissive를 더하지 않는다.
- 기하: Static primitive만 장면에 들어간다(GPU Lightmass와 같다). Stationary·Movable primitive는 빛을 막지 않고 라이트맵도 받지 않는다(볼륨 라이트맵을 받는다).

### 7.2 표본점

**texel 표본점.** `IgnisCore`가 라이트맵 할당마다 라이트맵 UV 공간에서 삼각형을 래스터해 만든다(GPU Lightmass의 GBuffer pass에 해당 — `GLS/LightmapGBuffer.usf`).

- texel 하나에 부분 표본 위치 4개(2 × 2 칸마다 하나 — 위치는 14.10.6절, IGD72)를 두고, 그 위치를 덮는 삼각형의 점을 표본점으로 쓴다. 아무 부분 위치도 덮이지 않았지만 삼각형이 texel에 걸친 경우(보수 래스터 — 덮음 > 0)는 texel 중심에서 가장 가까운 삼각형 위 점 하나를 쓴다. 변에 너무 가까운 점은 안쪽으로 옮긴다(14.10.6절, IGD84).
- 표본점마다: world 위치, 기하 법선, shading 법선(정점 법선 보간 — 법선 맵은 넣지 않는다, IGD73), 접선 기저, 인스턴스·삼각형 번호, 덮음 비율.
- 표본 번호 i는 묻히지 않은 표본점(14.10.9절) 가운데 (i mod 개수)를 쓴다. 그래서 표본 수가 늘면 부분 위치가 고르게 섞인다(GPU Lightmass가 8 pass마다 jitter를 바꾸는 것과 같은 효과).
- 덮이지 않은 texel은 표본점이 없고 덮음 0으로 끝난다(10.1절 dilation 대상).

**정적 그림자 표본점.** 7.5절의 고해상도 격자.

**볼륨 표본점.** 벽돌 셀 꼭짓점(9.5절). 셀 안에서 `BakeSequence`로 흔들고, 셀 중심에서 보이지 않는 자리면 중심을 쓴다(14.18.5절, IGD113).

### 7.3 표본열

- 정수 연산만 쓴다. C++와 HLSL이 비트까지 같은 값을 낸다.
- 정점마다 4차원 Sobol 점 하나를 Owen 뒤섞음(Burley 2020, "Practical Hash-based Owen Scrambling")으로 뽑고, 다음 정점은 seed를 갈아 새 묶음을 쓴다(UE path tracer와 같은 구조 — 14.10.5절, IGD71). seed = hash(scene seed, 굽기 키·LOD(9.6절), 할당 안 texel 위치)이고, 볼륨 표본점은 굽기 키·texel 대신 셀의 world 격자 좌표를 쓴다.
- 차원 배정: x 광원 고르기, yz 광원 위 점, xy 다음 방향, w 룰렛.
- texel 위치는 GPU Lightmass와 같이 라이트맵 안 위치(y × 너비 + x — `LightmapPathTracing.usf:897–898`)다. 그 주석의 seam은 tile 경계 seam이다. 할당 번호 대신 굽기 키를 쓰므로 관계없는 메시를 더하거나 빼도 다른 메시의 잡음이 바뀌지 않는다.

### 7.4 경로 하나

표본점 x, shading 법선 n에서 시작한다.

1. **첫 방향**: n 반구 cosine 표본(라이트맵). 볼륨 표본점은 위·아래 반구 균일 표본(GPU Lightmass와 같다 — `PathTracingRadianceProbe.ush:126–132`).
2. **첫 정점 NEE**: 광원 하나를 광원 고르기 분포(7.4.1)로 골라 광원 위 점을 표본하고 그림자 광선을 쏜다. Static 광원이면 직접 항에 더한다. Static sky light는 하늘 cube 중요도 표본 + cosine 표본을 MIS(power heuristic)로 합친다.
3. **간접**: 방향 광선의 closest hit y에서
   - y 앞에 반투명 층이 있으면 그 투과율을 곱하고 발광을 더한다(14.10.8절).
   - y가 무효(한면 표면의 뒷면, 6.6절)면 경로를 끝낸다. 첫 광선이면 뒷면 수에 세고, 하늘·간접 항의 나눌 수에서 뺀다(14.10.9절, IGD74).
   - y의 emissive를 더한다(발광 표면 규칙 7.1절. 발광 표면은 광원 표본이 없어 MIS가 없다).
   - y에서 NEE: 모든 Static·Stationary 광원 대상, 같은 방식. 기여 = throughput × albedo(y) / π × 광원 기여 × cos.
   - 다음 방향: y의 법선 반구 cosine 표본. throughput *= albedo(y).
4. **탈출**: 광선이 아무것도 맞히지 않으면 하늘(Static sky light, 또는 `environmentColor` × `environmentIntensity`)이 더해진다. 방향을 고른 정점의 방향 표본이 더하므로(14.10.9절) 빠져나갈 때 다시 더하지 않는다. Stationary sky light는 첫 정점에서 탈출한 경우만 하늘 가림·bent normal 누적에 들어가고, 반사 뒤 탈출은 간접으로 들어간다(GPU Lightmass와 같다).
5. **끝**: 반사 수가 `maxBounces`(기본 32 — GPU Lightmass `MaxBounces`, `GLS/LightmapPathTracing.usf:124`)에 닿거나 러시안 룰렛에서 끝난다. 룰렛은 첫 반사부터 돈다: 계속 확률 = √saturate(max 채널(다음 throughput) / max 채널(이전 throughput)), 1보다 작으면 표본 하나로 판정하고 살면 throughput을 그 확률로 나눈다(`:672–692` 그대로). 결정 IGD10.
6. **버림**: 결과가 NaN·음수·무한이면 그 표본을 버리고 버린 수를 센다(`LightmapPathTracing.usf:941–944`). 버린 수는 IGN020으로 나간다.

#### 7.4.1 광원 고르기

- 처음은 광원 고르기 = 추정 기여 비례 분포(점에서 광원 power·거리·영향 반경으로 추정, GPU Lightmass `EstimateLight`와 같은 뜻 — `LightmapPathTracing.usf:514–548`). 광원이 많은 장면을 위한 공간 격자(light grid)는 IG-P 단계다.
- 광원 모양별 표본: directional(원뿔 `lightSourceAngle` — 런타임 필드, 4.2절), point·spot(구 `sourceRadius`, 균일 입체각), rect(구면 사각형 균일, barn door 반영), sky(등면적 맵 중요도). 식은 14.10.7절이다. 광원 밝기는 추출이 런타임 함수로 환산한다(14.10.3절) — 구운 직접광과 런타임 직접광의 단위가 같아야 13.5절 대조가 맞는다.
- IES 프로필은 광원 방향 세기에 곱한다. 광원 함수(light function)는 굽기에 쓰지 않는다(UE와 같다). 광원 함수가 있는 Static 광원은 Warning이다.

#### 7.4.2 portal

`LightBakePortal`이 있으면 하늘 중요도 표본 분포를 portal 사각형 방향 쪽으로 섞는다(portal 방향 표본 50% + 하늘 맵 중요도 50%, MIS — 세부는 14.10.7절). UE CPU Lightmass는 final gather 세분에만 쓰고 GPU Lightmass는 쓰지 않는다(2.3절). 추정식이 다르므로 Rocks 차이다(결정 IGD11).

### 7.5 정적 그림자(Stationary 광원)

UE 기본(SDF, `bUseAreaShadowsForStationaryLight` 거짓)을 따른다. CPU Lightmass `CalculateDirectSignedDistanceFieldLightingTextureMappingTextureSpace`(`LM/Lighting/TextureMapping.cpp:1878–2400`)와 같은 단계다.

단계마다의 규칙은 14.11.7절이 정한다.

1. **저해상도 가시성**: texel마다 광원의 **대표점**(directional은 방향, 크기가 있는 광원은 UE `LightCenterPosition` — 14.11.6절)으로 그림자 광선 하나. 이웃과 값이 다른 texel을 경계로 표시한다.
2. **배율**: texel 밀도 ρ = Σ(2 × 라이트맵 texel 넓이 / world 넓이) / 메시 삼각형 수, T = trunc(N / (√(2ρ) × `MaxTransitionDistanceWorldSpace`)), `upsample = clamp(T − T mod 2 + 1, 최소, 13)`이다. N은 `ApproximateHighResTexelsPerMaxTransitionDistance` 50에 품질 배율 1·3·6을 곱한 값이고 최소는 품질에 따라 3 또는 5, `MaxTransitionDistanceWorldSpace`는 50 cm다(`TextureMapping.cpp:1888–1935`, `BaseLightmass.ini:143–146·227–268`). texel이 world에서 클수록(밀도가 낮을수록) 배율이 크다. 개정 72 전의 식은 2배와 품질마다의 최솟값이 빠져 있었다.
3. **고해상도 가시성**: 경계 texel만 upsample² 점에서 광선을 쏜다(표본점 위치는 `IgnisCore`가 만든다).
4. **거리 퍼뜨리기**: 가시성이 바뀌는 고해상도 점마다 주변 저해상도 texel에 거리를 쓰고, 가장 가까운 것을 남긴다. texel 값 = 0.5 + 부호 × 거리 / (2 × 50 cm)로 [0, 1]에 넣는다(0.5 = 경계 — `EN/Public/ShadowMap.h:16`). 이 단계는 백엔드와 무관한 `IgnisCore` 후처리다.
5. 런타임 반그림자 폭은 광원의 `uniformPenumbraSize`(UE 식: directional `clamp(lightSourceAngle × 0.05, 1e-4, 1)`, point·spot `clamp(sourceRadius == 0 ? 0.05 : sourceRadius × 0.005, 1e-4, 1)`, rect는 √(너비 × 높이)를 반경으로 — `EN/Private/Components/DirectionalLightComponent.cpp:1238–1250`, `PointLightComponent.cpp:202–214`, `RectLightComponent.cpp:302–313`)이고, 그 역수를 인스턴스 표에 넣는다(9.6절).

**면적 그림자(광원 설정 `useAreaShadowsForStationaryLight` 참).** 광원 모양 전체를 표본(`stationaryLightShadowSamples` 기본 128 — GPU Lightmass 기본)한 가시 비율 v를 √v로 저장하고 `uniformPenumbraSize` = 1(UE 같은 설정의 뜻 — "Interpret distance as shadow factor directly"). 런타임 식 `mask²`가 v가 된다.

### 7.6 누적

작업 단위마다 texel 하나의 누적 칸(float32)이다. 양면 texel은 반구마다 한 벌이다.

| 칸 | 뜻 |
| --- | --- |
| `direct` | 하늘이 아닌 광원의 직접 항: RGB SH L1, 법선 방향 조도(cos 가중 합 — `/ π`는 9.1절 인코딩이 한다), SH 보정 값 |
| `gathered` | 하늘의 직접 항과 간접 항(같은 형식). HQ = `direct` + `gathered`, 나눌 수는 따로다(14.10.10절) |
| `stationarySky` | Stationary 하늘의 직접 항(같은 형식). LQ에만 더한다 |
| `skyBentNormal[3]`, `skyVisibility` | Stationary sky light 가림 |
| `sampleCount`, `backfaceCount`, `laterBackfaceCount`, `rejectedCount` | 누적한 표본 수, 그 가운데 첫 광선이 뒷면·둘째부터 뒷면에 닿은 수, NaN 등으로 버린 수(14.10.9절) |

- 값은 표본 번호 오름차순으로 더한다(3.5절).
- Stationary 광원의 그림자는 여기에 두지 않는다. 작업 단위와 형식이 따로다(14.11.9절).
- 볼륨 표본점은 SH L2 RGB(9개 × 3, GPU Lightmass와 같다 — 9.5절 형식이 L2를 그대로 저장한다: AmbientVector + SHCoefficients0–5, `SH/VolumetricLightmapShared.ush:89`), 하늘 bent normal, directional 가림.

### 7.7 품질 등급

| 등급 | texel당 GI 경로 | 그림자 표본(면적) | 볼륨 배수 | 용도 |
| --- | --- | --- | --- | --- | --- |
| Preview | 64 | 32 | 2 | 빠른 확인 |
| Medium | 256 | 64 | 4 | 작업 중 |
| High | 512 | 128 | 4 | GPU Lightmass 기본(`GISamples` 512) |
| Production | 2048 | 256 | 8 | 출시 |

- 등급은 설정 묶음이다. 개별 값은 World `LightBakeSettings`로 덮어쓸 수 있다(`giSamples`·`stationaryLightShadowSamples`·`volumeLightmapQualityMultiplier`). 최대 반사 수는 등급과 무관하게 `maxBounces`(기본 32)다.
- 수렴 = texel의 `sampleCount + rejectedCount`가 목표에 닿음. 진행률 = 끝난 표본 합 / 목표 표본 합(라이트맵 + 그림자 + 볼륨을 광선 수로 가중).
- texel 유효성: `backfaceCount / sampleCount > 0.5`면 무효 texel이다(CPU Lightmass 50% 규칙 — `TextureMapping.cpp:2994`). 양면 lighting(`useTwoSidedLighting`)이면 양쪽 모두 넘을 때만 무효다.
