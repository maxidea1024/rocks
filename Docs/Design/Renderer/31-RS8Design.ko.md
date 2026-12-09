# 렌더러(Renderer) 설계 — 31. RS8 설계(Forward+ MSAA)

[목차](README.ko.md)

## 31. RS8 설계 — Forward+ MSAA

17절 RS8 행(Forward+ MSAA 1·2·4, resolve — 계획 11.1절)의 구현 설계다. 이미 정한 규칙은 8.2절, RenderBase 11.2절 "MSAA resolve"(RQ16), RenderBase 결정 R17이다. 결정은 권장안으로 확정했고 구현 전 교차검증(중요 3·중간 4·사소 3)을 반영했다(개정 150). UE 5.8 원문 줄은 `R/` = `Engine/Source/Runtime/Renderer/Private/`, `SH/` = `Engine/Shaders/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`이다.

### 31.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 표본 수 | `r.MSAACount`(1·2·4·8)는 AA 방식이 MSAA이고 forward shading일 때만 쓴다. 먼저 플랫폼 최대 표본 수로 낮추고, 2·4·8이 아니면 Warning 뒤 1, RHI가 MSAA를 못 하면 Log 뒤 1이다 | `EN/Private/SceneUtils.cpp:183–236`, `R/SceneTextures.cpp:48–56` |
| 장면 텍스처 | SceneColor·SceneDepth는 표본 수 텍스처(Target)와 1표본 resolve 대상(Resolve) 짝이다. custom render pass만 1표본을 강제하고 scene capture family도 같은 표본 수를 따른다 | `R/SceneTextures.cpp:507–539`, `R/SceneRendering.cpp:4264–4269` |
| 깊이 resolve | forward는 prepass 뒤에 한 번 resolve한다(base pass 뒤·velocity 뒤 resolve는 Deferred 조건 — 읽기 전용 깊이가 아닌 base pass·forward 아님). 셰이더는 표본 수별 타입(2·4·8)이고 최댓값 표본(reversed-Z 전경)을 `SV_Depth`로 쓴다. 상태는 깊이 비교 Always·쓰기, 스텐실 Always·Zero | `R/DeferredShadingRenderer.cpp:2493–2503, 3062–3066, 3383–3387`, `R/SceneRendering.cpp:6424–6500` |
| velocity | MSAA면 depth pass에서 velocity를 쓰지 않는다. velocity 텍스처는 1표본이고 velocity pass는 resolve된 깊이를 붙인다 | `R/VelocityRendering.cpp:714, 821–826` |
| DBuffer | DBuffer decal은 늘 resolve된 깊이를 쓴다(MSAA 없음) | `R/CompositionLighting/PostProcessDeferredDecals.cpp:287–289` |
| base pass·Emissive decal | MSAA 대상(Target)에 그린다. 장면 색 decal은 표본 수 대상과 MSAA 깊이(DepthRead_StencilWrite)다 | `R/CompositionLighting/PostProcessDeferredDecals.cpp:195–214` |
| 하늘·안개 | forward의 안개는 base pass에서 한다("Fog must be done in the base pass for MSAA to work"). 하늘 pass는 `MSAA_SAMPLE_COUNT` 퍼뮤테이션(forward만 컴파일)으로 `Texture2DMS` 깊이를 `SV_SampleIndex` 표본마다 읽는다 | `R/FogRendering.cpp:960–965`, `R/SkyAtmosphereRendering.cpp:769, 829, 895–898, 1980–1984`, `SH/SkyAtmosphere.usf:119–120, 916–917, 962–963` |
| 반투명 | 장면 색 Target(MSAA)·깊이 Target에 그린다. 장면 깊이 읽기는 Resolve다 | `R/TranslucentRendering.cpp:1902–1911, 2062` |
| 굴절 | 누적 대상은 깊이와 같은 표본 수, 적용 PS는 `USE_MSAA` 퍼뮤테이션으로 `Texture2DMS`를 `SV_SampleIndex` 표본마다 읽는다 | `R/DistortionRendering.cpp:775–797, 884`, `SH/DistortApplyScreenPS.usf:32–40, 74–75` |
| 색 resolve | base pass 뒤(GBuffer 없는 경로)와 반투명 뒤 후처리 앞에 resolve한다. desktop은 HDR 휘도 가중 셰이더다 | `R/DeferredShadingRenderer.cpp:3146, 4204`, `SH/HdrCustomResolveShaders.usf:46–54, 90–144` |
| masked | 머티리얼이 `bUseAlphaToCoverage`이고 surface·masked면 forward PS가 `SV_Coverage`를 낸다. 표본 수 > 1이면 mask를 (mask − clip) ÷ (1 − clip)로 고쳐 고정 8 bit 표(8단계)로 coverage를 고르고 모두 0이면 버린다. 1이면 보통 clip이다. depth·base·velocity PS가 같다. 모바일은 하드웨어 alpha-to-coverage 블렌드 상태다 | `EN/Private/Materials/MaterialShared.cpp:2070–2073, 2895`, `SH/MaterialTemplate.ush:4600–4636`, `SH/BasePassPixelShader.usf:172, 994–996`, `SH/DepthOnlyPixelShader.usf:28–30, 93–94`, `SH/VelocityShader.usf:129`, `R/MobileBasePass.cpp:471` |

