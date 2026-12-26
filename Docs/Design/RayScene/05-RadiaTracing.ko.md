# 5. Radia 추적(RD11)

UE `r.Lumen.HardwareRayTracing`과 같이, 켜면 Radia의 거리장 추적이 기능마다 광선 추적으로 바뀐다. 화면 추적은 그대로 앞에 있다.

## 5.1 고르기

- `PostSettings`가 아니라 품질 설정이다: `render.radia.hardware_ray_tracing`(기본 true). 장치와 `RayScene`이 되면 광선 추적, 아니면 거리장이다.
- 기능마다 끌 수 있다: `render.radia.hardware_ray_tracing.probes`, `.reflections`(RT4), `.direct_shadows`, `.radiosity`, `.world_probes`, `.translucency_volume`, `.short_range_occlusion`(RT4b). 짧은 거리 가림만 기본 false다(UE `ShortRangeAO.HardwareRayTracing` 0 — 화면의 깊이로 찾는 것이 기본이다). 나머지는 true다.
- 거리는 `.bias`(광선이 맞기 시작하는 거리 0.1 cm), `.normal_bias`(시작을 법선 쪽으로 띄우는 거리 0.1 cm), `.pullback`(화면 추적이 멈춘 자리에서 물러나는 거리 8 cm)으로 정한다. 카드의 그림자는 `.shadow_bias`(시작을 광원 쪽으로 띄우는 거리 1 cm)와 `.shadow_end_bias`(지역 광원에 닿기 전에 멈추는 거리 1 cm)를 쓴다. UE의 같은 이름 CVar와 기본값이 같다.
- 셰이더는 거리장 추적과 다른 타입이다(RYD22). `requiredFeatures`에 `ShaderFeatureRayQuery`가 있어 받지 못하는 형식에는 쿠킹하지 않는다. 파라미터 구조체는 거리장 추적과 같고, 거기에 TLAS, 구획 테이블, 삼각형 테이블이 있다. 화면 probe와 반사의 것에는 GPU Scene도 있다.
- 광선 추적 장면을 만드는 view는 Radia GI를 실제로 그리는 view뿐이다(`ViewTracesRadiaRays`). 이번 프레임에 장면이 없는 view는 거리장을 추적한다.
- 모든 기능이 광선 추적이어도 전역 거리장은 계속 갱신한다. 멈추는 것은 비용 줄이기이므로 RT8에서 한다. 다른 소비자(거리장 AO, 입자 충돌, 거리장 그림자)가 있으면 멈추지 않는다.

## 5.2 추적 함수

광선 하나를 쏘아 맞은 표면을 surface cache에서 읽는 함수는 `RadiaSurfaceRay.rsh`의 `TraceRadiaSurfaceRay` 하나다. 모든 기능이 이것을 쓴다(가려짐만 보는 그림자와 가림은 `TraceRayScene`을 바로 부른다). 화면 probe와 반사에서는 `RadiaRayTrace.rsh`의 `TraceRadiaRays`가 이것을 감싸 `RadiaFieldTrace.rsh`의 `TraceRadiaFields`를 대신한다. 둘 다 맞은 표면을 `RadiaTraceHit`(`RadiaTraceHit.rsh`)로 돌려주고, 결과를 저장하는 뒷부분은 `RadiaProbeTraceResult.rsh`와 `RadiaReflectionTraceResult.rsh`가 함께 갖는다. 부르는 쪽은 `RadiaProbeRayTrace.rsf`와 `RadiaReflectionRayTrace.rsf`다.

| 항목 | 규칙 |
| --- | --- |
| 광선 구간 | 시작은 앞 추적이 멈춘 자리에서 `.pullback`만큼 물러난 곳(최소 `.bias`), 끝은 최대 추적 거리와 장면의 구를 나가는 거리 가운데 가까운 쪽 |
| 장면의 구 | 카메라가 중심이고 반지름이 가려내기 거리(`cullingRadius`)다. 구 밖에서 떠난 광선은 못 맞음이다(UE `ClipAndDitherNearFieldMaxTraceDistance`) |
| 법선 치우침 | 화면 probe는 표면의 법선으로 `.normal_bias`, 반사는 여기에 법선과 광선의 내적을 곱한 만큼 시작을 띄운다 |
| 마스크 | GI는 `RayMaskOpaque`, 반사는 `RayMaskOpaqueReflection` |
| 맞은 표면 | GPU Scene 행 → `RadiaMeshHitObjects` → `SampleRadiaObjects`. 치우침은 10 cm(UE `SurfaceCacheSampling.DepthBias`) |
| 법선 | 삼각형 테이블의 면 법선을 인스턴스 변환의 역전치로 옮기고 정규화한다 |
| 뒷면 | 양면이 아닌 구획의 뒷면에 맞으면 막힌 것으로 보고 빛은 0이다 |
| 자기 교차 | 한 면만 있는 구획의 뒷면이 5 cm 안이면 5 cm부터, 양면 구획이 1 cm 안이면 그 거리의 0.01 cm 뒤부터 한 번 다시 쏜다(UE `SkipBackFaceHitDistance`, `SkipTwoSidedHitDistance`) |
| 가까운 표면의 빛 | 화면 probe는 10 cm 안에서 맞은 표면의 빛을 0으로 본다. 카드 texel이 자기를 비추는 되먹임을 막는다. 반사는 제한이 없다(UE `MinTraceDistanceToSampleSurfaceCache`) |
| 마스크 머티리얼 | 불투명으로 본다(RYD28). 히트에서 머티리얼을 평가하는 것은 RT7이다 |
| 반투명 | GI와 반사 추적은 지나간다 |
| 못 맞음 | 전역 거리장으로 이어 가지 않는다. 화면 probe는 world probe, 반사는 먼 화면 추적으로 이어지고, 그것도 없으면 하늘이다 |
| 먼 화면 추적 | 장면의 구를 나가는 자리에서 시작한다. 거리장 추적에서 전역 거리장의 끝이 하던 몫이다 |
| 맞은 표면의 움직임 | GPU Scene 행의 이번과 앞 프레임 변환으로 맞은 local 위치의 속도를 구한다(`RaySceneMotion.rsh`). 움직이는 표면을 본 probe의 이력을 줄이는 데 쓴다 |

