# 렌더러(Renderer) 설계 — 44. 볼륨 구름 설계

[목차](README.ko.md)

## 44. 볼륨 구름 설계(2026-12-16, 개정 414·VC1 세부 415·416·기록 417·VC2 세부 418·리뷰 반영 419)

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

- **데이터.** `VolumetricCloudComponent`(World)와 배치 actor `VolumetricCloud`(UE `AVolumetricCloud`)를 둔다. 장면에는 하나만 쓴다(UE와 같다 — 가장 최근에 켜진 것, `VolumetricCloudStack.Last()`). 렌더 데이터 `RenderVolumetricCloudDesc`는 sky atmosphere처럼 장면 단일 값이다.
- **추적.** 머티리얼 셰이더 타입 PS 하나(`VolumetricCloudTracePixel` — Volume 영역, 정점 입력 축 없음, UE PS 경로 `FRenderVolumetricCloudRenderViewPs`)가 추적 해상도 텍스처 둘(휘도·투과율 RGBA16Float, 깊이 R32Float)에 쓴다. VF5의 voxel화 PS와 같은 Volume 머티리얼을 다른 타입으로 컴파일한다. 개정 418에서 CS를 PS로 바꿨다: Rocks 머티리얼 원문은 픽셀 문맥에서 하드웨어 미분 샘플을 내고 compute 단계 머티리얼 문맥이 없다. UE도 PS 경로를 두고 거기서 강제 mip(`USE_FORCE_TEXTURE_MIP`)으로 루프 안 평가를 한다(44.5b절).
- **볼륨 렌더 타깃.** 첫 단계는 Mode 1(1/2 해상도 추적 + 업샘플)이다. 시간 재구성(Mode 0·2)은 다음 단계다. 합성은 투명 앞(UE `ComposeVolumetricRenderTargetOverScene` — 구름 앞 불투명 깊이 시험), 투명은 구름 뒤면 구름 위에 그린다(UE와 같다).
- **조명.** 대기 광원 두 개(directional — sky atmosphere 광원 번호)만 첫 단계에 넣는다. sky light는 SH(VF2r의 `SkyLightingShDiffuse`)다. local 광원(UE 기본 끔)·빈 공간 건너뛰기(UE 기본 끔)는 마지막 단계다.
- **그림자 맵·sky AO.** 각각 단계를 둔다. 그림자 맵은 볼륨 안개 directional 그림자(40.5b)와 표면 directional 그림자(26장)에 곱한다.
- **GLES.** PS 추적이라 형식 넷 공통이다(UE CS 경로는 두지 않는다 — 주의: UE 기본은 SM5에서 CS다).

### 44.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| VC1 | 데이터: 컴포넌트·actor·렌더 데이터·장면 단일 값·CVar, CPU 기하(행성·층 교차, 추적 구간)와 CPU 참조(상수 밀도 층 하나 — 단일 산란·octave) | — |
| VC2 | 추적 PS(머티리얼 타입)·1/2 해상도 추적·업샘플 합성, 대기 광원·sky SH·volume 그림자 ray march, 장면 CL(형식 넷 — CPU 참조 대조) | VC1·VF5 |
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
- **렌더 데이터(`RenderVolumetricCloudDesc` — RenderData).** 위 값 그대로(km·선형 지면 albedo)와 머티리얼(`RenderMaterialId` — 없으면 null), `present`다. 장면 단일 값이다: `SceneChangeList`에 `volumetricCloudChanged`·`volumetricCloud`를 sky atmosphere 다음에 둔다. 렌더러는 장면 광원 표(`RenderLightTable`)에 함께 둔다(sky atmosphere와 같은 자리). 게임 lane 광원 읽기가 장면에서 가장 최근에 들어온 보이는 컴포넌트를 읽는다(UE R/VolumetricCloudRendering.cpp:598–630 — 장면에 하나, 개정 419).
- **CVar(UE 기본값 — 이 단계 몫).** `render.volumetric_cloud`(1), `.distance_to_sample_max_count`(15 km), `.sample_min_count`(2), `.sample_clamp_count`(int32 최대 — UE `SampleClampCount`), `.view_ray_sample_max_count`(768), `.reflection_ray_sample_max_count`(80), `.step_size_on_zero_conservative_density`(1)다. 렌더러 설정 `VolumetricCloudSettings`(`RendererDesc::volumetricCloud`, `VolumetricCloudSettingsFromCVars`)로 받는다(볼륨 안개와 같다). 나머지는 쓰는 단계가 더한다.
- **CPU 몫(`Renderer/VolumetricCloud.h`).**
  - `VolumetricCloudLayerOf(desc, 대기)`: 층 기하다(UE :1747–1768). 대기가 있으면 행성 중심·반지름은 대기 것(`planetCenterKm`·`bottomRadiusKm` — 구름 `planetRadius`는 쓰지 않는다), 없으면 중심 (0, 0, −행성 반지름) km(world 원점이 지면)·구름 행성 반지름이다. 바닥 반지름 = 행성 반지름 + 바닥 고도, 꼭대기 = 바닥 + 두께, 추적 거리 셋(시작 최대·시작 거리·최대)은 max(0, km × 1e5) cm다.
  - `ComputeVolumetricCloudTraceRange(층, 최대 거리 방식, 광선 시작 km, 광선 단위 방향, 깊이 시험, 깊이 버퍼 거리 cm)`: UE :529–712 그대로다(구 교차 → TMin·TMax, `TracingStartMaxDistance` 거르기, 깊이 앞이면 그리지 않음·뒤면 자름 — 깊이 시험은 UE `OpaqueIntersectionMode` ≥ 2, 최대 거리 방식, 시작 거리). 결과는 (그릴까, TMin cm, TMax cm)다.
  - `VolumetricCloudSampleCountMax(설정, desc, 반사 view)`: max(2, min(96 × view 배율, view 최대))다(UE `BaseViewRaySampleCount` 96 — 반사 view는 반사 배율·반사 최대).
  - `VolumetricCloudSampleCount(구간 cm, 설정, 최대)`: (평가 수, 추적 수)다. 평가 수 = max(최소, 최대 × saturate(구간 ÷ max(1, DistanceToSampleMaxCount × 1e5)))를 정수로 내린 값이고 step = 구간 ÷ 평가 수다. 추적 수 = min(평가 수, clamp 수)로 루프만 거기서 멈춘다 — clamp가 걸리면 구간 앞부분만 추적한다(UE :709–716, 개정 419).
  - `VolumetricCloudPhase(cosθ, g, g2, blend)`: UE 이중 HG(g·g2를 [−0.999, 0.999]로, blend를 [0, 1]로 자른다).
  - `VolumetricCloudOctaves(albedo, 소멸, MS 산란·소멸·위상 배율, octave 수, 기본 위상)`: octave i의 산란·소멸·위상이다(배율을 octave마다 곱하고 제곱한다 — UE :374–430).
  - CPU 참조 `EvaluateVolumetricCloudSlab`: 수평 무한 상수 밀도 층(곡률 무시 — 시험 기하) 하나를 지나는 한 광선의 (휘도, 투과율)을 셰이더와 같은 단계 적분(UE 에너지 보존 적분 — 40.1.1의 FinalIntegration 식)으로 계산한다. 광원 쪽 투과율은 층 꼭대기까지 해석 해(exp(−σ·거리))다. 발광은 모든 다중 산란 항에 더한다(UE :1384 — 항 조건 없음, 개정 419). 표본 위치는 TMin + (i + 0.5)·step이다. 주의: UE 주 view는 blue noise jitter(:796–805)이고 0.5는 반사 추적 값이다 — Rocks는 blue noise 시스템이 없어 VC2까지 0.5이고 jitter는 시간 재구성(VC3)과 함께 들인다.
