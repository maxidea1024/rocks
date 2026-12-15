# 렌더러(Renderer) 설계 — 44. 볼륨 구름 설계

[목차](README.ko.md)

## 44. 볼륨 구름 설계(2026-12-16, 개정 414)

UE 볼륨 구름(UVolumetricCloudComponent·VolumetricCloudRendering)을 들인다. 40.2절이 "구름(VC)은 설계 장을 따로 둔다"고 정했고, 머티리얼 볼륨 domain(VF5 — 40.5i절)과 `VolumetricAdvancedOutput` 노드가 이미 있어 선행이 갖춰졌다. 이 장은 범위·결정·단계를 정한다. 단계마다 세부(식·시험)는 구현 전에 덧붙인다(40장과 같다).

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

### 44.1 근거(UE 5.8)

- **컴포넌트(E/Classes/Components/VolumetricCloudComponent.h, E/Private/Components/VolumetricCloudComponent.cpp:38–72).** 기본값: 층 바닥 고도 5 km, 층 두께 10 km, 추적 시작 최대 거리 350 km, 카메라에서 추적 시작 거리 0, 최대 거리 방식 층 진입점 기준, 추적 최대 거리 50 km, 행성 반지름 6360 km, 지면 albedo (170, 170, 170)(선형 0.4), 머티리얼(기본 `m_SimpleVolumetricCloud_Inst`), 대기 광원 투과율 표본마다 끔, sky light 구름 아래 가림 0.5, view·반사·그림자 표본 수 배율 1, 그림자 추적 거리 15 km, 투과율 멈춤 문턱 0.005, 공중 원근 Rayleigh·Mie 시작·fade 거리 0, holdout 끔, 주 pass 그림 켬, 실시간 sky capture 보임 켬.
- **CVar(R/VolumetricCloudRendering.cpp:40–280, 45개).** 켬(`r.VolumetricCloud`), 표본 수(`DistanceToSampleMaxCount` 15, `SampleMinCount` 2, `ViewRaySampleMaxCount` 768, `ReflectionRaySampleMaxCount` 80, `StepSizeOnZeroConservativeDensity` 1), 그림자 표본(`Shadow.ViewRaySampleMaxCount` 80 …), sky AO(`SkyAO` 1 — snap 20 km, 최대 해상도 2048, 추적 표본 10, 필터 1), 그림자 맵(`ShadowMap` 1 — snap 20 km, 표본 128, 최대 해상도 2048, 공간 필터 1, 시간 필터 새 프레임 가중 1), 공중 원근·먼 sky light·대기 광원·local 광원 표본(`EnableLocalLightsSampling` 0), 빈 공간 건너뛰기(`EmptySpaceSkipping` 0), 안개 늦게 적용(`ApplyFogLate` 1).
- **볼륨 렌더 타깃(R/VolumetricRenderTarget.cpp:20–75).** `r.VolumetricRenderTarget.Mode` 0 = 1/4 해상도 추적 + 1/2 해상도 시간 재구성 + 업샘플, 1 = 1/2 해상도 추적 + 업샘플, 2 = 1/4 추적 + 전체 재구성. 합성 업샘플 방식 `UpsamplingMode` 4(기본).
- **셰이더(S/VolumetricCloud.usf).** 머티리얼(MD_Volume)을 ray march한다. 매질은 extinction·albedo·emissive와 `VolumetricAdvancedMaterialOutput`(위상 G·G2·blend, 다중 산란 산란·소멸·위상 배율, octave 수, 보수 밀도, 지면 기여)이다(:740–790).
  - 위상은 이중 HG다: HG(G, −cos)와 HG(G2, −cos)를 blend로 섞는다(:327–335).
  - 다중 산란 octave(최대 셋 — `MSCOUNT`): octave마다 산란·소멸에 배율을 곱하고 배율을 제곱한다. 위상은 등방과 기본 위상을 위상 배율로 섞는다(:374–430).
  - 광원 투과율은 그림자 맵(또는 짧은 그림자 ray)으로, sky는 SH·sky AO로, 공중 원근·height fog는 합성 때 적용한다.
