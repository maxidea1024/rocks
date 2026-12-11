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

### 31.8 RS8a 구현 기록

- **RS8a1(설정·판정·CPU 참조).** `render.msaa_count`(Boot, 범위 1–4에 검증 — 1·2·4만, 사유 "MSAA sample count must be 1, 2 or 4")·`MsaaCountSetting()`·`RendererGpuDesc::msaaSampleCount`다. `Renderer/MsaaResolve.h`:
  - `ChooseMsaaSampleCount(requested, formats, sampleRateShading)` — 요청 이하 가운데 모든 형식의 표본 수 bit에 있는 가장 큰 수, 막은 첫 형식(`limitingFormat`), 표본 빈도 없음이면 1(`sampleRateShadingMissing`). 장치 없이 시험한다.
  - `SelectMsaaSampleCount(device, sceneDepthFormat, requested)` — 장면 색·깊이·velocity·굴절 형식의 `GetPixelFormatSampleCounts`로 위를 부르고, 낮추면 Warning(요청 수·쓰는 수·막은 형식 또는 표본 빈도 없음), 잘못된 요청은 Error 뒤 1이다.
  - `ResolveMsaaColor`(휘도 가중, alpha 단순 평균)·`ResolveMsaaDepthVelocity`(깊이 최댓값 `>` 비교 — 같으면 번호가 작은 표본, 같은 표본의 velocity, 개수가 다르면 velocity 0)다.
  - `DeviceFeatures::sampleRateShading` — D3D11·D3D12·GLES·Metal 참, Vulkan은 물리 장치가 지원하면 켜고 참이다.
- **RS8a2(셰이더·그래프·self-test).**
  - 셰이더 타입: `MsaaResolveColorPixel`·`MsaaResolveDepthPixel`·`MsaaResolveDepthVelocityPixel`(`Utility/MsaaResolve.rsf`)과 `MsaaUnpackColorPixel`·`MsaaUnpackDepthPixel`(`Utility/MsaaUnpack.rsf`)이다. 31.4절의 `…Ps` 이름은 엔진 PS 이름 규칙(`…Pixel`)으로 바꿨다. 퍼뮤테이션 `MSAA_SAMPLE_COUNT`는 SparseInt {4, 2}(번호 4 → 1, 2 → 0 — `MsaaSampleCountPermutation`)다.
  - 깊이 resolve의 스텐실은 Always·Zero 파이프라인 대신 대상 clear 0이 남는 것으로 같은 결과를 낸다(깊이는 Always·쓰기). 원본이 빈 갈래(색·velocity)는 pass를 넣지 않는다. 입력 계약 위반(표본 수·사각형·빠진 대상·열지 않은 집합)은 원인을 Error로 남기고 `InvalidArgument`다. 퍼뮤테이션 번호는 `MsaaShaderSampleCounts` 배열에서 유도한다. velocity 대상은 표지 clear(`RendererVelocityNotWrittenMarker`) 뒤 rect만 쓴다.
  - unpack은 MSAA 텍스처를 폭 N배 1표본 텍스처로 옮기고 깊이는 `R32Float`로 낸다. 좌표 나눗셈은 uint다(FXC가 부호 있는 정수 `/`·`%`를 경고 X3556으로 내고 엔진 셰이더는 경고를 오류로 한다).
  - **표본 빈도 PS는 셰이더 시스템 런타임 확인 기능 `sampleRateShading`이다**(ShaderSystem 개정 77). 바인딩 규칙이 PS 입력 `SV_SampleIndex`를 막고 있어 self-test 패턴 PS가 컴파일되지 않았다. 셰이더 타입이 기능을 요구하고 셰이더 집합이 `DeviceFeatures::sampleRateShading`으로 장치를 확인한다. **RS8b 주의**: 요구 기능은 타입 단위라 하늘·안개·굴절 적용의 표본별 퍼뮤테이션은 같은 타입의 퍼뮤테이션이 아니라 기능을 요구하는 별도 MSAA 타입이어야 한다(1표본 타입이 기능 없는 장치에서 막히지 않게).
  - 셰이더 golden: `EngineShaders_CompileMatrix`가 모든 형식(Metal은 Windows에서 제외)에서 resolve 셋·unpack 둘을 퍼뮤테이션 둘로 컴파일한다. 31.4절 미확인 가운데 FXC·SPIRV-Cross ESSL의 `SV_SampleIndex` 변환은 컴파일로 확인했다(GLES MSAA 깊이 읽기 실행은 아래 self-test 결과).
  - self-test(Sandbox `MsaaResolveSelfTest`, 렌더러 묶음): 16×8 MSAA 텍스처(색 `RendererSceneColorFormat`·velocity·장면 깊이)를 표본 빈도 패턴 PS로 채운다. 픽셀 종류 넷 — 모든 표본 같음, 짝·홀 표본 깊이 다름, 표본마다 깊이 다름, 표본 0·1이 같은 최댓값 깊이(2x에도 — 번호 규칙, velocity가 표본마다 달라 고른 표본이 드러남). rect (2,1) 크기 12×6만 resolve하고, unpack 셋과 resolve된 깊이의 색 사본을 내보내 읽는다. 단언: unpack이 패턴 그대로(색·velocity bit, D24 깊이는 1/16777215 안), resolve 깊이·velocity가 CPU 참조와 bit, 색은 상대 1e-3, rect 밖은 clear 값, 섞인 픽셀과 같은 최댓값 깊이를 velocity가 다른 표본 둘 이상이 가진 픽셀(펼친 표본으로 셈)이 있음, 4x가 돌았으면 `SelectMsaaSampleCount(4)`가 4. 표본 수 2·4, 장치가 형식·표본 빈도를 못 하면 사유를 찍고 건너뛴다.
  - 결과(2026-12-10): D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·OpenGL ES on GL core·Vulkan은 2x·4x 모두, Vulkan software(lavapipe)는 4x만(`RGBA16Float` 2표본 미지원 — 사유 출력 뒤 건너뜀) PASS다. unpack·깊이·velocity 불일치 0, 색 최대 상대 오차 9.19e-4(D3D12)·9.09e-4(그 밖 4x), rect 밖 0, 섞인 픽셀 96·같은 깊이 픽셀 32(2x)·64(4x), 모든 장치 `SelectMsaaSampleCount(4)` = 4(표본 빈도 있음). GLES MSAA 깊이 SRV 읽기(31.4절 미확인)도 이 실행으로 확인했다. 엔진 셰이더 타입이 늘어 TestContent 재쿠킹(`asset-cook --engine`·`--project=Programs/Sandbox/TestContent`)이 필요했다(옛 쿠킹은 `TypeSetMismatch`).

### 31.9 RS8b 구현 나눔

RS8a 구현에서 정한 것(31.8절 — 표본 빈도 PS는 타입 단위 기능)에 맞춰 RS8b를 셋으로 나눈다.

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS8b1 | 표본별 셰이더 타입과 GPU 함수의 표본 수 입력(그래프 연결 없음) | 등록 단위 시험(타입·퍼뮤테이션 2·4·요구 기능), `EngineShaders_CompileMatrix` 모든 형식 |
| RS8b2 | 렌더러 그래프 — 표본 수 판정·MSAA 장면 텍스처·resolve A·B·색 resolve·파이프라인 표본 수·깊이 두 갈래·`RendererSceneOutput` MSAA 원본 | 기존 self-test 그대로 PASS(1표본 기본은 결과가 같다), 단위 시험(판정 문맥) |
| RS8b3 | self-test 장면 E MSAA 4 실행(31.7절 (a)–(g)) | 31.7절 RS8b 완료 기준 |

