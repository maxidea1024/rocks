# 렌더러(Renderer) 설계 — 34. RS10 설계(screen-space 반사·contact shadow·간접광 합성)

[목차로](README.ko.md)

## 34. RS10 설계(2026-12-13, 개정 280)

17절 RS10 행(screen-space: SSR·contact shadow, Forward+ 보조 출력, 간접광 합성(F12) — 선행 RS2·RS6)의 구현 설계다. UE 5.8 고전 경로(Substrate·ray tracing·Lumen 밖)를 따른다. 원문은 `R/` = `Engine/Source/Runtime/Renderer/Private/`, `SH/` = `Engine/Shaders/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`이다.

### 34.1 UE 경로

**SSR — 켜는 조건.** `ShouldRenderScreenSpaceReflections`(R/ScreenSpaceRayTracing.cpp:165–201): show flag, `ReflectionMethod != None`, reflection capture view 아님, view state 있음, `r.SSR.Quality > 0`(기본 3 — :44–55), `ScreenSpaceReflectionIntensity ≥ 1`(%), **데스크톱 forward면 끔**(:195). 후처리 기본값(EN/Private/Scene.cpp:663–665): `ScreenSpaceReflectionIntensity` 100(0–100 %), `ScreenSpaceReflectionQuality` 50(0–100), `ScreenSpaceReflectionMaxRoughness` 0.6(0.01–1). `r.SSR.MaxRoughness` −1(덮지 않음).

**SSR — 품질**(`GetSSRQualityForView` :749–776): PP 품질 ≥ 80 ∧ cvar ≥ 4 → Epic, ≥ 60 ∧ ≥ 3 → High, ≥ 40 ∧ ≥ 2 → Medium, 그 밖 Low. 기본(PP 50, cvar 3)은 **Medium**이다. 셰이더(SH/SSRT/SSRTReflections.usf:198–218): Low 8 step·1 ray·거울, Medium 16 step·1 ray(denoiser 출력일 때만 GGX — 기본은 거울), High 8 step·4 ray·GGX, Epic 12 step·12 ray·GGX. 여러 ray인데 roughness < 0.1이면 step = min(step × ray, 24), ray 1, 거울(:234–238).

**SSR — 입력·추적.**
- 추적 색(:1029–1056): 이전 프레임 TAA/TSR 출력(`TemporalAAHistory.RT[0]`, 점 sampler)과 노출 보정 `View.PreExposure / PrevViewInfo.SceneColorPreExposure`(:1179). history가 없으면 현재 장면 색(보정 1, velocity 대신 중간 회색). `PrevScreenPositionScaleBias` = (Ext.x/2/Buf.x, −Ext.y/2/Buf.y, (Ext.x/2 + Off.x)/Buf.x, (Ext.y/2 + Off.y)/Buf.y)(:1150–1175).
- 현재 프레임 furthest HZB(:1185), GBuffer 법선·깊이·roughness(ClearCoat는 lerp(roughness, coat roughness, coat))·shading model(SSRTReflections.usf:29–43·151–169). roughness fade = min(roughness × `RoughnessMaskScale` + 2, 1), `RoughnessMaskScale` = −2/MaxRoughness × (품질 < High ? 2 : 1)(R:314–324, usf:45–49) — fade ≤ 0이거나 shading model 0이면 끝(:176–179).
- ray(여러 ray): `StepOffset = IGN(SvPosition, StateFrameIndexMod8) − 0.5`, GGX visible 표본(`Hammersley16`, `Rand3DPCG16`), 거울은 reflect(−V, N)(:222–254·374).
- `RayCast`(SH/SSRT/SSRTRayCast.ush:630–672): `SlopeCompareToleranceScale` 4, WorldTMax = 장면 깊이, 화면 끝까지 늘림, HZB 시작 mip 1. ray 끝 = 시선 z < 0이면 min(−0.95 × 깊이 / dir.z, TMax)(:83). `CompareTolerance = max(|step.z|, (start.z − depth.z) × 4) × Step`(:118·279). 4개 묶음 표본, 2 표본마다 mip += (8/NumSteps) × roughness(:400–429), 맞음 = |표본 z − HZB z + tol| < tol ∧ HZB ≠ 먼 값(:453), 맞은 곳은 직전 빗나감과 선형 보간(:572–606).
- 맞으면 velocity로 이전 화면 좌표(`ClipToPrevClip`, velocity가 있으면 빼기 — RayCast.ush:696–713), vignette = min(f(this), f(prev)), f = saturate(1 − dot(v, v)), v = saturate(|화면| × 5 − 4)(:674–681), 색은 NaN·음수 0, a = 1(:727–736).
- 출력 `PF_FloatRGBA`(지움 0): 여러 ray는 rgb × 1/(1 + 휘도) 평균 뒤 × 1/(1 − 휘도)(:320–344), 끝에 × fade × intensity(×0.01), rgb × 노출 보정(:401–404). **A = 맞음 비율**이다.

**SSR — 시간 필터.** `r.SSR.Temporal` 0, TAA/TSR view는 SSR 시간 pass가 없다(`IsSSRTemporalPassRequired` — :221). AA가 시간 방식이 아니면 TAA pass(`ETAAPassConfig::ScreenSpaceReflections`, history `SSRHistory`)를 돌린다(R/IndirectLightRendering.cpp:2266–2326). denoiser는 `r.SSR.ExperimentalDenoiser` 0이라 쓰지 않는다(:2273).

**반사 합성(F12 — "ReflectionEnvironmentAndSky").** `AddSkyReflectionPass`(R/IndirectLightRendering.cpp:1919): 장면 색에 One·One 가산, 하늘 픽셀 제외, Unlit·Hair 제외(SH/ReflectionEnvironmentPixelShader.usf:650–653). `ReflectionEnvironment`(:144–291): capture 방향은 off-specular peak, `Lighting.rgb = SSR.rgb; Lighting.a = 1 − SSR.a`, AO = GBufferAO × 화면 AO, specular occlusion = saturate(pow(NoV + AO, roughness²) − 1 + AO)를 **a에만** 곱하고, rgb += PreExposure × (capture under 연산 → sky), 끝에 × EnvBRDF(ClearCoat 따로). 순서는 SSR(위) → capture → sky다. 같은 pass가 sky 확산(`ReflectionEnvironmentSkyLighting`)도 더한다.

**프레임 순서**(R/DeferredShadingRenderer.cpp): HZB(occlusion — 깊이 뒤) → base → 화면 AO → `RenderLights` → `RenderDeferredReflectionsAndSkyLighting`(SSR 추적·시간·합성, :3529) → 안개·반투명 → 후처리 TAA(다음 프레임 SSR 입력).

**데스크톱 forward.** SSR 없음(위), contact shadow 없음(`SUPPORT_CONTACT_SHADOWS (MATERIAL_CONTACT_SHADOWS && !FORWARD_SHADING)` — SH/ForwardLightingCommon.ush:8, forward 그림자 projection에도 없음 — R/LightGridInjection.cpp:2045–2141). base pass는 capture + sky × EnvBRDF × 간접 occlusion이다.

**모바일 SSR**(R/MobileSSR.cpp, SH/MobileSSR.ush:29–58): `r.Mobile.ScreenSpaceReflections` 0(forward 전용·ReadOnly), 모바일 deferred는 full depth prepass면 자동. TAA history가 있어야 하고, base pass(또는 모바일 deferred 셰이딩) 픽셀마다 거울 ray 하나를 같은 HZB 추적으로 8(속도 없음)·12(속도 있음) step, roughness ≤ 0.5 × clamp(MaxRoughness, 0.01, 0.6), fade = saturate(2 − W × roughness), × vignette × intensity, 합성은 specular IBL × (1 − a) + rgb(MobileLightingCommon.ush:561–570). AA가 시간 방식이 아니면 noise 0·intensity ≤ 0.4.

**contact shadow.** 광원 칸(EN/Classes/Components/LightComponent.h:129–143, 기본 :470–473): `ContactShadowLength` 0(UIMax 0.1), `ContactShadowLengthInWS` false, `ContactShadowCastingIntensity` 1, `ContactShadowNonCastingIntensity` 0. 프리미티브 `bCastContactShadow` 기본 참(GBuffer per-object 비트 0 — SH/DeferredShadingCommon.ush:441–448). `r.ContactShadows` 1. 길이(SH/DeferredLightingCommon.ush:163–185): 그림자 광원(ShadowedBits > 1) ∧ 길이 > 0이면 길이 × (WS ? 1 : `ClipToView[1][1]` × 깊이), 그림자 없는 광원의 Hair 0.2 × 화면 배율, Eye 0.5(world). 추적은 8 step(`ShadowRayCast` — :192, tolerance 배율 2, dither = IGN(픽셀, 프레임 mod 8)), full 해상도 깊이(SH/ScreenSpaceShadowRayCast.ush:9–31·66–99). 맞은 픽셀이 caster면 CastingIntensity, 아니면 NonCastingIntensity, Subsurface 계열(Hair·Eye·profile 제외)은 × (1 − saturate(exp(−density × 거리))), `SurfaceShadow`·`TransmissionShadow` × (1 − occlusion). **광원별 Deferred pass만** 적용한다 — clustered Deferred(`SUPPORT_CONTACT_SHADOWS 0`)·forward·모바일 조명은 없고, 길이 > 0인 광원은 clustered 묶음에서 빠진다(R/LightRendering.cpp:1492–1499).

### 34.2 Rocks 결정