- **시험.**
  - 단위(World): 기본값·setter 범위, actor 루트.
  - 단위(WorldIntegration): 읽기(km 그대로, albedo sRGB → 선형, 숨김이면 present 거짓).
  - 단위(Renderer): 층 기하(대기 있음·없음), 추적 구간(층 아래·안·위 카메라, 층 아래에서 위로·수평으로 보는 광선, 시작 최대 거리 넘김, 두 최대 거리 방식, 시작 거리, 깊이 버퍼 앞·자르기), 표본 수(최소·최대·배율·반사·clamp), 이중 HG(blend 0·1에서 단일 HG), octave(배율 제곱), 층 적분(octave 하나·상수 밀도 = 해석 해 단일 산란), 설정 CVar 기본값.
  - 개정 419(리뷰): 활성 구름은 가장 최근 것, 표본 수 평가·추적 분리, 발광 모든 항. 활성 구름이 바뀌었는데 새 구름 머티리얼이 적재 중이면 머티리얼 없이(null — 그리지 않음) 값을 먼저 보내고 적재 뒤 다시 보낸다(옛 머티리얼 사용자를 놓은 뒤에도 렌더러가 옛 id를 쥐지 않게).
  - 개정 416: UE 대조로 표본 수 최대(96 × 배율과 CVar 최대의 작은 값, 2 이상)와 층 중심(대기가 있으면 대기 행성)을 바로잡고 `sample_clamp_count`를 더했다.
- **VC1 구현 기록(개정 417).** 설계대로다.
  - 구름 머티리얼은 광원 함수 머티리얼과 같은 사용자 자리(`Light::material`·`ResolveLightMaterial`)로 잡는다. 적재 중이면 구름 값을 보내지 않고 `pendingLoads`에 센다. 장면에 구름이 둘 이상이면 Warning 한 번이고 먼저 들어온 것을 쓴다. 숨긴 구름은 장면에 들어가지 않는다(UE `ShouldComponentAddToScene`).
  - 렌더러 검사(`RenderLightTable::ValidateVolumetricCloud`)는 present일 때만 본다. 바닥 고도는 음수도 받는다(UE와 같다 — 범위는 UI뿐).
  - 배치 목록의 "VolumetricCloud" 항목이 이제 나타난다(빠진 항목 Info는 둘).
  - 시험: Renderer `VolumetricCloud` 7(층 기하·추적 구간·표본 수·이중 HG·octave·층 참조 — 해석 해 P/e와 상대 1e-6·검사·CVar), World 2, WorldIntegration 1, 배치 5 통과. 셰이더·백엔드 변경이 없어 장면 run은 VC2부터다.

#### 44.5b VC2 세부(개정 418)

근거(UE 5.8): R/VolumetricCloudRendering.cpp:820–880(PS 타입 — `SHADER_RENDERVIEW_PS`, `CLOUD_LAYER_PIXEL_SHADER`, `USE_FORCE_TEXTURE_MIP` 1), :1747–1800(공통 매개변수), :2340–2380(view 매개변수 — `OpaqueIntersectionMode` 2), :2870–2905(추적 좌표 → 깊이 좌표, Mode 1은 `HalfResolutionDepthCheckerboardMinMax`), S/VolumetricCloud.usf:520–1500(추적 루프 — 표본 위치 TMin + 0.5·StepT, 보수 밀도 건너뛰기, 그림자 ray march x² 분포 :1066–1148, 먼 sky light :723–740, 적분 :1356–1440, 출력 :1480–1520), S/Common.ush:166–420(강제 mip 샘플), S/DownsampleDepthPixelShader.usf:90–100(checkerboard min/max), R/VolumetricRenderTarget.cpp:20–75·999–1030(Mode 1 — 1/2 추적 + 업샘플, 합성 `UpsamplingMode` 4), E/Classes/Components/DirectionalLightComponent.h:241(`CloudScatteredLuminanceScale`).

- **강제 mip(MaterialSystem 셰이더 몫).** `Material/MaterialTexture.rsh`에 `MATERIAL_FORCE_TEXTURE_MIP`(기본 0 — UE `USE_FORCE_TEXTURE_MIP`)를 둔다. 1이면 `MaterialSample*`(암묵 미분)과 `…_Decal`은 `SampleLevel(0)`, 2D `…Bias`는 `SampleLevel(bias)`, 3D·Cube·배열 `…Bias`는 `SampleLevel(0)`이다(UE Common.ush와 같다 — ray cone LOD·전역 mip bias는 0, `Texture2DSample_Decal`은 `Texture2DSample`을 거친다 :484–492). Level·Grad·Gather는 그대로다. UE `DDX`·`DDY`는 0이다(:828–893): Rocks 번역은 `ddx`·`ddy`를 그대로 내므로 구름 추적 PS가 `ddx`·`ddy`·`ddx_fine`·`ddy_fine`·`ddx_coarse`·`ddy_coarse`·`fwidth`를 0 매크로로 정의한 뒤 머티리얼 원문을 include한다(개정 419). 구름 추적 PS가 1로 정의한다. 번역 결과는 바뀌지 않는다(셰이더 include만 — 다시 쿠킹).
- **머티리얼 타입.** `VolumetricCloudTracePixel`(머티리얼 셰이더·영역 전용, 정점 입력 축 없음). 거르기는 Volume 영역(VF5 voxel화와 같은 판정)이다. 주의: UE는 사용 플래그 `bUsedWithVolumetricCloud`로 더 거른다. Rocks 사용 대상(MaterialSystem 8.4절)은 정점 입력 이름 집합이라 pass 사용 대상이 없다 — Volume 머티리얼마다 PS 하나가 늘어난다. pass 사용 대상은 후속이다(19.10절 TODO 그대로). VS는 엔진 `FullscreenTriangleVertex`다. 파라미터는 View·SkyLight(SH)·`VolumetricCloud`(새 상수 slot)·`VolumetricCloudTrace`(1/2 깊이 텍스처)다. 머티리얼 공급은 view·volume(`MATERIAL_SUPPLY_VOLUME` — `MaterialPassCloudSample*`·`MaterialPassVolumeSampleConservativeDensity`)이고 primitive는 없다(구름은 인스턴스가 아니다 — local 위치 = world 위치, UE와 같다).
- **`VolumetricCloud` 상수(`VolumetricCloudConstants` — CPU `ComputeVolumetricCloudConstants`).** 층 중심(translated world km — 카메라 위치를 뺀다)·행성·바닥·꼭대기 반지름(km), 추적 거리 셋(cm), 최대 거리 방식, 표본 수 최소·최대·clamp, 거리 역수(1/cm), 그림자 표본 수 최대(`max(2, min(10 × 그림자 배율, 그림자 view 최대))` — UE `BaseShadowRaySampleCount` 10)·그림자 추적 거리(cm, ≥ 0.1 km), 멈춤 문턱, 지면 albedo, sky light 바닥 가시성(1 − 가림), 대기 광원 둘의 방향·조도(지면 투과율 뒤 — `AtmosphereLightIlluminanceOnGround`) × 광원 `cloudScatteredLuminanceScale`, 먼 sky light 휘도(아래), 추적 크기·1/2 깊이 좌표 배율, 보수 밀도 0 건너뛰기 표본 수다.
  - 새 CVar `render.volumetric_cloud.shadow.view_ray_sample_max_count`(80 — UE `Shadow.ViewRaySampleMaxCount`)와 `.enable_distant_sky_light_sampling`(1)·`.enable_atmospheric_lights_sampling`(1)이다(UE 기본).
  - 광원 속성: `DirectionalLightComponent::cloudScatteredLuminanceScale`(LinearColor 흰색 — UE)과 `RenderLightDesc::cloudScatteredLuminanceScale`을 더한다.
  - 먼 sky light(UE :723–740): 대기가 있으면 `ComputeSkyDistantLight`(UE `GetViewDistanceSkyLightColor` — 셰이더는 먼 하늘빛 LUT를 Load), 없고 sky light가 있으면 SH의 L0·L1 항만 방향 0으로 평가한 값(UE `GetSkySHDiffuseSimple(0)` — sky light 색을 곱하지 않는다: SH buffer에는 색이 들어 있지 않고 다른 쓰는 곳은 `SkyLightColor`를 따로 곱한다, 개정 421), 둘 다 없으면 0이다. 표본마다 saturate(바닥 가시성 + 층 안 정규 고도)를 곱한다(UE :952). 머티리얼이 AO를 덮으면(`MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION`) 그 대신 머티리얼 AO를 곱한다(UE :949). 먼 sky light는 다중 산란 항 0에만 더한다(UE :1374).
