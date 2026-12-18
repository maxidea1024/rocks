# 렌더러(Renderer) 설계 — 46. 알파 holdout 설계(HO)

[목차](README.ko.md)

## 46. 알파 holdout 설계(2026-12-18, 개정 462)

UE 5.8의 출력 알파와 primitive alpha holdout을 들인다. 출력 알파는 합성(컴포지팅·영상 렌더)에 쓰고, holdout은 물체·하늘·안개·구름을 "뚫린 자리"로 그린다(색 0, 배경 보임 1). 게임 쪽 값은 이미 있다: PrimitiveComponent·Terrain `holdout`, HeightFogSettings·SkyAtmosphereSettings `holdout`, VolumetricCloudComponent `holdout`, 머티리얼 블렌드 `AlphaHoldout`(머티리얼 진단 MPQ-AlphaHoldout). 렌더러가 이 값을 읽지 않는다. 이 장이 렌더 기반을 놓고, 구름 holdout(44.5f절 VC6i)은 HO 다음이다.

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).
- Rocks 이름과 UE 이름의 대응은 46.2절 테이블에만 둔다.

### 46.1 UE 구조

- **장면 색 alpha 규칙.** 장면 색 alpha는 배경 보임이다(1 = 배경, 0 = 불투명 표면). 장면 색 clear는 (0, 0, 0, 1)이다(E/Private/SceneTexturesConfig.cpp:291 `FClearValueBinding::Black`). 불투명 base pass는 a 0을 쓴다(S/BasePassPixelShader.usf:2255). 하늘·안개·구름 합성은 전파가 꺼져 있으면 RGB만 쓴다(전파가 켜지면 alpha에 투과를 곱한다 — 46.6절 HO3). 반투명은 dest a × (1 − opacity)다(합성 blend `BF_Zero, BF_InverseSourceAlpha`). Rocks는 clear a를 빼고 이미 같다(46.3절).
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
  - history 성분 넷째가 장면 alpha다(지금은 동적 마커 — UE `HISTORY_PAYLOAD_RGB_TRANSLUCENCY`). 이웃 min·max·필터·섞기를 alpha에도 같이 한다(색처럼 — YCoCg는 rgb만, alpha는 선형).
  - 동적 antighost를 끈다(UE — antighost는 payload 성분 셋일 때만).
  - 꺼지면 지금과 byte 같다.
  - CVar를 바꾼 프레임은 history 형식이 같으므로(RGBA16Float) history를 버리지 않는다(UE는 R11G11B10 history를 alpha면 쓰지 않는다 — Rocks history는 늘 RGBA16Float).
- **tone map.** 상수 칸 하나(`PostTonemap` alpha 마커)가 1이면 출력 a = 장면 색 a(view 사각형 같은 텍셀), 0이면 1이다(UE FLAG_ALPHA_CHANNEL). gamma만 갈래(RN6a)도 같다.
- **FXAA.** 마커(`PostFxaaConstants::area.z`, 반전 `area.w`)가 켜지면 출력 a = FXAA 결과 표본의 a(LDR 중간의 a — tone map이 쓴 장면 alpha, 가장자리에서는 색과 같은 표본으로 섞인다), 아니면 1이다(UE `DIM_ALPHA_CHANNEL` — FxaaPixelShader 결과 그대로). FXAA가 쓰는 luma는 rgb에서 구하므로(Rocks — UE의 alpha luma 경로 없음) 충돌이 없다.
- **upscale.** 마커가 켜지면 UE `ProcessAlpha`와 같다: a > 0.999면 1, < 0.001이면 0, 반전이면 1 − a. 꺼지면 1이다(UE는 0 — Rocks는 표시 대상 a를 1로 둔다: 지금 값 그대로, UE와 다른 점).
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

### 46.5 HO2 세부(개정 463)

UE 근거: BasePassPixelShader.usf:1004–1009(판정 `bIsHoldout` = primitive 플래그 `PRIMITIVE_SCENE_DATA_FLAG_HOLDOUT` ∧ `ResolvedView.bPrimitiveAlphaHoldoutEnabled`)·:2598–2630(불투명·마스크는 MRT0 = (0, 0, 0, 1), GBuffer MRT1–3 = 0), SceneRendering.cpp:431–435(`r.Deferred.SupportPrimitiveAlphaHoldout` ReadOnly)·:6633–6643(`IsPrimitiveAlphaHoldoutEnabled`)·:2078(View 값), ReflectionEnvironmentRealTimeCapture.cpp:572(capture view 끔), ShaderCompiler.cpp:4210(정의 `SUPPORT_PRIMITIVE_ALPHA_HOLDOUT`), ShowFlagsValues.inl:505(show flag — 기본 켬).

