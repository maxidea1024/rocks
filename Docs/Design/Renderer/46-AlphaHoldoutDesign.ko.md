# 렌더러(Renderer) 설계 — 46. 알파 holdout 설계(HO)

[목차](README.ko.md)

## 46. 알파 holdout 설계(2026-12-18, 개정 462)

UE 5.8의 출력 알파와 primitive alpha holdout을 들인다. 출력 알파는 합성(컴포지팅·영상 렌더)에 쓰고, holdout은 물체·하늘·안개·구름을 "뚫린 자리"로 그린다(색 0, 배경 보임 1). 게임 쪽 값은 이미 있다: PrimitiveComponent·Terrain `holdout`, HeightFogSettings·SkyAtmosphereSettings `holdout`, VolumetricCloudComponent `holdout`, 머티리얼 블렌드 `AlphaHoldout`(머티리얼 진단 MPQ-AlphaHoldout). 렌더러가 이 값을 읽지 않는다. 이 장이 렌더 기반을 놓고, 구름 holdout(44.5f절 VC6i)은 HO 다음이다.

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).
- Rocks 이름과 UE 이름의 대응은 46.2절 테이블에만 둔다.

### 46.1 UE 구조

- **장면 색 alpha 규칙.** 장면 색 alpha는 배경 보임이다(1 = 배경, 0 = 불투명 표면). 장면 색 clear는 (0, 0, 0, 1)이다(E/Private/SceneTexturesConfig.cpp:291 `FClearValueBinding::Black`). 불투명 base pass는 a 0을 쓴다(S/BasePassPixelShader.usf:2255). 하늘·안개·구름 합성은 RGB만 쓴다. 반투명은 dest a × (1 − opacity)다(합성 blend `BF_Zero, BF_InverseSourceAlpha`). Rocks는 clear a를 빼고 이미 같다(46.3절).
- **출력 알파 전파.** `r.PostProcessing.PropagateAlpha`(bool, 기본 false, 실행 중 바꿀 수 있음 — R/PostProcess/PostProcessing.cpp:180–193, `IsPostProcessingWithAlphaChannelSupported` :293)가 켜지면 후처리가 장면 alpha를 끝까지 나른다.
  - tone map: `bWriteAlphaChannel`(PostProcessing.cpp:3591)이면 OutColor.a = SceneColor.a(S/PostProcessTonemap.usf:604–607), 아니면 1이다.
  - TAA: 퍼뮤테이션 `TAA_ALPHA_CHANNEL`(R/PostProcess/TemporalAA.cpp:102·:580–615·:844)이면 history payload가 RGB + alpha(`HISTORY_PAYLOAD_RGB_TRANSLUCENCY`)이고 동적 antighost를 끈다(S/TemporalAA.usf:73–101·:2175 — antighost는 payload 성분 셋일 때만). R11G11B10 history는 쓰지 않는다.
  - FXAA: 퍼뮤테이션 `DIM_ALPHA_CHANNEL`(S/FXAAShader.usf:100–102 — 끄면 a 1)이다.
  - upscale: 퍼뮤테이션 `DIM_ALPHA_CHANNEL`(R/PostProcess/PostProcessUpscale.cpp:95·:389)이면 `ProcessAlpha`가 a를 0.001·0.999에서 0·1로 붙이고 show flag `AlphaInvert`면 1 − a다(S/PostProcessUpscale.usf:372–390, 끄면 a 0). `r.AlphaInvertPass`(R/PostProcess/AlphaInvert.cpp:14)는 다른 위치에서 따로 뒤집는 pass다.
  - DOF(`bProcessSceneAlpha` — R/PostProcess/DiaphragmDOF.cpp:784·:1534)·TSR(`bPassthroughAlpha` — TemporalSuperResolution.cpp:3010)·반투명 합성 passthrough(TranslucentRendering.cpp:797)도 alpha를 나른다.