- **파라미터 구조체(RS8b1).** 표본별 판마다 짝 구조체를 둔다: `HeightFogMsaaParameters`(`Texture2DMS<float> sceneDepth`), `SkyAtmospherePassMsaaParameters`(MSAA `sceneDepth` + LUT 넷 그대로), `DistortionApplyMsaaParameters`(`Texture2DMS` 굴절 누적·장면 색 사본). HLSL 이름은 1표본 판과 같아 셰이더 본문을 함께 쓰고, 원문은 `MSAA_SAMPLE_COUNT` 정의 여부로 생성 헤더를 고른다. 깊이를 따로 떼는 방식은 자원 지도가 pass마다 파라미터 구조체 하나라 지도·묶기를 둘로 늘려 택하지 않았다(1표본 판 레이아웃은 바뀌지 않는다).
- **타입(RS8b1).** `HeightFogMsaaPixel`·`SkyAtmosphereMsaaPixel`·`DistortionApplyMsaaPixel`이다. 원문은 1표본 타입과 같은 파일이고 PS 진입점이 `…MsaaPixel(svPosition, sampleIndex : SV_SampleIndex)`, 퍼뮤테이션 `MSAA_SAMPLE_COUNT` {4, 2}(RS8a resolve와 같은 번호), 요구 기능 `sampleRateShading`, 렌더 경로 Forward+만이다(Deferred view는 1표본 — 31.2절, Deferred만 쿠킹하면 열거에서 빠진다). 셰이더 본문은 깊이(굴절은 누적·사본) 읽기만 다르고 나머지는 1표본과 같은 함수다. 위치는 다음 항목처럼 픽셀 중심이다.
- **표본 위치(RS8b1).** 표본별 PS는 위치를 픽셀 중심(`floor(SV_Position) + 0.5`)으로 계산한다. 표본 빈도 실행의 `SV_Position`은 표본 위치이고 그 값이 backend마다 다를 수 있어서다. 모든 표본 깊이가 같은 픽셀은 1표본 판과 같은 값이 된다(31.7절 RS8b (c) 내부 픽셀 대조). UE 하늘·굴절은 표본 위치 `SVPos`를 그대로 쓴다(차이로 기록 — 표본 사이 화면 UV 차이는 픽셀 1 미만).
- **여는 도우미(RS8b1).** `Renderer/FullscreenPixelShader.h`의 `OpenSampledFullscreenPixelShaders`가 1표본 판과 표본별 판 둘의 항목·공유 상수 지도·자원 지도를 열고, `SampledFullscreenPixelShaders::For(sampleCount)`가 고른다. 표본별 판의 요구 기능이 장치에 없는지는 새 `ShaderSet::EntryFeaturesSupported`로 본다(없으면 비워 둔다 — 장치 셰이더 생성 전에 가린다).
- **MSAA 복사(RS8b1).** 굴절 적용은 장면 색 사본을 읽으므로 MSAA view에서는 MSAA 사본이 필요하다. 장치 `CopyTexture`는 MSAA를 받지 않았으므로(모든 backend `InvalidArgument`) 계약을 넓혀 표본 수가 같으면 표본마다 그대로 복사한다(RenderBase 개정 75, UE `RHICopyTexture`와 같다). 굴절 복사 pass는 실패를 버리지 않고 원인 Error를 남긴다. 시험은 Sandbox command self-test(표본 수가 다른 복사 거부)와 MSAA resolve self-test(색 MSAA 사본을 펼쳐 패턴 값과 bit 대조)다.
- **GPU 함수(RS8b1).** `HeightFogInputs`·`SkyAtmospherePassInputs`·`DistortionApplyInputs`에 `sampleCount`(기본 1)를 더한다. 2·4면 MSAA 타입 항목과 파이프라인 표본 수를 쓴다. 여는 함수는 MSAA 항목을 함께 열되 장치에 기능이 없으면(`Unsupported`) 그 항목만 비워 두고, 비어 있는데 2 이상을 요청하면 원인 Error 뒤 `Unsupported`다(조용히 1표본으로 그리지 않는다). 렌더러는 표본 수 판정에서 `sampleRateShading`을 요구하므로(RS8b2) 이 Error는 계약 위반에서만 난다.
- **표본 수 판정(RS8b2).** `RendererGpu::Open`은 요청이 2 이상이면 MSAA resolve 항목을 연다(`OpenMsaaResolve` — 실패는 기억만 한다). 장면 깊이 형식은 장치가 있는 첫 `AddScenePasses`가 고르므로(`PrepareSceneDepth`), 그 직후 한 번 `SelectMsaaSampleCount(device, sceneDepthFormat, desc.msaaSampleCount)`로 렌더러 표본 수를 정한다(Open은 장치를 받지 않는다 — 판정 시점을 깊이 형식 선택 뒤로 옮김). 2 이상인데 MSAA resolve 항목이나 하늘·안개·굴절 표본별 판(`For(n)`)이 없으면 1과 Warning 한 번이다. 정한 수가 2 이상이고 `render.depth_prepass`가 꺼져 있으면 Info 한 번(MSAA Forward+ view는 prepass를 그린다)이다.
- **view 표본 수(RS8b2).** `RendererViewMsaaSampleCount(rendererSamples, deferred, captureFace, drawsMaterials)`(Renderer/MsaaResolve.h)다: Forward+ 주 view이고 머티리얼 pass를 그리면 렌더러 표본 수, Deferred view·capture face view(sky·반사)·머티리얼 pass 없는 view는 1이다. 렌더러 수가 2 이상인데 Deferred view를 만나면 Info 한 번이다. view 표본 수가 2 이상이면 그 view는 prepass를 그린다.
- **깊이 짝(RS8b2).** MSAA view는 `SceneDepthMsaa`(attachment)와 `SceneDepth`(1표본 resolve 결과 — SRV·HZB·출력)를 만든다. 1표본 view는 `SceneDepth` 하나가 둘을 겸한다. resolve A(occlusion이 있을 때 P1 뒤)와 resolve B(velocity 뒤 — velocity가 없으면 깊이만)가 `SceneDepth`를 쓴다. DBuffer decal은 1표본 DBuffer에 그리므로 resolve된 깊이를 attachment(읽기 전용)·SRV로 쓰고(UE도 resolve 깊이), Emissive decal은 MSAA 깊이 attachment와 resolve된 깊이 SRV다. resolve된 깊이의 스텐실은 0이다(decal 수신 bit는 MSAA 깊이에만 — 지금 1표본 스텐실을 읽는 소비자는 없다). 색 resolve 대상의 clear는 base pass와 같은 `RendererSceneColorClear`다(view 사각형 밖이 두 경로에서 같다).
- **RS8b3에 더한 것(RS8b2 리뷰).** 장치 draw가 파이프라인 표본 수와 pass attachment 표본 수를 대조한다(다르면 무시하고 `IgnoredDraws` — 다른 조건 위반과 같은 계약, D3D11은 지금 조용히 버린다). MSAA view의 resolve A 비용도 (g) 측정에 넣는다.
- **장면 E MSAA 실행(RS8b3).** `MaterialSceneSelfTest`가 기존 세 실행 뒤 같은 장치에서 장면 E를 렌더러 표본 수 1과 4로 한 번씩 그린다(`RunMsaaScene` — `RendererGpuDesc::msaaSampleCount`만 다르고 prepass는 켬). view는 셋이다: Forward+(AA 없음 — 대조), 같은 카메라의 Deferred, Forward+ TAA. 프레임은 아홉이다: 1에 장면 E 인스턴스·광원을 더하고, 2–4는 조명만, 5에 안개·대기·대기 광원을 더하고, 6–8은 안개·대기, 9에 결과를 export한다. 2–4·6–8은 프레임 시간을 잰다. 기운 cube는 프레임마다 2 cm 움직여(두 실행 같은 값) velocity를 쓰고 TAA 이력을 바꾼다. 투명·굴절 판은 넣지 않는다(깊이를 쓰지 않는 판 가장자리는 깊이로 가장자리를 가리지 못해 (c)에 걸린다 — 그 경로는 RS8b2 그래프 시험과 마지막 사람 확인 몫이다).
  - 읽는 것: Forward+ view의 1표본 결과(장면 색·깊이 plane 0·velocity), MSAA 원본 셋의 unpack(색·velocity·깊이 `R32Float`), Deferred view의 표본 수, TAA view의 새 history(렌더러가 다음 프레임용으로 이미 export하므로 복사 pass 사본을 export한다). 건너뛰는 것은 장치 한계뿐이다: 장치가 4를 받지 않거나(실행 안에서 `SelectMsaaSampleCount`로 따로 잰다) `D32FloatS8Uint`를 깊이 attachment·SRV로 받지 않으면 사유를 출력하고 건너뛴다. 장치가 받는데 Forward+ view 표본 수가 4가 아니거나 장면 깊이가 `D32FloatS8Uint`가 아니면 실패다(렌더러가 셰이더 항목이 빠져 Warning 뒤 1표본으로 그리는 회귀를 잡는다 — 리뷰 반영).
  - 내부·가장자리 판정: 표본 깊이를 view z(reversed-Z — z = near / d, d = 0은 하늘)로 바꿔 픽셀 안 최대·최소 비가 1% 이하이고 표본 색끼리도 경로 허용 안이면 내부, 비가 10% 이상이거나 하늘과 표면이 섞이면 가장자리다. 비가 1% 이하인데 표본 색이 갈리는 픽셀은 모서리(crease — cube 두 면이 만나 깊이는 이어지고 법선이 다르다, 4표본은 두 면을 평균한다)로 따로 세고 상한만 본다. 사이는 어느 쪽에도 세지 않는다. 31.7절의 "표본 깊이가 모두 같은 픽셀"을 bit 같음으로 읽으면 기운 면(cube)은 표본마다 깊이가 달라 모든 픽셀이 가장자리가 되므로 이 비로 읽는다(cube 250 cm와 벽 500 cm 사이 비는 100%다).
  - 단언: (a) 모든 픽셀에서 resolve 깊이·velocity가 unpack 표본의 CPU 참조와 bit, 색은 상대 1e-3 (b) 가장자리 픽셀 수가 하한 이상이고 모서리 픽셀 수가 상한 이하 (c) 내부 픽셀은 1표본 실행과 Forward+ 경로 허용(8/255 또는 2% — `CheckLitScene`과 같다) 안 (d) 가장자리 픽셀 가운데 1표본 실행과 허용 밖으로 다른 수가 하한 이상 (e) TAA view 표본 수가 4이고 이전 history를 읽은 프레임이며 history 사본이 모두 유한 (f) Deferred view 표본 수 1·MSAA 원본 없음 (g) 기록만: 프레임 벽시계(그래프 실행부터 `WaitIdle`까지) 평균으로 조명만·안개·대기 프레임과 그 차이(하늘·안개 비용)를 1·4표본마다 출력하고, 4표본 − 1표본 조명만 차이를 MSAA 비용(resolve A·B·색 resolve 포함)으로 본다. pass 단위 GPU 시간(GpuTrace 구간)은 self-test가 trace를 읽는 경로가 없어 이번에 쓰지 않는다 — RS-T 항목으로 둔다. 하한 둘은 첫 실측의 절반으로 정하고 실측을 구현 기록에 적는다.
