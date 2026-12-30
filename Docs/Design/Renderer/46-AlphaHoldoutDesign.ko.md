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
| HO5 | 그 밖 소비자: 굴절·물·분리 반투명 합성·광선 축 alpha·굴절 IOR 덮개, DOF·motion blur는 그 단계(PP 카탈로그)에서 같은 규칙 | HO4 |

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
  - BootCVar `render.deferred.support_primitive_alpha_holdout`·`SupportPrimitiveAlphaHoldoutSetting()` → `RendererDesc::supportPrimitiveAlphaHoldout`. Sandbox ScreenRenderer는 기본값(끔)을 쓴다 — 렌더러를 만드는 스레드에 CVar 스냅샷 바인딩이 없어 읽으면 Fatal이다(개정 517, graphics self-test에서 확인). 호스트 연결은 24.4절 RS-T6 목록이다.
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

### 46.7 HO4 세부(개정 466)

**UE 동작.**
- **반투명 holdout 판정.** 픽셀 셰이더의 `bIsHoldout`은 AlphaHoldout 블렌드면 늘 참이고, 아니면 primitive holdout 플래그 ∧ view holdout 켬이다(S/BasePassPixelShader.usf:1005–1009).
- **보통 반투명 pass의 holdout 출력.** `bIsHoldout`이면 출력이 (0, 0, 0, Opacity)다(ThinTranslucent는 surface coverage, :2596–2632). 블렌드 모드의 블렌드는 그대로라 색은 배경 × (1 − Opacity)가 되고(Modulate는 검정, Additive는 그대로), alpha는 블렌드대로 바뀐다. dual-source의 둘째 출력(투과 곱)은 그대로다.
- **AlphaHoldout 블렌드.** 보통 pass 블렌드는 색 Zero·InvSrcAlpha, alpha One·InvSrcAlpha다(R/TranslucentRendering.cpp:2482–2486). 색은 배경 × (1 − Opacity), alpha는 Opacity + a × (1 − Opacity)다. 출력이 위 holdout 출력이라 지원·전파와 무관하게 같은 결과다.
- **holdout 누적 pass(`TPT_TranslucencyHoldout`).** view holdout 켬이면 반투명을 모두 그린 뒤 한 번 더 그린다(R/TranslucentRendering.cpp:2242–2246, BasePassRendering.cpp:2025–2042).
  - 대상: 분리 반투명 텍스처(RGBA16F, clear 검정). 그리기 전에 반투명 앞 장면 색 복사본의 alpha를 rgb에 넣고 a를 1로 둔다(`CopyBackgroundVisibilityPS` FromSceneColor — :1971–1977, ComposeSeparateTranslucency.usf:129–132).
  - 그리기: 깊이 시험(NearOrEqual, 쓰기 없음)과 블렌드 색 One·SrcAlpha, alpha Zero·SrcAlpha다(모든 반투명 블렌드 모드 — :2358–2367·:2450–2489, Additive만 보통 블렌드).
  - 출력(:2634–2702): 픽셀마다 배경 가시도 더하기 `bvAdd`, 경로 투과 곱 `ptMul`, 안개 덮개 `cov`를 정한다.
    - ThinTranslucent: (holdout ? coverage : 0, 1 − coverage, coverage).
    - AlphaHoldout: (Opacity, 1 − Opacity, Opacity).
    - Translucent: (holdout ? Opacity : 0, 1 − Opacity, Opacity).
    - Additive: (0, 1, 0). Modulate: (holdout ? Opacity : 0, 1 − Opacity, Opacity)이고 안개 투과는 제곱이다.
    - AlphaComposite: 기본값 (0, 1, 0)이다(목록에 없다).
    - 안개 holdout(환경 플래그)이면 `fogAdd` = cov × (1 − 안개 투과)이고 아니면 0이다. 출력 rgb = fogAdd + bvAdd × 안개 투과, a = ptMul이다.
  - 누적 결과: rgb = 뒤 → 앞으로 bv = 출력 + bv × ptMul(배경 가시도), a = 남은 경로 투과다.