- **primitive alpha holdout.** `r.Deferred.SupportPrimitiveAlphaHoldout`(bool, 기본 false, ReadOnly — R/SceneRendering.cpp:431–435, 셰이더 정의 `SUPPORT_PRIMITIVE_ALPHA_HOLDOUT` — E/Private/ShaderCompiler/ShaderCompiler.cpp:4207–4210, 설정은 Alpha Output이 켜져야 한다 — E/Private/RendererSettings.cpp:375).
  - view 판정 `IsPrimitiveAlphaHoldoutEnabled`(R/SceneRendering.cpp:6633–6643) = 지원 CVar ∧ 모바일 아님 ∧ PropagateAlpha ∧ show flag `AllowPrimitiveAlphaHoldout` ∧ 반사 capture 아님이다. view 상수 `bPrimitiveAlphaHoldoutEnabled`(:2078)이고 실시간 sky capture cube view는 0이다(R/ReflectionEnvironmentRealTimeCapture.cpp:572).
  - 불투명: primitive 플래그 `PRIMITIVE_SCENE_DATA_FLAG_HOLDOUT` ∧ view 켬(또는 AlphaHoldout 블렌드)이면 base pass가 MRT0 (0, 0, 0, 1)·GBuffer 0을 쓴다(S/BasePassPixelShader.usf:1004–1009·:2598–2630 — 색 0, 배경 보임 1, 조명이 붙지 않는다).
  - 반투명: holdout 누적 mesh pass `TranslucencyHoldout`(R/BasePassRendering.cpp:2025–2042·:2370 — 반투명·AlphaHoldout만, view 켬일 때만)이 (배경 보임 더함, 경로 투과 곱)을 쌓고(S/BasePassPixelShader.usf:2634–2710 — 안개 holdout 몫 포함), `ComposeHoldoutWithCoveragePS`(S/ComposeSeparateTranslucency.usf:141–170)가 장면 색에 합성한다.
  - 환경: view `EnvironmentComponentsFlags`(하늘 대기·height fog·구름 holdout 비트)를 하늘·안개·구름 pass가 읽는다(R/FogRendering.cpp:553–560, R/VolumetricCloudRendering.cpp:2845).

### 46.2 대응

| Rocks | UE |
|---|---|
| CVar `render.post_processing.propagate_alpha` | `r.PostProcessing.PropagateAlpha` |
| BootCVar `render.deferred.support_primitive_alpha_holdout` | `r.Deferred.SupportPrimitiveAlphaHoldout` |
| `ViewDesc::alphaInvert` | show flag `AlphaInvert` |
| `ViewDesc::allowPrimitiveAlphaHoldout` | show flag `AllowPrimitiveAlphaHoldout` |
| 장면 색 alpha(배경 보임) | SceneColor alpha |

### 46.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| HO1 | 출력 알파 전파: CVar `render.post_processing.propagate_alpha`, 장면 색 clear a 1, TAA·tone map·FXAA·upscale alpha 판, 마지막 단의 반전(`ViewDesc::alphaInvert`) | — |
| HO2 | holdout 판정과 불투명 primitive holdout: BootCVar `render.deferred.support_primitive_alpha_holdout`, `ViewDesc::allowPrimitiveAlphaHoldout`, view 상수, GPU Scene primitive holdout 플래그, Forward+ 불투명·GBuffer pass의 holdout 출력 | HO1 |
| HO3 | 환경 holdout: 하늘 대기·height fog(안개 pass·반투명 안개)와 view 환경 플래그 | HO2 |
| HO4 | 반투명 holdout 누적 pass·합성과 AlphaHoldout 블렌드(머티리얼 진단 MPQ-AlphaHoldout을 렌더러 그림으로 바꾼다) | HO2 |
| HO5 | 그 밖 소비자: 굴절·물·분리 반투명 합성·광선 축 alpha, DOF·motion blur는 그 단계(PP 카탈로그)에서 같은 규칙 | HO4 |