- **파이프라인(RS8b2).** 위치 전용 pass 키(`PipelineKey`)에 표본 수를 더하고, 머티리얼 묶음은 view 표본 수마다 파이프라인을 고른다(같은 프레임에 MSAA 주 view와 1표본 capture view가 있다 — 묶음에 표본 수별 파이프라인 둘).
- **그래프(RS8b2).** 31.3절 순서다. MSAA view는 장면 색·깊이·velocity·굴절 누적을 표본 수로 만들고 1표본 짝(깊이·velocity·장면 색)을 resolve 대상으로 둔다. 장면 깊이를 SRV로 읽는 단계(HZB·화면 AO·DBuffer decal·투명 머티리얼 장면 깊이·굴절 누적의 장면 깊이)는 1표본 짝을 읽는다. `DecalStageInputs`는 `depthTarget`(attachment)·`depthRead`(SRV)로 나눈다. 1표본 view는 두 짝이 같은 텍스처라 지금 그래프와 같다.
- **RS8b3 구현 기록.**
  - 코드: `Programs/Sandbox/Private/MaterialSceneMsaa.h·.cpp`(export·읽기·대조 `CheckMsaaScene`), `MaterialSceneSelfTest.cpp`의 `RunMsaaScene`(장면 E 머티리얼·인스턴스 채우기는 `FillMaterialAdds`·`FillSceneEAdds`로 떼어 기존 실행과 함께 쓴다). 장치 draw 표본 수 대조(RenderBase 개정 76)는 다섯 backend와 command self-test(4x pass에 1표본 파이프라인 draw 무시 1)다.
  - **TAA history 사본과 그래프 상태 합침(RenderBase 개정 77).** history 사본의 Copy pass가 TAA compute pass의 SRV 읽기 바로 뒤에 오자 그래프가 두 읽기를 한 상태 `SrvCompute|CopySource`로 합쳤다. Vulkan은 SRV를 묶을 때 SRV 전용이 아닌 상태를 `SrvCompute`로 좁히고(descriptor layout이 `SHADER_READ_ONLY_OPTIMAL`) 그래프 추적과 어긋나 tracked transition 오류, D3D12는 Copy의 암묵 전이가 합친 상태를 다시 좁혀 검증 오류를 냈다. 그래프는 이제 `CopySource`를 `CopySource`하고만 합친다(단위 시험 `RenderGraph_CopyReadsDoNotMergeWithShaderReads`). pass 안에서는 Copy pass만 `CopySource`를 선언하고 셰이더 읽기를 선언하지 못해 합친 상태가 생기지 않으므로 장치 계약은 바꾸지 않았다(리뷰 반영 — 처음 넣은 backend `CopyTexture`의 "합친 상태 유지" 분기는 닿는 길이 없어 되돌렸다).
  - **모서리 픽셀.** 첫 실행에서 내부 픽셀 41개가 (c)를 넘었다. 모두 cube 두 면이 만나는 줄이었다(깊이는 이어져 비가 1% 안, 4표본이 두 면 색을 평균). 결함이 아니라 판정 빈틈이라 내부 조건에 표본 색 균일을 더하고 모서리로 따로 센다(31.9절 위 항목).
  - 결과(2026-12-10, 장면 E 256×256): D3D12·D3D12 WARP·D3D11·D3D11 WARP·Vulkan·Vulkan software(lavapipe) 모두 PASS, 검증 오류 0. 모든 장치가 같다: resolve 깊이·velocity 불일치 0, 색 최대 상대 오차 약 9.7e-4, 가장자리 367(AA 286–287), 모서리 46, 내부 64634·불일치 0(허용 대비 최대 초과 −0.033). 하한은 실측 절반 183(가장자리)·143(AA), 모서리 상한은 실측 두 배 92다. OpenGL ES는 TestContent 쿠킹에 GLES 셰이더 형식이 없어 머티리얼 장면 전체가 돌지 않는다(기존 실행과 같음 — RS8c GLES 측정 몫).
  - (g) 프레임 벽시계(ms, 조명만 / 안개·대기, 1표본 → 4표본): D3D12 5.83/4.05 → 6.27/4.73, D3D12 WARP 15.01/29.85 → 17.37/37.55, D3D11 4.19/4.31 → 5.02/9.42, D3D11 WARP 13.80/16.49 → 14.84/23.17, Vulkan 8.66/9.58 → 10.00/10.45, lavapipe 96.87/40.27 → 66.32/38.94. MSAA 비용(4 − 1 조명만)은 하드웨어 0.44–1.34, WARP 1.04–2.36이다. 표본별 하늘·안개 비용은 software 장치에서 뚜렷하다(D3D12 WARP 안개·대기 증분 14.84 → 20.18, D3D11 WARP 2.69 → 8.33, D3D11 하드웨어 0.12 → 4.40). 하드웨어 D3D12·Vulkan은 벽시계 잡음 안이다. lavapipe는 첫 측정 프레임 잡음이 커서 비교하지 않는다.
  - 후속(RS-T22): pass 단위 GPU 시간(GpuTrace 구간)으로 (g)를 다시 재기 — 하늘·안개 표본별 판을 가장자리 픽셀만 표본 빈도로 돌리는 선택(UE는 표본별 전체)의 필요는 그 숫자로 정한다.