- **반사 합성 pass 분리(RS10a).** Deferred view의 sky·반사 capture 합성을 `DeferredLightingPixel`(30.2절 RS7a2 — 같은 가산 PS)에서 떼어 UE와 같은 별도 가산 pass `ReflectionEnvironmentPixel`(장면 색 One·One, 하늘 픽셀·Unlit·Hair 제외)로 옮긴다. 이유: D3D11·GLES 형식의 단계당 표본 텍스처 16장(결정 RN13)에서 조명 PS가 이미 16장이라 SSR 결과를 더할 자리가 없다. 나눈 뒤 조명 PS는 sky·capture 넷을 덜어 12장, 반사 pass는 깊이·GBuffer A·B·C·D·화면 AO·SSR·sky cube·irradiance·GF·capture 배열·광원 데이터·grid로 13장이다. 산란 켬 view의 profile 픽셀 알파(산란 휘도)는 두 pass가 각자 확산 몫을 가산(One·One)하므로 합이 전과 같다. 식은 그대로라 기존 화면 대조(장면 G–Q)는 허용 안에서 같아야 한다(가산 순서만 바뀐다).
- **SSR(RS10b).** Deferred view만(UE 데스크톱 — Forward+는 아래 RS10d). UE PS 경로(`r.SSR.Compute` 0) 그대로: 품질(설정 `render.ssr.quality` 기본 3, view 후처리 `ssrIntensity` 100·`ssrQuality` 50·`ssrMaxRoughness` 0.6 — `PostSettings`), 추적 색은 그 view의 TAA history(없으면 현재 장면 색 — 빛 합성 전 복사본은 두지 않는다: UE도 현재 색을 그대로 읽는다), HZB는 현재 프레임 furthest(Rocks는 HZB를 조명 뒤에 만든다 — 반사 pass 앞으로 옮길 필요가 없다: 깊이가 끝난 뒤 만들면 같다). 출력 RGBA16F, 반사 pass가 읽는다. 여러 ray 품질(High·Epic)과 GGX 표본도 같은 PS의 정적 갈래로 둔다(UE 퍼뮤테이션 `SSR_QUALITY`). denoiser는 UE 기본 꺼짐이라 두지 않는다(RS-T 목록에 `r.SSR.ExperimentalDenoiser` 대응으로 적는다).
- **SSR 시간 pass(RS10c).** view AA가 시간 방식이 아니면(FXAA·없음) UE처럼 SSR 결과에 TAA pass(UE `ETAAPassConfig::ScreenSpaceReflections`, history `SSRHistory`)를 돌린다. TAA view는 없다 — `RendererGpuDesc::screenSpaceReflectionTemporal`(기본 false, UE `r.SSR.Temporal` 0)이 참이면 TAA view도 돈다. 세부(UE TemporalAA.cpp:313–333·407–480·589·682–838, TemporalAA.usf:121–127·1995–2399):
  - **셰이더**: 새 PS `ScreenSpaceReflectionsTemporalPixel`(`Deferred/ScreenSpaceReflectionsTemporal.rsf`, Deferred 전용) — RS6 TAA CS와 갈래가 거의 겹치지 않아(AA_LERP(UE 8, Rocks 16)·AA_TONE 0·bilinear history·4성분·cross 없음·antighost 없음) 진입점을 나눈다. SSR pass와 같은 장면 extent RGBA16Float(0으로 지움)에 view 사각형만 그린다.
  - **픽셀**: 입력 C(o) = YCoCg(R+2G+B, 2R−2B, −R+2G−B, a — a는 그대로)를 view 사각형 clamp로 Load. 재투영 = 가운데 깊이 하나(cross 없음)의 `clipToPrevClip`, velocity가 쓰였으면 그 값(RS6 TAA와 같은 Rocks velocity 해독). HistoryBlur = sat(2|BackN.x × W| + 2|BackN.y × H|)(velocity 반영 뒤). 필터 F = Σ plus 다섯 w·C(CPU가 정규화한 exp(−2.29 |o − jitter|²) — 4성분, HDR 가중 없음), 상자 = plus 다섯 성분별 min·max(알파 포함). history = 이전 출력의 bilinear(화면 위치를 ±(1 − 1/이전 크기)로 자른 뒤 이전 사각형·extent로 UV), rgb × 노출 보정 뒤 YCoCg, 상자로 clamp(4성분). 선명화 F = lerp(F, C(0), sat(0.5 × HistoryBlur + 1/(1 + (Max.y − Min.y) × 128))). blend = cut이면 1, 아니면 1/16(개정 821 — UE는 1/8). OffScreen(자르기 전 |화면 위치| ≥ 1)·cut이면 history = F. 가중 hw = 1/(H.Y × E + 4), fw = 1/(F.Y × E + 4)(E = 노출 lookup × 1/preExposure), O = (H(1 − b)hw + F b fw) / ((1 − b)hw + b fw), O.a > 0.995면 1, rgb 역변환(÷4), NaN·음수 0, min 65504, rgb에 확률 양자화(2⁻¹⁰ 지수 × Rand3DPCG16(절대 픽셀, 프레임 mod 8).x / 65536 — RS6과 같다).
  - **history·노출**: 출력이 반사 합성 입력이고 그 view의 다음 프레임 history다(extent·사각형·preExposure를 함께 둔다, GTAO 이력과 같은 수명 — 이번 프레임에 이 pass를 돌린 view만 이어지고 historyReset·첫 프레임·직전 프레임에 안 돌았으면 cut). 노출 lookup은 RS6 TAA와 같은 직전 노출 목록(cut에도 남는다 — TAA view만이던 목록을 모든 view로 넓힌다, 없으면 1)이다.
  - **CPU 참조**: `ComputeScreenSpaceReflectionTemporalSetup`(plus 가중치·history UV 사상·자르기 한계·노출 보정)과 `ComputeScreenSpaceReflectionTemporalReference`(같은 식, float).
- **Forward+ SSR(RS10d).** UE 모바일 forward SSR(R/MobileSSR.cpp, SH/MobileSSR.ush:29–58, SH/MobileLightingCommon.ush:18–31·540–606)을 둔다. 데스크톱 forward의 "없음"이 기본이라 기본 화면은 그대로다. 세부:
  - **설정**: UE `r.Mobile.ScreenSpaceReflections`(기본 0, ReadOnly — 플랫폼 ini, 셰이더 퍼뮤테이션 `MOBILE_SSR_ENABLED`)는 컴파일 설정이라 RS9a2 `clearCoatBottomNormal`과 같은 사슬로 둔다: `TargetProfile::shaderSettings.forwardScreenSpaceReflections`(기본 false) → 머티리얼 번역 대상 칸 → 정의 `FORWARD_SCREEN_SPACE_REFLECTIONS`(Forward+ 불투명·masked base pass만 — UE `MOBILE_USE_SSR`의 fully rough 제외·반투명은 `MATERIAL_SSR` 머티리얼만인데 Rocks 머티리얼에 그 칸이 없어 반투명은 RS-T 항목으로 미룬다) → traits fixed 칸 → 쿠킹 매니페스트 `shaderSettings` bit 1 → `RendererGpuDesc::forwardScreenSpaceReflections`, 불일치 머티리얼은 Error 한 번·그리지 않음. 런타임 세기 `RendererGpuDesc::forwardScreenSpaceReflectionIntensity`(기본 −1 — UE `r.Mobile.ScreenSpaceReflections.Intensity`, 0이면 끔).
  - **켜는 조건**(UE `IsMobileSSREnabled`): 그 설정, Forward+ view, `SelectScreenSpaceReflectionQuality`가 Off가 아님(r.SSR.Quality > 0·후처리 세기 ≥ 1), 런타임 세기 ≠ 0. history(아래)나 HZB가 없으면 세기 0·장면 색 검정(UE dummy — 첫 프레임·cut).
  - **입력**: 추적 색은 그 view의 이전 TAA history(점 표본, 보정 1/이전 preExposure — 셰이더 출력 끝에서 × 현재 preExposure). 시간 AA가 아닌 view는 UE처럼 후처리 입력 장면 색을 history 자리에 추출한다(UE PostProcessing.cpp:3484–3499 — RS10d3). HZB furthest는 prepass 켬이면 이번 프레임(base pass 앞 — Rocks 순서와 같다), 끔이면 이전 프레임(이전 사각형으로 UV 배율).
  - **상수**: 새 공유 상수 블록 `ForwardScreenSpaceReflections`(view마다 — UE 모바일 base pass uniform): clipToPrevClip, PrevScreenPositionScaleBias(history 사각형·extent), bilinear UV min·max((사각형 min + 0.5)/extent, (max − 0.5)/extent), HZB UV 배율·역, (세기, 1/이전 preExposure, Z = 0.5 × clamp(MaxRoughness, 0.01, 0.6), W = 2/Z), noise 번호(시간 AA면 프레임 mod 32, 아니면 0 — 그때 런타임 세기 < 0이면 세기 ≤ 0.4). 자원 두 장(HZB·history)은 mesh pass 파라미터에 더한다(SSR 정의가 없는 PS는 묶지 않는다 — D3D11·GLES 머티리얼 텍스처 한도가 두 장 준다, RN13 형식 상한 규칙). 개정 746: D3D11의 상한이 128이 되어(결정 RN13) 지형과 구운 조명 정책의 PS도 SSR을 컴파일한다. 개정 514에서는 렌더러 자원만 17장이라 D3D11 지형에서 뺐다.
  - **픽셀**(forward는 `MOBILE_SSR_QUALITY` 미정의 = 0 갈래 — 8 step, velocity 없음): R = lerp(N, reflect(−V, N), (1 − a)(√(1 − a) + a)), a = r²(off-specular, 정규화하지 않음). cut 프레임이 아니고 세기 > 0, r ≤ Z, Unlit 아님이면 IGN(SvPosition, noise 번호) − 0.5 offset으로 RS10b `RayCast`(8 step, WorldTMax = 장면 깊이, 기울기 4, 화면 끝까지, 시작 mip 1). 맞으면 ThisScreen → ClipToPrevClip로 PrevScreen, vignette = min(f(this), f(prev)), UV를 bilinear min·max로 자르고 점 표본 max(rgb, 0)(NaN 0), SSR = (c, 1) × vignette × 세기 × saturate(2 − W × r), rgb × 1/이전 preExposure. 아니면 0.
  - **합성**: SpecularIBL = IBL × (1 − SSR.a) + SSR.rgb(IBL의 specular occlusion·AO는 SSR에 들어가지 않는다) 뒤 EnvBRDF(UE와 같은 Forward+ EnvBRDFApprox). ClearCoat는 바닥층만, Hair는 버린다, Unlit 제외. half 정밀도(UE MobileSSR.ush half)는 float로 둔다(CPU 참조 대조 — 같은 근사 한계는 주의로만 적는다).
  - **노이즈 주기(개정 808, UE와 다름).** ray 시작의 IGN과 여러 ray의 PCG 씨앗은 프레임 번호를 32로 나눈 나머지를 쓴다(`ScreenSpaceReflectionNoiseCycle`, Deferred와 forward 갈래). UE는 8이다. 8이면 IGN의 여덟 값이 고르게 퍼지지 않아 반이 맞는 곳의 픽셀 평균이 0.375–0.625로 굳는다(표준편차 0.100). 그 값은 카메라가 멈춰도 바뀌지 않아 시간 필터가 지우지 못하고, 밝은 조명이 비친 바닥에 그물무늬로 남는다. 32면 굳는 몫이 0.022다. 조명 확인 방(간접광 끔, Medium, TSR, 1280x720)의 바닥에서 64프레임 평균에 남은 픽셀 간 차이는 8.89에서 6.00으로, `render.ssr.temporal=1`까지 켜면 5.19로 줄고 프레임 간 변화는 3.11에서 1.12가 된다(8비트 값, 그림자 경계가 포함된 구역).
  - **시간 필터의 섞는 비율(개정 821, UE와 다름).** SSR 시간 pass의 blend는 1/16이다. UE는 1/8이다. 주기를 32로 늘리면 굳는 무늬는 줄지만 느린 성분이 생겨, 1/8의 필터를 지난 값이 더 크게 출렁인다. 맞을 확률이 0–1에 고르게 퍼진 픽셀 6000개를 CPU로 계산한 결과다(맞음 1, 빗나감 0, 이웃 상자는 뺐다):

    | 주기 | blend | 64프레임 동안 움직이는 폭 | 굳는 몫(평균과 확률의 차이) |
    |---|---|---|---|
    | 8 | 1/8 | 0.102 | 0.066 |
    | 8 | 1/16 | 0.050 | 0.066 |
    | 32 | 1/8 | 0.195 | 0.017 |
    | 32 | 1/16 | 0.103 | 0.017 |
    | 32 | 1/32 | 0.052 | 0.017 |

    조명 확인 방의 금속(간접광 끔, TAA)에서 많이 변하는 픽셀(상위 2%)의 변화 가운데 58–82%가 8프레임보다 긴 주기였다. 주기를 8로 되돌리면 개정 808이 고친 그물무늬가 다시 생기므로 blend를 낮춘다. 대가는 반사가 바뀔 때 따라가는 시간이 두 배가 되는 것이다(이웃 상자로 자르므로 상자 밖의 옛 값은 남지 않는다).
  - **실제 화면의 확인(2026-12-29).** 조명 확인 방, 간접광 끔, 1280x720, 카메라 고정, 같은 빌드에서 blend만 1/8과 1/16으로 바꿔 구웠다. 금속의 값은 많이 변하는 픽셀의 프레임 간 변화다.

    | 자리 | TAA 1/8 | TAA 1/16 | 반사 끔(TAA) |
    |---|---|---|---|
    | 카트 손잡이 | 9.9 | 9.1 | 9.1 |
    | 서랍 | 6.0 | 5.4 | 5.7 |
    | 패드 | 5.5 | 4.9 | 3.8 |
    | 난간 | 3.0 | 2.5 | 0.9 |
    | 먼 난간 | 4.1 | 3.1 | 1.1 |

    1/16은 8–24% 줄일 뿐이다. 앞의 예상(긴 주기 성분이 절반 넘게 준다)보다 작다. 손잡이와 서랍처럼 1픽셀보다 가는 밝은 선은 반사를 꺼도 같으므로 TAA의 jitter가 원인이고, 난간처럼 넓은 금속에 남은 것이 반사의 노이즈다. TSR에서는 차이가 없다(카트 13.6 대 13.8, TAA보다 심하다). 바닥의 점무늬와 움직이는 카메라의 반사 끌림은 커지지 않아 1/16을 둔다. DLSS는 RTX 컴퓨터에서 사용자가 안정적이라고 확인했다(1/8이던 빌드). 남은 일은 반사 전용 공간 노이즈 제거와 TAA·TSR의 가는 선이다.
    - 안티에일리어싱과 간접광을 모두 끄면 High(광선 4개, 8걸음)가 Medium(1개, 16걸음)보다 더 흔들린다(표준편차 2.16 대 1.44, Ultra 1.51). High는 바닥의 먼 반사도 놓친다(평균 144, Ultra 159). 걸음 수 탓으로 보지만 걸음만 바꿔 재지는 않았다.
  - **CPU 참조**: RS10b `ComputeScreenSpaceReflectionReference`의 추적을 mobile 갈래(8 step·velocity 없음·off-specular·r ≤ Z 컷·saturate(2 − W r))로 넓힌다.