- **지원 boot 값.** BootCVar `render.deferred.support_primitive_alpha_holdout`(0·1, 기본 0 — UE ReadOnly)다.
  - `SupportPrimitiveAlphaHoldoutSetting()`을 호스트가 `RendererDesc::supportPrimitiveAlphaHoldout`에 준다(Sandbox ScreenRenderer).
  - UE는 이 값으로 셰이더 정의 `SUPPORT_PRIMITIVE_ALPHA_HOLDOUT`도 정해 판정 코드를 컴파일에서 뺀다. Rocks는 정의를 두지 않는다. 판정은 그리기 상수 bit와 View bit의 균일 갈래라 비용이 작고, 셰이더 쿠킹이 boot 설정에 묶이지 않는다. 동작(언제 holdout인가)은 UE와 같다.
- **view 허용.** `ViewDesc::allowPrimitiveAlphaHoldout`(기본 true — UE show flag AllowPrimitiveAlphaHoldout 기본 켬) → `RenderView::allowPrimitiveAlphaHoldout`이다.
- **판정.** `PrimitiveAlphaHoldoutEnabled(support, propagateAlpha, allowed, reflectionCapture)`(Renderer/AlphaHoldout.h)는 support ∧ propagateAlpha ∧ allowed ∧ ¬reflectionCapture다(UE `IsPrimitiveAlphaHoldoutEnabled` — 모바일 아님은 늘 참, 경로 추적 view는 이 장 밖).
  - `Renderer::AddViewResult`가 View 상수에 싣는다. 반사·하늘빛 capture view는 끈다(UE capture 끔).
- **View 상수.** `ViewConstants::subsurfaceViewFlags`를 `viewFlags`로 이름을 바꾼다. 일반 view 마커 word로 쓰고, 벡터 수는 그대로다(GLES compute uniform 상한 — View는 약 99 vec4, 상한 128).
  - bit 1·2는 지금 그대로 SubsurfaceView*다.
  - bit 4는 `ViewFlagPrimitiveAlphaHoldout`이다(Shared/AlphaHoldoutDefinitions.h `VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT`).
  - HO3의 환경 holdout bit도 이 word에 둔다.
- **인스턴스 플래그.** `RenderInstanceAlphaHoldout`(1 << 5)다. 호스트(RenderSceneSubsystem)가 `PrimitiveComponent::IsHoldout()`에서 준다. Terrain은 component holdout을 거쳐 같은 길이다.
  - base pass 묶음 키 bit `BatchFlagAlphaHoldout`과 `InstanceBatch::alphaHoldout`이 있다(decal 수신·contact shadow와 같은 방식 — base pass만 나눈다).
  - 그리기 flag는 `MeshDrawFlagAlphaHoldout`(1 << 2, HLSL `MESH_DRAW_FLAG_ALPHA_HOLDOUT`)이다.
- **셰이더.** `MeshPassPrimitiveAlphaHoldout()`(MeshPassCommon.rsh) = 그리기 flag ∧ View bit다.
  - Forward+ 불투명(ForwardOpaquePass.rsf): 장면 색 = (0, 0, 0, 1)이다.
  - GBuffer pass(GBufferPass.rsf): 장면 색 = (0, 0, 0, 1)이고, GBuffer는 Unlit 부호화다(A·C·D 0, B = (0, 0, 0, Unlit) — UE MRT1–3 0, shading model 0 = Unlit). Deferred 조명·SSS·SSR은 Unlit이라 더하지 않는다.
  - 깊이·velocity·그림자 pass는 그대로 그린다(UE와 같다 — holdout 물체도 가리고 그림자를 드리운다).
  - 마스크는 clip을 그대로 한다.