### 31.2 Rocks 결정

- **설정(결정 RS8-1).** Boot 설정 `render.msaa_count`(1·2·4, 기본 1 — 계획 11.1절 기본 성능 profile "Forward+ 1x + temporal")와 `MsaaCountSetting()`, `RendererGpuDesc::msaaSampleCount`(기본 1)다. UE처럼 렌더러 전체 값(UE `FSceneTexturesConfig::NumSamples`)이고 AA 방식과 따로 둔다(계획 11.1절 — MSAA × temporal 조합을 허용한다, UE는 MSAA를 AA 방식 하나로 둔다. 차이로 기록). 범위 밖 값은 CVar 범위가 막는다. 호스트 연결은 RS-T6 목록에 더한다(24.4절).
- **적용 view.** Forward+ 주 view만이다. Deferred view는 1표본이다(UE도 MSAA는 forward만 — 설정이 2 이상이고 Deferred view가 있으면 Info 한 번). capture face view(반사·sky)는 1표본이다. UE scene capture는 family 표본 수를 따르므로 차이다 — capture cube는 1표본 텍스처에 쓰고 mip 필터가 가장자리를 다시 거르며, face 여섯 장의 MSAA 비용이 크다(차이로 기록).
- **장치 지원.** 요청 수 이하 가운데, 쓰는 MSAA 형식(장면 색 `RendererSceneColorFormat`, 장면 깊이, velocity `RendererSceneVelocityFormat`, 굴절 `RendererDistortionFormat`) 모두가 `GetPixelFormatSampleCounts`에 가진 가장 큰 수를 쓴다. 요청보다 낮으면 Warning 한 번(요청 수·쓰는 수·막은 형식)이다. UE는 플랫폼 최대 표본 수로만 낮춘다 — Rocks는 형식 교집합으로 본다(개선).
- **표본 빈도 shading(교차검증 중요).** 표본별 PS(`SV_SampleIndex` — 31.4절)는 Vulkan `sampleRateShading` 기능이 필요하다(SPIR-V `SampleRateShading` capability). 지금 Vulkan 장치는 그 기능을 켜지 않고 `DeviceCaps`에 표시도 없다. `DeviceFeatures::sampleRateShading`을 더해 Vulkan은 물리 장치가 지원하면 켜고, D3D12·D3D11(SM 4.1+)·GLES 3.2(core `gl_SampleID`)·Metal은 참이다. 없는 장치는 MSAA 1표본 + Warning 한 번이다(하늘·안개·굴절을 표본별로 그릴 수 없다).
- **prepass.** MSAA Forward+ view는 늘 prepass다(UE forward는 늘 전체 prepass — 8.2절). `render.depth_prepass` 0이고 DBuffer도 꺼져 있으면 MSAA view만 prepass를 그리고 Open에서 Info 한 번이다.
- **velocity(RenderBase 11.2절 그대로).** velocity pass는 MSAA velocity 대상에 MSAA 깊이를 읽기 전용으로 붙여 그린다. 깊이·velocity를 한 pass에서 resolve한다(깊이 최댓값 표본, 같은 표본의 velocity, 같은 깊이면 번호가 작은 표본). UE는 1표본 velocity를 resolve된 깊이로 다시 그린다 — 가장자리 velocity가 깊이와 다른 표본에서 올 수 있다. Rocks는 깊이와 같은 표본으로 고정한다(차이로 기록, RenderBase 개정 15·16에서 정함).
- **깊이 두 갈래(교차검증 중간).** MSAA view의 깊이는 attachment(MSAA)와 SRV(1표본 resolve)가 다르다. 깊이를 attachment와 SRV에 함께 쓰는 입력 구조는 두 필드로 나눈다: `DecalStageInputs::depthTarget`(attachment — Emissive decal은 MSAA)·`depthRead`(SRV — 늘 resolve된 깊이), 하늘·안개 입력은 `depthRead`가 MSAA면 표본별 퍼뮤테이션, 굴절 누적의 `sceneDepth` SRV는 resolve된 깊이, 반투명 머티리얼의 장면 깊이도 resolve된 깊이다. 1표본 view는 두 필드가 같은 텍스처다.