### 31.10 RS8c 설계

31.7절 RS8c 행(masked coverage, TestContent 시험 머티리얼, GLES 측정·tiled attachment resolve·메모리 없는 attachment 결정, GLES MSAA 장면 실행)의 구현 설계다.

**조사(2026-12-10).**

- UE 5.8 coverage(31.1절 masked 행): `MATERIALBLENDING_MASKED_USING_COVERAGE` = forward shading·masked·`SUPPORTS_PIXEL_COVERAGE`·`MATERIAL_USE_ALPHA_TO_COVERAGE`(`SH/MaterialTemplate.ush:4600`). `MATERIAL_USE_ALPHA_TO_COVERAGE`는 `bUseAlphaToCoverage`·영역 Surface·masked·모든 픽셀을 쓰지 않음이다(`EN/Private/Materials/MaterialShared.cpp:2070–2073`). `DiscardMaterialWithPixelCoverage`(`SH/MaterialTemplate.ush:4618–4636`)는 `NumSceneColorMSAASamples > 1`이면 mask를 (mask − clip) ÷ (1 − clip)로 고쳐 8 bit 표(> 0.010 → 0x08, > 0.125 → 0x18, > 0.250 → 0x19, > 0.375 → 0x39, > 0.500 → 0x3D, > 0.625 → 0x7D, > 0.750 → 0x7F, > 0.875 → 0xFF)로 coverage를 고르고 `clip(coverage − 0.5)`, 아니면 `clip(mask − clip)` 뒤 0xF다. depth PS(`SH/DepthOnlyPixelShader.usf:28–30, 93–94`)·base PS(`SH/BasePassPixelShader.usf:172, 994–996`)·velocity PS(`SH/VelocityShader.usf:129–130, 176–177`)가 `SV_Coverage`로 낸다. `SUPPORTS_PIXEL_COVERAGE`는 SM5 이상이고 GLSL이 아니다(`SH/Public/Platform.ush:594`).
- Rocks 지금 상태:
  - 머티리얼 traits `alphaToCoverage`(MaterialTraitsDesc, UE 이름 변환 `bUseAlphaToCoverage`)가 있지만 생성 원문에 닿지 않는다. 셰이더 traits 바이트(`MaterialShaderTraits` 버전 4)에는 없다 — 정의가 생성 원문에 들어가면 job 키(원문 hash)가 바뀌므로 traits 버전은 올리지 않는다(거르기에 쓰지 않는다).
  - masked 버림은 `MeshPassClipMask`(`BasePass/MeshPassCommon.rsh`) 하나이고 depth(`DepthPasses.rsf`)·Forward+ base(`ForwardOpaquePass.rsf`)·GBuffer·그림자 depth가 부른다.
  - velocity pass는 위치 전용이고 마스크·WPO·PDO section은 빠진다(결정 RB7, `RenderScene` `velocityExcluded`). 그래서 UE velocity PS의 coverage는 지금 대응할 pass가 없다 — 머티리얼 velocity pass(`Velocity` 머티리얼 pass, 14장 표)를 넣을 때 같은 함수를 쓴다.
  - View 상수(`ViewConstants`)는 `postVolumeUserFlags` 뒤 `forwardLightCounts`(uint4) 앞에 4 byte 빈칸이 있다.
  - GLES: Windows 미리보기 형식 `GLES31_PC`는 쿠킹하지 않는 개발 형식이다(ShaderSystem 2장, 셰이더 라이브러리 단계 거부). Development 셰이더 공급자(`DevelopmentShaderProvider`)가 엔진 라이브러리를 런타임에 만들지만 `Project` 라이브러리에는 머티리얼 묶음이 없다. 그래서 TestContent 머티리얼 셰이더가 GLES 장치에 없고 머티리얼 장면이 `[NOT RUN]`이다(RS8b3 결과의 GLES 빈칸).

**나눔.**

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS8c1 | masked coverage: 생성 정의 `MATERIAL_USE_ALPHA_TO_COVERAGE`, View `msaaSampleCount`, depth·Forward+ base PS `SV_Coverage`, CPU 참조, 시험 머티리얼 `M_MaskedCoverage` | 단위(표 경계·표본 수별 bit·1표본 clip·정의 조건 golden), self-test(아래) 장치 다섯(GLES는 RS8c2) |
| RS8c2 | GLES 개발 머티리얼 셰이더: 미리보기 backend(`previewGraphicsBackends`)로 `GLES31_PC`를 쿠킹(아래 RS8c2 절), Sandbox 머티리얼 장면 GLES 실행, 장면 E MSAA·coverage 실행 GLES | GLES 두 장치에서 머티리얼 장면 기존 단언과 RS8b3·RS8c1 단언 PASS |
| RS8c3 | 결정 R17 나머지: tiled 장치 표시, base pass attachment resolve(temporal 없는 MSAA view), 메모리 없는 MSAA attachment | Android tiled 장치 측정 기록(셰이더 resolve 대 attachment resolve·메모리 없는 attachment), 결정 기록, 고른 방식의 self-test |

- RS8c2 소유: 셰이더 시스템 구현은 2026-11-23부터 렌더 세션이 이어 왔다(SH1–SH4·MS3 요구). 시작할 때 두 길을 비교해 고른다 — (가) Development 공급자가 `Project` 라이브러리에 머티리얼 묶음을 만든다(ShaderSystem 16.5절 묶음 원천), (나) TestContent만 미리보기 형식으로 쿠킹한다(셰이더 라이브러리 단계의 미리보기 형식 거부에 예외가 필요하다). 비교 결과와 고른 길은 아래 RS8c2 절이다((나)를 출시 backend와 나눈 미리보기 backend로).
- RS8c3 측정 장치: R17은 tiled GPU의 attachment resolve·메모리 없는 attachment 결정이라 데스크톱 GPU 위 Windows GLES 측정은 근거가 되지 않는다(셰이더 resolve 대 attachment resolve 차이가 반대로 나올 수 있다). 측정·결정은 Android tiled 장치(Android AP 단계)에서 하고 그때까지 RS8c3은 막힘(Android 장치)이다. PC GLES에서는 RS8c2의 기능 시험만 한다.

RS8c2·RS8c3의 상세 설계는 그 단계를 시작할 때 이 절에 더한다.

**RS8c1 masked coverage.**