- **범위 밖(뒤 단계).** 반투명 holdout(HO4), 물·굴절(HO5), 안개·대기·구름이 holdout 픽셀 위에 더하는 몫(HO3 — UE도 primitive holdout 픽셀에 안개를 더한다: 환경 holdout 플래그가 따로 있다).
- **시험.**
  - 단위:
    - BootCVar 기본 0·덮어쓰기.
    - 판정 함수 16 조합.
    - base pass 묶음 분리(holdout·보통 인스턴스 — 위치 depth는 나누지 않는다).
    - View bit(`FillViewConstants` 뒤 AddViewResult 경로 — capture view 끔).
  - Sandbox 장면 G holdout 판(형식 넷): 장면 G 큐브 중 하나에 holdout 플래그를 단다.
    - (a) 지원 켬·전파 끔: holdout이 꺼진다.
    - (b) 지원 켬·전파 켬: holdout이다.
    - (c) 지원 끔·전파 켬: holdout이 꺼진다.
    - (c) 장면 색(Forward+·Deferred view)은 (a)와 byte 같다.
    - (b)는 holdout 큐브 안쪽 픽셀이 정확히 (0, 0, 0, 1)(half)이다. 그 큐브 근처(경계 1 픽셀 포함)를 뺀 모든 픽셀은 (a)와 byte 같다(다른 큐브 a 0·배경 a 1 그대로).

**HO2 구현 기록(개정 463).**
- 셰이더:
  - Shared/AlphaHoldoutDefinitions.h(`VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT` 4·`MESH_DRAW_FLAG_ALPHA_HOLDOUT` 4 — C++ 상수와 Renderer.cpp static_assert).
  - MeshPassCommon.rsh `MeshPassPrimitiveAlphaHoldout()`.
  - GBufferPass.rsf: holdout이면 장면 색 (0, 0, 0, 1)이고 GBuffer는 shading model Unlit으로 부호화한다(`EncodeGBuffer` 앞에서 바꾼다).
  - ForwardOpaquePass.rsf: 마지막에 장면 색 (0, 0, 0, 1)로 덮는다.
  - `subsurfaceViewFlags` → `viewFlags`(DeferredLighting.rsf·DirectLighting.rsh·SubsurfaceProfileLayout.h 주석).
- C++:
  - BootCVar `render.deferred.support_primitive_alpha_holdout`·`SupportPrimitiveAlphaHoldoutSetting()` → `RendererDesc::supportPrimitiveAlphaHoldout`(Sandbox ScreenRenderer `MakeRendererDesc`).
  - `ViewDesc`·`RenderView::allowPrimitiveAlphaHoldout`.
  - Renderer/AlphaHoldout.h `PrimitiveAlphaHoldoutEnabled`(constexpr), `Renderer::AddViewResult`가 `FillViewConstants` 뒤 `ViewFlagPrimitiveAlphaHoldout`을 더한다(capture view는 인자 `reflectionCapture`로 끈다).
  - `RenderInstanceAlphaHoldout`(1 << 5) ← RenderSceneSubsystem `PrimitiveComponent::IsHoldout()`.
  - `BatchFlagAlphaHoldout`(base pass 묶음 키)·`InstanceBatch::alphaHoldout` → RendererGpu 그리기 `alphaHoldout` → `MeshDrawFlagAlphaHoldout`.
- 시험:
  - 단위: `AlphaHoldout_EnabledNeedsSupportPropagateAllowAndNoCapture`(16 조합·bit 겹침), `AlphaHoldout_RendererSetsViewFlag`(Renderer 지원 켬·끔 × view 넷 — 전파 끔·허용 끔·Deferred subsurface bit 유지), `RenderMaterial_BasePassBatchesSplitByAlphaHoldout`, `RendererSettings_SupportPrimitiveAlphaHoldoutDefaultsOffAndCanBeTurnedOn`.
  - Sandbox(MaterialSceneAlphaHoldout.cpp): 장면 G의 DefaultLit 큐브에 holdout을 달고 (a)·(b)·(c) 세 판을 그린다. 직접광·그림자 프레임의 Forward+·Deferred 장면 색 넷을 본다. 안쪽 픽셀 하한은 256이고, (a)에서는 안쪽이 (0, 0, 0, 1)이 아니어야 한다(공허한 통과 방지).
- 스펙 정정: 바깥 비교에서 빼는 둘레를 경계 1 픽셀에서 holdout 큐브 안쪽 픽셀로부터 2 픽셀로 넓혔다. CPU 분류에서 경계 픽셀은 Miss라, 안쪽에서 2 픽셀이면 경계 픽셀과 그 바깥 이웃까지 빠진다.
- 빌드·시험은 묶음 끝에 한 번 한다(미빌드).