- **1/2 깊이(`VolumetricCloudDepthDownsamplePixel` — 엔진 PS).** 장면 깊이 2×2의 device Z 최소·최대를 checkerboard로 고른다(UE CBMINMAX: 대상 픽셀 (x, y)의 x 홀짝과 y 홀짝이 다르면 최대, 같으면 최소). R32Float, 크기 = ceil(view / 2)다.
- **추적 PS.** 추적 텍스처 크기 = ceil(view / 2)다(Mode 1). 픽셀마다 UE :529–716 그대로(VC1 CPU `ComputeVolumetricCloudTraceRange`와 같은 식 — 셰이더 `Fog/VolumetricCloudCommon.rsh`) 구간을 정하고 표본마다 머티리얼을 평가한다.
  - 매질은 UE `SampleExtinctionCoefficients`(subsurface color = 소멸 1/m)·albedo(base color)·발광(소멸·발광은 [0, 65000]으로 자른다 — UE :109–132, 개정 421: 구름 머티리얼은 흔히 음수 밀도를 낸다)과 `VolumetricAdvancedMaterialOutput`(위상 g·g2·blend, MS 산란·소멸·위상 배율, octave 수, 보수 밀도)다. 위상은 픽셀마다(PERPIXEL) 또는 표본마다(PERSAMPLE)다.
  - 광원 쪽 투과율은 volume 그림자 ray march다(UE `MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW` 경로 — 그림자 맵은 VC4가 들인 뒤 UE처럼 머티리얼이 ray march를 요청할 때만). 표본의 산란이 0보다 클 때만 한다(UE :956). N은 float이고 ShadowT = 1/N부터 1/N씩 ≤ 1.00001까지(N이 정수가 아니면 Δ 합이 1보다 작다), x² 분포(구간 [이전², ShadowT²], 위치는 jitter 0.5)다. 판정 순서는 보수 밀도 0이면 건너뜀(continue), 그다음 층 밖(정규 고도 ≤ 0 또는 ≥ 1)이면 멈춤(break)이다(UE :1106–1124). 투과율 = exp(−Σ σt,octave × Δ × 그림자 거리 m)다.
  - 적분·멈춤 문턱은 VC1 CPU와 같다. 층 밖 표본은 머티리얼을 보지 않고 건너뛴다(UE :872–880). 표본 위치는 TMin + (i + 0.5)·step이다(44.5a절 주의 — jitter는 VC3).
  - 출력 RT0 = (휘도 × 노출 전 배율, 회색 투과율 — 평균 투과율이 멈춤 문턱보다 작으면 0, UE :1704·1716). RT1(RG16Float — UE RGBA16Float의 xy) = (x 앞 깊이 km, y 추적에 쓴 깊이 버퍼 거리 km)다(UE :606·616·1731·1752). x는 회색 투과율 > 0.99면 TMax, 아니면 tAP(소멸이 있는 표본의 t를 min(투과율) 가중 평균 — UE :1226–1230)를 km로 바꾼 값이다. 층 교차가 없거나 시작 최대 거리를 넘어 일찍 끝나면 (0, 0, 0, 1)·(65504, 65504), 깊이 버퍼가 층보다 앞이라 일찍 끝나면 (0, 0, 0, 1)·(깊이 km, 깊이 km)다.
  - 대기 투과율 표본마다(`usePerSampleAtmosphericLightTransmittance`)·공중 원근·지면 기여·local 광원은 VC6·VC7이다(켜져 있으면 Warning 한 번 — 무시함을 알린다).
- **합성(`VolumetricCloudComposePixel` — 엔진 PS, 전체 해상도).** UE `UpsamplingMode` 4의 Mode 1 경로(S/VolumetricRenderTarget.usf `ComposeVolumetricRTOverScenePS` :976–1215, `MINMAXDEPTH_AVAILABLE` 0)다. 픽셀 거리(km) < 시작 거리면 버린다(clip). 이웃 텍셀 넷 = 픽셀/2 + (0,0)·(dx,0)·(dx,dy)·(0,dy)(dx·dy = 픽셀이 짝수면 −1, 홀수면 +1, 0 아래는 0)이다. 픽셀 거리를 넷의 y 최댓값으로 자르고, |픽셀 거리 − y|의 최댓값이 픽셀 거리 × 0.1보다 크면 가중치 1/(차 × 1000 + 1)(정규화)로 섞고, 아니면 bilinear(UV = (텍셀0 + 0.25 + (오프셋 × 0.5 + 0.5) × 0.5) ÷ 크기)다. 물 픽셀 경로는 없다(single layer water 구름 합성은 후속 — 주의: UE Forward 셰이딩은 모든 픽셀을 물 픽셀로 본다). 혼합은 장면 색 × 투과율 + 휘도(One·SrcAlpha — 출력 a = 투과율)다. 자리: height fog 뒤·물 pass 앞(두 경로 — UE DeferredShadingRenderer.cpp:3823 → 3859: 안개 다음에 구름을 합성하고, 구름 앞 공기의 안개는 추적 안에서 tAP로 적용한다 — 그 적용은 VC6, 개정 421). 투명은 그 뒤에 그린다.
- **조건.** 장면에 구름이 있고(present·`renderInMainPass`), `render.volumetric_cloud` 1, 머티리얼 Ready·Volume, view가 조명 view이며 반사·capture view가 아니면 그린다(반사·sky capture는 VC6). 아니면 기존 결과와 byte 같다(44.4 (a)).
- **CPU 참조(VC1 넓힘).** `EvaluateVolumetricCloudLayerReference(층, 광선, 설정, 매질, 광원)`: 구 층(정규 고도로 안팎), 구간·표본 수(평가·추적)는 VC1 함수, 그림자는 위 ray march와 같은 x² 분포, 상수 매질(층 안 상수 — 시험 머티리얼), 출력 RT0·RT1 부호화까지 셰이더와 같다. `EvaluateVolumetricCloudSlab`은 그대로 둔다.
- **MSAA view.** 합성은 1표본 장면 깊이를 읽는다. MSAA view는 VC2에서 구름을 그리지 않고 Warning 한 번이다(UE MSAA 합성 퍼뮤테이션은 후속).
- **직교 view(개정 421).** 추적은 카메라를 광선 원점으로 둔다. UE 직교 경로(픽셀마다 원점 :483–485, 층 안 먼 평면 자르기 :563–570, 먼 평면 앞만 깊이 시험 :625)는 VC6에서 들인다 — 그때까지 직교 view는 구름을 그리지 않고 Warning 한 번이다.
- **추적 대상 load(개정 421).** 두 추적 대상은 "구름 없음" 값((0, 0, 0, 1)·(65504, 65504))으로 Clear load 한다. 추적 묶기가 실패하면(Error 한 번) 합성이 정해지지 않은 값을 섞지 않고 장면을 그대로 둔다.
- **단계.**
  - VC2a: 강제 mip·타입 셋(추적·1/2 깊이·합성)·상수 slot·CPU 상수·CPU 층 참조·CVar 셋·광원 속성, 단위 시험(타입 수, 상수 배치, 층 참조 = VC1 slab과 수평 근사 대조, 그림자 x² 합 = 해석 해 근사).
  - VC2b: 렌더러 pass 셋(두 경로), Sandbox 시험 머티리얼 `M_CloudConstant`(Volume, 상수 소멸·albedo, octave 0, 위상 0)와 장면 CL — 구름 없음 run(기존과 같음), 위를 보는 카메라·태양 위·대기·sky light 없음 run에서 추적 텍스처 표본 픽셀을 CPU 층 참조와 대조, 합성 픽셀 = 배경 × T + L 대조, 깊이 앞 물체 픽셀은 구름 없음(형식 넷).