- **정의.** 머티리얼 생성 원문에 `MATERIAL_USE_ALPHA_TO_COVERAGE`(0·1)를 더한다. 1은 traits `alphaToCoverage`이고 영역 Surface이고 블렌드 Masked일 때다(UE `IsUsingAlphaToCoverage` — "모든 픽셀을 쓰지 않음"은 masked면 늘 참이다, `MaterialShared.cpp:4886–4889`). MaterialSystem 생성 정의 표와 14장 머티리얼 셰이더 계약에 먼저 적는다. 셰이더 집합 id는 (생성 원문, layout 서명, traits 정규 byte)의 hash(`MaterialShaderSetIdOf`)라 `alphaToCoverage`만 다른 두 머티리얼도 id·묶음이 갈린다(traits에 넣지 않아도 충돌이 없다).
- **View 상수.** `ViewConstants::msaaSampleCount`(uint, offset 1452 — `postVolumeUserFlags` 뒤 4 byte 빈칸, 크기·다른 offset 그대로, UE `NumSceneColorMSAASamples`)다. uint 셋 뒤 슬롯이 uint만 가지므로 7.2절 5항(16 byte 슬롯 안에 float·uint 섞지 않음)을 지킨다. 렌더러가 view 표본 수(`RendererViewMsaaSampleCount` 결과)로 채운다. 그림자·capture face view는 1이다. 기본값 1. View 레이아웃 서명이 바뀌어 View를 쓰는 엔진·머티리얼 셰이더 job이 모두 다시 컴파일된다 — 지금 함께 넣을 다른 View 필드는 없다.
- **계약(14장).** View를 쓰는 mesh pass의 대상 attachment 표본 수는 그 View의 `msaaSampleCount`와 같다. 다르면 표 코드 가운데 bit 0이 없는 구간(4x에서 t ∈ (0.010, 0.250] — 0x8·0x18)의 픽셀이 1표본 대상에서 통째로 사라져 clip 결과와 달라진다. 지금 MSAA view의 mesh pass는 모두 MSAA 대상이다. 다른 표본 수의 대상에 그리는 후속 pass(hit proxy·외곽선·custom depth)는 1로 채운 View를 쓴다. 렌더러는 mesh pass를 기록할 때 대상 표본 수와 View 표본 수를 대조해 다르면 계약 위반으로 오류 로그를 남기고 pass를 실패시킨다.
- **셰이더 함수.** `MeshPassCommon.rsh`에 `uint MeshPassMaskedCoverage(MaterialInputs inputs)`(정의가 1일 때만)를 둔다: `View.msaaSampleCount > 1`이면 mask를 (mask − clip) ÷ (1 − clip)로 고쳐 위 표로 coverage를 고르고 `clip(coverage − 0.5)` 뒤 coverage, 아니면 `clip(mask − clip)` 뒤 `MeshPassFullCoverage`(0xF — UE 값)다. 표 경계와 bit는 이름 있는 상수(셰이더 `static const` 배열, C++ 같은 배열)다.
- **pass.** depth PS(`DepthPassPixel`)와 Forward+ base PS(`ForwardOpaquePass.rsf`)는 정의가 1이면 `out uint coverage : SV_Coverage`를 더하고 `MeshPassClipMask` 대신 `MeshPassMaskedCoverage`를 부른다. GBuffer(Deferred view는 1표본 — 31.2절)·그림자 depth(`ShadowDepthMaterial.rsf`)는 그대로 clip이다(UE도 forward만, 그림자는 clip). depth pass는 경로를 가리지 않는 pass라 Deferred view에서도 coverage를 내지만 표본 수 1이면 결과가 clip과 같다(UE 1표본 분기와 같다 — 장면 F (d)가 확인한다).
  - base pass도 늘 다시 계산한다. UE는 prepass에서만 masking하는 모드(`EARLY_Z_PASS_ONLY_MATERIAL_MASKING`, `BasePassPixelShader.usf:991`)가 있지만 Rocks에는 없다.
  - base pass도 UE처럼 `SV_Coverage`를 낸다. prepass 켬 base pass 깊이는 GreaterEqual(`DepthRead`)이고, early pass에서 깊이를 쓴 마스크 머티리얼만 Equal이다(결정 RB3, `RendererGpu.cpp` base pass 깊이 상태). Equal이면 덮이지 않은 표본(깊이 0)은 시험에서 떨어지지만, GreaterEqual로 그리는 경우(prepass 끔·early pass 깊이 없음)에는 coverage가 없으면 장면 색이 그 표본까지 덮는다. 어느 쪽이든 덮임이 depth pass와 같도록 늘 낸다. 지금 MSAA view는 prepass를 강제하고 masked는 늘 early pass라 base는 늘 Equal이다 — base coverage는 UE를 따른 방어이고 RB3 Equal 아래에서는 효과가 없다. 장면 F (b)는 색 표본 덮임이 깊이 표본 덮임과 같음(Equal 깊이와 coverage의 결과)을 확인할 뿐 base coverage만 따로 가려내지 못한다. early pass 없이 masked를 그리는 경로가 생기면 그때 직접 시험을 더한다. 교차검증 지적("Equal이 아니라 GreaterEqual")은 RB3 Equal을 빠뜨렸다 — 구현 때 바로잡았다.
  - PDO 머티리얼은 `SV_Depth`와 `SV_Coverage`를 함께 낸다(합법 — UE DepthOnly도 `OPTIONAL_OutDepthConservative`와 `OutCoverage`를 함께 낸다). PDO 깊이는 픽셀 빈도라 덮인 표본에 같은 값이 쓰인다(UE와 같다).