- **합성(BeforeDOF, 기본).** 누적 pass 바로 뒤에 장면 색 alpha = saturate(누적 r)로 덮는다(:2026–2031, `ComposeToSceneColorAlpha` — 색 Zero·One, alpha One·Zero). `r.Translucency.Holdout.Location` 1(AfterDOF)은 DOF 뒤 coverage 판(`ComposeHoldoutWithCoveragePS` — 누적 a < 1인 픽셀만)이다.
- 굴절 IOR 머티리얼의 Opacity 1(:2575–2591)은 굴절 소비자라 HO5다. OIT·Substrate·물은 Rocks에 없거나 HO5다.

**Rocks.**
- **반투명 pass 조건(개정 515).** `TranslucentPassNeeded`(RendererShaderTypes)에 AlphaHoldout 블렌드를 더한다. 빠지면 `RendererSupportsMaterial`이 AlphaHoldout 머티리얼을 Unsupported로 거절해 엔진 기본 머티리얼로 그린다(묶음 512 self-test 장면 TH).
- **반투명 묶음 holdout.** `AppendTranslucentBatches`가 인스턴스 `RenderInstanceAlphaHoldout`을 `InstanceBatch::alphaHoldout`에 싣는다(반투명은 인스턴스마다 묶음 하나라 묶음 키가 없다). 그리기 flag `MeshDrawFlagAlphaHoldout`이 반투명에도 붙는다.
- **holdout pass 마커.** 그리기 flag bit 3 `MeshDrawFlagTranslucentHoldoutPass`(Shared/AlphaHoldoutDefinitions.h `MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS` 8)다. `TranslucentBlendPass::Holdout`으로 기록한 그리기에 붙는다(UE `TranslucentBasePass.TranslucencyPass` — 퍼뮤테이션이 아니라 값).
- **블렌드.** `TranslucentBlendFor`에 둘을 더한다:
  - 블렌드 모드 AlphaHoldout: 색 Zero·InvSrcAlpha, alpha One·InvSrcAlpha.
  - pass `Holdout`: 모든 블렌드 모드·ThinTranslucent가 색 One·SrcAlpha, alpha Zero·SrcAlpha다. UE와 다른 점: Additive도 이 블렌드다(UE는 보통 Additive 블렌드라 누적 a가 0이 된다). 출력이 (0, 1)이라 r은 같고 a(경로 투과)만 바르게 남는다. a는 AfterDOF 합성만 읽는다.
- **TranslucentPass.rsf.**
  - `TranslucentHoldout()` = AlphaHoldout 블렌드 ∨ `MeshPassPrimitiveAlphaHoldout()`.
  - holdout pass(그리기 flag)면 위 UE 식으로 (fogAdd + bvAdd × 안개 투과, ptMul)을 낸다. 안개 holdout은 `ViewFlagHeightFogHoldout` bit(UE `IsExponentialFogHoldout`)다. 안개 투과는 `TranslucentFog`의 a다(Modulate는 제곱). dual-source 판의 둘째 출력은 1이다(블렌드가 읽지 않는다).
  - 보통 pass에서 `TranslucentHoldout()`이면 첫째 출력이 (0, 0, 0, coverage)다(coverage는 Opacity, ThinTranslucent는 surface coverage). dual-source 둘째 출력은 그대로다.