- **개정 421(VC2 리뷰).** 위 다섯(먼 sky light 색, 소멸·발광 자르기, 합성 자리, 직교 view, 추적 대상 load)을 바로잡고 장면 CL에 기운 run을 더한다: 카메라 pitch 60°·yaw 30°, 해 쪽 (0.6, −0.3, 0.74) 정규화. CPU 광선은 회전 기저(UE `FRotationMatrix` 축 — forward·right·up)와 tan(FOV/2)로 따로 만들어(clip 행렬을 거치지 않는다) 추적 좌표의 반 픽셀·Y 뒤집힘을 잡는다. 표본 텍셀은 16 간격 격자에서 상자(축 정렬 — 광선·상자 교차로 따로 판정)에 닿는 것을 뺀다. 위를 보는 run에는 상자 경계 띠 대조를 더한다: 띠 안 상자 픽셀은 구름 없는 run과 같고(깊이 가중이 하늘 텍셀을 사실상 0으로), 하늘 픽셀은 이웃 하늘 텍셀 휘도와 같다(bilinear였다면 상자 쪽 0이 섞인다).
  - 구현 결과: CPU 층 참조도 소멸·발광을 같이 자르고(단위 시험 — 음수 매질이면 휘도 0, 투과율은 안전 소멸만큼 1보다 조금 작다), 구름 없음 깊이·계수 상한은 공개 상수(`VolumetricCloudNoDepthKm`·`VolumetricCloudMaxCoefficient`)다. Renderer_ 135·RendererShaders 12 통과, 장면 CL(형식 넷, 새로 쿠킹): 위를 보는 run 값은 그대로(0.9785, T 0.0891), 경계 띠 상자 559·하늘 1520 픽셀, 기운 run 62 텍셀(휘도 0.9087–1.0186) 모두 맞고 네 형식 값이 같다.
- **VC2 구현 기록(개정 420).** 설계대로다. 다른 점과 덧붙인 것:
  - 시험 머티리얼은 새 `M_CloudConstant` 대신 VF5의 `M_VolumeConstant`(Volume, albedo 0.8/0.6/0.4, 소멸 0.002/m, 발광 0.002/0/0)를 쓴다 — 같은 상수 매질이라 쿠킹 대상이 늘지 않는다. 장면 CL은 위를 보는 카메라, 태양 위(대기 광원 0, 조도 3), 층 바닥 1 km·두께 1 km, 깊이 앞 물체로 카메라 위 0.5 km(층 아래)의 무조명 상자(반 크기 50 m)다. 대기·sky light는 없다.
  - 1/2 깊이·추적 RT1(RG16Float — 설계대로 UE RGBA16Float의 xy)·합성 세 pass는 엔진 PS 둘과 머티리얼 PS 하나(`MaterialGpu`가 Volume 머티리얼마다 추적 PS를 준비 — VF5 voxel화와 같은 자리)다. 추적 pass는 mesh pass 매개변수를 복사해 장면 깊이를 1/2 깊이로, 먼 하늘빛 LUT·sky 조도를 구름 view 값으로 바꾼다. 합성은 One·SrcAlpha, RGB만 쓴다.
  - 광선 방향은 near 점(device z 1)에서 구한다: reversed-Z의 far 점(z 0)은 w = 0이라 무한점이다.
  - 강제 mip의 Decal 샘플 mip 0(개정 419 설계)을 `MaterialTexture.rsh`에 넣었다(VC2a에서 빠졌던 것).
  - 구름 상수 slot이 아홉째라 공유 상수 slot 표 상한을 8 → 16으로 올렸다(RenderBase 개정 82).
  - `usePerSampleAtmosphericLightTransmittance`가 켜져 있으면 Warning 한 번이고 지면 투과율을 쓴다(VC6). 공중 원근·지면 기여·local 광원은 켜는 칸이 없어(UE는 대기가 있으면 늘 적용) VC6·VC7에서 들일 때까지 적용하지 않는다.
  - 구름 셰이더 형식이 없으면(타입 없음) Error 한 번, MSAA view는 Warning 한 번이고 구름을 그리지 않는다.
  - 시험: Renderer `VolumetricCloud` 10·Renderer_ 135·RendererShaders 12·RendererSettings 13·World 529·WorldIntegration 69·RenderBase 43 통과. 장면 CL(D3D12·D3D11·GL ES·Vulkan software, 새로 쿠킹): 추적 텍셀 여섯이 CPU 층 참조와 맞고(상대 2%·절대 2e-3·깊이 0.01 km), 합성 하늘 픽셀이 추적 텍셀과 맞고(상대 5%), 상자 안 픽셀이 구름 없음 run과 같고, 구름 없음 하늘은 검다 — 네 형식 모두 traced (0.9785, T 0.0891)·하늘 픽셀 15553, 기존 장면(R·LS·VV 등) 어긋남 0.

#### 44.5c VC3 세부(개정 422)

근거(UE 5.8): R/VolumetricRenderTarget.cpp:32–36(`r.VolumetricRenderTarget.Mode` 기본 0), :57–70(재투영 CVar), :140–175(축소 배수 — Mode 0은 재구성 1/2·추적은 그 1/2), :240–330(`Initialise` — ping-pong, `bHistoryValid = !cut && 직전 재구성 RT 있음`, `FrameId`·2×2 순서 {0, 2, 3, 1}), :615–645(`TracingCoordToZbufferCoordScaleBias`·`TracingCoordToFullResPixelCoordScaleBias`), :655–705(추적 view jitter), :790–945(재구성 pass), S/VolumetricRenderTarget.usf:92–248(안전 Load·Sample, `FixupDepthDataSafe`), :249–622(`ReconstructVolumetricRenderTargetPS` — `CLOUD_MIN_AND_MAX_DEPTH` 0 경로: Rocks 추적은 PS라 UE도 min·max 깊이를 쓰지 않는다), S/VolumetricCloud.usf:588–589(깊이 좌표), :796–805(blue noise jitter).