root 상수는 거리장 추적의 것을 다시 쓴다. `probeField.x`는 `.bias`, `probeField.y`는 구의 반지름, `probeScale.w`는 `.pullback`, `probeFeedback.w`의 위 16 bit는 `.normal_bias`(half)다.

RT5b 앞에는 지형이 광선 추적 장면에 없다. 지형은 화면 추적으로만 맞는다. skinned 메시에는 카드가 없으므로 맞으면 빛은 0이고 가리기만 한다.

## 5.3 기능

| 기능 | 바꾸는 pass | UE 근거 |
| --- | --- | --- |
| 화면 probe | `RadiaProbeFieldTrace` → `RadiaProbeRayTrace` | `LumenScreenProbeHardwareRayTracing.cpp` |
| 반사 | `RadiaReflectionFieldTrace` → `RadiaReflectionRayTrace` | `LumenReflectionHardwareRayTracing.cpp` |
| 카드 직접광 그림자 | `RadiaLightShadow` → `RadiaLightRayShadow`(방향광, 지역 광원) | `LumenSceneDirectLightingHardwareRayTracing.cpp` |
| radiosity | `RadiaRadiosityTrace` → `RadiaRadiosityRayTrace` | `LumenRadiosityHardwareRayTracing.usf` |
| world probe | `RadiaWorldProbeTrace` → `RadiaWorldProbeRayTrace` | `LumenRadianceCacheHardwareRayTracing.usf` |
| 반투명 볼륨 | `RadiaTranslucencyTrace` → `RadiaTranslucencyRayTrace` | `LumenTranslucencyVolumeHardwareRayTracing.usf` |
| 짧은 거리 가림 | `RadiaShortRangeOcclusion` → `RadiaShortRangeRayOcclusion` | `LumenShortRangeAOHardwareRayTracing.usf` |

## 5.4 화면 probe와 반사가 아닌 기능의 광선

못 맞음, 빛의 상한, 저장하는 값은 거리장 추적과 같다. 바뀌는 것은 광선뿐이다.

| 기능 | 시작 | 구간 | 가리는 면과 마스크 | 비고 |
| --- | --- | --- | --- | --- |
| 카드 직접광 그림자 | 카드의 표면에서 광원 쪽으로 `.shadow_bias` × (1 + 2 × (1 − N·L)) | 0 – 지역 광원은 광원까지의 거리 − `.shadow_end_bias`, 방향광은 최대 추적 거리 | 광선을 보는 면은 지나간다, `RayMaskOpaqueShadow` | 처음 맞은 것에서 멈춘다. 광원 함수, 구름 그림자는 그대로 곱한다 |
| radiosity | 카드의 표면에서 법선 쪽으로 `.normal_bias` | `.bias` – 최대 추적 거리 | 뒷면은 지나간다, `RayMaskOpaque` | 10 cm(`minTraceDistance`) 안에서 맞은 표면의 빛은 0이다 |
| world probe | probe의 가운데 | probe가 시작하는 거리 – 최대 추적 거리 | 모든 면, `RayMaskOpaque` | 뒷면에 맞으면 빛은 0이고 거리는 적는다 |
| 반투명 볼륨 | 칸 안의 자리 | 0 – 최대 추적 거리, world probe가 덮으면 그 probe가 맡는 거리까지 | 모든 면, `RayMaskOpaque` | 뒷면에 맞으면 빛은 0이다. 막힌 광선에 하늘을 조금 더하는 것은 앞면만이다 |
| 짧은 거리 가림 | 화면의 표면에서 법선 쪽으로 `.normal_bias` | 0 – 화면에서 probe 간격의 두 배에 해당하는 거리 | 모든 면, `RayMaskOpaque` | 코사인 분포의 광선 4개(모으기 품질 2 이상 8개, 6 이상 16개). 열린 방향의 합 ÷ 모든 방향의 합의 길이를 적는다 |

- 위의 구간은 모두 장면의 구(5.2절)를 나가는 자리에서 끝난다. 그림자와 짧은 거리 가림은 구 밖에 막을 것이 없으므로 자르지 않는다.
- 시작이 표면에 있지 않은 world probe와 반투명 볼륨은 자기 교차 규칙을 쓰지 않는다.
- 카드의 위치는 공유 상수 `View`의 카메라에, TLAS는 추적하는 view의 카메라에 상대적이다. 그림자와 radiosity는 두 카메라의 차이만큼 시작을 옮기고, 맞은 자리는 되돌려 카드를 찾는다.
- 모든 조명 view가 그림자를 광선으로 추적하면 방향광의 그림자 격자(Renderer 37.5i절)를 만들지 않는다.

## 5.5 히트에서 조명(hit lighting)

`render.radia.hardware_ray_tracing.lighting_mode`: 0은 surface cache(기본), 1은 반사만 히트에서 조명, 2는 GI와 반사 모두다. 머티리얼을 히트 자리에서 평가해야 하므로 광선 추적 파이프라인과 머티리얼의 hit 셰이더가 필요하다. RT7에서 설계를 따로 쓴다. 그 전에는 1과 2가 0으로 낮아지고 경고를 한 번 남긴다.