### 31.3 pass 순서(MSAA Forward+ view)

| 순서 | pass | 대상·입력 | 1표본과 다른 점 |
|---|---|---|---|
| 1 | depth prepass P1 | MSAA 깊이(스텐실 포함) | 파이프라인 표본 수 |
| 2 | 깊이 resolve A | MSAA 깊이 SRV → 1표본 깊이(`SV_Depth`, 스텐실 0) | 새 pass(UE forward prepass 뒤 resolve와 같은 자리) |
| 3 | occlusion HZB(V3)·P2 culling | 1표본 깊이 | 입력만 resolve된 깊이로(HZB CS는 `Texture2D` 깊이를 읽는다 — 27.4절) |
| 4 | depth prepass P2 | MSAA 깊이 | 파이프라인 표본 수 |
| 5 | velocity | MSAA velocity(표지 clear) + MSAA 깊이(읽기 전용) | historyReset이면 없음(지금과 같다) |
| 6 | 깊이·velocity resolve B | MSAA 깊이·velocity SRV → 1표본 깊이 전체 다시 씀 + 1표본 velocity | 새 pass. velocity가 없으면 깊이만 |
| 7 | 최종 HZB·화면 AO·DBuffer decal | 1표본 깊이 | 입력만 resolve된 깊이로(DBuffer는 UE도 resolve 깊이) |
| 8 | base pass | MSAA 장면 색 + MSAA 깊이(Equal·스텐실 쓰기) | 파이프라인 표본 수, masked coverage(31.5절) |
| 9 | Emissive decal | MSAA 장면 색 + MSAA 깊이(`depthTarget` — 읽기·스텐실 시험), 깊이 SRV `depthRead` | 파이프라인 표본 수 |
| 10 | 하늘·안개 | MSAA 장면 색, MSAA 깊이 SRV(`Texture2DMS`) | 표본별 PS 퍼뮤테이션(31.4절) |
| 11 | 반투명 | MSAA 장면 색 + MSAA 깊이(읽기 전용), 머티리얼 장면 깊이 읽기는 resolve된 깊이 | 파이프라인 표본 수 |
| 12 | 굴절 누적·적용 | 누적: MSAA 굴절 대상, 장면 깊이 SRV는 resolve된 깊이. 적용: MSAA 장면 색, MSAA 굴절·장면 색 사본 | 누적 파이프라인 표본 수, 적용 PS 표본별 퍼뮤테이션 |
| 13 | 색 resolve | MSAA 장면 색 → 1표본 장면 색(휘도 가중 — 31.4절) | 새 pass. `RendererSceneOutput::sceneColor`는 resolve 결과다 |
| 14 | 후처리 사슬 | 1표본 장면 색·깊이·velocity | 바뀌지 않는다 |

- occlusion이 꺼진 프레임(P2 없음)은 resolve A를 건너뛰고 B만 한다.
- `RendererSceneOutput`은 1표본 결과(색·깊이·velocity)를 담고, 시험·진단용으로 MSAA 원본(`sceneColorMsaa`·`depthMsaa`·`velocityMsaa`)을 더한다(MSAA view만). D3D12·Vulkan은 MSAA 텍스처를 버퍼로 바로 복사할 수 없으므로 원본은 unpack pass(31.4절)로만 읽는다.
- UE는 GBuffer 없는 경로에서 base pass 뒤에도 색을 resolve하지만(`DSR:3146`) 그 뒤의 하늘·반투명이 다시 Target에 그리므로 Rocks는 마지막 한 번만 한다(base pass 뒤 1표본 색을 읽는 pass가 Rocks Forward+에 없다).
- 하늘·안개를 base pass로 옮기지 않는다(UE forward 안개는 base pass). Rocks Forward+ 안개는 RS5부터 전체 화면 pass이고 두 경로가 같은 pass다. MSAA에서는 UE 하늘과 같은 표본별 PS로 같은 결과를 낸다(차이로 기록). 표본별 PS는 전체 화면이 표본 빈도로 돌아 4x에서 PS가 픽셀마다 4번이다. RS8b에서 하늘·안개 pass 시간을 1표본과 재어 구현 기록에 적고, 크면 가장자리 픽셀(표본 깊이가 다른 픽셀 — stencil 표지)만 표본 빈도로 돌리고 내부는 픽셀 빈도로 나누는 두 pass 방식을 후속으로 둔다.