- **방식 CVar `render.volumetric_render_target.mode`(기본 0 — UE).** 0 = 1/4 추적 + 1/2 재구성(history) + 업샘플, 1 = 1/2 추적 + 업샘플(VC2 경로). 2·3(1/4 추적 전체 해상도 재구성·영화 방식)은 후속이다 — 2·3이면 Warning 한 번이고 0으로 그린다. `render.volumetric_render_target.min_distance_km_to_enable_reprojection`(0 — UE)과 `.reprojection_box_constraint`(0 — UE)를 더한다.
- **크기.** 재구성 크기 R = ceil(view / 2), 추적 크기 T = ceil(R / 2)(Mode 0). Mode 1은 R = view, T = ceil(view / 2)이다(VC2 그대로 — 재구성 pass 없음).
- **픽셀 오프셋(view마다).** history에 `frameId`(0–3)를 둔다. history가 없으면(첫 프레임·historyReset·크기 바뀜) 직전 값은 0이다. 이번 값 = (직전 + 1) mod 4, 오프셋 = 순서[이번](순서 {0, 2, 3, 1} → (n mod 2, n / 2)). Mode 1은 늘 (0, 0)이다.
- **추적 좌표(일반식 — 두 방식 공통).** 추적 픽셀 t(정수)의 광선은 장면 픽셀 위치 t·S + B를 지난다: S = 추적 배수 × 재구성 배수, B = (0.5 × 추적 배수 + 오프셋 + 0.5 − 재구성 배수 / 2) × 재구성 배수(UE 추적 view jitter와 같다 — Mode 0은 재구성 픽셀 2t + 오프셋의 중심, Mode 1은 S = 2·B = 1로 VC2와 같다). 1/2 깊이 좌표는 t·Z + 오프셋 × (Mode 0이면 1, 아니면 0)이고 Z = 재구성 배수 × 추적 배수 / 2다. 좌표는 1/2 깊이 크기 − 1로 자른다(UE :588–590 `SceneDepthTextureMinMaxCoord` — 1/2 크기가 홀수면 마지막 추적 texel의 오프셋 1 자리가 밖이다, 개정 424). 구름 상수 `cloudTraceMap`(S, B)·`cloudDepthMap`(Z, 오프셋)으로 넘긴다. 광선·깊이 복원 행렬은 TAA jitter를 뺀 clip → translated world(`cloudClipToTranslatedWorld` — UE 추적 view `HackRemoveTemporalAAProjectionJitter` 뒤 오프셋 jitter만, VolumetricRenderTarget.cpp:681–688, 개정 424)이고 재구성의 픽셀 거리도 같다. 재투영 `clipToPrevClip`도 jitter 없는 값이다.
- **jitter(UE :796–805).** 표본 시작 t = TMin + 잡음 × step이다. 잡음 = `BlueNoiseScalar(uint2((t + 0.5) × S), frame mod 8)`(RenderBase 11.6절 — UE `FullResPixelCoord`·`StateFrameIndexMod8`, frame은 view `frameIndex`). 반사·capture view는 0.5다(VC6). CPU 층 참조에 `jitter`(기본 0.5)를 더한다.
- **재구성(`VolumetricCloudReconstructPixel` — 엔진 PS, 크기 R).** 입력: 추적 색·깊이, 직전 재구성 색·깊이(history), 1/2 깊이(checkerboard — VC2와 같은 텍스처), View 상수(`clipToPrevClip`·`invDeviceZToWorldZTransform`). 출력: 재구성 색(RGBA16Float)·깊이(RG16Float — (앞 깊이 km, 깊이 버퍼 거리 km)). 식은 UE MINMAX 0 경로 그대로다.
  - history 없음: 추적 텍스처를 bilinear로 읽는다(UV = 화면 UV × 추적 UV 배율, 유효 UV 안으로 자르기 — UE `SafeSampleTracing*`).
  - history 있음: 새 표본 = (픽셀 mod 2 == 오프셋). 추적 앞 깊이(픽셀/2 Load)를 장치 Z로 바꿔(UE `ConvertToDeviceZ` — 앞 깊이를 view Z로 근사) `clipToPrevClip`로 직전 화면 UV를 구한다. 유효 = UV가 (0, 1) 안이고 앞 깊이 ≥ 재투영 최소 거리다. 새 표본이면 추적 texel Load, 유효하면 history bilinear(rgb × 노출 전 배율 보정 = 이번 ÷ 직전), 아니면 추적 bilinear다. history를 쓴 픽셀은 1/2 깊이(이 픽셀)로 픽셀 거리(km)를 구해 |거리 − history 깊이 버퍼 거리| > 거리 × 0.1이면 이웃 추적 texel 여덟 가운데 깊이 버퍼 거리가 가장 가까운 것을 쓴다(UE :530–549). 아니면 상자 제약(CVar — 이웃 여덟 + 새 표본의 색·깊이 AABB로 자르기, UE :551–577)이다. 결과가 유한하지 않으면 (0, 0, 0, 1)·(1000, 1000)이다. 깊이는 `FixupDepthDataSafe`(60000 km 넘으면 65504)를 새 표본에만 한다(UE MINMAX 0 경로의 안쪽 `HistoryDepthData`가 바깥 변수를 가려 history는 원값이다 — :477, 개정 424).
  - 주의(UE와 다른 점): UE는 픽셀 거리를 추적 해상도 view의 `SvPositionToTranslatedWorld(CenterSample)`로 구한다(근사) — Rocks는 재구성 픽셀 중심 NDC와 1/2 깊이로 구한다. 깊이 0(하늘)이면 UE는 무한 거리라 비교가 거짓이 된다 — Rocks는 장치 Z 0을 명시적으로 "이웃 찾기 안 함"으로 둔다(형식마다 inf 처리가 달라질 수 있어서). history 크기가 이번과 다르면 UE는 UV 배율로 읽지만 Rocks는 history 없음으로 둔다(동적 해상도 후속).
- **history(view마다 — VF3·LS1c와 같은 틀).** 재구성 색·깊이를 export하고 (view, 색, 깊이, 크기, frameId, 노출 전 배율) 항목을 둔다. 다음 프레임에 이어지고(historyReset 아님) handle이 Ready이며 크기가 같을 때만 쓴다. 장면·view가 빠지면 놓는다.
- **합성.** VC2 합성 PS 그대로(UpsamplingMode 4, 체적 텍스처 = Mode 0은 재구성 결과, Mode 1은 추적 결과 — 둘 다 크기 ceil(view / 2)).
- **추적 PS 바뀜.** 장면 픽셀 위치·1/2 깊이 좌표·jitter를 위 상수로 바꾼다. RT0·RT1 부호화는 그대로다.
- **시험.**
  - 단위(Renderer): 크기·오프셋 순서(첫 프레임 (0, 1)·(1, 1)·(1, 0)·(0, 0) 순환), 추적 좌표 S·B(두 방식), CPU 층 참조 jitter(0.5 = 기존 값, 0·1 끝값에서 표본 위치 이동), CVar 기본값.
  - 장면 CL(형식 넷): Mode 0, 정지 카메라로 프레임 다섯(첫 프레임은 historyReset). 마지막 프레임 재구성 결과의 표본 texel이 그 texel을 마지막으로 추적한 프레임(오프셋 순서로 정해진다)의 jitter(CPU 파란 잡음 표에서 같은 좌표·프레임으로 읽은 값)로 계산한 CPU 층 참조와 같다. 첫 프레임(history 없음) 재구성은 추적 bilinear다(화면 UV bilinear라 재구성 픽셀 중심이 추적 texel 중심과 맞지 않아 섞인다 — UE Mode 0과 같고 보정은 Mode 2에만 있다, :337–341, 개정 424). 위치에 민감한 대조로 상자 안 텍셀(장면 픽셀 넷의 광선이 모두 상자에 닿는 자리)은 (0, 0, 0, 1)·깊이 버퍼 거리 = 광선·상자 교차 거리(상대 2%)다(개정 424 — 추적 좌표가 한두 픽셀 어긋나면 상자 가장자리 텍셀이 하늘이 된다). 합성 하늘 픽셀 = 재구성 휘도, 상자 픽셀은 그대로(VC2 대조를 Mode 0 결과로). Mode 1 run(VC2 대조)도 그대로 둔다.