- **UE와 다른 점·같은 점.** UE `DiscardMaterialWithPixelCoverage`는 먼저 `ClipLODTransition`(dither LOD 전환)을 부른다. Rocks에는 dither LOD가 없어 지금은 같고, dither LOD를 넣을 때 이 함수 앞에도 넣는다. clip 1이면 (mask − clip) ÷ (1 − clip)이 0 나눗셈이다(셰이더·CPU 참조 모두) — UE도 `OpacityMaskClipValue`에 범위 제한이 없어 같다(`EN/Public/Materials/Material.h:536`).
- **backend.** `SV_Coverage` 출력은 D3D11 FXC(SM 4.1 이상)·DXC·SPIR-V(`SampleMask`)·ESSL 3.2(`gl_SampleMask`, core)·MSL(`[[sample_mask]]`)에 있다. UE는 GLSL을 빼지만(`SUPPORTS_PIXEL_COVERAGE`) Rocks GLES는 `#version 320 es` core라 넣는다(차이로 기록). 이 기능은 ES 3.2를 필수로 만든다(ES 3.1은 `OES_sample_variables` 확장) — 형식 이름은 `GLES31_*`이지만 실제 요구는 ES 3.2다(ShaderSystem 형식 정의와 같다). 컴파일 확인은 `EngineShaders_CompileMatrix`·머티리얼 쿠킹 golden이다. golden에 SPIRV-Cross 출력의 `gl_SampleMask[0] = int(...)`를 넣는다.
- **CPU 참조.** `Renderer/MsaaResolve.h`에 `MaskedCoverage(mask, clip, sampleCount)`(표본 bit `& ((1 << N) − 1)`까지, N = 1이면 clip 결과 0 또는 1)를 둔다. 단위 시험: 표 경계 여덟(경계 값과 바로 위), 표본 수 1·2·4의 보이는 bit(2x: {0, 1, 3}, 4x: {0, 0x8, 0x9, 0xD, 0xF} — 2x는 t ≤ 0.250이면 clip하지 않지만 보이는 표본이 0이다), 1표본 clip, clip 1에 가까운 값의 나눗셈(clip < 1만 — 머티리얼 clip 범위 검증 확인).
- **시험 머티리얼.** TestContent `M_MaskedCoverage`: Unlit, Masked, clip 0.3333(기본), `alphaToCoverage` 참, mask = `TextureCoordinate` U, emissive 상수 (1, 0.5, 0.25)(배경 장면 색 (0, 0, 0)과 휘도가 충분히 다르다 — (e)의 AA 판정)다. 재쿠킹한다.
- **self-test 장면 F(MaterialSceneSelfTest).**
  - 기하: 내장 Plane(한 변 100 cm, local X가 U — (−u,−v) 모서리 UV (0,1))을 Rotator(90, 0, 0)(앞면이 카메라, local X → world +Z)·배율 (8, 8, 1)로 카메라 앞 (300, 0, −60) cm에 둔다. 카메라는 장면 D와 같다(+X를 봄, 수평 화각 90°, 256 × 256 — 수직 화각도 90°). 그러면 view 안에서 평면이 world y ±300·z ±300을 덮고(평면은 y ±400, z −460…340 — 가장자리가 view 밖), U는 화면 행을 따라 바뀌고 한 행 안에서 일정하다. 행 j(위가 0)의 픽셀 중심 U는 0.575 + 0.375·(1 − (2j + 1) ÷ 256)이고 범위는 약 0.20…0.95다 — clip 0.3333(U)과 4x 마지막 경계 t = 0.875(U ≈ 0.9167)를 모두 view 안에 둔다. 평면은 카메라를 마주 보아 깊이가 일정하므로 원근 보정 보간이 선형이다.
  - 실행: Forward+ view와 같은 카메라의 Deferred view를 렌더러 표본 수 1·2·4로 그린다(AA 없음, prepass 켬, 배경은 장면 색 0·깊이 0). 2·4표본은 MSAA 색·깊이를 unpack으로 읽는다.
  - 기대값: 픽셀마다 픽셀 중심 광선의 CPU 교차 U(기존 CPU 참조 광선)로 기대 bit `MaskedCoverage(U, clip, N)`를 계산한다. 경계 픽셀은 U가 경계(U = clip + t_k·(1 − clip), 1표본은 U = clip) 한 행 U 간격 안에 드는 픽셀이다. 기하 전제를 먼저 단언한다: 모든 픽셀 중심 광선이 평면에 맞고, 기대 bit가 그 표본 수의 보이는 값(4x 다섯·2x 셋)을 모두 낸다.
  - (a) 2·4표본: 경계 밖 모든 픽셀의 깊이 표본 덮임 bit(표본 깊이 ≠ 0)가 기대 bit와 정확히 같고, 경계 픽셀도 그 표본 수의 허용 집합(4x {0, 0x8, 0x9, 0xD, 0xF}, 2x {0, 1, 3}) 안이다. 띠 위치를 해석적으로 단언하므로 표 미적용(모두 0xF)·띠 폭 오류·2x 덮임 시작(U = 0.5, t = 0.25)이 모두 잡힌다.
  - (b) 2·4표본: 모든 픽셀에서 색 표본 덮임(색이 배경과 다름)이 깊이 표본 덮임 bit와 같다(Equal 깊이와 base pass coverage의 결과).
  - (c) 1표본 Forward+: 경계 밖 픽셀의 덮임이 U ≥ clip과 같다(clip 결과, 경계는 ±1 행).
  - (d) Deferred view(렌더러 표본 수와 무관하게 1표본): 경계 밖 픽셀의 덮임이 (c)와 같다(depth pass를 두 경로가 함께 씀·GBuffer clip).
  - (e) MSAA resolve 색이 CPU 참조(RS8b3 (a)와 같은 비교)와 같고, 기대 bit가 중간(0도 전체도 아님)인 경계 밖 픽셀은 모두 1표본 실행 색과 다르다(AA가 일어남).
  - 장치가 그 표본 수를 받지 않으면 사유 출력 뒤 건너뛴다(RS8b3 리뷰 규칙 — 장치가 받는데 렌더러가 낮추면 실패).

**RS8c1 구현 기록(2026-12-10).**

- 생성 정의: `MaterialSourceWriter`가 `MATERIAL_USES_OPACITY_MASK` 다음에 `MATERIAL_USE_ALPHA_TO_COVERAGE`를 낸다(골든 넷 갱신, `MaterialSourceWriter_AlphaToCoverageDefine` — Masked·켬만 1, Masked·끔·Opaque·Translucent는 0). 셰이더 컴파일 시험 `RendererShaders_CompilesMeshPassTypes`에 변형 `MaskedCoveragePdo`(coverage + PDO `SV_Depth`)를 더해 모든 형식에 컴파일한다.
- View 상수: `ViewConstants::msaaSampleCount`(offset 1452, 기본 1). `RendererGpu`가 view마다 `viewSampleCount`(렌더 경로 쿠킹·Deferred 블렌드·capture·렌더러 표본 수 — `RendererViewMsaaSampleCount`)로 채운다. 그림자 pass가 먼저 채우는 view 0 블록도 view 0 값이다. 머티리얼 그리기 기록 때 그림자 밖 pass는 묶인 View 표본 수와 파이프라인 표본 수를 대조해 다르면 Error 로그 뒤 그리기를 뺀다(14.3절 계약).
- 셰이더: `MeshPassMaskedCoverage`(`MeshPassCommon.rsh`, 표 `static const` 배열 — C++ `MaskedCoverageThresholds`·`MaskedCoverageBits`와 같은 값), `DepthPassPixel`·`ForwardOpaquePixel`의 `SV_Coverage` 출력.
- CPU 참조: `MaskedCoverageFromMask`·`MaskedCoverage`(`Renderer/MsaaResolve.h`), 단위 `MsaaResolve_MaskedCoverageTable`·`MsaaResolve_MaskedCoverageVisibleSamples`.
- 시험 머티리얼 `M_MaskedCoverage`(TestContent, 재쿠킹), self-test 장면 F(`MaterialSceneCoverage.h/.cpp`, `RunCoverageScene`): 픽셀 중심 U는 기존 CPU 광선(`PixelCenterRay` — `ReferenceScene`에서 뽑음)으로 구한다. 경계 여유는 4-이웃 픽셀 중심과의 U 차이 가운데 최댓값이다. 색 표본 덮임은 emissive (1, 0.5, 0.25)와 채널 0.01 안인가로 가린다. 깊이를 float로 읽으므로 장치가 D32FloatS8Uint를 받지 않으면 그 실행을 건너뛴다(사유 출력).
- 구현 리뷰 반영: 장면 F에 그림자를 만드는 directional(장면 E 광원 0)과 그림자를 드리우는 plane을 넣어, 그림자 pass가 먼저 채운 view 0 View 블록을 MSAA Forward+ view가 읽게 했다(놓인 그림자 view가 있음을 단언). `M_MaskedCoverage` 원본에 clip 0.3333을 명시했다(기본값에 맡기지 않음). 생성 정의 시험에 Surface가 아닌 영역(UserInterface·Masked·켬 → 0) 행을 더했다.

**RS8c2 GLES 개발 머티리얼 셰이더(2026-12-10).**