**결정.**
- 모바일 렌더러가 없으므로 "모바일 아님"은 늘 참이다. `r.Mobile.PropagateAlpha`는 대응하지 않는다.
- UE 설정 경고(Support Primitive Alpha Holdout은 Alpha Output이 필요)는 판정 함수의 ∧로 지킨다(지원만 켜고 전파를 끄면 holdout이 꺼진다 — UE와 같다).
- 세부는 단계마다 앞에서 적는다(44장과 같은 방식).

### 46.4 HO1 세부(개정 462)

- **CVar.** `render.post_processing.propagate_alpha`(0·1, 기본 0 — 실행 중 바꿀 수 있다)다. `render.temporal_aa.upsampling`과 같은 길이다: `PropagateAlphaSetting()`(RendererSettings.h)을 호스트가 읽어 `PostSettings::propagateAlpha`(view 값)에 준다. 후처리 사슬은 `PostChainInputs::settings`로 그 값을 읽는다.
- **장면 색 clear.** `RendererSceneColorClear`의 a를 1로 바꾼다(UE `FClearValueBinding::Black`, 늘 — CVar와 관계없다). 불투명 pass는 이미 a 0을 쓰고, 하늘·안개·구름·광선 축은 RGB만 쓰고, 반투명 합성은 dest a × (1 − opacity)다. 따라서 장면 색 a는 UE와 같은 배경 보임이 된다. 장면 색을 clear 색으로 지우는 다른 대상(SSS 재합성·분리 반투명 합성 출력)도 같은 값이다(곧 덮어쓴다).
- **TAA alpha 판.** 장면 TAA CS 둘(`PostTemporalAAMainCompute`·`PostTemporalAAUpsampleCompute` — 광선 축 TAA는 아니다)의 control bit(`PostTemporalAAConstants::history.w`)에 `TemporalFlagAlpha`(8)를 더한다. UE는 퍼뮤테이션 `TAA_ALPHA_CHANNEL`이지만, Rocks TAA는 UE 컴파일 시간 갈래(AA_DYNAMIC 등)를 이미 같은 bit로 고르므로(29.9절) 같은 방식으로 한다. 갈래는 dispatch 전체가 같아 비용이 작고 pipeline이 늘지 않는다. bit가 켜지면:
  - history 성분 넷째가 장면 alpha다(지금은 동적 표지 — UE `HISTORY_PAYLOAD_RGB_TRANSLUCENCY`). 이웃 min·max·필터·섞기를 alpha에도 같이 한다(색처럼 — YCoCg는 rgb만, alpha는 선형).
  - 동적 antighost를 끈다(UE — antighost는 payload 성분 셋일 때만).
  - 꺼지면 지금과 byte 같다.
  - CVar를 바꾼 프레임은 history 형식이 같으므로(RGBA16Float) history를 버리지 않는다(UE는 R11G11B10 history를 alpha면 쓰지 않는다 — Rocks history는 늘 RGBA16Float).