- **단계.** VC3a: 파란 잡음 표(RenderBase 11.6절 — 생성기·팩·셰이더 함수·시험). VC3b: Mode 0 재구성·history·jitter·CVar·장면 CL 시간 run.
- **개정 424(VC3 리뷰).** 파란 잡음 값: R8Unorm `Load`는 byte / 255라 `+ 0.5/256`만 하면 (byte + 0.5)/256이 아니고 255에서 1을 넘는다 — 셰이더는 `Load × 255/256 + 0.5/256`이다(RenderBase 11.6절 5항). 1/2 깊이 좌표 자르기, jitter 없는 광선 행렬, Fixup 범위·첫 프레임 문구, 상자 안 텍셀 대조를 위 항목에 반영했다. 같은 개정에 함께 적는다: 30장 RS7 표의 RS7e 행과 순서 문단은 Ignis 세션이 bake 스펙(Docs/Design/Ignis, 개정 2)에 맞춰 고쳤다(b11f46098 — RS7e 입력은 Ignis 9장 데이터·11장 런타임 계약, 렌더러 개정 요청 RQ-IG2–RQ-IG4는 RS7e 시작 때 반영).
- **VC3 구현 기록(개정 423).** 설계대로다. 다른 점과 덧붙인 것:
  - 파란 잡음 표(RenderBase 11.6절): SHA-256 `a0d9ba51…fdbe`, 저주파 고리 평균 power가 전체의 6.4e-5(백색 잡음 1.3), 8bit 값마다 64개. 내장 팩 텍스처는 13개가 됐다. 머티리얼 `ScalarBlueNoise`(21.6.1절)는 아직 0이다 — 메시 pass 공용 묶음에 넣는 것은 후속이다(지금은 구름 추적 pass만 `systemTextures.blueNoise`를 묶는다).
  - 합성 원본 크기는 새 칸 `cloudReconstructSize`(두 방식 모두 ceil(view / 2))다 — VC2 합성이 쓰던 `cloudTraceSize`는 Mode 0에서 1/4가 되므로 갈랐다. 1/2 깊이 pass도 이 크기다.
  - `Common/DeviceDepth.rsh`에 `ConvertToDeviceZ`(UE Common.ush:1354)를 더했다. 현재 → 직전 clip은 구름 상수 `cloudClipToPrevClip`(RenderViewResult 값)이다.
  - 시험이 재구성 결과를 읽도록 `RendererGpu::LatestVolumetricCloudHistory(장면, view)`를 둔다(그래프는 같은 텍스처를 두 번 export하지 못한다).
  - 장면 CL 대조는 모든 run에서 셰이더와 같은 파란 잡음 jitter(CPU 표·R2 이동·frame mod 8)를 쓴다. 표본은 층 하나를 8개 안팎(최대 96 × 거리 ÷ 15 km)으로 지나므로 jitter가 0·1 근처면 첫·끝 표본이 층 경계에서 0.3 m 안에 놓인다. GPU float 고도(6361 km 반지름의 오차 약 0.4 m)와 CPU double이 안팎을 다르게 판정해 표본 하나(투과율 약 27%)가 갈린다. 그래서 jitter ± 0.01에서도 맞춰 보고, 세 참조가 서로 다르면 "층 경계"로 세고 대조하지 않는다(대조 수의 2% 이하).
  - 시험: Renderer_ 136(배치·오프셋 순환·상수·jitter)·RendererShaders 12(형식 넷 컴파일)·RendererSettings 13·RenderBase 44(파란 잡음 표·팩) 통과. 장면 CL(형식 넷): 기존 대조(위·기운·경계 띠) 그대로 통과, 시간 run(Mode 0, 프레임 다섯) 재구성 1015 텍셀이 마지막으로 추적한 프레임의 CPU 참조와 맞고(층 경계 D3D12·D3D11·GL ES 1, Vulkan software 2) 마지막 프레임 번호 1, 합성 하늘 = 재구성 휘도. RenderUtility 팩 readback(파란 잡음 byte 대조) 통과.

#### 44.5d VC4 세부(개정 425)

근거(UE 5.8): R/VolumetricCloudRendering.cpp:168–223(그림자 맵 CVar)·:343–346(`ShouldRenderCloudShadowmap`)·:407–459(광원 값)·:1743–1912(공통 매개변수 — 그림자 맵 행렬·표본 수·시간 오프셋)·:1971–2221(생성·공간 필터·시간 필터·history)·:3184–3245(`SetupLightCloudTransmittanceParameters`·`LightMayCastCloudShadow`), S/VolumetricCloud.usf:288–289·1069–1077·1156–1164(구름 추적의 그림자 맵 경로)·:2064–2216(`MainPS` 그림자 맵 추적)·:2222–2351(`MainShadowFilterCS`)·:2404–2480(`MainShadowTemporalProcessCS`), S/VolumetricCloudCommon.ush:23–68(`CloudShadowUvToWorldSpace`·`CloudShadowWorldSpaceToUv`·`GetCloudVolumetricShadow`), S/DeferredLightPixelShaders.usf:187–206, S/VolumetricFog.usf:969–975·R/VolumetricFog.cpp:1668–1669·1905, S/SkyAtmosphere.usf:736–772·R/SkyAtmosphereRendering.cpp:1623–1885(`FSampleCloudShadow` — 하늘 ray march PS·sky-view LUT·공중 원근 volume), S/BasePassCommon.ush:64–69·S/BasePassVertexShader.usf:185–232(forward 반투명·물), E/Classes/Components/DirectionalLightComponent.h:186–240·E/Private/Components/DirectionalLightComponent.cpp:1071–1080·1184–1203(속성·기본값·편집 조건), Core/Public/Math/OrthoMatrix.h:64–72(`TReversedZOrthoMatrix`)·Matrix.inl:957–981(`TLookFromMatrix`).

VC4를 둘로 나눈다. **VC4a**는 그림자 맵을 만든다(데이터·CVar·CPU 행렬과 참조·추적 PS·공간 필터·시간 필터·history, 장면 CS — 맵 texel 대조). **VC4b**는 맵을 쓴다(구름 추적의 그림자 맵 경로·불투명 그림자를 구름에 받기·Deferred directional·볼륨 안개·대기·forward 반투명과 물, 장면 CS 적용 run).