- **두 길 비교.**
  - (가) Development 공급자의 `Project` 라이브러리에 머티리얼 묶음: 묶음에는 생성 원문·traits·정점 입력 타입이 필요한데, 쿠킹 머티리얼 패키지에는 쿠킹 형식(`D3D12_SM6`·`D3D11_SM5`·`VULKAN_SM5`)의 셰이더 집합 id만 있고 `GLES31_PC` 번역이 없다. 핵심은 실행 중에 번역하려면 원본 머티리얼(에디터 패키지)과 MaterialCompiler가 쿠킹 실행에 있어야 한다는 점이다 — Development 공급자 자체는 이미 Developer 층에서 컴파일하지만 번역 입력이 쿠킹 데이터에 없다. 그것은 에디터(Strata) 머티리얼 미리보기의 일이다(UE `OPENGL_PCES3_1`도 에디터의 필요 시 컴파일만 있고 쿠킹 실행에는 등록하지 않는다, ShaderSystem 2절). Strata가 (가)를 만든 뒤에도 (나)는 남긴다: 에디터 데이터 없이 쿠킹 결과만으로 도는 자동 시험·장치 없는 GLES 확인 길이다.
  - (나) 미리보기 형식을 쿠킹: 번역·묶음·`Project` 라이브러리가 지금 쿠킹 길 그대로다. 막는 것은 셰이더 단계의 `GLES31_PC` 거부와, 출시 backend 목록(`graphicsBackends`)에 넣으면 런타임 장치 시도 순서·텍스처 표본 보장 검사·메시 색 형식이 바뀐다는 점이다.
  - (다) 개발 전용 별도 프로필(예: `WindowsGLES` — `graphicsBackends` [`OpenGL`], `GLES31_PC`, 프로필 단위 개발 표시, TestContent를 한 번 더 쿠킹하고 Sandbox가 backend별 쿠킹 루트를 엶 — 교차검증 제안): 매니페스트·런타임 두 목록이 필요 없고 텍스처 쿠커가 GL을 정식으로 본다는 장점이 있다. 그러나 텍스처 쿠커가 프로필 id를 플랫폼 이름으로 읽고(`TextureCook.cpp:810`) OpenGL·Windows는 일부러 표본 보장 대상이 아니라(`CookSampling.h:44` — 모든 형식 None) 플랫폼 칸과 새 보장 표가 함께 필요하고, 전체 TestContent 쿠킹이 하나 더 늘어 셰이더·텍스처 쿠킹 시간이 두 배 가까이 든다(셰이더 컴파일 시간 최우선). 버린다.
  - **고른 길: (나)를 출시 backend와 나눈 미리보기 backend로 한다.** UE 대응은 정확히 같지 않다: UE는 같은 D3D RHI 아래 mobile 기능 수준 형식 `PCD3D_ES31`을 Windows 쿠킹에 넣을 수 있고(`Developer/Windows/WindowsTargetPlatformSettings/Private/WindowsTargetPlatformClasses.cpp:15–23` — 출시 실행 파일이 쓰는 RHI의 형식), `[PreviewPlatform PCD3D_ES3_1]`(`Config/Windows/DataDrivenPlatformInfo.ini:167`)은 에디터 미리보기 메뉴 정의다. 실행 파일이 링크하지 않는 다른 backend(OpenGL)를 쿠킹 목록에만 두는 것은 Rocks 확장이다(UE 대응표 차이 — UE에는 Windows OpenGL 쿠킹이 없다).
- **프로필 칸(AssetSystem 10.3절 1항).** `TargetProfile::previewGraphicsBackends`(`Array<String>`, 기본 빔, 배열 통째 교체): 개발 미리보기 backend다. 형식은 `shaderFormats`에 둔다. 구조 검증(`InvalidSetting`, 필드 `PreviewGraphicsBackends`): 어휘 밖, 중복, `graphicsBackends`와 겹침, 두 목록 합이 `CookedManifestMaxBackends`(8) 초과, 형식 목록 없음(기존 형식 규칙 — 비지 않음·상한·문법·전역 중복 — 을 두 목록에 같이), `shaderFormats` 키는 두 목록 중 하나에 있어야 한다, `graphicsBackends`가 비면 미리보기도 비어야 한다(셰이더 없는 프로필).
- **셰이더 단계 형식 대조(ShaderSystem 12.3절).** 형식 목록은 `graphicsBackends` 순서 뒤 `previewGraphicsBackends` 순서다. `GLES31_PC`는 미리보기 backend 아래에서만 받는다(출시 backend 아래면 지금처럼 `InvalidSetting`). 미리보기 backend에는 미리보기 형식(`GLES31_PC`)만 둔다(그 밖은 `InvalidSetting` — 미리보기 쿠킹이 출시 형식을 대신하지 않게).
- **쿠킹 소비자.**
  - 머티리얼 쿠킹(번역·job 상한·묶음 원천)과 셰이더 단계: 두 목록 모두다(미리보기 형식도 번역하고 `Project` 라이브러리를 만든다).
  - 메시: OpenGL이 두 목록 어느 쪽에든 있으면 정점 색 `UByte4Unorm`이다(GLES에 BGRA 정점 형식이 없다 — `GlesFormats.cpp` `Bgra8Unorm` 행이 빈다).
  - 텍스처: 출시 backend만이다(형식 선택·표본 보장 검사 TD12 그대로 — OpenGL·Windows는 보장 대상이 아니다). 그래서 D3D 기준 형식(BC4–7·선형 필터 32F 등)이 미리보기 장치로 간다. 조용히 넘기지 않는다: GL 장치는 받지 못하는 형식의 텍스처 생성을 실패로 돌려주고(Error 로그), 머티리얼 장면은 GLES에서도 쓰는 텍스처가 모두 올라왔다고 단언한다(텍스처 실패를 NOT RUN 사유로 바꾸지 않는다 — 쿠킹 텍스처 self-test의 GL 규칙과 다르다). 장치가 못 받는 형식이 나오면 그 장치에서 그 장면은 실패이고, 그때 텍스처 쪽 미리보기 규칙을 정한다.
    - 첫 실행 결과(2026-12-10): 두 GL 장치가 `BGRA8UnormSrgb`(ES·core)와 `BGRA8Unorm`(core, `GL_EXT_texture_format_BGRA8888` 없음)을 받지 못했다. 규칙: 쿠커를 바꾸지 않고(미리보기 때문에 출시 텍스처를 RGBA8로 바꾸지 않는다) GL backend가 UE처럼 RGBA8·SRGB8_ALPHA8 저장소 + R·B swizzle로 샘플 전용 흉내를 낸다([PixelFormat](../PixelFormat/08-BackendMapping.ko.md) 8.6절 개정 8). 다른 형식이 실패하면 같은 절차로 다시 정한다.
    - 둘째 실행 결과: ES context는 머티리얼 장면이 PASS, GL core context는 PreintegratedGF(`RG16Unorm`)를 만들지 못했다(`GL_EXT_texture_norm16` 이름 없음). 렌더러가 UE처럼 `RG8Unorm`을 고른다(30.2절 PreintegratedGF 형식).
    - 셋째 실행 결과: GL core context(texture view 확장 없음)에서 반사 capture 필터의 slot 층 쓰기 view가 `Unsupported`였다 — 알려진 한계 RS-T21(30.3절, RS13 예정). RS8c2 완료 조건이 GL core 장치를 포함하므로 RS-T21을 앞당겨 푼다(쓰기 view 기준 slice, RenderBase 개정 78, 30.3절 해결).
- **매니페스트 v7(AssetSystem 10.3절 4항).** backend 칸에 `flags u8`(bit 0 = 미리보기)을 둔다: `backend = name string | flags u8 | formatCount u32 | formatId string × formatCount`. 표 순서는 출시 뒤 미리보기다(미리보기 뒤 출시·모르는 bit는 `CorruptPackage`). 하위 판 reader는 두지 않는다(다시 쿠킹).
- **런타임.** `CookedShaderLibrarySource::Backends()`는 출시 backend만이다(장치 시도 순서 — EngineHost `CreateScreenDeviceInOrder` 그대로). `PreviewBackends()`를 더하고 `Formats(backend)`·`SelectCookedShaderFormat`은 두 목록에서 찾는다. Release Windows 실행 파일은 OpenGLGraphics를 링크하지 않으므로(ShaderSystem 9절) 미리보기 항목은 거기서 쓰이지 않는다.
- **엔진 셰이더 원천 우선.** GL 장치에서 엔진 라이브러리는 쿠킹 원천이 붙어 있으면 쿠킹본(`GLES31_PC`)이 이기고, 장치 backend가 쿠킹에 없을 때만 Development 공급자다(`EngineRenderResources::Open` 그대로 — 다른 backend와 같은 규칙). 원문을 고친 뒤 쿠킹 루트로 실행하면 다시 쿠킹해야 한다(Development 공급자의 감시 재컴파일은 쿠킹 루트 없는 실행의 일이다).
- **배포.** 미리보기 backend의 라이브러리는 배포 묶음(staging·패키징 단계 — 아직 없음)이 빼야 한다. 그 단계가 생길 때 이 규칙을 넣는다(지금 쿠킹 결과는 개발 실행만 읽는다).
- **TestContent.** `Programs/Sandbox/TestContent/Config/TargetProfiles/Windows.json5`가 `previewGraphicsBackends` [`OpenGL`]과 `shaderFormats`(Replace라 네 backend 모두)를 둔다. 엔진 프로필과 엔진 전용 쿠킹은 그대로다. Replace 복사본이 엔진 프로필과 어긋나지 않게 Sandbox 머티리얼 장면이 시험 콘텐츠 쿠킹의 출시 backend 표가 엔진 쿠킹의 backend 표와 같다고 단언한다.
- **쿠킹 시간.** 미리보기 형식이 TestContent 머티리얼 job을 늘린다. 첫 쿠킹 시간(늘어난 job 수와 ms)을 구현 기록에 남긴다.
- **Sandbox.** `CookedSelfTestShaders::Cooks`가 미리보기 backend도 본다. 머티리얼 장면(기존 장면과 장면 E·F)이 GLES 두 장치에서 돈다. GLES 차이로 단언이 어긋나면 원인을 고쳐 같은 단언으로 통과시킨다(장치 상한으로 건너뛰는 것은 사유를 출력한다).
- **완료 기준.** 단위: 프로필 검증 음성(어휘·중복·겹침·상한·형식 없음·셰이더 없는 프로필)과 양성, 매니페스트 v7 왕복·flags 손상·순서 손상, 셰이더 단계의 `GLES31_PC` 출시 거부·미리보기 받음·미리보기 backend의 출시 형식 거부, 메시 색 형식(미리보기 OpenGL), 런타임 형식 선택(미리보기 backend 장치·시도 순서에서 빠짐). self-test: GLES 두 장치에서 머티리얼 장면 기존 단언과 RS8b3·RS8c1 단언 PASS.