- **누적 pass(RendererGpu).** view `viewFlags`에 `ViewFlagPrimitiveAlphaHoldout`이 있고 반투명 batch가 있으면:
  - 대상 `TranslucencyHoldout`(장면 크기·view 표본 수·RGBA16Float)을 만든다.
  - 초기화 pass(`AddTranslucentHoldoutInitPass` — 엔진 셰이더 TranslucentHoldoutInitPixel·MSAA 판)를 첫 반투명 pass 앞에 넣는다. 장면 색의 a(MSAA면 표본 평균)를 rgb에, 1을 a에 쓴다. view 사각형만 쓰고 밖은 clear 검정이다.
  - 누적 pass `Renderer.TranslucentHoldout`이 view 반투명 batch 전부(분리 묶음 전 순서 — 뒤 → 앞)를 깊이 시험(읽기 전용 깊이)과 `TranslucentBlendPass::Holdout`으로 그린다. AfterMotionBlur 묶음도 깊이 시험을 한다(UE holdout pass도 깊이 시험).
  - 합성 pass(`AddTranslucentHoldoutComposePass` — TranslucentHoldoutComposePixel·MSAA 판)가 AfterMotionBlur 그리기 뒤, 굴절 앞에서 장면 색 alpha만 saturate(누적 r)로 쓴다(쓰기 mask A — UE의 색 Zero·One과 같다). MSAA면 누적 표본 평균이다.
  - 셰이더 파일은 Translucency/TranslucentHoldout.rsf, 파라미터 구조체는 `TranslucentHoldoutInputParameters`(Texture2D)·`TranslucentHoldoutInputMsaaParameters`(Texture2DMS) 둘을 두 PS가 같이 쓴다. 모듈은 Renderer/TranslucentHoldoutGpu.h다(장면 색 복사와 같은 꼴).
  - AfterDOF 합성(`r.Translucency.Holdout.Location` 1)은 DOF가 생기는 단계(PP 카탈로그 PC1)에서 CVar와 함께 들인다. 그 전에는 BeforeDOF 하나다.
- **머티리얼 진단.** MPQ-AlphaHoldout을 지운다: `MaterialPrerequisite::AlphaHoldout`을 빼고 LightBake를 12로 당긴다(수 13). `CollectUsedPrerequisites`는 AlphaHoldout 블렌드를 보고하지 않는다. MaterialEnums.h TODO를 지우고, UnrealExchange는 `BLEND_AlphaHoldout`을 `AlphaHoldout`으로 옮긴다(MaterialSystem 19.4.1절·UnrealExchange 8장 문구도 고친다).
- **범위 밖.** 굴절 IOR Opacity 1·분리 반투명 합성 alpha·물(HO5), AfterDOF 합성(PC1), OIT(Rocks에 없다).
- **시험.**
  - 단위:
    - `TranslucentBlendFor`의 AlphaHoldout 블렌드와 Holdout pass 블렌드(블렌드 모드 다섯·Thin 둘).
    - `AppendTranslucentBatches`가 holdout 인스턴스를 `alphaHoldout`으로 싣는다.
    - 진단: AlphaHoldout 블렌드 머티리얼·인스턴스 override가 선행을 보고하지 않는다. 선행 ID 테이블이 13이다. UnrealExchange `BLEND_AlphaHoldout` → `AlphaHoldout`.
  - Sandbox 장면 TH(형식 넷, Forward+·Deferred view, 전파 켬): Unlit 상수 큐브(뒤)와 그 앞 반투명 큐브(위로 치우쳐 큐브와 하늘에 걸친다)다. 새 시험 머티리얼 M_AlphaHoldout(Unlit, AlphaHoldout, emissive (0.9, 0.2, 0.1), opacity 0.35 — M_Translucent와 같은 값)을 쓴다.
    - R0: 반투명 없음. T0: M_Translucent. T1: T0 + 인스턴스 holdout(지원 켬). T2: M_AlphaHoldout(holdout 플래그 없음, 지원 켬). T3: T2에서 지원 끔. T4: T1에서 지원 끔.
    - 픽셀 분류: R0 a(0 큐브·1 하늘) × T0 RGB가 R0과 다른가(반투명 덮음)로 넷이다. 3×3 이웃이 같은 분류가 아닌 픽셀은 뺀다. 넷 모두 256 픽셀 이상이다.
    - T0: 하늘 덮음 a = 1 − 0.35, 큐브 덮음 a = 0이다(공허한 통과 방지 — 반투명이 a를 바꾼다).
    - T1: 하늘 덮음 RGB 0·a 1, 큐브 덮음 RGB = R0 × 0.65·a 0.35, 덮지 않은 픽셀은 R0과 허용 안이다.
    - T2·T3: T1과 허용 안이다(AlphaHoldout 블렌드는 지원과 무관).
    - T4: T0과 허용 안에서 같다(holdout 인스턴스는 지원이 필요). 개정 516: T0은 지원이 켜져 장면 alpha를 holdout 누적 pass로, T4는 반투명 블렌드로 만들어 half 반올림이 1 ulp 다를 수 있다(묶음 512 self-test — alpha 0.65039 대 0.64990). 다른 판 대조와 같은 허용(절대 2e−3 + 상대 4e−3)으로 본다.

