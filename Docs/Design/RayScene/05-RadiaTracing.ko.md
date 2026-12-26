# 5. Radia 추적(RD11)

UE `r.Lumen.HardwareRayTracing`과 같이, 켜면 Radia의 거리장 추적이 기능마다 광선 추적으로 바뀐다. 화면 추적은 그대로 앞에 있다.

## 5.1 고르기

- `PostSettings`가 아니라 품질 설정이다: `render.radia.hardware_ray_tracing`(기본 true). 장치와 `RayScene`이 되면 광선 추적, 아니면 거리장이다.
- 기능마다 끌 수 있다: `render.radia.hardware_ray_tracing.probes`, `.reflections`, `.direct_shadows`, `.radiosity`, `.world_probes`, `.short_range_occlusion`, `.translucency_volume`(모두 기본 true).
- 셰이더는 퍼뮤테이션 `RADIA_RAY_QUERY`(0, 1)다. 1은 `ShaderFeatureRayQuery`가 있는 형식에서만 컴파일한다.
- 모든 기능이 광선 추적이면 전역 거리장의 갱신을 멈춘다. 다른 소비자(거리장 AO, 입자 충돌, 거리장 그림자)가 있으면 계속한다.

## 5.2 추적 함수

`RadiaFieldTrace.rsh`의 `TraceRadiaFields`와 같은 입력·출력을 갖는 `TraceRadiaRays`를 `RadiaRayTrace.rsh`에 둔다. 부르는 쪽(`RadiaProbeFieldTrace.rsf`, `RadiaReflectionFieldTrace.rsf`)은 퍼뮤테이션으로 하나를 고른다.

| 항목 | 규칙 |
| --- | --- |
| 광선 구간 | 시작은 앞 추적이 멈춘 자리에서 `RayPullbackBias`(8 cm)만큼 물러난 곳, 끝은 최대 추적 거리 |
| 마스크 | GI는 `RayMaskOpaque`, 반사는 `RayMaskOpaque`와 `RayMaskReflectionOnly` |
| 맞은 표면 | GPU Scene 행 → `RadiaMeshHitObjects` → `SampleRadiaObjects`. 치우침은 10 cm(UE `SurfaceCacheSampling.DepthBias`) |
| 법선 | 삼각형 테이블의 면 법선을 인스턴스 변환의 역전치로 옮기고 정규화한다 |
| 뒷면 | 양면이 아닌 구획의 뒷면에 맞으면 막힌 것으로 보고 빛은 0이다 |
| 자기 교차 | 시작 가까이(10 cm 안)에서 자기 표면의 뒷면에 맞으면 그 거리 바로 뒤에서 한 번 다시 쏜다 |
| 마스크 머티리얼 | 후보 삼각형에서 surface cache의 불투명도를 읽어 0.5 미만이면 지나간다. 카드가 없으면 불투명으로 본다 |
| 반투명 | GI와 반사 추적은 지나간다 |
| 못 맞음 | 전역 거리장으로 이어 가지 않는다. 하늘이다 |

## 5.3 기능

| 기능 | 바꾸는 pass | UE 근거 |
| --- | --- | --- |
| 화면 probe | `RadiaProbeFieldTrace` | `LumenScreenProbeHardwareRayTracing.cpp` |
| 반사 | `RadiaReflectionFieldTrace` | `LumenReflectionHardwareRayTracing.cpp` |
| 카드 직접광 그림자 | 카드 그림자 추적(방향광, 지역 광원) | `LumenSceneDirectLightingHardwareRayTracing.cpp` |
| radiosity | 카드 probe 추적 | `LumenRadiosity.cpp` |
| world probe | radiance cache 추적 | `LumenRadianceCacheHardwareRayTracing.cpp` |
| 짧은 거리 가림 | 화면 추적 뒤의 이어 추적 | `LumenShortRangeAOHardwareRayTracing.cpp` |
| 반투명 볼륨 | 볼륨 추적 | `LumenTranslucencyVolumeHardwareRayTracing.cpp` |

## 5.4 히트에서 조명(hit lighting)

`render.radia.hardware_ray_tracing.lighting_mode`: 0은 surface cache(기본), 1은 반사만 히트에서 조명, 2는 GI와 반사 모두다. 머티리얼을 히트 자리에서 평가해야 하므로 광선 추적 파이프라인과 머티리얼의 hit 셰이더가 필요하다. RT7에서 설계를 따로 쓴다. 그 전에는 1과 2가 0으로 낮아지고 경고를 한 번 남긴다.