### 46.6 HO3 세부(개정 465)

**UE 동작.**
- **환경 플래그.** view 상수 `EnvironmentComponentsFlags`(R/SceneRendering.cpp:1743–1775, Engine/Shaders/Shared/EnvironmentComponentsFlags.h)다. 하늘 대기(그릴 때)·구름(그릴 때)·height fog(장면에 있을 때)마다 holdout bit = 컴포넌트 holdout ∧ show flag AllowPrimitiveAlphaHoldout이다. 지원·전파와 무관하다. RenderInMain bit도 같은 word에 있다.
- **안개 pass.** R/FogRendering.cpp:551–570과 S/HeightFogPixelShader.usf:207–216이다.
  - 전파가 켜지면 PS alpha = 1 − T(coverage)이고, 색 blend는 One·InvSrcAlpha(= dst × T)다.
  - alpha blend는 안개 holdout ∧ view holdout 켬이면 One·InvSrcAlpha(a = coverage + a × T — 안개가 뚫린다)이고, 아니면 Zero·InvSrcAlpha(a × T — 안개가 배경을 가린다)다.
  - 전파가 꺼지면 지금 그대로다(RGB만, One·SrcAlpha).
- **안개 색 0.** 안개 holdout ∧ view holdout 켬이면 해석 안개 색(`GetExponentialHeightFog` — S/HeightFogCommon.ush:410–415)과 볼륨 안개 조회·받은 안개 색(`CombineVolumetricFog` :576–581 — 볼륨 안개가 없어도)이 0이다. 투과는 그대로다. 공용 함수라 반투명·구름의 안개도 같다.
- **대기 pass.** R/SkyAtmosphereRendering.cpp:1995–2113, S/SkyAtmosphere.usf:879–907이다.
  - 전파(`bPropagateAlphaNonReflection` = 전파 ∧ 반사 capture 아님)면 PS alpha = 1 − 회색 T이고, 대기 holdout ∧ view holdout 켬이면 휘도가 0이다.
  - 하늘 픽셀(먼 깊이)은 전파면 alpha 1(완전 불투명 — sky dome mesh와 같게)이다. 대기 holdout ∧ view holdout 켬이면 예외다.
  - blend는 안개와 같은 셋이다. holdout blend 조건은 전파 ∧ 대기 컴포넌트 holdout이다(host가 view holdout 켬을 보지 않는다).
- **AP 볼륨.** 대기 holdout bit면(실시간 capture 360 방식 아님) 내산란이 0이다(S/SkyAtmosphere.usf:1693–1699 `RenderCameraAerialPerspectiveVolumeCS`). 전파·지원 조건은 없다.
- **머티리얼 대기 노드.** `SkyAtmosphereViewLuminance`·`SkyAtmosphereAerialPerspective`(S/MaterialTemplate.ush:2410–2414·2446–2450)는 대기 holdout ∧ view holdout 켬이면 0이다. 반투명 base pass의 안개·AP도 같은 함수를 지난다.
- 반투명의 holdout alpha 누적(S/BasePassPixelShader.usf:2634–2710)은 HO4다. 구름 holdout 소비(S/VolumetricCloud.usf:1474·1552·1610·1826)는 VC6i다.

**Rocks.**
- **장면 값.** `RenderHeightFogDesc::holdout`·`RenderSkyAtmosphereDesc::holdout`(기본 끔)을 더한다. 호스트(WorldIntegration)가 HeightFogSettings·SkyAtmosphereSettings의 `holdout`에서 준다. 구름은 이미 `RenderVolumetricCloudDesc::holdout`이 있다.
- **view 마커.** `viewFlags`에 bit 넷을 더한다(Shared/AlphaHoldoutDefinitions.h):
  - bit 8 `ViewFlagPropagateAlpha`: view 전파 ∧ capture view 아님(UE `bPropagateAlphaNonReflection`).
  - bit 16 `ViewFlagSkyAtmosphereHoldout`, bit 32 `ViewFlagVolumetricCloudHoldout`, bit 64 `ViewFlagHeightFogHoldout`: 장면에 있음 ∧ desc holdout ∧ `ViewDesc::allowPrimitiveAlphaHoldout` ∧ capture view 아님.
  - 함수 `EnvironmentHoldoutViewFlags(sky, cloud, fog, allowed, reflectionCapture)`(Renderer/AlphaHoldout.h)가 bit를 만들고 `Renderer::AddViewResult`가 싣는다.
  - UE와 다른 점: capture view는 0이다. UE capture view도 bit를 받지만 소비자가 view holdout 켬(capture는 끔)이나 360 방식 아님으로 걸러 결과가 같다. 정적 반사 capture의 AP 0만 다른데, Rocks capture는 그 경로가 없다.