**HO4 구현 기록(개정 466).**
- 셰이더:
  - Shared/AlphaHoldoutDefinitions.h: `MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS` 8(C++ `MeshDrawFlagTranslucentHoldoutPass`와 Renderer.cpp static_assert).
  - TranslucentPass.rsf: `TranslucentHoldout()`(AlphaHoldout 블렌드는 늘 참, 아니면 `MeshPassPrimitiveAlphaHoldout()`)과 `TranslucentHoldoutAccumulation`. holdout 반투명은 (0, 0, 0, coverage)를 내고, 누적 pass 그리기는 (안개 가산 + 배경 가시도 가산 × 안개 투과, 경로 투과)를 낸다.
  - 새 Translucency/TranslucentHoldout.rsf: 초기화(a → rgb, 1 → a)·합성(saturate(r) → a) pixel과 MSAA 표본별 판.
- C++:
  - `TranslucentBlendPass::Holdout`과 AlphaHoldout 블렌드 상태(TranslucencyComposition).
  - 새 TranslucentHoldoutGpu.h/.cpp: 셰이더 열기·초기화 pass·합성 pass(쓰기 마스크 alpha).
  - InstanceBatches가 반투명 batch에 `alphaHoldout`을 싣는다. RendererGpu가 primitive holdout view에서 첫 반투명 앞에 초기화, 왜곡 앞에 누적 pass(모든 반투명 batch)와 합성을 더한다.
  - 머티리얼: MPQ-AlphaHoldout 선행 조건을 지웠다. 번역기 `CheckAlphaHoldoutRules`가 Surface 도메인 AlphaHoldout의 Unlit·BeforeDOF 규칙을 진단한다. UnrealExchange가 `BLEND_AlphaHoldout`을 옮긴다.
- 시험:
  - 단위: `AlphaHoldout_TranslucentBlends`(블렌드 상태 테이블), `RenderMaterial_TranslucentBatchesCarryAlphaHoldout`, `MaterialSurface_AlphaHoldoutRules`, MaterialAssetTests 그리기 가능 확인, UnrealExchange 매핑.
  - Sandbox(MaterialSceneTranslucentHoldout.cpp·장면 id {29, 1, 0}·새 머티리얼 M_AlphaHoldout): R0·T0–T4 여섯 판을 Forward+·Deferred view로 그려 46.7절 대조를 모두 한다.
- 빌드·시험은 묶음 끝에 한 번 한다(미빌드, TestContent 재쿠킹 필요).

### 46.8 HO5 세부(개정 468)