### 31.4 셰이더

- **resolve(`Utility/MsaaResolve.rsf`, EngineShaders SL10).** 전체 화면 삼각형 VS와 PS 셋, 표본 수 퍼뮤테이션 `MSAA_SAMPLE_COUNT` 2·4(UE `FResolveDepth2XPS`·`4XPS`처럼 고정 수 — 반복 상한이 상수):
  - `MsaaResolveColorPs`: 표본마다 `c / (1 + luma(c))`(Rec.601 0.299·0.587·0.114) 평균 뒤 `c / (1 − luma(c))`로 되돌린다. alpha는 단순 평균이다(RenderBase 11.2절, UE `HdrCustomResolveShaders.usf`).
  - `MsaaResolveDepthPs`: 깊이 최댓값 표본을 `SV_Depth`로 쓴다(velocity 없음 — resolve A, velocity 없는 view의 B).
  - `MsaaResolveDepthVelocityPs`: 같은 표본 규칙으로 깊이와 velocity(RT0)를 쓴다.
  - 상태: 깊이 비교 Always·쓰기, 스텐실 Always·Zero(UE `SR:6459`). 색 resolve는 깊이 없음.
- **unpack(`Utility/MsaaUnpack.rsf` — 진단·시험, 교차검증 중요).** MSAA 텍스처의 표본 i를 폭 N배 1표본 텍스처의 (x·N + i, y)로 옮기는 전체 화면 PS다(`Texture2DMS.Load`, 퍼뮤테이션 2·4, 색 float·깊이 float). 렌더러 진단 유틸리티 `AddMsaaUnpackPass`로 두고 self-test가 MSAA 원본을 이것으로 읽는다.
- **표본별 퍼뮤테이션.** 하늘 pass(`Sky/SkyAtmospherePass.rsf`), 안개(`Fog/HeightFogPass.rsf`), 굴절 적용(`Distortion/DistortionApply.rsf`)에 `MSAA_SAMPLE_COUNT` 1·2·4를 둔다. 2 이상이면 `SV_SampleIndex`를 받아 `Texture2DMS` 깊이(굴절은 굴절·장면 색 사본도)를 그 표본으로 읽는다(UE 하늘·굴절 그대로). 파이프라인 표본 수는 퍼뮤테이션과 같다. Emissive decal PS는 픽셀 빈도 그대로다(UE도 — 깊이 SRV는 resolve된 깊이).
- **GLES.** ESSL 대상이 `#version 320 es`라 `sampler2DMS`(3.1)·`gl_SampleID`·`gl_SampleMask`(3.2 core)가 언어에 있다. SPIR-V 바인딩은 multisample 텍스처를 처리하고 GLES backend는 `TEXTURE_2D_MULTISAMPLE`을 만든다. 남은 **미확인**: MSAA 깊이·스텐실 텍스처의 깊이 읽기(GLES는 MSAA에서 view 경로를 건너뛴다), SPIRV-Cross ESSL과 D3D11 FXC(HLSL 5.0) 경로의 `SV_SampleIndex`·`SV_Coverage` 변환. RS8a에 셰이더 컴파일 golden 시험(형식마다 resolve·unpack·표본별 PS)을 넣어 확인한다.

### 31.5 masked coverage