- **셰이더 도우미.** Common/AlphaHoldout.rsh(View 상수 뒤 include): `ViewPropagatesAlpha()`, `ViewPrimitiveAlphaHoldout()`(bit 4), `SkyAtmosphereHoldoutActive()`·`HeightFogHoldoutActive()`(환경 bit ∧ bit 4). MeshPassCommon의 `MeshPassPrimitiveAlphaHoldout`도 이 도우미를 쓴다.
- **합성 blend.** `EnvironmentAlphaBlend { Rgb, Propagate, Holdout }`(Renderer/AlphaHoldout.h)와 그 blend 값(`EnvironmentAlphaBlendState`)이다.
  - Rgb: 지금 값(RGB, One·SrcAlpha).
  - Propagate: RGBA, 색 One·InvSrcAlpha, alpha Zero·InvSrcAlpha.
  - Holdout: RGBA, 색 One·InvSrcAlpha, alpha One·InvSrcAlpha.
  - 안개: `HeightFogAlphaBlendFor(viewFlags)` = 전파 bit 없으면 Rgb, 안개 holdout ∧ bit 4면 Holdout, 아니면 Propagate다.
  - 대기: `SkyAtmosphereAlphaBlendFor(viewFlags)` = 전파 bit 없으면 Rgb, 대기 holdout bit면 Holdout(UE host처럼 bit 4는 보지 않는다), 아니면 Propagate다.
  - `HeightFogInputs`·`SkyAtmospherePassInputs`에 blend를 싣고, pass가 pipeline blend를 고른다(pipeline cache 키가 blend를 포함한다).
- **안개 셰이더.** HeightFog.rsh 해석 안개 결과와 VolumetricFogCommon.rsh `CombineVolumetricFog` 결과는 `HeightFogHoldoutActive()`면 rgb가 0이다(투과 그대로, 볼륨 안개 없어도). HeightFogPass.rsf는 전파면 alpha = 1 − T를 낸다. 비주입 지역 안개 볼륨은 그 뒤에 더하므로 그대로 남는다(UE의 별도 LFV pass와 같다).
- **대기 셰이더.** SkyAtmospherePass.rsf에서 전파면 alpha = 1 − T이고, `SkyAtmosphereHoldoutActive()`면 휘도 0이다. 하늘 픽셀(깊이 0)은 전파 ∧ ¬`SkyAtmosphereHoldoutActive()`면 alpha 1이다.
  - SkyAtmosphereLuts.rsf AP 볼륨 CS는 `ViewFlagSkyAtmosphereHoldout`이고 360 방식이 아니면 내산란(합·Mie·Rayleigh 분리)이 0이다(투과 그대로).
  - TranslucentPass.rsf `TranslucentFog`는 `SkyAtmosphereHoldoutActive()`면 AP rgb가 0이다(안개 색은 공용 함수로 0).