- **contact shadow(RS10e).** Rocks Deferred는 clustered 하나라 UE의 "광원별 pass만" 규칙을 광원 표지로 옮긴다: UE가 clustered 묶음에서 빼는 광원(그림자 광원·directional·원본 길이 > 0·광원 함수 비호환 — 07절 표)만 contact shadow를 평가한다(그림자 없는 광원의 Hair·Eye 묵시 길이 포함). Forward+·반투명은 없다(UE). 세부(UE DeferredLightingCommon.ush:151–243, ScreenSpaceShadowRayCast.ush:9–100 고전 갈래, LightRendering.cpp:158–186·285–307·623–688·1492–1499, DeferredShadingCommon.ush:441–448·619, SceneData.ush:514–519):
  - **자료**: 광원 칸 `contactShadowCastingIntensity`·`contactShadowNonCastingIntensity`(기본 1·0 — `LightComponent`·`RenderLightDesc`에 더한다)와 기존 길이·WS. GPU 광원 데이터에 열째 float4(길이 — WS면 음수(UE 부호 표기), 시전 세기, 비시전 세기, 평가 대상 1·0)를 더한다(`ForwardLightFloat4Count` 10). 평가 대상 = directional ∨ 동적 그림자 ∨ 원본 길이 > 0 ∨ 광원 함수(atlas 밖)다(설정이 꺼져도 원본 길이로 정한다 — UE와 같다). 설정 `RendererGpuDesc::contactShadows`(기본 true — UE `r.ContactShadows` 1)가 꺼지면 길이 0·세기 1·0이다(Eye 묵시 길이는 남는다 — UE).
  - **per-object 비트**: 프리미티브 `castShadow ∧ castContactShadow`(UE proxy)를 mesh draw 표지 `MESH_DRAW_FLAG_CAST_CONTACT_SHADOW`(bit 1)로 싣고 GBuffer pass가 A.a에 (2 × capsule + cast)/3(capsule 0 — Rocks에 없다)을 쓴다(RGB10A2의 2 bit). 읽기는 uint(a × 3.999) & 1이다. Eye 픽셀은 caster가 아니다.
  - **길이**: 동적 그림자 ∧ 길이 > 0이면 |길이| × (WS ? 1 : ClipToView[1][1] × 장면 깊이(직교 1)), 동적 그림자가 없는 Hair는 0.2 × 화면 배율, Eye는 늘 0.5(world).
  - **추적**(8 step): S = (P, 1)·TranslatedWorldToClip, E = S + (L × 길이, 0)·TranslatedWorldToClip, D = S + (0, 0, 길이, 0)·ViewToClip, 허용 = |D.z/D.w − S.z/S.w| / 8 × 2, 시작 깊이 = 재투영 S의 UV에서 다시 읽은 device Z, t = (IGN(SvPosition, 프레임 mod 8) − 0.5)/8 + 1/8부터 1/8씩 누적, 표본 device Z(점, clamp)가 시작과 정확히 다르거나(동적 그림자 없는 Hair면 늘) −2 허용 < 표본 z − 깊이 < 0이면 맞음: 화면 안이면 거리 길이 × t, 밖이면 −1로 끝.
  - **적용**: 맞은 거리 > 0이면 맞은 픽셀 GBuffer의 caster 비트로 시전·비시전 세기, Subsurface·PreintegratedSkin·TwoSidedFoliage는 × (1 − saturate(exp(−0.05 × −log(1 − min(opacity, 0.99)) × 거리)))(세기 > 0일 때), SurfaceShadow(GBuffer AO에서 시작)·TransmissionShadow × (1 − 세기)다.
  - **CPU 참조**: 같은 추적·적용을 readback 깊이·GBuffer로 한다(경계 표지 — 시작 깊이 정확 비교·허용 경계·texel 경계).
  - **시작 면(개정 912, UE와 다름).** 읽은 texel의 깊이가 시작 표면의 평면보다 앞에 있을 때만 가림으로 친다. 평면은 시작 texel의 device Z와 두 축의 기울기로 세운다(`Common/DeviceDepthSlope.rsh`: 양옆 차이 중 작은 쪽, view 사각형 안의 이웃만). 양옆보다 모두 앞에 있는 texel은 한 픽셀 폭의 물체(먼 풀잎, 철사)일 수 있어 그 축의 기울기를 0으로 본다. device Z는 원근과 직교 모두 화면에서 선형이다. 앞이라고 볼 최소 차이는 비교 허용의 0.05배다(`ContactShadowSelfPlaneScale`). 나머지 식은 UE 그대로이고, 추적하는 픽셀과 광원마다 깊이를 네 번 더 읽는다.
    - **까닭.** 깊이는 texel 중심의 값인데 광선은 texel의 아무 데나 지난다. 비스듬히 본 평면에서는 반 texel의 깊이 차이가 광선이 면에서 뜬 높이보다 클 수 있다. 추적 한 단계가 화면에서 한 픽셀 안팎이고 빛이 면을 스칠 때 가장 심해서, UE의 식은 해를 향한 평평한 면을 통째로 검게 칠하기도 한다. 한 단계가 여러 픽셀이면 드물고, 광선 전체가 반 픽셀보다 짧으면 일어나지 않는다. 삼각형이 큰 지형에서는 마름모 무늬로 보인다. UE 5.8의 `ScreenSpaceShadowRayCast.ush`도 같다. UE가 정한 모양이 아니라 오차이므로 고친다.
    - **잰 값**(산맥 지형의 높이로 만든 깊이에 셰이더의 식을 돌린 계산, 1280x720, 길이 30 cm, 8프레임 평균). 계산한 검은 자리는 찍은 화면의 마름모와 같았다. 해를 향한 면 가운데 반 넘게 가려진 픽셀은 Middle 40.7 % → 1.5 %, Ground 10.2 % → 0.2 %다. 기하는 해를 등졌지만 법선이 매끄러워 밝은 삼각형의 각진 자국도 96 % → 6 %, 99 % → 0.8 %로 준다.
    - **진짜 접촉 그림자.** 바닥과 비탈에 공, 상자, 두께 1–2.5 cm 막대를 놓고 광선 추적한 정답과 견줬다. 15 m 안에서 찾은 비율의 차이는 막대 0.1 %p 이하, 그 밖의 물체 0.4 %p 이하다. 15 m보다 먼 물체(픽셀 수백 개)는 1–6 %p 준다. 잘못된 어두움은 어느 경우에도 늘지 않았다.
    - **하지 않는 곳.** 빛이 뚫고 지나는 모델(Subsurface, TwoSidedFoliage, SubsurfaceProfile, Hair, Eye)에서 광선이 시작 면 뒤로 들어가면 UE의 식을 그대로 쓴다. 뒤에서 온 빛의 투과를 자기 몸에 맞은 거리로 줄이기 때문이다. 광선이 면 위로 뜨면 이 모델도 시작 면을 본다. 반투명 머티리얼의 표면(RS10f)은 깊이 버퍼에 없어 자기에게 맞지 않으므로 늘 UE의 식이다.
    - **남은 한계.** 높이가 갑자기 바뀌는 곳(솟은 물체의 바로 뒤)의 한 픽셀은 두 이웃 가운데 작은 차이가 옆 물체의 것일 수 있다. 그 픽셀은 전과 같이 자기를 가릴 수 있다.
  - **맞은 면(개정 915, UE와 다름).** 시작 면만으로는 오목하게 만나는 두 면(골짜기, 지형 삼각형의 경계)을 가를 수 없다. 옆 면은 시작 면보다 실제로 앞에 있는데, 광선은 두 면 모두의 위로 지난다. 시작 면을 보는 추적은 아래 둘을 더 본다. 둘 다 개정 912와 같은 곳에서 하지 않는다.
    - **광선이 지나는 자리의 깊이.** 맞은 texel의 깊이를 중심에서 광선이 지나는 자리(texel 안, 중심에서 ±0.5)로 옮기고, 광선이 그 깊이보다 뒤에 있을 때만 가림으로 친다. 축마다 앞 차이 b(가운데 − 앞 texel)와 뒤 차이 a(뒤 texel − 가운데)를 읽어 더할 값을 정한다. d는 중심에서 광선까지의 texel 수다.
      - 양옆보다 모두 앞에 있으면(b > 0, a < 0) 0이다. 한 픽셀 폭의 물체일 수 있다. 완만한 능선의 꼭대기 texel도 여기에 들어 중심의 깊이로 비교하므로, 꼭대기를 반 texel 안으로 스치는 광선은 가려질 수 있다(전과 같다). 한 면인지를 먼저 보는 식도 아래의 계산으로 견줬지만 줄어드는 것이 없어 한 픽셀 물체를 지키는 쪽을 둔다.
      - 두 차이가 `max(비교 허용, 45도 깊이)` 안에서 같으면 한 면이 꺾인 것으로 보고 min(d·b, d·a)를 더한다. 꺾인 자리가 어디든 실제 깊이보다 앞이 되지 않는 값이다(평면은 정확하고, 꺾임이 하나인 오목한 면과 볼록한 면은 아래쪽 한계다).
      - 그 밖(물체의 경계)이면 작은 쪽 차이에 d를 곱한다.
      - view의 맨 바깥 행과 열은 이웃이 하나뿐이라 그 차이를 양쪽에 쓴다(시작 면과 같다). 꺾인 면에서는 깊이가 조금 앞이 될 수 있고, 물체의 경계에서는 가림을 놓칠 수 있다.
    - **시작 면 뒤로 들어가는 광선.** 기하는 빛을 등졌고 매끄러운 법선만 빛을 받는 곳이다. 이때 옆 면은 거의 늘 광선보다 앞에 있다. 맞은 깊이가 시작 면보다 `45도 깊이 × 떨어진 texel 수`보다 더 앞에 있을 때만 가림으로 친다. 완만하게 꺾인 면은 가리지 않고 솟은 물체는 가린다.
    - **45도 깊이.** 화면에서 한 texel 옆으로 갈 때 view 깊이도 그 깊이에서의 texel 너비만큼 바뀌는 면의 device Z 차이다. 직교와 원근 화면의 가운데에서 카메라와 나란한 면에 대해 45도다. 원근 화면의 가장자리에서는 깊이가 바뀌면 옆 거리도 바뀌어 각도가 달라진다(가로 fov 90도의 ndc 0.8에서 약 29–79도). 축마다 `|P22 − z·P23| × 2 / (P00 또는 P11 × 화면 크기)`다(P는 ViewToClip, z는 device Z). 원근과 직교, 먼 면이 있는 투영에 모두 맞는다.
    - **비용.** 맞은 texel에서만 깊이를 네 번 더 읽는다. 추적을 여덟 번 펼치므로 이 함수만 따로 번역한 D3D11 명령 수는 423개에서 1,104개가 된다(실행 시간은 아직 재지 않았다).
    - **잰 값**(개정 912와 같은 계산). 해를 받는 면에서 반 넘게 가려진 픽셀은 Middle 0.72 % → 0.006 %, Ground 0.11 % → 0.000 %다. 기하가 해를 등진 면은 Middle 6.2 % → 0.4 %, Ground 0.8 % → 0.0 %다. 진짜 접촉 그림자를 찾은 비율은 15 m 안의 막대가 50.8 % → 48.9 %와 59.1 % → 56.4 %, 그 밖의 물체가 76.9 % → 76.4 %와 76.4 % → 75.9 %로 준다. 잘못된 어두움은 늘지 않았다.
    - **고르지 않은 방법.** 45도 규칙을 모든 광선에 쓰면 낮은 해의 진짜 그림자가 없어진다. 맞은 면의 뒤로 들어가는 광선에도 쓰면 남은 선이 더 줄지만(0.095 % → 0.004 %, 해를 향한 기하), 비탈에 놓인 물체의 그림자를 75.9 % → 65.5 %로 잃는다.
  - **이어진 면(개정 916, UE와 다름).** 시작 면과 완만하게 이어진 면은 가림으로 치지 않는다. 앞의 두 규칙 뒤에도 지형 삼각형의 경계에 한 픽셀 폭의 선이 남았다. 그 자리의 광선은 이웃 삼각형을 실제로 뚫거나, 꺾인 자리에 걸친 texel의 기울기가 한쪽 면의 것이라 뚫은 것으로 계산된다. 매끄러운 법선으로 밝힌 면에서는 어느 쪽이든 그림자가 아니라 자국이다.
    - **조건.** view 공간에서 두 면의 각도가 20도 안이고(`ContactShadowJoinedCosine`), 시작점이 맞은 면보다 3도 넘게 내려가 있지 않으면(`ContactShadowJoinedBelowSine`, 맞은 면의 법선 · 맞은 점까지의 방향 ≤ sin 3도) 이어진 면이다. 두 조건이 맞으면 맞은 점이 시작 면에서 솟은 각도 23도를 넘지 못한다. 앞의 규칙이 모두 가림이라고 한 표본에서만 보고, 하지 않는 곳도 같다.
    - **면.** 기울기는 시작 면과 같은 규칙으로 고른다(양옆보다 모두 앞이면 0, 아니면 작은 쪽 차이). 화면의 평면 `z = a·x + b·y + c`(ndc)는 clip 공간에서 `(−a, −b, 1, −c)`이고, 여기에 ViewToClip을 곱하면 view 공간의 평면이다. 원근과 직교에 모두 맞아 각도가 화면의 자리에 따라 달라지지 않는다. 맞은 texel의 이웃은 "맞은 면"에서 이미 읽은 것을 쓰므로 깊이를 더 읽지 않는다.
    - **시작점이 내려간 각을 보는 까닭.** 바닥에 놓인 낮은 판(포석, 턱)의 윗면은 바닥과 나란해 각도만으로는 이어진 면이 된다. 골짜기에서는 두 면이 서로를 위에서 보고, 판에서는 시작점이 윗면보다 아래에 있다. 이 조건이 없으면 해가 15도일 때 높이 8 cm인 판의 그림자를 99 % → 10 %로 잃는다. 높이가 시작점까지 거리의 5 %보다 낮은 판(길이 30 cm의 끝에서 1.5 cm)의 그림자는 없어질 수 있다.
    - **잰 값.** 산맥 Middle(1920x1080)을 찍은 화면에서 contact shadow 때문에 어두운 픽셀 135개 가운데 계산이 130개를 같은 자리에 냈고, 이 규칙 뒤에는 35개가 남는다. 여러 삼각형이 만나는 꼭짓점과 윤곽선의 1–7픽셀짜리 점이다. 해를 받는 면에서 어두운 픽셀은 78 → 25개, Ground(1280x720)는 2 → 0개다. 개정 912의 물체 장면에서 진짜 그림자를 찾은 비율은 바닥에서 바뀌지 않았고 물체 위에서 0.4 %p 이하로 준다. 높이 1–8 cm인 판을 해 5, 10, 15도와 세 방위로 견주면 3 %p 이하로 준다.
    - **UE의 식.** 같은 깊이에 UE의 식을 그대로 돌리면 선이 아니라 삼각형이 통째로 검어진다. 1920x1080의 Middle에서 해를 받는 픽셀 1,356,895개 가운데 409,895개가 반 넘게 가려진다. 선은 그 자국을 개정 912와 915로 걷어 낸 나머지다.
    - **비용.** 이 함수만 따로 번역한 D3D11 명령 수는 1,104개에서 1,424개가 된다. 조명 pass(`Renderer.DeferredLighting`)의 GPU 시간은 5.18 ms → 5.42 ms(능선 시점), 5.76 ms → 6.08 ms(지면 시점)로 0.25~0.32 ms, 약 5 % 늘었다. 산맥 지형 레벨을 GTX 1060·D3D12·1920x1080으로 그려 옛 셰이더와 새 셰이더를 시점마다 두 번씩 번갈아 돌리고, 실행마다 약 1,500프레임의 timestamp 중앙값을 견준 값이다. 같은 셰이더끼리의 차이는 0.04 ms 이하였다.
  - **스치는 빛(개정 917, UE와 다름).** 빛이 시작 면에서 솟은 각의 사인이 0.18(약 10도)보다 작으면(`ContactShadowGrazingSine`) "이어진 면"의 두 한도를 모두 30도로 넓힌다(`ContactShadowGrazingCosine`, `ContactShadowGrazingBelowSine`).
    - **까닭.** 빛이 면과 거의 나란하면 광선이 면에서 조금밖에 뜨지 않아, 솟은 쪽의 완만한 이웃 삼각형도 뚫는다. 매끄러운 법선으로 밝힌 면은 삼각형이 아니라 둥근 면을 나타내므로 이 가림은 자국이다. 개정 916 뒤에 남은 점은 대부분 이런 자리였다. 경로 추적기의 shadow terminator 보정(Blender Cycles의 geometry offset)도 빛이 스치는 면에만 적용한다.
    - **30도인 까닭.** 20도이면 매끄러운 법선으로는 해를 15~45도로 받는데 삼각형은 해와 나란한 자리의 점이 남는다. 45도로 넓혀도 점은 더 줄지 않고, 물체 위의 진짜 그림자를 찾은 비율이 한 장면에서 65 % → 57 %로 준다.
    - **잃는 것.** 빛이 바닥을 10도보다 낮게 스칠 때 바닥과 나란한 판의 윗면은 시작점에서 판 높이의 두 배 안에 있을 때만 가린다. 판의 옆면이 화면에 보이면 그 면은 바닥과 30도 넘게 꺾이므로 계속 가린다. 가는 기둥의 해와 나란한 옆면에서는 그림자를 찾은 비율이 한 장면에서 94 % → 76 %로 준다. 그 면이 받는 빛은 최대치의 18 %보다 적다.
  - **이웃 texel(개정 917, UE와 다름).** 시작 texel에서 대각선을 포함해 한 texel 안에 있는 것은 가림으로 치지 않는다(`ContactShadowNearTexels`). 이웃 texel의 깊이는 시작 면의 기울기를 정하는 데 이미 썼고, 삼각형의 꼭짓점과 윤곽선에서는 그 기울기가 어느 면의 것도 아닐 수 있다. 그래서 texel 하나보다 작은 모양은 깊이 버퍼로 알 수 없다. 하지 않는 곳은 "시작 면"과 같다.
    - **잃는 것.** 폭이 한두 픽셀인 그림자가 얇아진다. 가장 크게 주는 것은 그림자가 몇십 픽셀뿐인 멀리 있는 가는 기둥으로, 찾은 비율이 9 %p 준다.
    - **두 규칙의 잰 값.** 산맥 Middle(1920x1080)에서 TAA의 흔들림 여덟 자리를 평균하면, 삼각형으로는 해를 받는데 10 % 넘게 어두운 픽셀이 48 → 1개다. 실제 화면에서 contact shadow를 끈 화면보다 어두운 픽셀(255 기준 12 넘게)은 44 → 10개다. 남은 것은 37도로 꺾인 골에 지는 진짜 그림자 8개와, 삼각형이 해와 거의 나란한 자리의 옅은 점 하나(2픽셀, 12~14 %)다. 개정 912의 물체 장면 다섯에서 바닥의 진짜 그림자를 찾은 비율은 15 m 안에서 1 %p 이내로 준다.
    - **비용.** 이 함수만 따로 번역한 D3D11 명령 수는 1,424개에서 1,463개가 된다. 조명 pass(`Renderer.DeferredLighting`)의 GPU 시간은 5.43 ms → 5.44 ms(능선 시점), 6.08 ms → 6.16 ms(지면 시점)로 0.01~0.08 ms, 1.4 % 이하로 늘었다. 재는 방법은 위 "이어진 면"의 비용과 같다. 같은 셰이더끼리의 차이는 0.01 ms 이하였다.