- **그 밖.** 구름 그림자 맵(광원 쪽 정면 깊이·평균 소멸·최대 광학 깊이)이 대기·볼륨 안개·표면 directional 그림자에 들어간다. sky AO 맵이 sky light를 가린다. 반사·sky capture view는 표본 수를 줄여 그린다.

### 44.2 Rocks 결정(권장안)

- **데이터.** `VolumetricCloudComponent`(World)와 배치 actor `VolumetricCloud`(UE `AVolumetricCloud`)를 둔다. 장면에는 하나만 쓴다(UE와 같다 — 처음 것). 렌더 데이터 `RenderVolumetricCloudDesc`는 sky atmosphere처럼 장면 단일 값이다.
- **추적.** 머티리얼 셰이더 타입 CS 하나(`VolumetricCloudTraceCompute` — Volume 영역 + 구름 추적 표지 머티리얼, 정점 입력 축 없음)가 추적 해상도 텍스처 둘(휘도·투과율 RGBA16Float, 깊이 R32Float — 앞 깊이·평균 깊이)에 쓴다. VF5의 voxel화 PS와 같은 Volume 머티리얼을 다른 타입으로 컴파일한다.
- **볼륨 렌더 타깃.** 첫 단계는 Mode 1(1/2 해상도 추적 + 업샘플)이다. 시간 재구성(Mode 0·2)은 다음 단계다. 합성은 투명 앞(UE `ComposeVolumetricRenderTargetOverScene` — 구름 앞 불투명 깊이 시험), 투명은 구름 뒤면 구름 위에 그린다(UE와 같다).
- **조명.** 대기 광원 두 개(directional — sky atmosphere 광원 번호)만 첫 단계에 넣는다. sky light는 SH(VF2r의 `SkyLightingShDiffuse`)다. local 광원(UE 기본 끔)·빈 공간 건너뛰기(UE 기본 끔)는 마지막 단계다.
- **그림자 맵·sky AO.** 각각 단계를 둔다. 그림자 맵은 볼륨 안개 directional 그림자(40.5b)와 표면 directional 그림자(26장)에 곱한다.
- **GLES.** compute 추적이라 형식 넷 공통이다(UE `DisableCompute` PS 경로는 두지 않는다 — 주의).

### 44.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| VC1 | 데이터: 컴포넌트·actor·렌더 데이터·장면 단일 값·CVar, CPU 기하(행성·층 교차, 추적 구간)와 CPU 참조(상수 밀도 층 하나 — 단일 산란·octave) | — |
| VC2 | 추적 CS(머티리얼 타입)·1/2 해상도 추적·업샘플 합성, 대기 광원·sky SH·대기 투과율, 장면 CL(형식 넷 — CPU 참조 대조) | VC1·VF5 |
| VC3 | 볼륨 렌더 타깃 시간 재구성(Mode 0 기본)·history | VC2 |
| VC4 | 구름 그림자 맵(생성·공간·시간 필터)과 적용(볼륨 안개·표면 directional·대기) | VC2 |
| VC5 | sky AO 맵과 sky light 가림 | VC4 |
| VC6 | 공중 원근·height fog를 구름에 적용(늦게 적용 — `ApplyFogLate`), 반사·sky capture view | VC3 |
| VC7 | local 광원 표본·빈 공간 건너뛰기(UE 기본 끔 — 켤 수 있게) | VC6 |

### 44.4 완료 기준

- (a) 구름 컴포넌트가 없으면 기존 결과와 byte 같다.
- (b) 상수 밀도 층(수평 무한 slab)의 투과율·단일 산란 휘도가 CPU 참조와 같다(형식 넷).
- (c) 구름 그림자 맵이 있는 run에서 구름 아래 표면·볼륨 안개가 CPU 예측만큼 어둡다.
- (d) 시간 재구성은 정지 카메라에서 수렴하고 cut에서 버린다.

(단계 세부는 구현 전에 덧붙인다.)
