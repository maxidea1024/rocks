# 렌더러(Renderer) 설계 — 44. 볼륨 구름 설계

[목차](README.ko.md)

## 44. 볼륨 구름 설계(2026-12-16, 개정 414·VC1 세부 415·416·기록 417)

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

### 44.5 단계 세부

#### 44.5a VC1 세부(개정 415·416)

근거(UE 5.8): E/Classes/Components/VolumetricCloudComponent.h:15–145(속성·범위·enum), E/Private/Components/VolumetricCloudComponent.cpp:38–72(기본값), R/VolumetricCloudRendering.cpp:40–80(표본 CVar)·:1747–1777(층 중심·거리 cm·표본 수 매개변수)·:2350–2361(반사 view 표본 수), S/VolumetricCloud.usf:229–245(`RayIntersectSphereSolution`), :520–580(층 교차 → TMin·TMax, `TracingStartMaxDistance` 거르기), :660–712(최대 거리 방식·시작 거리·표본 수), :327–335(이중 HG 위상), :374–430(다중 산란 octave).

- **컴포넌트(World — `VolumetricCloudComponent`, SceneComponent).** 속성·기본값·범위는 UE와 같다. 거리 단위는 UE처럼 km다(속성 이름에 Km를 붙이지 않는다 — UE 이름 그대로, 표시 단위 Kilometers).
  - `layerBottomAltitude` 5(UI 0–20), `layerHeight` 10(≥ 0.1), `tracingStartMaxDistance` 350(≥ 1), `tracingStartDistanceFromCamera` 0(≥ 0), `tracingMaxDistanceMode`(`VolumetricCloudTracingMaxDistanceMode` — DistanceFromCloudLayerEntryPoint 기본, DistanceFromPointOfView), `tracingMaxDistance` 50(≥ 0.1), `planetRadius` 6360([0.1, 10000]), `groundAlbedo` (170, 170, 170)(sRGB 8 bit), `material`(Volume 머티리얼 참조 — 기본은 비움, UE 기본 `m_SimpleVolumetricCloud_Inst`는 엔진 콘텐츠가 생기면 넣는다, 주의), `usePerSampleAtmosphericLightTransmittance` 거짓, `skyLightCloudBottomOcclusion` 0.5([0, 1]), `viewSampleCountScale`·`reflectionViewSampleCountScale`·`shadowViewSampleCountScale`·`shadowReflectionViewSampleCountScale` 1(≥ 0.05), `shadowTracingDistance` 15(≥ 0.01), `stopTracingTransmittanceThreshold` 0.005([0, 1]), 공중 원근 Rayleigh·Mie 시작·fade 거리 0(≥ 0), `holdout` 거짓, `renderInMainPass` 참, `visibleInRealTimeSkyCaptures` 참.
  - setter는 범위 밖 값을 거부한다(Rocks 규칙). `_DEPRECATED` 속성은 두지 않는다.
  - 배치 actor `VolumetricCloud`(UE `AVolumetricCloud` — Info actor, 루트가 이 컴포넌트)와 배치 목록 항목을 둔다.