- **반투명 contact shadow(RS10f).** UE `MATERIAL_CONTACT_SHADOWS`(반투명 머티리얼 `bContactShadows` — Deferred 렌더러의 반투명 forward 조명에서 0.2 × 화면 배율)를 머티리얼 traits 칸으로 옮긴다. 세부(UE MaterialShared.cpp:2886, ForwardLightingCommon.ush:8, DeferredLightingCommon.ush:183–185, LightData.ush:570–640·730–760):
  - **번역**: traits `contactShadows`(이미 있는 칸 — 편집 Translucency) ∧ 반투명 blend(UE IsTranslucentBlendMode)면 번역이 `MATERIAL_CONTACT_SHADOWS 1`을 정의한다(그 밖은 정의하지 않고 엔진 셰이더 기본 0 — 다른 머티리얼 원문·쿠킹 키는 그대로).
  - **view 표지**: 반투명 pass 셰이더는 Forward+·Deferred view가 같이 쓰므로 UE `!FORWARD_SHADING`을 View 상수 `viewFlags`의 `ViewFlagDeferred` bit(개정 611 전에는 새 칸 `deferredShading`)으로 가른다. Forward+ view의 반투명은 contact가 없다(UE).
  - **셰이더**: 반투명 pass(`TranslucentPass.rsf`)가 `MATERIAL_CONTACT_SHADOWS`면 `DIRECT_LIGHTING_CONTACT_SHADOWS`와 머티리얼 규칙 `DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS`를 켜고 장면 공급 자원(`sceneDepth`·`sceneGBufferA`·`sceneGBufferB` — Deferred view의 불투명 깊이·GBuffer)을 contact 자원으로 쓴다. 머티리얼 규칙은 모든 광원(평가 대상 표지·동적 그림자·광원 길이와 무관 — UE forward 경로는 광원별 pass 구분이 없다)에 길이 0.2 × 화면 배율(Eye 0.5보다 뒤 — UE 순서)이고, 추적 시작 깊이는 반투명 픽셀 뒤 불투명 깊이다(UE LookupDeviceZ). 직교 판정은 `CONTACT_SHADOW_ORTHOGRAPHIC()`로 받는다.
  - **세기(UE와 다름 — 결정)**: UE 5.8 forward 광원 데이터 변환(ConvertToDeferredLight)은 `(FDeferredLightData)0`에서 시작하고 contact 세기를 채우지 않아 시전·비시전 세기가 0이다 — 반투명 `bContactShadows`는 추적만 하고 화면에 효과가 없다. Rocks 광원 데이터는 칸 9에 세기를 실으므로 Deferred 조명과 같은 광원 세기를 쓴다(설정의 의도 — UE 결과와 다르다는 것을 주의로 둔다).
  - **CPU 참조**: `ComputeContactShadowReference`에 머티리얼 규칙 표지와 픽셀 위치 입력(반투명 표면 — 깊이에서 다시 만들지 않는다)을 더한다.