**RS8c2 구현 기록(2026-12-10).**

- **쿠킹.** 위 설계대로다: `TargetProfile::previewGraphicsBackends`(검증 `CheckShaderFields` — 셰이더 없는 프로필의 미리보기 금지, 어휘·중복·출시 목록과 겹침, 상한 `CookedManifestMaxBackends − 출시 수`, 두 목록 합친 형식 키 검사), `ShaderCookBackendCount`·`ShaderCookBackendAt`(출시 뒤 미리보기 순서), `TargetProfileServesBackend`(메시 색). 매니페스트 v7(`CookedManifestBackendPreview` flags, 미리보기 뒤 출시 backend는 손상, 모르는 bit 손상). 셰이더 단계는 `GLES31_PC`를 미리보기 backend에서만, 미리보기 backend는 `GLES31_PC`만 받는다. CookConfig 칸 `previewGraphicsBackends`. TestContent 프로필 덮어쓰기 `Config/TargetProfiles/Windows.json5`.
- **런타임.** `CookedShaderLibrarySource::PreviewBackends()`(매니페스트 라이브러리는 앞 `shipped`개가 `Backends()`), 형식 선택은 두 목록을 찾는다. Sandbox는 TestContent 출시 backend 표가 엔진 쿠킹과 같은지 단언한다(`SameShippingBackends`).
- **형식 장치 요구 정정.** `GLES31_PC`의 장치 요구가 데스크톱 GL 4.3·ARB 이름이라 ES context가 받지 못했다. 요구를 `OPENGL_ES_3_2` + `GL_clip_control`(새 이름 `DeviceRequiresGlClipControl`, 옛 `GL_ARB_clip_control` 대체)로 바꾸고, GLES 장치가 ES 3.2 이상이면 `OPENGL_ES_3_2`, 데스크톱 context는 `GL_ARB_ES3_2_compatibility`와 함께 `OPENGL_ES_3_2`, 플랫폼이 클립 공간을 `glClipControl`로 맞췄으면 `GL_clip_control`을 보고한다(Android EGL은 셰이더 뒤집기라 보고하지 않는다).
- **실행이 드러낸 장치 차이와 해결(위 텍스처 항목의 첫·둘째·셋째 실행).**
  - Windows 쿠킹 텍스처 `BGRA8Unorm`·`BGRA8UnormSrgb`: GL backend가 UE처럼 RGBA8·SRGB8_ALPHA8 저장소 + R·B swizzle로 흉내 낸다(샘플 전용, PixelFormat 개정 8). 형식 찾기가 장치 확장을 받는다(`FindTextureFormat(format, features)` — 확장 조건을 채우는 첫 행). readback은 저장소 칸 순서 그대로다.
  - PreintegratedGF: UE처럼 `RG16Unorm` 필터 불가면 `RG8Unorm`(30.2절, `PreintegratedGfFormat`·`BuildPreintegratedGf(format, bytes)`).
  - 반사 capture slot 쓰기(RS-T21): 쓰기 view 기준 slice(RenderBase 개정 78), 배열 키움 복사는 cube array point 표본(30.3절 해결).
- **시험.** EngineTests: `TargetProfile_`(미리보기 음성 7·양성 1·매니페스트 backend 목록), `CookedManifest_`(v7 왕복·flags 손상 {2, 0x81, 0xFF}·순서 손상·잘림 범위·golden 재생성), `ShaderLibraryCookStage_`(출시 거부·미리보기 받음·미리보기 backend의 출시 형식 거부), `StaticMeshCook_`(미리보기 OpenGL 정점 색), `CookConfig_`, `EngineShaderHost`(미리보기 backend 형식 찾기), `ShaderFormat_`(`GLES31_PC` 요구), `RenderBase_EngineRenderResources`, `TextureView_BaseSliceFollowsViewRangeSupport`, `Renderer_SkyLightPreintegratedGf`(형식 선택·RG16·RG8 양자화·크기·형식 음성) PASS. Sandbox `--renderer-self-test` PASS(0 failures) — 장치 8개(D3D12·D3D12 WARP·D3D11·D3D11 WARP·GLES·GLES on GL core·Vulkan·Vulkan software), GLES 두 장치에서 머티리얼 장면(기존 단언·장면 E MSAA·장면 F coverage, 쿠킹 시험 머티리얼과 CPU 참조) PASS. `--self-test` PASS(0 failures) — GL core에서 (h) 반사 capture slot 둘이 SKIP 없이 PASS, 형식 능력 ⇔ 생성·바이트 왕복에 BGRA 흉내 행 포함.
- **쿠킹 시간.** 미리보기 형식이 처음 생긴 TestContent 쿠킹(대상 49)은 엔진 쿠킹과 합쳐 로그 시각 04:39:51–04:45:32(약 5분 40초)였다. 그 뒤 실행은 nugget 재사용이다. 쿠킹 명령이 단계별 job 수·시간을 출력하지 않아 늘어난 job 수와 ms는 남기지 못했다(쿠킹 단계 시간 출력은 셰이더 컴파일 시간 측정 항목과 함께 다룬다).
- **구현 리뷰 반영.**
  - 층 하나 판정 통일: GLES의 확장 view 만들기(층 일부)가 해석된 층 수를, 기준 slice·묶기가 `desc.sliceCount`를 봐서 확장 장치에서 `sliceCount` 0·마지막 층 view가 층 0에 쓸 수 있었다. 셋 모두 `desc.sliceCount` 1로 정한다(RenderBase 개정 78 규칙 보강).
  - cube array level의 layered `image2DArray` 묶기 사양 근거는 **미확인**으로 적고 Android 실기기(RS8c3 장치)에서 대조한다(RenderBase 4.4절 GX2 B부).
  - `RendererGpu::Close`가 PreintegratedGF 표·형식을 비운다(다른 장치로 다시 열면 그 장치 능력으로 다시 고른다).
  - Sandbox CPU 참조가 PreintegratedGF 형식을 렌더러 선택 함수가 아니라 UE 규칙으로 따로 정한다.
  - 셰이더 면 수 상수 `SkyCubeFaceCount`.