**UE 동작.**
- **굴절 합성.** 굴절 Merge pass는 view 하나라도 primitive holdout이면 블렌드가 색 One·Zero, alpha Zero·One이다(R/DistortionRendering.cpp:969–973). 장면 색 alpha(holdout 합성 결과)를 그대로 둔다.
- **분리 반투명 합성.** `ComposeSeparateTranslucency`는 view primitive holdout이면 `bPassthroughAlpha`가 참이다(R/TranslucentRendering.cpp:797·924). 셰이더는 그때 출력 a = 장면 색 a다(S/ComposeSeparateTranslucency.usf:101–104). 아니면 a = S.a × a × 평균(T)이다. ComposeToSceneColorAlpha(holdout 합성 자체)만 거짓이다. AfterDOF·AfterMotionBlur 합성(PostProcessing.cpp) 모두 같은 함수다.
- **물.** SingleLayerWater 머티리얼은 불투명 base pass라 HO2와 같은 holdout 출력이다(MRT0 (0, 0, 0, 1)·GBuffer 0 — S/BasePassPixelShader.usf:2598–2630). GBuffer shading model이 0(Unlit)이라 물 합성(SingleLayerWaterRendering.cpp:1814·1842 — CW_RGB)이 그 픽셀을 건너뛴다.
- **광선 축.** bloom 적용은 CW_RGB 가산이다(R/LightShaftRendering.cpp:532). alpha를 건드리지 않는다. 가림 값은 tone map이 색에만 곱한다.
- **굴절 IOR Opacity.** Translucent 블렌드(Substrate 아님) 머티리얼이 굴절 방식 IndexOfRefraction·IndexOfRefractionFromF0이고 IOR이 0·1이 아니면 holdout 계산의 Opacity가 1이다(S/BasePassPixelShader.usf:2576–2594 — 경로 추적과 맞춤). IOR은 굴절 입력 x거나 F0에서 얻은 값(`DielectricF0RGBToIor(ComputeF0(Specular, BaseColor, Metallic))`)이다. 이 Opacity는 보통 pass의 holdout 출력과 누적 pass의 bvAdd·ptMul(holdout이 아닌 primitive의 ptMul 포함)에 쓰인다. ThinTranslucent는 surface coverage를 쓰므로 영향이 없다.

**Rocks.**
- **굴절 적용.** `DistortionApplyInputs::preserveAlpha`(view `viewFlags`에 `ViewFlagPrimitiveAlphaHoldout`)면 적용 pass(1표본·MSAA·분리 합성판 모두)의 쓰기 mask가 RGB다. 적용 pass는 장면 색에 제자리로 쓰므로 UE Merge의 alpha Zero·One과 같다. 쓰기 mask는 `DistortionApplyWriteMask(preserveAlpha)`(constexpr)가 정한다.
- **분리 반투명 합성(PS).** `TranslucencyComposeInputs::passthroughAlpha`면 새 진입점 `TranslucencyComposePassthroughPixel`·`TranslucencyComposePassthroughMsaaPixel`(같은 원문·같은 파라미터 구조체)을 쓴다. 출력 a = S.a다. RendererGpu는 AfterDOF·AfterMotionBlur 합성 모두 view holdout 플래그로 고른다.
- **분리 반투명 합성(TAA 뒤 CS).** `PostTranslucencyComposeConstants`에 `alpha`(x = passthrough 0·1)를 더한다(48 byte). `PostChainInputs::passthroughTranslucencyAlpha`가 정하고 렌더러가 view holdout 플래그로 채운다.
- **물.**
  - `AppendInstanceBatches`가 SingleLayerWater pass에도 `BatchFlagAlphaHoldout`을 나눈다(그리기 flag 하나 — base pass와 같다). RendererGpu가 물 그리기에도 `MeshDrawFlagAlphaHoldout`을 붙인다.
  - SingleLayerWaterPass.rsf: `MeshPassPrimitiveAlphaHoldout()`이면 Forward+ 출력은 (0, 0, 0, 1)이다. Deferred 출력은 (0, 0, 0, 1)이고 GBuffer는 Unlit 부호화라 물 합성(`shadingModel == SingleLayerWater` 판정)이 건너뛴다.
- **광선 축.** 이미 쓰기 mask RGB(LightShaftGpu.cpp — UE와 같다)라 바꾸지 않는다.
- **굴절 IOR 덮개.** TranslucentPass.rsf의 holdout 덮개(`holdoutCoverage`)를 Translucent 블렌드·ThinTranslucent 아님·`MATERIAL_REFRACTION_INDEX_OF_REFRACTION`(굴절 입력 x)·`MATERIAL_REFRACTION_INDEX_OF_REFRACTION_FROM_F0`이고 IOR ∉ {0, 1}이면 1로 둔다. F0 IOR 식은 굴절 누적 pass와 같은 공용 함수 `DistortionIorFromF0`(Distortion/DistortionCommon.rsh)로 옮긴다.
- **범위 밖.** DOF·motion blur는 PP 카탈로그(PC1·PC4), AfterDOF holdout 합성(coverage 판)은 PC1, 구름은 VC6i다. Lumen·hair·OIT·Substrate는 Rocks에 없다.