- **결정 RN12(Forward+ 보조 출력).** 두지 않는다 — UE 데스크톱 forward는 screen-space 반사·contact shadow가 없고 SSAO는 깊이에서 법선을 다시 만든다(30.4절). 19절 RN12를 "없음"으로 닫는다.
- **설정은 상수로 시작한다.** `render.ssr.*`·`render.contact_shadows`는 RS-T6(설정 묶음)에서 CVar가 되기 전까지 `RendererDesc` 값이다.

### 34.3 나눔

| 단계 | 내용 |
|---|---|
| RS10a | `ReflectionEnvironmentPixel` 분리(sky 확산·반사 capture·sky 반사, 산란 알파 가산), 조명 PS에서 sky·capture 제거 |
| RS10b | SSR 추적 PS(품질 넷·여러 ray·GGX), `PostSettings` SSR 칸, 반사 pass 합성(SSR 위 → capture → sky), 장면 R(거울 품질 Low·Medium의 CPU 추적 대조) |
| RS10b2 | 장면 R의 High·Epic(여러 ray GGX) CPU 추적 대조, 반사 pass 합성 CPU 대조 |
| RS10c | 시간 AA가 아닌 view의 SSR TAA pass |
| RS10d1 | Forward+ SSR 설정 사슬(TargetProfile·번역 대상·traits·매니페스트 bit 1·렌더러 칸·불일치 거부) — 셰이더 동작 없음 |
| RS10d2 | Forward+ SSR 셰이더·상수 블록·자원(TAA view), CPU 참조, 켬 시험 프로젝트 `TestContentForwardSsr`와 장면 R Forward 판 |
| RS10d3 | 시간 AA가 아닌 view의 장면 색 history 추출(Forward SSR 추적 색) |
| RS10e1 | contact shadow 자료(광원 컴포넌트·렌더 desc 세기 칸, GPU 광원 데이터 열째 float4·평가 대상, per-object 비트·GBuffer A.a, 설정) — 셰이더 평가 없음 |
| RS10e2 | Deferred 조명 PS 평가(길이·추적·적용·모델별), CPU 참조, 장면 T |
| RS10f | 반투명 머티리얼 contact shadow(번역 정의, View `ViewFlagDeferred`, 반투명 pass 셰이더, CPU 참조 머티리얼 규칙·위치 입력, 장면 T 반투명 판) |

### 34.4 완료 기준

- **RS10a**: 장면 A–Q의 모든 Deferred 대조가 전과 같은 허용 안이고(장치 8개), 그래프 시험이 조명 → 반사 pass 순서와 하늘 픽셀 제외를 본다. D3D11 조명 PS·반사 PS 표본 텍스처 ≤ 16.
- **RS10b**: 장면 R(거울 판(roughness 0.05)·Medium fade 밖 판(0.45 — Medium 한계 0.3)과 그 위 큐브 셋·바닥 끝 뒤 벽, TAA view, 마지막 프레임이 직전 프레임 TAA history를 추적) — CPU 참조가 readback한 HZB·history·GBuffer·velocity로 같은 추적(Medium(기본)·Low, IGN 같은 수)을 해 SSR 텍스처와 대조(모호하지 않은 픽셀 허용 안 어긋남 0, 맞은 픽셀 ≥ 256), 민감도(SSR 끈 판과 다른 장면 색 픽셀 ≥ 256), SSR이 0인 픽셀(fade 밖 판 포함)은 SSR 끈 판과 byte 같음.
- **RS10b2**: 장면 R을 High·Epic(여러 ray GGX — Hammersley16·PCG 같은 수)으로 돌려 같은 CPU 추적 대조, 반사 pass 뒤 장면 색이 CPU 합성(SSR 위 → capture → sky, specular occlusion은 a에만)과 허용 안에서 같음.
- **RS10c**: 장면 R을 AA 없는 Deferred view로 돌려(판 Medium) 마지막 프레임 SSR 시간 pass 출력이 readback한 SSR·직전 history·깊이·velocity·노출로 계산한 CPU 참조와 허용 안(half 양자화·확률 양자화 재현) 어긋남 0, 시간 pass가 SSR과 다른 픽셀 ≥ 256(history가 실제로 섞인다), 첫 프레임(history 없음 — cut)은 blend 1이라 출력 = 선명화한 필터, 반사 합성 대조(RS10b2)가 시간 pass 출력을 입력으로 어긋남 0. TAA view(장면 R 기존 판)는 시간 pass가 없다.
- **RS10d1**: TargetProfile 칸 병합·모르는 칸 거부, 매니페스트 bit 1 왕복·정의 밖 bit 손상, traits 왕복, 번역이 값으로 정의를 내고 키가 갈림, 렌더러 불일치 거부(Error 한 번·Skip). 기존 장면 A–R 대조 그대로(끈 기본은 셰이더가 같다).
- **RS10d2**: 켬 프로젝트로 쿠킹한 장면 R Forward+ 판(TAA view)의 거울 판 장면 색이 CPU 추적 + 합성과 같고(경계 픽셀 제외 어긋남 0), SSR이 바꾼 픽셀 ≥ 256, 끈 기본 프로젝트의 Forward+ 장면은 전과 byte 같다.
- **RS10d3**: AA 없는 Forward+ view에서 직전 프레임 장면 색이 추적 색이 되고(CPU 대조), 첫 프레임(history 없음)은 SSR 0.
- **RS10e1**: 광원 데이터 열째 float4 묶기(길이 부호·세기·평가 대상 규칙 — 단위 시험), GBuffer A.a가 caster 프리미티브 1/3·끈 프리미티브 0(readback), 기존 장면 A–R 그대로.
- **RS10e2**: 장면 T(그림자 directional — 화면 길이·WS 길이, caster 끈 프리미티브, Subsurface 감쇠)에서 contact 켬 판 장면 색 = 광원 끈 판 + (contact 끈 판 − 광원 끈 판) × (1 − CPU 세기)(경계 픽셀 제외 어긋남 0, 가려진 픽셀 ≥ 256), clustered 대상 광원(그림자 없는 point·길이 0)은 켬·끈 판이 byte 같음.
- **RS10f**: 번역이 반투명 ∧ contactShadows에만 정의를 낸다(불투명·끔은 원문이 전과 같다 — 단위 시험). 장면 T는 point 광원 배율을 0으로 둔다(머티리얼 규칙은 모든 광원을 추적하므로 directional 몫만 남긴다). 장면 T에 Additive DefaultLit 판(바닥 위 가로 판 — 그림자 맵 없는 큐브 앞, contact 켬 머티리얼·끈 머티리얼, 광원 contact 길이 0 — 불투명 배경은 contact가 없다)을 더한 세 판(켬, 끈, 광원 끈 + 끈 머티리얼)으로 Deferred view 그림자 프레임에서 켬 판 = 끈 판 − CPU 가림 × α·directional 몫(= (끈 판 − 판 없는 contact 끈 판) − (광원 끈 판 − 판 없는 광원 끈 판) — Additive라 배경에 더해질 뿐이다)이 경계 픽셀 제외 어긋남 0, 가려진 반투명 픽셀 ≥ 256, Forward+ view는 켬·끈 판이 byte 같다(contact 없음).