- **광원 속성(`DirectionalLightComponent` — UE 이름·기본값·범위).** `castCloudShadows` 거짓, `cloudShadowStrength` 1(≥ 0), `cloudShadowOnAtmosphereStrength` 1(≥ 0), `cloudShadowOnSurfaceStrength` 1(≥ 0), `cloudShadowDepthBias` 0(km — UI −1–1), `cloudShadowExtent` 150(km, ≥ 1), `cloudShadowMapResolutionScale` 1(≥ 0.25), `cloudShadowRaySampleCountScale` 1(≥ 0.25), `castShadowsOnClouds` 거짓(불투명 그림자를 구름에 — VC4b). setter는 범위 밖을 거부한다(Rocks 규칙). `RenderLightDesc`에 같은 값을 더하고 `RenderLightReader`가 읽는다. 값은 대기 태양 광원(`IsAtmosphereSunLight`)일 때만 쓴다(UE 편집 조건 :1184–1203 — 대기 광원 번호 0·1만 그림자 맵을 갖는다). `castShadowsOnAtmosphere`(불투명 그림자를 대기에)는 RS-T13 그대로다.
- **CVar(UE 기본값).** `render.volumetric_cloud.shadow_map`(1), `.shadow_map.snap_length`(20 km), `.shadow_map.snap_to_pixel_grid`(1), `.shadow_map.ray_sample_max_count`(128), `.shadow_map.light_distance_override`(0 km — 0이면 쓰지 않음), `.shadow_map.ray_sample_horizon_multiplier`(2), `.shadow_map.max_resolution`(2048), `.shadow_map.spatial_filtering`(1 — 반복 수, [0, 4]로 자름), `.shadow_map.temporal_filtering.new_frame_weight`(1 — [0, 1]로 자름, 1이면 끔), `.shadow_map.temporal_filtering.light_rotation_cut_history`(10°)다. VC4b는 `render.volumetric_cloud.shadow.sample_atmospheric_light_shadowmap`(1)과 읽기 전용 `render.support_cloud_shadow_on_forward_lit_translucent`(0)·`render.water.single_layer_water.support_cloud_shadow`(0)을 더한다. `VolumetricCloudSettings`로 받고 RendererSettings 등록 목록에 넣는다. UE `ShadowMap.Debug`(ShaderPrint 사각형)는 두지 않는다 — ShaderPrint가 없다(GPU 진단 보류, 주의).
- **CPU 몫(`Renderer/VolumetricCloudShadow.h` — 새 헤더, 구름 헤더가 커서 나눈다).** 모든 기하는 double로 계산하고 셰이더에는 카메라 상대(translated world) 행렬만 보낸다(UE는 float 절대 좌표 — LWC TODO, 주의: 6360 km 반지름에서 float 절대 위치는 수십 cm 오차라 Rocks가 더 정확하다).
  - `VolumetricCloudShadowMapResolution(광원, 설정)` = min(int(512 × 해상도 배율)(버림), 최대 해상도)(UE :425–432).
  - `VolumetricCloudShadowMapOf(층, 광원 번호, 광원, 설정, 카메라 world cm, frame 번호)` → `VolumetricCloudShadowMap`(UE :1779–1895):
    - 광선 방향 d = 광원이 나아가는 단위 방향(광원 쪽 방향의 반대 — UE `GetDirection`, "light to surface").
    - 반경 R = extent × 1e5 cm, 광원 거리 L = override > 0이면 override × 1e5, 아니면 2R. far = 2L, far km = far × 1e−5.
    - 기준점: 행성 중심 C(km → cm)에서 카메라로 가는 단위 방향 n의 행성 표면 점 C + n × 행성 반지름이다. 성분마다 snap s = snap 길이 × 1e5로 floor((x + 0.5 s) ÷ s) × s 한다. 광원 위치 = 기준점 − d × L(snap 뒤 기준점 — UE :1850).
    - view 행렬은 UE `TLookAtMatrix(광원 위치, 기준점, up)`(Z = 정규화(기준점 − 광원 위치), X = 정규화(up × Z), Y = Z × X)이고 up은 |d · (0,0,1)| > 0.99면 (1,0,0), 아니면 (0,0,1)이다. 투영은 UE `TReversedZOrthoMatrix(2R, 2R, 1/far, 0)`이다 — x_clip = x ÷ 2R라 맵은 한 변 4R(기본 600 km)을 덮는다(UE와 같다, 주의), z_clip = 1 − z ÷ far(near 1·far 0).
    - pixel 격자 snap(설정 1일 때 — UE :1854–1880): world 원점의 clip xy를 h = 해상도 × 0.25로 round(c × h) ÷ h에 맞춘 차이만큼 clip 이동을 곱한다.
    - 결과: 해상도, 추적 해상도(시간 필터가 켜지면 해상도 >> 1, 아니면 해상도), 추적 배율·오프셋(시간 필터면 (2, 2, ox, oy) — frame 번호 mod 4가 1·2면 ox = 1, 1·3이면 oy = 1, UE :1797–1803, 아니면 (1, 1, 0, 0)), world → 광원 clip 행렬과 그 역, 광원 위치·방향·기준점(cm), far km, 표본 수다.
    - 표본 수 = max(4, min(16 × 표본 배율, 표본 최대)) × (1 + (지평 배수 − 1)·h), h = clamp(0.2 ÷ |n · (−d)|, 0, 1)(UE :1890–1895 — 지평선의 해는 표본을 늘린다).
    - 셰이더 행렬은 translated world → 광원 clip(world → clip 앞에 카메라 이동 — UE :1881 `TranslatedWorldToWorld`)이다.
  - CPU 참조 `EvaluateVolumetricCloudShadowTexel(층, 맵, 광원 번호, 상수 소멸 σ(1/m, 회색), 강도, 깊이 bias, texel)`: UE `MainPS` 그대로(아래 추적 PS 식 — 구 교차는 double). 결과는 (앞 깊이 km, 평균 소멸 1/m, 최대 광학 깊이)다.
  - `FilterVolumetricCloudShadowSpatial(texels)`(UE 2×2 축소 — 아래), `ApplyVolumetricCloudShadowTemporal(...)`(아래), `SampleVolumetricCloudShadow(맵 texel들, 크기, 행렬, far km, translated 위치)`(UE `GetCloudVolumetricShadow` — CPU bilinear, clamp 주소)를 둔다. VC4b 장면 대조는 이 셋으로 GPU와 같은 값을 예측한다.
- **추적 PS(`VolumetricCloudShadowPixel` — 머티리얼 셰이더 타입, Volume 영역, 정점 입력 축 없음).** 구름 추적 PS(44.5b)와 같은 Volume 머티리얼·같은 공급(view·volume)·강제 mip·미분 0 매크로로 컴파일한다(UE도 같은 MainPS 원문의 `SHADER_SHADOW_PS` 갈래). VS는 엔진 `FullscreenTriangleVertex`다. 대상은 추적 해상도 RGBA16Float다(UE R11G11B10F — GLES는 RG11B10 렌더 타깃을 보장하지 않고, 앞 깊이 km가 수백이라 R11 가수 6 bit는 km 단위로 뭉개진다: Rocks가 더 정확하다, 주의). 픽셀마다(UE :2100–2215):
  - uv = (SV 위치 × 추적 배율 + 오프셋) × 1 ÷ 해상도, near 평면 점 = 역행렬로 clip (uv × (2, −2) + (−1, 1), 1)을 옮긴 translated 위치다.
  - 층 꼭대기 구와 교차가 없으면 (far km, 0, 0)이다. 바닥 구와도 교차하면: 두 해가 모두 앞이면 가까운 쪽, 아니면 먼 쪽을 고르고, 바닥 두 해가 모두 앞이면 꼭대기는 max(0, min(꼭대기 두 해))로 바꾸고, 아니면(층 아래 안쪽에서 시작) (0, 0, 0)을 내고 끝낸다. TMin·TMax = 두 값의 작은·큰 값이다. 바닥과 교차가 없으면 꼭대기 두 해다. TMin·TMax는 max(0, ·) × 1e5 cm다.
  - 표본 N(float)마다 t = 0.5부터 1씩 t < N까지(개수 = ceil(N − 0.5)), 표본 위치 = near 점 + d × (TMin + (TMax − TMin) × t ÷ N)이다. 보수 밀도(머티리얼에 있으면)가 0이면 건너뛴다. 매질 있음 = 소멸 성분 하나라도 > 0이다. 첫 매질 표본 거리(TMin 기준), 소멸 합, 매질 있는 표본 수, Σ 소멸 × Δ(m)를 모은다.
  - 출력 = (max(0, 앞 깊이 km + 깊이 bias), 강도 × 회색(소멸 합 ÷ max(1, 매질 표본 수)), 강도 × 회색(Σ 소멸 × Δ)), 회색 = 성분 평균이다. 앞 깊이 = 매질이 없으면 TMax km, 있으면 (TMin + 첫 매질 거리) km다. 강도 = `cloudShadowStrength`다. a는 0이다.
  - 표본마다 머티리얼 평가는 구름 추적과 같다(구름 표본 고도·층 정규 고도 — `MaterialPassCloudSample*`).
- **공간 필터(`VolumetricCloudShadowFilterCompute` — 엔진 CS, 8×8).** 입력 2×2를 출력 하나로 줄인다(크기 ÷ 2 — UE `DownscaleFactor` 0.5). 앞 깊이는 UE 식(합 S − 평균|dᵢ − S|)이다 — 깊이가 음수가 아니면 평균과 같다(S ≥ dᵢ라 S − (S − 평균)). 평균 소멸·최대 광학 깊이는 평균이다. 반복 수만큼 거듭한다(기본 1 — 맵 512면 결과 256). 반복 0이면 추적(또는 시간) 결과를 그대로 쓴다.
- **시간 필터(`VolumetricCloudShadowTemporalCompute` — 엔진 CS, 기본 끔).** 새 프레임 가중 < 1일 때다(UE "실험" — 기본 1로 꺼짐, 켤 수 있게 그대로 들인다). 출력은 전체 해상도다. 픽셀 c마다 추적 texel = c ÷ 배율, 이 프레임 담당 = 추적 texel × 배율 + 오프셋이다. history가 있으면 이 픽셀 uv를 현재 역행렬(clip z 0)로 world로, 직전 행렬로 직전 uv로 옮겨 직전 맵을 bilinear로 읽는다. 기준점이 움직였으면(제곱 거리 ≥ `KINDA_SMALL_NUMBER` 1e−4) 직전 앞 깊이를 (직전 광원 위치 + 직전 방향 × 깊이 − 현재 광원 위치) · 현재 방향으로 바꾼다. 담당 픽셀이면 직전 + 가중 × (현재 − 직전)이고 앞 깊이는 현재 값이다(UE :2470 — 깊이는 걸러지지 않는다), 아니면 직전 값이다. history가 없으면 추적 texel 값이다. 결과는 max(0, ·)다. 공간 필터는 시간 필터 뒤다(UE :2163).
  - history(view·광원 번호마다): 시간 결과 텍스처(전체 해상도), 행렬, 광원 방향·위치, 기준점이다. view cut·해상도 변경·광원 회전이 cut 각보다 크면(직전 방향 · 현재 방향 < cos(각)) 버린다. 시간 필터가 꺼지거나 맵을 만들지 않은 프레임은 history를 지운다(UE :2205–2208).