- **tone map.** 상수 칸 하나(`PostTonemap` alpha 표지)가 1이면 출력 a = 장면 색 a(view 사각형 같은 텍셀), 0이면 1이다(UE FLAG_ALPHA_CHANNEL). gamma만 갈래(RN6a)도 같다.
- **FXAA.** 표지(`PostFxaaConstants::area.z`, 반전 `area.w`)가 켜지면 출력 a = FXAA 결과 표본의 a(LDR 중간의 a — tone map이 쓴 장면 alpha, 가장자리에서는 색과 같은 표본으로 섞인다), 아니면 1이다(UE `DIM_ALPHA_CHANNEL` — FxaaPixelShader 결과 그대로). FXAA가 쓰는 luma는 rgb에서 구하므로(Rocks — UE의 alpha luma 경로 없음) 충돌이 없다.
- **upscale.** 표지가 켜지면 UE `ProcessAlpha`와 같다: a > 0.999면 1, < 0.001이면 0, 반전이면 1 − a. 꺼지면 1이다(UE는 0 — Rocks는 표시 대상 a를 1로 둔다: 지금 값 그대로, UE와 다른 점).
- **반전.** `ViewDesc::alphaInvert`(기본 false — UE show flag AlphaInvert, `RenderView::alphaInvert` → `PostChainInputs::alphaInvert`)가 켜지고 전파가 켜지면 사슬의 마지막 단(표시 대상에 쓰는 pass — upscale, 없으면 FXAA, 없으면 tone map)이 a = 1 − a를 쓴다(UE는 upscale이 늘 마지막이다). 마지막 단 하나만 뒤집는다.
- **TAA 뒤 AfterMotionBlur 합성**(28.4.2절)은 이미 a = S.a × a다(UE와 같다).
- **bloom·노출·histogram**은 alpha를 읽지 않는다.
- **시험.**
  - 단위: CVar 기본 0·덮어쓰기, 마지막 단 판정 함수(`PostChainLastStage` — upscale·FXAA·tone map 조합).
  - Sandbox 후처리 사슬 self-test(형식 넷 — PostChainSelfTest (f)): 합성 장면 색 view 왼쪽 반의 a 0(불투명), 나머지 1을 사슬에 넣고 출력 readback의 a를 본다.
    - 전파 끔: 모든 픽셀 a 1(지금과 같다).
    - 전파 켬: 왼쪽 0, 오른쪽 1(tone map 마지막·FXAA 마지막·Catmull-Rom upscale 마지막).
    - 반전 켬: 마지막 단만 뒤집는다(앞 단 LDR 중간은 장면 a 그대로).
    - 경계 가까이는 필터가 섞으므로 FXAA는 2, upscale은 3 render 픽셀 안을 보지 않는다.
  - Sandbox TAA self-test (k): CPU 이식(CpuTemporalPixel)에 알파 갈래를 옮겨 MainUpsampling(reset·정지·동적 velocity·다음 정적)과 Main(reset·정지)을 GPU와 대조한다(알파는 색과 같은 허용). 사각형 안쪽 a ≤ 0.01, 바탕 a ≥ 0.99다.

**HO1 구현 기록(개정 462).**
- 셰이더:
  - PostTonemap.rsf `PostTonemapAlpha`(상수 `PostTonemapConstants::alpha` — 96 → 112 byte).
  - PostFxaa.rsf(결과 표본 a, `area.z`·`area.w`).
  - PostUpscale.rsf(RGBA 표본과 `ProcessAlpha` — `PostUpscaleConstants::alpha`, 32 → 48 byte).
  - PostTemporalAA.rsf(`TemporalFlagAlpha` 8 — 이웃 알파 상자·필터·섞기, antighost 끔).
- C++:
  - CVar `render.post_processing.propagate_alpha`·`PropagateAlphaSetting()`, `PostSettings::propagateAlpha`, Sandbox ScreenHost.
  - `ViewDesc::alphaInvert` → `RenderView::alphaInvert` → `PostChainInputs::alphaInvert`.
  - `PostChainStage`·`PostChainLastStage`(PostChainGpu.h).
  - `UpscaleInputs::propagateAlpha`·`invertAlpha`(내장 temporal은 bit 8, spatial은 상수).
  - `RendererSceneColorClear` a 1.
- clear a 1에 따른 시험 수정: Sandbox 장면 G·I(Shading model)의 장면 색 알파 검사는 "모든 픽셀 0"이었다. 이제 큐브 안쪽 0, 큐브 밖으로 분류된 픽셀(배경과 경계 1 픽셀)은 0 또는 1이다(`SceneAlphaUnexpected`). Rocks SSS 재합성은 UE처럼 profile이 아닌 픽셀을 그대로 옮기므로(a 유지) 배경은 1로 남는다.
- 빌드·시험은 묶음 끝에 한 번 한다(미빌드).