### 34.5 구현 기록

**RS10a(2026-12-13, 개정 281).**

- **셰이더**: `Deferred/DeferredLighting.rsf`에 둘째 진입점 `ReflectionEnvironmentPixel`(엔진 타입 `ReflectionEnvironmentPixelType` — 같은 원문·파라미터 `DeferredLightingParameters`·퍼뮤테이션 CLEAR_COAT_BOTTOM_NORMAL·IRIS_NORMAL, Deferred 경로만)을 두고 픽셀 해독을 `DecodeDeferredPixel`로 나눴다. 하늘·Unlit 거르기(`DeferredPixelSkipped`)는 진입점이 먼저 한다 — 해독 함수에 조기 return을 두면 FXC가 struct를 초기화되지 않은 값으로 본다(X4000). 조명 PS는 직접광(산란 알파 = 직접 확산 휘도), 반사 PS는 sky 확산·반사 capture·sky 반사(산란 알파 = sky 확산 휘도)다. 식은 그대로다.
- **GPU**: `OpenDeferredLighting`이 타입을 받고 `AddDeferredLightingPass`가 같은 입력으로 반사 pass(`Renderer.ReflectionEnvironment`)를 조명 pass 바로 뒤에 기록한다. 조명 PS가 있는데 반사 PS가 없으면 옛 쿠킹 Error와 `Unsupported`다.
- **순서**: 조명 → 반사 합성 → 산란 pass → 재합성(UE도 `AddSubsurfacePass`는 반사·sky 합성 뒤다). self-test 재합성 순서 검사를 이 순서로 고쳤다.
- **시험**: `RendererShaders_*`(타입 92, Deferred 전용 조합 + 넷, 모든 형식 컴파일 — D3D11 표본 텍스처 16 안), self-test 장치 8개 장면 A–Q 대조가 전과 같은 허용 안(직접광·sky·capture 대조 어긋남 0).

**RS10b(2026-12-13, 개정 282).**

- **설정**: `PostSettings`에 `screenSpaceReflectionIntensity`(100)·`screenSpaceReflectionQuality`(50)·`screenSpaceReflectionMaxRoughness`(0.6) — 34.2절의 `ssr*` 이름 대신 UE 칸 이름을 줄이지 않았다. cvar 자리는 `RendererGpuDesc::screenSpaceReflectionQuality`(기본 3, 0이면 끔 — RS-T6에서 CVar). `SelectScreenSpaceReflectionQuality`가 UE `GetSSRQualityForView` 규칙(cvar 0·세기 < 1이면 Off, PP 문턱 80·60·40과 cvar 상한)이고 `ScreenSpaceReflectionSettingsOf`가 품질별 step·ray·GGX다.
- **셰이더**: `Deferred/ScreenSpaceReflections.rsf`(퍼뮤테이션 `SSR_QUALITY` 1–4) — UE `SSRTReflections.usf` PS 경로와 `SSRTRayCast.ush` HZB 추적(4개 묶음, 시작 mip 1, slope 허용 4, 끝 깊이 0.95, 맞은 곳 선형 보간), 여러 ray의 Hammersley16·PCG·visible GGX(등방, bounded VNDF), roughness < 0.1 거울 접기, vignette·velocity 재투영·휘도 가중 평균·fade × 세기·노출 보정. 반사 합성 PS(`SkyLighting.rsh`)는 `Lighting = SSR.rgb, a = 1 − SSR.a`에서 시작해 specular occlusion을 a에만 곱하고 capture → sky를 under로 더한다.
- **GPU**: `ScreenSpaceReflectionsGpu`(`OpenScreenSpaceReflections`·`AddScreenSpaceReflectionsPass`·`CreateScreenSpaceReflectionsEmptyTexture`) — 장면 버퍼 크기 RGBA16Float(0으로 지움)에 view 사각형만 그린다. 순서는 직접 조명 → SSR → 반사 합성(UE `RenderDeferredReflectionsAndSkyLighting`). 추적 색은 그 view의 이전 TAA history(historyReset·없으면 현재 장면 색, 보정 1 — UE와 같다), HZB는 이번 프레임 furthest, velocity가 없으면 표지(`ScreenSpaceReflectionFlagNoVelocity`). SSR이 꺼진 view는 1×1 0 텍스처를 반사 pass에 묶는다. 직접 조명 pass는 SSR 자원을 선언하지 않는다(반사 pass만 읽는다 — 첫 실행에서 직접 조명 pass가 빈 handle을 선언해 그래프가 거부했다).
- **CPU 참조**: `ComputeScreenSpaceReflectionSetup`(UE `PrevScreenPositionScaleBias`·mask scale·노출 보정)과 `ComputeScreenSpaceReflectionReference`(readback 깊이·GBuffer 해독·HZB mip·history·velocity로 같은 추적 — 같은 IGN·Hammersley·PCG 수).
- **장면 R**(Sandbox `MaterialSceneScreenSpaceReflections.cpp`): 34.4절 배치, 테스트 머티리얼 `M_SsrMirror`(roughness 0.05). 끈 판(cvar 0)과 Medium(기본)·Low 판을 돌리고, 모호하지 않은 픽셀(맞음 경계에서 깊이·HZB 비교가 허용 안으로 갈리는 픽셀 제외)의 SSR rgba를 CPU와 대조한다. 처음 배치(큐브 셋)는 Low 8 step에서 맞은 픽셀이 167이라 하한 256에 못 미쳐 바닥 끝 뒤 Unlit 벽을 더했다(Medium 564·Low 337).
- **Sandbox**: 반복 확인용 `--self-test-device=<이름>`(Renderer 22.11절) — 장치 하나 실행(D3D12 renderer self-test 45초).
- **시험(RS10b)**: `ScreenSpaceReflections_*` 다섯(품질 선택, 품질별 설정, setup 값, 참조의 잘못된 입력 거부, 추적 안 한 픽셀 0), `RendererShaders_*`(타입 93 — `ScreenSpaceReflectionsPixel` Deferred 전용, 품질 조합 넷), self-test 장면 R — 8장치 모두 어긋남 0(처음 배치), 벽을 더한 배치는 D3D12에서 PASS(Medium 564·Low 337, 끈 판과 다른 픽셀 = 맞은 픽셀, SSR 0 픽셀은 끈 판과 byte 같음).

**RS10b2(2026-12-13, 개정 283).**

- **장면 R 판 넷**: (품질 상한, 후처리 품질) = (3, 50) Medium·(1, 50) Low·(3, 60) High·(4, 80) Epic(readback `ssrPostQuality` — Deferred view 후처리 칸). High·Epic에서 거울 판(0.05)은 거울 접기(24 step·1 ray), Medium fade 밖 판(0.45)은 fade 0.5로 여러 ray GGX를 걷는다.
- **합성 대조**: `ShadingModelIndirectTerm`(장면 G 간접광 CPU 항)에 SSR 입력을 더했다(셰이더 `DeferredSkyLightingSurface`와 같은 식 — SSR 위, 시작 알파 (1 − a) × specular occlusion, ClearCoat 바닥층은 SSR × (1 − coat)·윗층 SSR × F, SSR 0이면 전과 같다). `CheckScreenSpaceReflectionComposite`가 간접광 프레임의 Deferred 장면 색을 읽은 GBuffer 표면 + 같은 프레임 GPU SSR readback의 CPU 합성과 대조한다(끈 판은 SSR 0, Unlit 큐브·벽 제외, SSR이 합성 색을 허용 두 배보다 바꾼 픽셀 ≥ 128).
- **시험**: self-test 장면 R — D3D12·D3D11·OpenGL ES·Vulkan(셰이더 형식 넷)에서 판 넷 SSR 어긋남 0(High 맞음 1600·경계 673, Epic 맞음 1416·경계 1670·끈 판과 다른 픽셀 2846), 합성 대조 판마다 8006픽셀 어긋남 0(SSR이 바꾼 픽셀 Low 289·Medium 497·High 955·Epic 1038). 소프트웨어 장치(WARP·lavapipe)와 GL core는 같은 셰이더 형식이라 돌리지 않았다.

**RS10c(2026-12-13, 개정 284).**