- **렌더 데이터(`RenderVolumetricCloudDesc` — RenderData).** 위 값 그대로(km·선형 지면 albedo)와 머티리얼(`RenderMaterialId` — 없으면 null), `present`다. 장면 단일 값이다: `SceneChangeList`에 `volumetricCloudChanged`·`volumetricCloud`를 sky atmosphere 다음에 둔다. 렌더러는 장면 광원 표(`RenderLightTable`)에 함께 둔다(sky atmosphere와 같은 자리). 게임 lane 광원 읽기가 장면의 첫 보이는 컴포넌트를 읽는다(UE — 장면에 하나).
- **CVar(UE 기본값 — 이 단계 몫).** `render.volumetric_cloud`(1), `.distance_to_sample_max_count`(15 km), `.sample_min_count`(2), `.sample_clamp_count`(int32 최대 — UE `SampleClampCount`), `.view_ray_sample_max_count`(768), `.reflection_ray_sample_max_count`(80), `.step_size_on_zero_conservative_density`(1)다. 렌더러 설정 `VolumetricCloudSettings`(`RendererDesc::volumetricCloud`, `VolumetricCloudSettingsFromCVars`)로 받는다(볼륨 안개와 같다). 나머지는 쓰는 단계가 더한다.
- **CPU 몫(`Renderer/VolumetricCloud.h`).**
  - `VolumetricCloudLayerOf(desc, 대기)`: 층 기하다(UE :1747–1768). 대기가 있으면 행성 중심·반지름은 대기 것(`planetCenterKm`·`bottomRadiusKm` — 구름 `planetRadius`는 쓰지 않는다), 없으면 중심 (0, 0, −행성 반지름) km(world 원점이 지면)·구름 행성 반지름이다. 바닥 반지름 = 행성 반지름 + 바닥 고도, 꼭대기 = 바닥 + 두께, 추적 거리 셋(시작 최대·시작 거리·최대)은 max(0, km × 1e5) cm다.
  - `ComputeVolumetricCloudTraceRange(층, 최대 거리 방식, 광선 시작 km, 광선 단위 방향, 깊이 시험, 깊이 버퍼 거리 cm)`: UE :529–712 그대로다(구 교차 → TMin·TMax, `TracingStartMaxDistance` 거르기, 깊이 앞이면 그리지 않음·뒤면 자름 — 깊이 시험은 UE `OpaqueIntersectionMode` ≥ 2, 최대 거리 방식, 시작 거리). 결과는 (그릴까, TMin cm, TMax cm)다.
  - `VolumetricCloudSampleCountMax(설정, desc, 반사 view)`: max(2, min(96 × view 배율, view 최대))다(UE `BaseViewRaySampleCount` 96 — 반사 view는 반사 배율·반사 최대).
  - `VolumetricCloudSampleCount(구간 cm, 설정, 최대)`: max(최소, 최대 × saturate(구간 ÷ max(1, DistanceToSampleMaxCount × 1e5)))를 정수로 내린 값을 clamp 수로 자른다(UE :709–716 — 내림은 HLSL uint 변환).
  - `VolumetricCloudPhase(cosθ, g, g2, blend)`: UE 이중 HG(g·g2를 [−0.999, 0.999]로, blend를 [0, 1]로 자른다).
  - `VolumetricCloudOctaves(albedo, 소멸, MS 산란·소멸·위상 배율, octave 수, 기본 위상)`: octave i의 산란·소멸·위상이다(배율을 octave마다 곱하고 제곱한다 — UE :374–430).
  - CPU 참조 `EvaluateVolumetricCloudSlab`: 수평 무한 상수 밀도 층(곡률 무시 — 시험 기하) 하나를 지나는 한 광선의 (휘도, 투과율)을 셰이더와 같은 단계 적분(UE 에너지 보존 적분 — 40.1.1의 FinalIntegration 식)으로 계산한다. 광원 쪽 투과율은 층 꼭대기까지 해석 해(exp(−σ·거리))다. VC2 장면 CL의 기준이다.
- **시험.**
  - 단위(World): 기본값·setter 범위, actor 루트.
  - 단위(WorldIntegration): 읽기(km 그대로, albedo sRGB → 선형, 숨김이면 present 거짓).
  - 단위(Renderer): 층 기하(대기 있음·없음), 추적 구간(층 아래·안·위 카메라, 층 아래에서 위로·수평으로 보는 광선, 시작 최대 거리 넘김, 두 최대 거리 방식, 시작 거리, 깊이 버퍼 앞·자르기), 표본 수(최소·최대·배율·반사·clamp), 이중 HG(blend 0·1에서 단일 HG), octave(배율 제곱), 층 적분(octave 하나·상수 밀도 = 해석 해 단일 산란), 설정 CVar 기본값.
  - 개정 416: UE 대조로 표본 수 최대(96 × 배율과 CVar 최대의 작은 값, 2 이상)와 층 중심(대기가 있으면 대기 행성)을 바로잡고 `sample_clamp_count`를 더했다.
- **VC1 구현 기록(개정 417).** 설계대로다.
  - 구름 머티리얼은 광원 함수 머티리얼과 같은 사용자 자리(`Light::material`·`ResolveLightMaterial`)로 잡는다. 적재 중이면 구름 값을 보내지 않고 `pendingLoads`에 센다. 장면에 구름이 둘 이상이면 Warning 한 번이고 먼저 들어온 것을 쓴다. 숨긴 구름은 장면에 들어가지 않는다(UE `ShouldComponentAddToScene`).
  - 렌더러 검사(`RenderLightTable::ValidateVolumetricCloud`)는 present일 때만 본다. 바닥 고도는 음수도 받는다(UE와 같다 — 범위는 UI뿐).
  - 배치 목록의 "VolumetricCloud" 항목이 이제 나타난다(빠진 항목 Info는 둘).
  - 시험: Renderer `VolumetricCloud` 7(층 기하·추적 구간·표본 수·이중 HG·octave·층 참조 — 해석 해 P/e와 상대 1e-6·검사·CVar), World 2, WorldIntegration 1, 배치 5 통과. 셰이더·백엔드 변경이 없어 장면 run은 VC2부터다.