- UE desktop forward와 같은 셰이더 coverage다(하드웨어 alpha-to-coverage 블렌드 상태가 아니다 — 그것은 UE 모바일). 머티리얼 traits `alphaToCoverage`(이미 있다 — MaterialTraitsDesc)이고 surface·masked이며 모든 픽셀을 쓰지 않는 머티리얼만이다(UE `IsUsingAlphaToCoverage`).
- 머티리얼 생성 정의 `MATERIAL_USE_ALPHA_TO_COVERAGE`와 `MaterialMaskedCoverage(mask, clip, sampleCount)`(UE `GetDerivativeCoverageFromMask` 8 bit 표·`DiscardMaterialWithPixelCoverage` — 표본 수는 View 상수 `msaaSampleCount`)를 Forward+ depth·base·velocity PS가 쓴다. 표본 수 1이면 보통 clip이다. 표는 8 bit라 표본 수 N에서 보이는 표본은 `coverage & ((1 << N) − 1)`이다 — 2x에서 mask ≤ 0.25면 보이는 표본이 0인데 8 bit 값으로 clip하므로 버리지 않는다(UE 그대로, 결과는 덮음 0). 머티리얼 셰이더 계약(14절)과 머티리얼 시스템 스펙에 먼저 적는다.
- 시험 머티리얼: TestContent에 `alphaToCoverage` masked 머티리얼 하나를 더한다(재쿠킹).

### 31.6 tiled GPU·GLES(결정 R17 나머지)

- temporal이 없는 MSAA view에서 tiled GPU는 base pass attachment resolve(박스 평균)를 허용한다(RenderBase 결정 R17). 장치 tiled 표시(`DeviceCaps`)가 아직 없고 Rocks Forward+는 base pass 뒤에도 MSAA 대상에 그리는 pass(Emissive decal·하늘·안개·반투명·굴절)가 있어 attachment resolve 자리가 마지막 pass가 된다. 메모리 없는 attachment(RQ24)와 함께 RS8c에서 GLES 측정과 같이 정한다. RS8a·RS8b는 모든 장치에서 셰이더 resolve다.

### 31.7 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS8a | `render.msaa_count`·`RendererGpuDesc::msaaSampleCount`·장치 지원 판정(형식 교집합·`sampleRateShading`), Vulkan `sampleRateShading` 켜기, `Utility/MsaaResolve.rsf`·`Utility/MsaaUnpack.rsf`와 CPU 참조(`Renderer/MsaaResolve.h` — `ResolveMsaaColor`·`ResolveMsaaDepthVelocity`), 그래프 유틸리티 `AddMsaaResolvePasses`·`AddMsaaUnpackPass` | 단위: 휘도 가중 식, 깊이 최댓값·같은 깊이 번호 규칙, velocity 같은 표본, 설정 기본·범위, 지원 판정(형식 표본 수 조합·표본 빈도 없음). 셰이더 golden: 형식마다 resolve·unpack·표본별 PS 컴파일. self-test: 표본별 PS(`SV_SampleIndex`로 표본마다 알려진 색·깊이·velocity — 가장자리처럼 섞인 값)로 MSAA 텍스처를 채워 unpack이 그 값 그대로(bit)이고, resolve 셋이 CPU 참조와 같음(깊이·velocity bit, 색 half 상대 1e-3), 표본 수 2·4, 여섯 장치 |
| RS8b | Forward+ MSAA view 그래프(31.3절), 깊이 두 갈래 입력, 표본별 하늘·안개·굴절 퍼뮤테이션, 파이프라인 키 표본 수, `RendererSceneOutput` MSAA 원본 | self-test 장면 E를 MSAA 4로 그린 실행: (a) 실제 장면의 MSAA 깊이·velocity·색을 unpack으로 읽어 모든 픽셀에서 resolve 결과가 CPU 참조와 같음(깊이·velocity bit, 색 허용치) (b) 표본 깊이가 서로 다른 가장자리 픽셀 수가 하한 이상(실측 기록) (c) 내부 픽셀(표본 깊이가 모두 같은 픽셀 — 표본으로 구분)은 1표본 실행과 색이 Forward+ 경로 허용 안 (d) 가장자리 픽셀 중 1표본 실행과 색이 다른 수가 하한 이상(AA가 일어남) (e) TAA 켠 MSAA view가 이력 경로를 거쳐 유한 (f) Deferred view는 1표본(Info) (g) 하늘·안개 pass 시간을 1표본과 재어 기록 |
| RS8c | masked coverage(머티리얼 정의·depth·base·velocity PS), TestContent 시험 머티리얼, GLES 측정과 tiled attachment resolve·메모리 없는 attachment 결정 | coverage 표 단위 시험(mask → `(1 << N) − 1`로 가린 bit 수, N = 1·2·4), self-test masked 판 가장자리의 coverage 단계(1표본 clip과 다름), GLES MSAA 장면 실행 |

- 시험 장면은 큐브 그대로다(사용자 지시). 사람 확인은 마지막에 한꺼번에다.