**시험.**
- 단위:
  - `DistortionApplyWriteMask`(둘), PostTranslucencyComposeConstants 크기 48.
  - 셰이더 타입: 표본별 짝 시험에 `TranslucencyComposePassthroughMsaaPixel`과 HO4 `TranslucentHoldoutInitMsaaPixel`·`TranslucentHoldoutComposeMsaaPixel`을 더한다.
  - 묶음: SingleLayerWater 묶음이 holdout 인스턴스를 나눠 `alphaHoldout`을 싣는다.
- Sandbox 장면 TH에 판 셋을 더한다(R0·T0 분류 그대로):
  - T5: 반투명 큐브를 M_RefractionIor(opacity 0, IOR 1.33)·holdout 인스턴스로, view 분리 반투명 켬(굴절 분리 합성판 경로). 덮은 픽셀은 RGB 0·a 1이다(IOR 덮개 1, 굴절 합성이 alpha 보존). 덮지 않은 픽셀은 R0과 허용 안이다.
  - T6: 반투명 큐브를 M_TranslucentAfterDof(같은 색·opacity 0.35)·holdout 인스턴스로. 모든 분류가 T1과 허용 안이다(AfterDOF 합성 passthrough).
  - W0: 반투명 없음, 뒤 큐브를 M_Water·holdout 인스턴스로. 큐브 픽셀은 RGB 0·a 1, 하늘 픽셀은 R0과 허용 안이다.

**HO5 구현 기록(개정 468).**
- 셰이더:
  - TranslucencyCompose.rsf: 진입점 `TranslucencyComposePassthroughPixel`·`TranslucencyComposePassthroughMsaaPixel`(α = S.a). PostTranslucencyCompose.rsf: `alpha.x`가 1이면 α = S.a.
  - SingleLayerWaterPass.rsf: holdout이면 Forward+ (0, 0, 0, 1), Deferred (0, 0, 0, 1)·GBuffer Unlit.
  - DistortionCommon.rsh `DistortionIorFromF0`(DistortionPass.rsf가 같이 쓴다). TranslucentPass.rsf `TranslucentRefractionHoldoutCoverage`가 Translucent 블렌드의 holdout 덮개를 IOR ∉ {0, 1}이면 1로 둔다.
- C++:
  - `DistortionApplyInputs::preserveAlpha`·`DistortionApplyWriteMask`, `TranslucencyComposeInputs::passthroughAlpha`·`TranslucencyComposeShaders::passthrough`, `PostTranslucencyComposeConstants::alpha`(48 byte)·`PostChainInputs::passthroughTranslucencyAlpha`. RendererGpu가 셋 모두 view `ViewFlagPrimitiveAlphaHoldout`으로 채운다.
  - `AppendInstanceBatches`가 SingleLayerWater pass에도 holdout 묶음 flag를 나누고 물 그리기에 `MeshDrawFlagAlphaHoldout`을 붙인다.
- 시험:
  - 단위: `AlphaHoldout_ConsumersPreserveAlpha`, `RenderMaterial_WaterBatchesSplitByAlphaHoldout`, 셰이더 타입 시험(총수 144, MSAA 짝에 alpha 통과·HO4 판 — HO4·VC6g 때 빠진 수도 바로잡았다).
  - Sandbox 장면 TH에 T5(굴절 IOR)·T6(AfterDOF)·W0(물) 판을 더했다(아홉 판).
- TAA 뒤 AfterMotionBlur 합성의 alpha 통과는 GPU 시험이 없다(장면 TH에 TAA view가 없다 — RS-T26과 같은 자리).
- 빌드·시험은 묶음 끝에 한 번 한다(미빌드).