- **셰이더**: `Deferred/ScreenSpaceReflectionsTemporal.rsf`(`ScreenSpaceReflectionsTemporalPixel`, Deferred 전용, 퍼뮤테이션 없음) — 34.2절 RS10c 식. 상수는 128 byte 루트 상수(`ScreenSpaceReflectionTemporalConstants` — clipToPrevClip·history UV 사상·(자르기 한계, 노출 보정, 1/preExposure)·(jitter, 프레임 mod 8, 표지)·사각형)라 plus 가중치는 셰이더가 jitter로 계산해 다섯으로 정규화한다(RS6 TAA와 같은 방식). history는 `PostLoadBilinear`(texel clamp Load — UE bilinear clamp 샘플러).
- **CPU**: `Renderer/ScreenSpaceReflectionsTemporal.h` — `ScreenSpaceReflectionTemporalRequired`, `ComputeScreenSpaceReflectionTemporalSetup`(history 없음·크기 0·preExposure 0이면 cut, UE BlackDummy 사상 (1, 1, 1, 1)·한계 0), `ComputeScreenSpaceReflectionTemporalReference`(float).
- **GPU·수명**: `OpenScreenSpaceReflectionsTemporal`·`AddScreenSpaceReflectionsTemporalPass`. `RendererGpuDesc::screenSpaceReflectionTemporal`(기본 false). SSR이 열렸는데 시간 필터 PS가 없으면 열 때 Error, 시간 AA가 아닌 view는 SSR을 그리지 않는다. 출력은 렌더러가 export해 `latestSsrHistory`(extent·사각형·preExposure)에 두고 다음 프레임 historyReset이 아닌 같은 view만 import한다(`LatestScreenSpaceReflectionHistory` — 시험 readback). 직전 노출 목록(`temporalExposure`)을 모든 view로 넓혔고, SSR 시간 필터가 import한 노출 handle은 후처리(노출 이력·TAA 노출)가 같은 그래프 텍스처로 쓴다(같은 handle 두 번 import 없음).
- **장면 R 시간 필터 판**: AA 없는 Deferred view, Medium. 마지막 직전 프레임 뒤 필터 출력(history)·직전 노출 x, 마지막 프레임 뒤 SSR·깊이·velocity·필터 출력(렌더러 export를 그대로 읽는다 — 다시 export하면 실패)과 그 상수를 읽는다. 추적 대조는 TAA 판들의 몫이다(이 판의 추적 색은 반사 합성 전 장면 색이라 readback이 없다). TAA 판에는 필터 출력이 없어야 한다.
- **시험**: `ScreenSpaceReflectionsTemporal_*` 여섯(실행 조건, history 사상·한계·보정·프레임 번호, cut 조건, 입력 거부, cut·history clamp, 불투명 알파 snap), `RendererShaders_*`(타입 94·Deferred 전용 31), self-test 장면 R 시간 필터 판 — D3D12·D3D11·OpenGL ES·Vulkan(셰이더 형식 넷)에서 같은 값으로 필터 어긋남 0(최대 차 0.000488, 반사 픽셀 735, history가 섞인 픽셀 664, 노출 0.6451·velocity 있음), 필터 출력을 입력으로 한 합성 대조 8006픽셀 어긋남 0.
- **쿠킹 주의(RS10c)**: 새 엔진 셰이더 타입은 Commandlet을 다시 빌드한 뒤 엔진·TestContent를 쿠킹해야 한다(옛 Commandlet 쿠킹은 TypeSetMismatch).

**RS10d1(2026-12-13, 개정 286).**

- **사슬**: `ShaderSettings::forwardScreenSpaceReflections`(안정 ID 등록) → `CookedManifestShaderSettingsOf` bit 2(`CookedManifestShaderSettingForwardScreenSpaceReflections`, mask 셋) → 번역 대상 칸 `MaterialTargetField::ForwardScreenSpaceReflections`(19 — dual-source 18 뒤, 대상 비교·번역 키 layout 9) → 번역(Surface·불투명/masked·fully rough 아님·Unlit 밖 모델이면 칸을 읽고 정의 `FORWARD_SCREEN_SPACE_REFLECTIONS` 0·1) → traits `ForwardScreenSpaceReflectionUse`(None·Off·On — 버전 9, 47번 byte, 3 이상 손상) → `RendererGpuDesc::forwardScreenSpaceReflections`·`forwardScreenSpaceReflectionIntensity`(−1) → `ForwardScreenSpaceReflectionsMismatch`(None 밖 값이 렌더러와 다르면 준비 때 Error·그리지 않음). Sandbox는 매니페스트 bit로 채운다.
- **traits를 세 값으로 둔 이유**: ClearCoat·Eye 불일치는 렌더러가 traits shading model만으로 "설정을 읽은 머티리얼"을 가리지만, Forward SSR 조건의 fully rough는 traits에 없다 — 번역이 읽었는가를 traits가 직접 싣는다.
- **기존 시험 영향**: 불투명 lit 표면은 이제 늘 칸을 읽고 정의를 낸다 — 생성 원문 golden 넷에 `FORWARD_SCREEN_SPACE_REFLECTIONS 0` 한 줄, 스위치 시험의 읽은 칸 비교는 이 칸을 뺀다(표면 저장 방식과 같은 취급).
- **시험**: `MaterialSurface_ForwardScreenSpaceReflectionsSetting`(불투명·masked는 두 값으로 정의·traits, Unlit·반투명·fully rough는 읽지 않음), traits 왕복·47번 손상, `TargetProfile_ShaderSettings` bit 2, `RendererGBuffer_ForwardScreenSpaceReflectionsMismatch`, Material 657·MaterialCook 46·Manifest 77 통과. 머티리얼 전부 재쿠킹 뒤 self-test D3D12 장면 A–R 그대로.

**RS10d2(2026-12-13, 개정 287).**

- **셰이더**: RS10b의 HZB 추적을 공용 include `Lighting/ScreenSpaceRayCast.rsh`로 뗐다(HZB 텍스처 이름은 `SSR_HZB_TEXTURE` 매크로, HZB UV 배율은 인자 — Deferred SSR 결과는 그대로). `BasePass/ForwardScreenSpaceReflections.rsh` — 34.2절 RS10d 픽셀 식(8 step, off-specular 정규화 없음, r ≤ Z, 카메라 재투영만, bilinear min·max로 자른 점 Load, fade saturate(2 − W r), rgb × 1/이전 preExposure). `ForwardOpaquePass`는 `FORWARD_SCREEN_SPACE_REFLECTIONS`(없으면 0)가 1일 때 capture face가 아니면 부른다. `ForwardSkyLightingSurface`는 반사 몫을 (IBL × (1 − a) × occlusion + SSR) × EnvBRDF로 바꿨다(occlusion = 간접 occlusion × AO multi-bounce — SSR에는 곱하지 않는다, ClearCoat는 바닥층만). 반투명·물 pass는 SSR 0이다.
- **상수·자원**: 공유 slot `ForwardScreenSpaceReflections`(일곱째 — `ForwardScreenSpaceReflectionConstants`, view마다 블록)와 mesh pass 파라미터 `forwardSsrHzb`·`forwardSsrColor`(MeshPassLayouts 여섯). 설정이 켜진 렌더러의 Forward+ base pass만 묶는다(DBuffer와 같은 틀).
- **렌더러**: `prepareForwardSsr` — 세기(`ForwardScreenSpaceReflectionIntensityOf`), 추적 색은 이전 TAA history(후처리 TAA와 같은 그래프 텍스처), HZB는 prepass면 이번 프레임 furthest·아니면 이전 프레임 HZB import, 둘 중 하나라도 없으면 세기 0과 1×1 자리(RGBA16F 0·R32F 0), 반사 capture view는 세기 0. 시간 AA가 아닌 view의 추적 색은 RS10d3까지 없다(세기 0).
- **CPU**: `ForwardScreenSpaceReflectionIntensityOf`·`ComputeForwardScreenSpaceReflectionSetup`·`ToShader`·`ComputeForwardScreenSpaceReflectionReference`(RS10b `RayCast` 그대로 — 표면은 호출자가 위치·법선·카메라 벡터·roughness로 준다).
- **시험 프로젝트**: `Programs/Sandbox/TestContentForwardSsr`(Windows profile `shaderSettings.forwardScreenSpaceReflections`, TestContent의 M_SsrMirror·M_LitConstant·M_UnlitConstant 복사). self-test 셋째 콘텐츠(`SceneContent::ForwardSsr`)가 장면 R을 Forward+ view TAA로 그리고 Forward+ view 깊이·HZB·이전 TAA history·view 상수를 읽는다. TAA jitter가 있어 위치는 깊이와 view 행렬로 다시 만든다(법선은 CPU 기하, 내부 픽셀만).
- **시험**: `ScreenSpaceReflections_ForwardIntensity`·`ForwardSetup`, `RendererShaders_CompilesMeshPassTypes`에 Forward SSR 켬 변형(`OpaqueForwardSsr` — 모든 형식 경고 없음), slot 수 7·mesh pass layout 6. self-test 장면 R Forward 판 — D3D12·D3D11·OpenGL ES·Vulkan에서 같은 값으로 7898픽셀 비교, 경계 71, 어긋남 0, SSR이 바꾼 픽셀 299. 기존 장면 A–R(TestContent·ClearCoatNormal — 설정 끔)은 그대로.
- **쿠킹 확인(RS10d2)**: 셰이더 라이브러리 쿠킹 키는 job 키(원문 내용)를 담아 엔진 셰이더를 고치면 라이브러리를 다시 쓴다(첫 실행 엔진 3.1 MB·TestContent 38.8 MB 기록). 패키지 "reused"는 머티리얼 artifact가 같다는 뜻이다.

**RS10d3(2026-12-13, 개정 288).**

- **추출**: 시간 AA가 아닌 Forward+ view에서 Forward+ SSR이 켜졌으면(설정·SSR 품질·런타임 세기 ≠ 0·반사 capture 아님 — UE IsMobileSSREnabled) 후처리 사슬 입력 장면 색(TAA 자리 — UE PostProcessing.cpp:3484–3499)을 history로 둔다. 시험·진단이 같은 장면 색을 export할 수 있어 복사 pass(`Renderer.ForwardScreenSpaceReflectionHistory`)로 만든 사본을 export한다(UE는 추출만).
- **history 항목**: `TemporalHistoryEntry`(·`TemporalHistoryInfo`)에 extent 안 사각형과 출처(`temporalAA`)를 더했다 — TAA history는 원점·크기, 추출은 장면 extent·view 사각형. 이어 쓰기는 다음 프레임 view의 시간 AA 여부가 출처와 같을 때만이고, Deferred SSR(RS10b)·후처리 TAA는 TAA history만 읽는다(UE 데스크톱 SSR은 history가 없으면 현재 장면 색). Forward+ SSR은 둘 다 읽는다(사각형을 PrevScreenPositionScaleBias·bilinear min·max에 쓴다).
- **시험**: 장면 R Forward 판에 AA 없는 변형 — 추출 history를 추적(출처 표지 확인), 세기 0.4(UE 시간 AA 아님 상한)·noise 0, D3D12에서 7928픽셀 비교, 경계 78, 어긋남 0, SSR이 바꾼 픽셀 142. 셰이더는 바뀌지 않았다(장치 하나).

**RS10e1(2026-12-13, 개정 290).**

