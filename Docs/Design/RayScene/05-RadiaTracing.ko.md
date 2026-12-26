# 5. Radia 추적(RD11)

UE `r.Lumen.HardwareRayTracing`과 같이, 켜면 Radia의 거리장 추적이 기능마다 광선 추적으로 바뀐다. 화면 추적은 그대로 앞에 있다.

## 5.1 고르기

- `PostSettings`가 아니라 품질 설정이다: `render.radia.hardware_ray_tracing`(기본 true). 장치와 `RayScene`이 되면 광선 추적, 아니면 거리장이다.
- 기능마다 끌 수 있다: `render.radia.hardware_ray_tracing.probes`, `.reflections`(RT4), `.direct_shadows`, `.radiosity`, `.world_probes`, `.short_range_occlusion`, `.translucency_volume`(RT4b). 모두 기본 true다.
- 거리는 `.bias`(광선이 맞기 시작하는 거리 0.1 cm), `.normal_bias`(시작을 법선 쪽으로 띄우는 거리 0.1 cm), `.pullback`(화면 추적이 멈춘 자리에서 물러나는 거리 8 cm)으로 정한다. UE의 같은 이름 CVar와 기본값이 같다.
- 셰이더는 거리장 추적과 다른 타입이다(RYD22). `requiredFeatures`에 `ShaderFeatureRayQuery`가 있어 받지 못하는 형식에는 쿠킹하지 않는다. 파라미터 구조체도 따로다(`RadiaRayTraceParameters` — 거리장 대신 TLAS, 구획 테이블, 삼각형 테이블, GPU Scene).
- 광선 추적 장면을 만드는 view는 Radia GI를 실제로 그리는 view뿐이다(`ViewTracesRadiaRays`). 이번 프레임에 장면이 없는 view는 거리장을 추적한다.
- 모든 기능이 광선 추적이면 전역 거리장의 갱신을 멈춘다. 다른 소비자(거리장 AO, 입자 충돌, 거리장 그림자)가 있으면 계속한다.

## 5.2 추적 함수

`RadiaRayTrace.rsh`의 `TraceRadiaRays`가 `RadiaFieldTrace.rsh`의 `TraceRadiaFields`를 대신한다. 둘 다 맞은 표면을 `RadiaTraceHit`(`RadiaTraceHit.rsh`)로 돌려주고, 결과를 저장하는 뒷부분은 `RadiaProbeTraceResult.rsh`와 `RadiaReflectionTraceResult.rsh`가 함께 갖는다. 부르는 쪽은 `RadiaProbeRayTrace.rsf`와 `RadiaReflectionRayTrace.rsf`다.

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
| 마스크 머티리얼 | 불투명으로 본다. 히트에서 머티리얼을 평가하는 것은 RT5다 |
| 반투명 | GI와 반사 추적은 지나간다 |
| 못 맞음 | 전역 거리장으로 이어 가지 않는다. 화면 probe는 world probe, 반사는 먼 화면 추적으로 이어지고, 그것도 없으면 하늘이다 |
| 먼 화면 추적 | 장면의 구를 나가는 자리에서 시작한다. 거리장 추적에서 전역 거리장의 끝이 하던 몫이다 |
| 맞은 표면의 움직임 | GPU Scene 행의 이번과 앞 프레임 변환으로 맞은 local 위치의 속도를 구한다(`RaySceneMotion.rsh`). 움직이는 표면을 본 probe의 이력을 줄이는 데 쓴다 |

root 상수는 거리장 추적의 것을 다시 쓴다. `probeField.x`는 `.bias`, `probeField.y`는 구의 반지름, `probeScale.w`는 `.pullback`, `probeFeedback.w`의 위 16 bit는 `.normal_bias`(half)다.

RT5 앞에는 skinned 메시, 지형, WPO 변위가 광선 추적 장면에 없거나 원래 모양으로 있다. 이 표면은 화면 추적으로만 정확히 맞는다.

## 5.3 기능

| 기능 | 바꾸는 pass | UE 근거 |
| --- | --- | --- |
| 화면 probe | `RadiaProbeFieldTrace` → `RadiaProbeRayTrace` | `LumenScreenProbeHardwareRayTracing.cpp` |
| 반사 | `RadiaReflectionFieldTrace` → `RadiaReflectionRayTrace` | `LumenReflectionHardwareRayTracing.cpp` |
| 카드 직접광 그림자 | 카드 그림자 추적(방향광, 지역 광원) | `LumenSceneDirectLightingHardwareRayTracing.cpp` |
| radiosity | 카드 probe 추적 | `LumenRadiosity.cpp` |
| world probe | radiance cache 추적 | `LumenRadianceCacheHardwareRayTracing.cpp` |
| 짧은 거리 가림 | 화면 추적 뒤의 이어 추적 | `LumenShortRangeAOHardwareRayTracing.cpp` |
| 반투명 볼륨 | 볼륨 추적 | `LumenTranslucencyVolumeHardwareRayTracing.cpp` |

## 5.4 히트에서 조명(hit lighting)

`render.radia.hardware_ray_tracing.lighting_mode`: 0은 surface cache(기본), 1은 반사만 히트에서 조명, 2는 GI와 반사 모두다. 머티리얼을 히트 자리에서 평가해야 하므로 광선 추적 파이프라인과 머티리얼의 hit 셰이더가 필요하다. RT7에서 설계를 따로 쓴다. 그 전에는 1과 2가 0으로 낮아지고 경고를 한 번 남긴다.