- **조건과 자리.** 장면에 구름이 있고 `render.volumetric_cloud` 1, 머티리얼 Ready·Volume, view가 조명 view이고(반사·capture view는 VC6), `shadow_map` > 0, 그 번호의 대기 광원이 있고 `castCloudShadows`·`cloudShadowStrength` > 0이면 그 광원의 맵을 만든다(UE :343–346 — `renderInMainPass`는 보지 않는다: UE도 구름을 주 pass에 그리지 않아도 그림자 맵은 만든다). view 그래프에서 불투명 조명·볼륨 안개·하늘 LUT보다 앞이다(UE `InitVolumetricCloudsForViews` — base pass 전). 맵 행렬은 view 자신의 카메라로 정한다(UE는 view family의 첫 view 카메라를 모든 view에 쓴다 — TODO 주석, Rocks는 view마다, 주의: view가 하나면 같다). 맵이 없으면 쓰는 쪽은 검정 시스템 텍스처·far 1·단위 행렬·강도 0이다(UE :3186–3193).
- **구름 추적의 그림자 맵 경로(VC4b, UE :288–289·1069–1077·1156–1164).** `MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW`가 정의되지 않으면 0이다(UE와 같다 — `VolumetricAdvancedOutput` 노드가 없는 머티리얼). 0이면 광원 i의 표본 투과율을 ray march 대신 맵에서 읽는다: 광학 깊이 OD = `GetCloudVolumetricShadow`의 값, 항 ms의 투과율 = exp(−OD × (ms = 0이면 1, 아니면 pow(MS 소멸 배율, ms)))다. 맵이 없으면 검정이라 OD 0·투과율 1이다(UE와 같다 — 노드 없는 구름은 광원 그림자 맵을 켜야 자기 그림자가 생긴다, 주의). 1이면 VC2 ray march 그대로다.
- **불투명 그림자를 구름에(VC4b, UE :1038–1058).** `sample_atmospheric_light_shadowmap` 1이고 광원 0의 `castShadowsOnClouds`면 구름 표본마다 광원 0의 directional 그림자(볼륨 안개 40.5b와 같은 그림자 frame·atlas 표본)를 모든 항의 광원 0 투과율에 곱한다(광원 0만 — UE와 같다).
- **표면(VC4b — UE :3184–3245).** 광원이 대기 광원 0(먼저)·1이고 맵이 있고 `cloudShadowOnSurfaceStrength` > 0이면 Deferred directional 조명 PS가 조명에 lerp(1, T, 표면 강도)를 곱한다. T = `GetCloudVolumetricShadow`(픽셀 translated 위치)다: uv·z = 행렬 변환, 표본 깊이 km = saturate(1 − z) × far km, OD = min(최대 광학 깊이, 평균 소멸 × max(0, 표본 깊이 − 앞 깊이) × 1000), T = saturate(exp(−OD))다(bilinear·clamp). Forward+ 불투명은 곱하지 않는다(UE desktop forward base pass도 불투명에는 구름 그림자를 쓰지 않는다 — `NEEDS_BASEPASS_CLOUD_SHADOW_INTERPOLATOR`는 반투명·물만, 주의: Forward+ view와 Deferred view가 구름 그림자에서 다르다). 읽기 전용 CVar가 1이면 forward 조명 반투명(UE `SUPPORT_CLOUD_SHADOW_ON_FORWARD_LIT_TRANSLUCENT`)과 single layer water(`SUPPORT_CLOUD_SHADOW_ON_SINGLE_LAYER_WATER`)가 대표 directional 광원의 T를 정점마다 구해 보간한다(UE :185–232). 반투명 조명 volume은 Rocks에 없다(주의).
- **볼륨 안개(VC4b — UE VolumetricFog.usf:969–975).** 대표 directional 광원이 대기 광원이고 맵이 있으면 cell 그림자에 lerp(1, T(cell translated 위치), 표면 강도)를 곱한다(UE도 표면 강도를 쓴다 :1905).
- **대기(VC4b — UE SkyAtmosphere.usf:736–772).** 맵이 있는 대기 광원 하나라도 `cloudShadowOnAtmosphereStrength` > 0이면(UE :1660) 하늘 ray march PS·sky-view LUT·공중 원근 volume이 표본마다 광원 i의 행성 그림자에 saturate(lerp(1, Tᵢ(표본 위치 → translated cm), 대기 강도ᵢ))를 곱한다. 다중 산란 항은 곱하지 않는다(UE 주석 — 단일 산란 뒤 확산광). CPU 대기 참조(`BuildSkyViewLut`·`BuildSkyAerialPerspectiveVolume`·`EvaluateSkyAtmospherePixel`)는 선택 인자로 구름 그림자 표본 함수를 받는다(없으면 지금과 byte 같다).
- **시험(VC4a).**
  - 단위(World): 광원 속성 기본값·setter 범위. 단위(WorldIntegration): 읽기.
  - 단위(Renderer): 해상도(배율·최대·버림), 행렬(up 규칙 둘, snap 위치, 맵 한 변 4R, z 식 near 1·far 0, pixel 격자 snap 뒤 world 원점의 clip이 격자에 놓임, override), 표본 수(지평 배수), 시간 오프셋 순환, texel 참조(층 위 광원·층 아래 안쪽 시작 0·꼭대기 교차 없음 far·bias·강도), 공간 필터(평균과 같음, 반복 수 자름), 시간 필터(가중·담당 아닌 픽셀 history·기준점 이동 깊이 재투영·회전 cut), 표본 함수(OD 상한·깊이 앞 0), 설정 CVar 기본값.
  - 장면 CS(형식 넷 — 장면 CL 장면에 광원 `castCloudShadows`): 공간 필터 전(추적)·뒤 맵을 readback해 texel마다 CPU 참조와 대조한다(앞 깊이는 RGBA16Float 반올림 안 — km 값의 상대 2⁻¹¹, 평균 소멸·최대 광학 깊이 상대 1%). 상수 밀도 층이라 매질 texel의 평균 소멸 = 강도 × σ다. 시간 run(가중 0.5, 프레임 다섯, 정지 카메라)은 CPU 시간 필터를 같은 순서로 돌린 값과 맞고 cut에서 버린다. 맵을 만들지 않는 run(광원 끔·강도 0·CVar 0)은 기존 결과와 byte 같다(44.4 (a)).
- **시험(VC4b).** 장면 CS 적용 run(형식 넷): 구름 아래 바닥(Deferred view)의 직접광이 맵 없는 run 대비 CPU 예측 lerp(1, T, 표면 강도)배다(강도 1·0.5). Forward+ view는 바뀌지 않는다. 볼륨 안개 directional 산란이 같은 비율로 준다. 하늘 픽셀(태양이 구름 뒤)이 CPU 대기 참조(구름 그림자 표본 함수 넣음)와 맞다. 노드 없는 머티리얼(그림자 맵 경로) 구름 추적이 CPU 참조(맵 OD로 광원 투과율)와 맞다. `castShadowsOnClouds`는 상자 그림자 속 구름 표본의 광원 0 산란이 0이다.