- **범위 밖.** 구름 합성·구름 위 안개·AP(VC6i — 구름 bit는 이 단계가 싣는다), 반투명 alpha 누적(HO4), 머티리얼 대기 노드(Rocks에 아직 없다 — 생기면 같은 조건으로 0), 지역 안개 볼륨 holdout(UE에 없다).
- **시험.**
  - 단위:
    - `EnvironmentHoldoutViewFlags` 조합(장면 있음·holdout·허용·capture).
    - blend 선택 두 함수의 테이블과 blend 값 셋.
    - Renderer view 마커(안개·대기 holdout desc, 전파 bit, 허용 끔).
    - 호스트 desc 변환(안개·대기 holdout).
  - Sandbox 장면 EH(형식 넷, Forward+·Deferred view, Unlit 상수 큐브 하나, 배경은 하늘): 안개 판은 장면 E 안개, 대기 판은 장면 E 대기와 대기 광원 둘이다.
    - E0: 안개 없음, 전파 켬. 큐브 색 기준이다.
    - E1: 안개, 전파 끔. E2: E1 + 안개 holdout → E1과 byte 같다(안개 holdout은 전파·holdout 켬에서만 효과).
    - E3: 안개, 전파 켬. 큐브 a는 정확히 0이고, RGB는 E1과 허용 안이다(blend 식 다름 — 절대 2e-3 + 상대 4e-3). 배경 a는 0과 1 사이인 픽셀이 다수(안개가 배경을 가린다)다.
    - E4: E3 + 안개 holdout(지원 켬). 배경 RGB는 0이고 a는 1에서 2e-3 안이다. 큐브 a = coverage가 (0, 1) 안이고, RGB = E0 RGB × (1 − a)가 허용 안이다. E1 − E4 RGB가 허용의 4배를 넘는 큐브 픽셀이 다수(안개 색이 빠졌다)다.
    - E5: E4에서 지원 끔 → E3과 byte 같다(안개 holdout은 view holdout 켬이 필요).
    - A0: 대기, 전파 끔. A1: A0 + 대기 holdout → 하늘 픽셀이 A0과 byte 같다(pass holdout은 전파가 필요). 큐브는 허용 안이다(AP 0 — 이 거리에서 AP는 작다).
    - A2: 대기, 전파 켬. 하늘 픽셀 a는 정확히 0이다(완전 불투명). 큐브 a는 0이다.
    - A3: A2 + 대기 holdout(지원 켬). 하늘 픽셀 RGB는 0이고 a는 1에서 2e-3 안이다. 큐브 RGB = E0 RGB × (1 − a)가 허용 안이다.
    - 하늘·큐브 픽셀은 E0 알파(큐브 0·배경 1)로 나눈다. 이웃 8 픽셀이 같은 쪽이 아닌 경계 픽셀은 뺀다.

**HO3 구현 기록(개정 465).**
- 셰이더:
  - Shared/AlphaHoldoutDefinitions.h: `VIEW_FLAG_PROPAGATE_ALPHA` 8·`VIEW_FLAG_SKY_ATMOSPHERE_HOLDOUT` 16·`VIEW_FLAG_VOLUMETRIC_CLOUD_HOLDOUT` 32·`VIEW_FLAG_HEIGHT_FOG_HOLDOUT` 64(C++ 상수와 Renderer.cpp static_assert).
  - 새 Common/AlphaHoldout.rsh(도우미 다섯). MeshPassCommon.rsh가 include해 `ViewPrimitiveAlphaHoldout()`을 쓴다.
  - HeightFog.rsh·VolumetricFogCommon.rsh(안개 색 0), HeightFogPass.rsf(전파 alpha), SkyAtmospherePass.rsf(전파 alpha·하늘 픽셀 1·holdout 휘도 0), SkyAtmosphereLuts.rsf(AP 내산란 0), TranslucentPass.rsf `TranslucentFog`(AP rgb 0).
- C++:
  - RenderData `RenderHeightFogDesc::holdout`·`RenderSkyAtmosphereDesc::holdout` ← WorldIntegration RenderLightReader.
  - Renderer/AlphaHoldout.h: `EnvironmentHoldoutViewFlags`, `EnvironmentAlphaBlend`, `EnvironmentAlphaBlendState`, `HeightFogAlphaBlendFor`, `SkyAtmosphereAlphaBlendFor`(모두 constexpr).
  - `Renderer::AddViewResult`가 HO2 bit 뒤에 전파 bit와 환경 bit를 싣는다.
  - HeightFogGpu·SkyAtmosphereGpu의 고정 blend(`HeightFogBlend`·`SkyAtmosphereBlend`)를 지우고 inputs `alphaBlend`로 고른다. RendererGpu가 view 상수에서 채운다.
- 시험:
  - 단위: `AlphaHoldout_EnvironmentViewFlags`(32 조합·bit 겹침), `AlphaHoldout_EnvironmentAlphaBlend`(선택 테이블·blend 값 셋), `AlphaHoldout_RendererSetsEnvironmentFlags`(안개·대기 holdout desc × view 셋 — 전파 끔·허용 끔). RenderSceneTests 안개 변환에 `holdout`을 더했다.
  - Sandbox(MaterialSceneEnvironmentHoldout.cpp·장면 id {28, 1, 0}): E0–E5·A0–A3 열 판을 Forward+·Deferred view로 그려 46.6절 대조를 모두 한다. 큐브·하늘 픽셀 하한은 256이다.
- 빌드·시험은 묶음 끝에 한 번 한다(미빌드).