- **광원**: `LightComponent`에 `contactShadowCastingIntensity`(1)·`contactShadowNonCastingIntensity`(0)([0, 1], 안정 ID 등록), `RenderLightDesc`에 길이·WS·두 세기, `RenderLightReader`가 넷을 옮긴다. GPU 광원 데이터 칸 9(`ForwardLightFloat4Count` 10, 셰이더 `DirectLighting.rsh` stride 같이)는 (길이 — WS면 음수, 시전 세기, 비시전 세기, `ContactShadowEligible` — directional ∨ 동적 그림자 ∨ 원본 길이 > 0)이다. 설정은 CVar `render.contact_shadows`(기본 1 — UE r.ContactShadows, `LightGridSettings::contactShadows`)이고 끄면 길이 0·세기 1·0, 평가 대상 표지는 그대로다(34.2절의 `RendererGpuDesc` 칸 대신 — 묶기가 CPU `Renderer`의 light grid에서 일어난다).
- **per-object**: `RenderInstanceNoContactShadow`(UE bCastContactShadow 거짓 — `PrimitiveComponent::CastsContactShadow`가 채운다)와 base pass 묶음 키(`InstanceBatch::castContactShadow` = 그림자 시전 ∧ 끔 아님, decal 수신 표지와 같은 bit 묶음), draw flag `MeshDrawFlagCastContactShadow`(HLSL `MESH_DRAW_FLAG_CAST_CONTACT_SHADOW` 2). GBuffer pass는 A.a에 시전이면 1/3, 아니면 0을 쓴다. Unlit은 A 전체가 0이라(UE SetGBufferForUnlit — B만) caster가 아니다.
- **시험**: `LightGridTests` 칸 9(길이 부호·세기·평가 대상·설정 끔), `RenderMaterial_BasePassBatchesSplitByContactShadowCast`, self-test 장면 R GBuffer A.a — 시전 인스턴스 1·시전 끔 판(장면 R 거친 판)·Unlit 0, D3D12 시전 3878·아님 5694픽셀 불일치 0(D3D11·OpenGL ES·Vulkan 같은 값). 기존 장면 A–R 그대로(GBuffer 대조는 a 칸을 보지 않는다).

**RS10e2(2026-12-13, 개정 291).**

- **셰이더**: `Deferred/ContactShadows.rsh`(UE 고전 갈래 — 8 step, 시작 깊이 정확 비교, 허용 2 step, 화면 밖 −1, 맞은 texel A.a bit 0 ∧ Eye 아님이면 시전 세기, Subsurface·TwoSidedFoliage 감쇠)를 `DirectLighting.rsh`가 `DIRECT_LIGHTING_CONTACT_SHADOWS`(Deferred 조명 PS만 1 — 장면 텍스처 이름 `CONTACT_SHADOW_*`)일 때 include하고 광원 데이터 칸 9를 읽는다. 가림은 표면 그림자와 UE TransmissionShadow 자리(투과 몫 곱·Hair BxDF 입력)에만 곱하고 SSS 그림자 y(UE TransmittanceOrOpticalThickness 자리 — Subsurface·profile BxDF 입력)에는 곱하지 않는다. `ForwardLightContribution`이 `svPosition`(잡음)을 받는다. UE IGN(프레임 이동 (47, 17) × 0.695)은 `Lighting/ScreenRayNoise.rsh`(SSR과 공유 — 전의 `SsrInterleavedGradientNoise`)다.
- **CPU 참조**: `Renderer/ContactShadows.h` — `ContactShadowLightFromPacked`(광원 데이터 칸 0·2·5·9), `ContactShadowCasts`, `ComputeContactShadowReference`(readback 깊이·GBuffer에서 위치를 다시 만들어 같은 추적, 경계 표지 — texel 소수·맞음 판정·화면 끝 여유). IGN CPU 짝은 `Renderer/Private/ScreenRayNoise.h`(SSR 참조와 공유).
- **장면 이름**: 34.3·34.4절의 "장면 S"는 이미 scene supply 장면(28.7절)이라 contact shadow 장면을 **장면 T**로 바꾼다.
- **장면 T**: 바닥 둘(DefaultLit·Subsurface), 큐브 셋(시전·contact 시전 끔·그림자 맵 없음 — 70 cm, 두 바닥에 걸침)·뒤 벽, 장면 G directional(먼 쪽 위). 판은 광원 끈 판(확산·반사 배율 0 — 그림자·광원 데이터 배치가 같다), contact 끈 판(길이 0), 화면 길이 판(0.25, 세기 0.5·1), WS 길이 판(80 cm, 세기 1·0.6)이다. 그림자 프레임 Deferred 장면 색 = 끈 판 기준 선형 식(CPU 가림)이고, 가림 0 픽셀·그림자 없는 직접광 프레임·Forward+ view는 끈 판과 byte 같다. 그림자 맵이 가리는 픽셀은 contact가 장면 색을 바꾸지 않으므로 "보이는 가림"은 그림자 맵 없는 큐브(비시전 세기)가 만든다.
- **장면 K**: 그림자 없는 directional에도 Hair는 묵시 길이(0.2 × 화면 배율)로 추적한다(UE). 뒤로 빛을 받는 Hair 면은 ray가 표면 안으로 들어가 바로 맞으므로 Hair 큐브는 contact 시전을 끈다(비시전 세기 0 — Hair 조명 CPU 대조는 contact와 무관).
- **시험**: `ContactShadowsTests` 6(묶은 데이터 읽기, caster 비트, 입력 거부, 합성 직교 view의 가림·자기 교차·길이 밖, 길이 규칙(평가 대상·동적 그림자·Eye 0.5·하늘·Unlit), Subsurface 감쇠). self-test 장면 T는 D3D12에서 화면 판 가림 1291·경계 335·보임 285, WS 판 가림 972·경계 344·보임 280이고 두 판 모두 어긋남 0이다(D3D12 WARP·D3D11 WARP·Vulkan software 같은 값 ±2, OpenGL ES 가림 1003·801·보임 173·128 — 어긋남 0). 완료 기준은 가림 ≥ 256이고 보임(끈 판과 허용 4배 넘게 다른 픽셀 — 그림자 맵 없는 큐브 둘레)은 민감도 하한 64다.
- **스택**: 장면 G류 readback(`ShadingModelSceneReadback` — 수십 KB)을 판마다 `RunContentChecks` 지역에 두어 debug 빌드 프레임이 0.74 MB를 넘었고, 이 단계에서 구조체가 커지자 주 스레드 1 MB 스택이 넘쳤다(0xC00000FD — NVIDIA D3D12 드라이버·Vulkan validation layer 안에서 드러남). 판 readback을 heap(`NewSceneReadback` — `UniquePtr`, 할당 실패 Fatal)에 두고 장면 T는 따로 함수(`RunContactShadowScenes`)로 둔다.

**RS10f(2026-12-13, 개정 293).**

- **번역·traits**: 번역이 traits `contactShadows` ∧ 반투명 blend면 `MATERIAL_CONTACT_SHADOWS 1`을 정의하고(`MaterialTranslation::contactShadows`) 셰이더 traits 버전 10에 칸(48번 byte)을 더했다 — 렌더러가 반투명 pass에 장면 깊이·GBuffer를 묶을지 정한다(장면 공급은 읽는 머티리얼이 있을 때만 실제 자원을 묶고 아니면 1×1 대체 — 34.2절에 없던 사실, 첫 확인에서 GPU가 추적하지 못했다). 다른 머티리얼은 원문이 같지만 traits 버전이 올라 모든 머티리얼을 다시 쿠킹한다.
- **View**: `viewFlags`의 `ViewFlagDeferred` bit(개정 611 전에는 칸 `deferredShading`).
- **셰이더**: `TranslucentPass.rsf`가 `MATERIAL_CONTACT_SHADOWS`면 contact 자원을 장면 공급 이름으로 정의하고 `ContactShadows.rsh`가 머티리얼 규칙(Forward+ view는 0, 평가 대상 무시, 0.2 × 화면 배율 — Eye 뒤)을 갖는다. 직교 판정은 `CONTACT_SHADOW_ORTHOGRAPHIC()`(Deferred 조명은 `DeferredIsOrthographicView`, 반투명은 `MaterialPassIsOrthographicView`).
- **CPU 참조**: `ContactShadowReferenceInputs::positions`(반투명 표면 — 비면 깊이에서 다시 만든다)·`materialRule`.
- **장면 T 반투명 판**: 시험 머티리얼 `M_TranslucentContact`·`M_TranslucentContactOff`(DefaultLit Additive, base 0.6, opacity 0.5 — `asset-import`로 만든 TestContent 에셋). 반투명 판들은 따로 꾸몄다: 바닥 둘·뒤 벽·그림자 맵 없는 선반 위에 카메라를 보는 세로 판(장면 T 기본 directional은 먼 쪽이라 카메라 쪽 면이 어둡고, 바닥 위 가로 판은 화면에서 38픽셀뿐이었다), directional은 카메라 쪽 위(−0.5, 0.2, 0.84). 판은 배경·광원 끈 배경·끈 머티리얼·광원 끈 + 끈 머티리얼·켬 머티리얼 다섯이고 장면 T 모든 판에서 point 배율 0이다.
- **시험**: `MaterialSurface_TranslucentContactShadowsDefine`(blend 여섯·traits 칸), `MaterialShaderTraits` 48번 byte, `ContactShadows_ReferenceMaterialRule`, `RenderView` deferredShading. self-test 장면 T 반투명 판은 D3D12에서 판 828픽셀, 가림 528, 경계 18, 보임 528, 어긋남 0이다(D3D11·Vulkan software·OpenGL ES 같은 값, 모두 PASS). 불투명 판 수치는 RS10e2와 같다(point 배율 0으로 보임만 354·291로 바뀜).

### 34.6 주의(43.5f절 BW6 C1)

- **HZB 셀 단위 교차.** 추적은 furthest HZB·시작 mip 1이고 교차 뒤 이분 탐색이 없다(UE SSRTRayCast.ush:511·572 꺼짐). 얇은 물체 가장자리의 계단은 UE와 같은 한계다.
- **뒷면·깊이 한 겹.** 화면 깊이 한 겹만 보므로 물체 뒤를 지나는 광선이 앞면에 맞은 것으로 본다. UE도 뒷면 검사를 껐다(SSRTReflections.usf:298–306). 보이는 문제는 반사 capture 배치로 다룬다.
- **후속 선택지.** 이전 장면 색 bilinear 읽기는 UE `r.SSR.HalfResSceneColor`(기본 0) 대응으로만 들인다.
