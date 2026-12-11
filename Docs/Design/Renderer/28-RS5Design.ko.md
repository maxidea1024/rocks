# 렌더러(Renderer) 설계 — 28. RS5 설계(투명·하늘·안개)

[목차](README.ko.md)

## 28. RS5 설계 — 투명·하늘·안개

17절 RS5 행(투명 3종·정렬·블렌드 모드, distortion, sky atmosphere LUT·pass, height fog)의 구현 설계다. 10장의 결정(투명 pass 셋, 뒤 → 앞 정렬, 투명은 자기 셰이더에서 안개, 하늘·안개는 불투명 조명 뒤 전체 화면 pass — 결정 RN8)을 구현 단위로 내린다. 결정은 권장안으로 확정했다(개정 77).

### 28.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS5a | height fog: 월드 `HeightFogComponent` → 장면 안개 상태 → view 안개 상수(UE `InitFogConstants`) → 전체 화면 안개 pass(두 경로, 불투명 조명 뒤)와 공용 `HeightFog.rsh`(투명이 쓴다) | CPU 참조 함수(UE `GetExponentialHeightFog` 식) 단위 시험, self-test에서 안개 pass 픽셀 = CPU 참조(두 경로 같음) |
| RS5b | 투명: 블렌드 모드 Translucent·Additive·Modulate·AlphaComposite, 머티리얼 pass 타입 `TranslucentVertex`·`TranslucentPixel`(Forward+ 조명 함수·그림자·안개), `MeshPass::Translucent`, view마다 뒤 → 앞 정렬, pass 셋(Standard·AfterDof·AfterMotionBlur — RS6 전에는 셋을 같은 자리에서 차례로) | 투명 시험 머티리얼 넷(TestContent), self-test 블렌드 CPU 참조, 정렬 결정성, 두 경로 같은 영상 |
| RS5c | distortion: 투명 뒤 SceneColor 복사 + offset 버퍼 합성(머티리얼 refraction 출력) | 굴절 offset CPU 참조 |
| RS5c2 | 분리 반투명: 굴절이 있는 view는 일반 반투명을 분리 버퍼에 그리고, 장면색만 휜 뒤 합성(UE `r.Translucency.StandardSeparated`) | 굴절 뒤 반투명이 휘지 않음(self-test 대조·비공허), 설정 끔은 RS5c 결과 그대로 |
| RS5d | sky atmosphere: UE LUT(transmittance·다중 산란·sky view·aerial perspective 볼륨 — 먼 하늘빛 LUT는 sky light와 함께 RS7), 하늘 pass(깊이 0 픽셀), aerial perspective(안개 pass·투명) | LUT 값 CPU 참조(적분 식), 두 경로 같은 영상 |
| RS5e | 두 경로 투명·안개·하늘 영상 대조, 월드 장면에 안개·대기 | 17절 RS5 (a)–(c) |
| RS5g | 안개의 대기 기여(개정 237): 먼 하늘빛 LUT(UE `RenderDistantSkyLightLutCS`), 안개 하늘 ambient·대기 광원 방향성 inscattering(UE `PROJECT_SUPPORT_SKY_ATMOSPHERE_AFFECTS_HEIGHFOG`) | 28.8절: LUT GPU = CPU 참조, 안개 pass·투명 안개 = CPU 참조, 월드 지평선 띠 없음 |
| RS5g2 | 대기 광원 1 산란(개정 240): sky view·aerial perspective·먼 하늘빛 LUT, 하늘 ray march, sky light capture에 광원 1 몫(UE `SECOND_ATMOSPHERE_LIGHT_ENABLED`) | LUT GPU = CPU 참조(광원 둘), 광원 1 없으면 지금과 같음 |
| RS5f | 반투명 pass의 scene depth·color 공급(`MATERIAL_SUPPLY_SCENE` — UE SceneColorCopy·SceneTextures): f1 색 복사(MSAA 포함)·깊이·화면 UV·SceneDepth scene texture·굴절 누적 공급, f2 Deferred GBuffer scene texture·DBuffer 조회 | 28.7절: GPU = CPU 참조(단계 분리), DepthFade·SceneColor 머티리얼이 실제 값 |

### 28.2 RS5a height fog

- **데이터 경로.** `HeightFogComponent`가 Render 상태를 만들면 `RenderSceneSubsystem`이 장면 안개 하나(UE도 장면에서 첫 안개만 쓴다 — `Scene->ExponentialFogs[0]`)를 `SceneChangeList::fog`(바뀐 프레임만, `fogRemoved`)로 보낸다. 값은 UE `FExponentialHeightFogSceneInfo` 변환 그대로다(`SceneCore.cpp:399–407`): 밀도·falloff ÷ 1000, 두 번째 층 높이 = 높이 + offset, 안개 색 = inscattering 휘도, 방향성 색 = 방향성 휘도.
- **view 상수(UE `InitFogConstants` — `FogRendering.cpp:371–445`).** 관측 높이 상한 = min(층 높이 + 65536)(밀도 있는 층만), 원점 접기 = 밀도 × 2^clamp(−falloff × (관측 높이 − 층 높이), −125, 126), `ExponentialFogParameters` (접기₀, falloff₀, 관측 높이 상한, 시작 거리), `…2` (접기₁, falloff₁, 밀도₁, 높이₁), `…3` (밀도₀, 높이₀, 0, cutoff 거리), 색 (rgb, 1 − 최대 불투명도), 방향성 (광원 방향 −dir, 시작 거리 또는 −1), 방향성 색 (색 × 광원 휘도, exponent clamp [1e-6, 1000]). 방향성 광원은 장면 첫 directional(그림자 directional 선택과 같은 규칙)이다. 직교 높이 보정(`r.OrthoFogHeightAdjustment`)과 inscattering cubemap·sky light 영향·볼륨 안개는 후속이다.
- **셰이더 `Fog/HeightFog.rsh`.** UE `GetExponentialHeightFog`(`HeightFogCommon.ush:228–420`)를 옮긴다: 끝 거리(XY 평면), 관측 높이 보정, 시작 거리 교차, 두 층 line integral(`CalculateLineIntegralShared` — Taylor 분기), 방향성 inscattering(`pow(saturate(dot), exponent)` — `PROJECT_EXPFOG_MATCHES_VFOG` 끔·sky atmosphere 영향 없음), cutoff, 최대 불투명도. 결과 (fog 색, 투과율)이다.
- **pass.** 두 경로 모두 불투명 조명 뒤(Deferred는 조명 pass 뒤, Forward+는 base pass 뒤) 전체 화면 PS가 깊이를 읽어 translated 위치를 복원하고 SceneColor에 `dst = fog.rgb + dst × fog.a`로 섞는다(UE 블렌드 `One, SrcAlpha`). 하늘 픽셀(깊이 0)도 안개를 받는다(UE `bFogOnlyOnRenderedOpaque` 기본 거짓) — 거리는 `HeightFogSkyDistance`(UE `UE_OLD_WORLD_MAX` 2,097,152 cm)다. 장면에 안개가 없으면 pass가 없다.
- **CPU 참조.** `Renderer/HeightFog.h`가 view 상수 계산(`ComputeHeightFogConstants`)과 같은 식의 CPU 평가(`EvaluateHeightFog`)를 갖는다. 단위 시험: 손 계산 값(한 층·두 층·시작 거리·끝 거리·cutoff·최대 불투명도·방향성), self-test: 안개 pass 결과 = CPU 참조(채널 2/255 + 2%).

- **구현(개정 78).** 데이터: `RenderHeightFogDesc`(RenderData)·`SceneChangeList::fogChanged`/`fog`(present 거짓이면 없앰), `RenderLightTable::HeightFog()`, `HeightFogComponent`는 광원과 같은 `RenderLightScene` 항목(역할 `Fog` — 광원 목록에 안 들어감, 위치 바뀜은 값 다시 보내기, 설정 바뀜은 Render 상태 다시 만들기)이고 `RenderSceneSubsystem`은 sky와 같은 dirty·in-flight 규칙으로 첫(가장 먼저 추가된) 안개를 보낸다. 상수: 공유 slot `Fog`(`HeightFogConstants` — UE 칸 여섯 + `fogDistances`(끝 거리, 하늘 거리, 카메라 world Z)), `RenderViewResult::fog`·`fogConstants`(방향성 광원 = view 첫 directional). 셰이더: `Fog/HeightFog.rsh`(평가)·`Fog/HeightFogPass.rsf`(엔진 타입 `HeightFogPixel`, 파라미터 View·Fog·`HeightFog`), pass는 `HeightFogGpu`(블렌드 One·SrcAlpha, RGB만). 시험: `HeightFogTests`(수평 광선 투과율은 UE line integral의 f → 0 극한 ln2라 2^(−밀도·ln2·L)), `WorldIntegration_RenderSceneHeightFog`, self-test 4부 장면 E 넷째 프레임(안개 추가 — 둘째 프레임 색을 안개 전 색으로 두 경로 픽셀 모두 대조, 절반 이상 바뀜).

- **볼륨 안개 Warning(개정 226).** `HeightFogSettings::enableVolumetricFog`(UE `bEnableVolumetricFog`)는 `RenderHeightFogDesc::volumetricFog`로 렌더러에 온다. 볼륨 안개·local fog volume·구름은 A25 볼륨 렌더링 후속이라 지금은 그리지 않는다. 조용히 무시하지 않게 `RenderLightTable`이 켜진 안개를 처음 받을 때 Warning 로그 한 번("volumetric fog is not implemented yet")을 낸다. height fog 자체는 그대로 그린다.

### 28.3 RS5b 투명

- **지원 범위.** 블렌드 Translucent·Additive·Modulate·AlphaComposite(AlphaHoldout·TranslucentColoredTransmittance는 기존 TODO 그대로 — 머티리얼 진단), shading model Unlit·DefaultLit, Surface 도메인. 조명은 UE `TLM_SurfaceForwardShading`과 같은 Forward+ 직접광(두 경로 모두 — 투명은 늘 forward)이다. UE 기본 `TLM_VolumetricNonDirectional`(조명 볼륨)은 후속(RS7 GI와 함께)이다.
- **셰이더 타입.** 머티리얼 pass 타입 `TranslucentVertex`·`TranslucentPixel`(원문 `BasePass/TranslucentPass.rsf`, 렌더 경로 조건 없음, 파라미터 메시 pass 넷 + `Fog`)은 투명 블렌드 머티리얼만 컴파일한다. 불투명 pass 타입(ForwardOpaque·GBuffer·DepthPass·ShadowDepth 머티리얼 타입)은 불투명·마스크만 컴파일한다(엔진 기본 머티리얼은 불투명이라 그대로).
- **그리기 항목.** 투명 section은 `MeshPass::Translucent` 항목 하나다(depth·velocity·base·그림자 없음 — UE 기본: 투명은 prepass·velocity·그림자 caster가 아니다, `bCastDynamicShadowAsMasked`·`OutputTranslucentVelocity`는 후속). occlusion 간추리기를 받지 않는다(CPU 가시 행 — 후보 그룹 0, 직접 draw).
- **정렬.** view마다 (행, section)마다 묶음 하나(인스턴스 1)를 만들고 카메라 → world bounds 중심 거리 내림차순(UE `SortByDistance` 기본), 같으면 행·section 오름차순이다(결정적).
- **pass.** 안개 pass 뒤 두 경로 모두 SceneColor(Load)에 그린다. 깊이는 읽기 전용 GreaterEqual(UE 투명 깊이 시험), 블렌드는 UE `GetTranslucentBlendState`(`TranslucentRendering.cpp:2433–2470`): Translucent (SrcAlpha, InvSrcAlpha | 0, InvSrcAlpha), Additive (One, One | 0, InvSrcAlpha), Modulate (DestColor, 0, RGB만), AlphaComposite (One, InvSrcAlpha | 0, InvSrcAlpha). PS 출력은 UE `BasePassPixelShader.usf:2319–2331`: 색 C = (emissive + 직접광) × preExposure, 안개 F = `EvaluateHeightFog`(픽셀 translated 위치)에 대해 Translucent (C·F.a + F.rgb, opacity), Additive (C·F.a·opacity, 0), Modulate (lerp(1, C, F.a²), opacity), AlphaComposite (C·F.a + F.rgb·opacity, opacity). 안개 없는 view는 `NoHeightFogConstants()`(UE `SetupDummyExponentialHeightFogUniformParameters` — 0에 방향성 두 w 칸만 −1, 투과율 1·색 0)를 묶는다(개정 189 정정: 모든 칸이 0이면 방향성 분기 `w ≥ 0`이 열려 `pow(0, 0)`이 NaN이 된다 — 32.6.17절).
- **pass 셋.** UE Standard·AfterDOF·AfterMotionBlur 셋은 DOF·motion blur(RS6)가 있어야 갈린다 — RS5b는 Standard 하나만 두고 머티리얼 속성 `translucencyPass`는 RS6에서 읽는다.
- **시험.** TestContent `M_Translucent`(emissive (0.9, 0.2, 0.1), opacity 0.35 — 개정 226 전에는 0.5라 op와 1 − op가 같아 색 인자 뒤바뀜을 거르지 못했다)·`M_Additive`((0.1, 0.3, 0.6), opacity 0.75)·`M_Modulate`((0.5, 0.8, 0.3))·`M_AlphaComposite`((0.2, 0.4, 0.6), opacity 0.6) — 모두 Unlit 상수. self-test 4부 장면 E 다섯째 프레임에 겹치는 투명 plane 넷을 더해 CPU 참조(넷째 프레임 색 위에 뒤 → 앞으로 위 식 — plane 교차는 ray, plane 경계 1 픽셀은 제외)와 두 경로 대조, 정렬 단위 시험(거리·동률 순).

- **구현(개정 80).** 타입: `TranslucentPassNeeded`(블렌드 넷)인 머티리얼은 `TranslucentVertex`·`TranslucentPixel`만 갖고(파라미터 메시 pass 넷 + Fog) depth·base·그림자 타입은 없다(엔진 기본 머티리얼은 쿠킹 완전성 검사 때문에 모두 컴파일). 그리기 항목: `RebuildDrawItems`가 투명 section을 `MeshPass::Translucent` 하나로만 넣고, `AppendTranslucentBatches`가 view 가시 행에서 item마다 batch 하나(인스턴스 1)를 bounds 중심 거리² 내림차순(동률은 행·item 순)으로 만든다(`RenderViewResult::translucentBatches`). GPU: 안개 pass 뒤 투명 pass(색 대상 1, 깊이 읽기 전용 Load), Fog 묶음은 안개 pass와 함께 쓴다. AlphaComposite의 opacity는 Output 노드 `Opacity` 핀이다(UE Substrate `SUBSTRATE_USE_PREMULTALPHA_OVERRIDE` — 표면 opacity는 1), 나머지 셋은 표면 opacity다. Vulkan: 깊이·스텐실 이미지의 SRV 읽기 layout은 `DEPTH_STENCIL_READ_ONLY_OPTIMAL`(descriptor도 같음 — UE와 같이 DepthRead와 합친 읽기 구간이 layout 하나, 투명 pass의 깊이 읽기와 HZB SRV 읽기가 한 구간이 되며 드러남).

### 28.4 RS5c distortion

굴절(UE distortion — `DistortionRendering.cpp`, `DistortAccumulatePS.usf`, `DistortionCommon.ush`, `DistortApplyScreenPS.usf`)이다. UE의 Substrate 아닌(legacy) 경로를 따른다. Substrate rough refraction(lobe 분산·mip 흐림)과 coverage 고려 합성은 layered surface 전체 때(RS-T12)다.

- **머티리얼 특성.** `MaterialShaderTraits` 버전 3이 플래그 `usesDistortion`을 더한다(UE `IsDistorted`): 블렌드가 Translucent·Additive·AlphaComposite이고(Modulate·AlphaHoldout 제외) 원본 `usesDistortion`이 참이며 `refractionMethod`가 None이 아닐 때다. 셰이더 집합 id가 바뀌므로 엔진·TestContent를 다시 쿠킹한다.
- **머티리얼 소스.** `usesDistortion`일 때만 쓴다(다른 머티리얼 golden은 그대로). `MATERIAL_REFRACTION_INDEX_OF_REFRACTION`·`_PIXEL_NORMAL_OFFSET`·`_2D_OFFSET`·`_INDEX_OF_REFRACTION_FROM_F0` 가운데 하나를 1로, `MATERIAL_REFRACTION_DEPTH_BIAS`(원본 `refractionDepthBias`), `float3 EvaluateMaterialRefractionInput(c)`(Output `Refraction` 핀, 없으면 UE 기본 (1, 0, 0)) — UE `GetMaterialRefraction`처럼 xy가 데이터, depth bias는 define이다.
- **셰이더 타입.** `DistortionVertex`·`DistortionPixel`(원문 `/Engine/Private/BasePass/DistortionPass.rsf`, 조건 `DistortionPassNeeded` = 투명 pass 조건 ∧ `usesDistortion`, 두 경로). 파라미터는 메시 pass 넷이고, `MeshPassParameters`에 `sceneDepth`(distortion pass만 묶는다)를 더한다. 투명 타입도 그대로 갖는다(색은 투명 pass가 그린다). 엔진 타입 `DistortionApplyPixel`(원문 `/Engine/Private/Distortion/DistortionApply.rsf`, 파라미터 View·`DistortionApply`(누적 텍스처·SceneColor 복사본 — 샘플러 없이 Load)).
- **그리기 항목.** `usesDistortion` section은 `MeshPass::Translucent` 항목과 `MeshPass::Distortion` 항목을 둘 다 갖는다. view마다 `AppendTranslucentBatches`(pass 인자)가 같은 규칙으로 `distortionBatches`를 만든다(가산이라 순서는 결과에 상관없지만 결정적이다).
- **누적 pass.** 투명 pass 뒤, distortion batch가 있는 view만이다. 대상은 SceneColor 크기 `RGBA16Float` Distortion(clear 0), 블렌드 One·One(색·alpha)이며 깊이 대상은 없다. 셰이더가 `sceneDepth`를 Load해 가려진 픽셀(픽셀 device z < 장면 device z, reversed-Z)을 버린다(UE 모바일 `ClipOccludedPixel` — 깊이 SRV와 읽기 전용 깊이 대상을 한 pass에 같이 쓰지 않아 D3D11·GL ES에서도 같다). 출력은 UE legacy 식이다:
  - view 법선 N = normalize(translatedWorldToView · 머티리얼 world 법선). 방식별 viewport offset o: IOR — N.xy·(data.x − 1). PixelNormalOffset — (Nᵥ.xy − N.xy)·(data.x − 1), 여기서 Nᵥ는 정점 법선의 view 값이다. 2D offset — data.xy. FromF0 — N.xy·(IOR(F0) − 1), F0 = lerp(0.08·specular, baseColor, metallic), IOR = 2/(1 − √min(max(F0.r, F0.g, F0.b), 0.99)) − 1이다(UE `DielectricF0RGBToIor`).
  - buffer offset b = o·viewSize/bufferSize. |b|가 두 축 모두 1/bufferSize보다 작으면 픽셀을 버린다. b ×= (viewW, viewH)·(0.00023, −0.00023)·(c, (viewW/viewH)·c)이고, c = viewToClip[0][0]이다.
  - 깊이 가중: Z = 장면 view 깊이(ScreenUV + b 픽셀), Z₀ = 픽셀 view 깊이, bias = −depthBias, range = clamp(|bias/2|, 0, 50), b ×= saturate((Z − Z₀)/max(1, range) + bias). 하늘이면 Z = ∞다.
  - b ×= 4, 출력 (max(b, 0), |min(b, 0)|)이다.
- **적용 pass.** SceneColor를 복사(Copy pass)하고, 전체 화면 pass가 SceneColor 전체에 쓴다. b = (rg − ba)/4, uv' = uv + b이고 view 범위 밖이면 uv다. 출력은 복사본을 uv'에서 bilinear로 표본한 값이다(개정 219 정정 — UE와 같은 point, 28.4.1절)(UE rough refraction 없는 경로 — 개정 219에서 UE와 같은 point 표본으로 정정, 28.4.1절). distortion이 없는 픽셀은 b = 0이라 그대로다.
- **CPU 참조.** `Renderer/Distortion.h`의 `ComputeDistortionOffset`(방식·법선·data·view 값 → buffer offset, 깊이 가중 포함)과 단위 시험(방식 넷, 1 픽셀 미만 버림, 깊이 가중, 부호)이다.
- **시험.** TestContent `M_Refraction2D`(Translucent, opacity 0, 2D offset (0.5, −0.3))와 `M_RefractionIor`(Translucent, opacity 0, IOR 1.33)를 쓴다. 둘 다 Unlit emissive 0이라 투명 pass 기여가 0이다. self-test 4부 장면 E 여섯째 프레임에서 카메라를 향한 plane(2D)과 기운 plane(IOR)을 더한다. 기대 영상은 다섯째 프레임 색을 CPU offset 위치에서 bilinear로 표본한 값이고(개정 219부터 point — 28.4.1절), 두 경로를 대조한다(plane 경계 1 픽셀 제외, 허용 오차는 안개와 같다).

- **구현(개정 82).** 누적 텍스처는 SceneColor와 같은 크기(view 사각형은 `viewRectMin`·`renderSize`로 가린다)이고, 셰이더의 옮긴 자리 깊이 Load는 정수 버림 좌표다(CPU 참조도 floor). 깊이 가중의 픽셀 깊이는 `svPosition.z`를 `clipToView`로 되돌린 값, 하늘은 `DISTORTION_SKY_VIEW_DEPTH`(3e38)다. 적용 pass는 Copy pass("SceneColorDistortionSource") 뒤 전체 화면 pass이며 bilinear는 Load 넷을 섞는다(개정 219부터 Load 하나의 point — 28.4.1절)(샘플러 없음 — UE `BufferBilinearUVMinMax` 범위 밖이면 제자리). self-test는 두 plane이 각각 256 픽셀 이상 덮고 64 픽셀 이상 바뀌어야 하며, 장치 여섯(D3D12·WARP·D3D11·WARP·Vulkan·lavapipe)에서 두 경로가 맞는다. 같은 커밋 묶음에서 모듈 시험 연결 오류(iOS·Mac 입력 대응 표, `ResolvedText` 생성자 export)를 고쳤다.

### 28.4.1 RS5c2 분리 반투명

28.4절 적용 pass는 투명 pass가 그린 SceneColor 전체를 복사해 휜다. 그래서 굴절 표면은 자기 색·하이라이트까지 휜다. 머티리얼 쇼케이스 Honey·Ice에서 구체 안에 작고 어긋난 상이 한 번 더 보였다(머티리얼 세션 보고). UE 5.8은 이 문제를 분리 반투명으로 막는다. 굴절이 있으면 일반 반투명을 분리 버퍼에 그리고(`DeferredShadingRenderer.cpp:4011` `bStandardTranslucentCanRenderSeparate = bShouldRenderDistortion`, `TranslucentRendering.cpp:1757`), 굴절이 장면색만 휜 뒤 분리 버퍼를 합성한다(`DistortionRendering.cpp:944–1000` Merge, `DistortApplyScreenPS.usf:211–247`). RS5c2는 이 경로를 옮긴다(개정 219).

- **설정.** `render.translucency.standard_separated`(0·1, 기본 0)이고 view 값은 `ViewDesc::translucencyStandardSeparated`(기본 거짓)다. UE `r.Translucency.StandardSeparated`(`SceneRendering.cpp:412`)는 기본이 0이라 UE 기본 설정에서도 BeforeDOF 머티리얼은 자기 굴절이 생긴다(AfterDOF·AfterMotionBlur 머티리얼은 늘 분리된다 — 28.4.2절, 개정 243 정정). **결정(개정 226에서 바꿈):** Rocks 기본도 UE처럼 0이다. 개정 220은 1이었으나, 분리가 켜지면 다른 반투명이 굴절에 비치지 않아(UE StandardSeparated 1과 같은 동작) 머티리얼 쇼케이스 Glass에 옆 Water 구가 비치지 않았다. 사용자 승인으로 UE 기본에 맞추고 분리는 필요할 때 켜는 선택 사항으로 둔다. 0이면 28.4절 경로 그대로다(자기 굴절 — UE와 같다).
- **조건.** 설정 ∧ view에 distortion batch ∧ 표본 수 1이다(UE `bAllowStandardTranslucencySeparated`도 `MSAASampleCount == 1` — `SceneRendering.cpp:3325`). 굴절 머티리얼은 늘 투명 batch에도 있으므로 투명 batch 조건은 따로 두지 않는다. 하나라도 아니면 28.4절 경로다. 판정은 순수 함수 `StandardTranslucencySeparated(enabled, hasDistortion, sampleCount)`(`Renderer/Distortion.h`)이고 단위 시험이 본다(MSAA 실행에는 굴절이 없어 대체 경로를 self-test가 지나지 않는다). UE는 모바일 경로도 뺀다(`!bIsMobile`). Rocks에는 아직 별도 모바일 렌더 경로가 없어 GL ES도 같은 조건이다. 모바일 경로가 생기면(RS8c3) 그때 뺀다.
- **받아들인 한계.** 설정을 켜면 굴절 표면 뒤의 반투명도 휘지 않는다(분리 버퍼에 함께 있으므로). UE도 같다. self-test 여섯째 프레임 비공허 단언이 바로 이 동작이다.
- **분리 색.** SceneColor 크기 `RGBA16Float` `TranslucencySeparateColor`이고 clear 값은 (0, 0, 0, 1)이다(UE `PF_FloatRGBA`·`FClearValueBinding::Black` — α 1). 투명 pass가 SceneColor 대신 여기에 그린다. 블렌드·깊이 읽기 전용·파이프라인 형식은 같다. α는 배경 가시도다. 블렌드 alpha 식이 이미 dst·(1 − α)이고 Additive 출력 α는 0, Modulate는 α를 쓰지 않는다(UE `GetTranslucentBlendState` 주석 "alpha channel used by separate translucency").
- **분리 투과(modulate).** Modulate 블렌드 batch가 있으면 둘째 pass `Renderer.TranslucentModulate`가 그 batch만 `TranslucencySeparateModulate`에 같은 Modulate 블렌드(DestColor·Zero, RGB 쓰기)로 그린다. 이 텍스처는 SceneColor 크기에 clear (1, 1, 1, 1)이다(UE `TPT_TranslucencyStandardModulate` — `ShouldDrawInTranslucentBasePass` `TranslucentRendering.cpp:2109`, clear White). 형식은 UE `PF_FloatR11G11B10` 대신 `RGBA16Float`이다. 투명 파이프라인 형식을 하나로 두기 위함이고, 정밀도는 더 높다. 첫 pass도 Modulate batch를 그려 분리 색에서 그 뒤의 투명 색을 곱한다(UE Standard pass도 Modulate를 그린다). Modulate batch가 없으면 흰 1×1(`AmbientOcclusionWhite`)을 묶는다(UE `GetColorModulateForRead`의 `GetWhiteDummy`).
- **적용 표본 정정(28.4절).** UE 비-rough 적용은 `SceneColorTextureSampler = TStaticSamplerState<>`(`DistortionRendering.cpp:873`)이다. 그 기본 필터는 `SF_Point`·clamp이고(`RHIStaticStates.h:60`), MSAA 판은 `Load(TexToPixCoords(uv'))`다. bilinear(trilinear)는 Substrate rough refraction(`r.Refraction.Blur`, `:187–190`)에서만 쓴다. 28.4절의 Load 넷 bilinear는 UE와 달랐다. 그래서 RS5c2에서 두 판(1표본·표본별) 모두 floor(uv'·bufferSize)의 Load 하나로 바꾼다(view 범위 검사 `BufferBilinearUVMinMax`는 그대로). bilinear는 rough refraction(RS-T12)과 함께 돌아온다. CPU 대조도 point 표본으로 바꾼다. GPU offset은 RGBA16Float 누적이라 CPU double과 조금 다르므로, 옮긴 위치가 texel 경계에서 축마다 |offset 픽셀| × `DistortionOffsetRelativeError`(1/512 — float16 반 ulp 넷) + `DistortionPointAmbiguityFloorPixels`(0.001 픽셀) 안이면 그 픽셀은 모호로 빼고 개수를 출력한다. 고정 창(0.05 픽셀)은 쓰지 않는다: 시험 plane offset(Offset2D 약 7.54·4.52 픽셀, IOR 약 2.49 픽셀)이 모두 경계 0.01–0.04 픽셀 안에 떨어져 고정 창이면 굴절 픽셀이 전부 모호가 된다(첫 구현 실행에서 확인).
- **적용 합성.** Copy pass(이제 반투명이 없는 장면색) 뒤 적용 PS의 합성판 `DistortionApplyCompositePixel`을 쓴다(1표본만, define `DISTORTION_COMPOSITE_TRANSLUCENT`). d는 위 point 표본 결과, (C, a)는 분리 색 Load(픽셀), T는 투과 Load(min(픽셀, 크기 − 1) — 흰 1×1 대체를 그대로 읽는다)다. 출력은 rgb = d.rgb·a·T + C.rgb, α = d.a·a·dot(T, 1/3)이다(UE Merge). UE는 Apply(새 대상) → Merge 두 pass이고 stencil로 굴절·분리 반투명 픽셀만 그린다. Rocks는 복사본을 읽는 한 pass가 view 전체를 쓴다. 굴절·반투명이 없는 픽셀은 b = 0, C = 0, a = 1, T = 1이라 결과가 같다. SceneColor α(UE 식)는 Rocks에서 읽는 곳이 없다(후처리·TAA는 rgb만 읽고, TAA의 α는 자기 history다). 그래서 시험은 rgb만 대조한다.
- **동치.** 분리 누적은 직접 블렌드와 같은 식이다. 층마다 Translucent C ← c·α + C(1 − α), a ← a(1 − α); Additive C ← C + c; Modulate C ← C·m, T ← T·m; AlphaComposite C ← c′ + C(1 − α), a ← a(1 − α)이다. 장면 S 위 결과 S·a·T + C는 같은 순서의 직접 블렌드와 같다(Modulate 뒤 층의 (1 − α)는 a에 곱해지고 C·m 항에도 들어간다). 차이는 굴절이 S만 휜다는 점이다.
- **파라미터·타입.** `DistortionApplyCompositeParameters`(distortion·sceneColorCopy·translucentColor·translucentTransmittance)와 엔진 PS 타입 하나를 더한다. 엔진 셰이더 재쿠킹이 필요하다. `DistortionApplyInputs`에 분리 색·투과를 더한다. 둘 다 null이면 28.4절 경로다. 하나만 있거나(렌더러는 늘 흰 대체를 묶는다), 분리 입력이 있는데 표본 수가 1이 아니면 InvalidArgument다(호출 계약 위반 — Log Error). 묶기 실패 Error 문구는 분리 때 "the scene color is not refracted and the separated translucency is lost"로 바꾼다. 흰 대체는 기존 `AmbientOcclusionWhite`를 같이 쓴다(일반 흰 시스템 텍스처로 옮기는 것은 이름 정리 후속).
- **CPU 참조.** `Renderer/Distortion.h` `CompositeSeparatedTranslucency`(장면 rgba, 분리 색 rgba, 투과 rgb → rgba)와 분리 누적 `AccumulateSeparatedTranslucency`(블렌드 모드·출력 rgb·α → C·a·T 갱신)이다. 단위 시험: UE Merge 식(회색 투과 α), 블렌드 넷의 누적과 직접 블렌드 동치(무작위 층 순서 여럿), Modulate 뒤 Translucent 층, `StandardTranslucencySeparated`(설정·굴절·표본 수 1·2·4)다.
- **시험.** self-test 장면 E 여섯째 프레임(굴절)은 분리 켬(기본)이다. 기대값 = 넷째 프레임(안개) 색을 CPU offset 위치에서 point 표본한 값 × a·T + C이다. (C, a, T)는 투명 plane 넷과 굴절 plane 둘(opacity 0·emissive 0 — 기여 0, 안개 색 × 0)을 위 누적으로 계산한다. 다섯째 프레임 대조도 같은 누적 함수로 바꿔(S·a·T + C) 동치를 회귀로 본다. 굴절·투명 plane 경계 1 픽셀은 뺀다. 여섯째 프레임 바로 뒤에 둘째 판을 끼운다. 둘째 판은 장면을 그대로 두고 view 설정만 끈다. 이 판은 28.4절 대조(다섯째 프레임 색을 같은 위치에서 point 표본한 값)를 쓴다. 뒤 프레임의 서수는 장면 이야기 순서라 이 판을 세지 않는다. 비공허는 셋이다.
  - (1) 분리 켬 기대와 끔 기대가 허용 오차보다 크게 다른 픽셀이 `DistortionMinChangedPixels`(64) 이상이고, 그 픽셀에서 GPU가 켬 기대에 맞는다(굴절 plane 뒤의 투명 plane이 휘지 않음).
  - (2) 대조한 픽셀 가운데 항목별 개수가 각각 `TranslucentMinCoveredPixels`(256) 이상이다: b ≠ 0 ∧ a < 1 − ε, b ≠ 0 ∧ T ≠ 1(IOR plane 뒤 Modulate plane), b ≠ 0 ∧ max(C) > ε(ε = `SeparatedTermEpsilon` 1e-3). a·T를 옮긴 uv에서 읽거나 T를 빠뜨리는 구현은 여기서 드러난다.
  - (3) GPU 여섯째 프레임과 그 둘째 판 영상이 허용 오차보다 크게 다른 픽셀이 64 이상이다(설정이 실제로 경로를 바꿈).
  - 굴절 plane은 opacity 0·emissive 0이라 C에 기여하지 않는다. 그래서 굴절 표면 자기 색(Honey·Ice)의 비굴절을 직접 단언하지는 않는다. 같은 batch 경로(굴절 머티리얼의 투명 batch도 분리 버퍼로 감)라 받아들인다. emissive가 있는 굴절 시험 머티리얼은 TestContent 재쿠킹이 필요해 후속이다.
  - 둘째 판 프레임을 끼우면 이후 프레임 번호가 밀리므로 장면 E의 뒤 대조를 모두 다시 돌린다(self-test 전체 실행). MSAA 실행(31.9절)은 굴절이 없어 그대로다.

- **주의(UE와 같은 결과) — 분리 반투명 유리가 뿌옇게 보임(개정 226).** 머티리얼 세션 `M_Glass`(DefaultLit, base color 0.92, 가운데 opacity 약 0.14, IOR 1.5) 캡처에서 분리 켬이 끔보다 유리 가운데가 밝고(182 → 214) 받침 그림자 대비가 줄었다(표준편차 64.7 → 9.1). 유리 자기 색 C(밝은 base color의 조명 결과)가 분리 버퍼에서 휘지 않은 채 d·a 위에 더해지고 tone map 어깨가 대비를 누른 결과다. 합성 식 d·a·T + C와 분리 α는 `M_AlphaComposite`(opacity 0.6)·`M_Translucent` 대조가 맞으므로 UE와 같은 결과로 본다. 맑은 유리는 base color를 0 가까이 두거나 `render.translucency.standard_separated` 0(UE 기본)을 쓴다. 고치지 않는다.

### 28.4.2 RS5c3 AfterDOF·AfterMotionBlur 분리 반투명(개정 243)

머티리얼 세션 보고로 28.4.1절의 "UE 기본 설정도 자기 굴절이 생긴다"는 BeforeDOF 머티리얼에만 맞다는 것이 드러났다. UE 머티리얼 기본 pass는 `MTP_AfterDOF`(`Material.cpp:1182`)이고 Rocks traits 기본도 `AfterDepthOfField`(`MaterialShaderTraits.h:42`)다. 쇼케이스 머티리얼이 모두 이 값이다. UE는 `r.SeparateTranslucency`(기본 1 — `SceneRendering.cpp:403`)가 켜져 있으면 AfterDOF·AfterMotionBlur 머티리얼을 늘 분리 버퍼에 그린다(`IsSeparateTranslucencyEnabled` `TranslucentRendering.cpp:276–295`). 굴절(`DeferredShadingRenderer.cpp:4026`)은 그보다 먼저 장면색만 휘고, 분리 버퍼는 후처리에서 합성된다. 그래서 AfterDOF 반투명은 휘지 않고 굴절에 비치지도 않는다. RS5c3은 이 경로를 옮긴다.

- **UE 동작.**
  - 허용: `ViewFamily.bAllowTranslucencyAfterDOF` = 분리 반투명 표시 ∧ `r.SeparateTranslucency` ≠ 0(`SceneRendering.cpp:3295–3306`). 표시 조건에 `EngineShowFlags.PostProcessing`이 있어 반사 capture는 허용되지 않는다.
  - 허용이면 pass 다섯을 이 순서로 그린다(`TranslucentRendering.cpp:2221–2235`): Standard → StandardModulate(StandardSeparated일 때) → AfterDOF → AfterDOFModulate → AfterMotionBlur. 아니면 모든 반투명을 한 묶음 `TPT_AllTranslucency`로 장면색에 그린다(한 정렬).
  - 묶음(`ShouldDrawInTranslucentBasePass` `:2097–2125`): Standard는 AfterDOF·AfterMotionBlur가 아닌 머티리얼, AfterDOF는 AfterDOF 머티리얼(`BLEND_ColoredTransmittanceOnly` 제외 — `:2113`), AfterDOFModulate는 그중 Modulate(·dual blend), AfterMotionBlur는 AfterMotionBlur 머티리얼이다. AfterMotionBlur에는 modulate pass가 없다. Standard 갈래에는 AfterDOF 머티리얼을 앞으로 당기는 조건 둘(`AutoBeforeDOFTranslucencyBoundary` — DOF가 켜졌을 때만, `SceneRendering.cpp:3028–3030`; PSO 설정 `bTranslucencyStandardBeforeDOF`)이 더 있다. Rocks에는 DOF가 없어 경계가 늘 0이고 PSO 설정도 없어 두 조건은 옮기지 않는다. `BLEND_ColoredTransmittanceOnly`는 Rocks에 없다(ThinTranslucent·Substrate 때 RS9d에서 이 제외와 함께 더한다).
  - 깊이: AfterMotionBlur pass는 깊이 시험이 없다(`:1754` `bDepthTest`, `:1801–1806` "No depth test on post-motionblur translucency" — depth target을 묶지 않는다). 그래서 불투명 뒤에 있어도 보인다.
  - scene color 복사본(28.7절 RS5f)은 모든 반투명 pass 앞에서 한 번 만든다(`:2175`). 그래서 AfterDOF 머티리얼의 SceneColor 읽기에는 Standard 반투명이 없다.
  - StandardSeparated(28.4.1절)는 Standard pass에만 걸린다(`:1757`). AllTranslucency에는 걸리지 않는다.
  - 합성: AfterDOF는 DOF가 합성하거나, DOF가 없으면 `FTranslucencyComposition`(`ComposeToNewSceneColor`)가 DOF 자리에서 새 장면색에 합성한다(`PostProcessing.cpp:966–1072`). 이 자리는 TAA(`:1145`) 앞이다. AfterMotionBlur는 motion blur가 합성하거나, 없으면 motion blur 자리(TAA 뒤)에서 새 장면색에 합성한다(`:1275–1290` — TAA 출력은 history라 덮어쓰지 않는다).
  - 식(`ComposeSeparateTranslucency.usf` `MainPS`): rgb = S·a·T + C, α = S.a·a·평균(T)이다. 28.4.1절 Merge와 같다. 다른 크기면 bilinear로 표본하고 UV를 분리 버퍼 사각형 안(texel 반 칸 안쪽)으로 자른다.
  - MSAA: 분리 버퍼는 장면과 같은 표본 수이고(`:344`) resolve한 뒤 합성한다.
- **설정.** `render.translucency.separate`(0·1, 기본 1 — UE `r.SeparateTranslucency`)다. view 값은 `ViewDesc::translucencySeparate`(기본 참)이고 호스트가 준다. view 판정은 설정 ∧ capture face view(sky light·반사)가 아님이다. 거짓이면 지금 경로 그대로다(한 묶음, 28.4.1절 분리도 하지 않는다 — UE AllTranslucency).
- **묶음 나눔.** 순수 함수 `TranslucencyBucketOf(pass, separateAllowed)`(`Renderer/TranslucencyComposition.h`)가 Standard·AfterDof·AfterMotionBlur를 준다. 허용이 아니면 늘 Standard다. 투명 batch 목록(뒤 → 앞)을 머티리얼 `traits.translucencyPass`로 순서를 지키며 셋으로 나눈다(UE도 pass마다 따로 정렬한다). 표에 없는 머티리얼 batch는 Standard에 둔다(그리기 기록이 어차피 건너뛰고 원인을 남긴다).
- **그리기.** 투명 pass를 UE 순서로 그린다. Standard는 지금과 같다(장면색, 또는 28.4.1절 조건이면 분리 색·투과). 28.4.1절 조건의 "투명 batch 있음"은 Standard batch 있음으로 좁힌다. AfterDOF는 `TranslucencyAfterDOFColor`(RGBA16Float, 장면 크기, view 표본 수, clear (0, 0, 0, 1))에 그리고, 그중 Modulate batch는 `TranslucencyAfterDOFModulate`(같은 형식, clear 흰색)에 한 번 더 그린다(pass `Renderer.TranslucentAfterDOFModulate`). AfterMotionBlur는 `TranslucencyAfterMotionBlurColor`(같은 형식, clear (0, 0, 0, 1))에 그린다. 깊이는 Standard·AfterDOF가 읽기 전용 장면 깊이이고, AfterMotionBlur는 depth target 없이 깊이 시험을 끈 파이프라인으로 그린다(UE). 모두 굴절 누적 pass보다 먼저다. scene color 복사본(28.7절)은 지금처럼 첫 투명 pass 앞에서 한 번 만들고 세 묶음이 같이 읽는다. **빈 묶음.** 묶음에 batch가 없으면 그 버퍼·투과·합성 pass를 만들지 않는다(UE `ShouldRenderTranslucency`·`IsValid`). AfterMotionBlur의 둘째 합성도 그 묶음이 있을 때만이다.
- **합성 pass.** `AddTranslucencyComposePasses`(`Renderer/TranslucencyComposeGpu.h`)다. UE처럼 새 장면색 텍스처(`SceneColor`, 같은 desc)를 만들어 view 사각형에 전체 화면 PS로 쓰고(사각형 밖은 장면색 clear 값), 렌더러의 장면색을 그것으로 바꾼다. 1표본 PS `TranslucencyComposePixel`은 픽셀 Load, 표본별 PS `TranslucencyComposeMsaaPixel`(define `MSAA_SAMPLE_COUNT`, `SV_SampleIndex`)은 표본 Load다. 식은 UE 식 그대로다. 투과가 없으면 흰 대체를 묶는다: 1표본은 흰 1×1(`AmbientOcclusionWhite`), MSAA는 view 표본 수의 흰 1×1(clear만 하는 pass)이다. 셰이더는 Load 좌표를 텍스처 크기 − 1로 잘라 대체도 같은 식으로 읽는다(28.4.1절과 같다).
- **합성 자리.**
  - AfterDOF: 굴절 적용 뒤(굴절이 없으면 투명 pass 뒤), MSAA resolve 앞이다. Rocks에는 DOF가 없고 후처리가 TAA부터라 UE의 DOF 자리와 같다. MSAA view는 표본별로 합성한 뒤 기존 resolve(31.3절 휘도 가중, 한 번)를 지난다. **UE와 다름:** UE는 분리 버퍼를 따로 resolve하고 resolve된 장면색에 합성한다. 표본이 고른 내부 픽셀은 같고, 가장자리 픽셀만 resolve 가중이 다르다. 특히 합성 뒤에 휘도 가중 resolve(31.3절)가 걸리므로 밝은 Additive 반투명의 가장자리가 UE(분리 버퍼 평균 resolve)보다 눌린다. resolve를 한 번으로 두려 이렇게 정한다.
  - AfterMotionBlur: 1표본 TAA view는 후처리 사슬의 TAA 바로 뒤(UE motion blur 자리 — Rocks에는 motion blur가 없다)에서 compute pass `Renderer.PostTranslucencyCompose`가 새 텍스처에 합성한다. TAA history는 그대로다. TAA가 출력 크기로 올리면(MainUpsampling) 분리 버퍼를 bilinear로 표본하고, UV를 render 사각형 texel 반 칸 안쪽으로 자른다(UE `SeparateTranslucencyUVMin·Max`). 그 밖의 view(TAA가 아니거나 MSAA)는 AfterDOF 합성 바로 뒤에 같은 합성 pass를 투과 없이 한 번 더 돌린다. TAA가 없으면 UE도 그 사이에 단이 없어 같은 결과다. **UE와 다름:** MSAA TAA view(Rocks는 허용, UE는 MSAA가 AA 방식이라 TAA와 함께 쓰지 않음)는 TAA 앞에서 합성한다(분리 버퍼가 MSAA라 TAA 뒤 단일 표본 사슬에서 읽을 수 없다).
- **굴절과의 관계(UE와 같은 결과).** AfterDOF·AfterMotionBlur 반투명은 굴절 때 장면색에 없다. 그래서 휘지 않고(Honey·Ice 자기 굴절이 사라짐), 굴절 표면 너머로 비치지도 않는다. 28.4.1절 주의의 Glass(옆 Water 구가 비치지 않음·뿌옇게 보임)는 이제 `standard_separated`와 상관없이 AfterDOF 머티리얼의 기본 동작이다. 비치게 하려면 머티리얼 pass를 BeforeDOF로 둔다(UE와 같다).
- **받아들인 한계(UE와 같음).** AfterMotionBlur의 Modulate 머티리얼은 분리 색만 곱한다(배경을 곱하지 않는다 — UE에 AfterMotionBlur modulate pass가 없다). AfterMotionBlur는 TAA 뒤라 jitter가 풀리지 않는다.
- **dual blend.** ThinTranslucent(RS9d)가 들어오면 AfterDOFModulate 묶음에 더한다(UE `IsDualBlendingEnabled`). 지금은 Modulate 블렌드만이다.
- **모바일(RS8c3 메모).** UE 모바일 분리 반투명은 HDR ∧ MSAA 아님일 때만이다(`SceneRendering.cpp:3302–3305`). 모바일 경로가 생기면 이 조건을 더한다.
- **영향(기본 pass가 AfterDOF).**
  - TestContent 반투명 머티리얼 가운데 아래 시험 머티리얼 넷만 BeforeDOF로 고정한다. 나머지(`M_Refraction2D`·`M_RefractionIor`·`M_SceneColorTint`·`M_SceneDepthFade`·`M_ProfileTranslucent`·`M_SceneSupply*`)는 기본 AfterDOF로 둔다. 실제 기본 경로를 많이 지나게 하기 위함이다. 단층 값은 S·a + C로 직접 블렌드와 같고 분리 버퍼가 RGBA16Float라 정밀도도 같다. 굴절 머티리얼 둘은 opacity 0·emissive 0이라 어느 묶음이든 기여가 0이다(28.4.1절 CPU 누적 그대로).
  - 그래프 pass 순서·개수 단언(32.6.18절 "재합성 < 대기 < 안개", 장면 I pass 순서 등)은 `Renderer.TranslucencyCompose`가 늘어도 성립하는지 self-test 전체 실행으로 확인하고, 깨지면 단언을 새 순서로 고친다.
  - 월드 기준 영상(`WorldScene.png`)은 `--self-test`로 다시 대조하고 바뀌면 화면을 확인해 다시 만든다. 머티리얼 쇼케이스(Honey·Ice 자기 굴절 사라짐, Glass)는 머티리얼 세션에 hash와 함께 알린다.
- **파라미터·타입.** `TranslucencyComposeParameters`(sceneColor·translucentColor·translucentTransmittance — Texture2D)와 MSAA 판 `TranslucencyComposeMsaaParameters`(Texture2DMS), compute `PostTranslucencyCompose`(root 상수: 출력 사각형, 분리 버퍼 UV 변환·min·max), 엔진 셰이더 타입 셋을 더한다. 엔진 셰이더 재쿠킹이 필요하다. `PostChainInputs`에 AfterMotionBlur 색(null이면 없음)을, `PostChainOutputs`에 합성 결과(시험 readback)를 더한다.
- **CPU 참조.** 합성은 기존 `CompositeSeparatedTranslucency`·`AccumulateSeparatedTranslucency`(28.4.1절)를 쓴다. 단위 시험은 `TranslucencyBucketOf`(pass 셋 × 허용)와 AfterMotionBlur 합성 자리 판정 `AfterMotionBlurComposedInPost(samples, antiAliasing)`을 본다.
- **시험 머티리얼.** 기존 `M_Translucent`·`M_Additive`·`M_Modulate`·`M_AlphaComposite`는 Standard 경로(28.3·28.4·28.4.1절) 시험이므로 `traits.translucency.pass`를 `BeforeDepthOfField`로 명시한다(기존 단언 그대로). 같은 값의 AfterDOF 사본 넷(`M_TranslucentAfterDof`·`M_AdditiveAfterDof`·`M_ModulateAfterDof`·`M_AlphaCompositeAfterDof`)과 `M_TranslucentAfterMotionBlur`(Unlit, emissive (0.1, 0.6, 0.3), opacity 0.5)를 더한다. TestContent 재쿠킹이 필요하다.
- **self-test 장면 E.** 굴절 둘째 판(분리 끔) 바로 뒤에 셋째 판을 끼운다. 투명 plane 넷을 같은 자리의 AfterDOF 사본으로 바꾸고 view 분리 설정은 끈 채 그린다. 다음 프레임에서 BeforeDOF로 되돌린다. 셋째 판은 뒤 프레임 서수에 세지 않는다.
  - 기대값은 28.4.1절 분리 켬 기대(안개 프레임 색을 CPU offset에서 point 표본한 값 × a·T + C)다. AfterDOF는 설정과 상관없이 휘지 않기 때문이다.
  - 비공허(1): 분리 켬 기대와 끔 기대가 허용 오차보다 크게 다른 픽셀이 64 이상이고, 그 픽셀에서 GPU가 켬 기대에 맞는다.
  - 비공허(2): 28.4.1절 (2)의 항목별 개수(b ≠ 0 ∧ a < 1 − ε, b ≠ 0 ∧ T ≠ 1, b ≠ 0 ∧ max(C) > ε)가 각각 256 이상이다.
  - 비공허(3): 셋째 판 GPU 영상과 둘째 판 GPU 영상이 허용 오차보다 크게 다른 픽셀이 64 이상이다.
  - 그래프: 셋째 판 그래프에 `Renderer.TranslucencyCompose`가 있고, 둘째 판에는 없다(BeforeDOF만이라 AfterDOF 묶음이 비어 합성 pass를 만들지 않는다).
  - 교체 방법: 같은 instance id에 `materialAssignments`로 머티리얼만 바꾸고, 다음 프레임(대기 프레임)에서 같은 방법으로 되돌린다. 대기 프레임이 지금처럼 같은 id를 지우므로 id가 겹치지 않는다.
- **self-test MSAA 장면(31.9절).** 대기 프레임에 AfterDOF 사본 plane 넷과 AfterMotionBlur plane 하나를 더한다(장면 E 투명 plane 자리, AfterMotionBlur는 그 앞 다른 자리).
  - 기존 MSAA ↔ 1표본 대조가 표본별 합성을 본다. 비공허: 대조한 내부 픽셀 가운데 AfterDOF plane이 덮은 픽셀(1표본 실행 분리 색 a < 1 − ε)이 256 이상이다.
  - 표본별 읽기: 펼친 MSAA 색에서 깊이 표본이 모두 같은데(불투명 가장자리가 아님) 색 표본이 허용 오차보다 크게 다른 픽셀이 64 이상이다. 그 차이는 반투명 plane 가장자리에서만 생기므로, 표본 0만 읽는 합성 PS는 여기서 드러난다.
  - AfterMotionBlur 깊이 시험 없음: AfterMotionBlur plane 일부를 불투명 cube 뒤에 둔다. 가려진 픽셀에서도 분리 색 (C, a)가 CPU 값과 맞는 픽셀이 64 이상이다.
  - TAA가 아닌 view의 AfterMotionBlur(AfterDOF 바로 뒤 합성): 1표본 실행 Forward view의 AfterMotionBlur 합성 앞 장면색과 분리 색을 읽어, 픽셀마다 출력 = 앞·a + C를 단언하고 plane 내부 (C, a)가 CPU 값인 픽셀이 256 이상임을 본다. MSAA 실행은 기존 MSAA ↔ 1표본 대조가 같은 plane 내부를 비교하므로, MSAA 판이 AfterMotionBlur를 빠뜨리면 거기서 드러난다.
  - 1표본 실행 TAA view는 AfterMotionBlur를 TAA 뒤에 합성한다. TAA 출력(history), AfterMotionBlur 분리 색, 합성 결과를 읽는다. 픽셀마다 합성 = history·a + C(RGBA16Float 허용 오차)를 단언한다.
  - TAA view 비공허: plane 내부에서 (C, a)가 CPU 값(emissive·opacity, 1 − opacity)과 맞는 픽셀이 256 이상이다. 같은 픽셀에서 history와 합성이 다르다.
  - MSAA 실행 TAA view는 TAA 앞 합성 경로를 지난다(그래프에 `Renderer.PostTranslucencyCompose`가 없음을 단언한다).
  - 남는 빈칸(후속 RS-T26): TAA 뒤 합성의 UV 변환·min/max는 MainUpsampling·원점 아닌 view 사각형에서만 의미가 있는데, MSAA 장면 TAA view는 Main·원점 사각형이다. 그 대조는 RS-T26으로 둔다.
- **단계.** 스펙 교차검증 → 구현(설정·묶음·버퍼·합성 PS·post compute·시험 머티리얼·self-test) → 재쿠킹 → EngineTests(RendererSettings·Distortion·RendererShaderTypes·TranslucencyComposition) → renderer self-test → push → 머티리얼 세션에 hash 알림이다.

### 28.5 RS5d sky atmosphere

UE sky atmosphere(`SkyAtmosphere.usf`·`SkyAtmosphereCommon.ush`·`SkyAtmosphereRendering.cpp`·`SkyAtmosphereCommonData.cpp`)의 기본 경로를 옮긴다: transmittance·다중 산란 LUT(장면), sky view LUT·카메라 aerial perspective(AP) 볼륨(view), 하늘·AP 전체 화면 pass(UE `FASTSKY`·`FASTAERIALPERSPECTIVE` — 기본 켜짐), 태양 원반, 대기 태양 광원의 transmittance. 먼 하늘빛 LUT(`DistantSkyLightLut` — sky light·height fog 기여)와 sky light 실시간 capture는 RS7, 구름·볼륨 그림자(`SAMPLE_OPAQUE_SHADOW`·`SAMPLE_CLOUD_*`)·픽셀마다 transmittance(`bPerPixelAtmosphereTransmittance`)·holdout·직교 투영 보정·StateVersioning(LUT 재사용)은 후속(RS-T13)이다.

- **나눔.** RS5d1 데이터·CPU 참조, RS5d2 GPU LUT·하늘 pass·광원 transmittance·self-test, RS5d3 투명 AP(안개 위 AP)·월드 장면이다.
- **데이터(RS5d1).** `RenderSkyAtmosphereDesc`(RenderData)는 UE `FAtmosphereSetup::InternalInit`(`SkyAtmosphereCommonData.cpp:93–147`) 변환 뒤 값이다: 바닥 반경 km, 꼭대기 반경 = 바닥 + max(0.1, 대기 높이), 지면 albedo(sRGB 8비트 → 선형), 다중 산란 배율 clamp [0, 100], Rayleigh 산란 = 색 × 배율(≥ 0), Rayleigh 밀도 지수 = −1/지수 분포, Mie 산란·흡수·소광(산란 + 흡수), Mie g, Mie 밀도 지수, 흡수(오존) 소광, 텐트 분포 → 층 폭·선형항 둘·상수항 둘, 행성 중심 km(`SkyAtmosphereComponent::PlanetCenterKm` — 변환 방식 셋), 하늘 휘도 배율, 하늘·AP 휘도 배율, AP 거리 배율, AP 시작 깊이 km, trace 표본 배율, transmittance 최소 광원 고도각, `renderInMainPass`. Rocks 작업 색공간은 sRGB라 UE 색공간 변환은 항등이다. `SceneChangeList::skyAtmosphereChanged`/`skyAtmosphere`(present 거짓이면 없앰)이고 `SkyAtmosphereComponent`는 안개와 같은 `RenderLightScene` 항목(역할 `SkyAtmosphere`)이다 — 장면에 여럿이면 가장 최근에 추가된 대기를 쓴다(UE `SkyAtmosphereStack.Last()` — 안개의 첫 항목 규칙과 다르다).
- **대기 광원.** `RenderLightDesc`에 `atmosphereSunLightIndex`(−1 없음, 0·1)와 `atmosphereSunDiskColorScale`을 더한다(`DirectionalLightComponent`의 `atmosphereSunLight`·`atmosphereSunLightIndex`·`atmosphereSunDiskColorScale`). 번호마다 장면 directional 가운데 색 휘도가 가장 큰 것(같으면 렌더러 광원 표의 행이 작은 것 — UE `FScene::AddLightSceneInfo` 4713행 규칙, 동률은 결정적 순서)이 대기 광원이다. RS5d는 번호 0만 대기 산란에 쓴다(UE `SECOND_ATMOSPHERE_LIGHT_ENABLED` 기본 0 — 번호 1은 원반·transmittance만). 값: 방향 = 광원 쪽 단위 벡터, 우주 조도 = 광원 색(UE `GetOuterSpaceIlluminance`), 원반 cos 반각 = √(1 − sourceRadius²)(directional sourceRadius는 sin 반각), 원반 휘도 = 원반 색 배율 × 우주 조도 / (2π(1 − cos 반각))(UE `GetLightDiskLuminance`), 지면 transmittance = UE `GetTransmittanceAtGroundLevel`(지면 + 0.5 km, 고도각 ≥ 최소 고도각, 표본 15 균등 — CPU). 대기가 있으면 대기 광원의 조명 색 = 색 × 지면 transmittance(UE `GetSunIlluminanceAccountingForSkyAtmospherePerPixelTransmittance`), 없으면 그대로다(UE `ResetAtmosphereLightsProperties`).
- **view 상수(공유 slot `SkyAtmosphere`).** UE `FAtmosphereUniformShaderParameters`·`FSkyAtmosphereInternalCommonParameters`·view 몫을 한 블록으로 둔다: 위 대기 값, LUT 크기·역수, 표본 수(transmittance 10, 다중 산란 15, 하늘 최소 2·최대 min(32 × 배율, 32)·거리 150 km, sky view 최소 4·최대 min(32 × 배율, 32)·거리 150 km, AP 조각당 max(1, min(2 × 배율, 2))), AP 깊이 해상도 16·조각 길이 96/16 = 6 km, AP 시작 깊이 km = max(시작 깊이 cm, near) × 10⁻⁵(UE `GetValidAerialPerspectiveStartDepthInCm`), view 값(UE `FAtmosphereSetup::ComputeViewData` — 카메라가 행성 표면 + 5 m보다 낮으면 표면으로 올린 하늘 카메라 위치, 행성 중심(translated cm)과 view 높이, sky view 기준 축 Forward·Left·Up — Forward는 view 앞, 거의 평행이면 Duff 2017 기저), 대기 광원 0·1의 방향·우주 조도 × 하늘·AP 배율·원반 cos 반각·원반 휘도. Renderer/SkyAtmosphere.h `ComputeSkyAtmosphereConstants`가 채운다. 대기가 없는 view는 slot을 0으로 둔다.
- **LUT(RS5d2).** 모두 `RGBA16Float`이다(UE 알파 지원·모바일 경로 `PF_FloatRGBA` — 3채널 UAV 저장을 피한다). transmittance 256×64(√ 인코딩 — UE `EncodeTransmittance`)·다중 산란 32×32는 대기가 있는 프레임마다 한 번, sky view 192×104·AP 32×32×16(Texture3D)은 대기가 있는 view마다다. compute 타입 넷(`SkyTransmittanceLut`·`SkyMultiScatteringLut`·`SkyViewLut`·`SkyAerialPerspectiveVolume`, 원문 `/Engine/Private/Sky/SkyAtmosphereLuts.rsf`, group 8×8(×1), AP는 4×4×4)이고 식은 UE CS(1167–1412행·1535–1700행) 그대로다 — 다중 산란은 위·아래 두 방향(UE `#elif 1` 경로), 5차 급수, MULTISCATTERING_APPROX_SAMPLING은 sky view·AP·하늘 pass에서 켠다(UE 퍼뮤테이션 기본 — 다중 산란 LUT 활성). 표본 오프셋은 0.3 고정(UE `DEFAULT_SAMPLE_OFFSET` — `PER_PIXEL_NOISE` 끔).
- **LUT 표본.** 셰이더는 샘플러 없이 Load 넷(3D는 여덟)으로 bilinear(trilinear) 표본한다(clamp, texel 중심 = (i + 0.5)/크기 — UE 하드웨어 선형 필터와 같은 식). CPU 참조가 같은 식을 써 정확히 대조된다.
- **공용 원문.** `/Engine/Private/Sky/SkyAtmosphereCommon.rsh` — 매질 표본(`SampleAtmosphereMediumRGB`), 구 교차, transmittance·sky view UV 변환(Bruneton 매개화 — UE `getTransmittanceLutUvs`·`SkyViewLutParamsToUv`, `acosFast4`·`atan2Fast` 대신 정확한 acos·atan2), 위상 함수(Rayleigh 3/(16π)(1 + c²), Henyey–Greenstein), `IntegrateSingleScatteredLuminance`(가변 표본 — 제곱 분포, Frostbite 구간 적분, 행성 그림자, 지면 반사), AP 볼륨 조회(`GetAerialPerspectiveLuminanceTransmittance` — 제곱근 깊이 분포, 반 조각 안 가중, 1 cm 근거리 fade)다.
- **하늘 pass.** 두 경로 모두 불투명 조명 뒤, 안개 pass 앞(UE `RenderSkyAtmosphere`는 `RenderFog` 앞)이다. 전체 화면 PS(엔진 타입 `SkyAtmospherePixel`, 원문 `/Engine/Private/Sky/SkyAtmospherePass.rsf`)가 깊이를 Load한다. 깊이 0(하늘)이고 하늘 카메라 높이 < 꼭대기 × 1.00000155763이면 sky view LUT(하늘 휘도 배율 곱) + 태양 원반(행성에 가리지 않고 cos > cos 반각이면 transmittance × 원반 휘도 × saturate(2(cos − cos 반각)/(1 − cos 반각)), 노출 뒤 64000 상한), 꼭대기 밖이면 직접 ray march(UE 일반 경로 — 같은 `IntegrateSingleScatteredLuminance`)다. 불투명 픽셀은 AP 볼륨 조회다. 출력 (L, 회색 transmittance)·블렌드 One·SrcAlpha(dst = L + dst × T — UE `PrepareOutput`·SrcAlpha 블렌드, alpha 전파 끔)이고, 휘도는 10비트 float 최대 × 0.5에서 자른다. `renderInMainPass` 거짓이면 pass가 없다(LUT는 그대로). preExposure는 1이다(RS6 노출 전).
- **투명(RS5d3).** 투명 PS의 안개는 대기가 있으면 UE `GetAerialPerspectiveLuminanceTransmittanceWithFogOver`(안개를 AP 위에: rgb = 안개.rgb + AP.rgb × 안개.a, a = 안개.a × AP.a)다.
- **구현(개정 86, RS5d3).** 투명 PS는 공유 slot `SkyAtmosphere`(투명 draw가 있는 view는 늘 묶는다 — 대기가 없으면 0 상수)와 `MeshPassParameters::aerialPerspectiveVolume`(Texture3D — 투명 pass만 묶는다)을 읽고, 꼭대기 반경이 0보다 크면(대기 있음 — UE `SkyAtmosphereApplyCameraAerialPerspectiveVolume`은 AP 볼륨이 있으면 1) 픽셀 위치(SV_Position → NDC)의 AP 볼륨 조회 위에 안개를 얹는다. 대기가 없는 view는 `AddSkyAtmosphereEmptyVolume`(1×1×1 RGBA16Float, 빈 compute pass로 쓰기 상태 — UE 검은 볼륨 dummy 자리, 셰이더는 읽지 않는다)을 묶는다. 셰이더 원문을 둘로 나눴다: `SkyAtmosphereBase.rsh`(상수·크기·LUT Load 표본·`SkyAtmospherePresent`·`SkyAerialPerspective` — LUT 전역을 요구하지 않아 머티리얼 셰이더가 include한다)와 `SkyAtmosphereCommon.rsh`(적분·transmittance·다중 산란 LUT 조회). 하늘 pass의 불투명 AP도 같은 `SkyAerialPerspective`다. 시험: self-test 장면 E 여덟째 프레임(일곱째 + 안개 — 대기 위 안개 = 같은 CPU 안개 식)과 아홉째 프레임(+ 투명 plane 넷, 새 generation으로 다시 더함 — CPU 블렌드의 안개 = 안개 over AP)이 두 경로·장치 6개에서 맞는다. 월드 장면 대기는 RS5e다.
- **CPU 참조.** `Renderer/SkyAtmosphere.h`: 지면 transmittance, view 상수, `IntegrateSingleScatteredLuminance`(double), LUT 넷 생성(CPU 표), LUT 표본(위 bilinear), 하늘 pass 픽셀 값이다. 단위 시험: 매질 밀도(텐트·지수), transmittance LUT 한 texel 손 계산(수직 광선 — 광학 깊이 해석해와 표본 합의 차), 다중 산란 LUT 단조성·배율 0, sky view 매개화 왕복(UV → 방향 → UV), AP 조회 가중(시작 깊이·반 조각), 지면 transmittance(UE 기본 대기 천정 태양 ≈ 알려진 값), 광원 선택(휘도·번호·동률).
- **구현(개정 84, RS5d1).** desc 변환은 WorldIntegration `RenderLightReader`(안개와 같은 자리 — World는 Renderer를 모른다), 역할 `RenderLightRole::SkyAtmosphere`, `RenderSceneSubsystem`의 dirty·in-flight 두 칸(가장 최근 `order`), `SkyAtmosphereComponent`의 Render 상태(가시성, 위치 바뀌면 값 다시 — 변환 방식 때문), `RenderLightTable::SkyAtmosphere()`(반경 순서·계수 유한·음 아님 검사, 어기면 계약 위반 기록). CPU 참조 `Renderer/SkyAtmosphere.h`: `SelectSkyAtmosphereLights`·`MakeSkyAtmosphereLight`·`ComputeSkyTransmittanceAtGround`·`ResolveSkySampleCounts`·`ComputeSkyAtmosphereViewData`·`SampleSkyAtmosphereMedium`·LUT 넷 생성·`SampleSkyLut2D/3D`·`ComputeSkyViewLutDirection/Uv`·`EvaluateSkyAtmospherePixel`. UE sky view UV 두 변환(`FromSubUvsToUnit`·`FromUnitToSubUvs`)은 서로 역이 아니다 — 그대로 옮긴다. 시험: `SkyAtmosphere_*` 일곱(균일 대기의 손 계산 — 광학 깊이 = σ × 경로), `WorldIntegration_RenderSceneSkyAtmosphere`.
- **시험(RS5d2).** self-test 4부 장면 E 일곱째 프레임에 기본 대기(UE 기본 값)와 대기 광원 0을 더한다: (1) LUT 넷을 읽어 CPU LUT와 대조(채널 상대 2% + 절대 1e-4 — float16 저장), (2) 하늘 픽셀은 CPU sky view LUT 표본 + 원반, 불투명 픽셀은 CPU AP 볼륨 표본 위에 둘째 프레임 색 × T와 두 경로 대조, (3) 지평선 위 하늘 픽셀이 모두 바뀌고 해 쪽이 반대쪽보다 밝음(Mie 앞 산란). 대기 광원 조명 색 변화는 RenderLightTable 시험이 본다.
- **구현(개정 85, RS5d2).** 타입 이름은 compute 접미사를 단다(`SkyTransmittanceLutCompute`·`SkyMultiScatteringLutCompute`·`SkyViewLutCompute`·`SkyAerialPerspectiveVolumeCompute`, PS `SkyAtmospherePixel`), 공용 원문 `SkyAtmosphereCommon.rsh`·LUT `SkyAtmosphereLuts.rsf`·하늘 `SkyAtmospherePass.rsf`. 파라미터 구조체: 공유 상수 `SkyAtmosphereConstants`(slot `SkyAtmosphere`, PerFrame — 모두 float4, 광원 둘의 방향·cos 반각, 조도, 원반 휘도), LUT CS `SkyAtmosphereLutParameters`(읽는 LUT 둘 + 쓰기 대상 `lutTarget` 2D·`volumeTarget` 3D — 파이프라인 binding의 쓰기 텍스처 이름), 하늘 pass `SkyAtmospherePassParameters`(깊이·LUT 넷). 그래프 쪽 `Renderer/SkyAtmosphereGpu.h`(`OpenSkyAtmosphere`·`AddSkyAtmosphereSceneLutPasses`·`AddSkyAtmosphereViewLutPasses`·`AddSkyAtmospherePass`), `RendererGpu`가 머티리얼 pass가 있고 대기가 있는 view마다 불투명 조명 뒤·안개 묶음 앞에 넣는다 — 장면 LUT는 첫 view가 한 번 만들고 장면 view들이 같은 텍스처를 읽는다, `renderInMainPass` 거짓이면 LUT만이다. 시험·진단을 위해 `RendererSceneOutput`이 LUT 넷을 내놓는다. 광원: `RenderLightTable`이 Apply 끝에 대기 광원 둘(`AtmosphereLight`)과 지면 transmittance를 다시 고르고, GPU 광원 데이터(LightGrid directional 묶기)는 `LightingColor`(대기 광원이면 색 × 지면 transmittance)를 쓴다. 하늘 pass 알파는 회색 transmittance 자체다(UE `PrepareOutput` — `bPropagateAlphaNonReflection` 끔, 개정 85에서 1 − T를 고침). `ReleaseScene`이 Fog 상수 블록을 놓지 않던 누락도 고쳤다. FXC는 `inout` 인자가 있는 함수의 이른 return을 미초기화로 본다(X4000) — 대기 꼭대기 이동은 return 하나로 쓴다.
- **sky view 지평선 아래·float 한계(RS5d2).** UE sky view LUT는 지면을 비추지 않는다(`Ground` 끔) — 지평선 아래 하늘 픽셀은 거의 0이다(UE도 같다, 지면은 장면 물체가 그린다). 행성 반경 6360 km에서 float 위치 오차는 약 0.25 m라 지면 바로 위(수 m) 카메라는 AP·sky view 지평선 행이 GPU float과 CPU double에서 갈린다(UE도 같은 float 한계). self-test는 카메라를 지면 위 1 km에 두고(`SceneEAtmosphereAltitudeKm`), 변화 검사는 지평선 위 하늘만 본다. 일곱째 프레임은 투명·굴절 인스턴스와 안개를 빼고 대기 광원은 조명하지 않는 별도 directional(lighting channel 0)이라 장면 색은 둘째 프레임과 같고, AP 시작 깊이 0으로 가까운 물체도 AP 경로를 거친다.

### 28.6 RS5e

두 경로 영상 대조와 월드 장면에 안개·대기를 넣는다(개정 87).

- **렌더 경로 설정.** `render.path`(Boot, 0 Forward+·1 Deferred, 기본 0 — UE `r.ForwardShading` 자리, Rocks는 view마다 경로를 고르고 호스트가 이 값을 view에 준다 — 1절 렌더 경로 결정). Renderer/RendererSettings.h `RenderPathSetting()`. Sandbox ScreenHost의 장면 view가 쓴다. 쿠킹에 그 경로 셰이더가 없으면 렌더러가 이미 거부한다(Log Error).
- **월드 장면.** Sandbox 기본 맵에 `HeightFog`·`SkyAtmosphere` 액터(원점, 컴포넌트 기본 값 = UE 기본)를 더한다. directional은 기본 `atmosphereSunLight`라 대기 해가 된다(UE 기본 레벨과 같은 구성). 기준 영상 `Reference/WorldScene.png`는 D3D12 Forward+ 캡처로 다시 만들고 사람 확인을 받는다(렌더 단계 끝에 한꺼번에).
- **world screen 두 경로.** 엔진 호스트 world screen 시험에 D3D12 Deferred(`--set=render.path=1`) 캡처를 더하고 D3D12 Forward+ 캡처와 같은 허용(채널 ±8, 어긋난 픽셀 2% 이하)으로 대조한다. 기준 영상 대조는 D3D12 Forward+만이다.
- **RS5 완료 조건.** (a) 두 경로 투명: self-test 다섯째·아홉째 프레임이 두 경로 모두 CPU 블렌드와 같다. (b) 정렬 결정성: 투명 묶음 정렬 단위 시험(28.3절 — 거리 내림차순, 같으면 행·section 오름차순). (c) fog·sky 두 경로: self-test 넷째·일곱째·여덟째 프레임이 두 경로 모두 CPU 참조와 같고, world screen의 Deferred가 Forward+와 같다.
- **구현(개정 88).** 늦은 렌더 연결(월드가 연결보다 먼저 생김 — Sandbox 호스트)은 이미 등록된 컴포넌트 가운데 정적 메시·광원만 Render 상태를 다시 만들게 표시해 안개·대기가 장면에 들어가지 않았다 — `RenderSceneSubsystem::AttachConnection`이 모든 컴포넌트를 표시한다(Render 상태가 없으면 무동작, 시험 `WorldIntegration_RenderSceneLateConnectionAddsLights`가 안개·대기도 본다). 안개 기본 색은 UE 5.8과 같이 검정(`FogInscatteringLuminance` — 대기가 있으면 색은 먼 하늘빛 LUT·`skyAtmosphereAmbientContributionColorScale`에서 온다, RS7)이라 지금 월드 장면 안개는 먼 곳·지평선 아래를 어둡게만 한다. D3D12 Forward+·Deferred 월드 화면은 같다.

### 28.7 RS5f 반투명 scene depth·color 공급(개정 224)

머티리얼 세션 요청(MaterialSystem 20장 전시 — `MaterialContextSceneDepthAt`·`SceneColorAt`·`SceneTexture*`가 `MATERIAL_SUPPLY_SCENE`을 정의한 pass에서만 실제 값인데, 그런 pass가 없어 DepthFade·SceneColor·SceneDepth·SceneTexture 노드가 월드에서 0)이다. UE 5.8 근거는 다음이다.

- 색 복사: `TranslucentRendering.cpp:381–459`(`AddCopySceneColorPass` — `:411, 431` MSAA는 resolve 뒤 복사, `:440–451` 계산한 BlendState를 `AddDrawScreenPass`에 넘기지 않아 기본 불투명 쓰기), `:2170–2175`(투명 전 한 번, 부호화), `:1343–1349`(묶기 — 없으면 검정, bilinear clamp), `TranslucentLightingShaders.usf:44–67`(부호화 — a는 입력 장면 색 a), `MaterialTemplate.ush:3486–3502`(해독).
- scene texture: `TranslucentRendering.cpp:1764–1765`(투명은 `ESceneTextureSetupMode::All` − SceneColor), `SceneTextures.cpp:1139, 1358`(custom depth 없으면 `DepthDummy`).
- 굴절 누적: `FDistortionPassUniformParameters`에 SceneTextures가 있고 SceneColorCopy는 없다(SceneColor 노드는 `!defined(SceneColorCopyTexture)` 갈래의 0).
- 함수: `Common.ush:1311–1318`(`CalcScreenUVFromOffsetFraction`)·`:1635–1642`(`ViewportUVToBufferUV`)·`:1674–1677`(`ScreenAlignedPosition`), `MaterialTemplate.ush:1100–1107`(`GetScreenPosition`)·`:1135–1138`(`GetSceneTextureUV`)·`:1210–1230`(`GetSceneTextureViewSize`)·`:1289–1313`(`ViewportUVToSceneTextureUV`)·`:2491, 2530`(`SceneDepthWithoutWater`)·`:3099–3125, 3319`(`SceneTextureLookup`)·`:3511`(DBuffer 조회), `SceneTexturesCommon.ush:22, 58, 65`(`CalcSceneDepth`), `SceneView.cpp:2576–2620`(`ScreenPositionScaleBias`·`BufferBilinearUVMinMax`), HLSLMaterialTranslator `:8114–8119`(SceneColor·SceneDepth ViewportUV 입력 clamp)·`:8317–8322`(forward 플랫폼 GBuffer id 오류).

- **나눔.**
  - **RS5f1:** 색 복사(MSAA 포함), 깊이, 화면 UV 함수, SceneDepth scene texture, SceneDepthWithoutWater, 굴절 누적 pass 공급.
  - **RS5f2:** Deferred view의 GBuffer scene texture(UE `ScreenSpaceData.GBuffer` 갈래 — Rocks GBuffer A–D 해독), DBuffer 조회(`DBufferTextureLookup` — DBuffer가 있는 view), Forward+ view의 GBuffer id 처리(아래). 28.7.1절에서 RS5f2a(GBuffer id·화면 AO)와 RS5f2b(DBuffer 조회)로 나눈다(개정 227).
  - RS5f2 전에는 그 id·조회가 0이다(공급 표에 단계로 적는다 — 조용한 대체가 아니라 미구현 범위).
- **공급 범위.** 문맥 함수 13개(`MaterialPass<이름>`)를 새 `BasePass/MaterialPassSceneSupply.rsh`에 둔다(21.6절 공급 함수와 같은 틀). 다음 두 원문이 `MATERIAL_SUPPLY_SCENE` 1을 정의한다.
  - 투명 pass(`BasePass/TranslucentPass.rsf` — 두 경로, 일반·Modulate·분리 반투명 pass가 같은 원문): 깊이·색 복사 모두 실제 값.
  - 굴절 누적 pass(`DistortionPass.rsf`): 깊이·화면 UV·SceneDepth id는 실제 값(`sceneDepth`는 이미 묶는다), SceneColor는 0이다 — 색 복사 자리에 1×1 검정을 묶는다(UE distortion pass에 SceneColorCopy가 없는 것과 같은 결과).
  - 불투명 pass는 공급하지 않는다. 번역기가 UE처럼 불투명 머티리얼의 scene 읽기를 진단으로 막는다(`LowerScene` `CheckSceneDepth`·SceneColor·`CheckSceneTexture`).
  - deferred decal pass의 SceneDepth·WorldNormal scene texture(UE 허용)는 범위 밖이다(RS-T에 남긴다). 조용히 0이 되지 않게, 렌더러가 Scene 비트가 있는 decal 머티리얼을 처음 그릴 때 Warning 로그 한 번(머티리얼 이름, "scene reads in decals are not supplied yet")을 낸다.
- **장면 색 복사**(UE `AddCopySceneColorPass`).
  - **조건:** view의 투명 묶음 가운데 머티리얼 픽셀 문맥 기능(`MaterialShaderTraits::pixelFeatures`)에 Scene이 있는 것이 하나라도 있다.
    - UE는 머티리얼 `RequiresSceneColorCopy`(SceneColor 노드)로 정한다. Rocks traits에는 Scene 비트 하나뿐이라, SceneDepth만 읽는 머티리얼도 복사를 부른다. 결과는 같고 비용만 다르다(차이로 기록한다).
    - 비트가 필요해지면 머티리얼 세션에 traits 칸을 요청한다.
  - **자리:** 안개·하늘 뒤, 첫 투명 pass 앞에서 한 번이다(31.3절 순서 10과 11 사이). 일반·Modulate·분리 반투명이 같은 복사를 읽는다(UE도 한 번 복사해 모든 투명 pass가 공유한다). 굴절 누적은 복사를 읽지 않는다(위).
  - **형식:** RGBA8Unorm(UE PF_B8G8R8A8 — 채널 순서만 다르다), 장면 extent다. view 사각형에 전체 화면 PS로 쓴다(UE LoadAction NoAction — 사각형 밖은 정의하지 않는다).
  - **값:** 입력 장면 색의 같은 texel(UE point clamp, 픽셀 중심)이다. rgb = pow(rgb × 0.1, 0.25)(UE `EncodeSceneColorForMaterialNode` — [0, 10] 범위, 어두운 쪽 정밀도), a = saturate(입력 장면 색 a)다(UE는 블렌드 상태를 계산만 하고 쓰지 않아 셰이더 출력 a가 그대로 UNORM으로 잘려 저장된다 — 그 동작을 따른다. holdout은 Rocks에 없다).
  - **MSAA view:** 1표본 장면 색은 색 resolve(31.3절 순서 13) 뒤에만 있다. 복사 PS의 MSAA 퍼뮤테이션이 MSAA 장면 색을 표본별로 Load해 색 resolve와 같은 식(`ResolveMsaaColor` — 휘도 가중, alpha 평균, 같은 공유 원문)으로 섞은 뒤 부호화한다(UE는 resolve 뒤 `SceneColor.Resolve`를 복사 — 값이 같다).
  - **읽기:** `SceneColorAt(uv)`는 복사를 bilinear clamp로 표본한다. rgb = enc⁴ × 10 × oneOverPreExposure, a = enc.a다(UE `DecodeSceneColorAndAlpharForMaterialNode`).
  - **복사가 없을 때:** 1×1 검정을 묶는다(UE `SystemTextures.Black`) — 그 view에 scene을 쓰는 투명 머티리얼이 없으니 읽는 셰이더도 없다.
- **장면 깊이.**
  - 메시 pass 파라미터 `sceneDepth`(지금은 굴절 누적만 묶는다)를 투명 pass도 묶는다.
  - 깊이 attachment는 읽기 전용이고 같은 텍스처를 SRV로도 읽는다(decal과 같은 DepthRead|Srv 병합 — 30.5절). MSAA view는 resolve된 깊이를 SRV로 묶는다(decal Emissive와 같다 — 31.9절).
  - `SceneDepthAt(uv)` = `ConvertFromDeviceZ(sceneDepth.SampleLevel(point clamp, uv, 0))`이다(UE `CalcSceneDepth`).
  - **주의 — GLES:** 읽기 전용 깊이 attachment와 같은 텍스처의 표본은 D3D·Vulkan에서 합법이지만 GLES 3.x에서는 쓰기를 꺼도 feedback loop이 정의되지 않는다. decal 선례(`RendererDecals.cpp:360–380`)도 GLES는 머티리얼 장면이 NOT RUN이라 검증된 적이 없다. GLES에서 1표본 view가 깊이 복사본을 SRV로 읽는 방식을 decal과 함께 RS-T 항목으로 둔다(모바일 단계 RS13 전에 정한다).
- **화면 UV**(View 상수 renderSize·invRenderSize·viewRectMin·invBufferSize에서 낸다).
  - ScreenPositionScaleBias = (renderSize.x × invBufferSize.x ÷ 2, −renderSize.y × invBufferSize.y ÷ 2, (renderSize.y ÷ 2 + viewRectMin.y) × invBufferSize.y, (renderSize.x ÷ 2 + viewRectMin.x) × invBufferSize.x)다(UE `GetScreenPositionScaleBias`, GProjectionSignY 1).
  - BufferBilinearUVMinMax = ((viewRectMin + 0.5) × invBufferSize, (viewRectMin + renderSize − 0.5) × invBufferSize)다.
  - `ScreenAlignedUv` = screenPosition.xy ÷ w × scaleBias.xy + scaleBias.wz다(UE `ScreenAlignedPosition`). 픽셀 단계 screenPosition은 문맥 값이고, 정점 단계는 translated world × translatedWorldToClip이다(UE `GetScreenPosition`).
  - `ScreenUvFromOffsetFraction(o)` = clamp(NDC + o × (2, −2), −0.999, 0.999) × scaleBias.xy + scaleBias.wz다.
    - **주의(UE와 같은 한계):** 이 clamp는 NDC ±0.999일 뿐 BufferBilinearUVMinMax가 아니다. view 사각형이 버퍼보다 작으면 bilinear가 사각형 밖 1 texel(정의하지 않은 값)을 섞을 수 있다(UE `@todo soft clamp`). 고치지 않고 주의로 둔다.
  - 공급 안 helper 둘을 둔다: `ViewportUvToBufferUv(uv)` = (uv × renderSize + viewRectMin) × invBufferSize(UE `ViewportUVToBufferUV` — clamp 없음), `ClampToBufferBilinear(uv)` = clamp(uv, BufferBilinearUVMinMax)(UE `ClampSceneTextureUV` 비-PP 갈래).
  - 문맥 함수는 머티리얼 계약(`MaterialContextValueTable`)대로 조합한다. `BufferUvFromViewportUv(uv)` = `ClampToBufferBilinear(ViewportUvToBufferUv(uv))`다(SceneColor·SceneDepth 노드의 ViewportUV 입력 — UE HLSLMaterialTranslator가 두 함수를 이어 부른다).
- **SceneDepthWithoutWater.** Rocks에는 single layer water가 없으므로 UE 비-water 갈래를 따라 fallback 깊이를 낸다.
- **scene texture**(UE `GetDefaultSceneTextureUV`·`ViewportUVToSceneTextureUV`·`ClampSceneTextureUV`·`SceneTextureLookup`·`GetSceneTextureViewSize`의 post process 아닌 갈래).
  - 기본 uv: 픽셀 단계는 svPosition.xy × invBufferSize(UE `SvPositionToBufferUV`), 정점 단계는 `ScreenAlignedUv`(정점 screenPosition)다. 두 식은 수학적으로 같지만 UE와 같은 float 경로를 쓴다.
  - view 크기는 (renderSize, invRenderSize)다.
  - `SceneTextureUvFromViewportUv(uv, id)` = `ClampToBufferBilinear(ViewportUvToBufferUv(uv))`(계약 — UE `ClampSceneTextureUV(ViewportUVToSceneTextureUV(uv, id), id)`, 비-PP 갈래는 id와 무관), `SceneTextureClampUv(uv, id)` = `ClampToBufferBilinear(uv)`다. 세 문맥 함수는 helper를 따로 부르고 서로를 부르지 않는다(UE 함수 경계와 같게 — 갈래가 생기는 PP·모바일 공급에서 나눠 고친다).
  - `DBufferUvFromViewportUv(uv)`는 RS5f2다(DBuffer 조회와 함께).
  - 조회: SceneDepth id는 `SceneDepthAt(uv)`를 네 채널에 복제한다(UE `return CalcSceneDepth(UV)` — float → float4 암묵 변환).
  - CustomDepth id는 먼 깊이 `ConvertFromDeviceZ(0)`을 복제한다(UE custom depth가 없으면 `DepthDummy` = device Z 0). CustomStencil은 0이다(UE `StencilDummy`). custom depth 단계에서 실제 값으로 채운다.
  - GBuffer id는 RS5f2다. PostProcessInput·Velocity·SceneColor id는 번역기가 투명 머티리얼에서 막는다(`CheckSceneTexture`, UE 문구).
  - **Forward+ view의 GBuffer id(RS5f2에서 구현).** UE는 forward 플랫폼에서 GBuffer id를 컴파일 오류로 막는다. Rocks는 view마다 경로가 달라 컴파일 때 막을 수 없다. Forward+ view는 GBuffer 자리에 1×1 검정을 묶어 UE가 GBuffer를 만들지 않았을 때의 값(검정 해독 — 28.7.1절, 개정 228)을 내고, 렌더러가 그런 머티리얼을 Forward+ view에서 처음 그릴 때 Warning 로그 한 번(렌더 머티리얼 id — 개정 229, "GBuffer scene textures are unavailable in Forward+ views")을 낸다.
- **결정**(권장안으로 확정).
  - 복사 조건은 Scene 비트다.
  - 복사 형식은 UE와 같은 부호화 RGBA8이다(RGBA16F 그대로 복사가 정밀도는 낫지만 UE 값과 갈린다 — UE를 따른다).
  - 공급 함수는 투명 pass와 굴절 누적 pass에 둔다(굴절 누적은 SceneColor 0).
  - MSAA 색 복사는 표본별 resolve를 복사 PS 안에서 한다(MSAA view에서 RS5f를 끄지 않는다).
- **시험.**
  - **EngineTests:** CPU 짝 `Renderer/SceneSupply.h`를 손 계산과 맞춘다.
    - 부호화·해독 왕복(0, 1, 10, 범위 밖 clamp 없음 — UE도 clamp 없이 pow), 알파 saturate, preExposure ≠ 1 해독.
    - ScreenPositionScaleBias·BufferBilinearUVMinMax(view 사각형이 원점이 아님·버퍼가 view보다 큼).
    - 화면 UV 넷(offset의 y 성분이 0이 아님 포함), `ViewportUvToBufferUv`는 clamp하지 않고 `ClampToBufferBilinear`가 사각형 안으로 자름, 깊이 변환, SceneDepth·CustomDepth id 복제.
  - **Sandbox self-test**(장면 E 투명 프레임 — 불투명 장면 위 투명 plane):
    - TestContent `M_SceneDepthFade`(opacity = saturate((SceneDepth − PixelDepth) ÷ 거리) — UE DepthFade와 같은 식)와 `M_SceneColorTint`(emissive = SceneColor(ScreenUvFromOffsetFraction(offset — x·y 모두 0이 아님)) × 색)를 더한다.
    - 단계를 떼어 대조한다: 색 복사 readback(rgb·a 모두) = 입력 장면 색의 CPU 부호화(byte ±1), 투명 결과 = 복사·깊이 readback으로 낸 CPU 머티리얼 식(4/255 + 3%, bilinear 경계와 view 가장자리 1 픽셀은 모호로 빼고 수 출력).
    - 프레임 preExposure ≠ 1을 단언한다(해독의 oneOverPreExposure 누락을 드러냄).
    - 원점이 아닌 view 사각형 프레임을 하나 둔다(viewRectMin offset — 백엔드마다 Y 부호·offset 실수를 잡는다).
    - MSAA 실행(31.9절)에도 Scene 머티리얼 plane을 두어 MSAA 복사 퍼뮤테이션(표본 resolve 뒤 부호화)을 같은 방식으로 대조한다.
    - 굴절 누적: Refraction 입력에 SceneDepth를 쓰는 기존 굴절 머티리얼이 없으므로, 공급 경로는 CPU 짝·셰이더 컴파일(두 원문이 `MATERIAL_SUPPLY_SCENE` 정의)로 확인하고 GPU 값 대조는 RS-T 시험 자원으로 둔다.
    - 비공허: DepthFade opacity가 0과 1 사이인 픽셀 ≥ 64, SceneColor 결과가 0이 아니고 offset이 결과를 바꾼 픽셀 ≥ 64. DepthFade plane과 뒤 불투명 면의 깊이 차이 범위(최소·최대 cm)를 출력해 페이드 거리 안에서 겹침을 수치로 보인다.
    - pass 이름: Scene 머티리얼이 있는 view만 복사 pass가 있다.
  - 끝나면 머티리얼 세션에 hash를 알린다(그쪽이 `M_Smoke` DepthFade·SceneColor 전시물을 되돌린다).
- **RS5f1 구현 기록(개정 225).**
  - **셰이더.** `Shared/SceneSupplyLayout.h`(부호화 상수·scene texture id·NDC clamp — C++·HLSL 공용), `Translucency/SceneColorEncoding.rsh`(부호화·해독), `Translucency/SceneColorCopy.rsf`(`SceneColorCopyPixel` — Load 뒤 부호화, `SceneColorCopyMsaaPixel` — `MSAA_SAMPLE_COUNT` 퍼뮤테이션, Forward+ 경로만), `Utility/MsaaResolveColor.rsh`(색 resolve 누적·마침 — `MsaaResolve.rsf`와 복사 PS가 같은 원문을 쓴다), `BasePass/MaterialPassSceneSupply.rsh`(문맥 함수 13개 — `MeshPassCommon.rsh`가 `MATERIAL_SUPPLY_SCENE`일 때 넣는다). 셰이더 표본 함수에 생성 `Texture2DMS<float4>`를 템플릿 인자로 넘기지 않는다(DXC 오버로드 불일치) — 호출자가 Load 고리를 돌고 helper는 값만 받는다. 음수 밑 `pow`는 FXC X3571(-WX 오류)이라 `max(·, 0)`로 감싼다(UE 원문도 음수 장면 색이 없다는 전제).
  - **파라미터·타입.** `MeshPassParameters::sceneColorCopy`(짝 샘플러 `sceneColorCopySampler` — 렌더러가 `SceneColorCopySampler()` bilinear clamp로 덮는다), `SceneColorCopyParameters`·`SceneColorCopyMsaaParameters`, 엔진 타입 `SceneColorCopyPixel`·`SceneColorCopyMsaaPixel`(셰이더 타입 73개).
  - **렌더러.** `SceneColorCopyGpu.h`(`OpenSceneColorCopy`·`AddSceneColorCopyPass` — pass 이름 `Renderer.SceneColorCopy`, DontCare load, view 사각형 viewport·scissor, `CreateSceneColorCopyBlackTexture`). `RendererGpu`는 안개 pass 뒤 view의 투명 batch traits를 훑어 픽셀 Scene이면 복사, 정점 Scene만이면 1×1 검정을 묶고, 투명 pass에 `sceneDepth`(resolve된 1표본 깊이)·복사본 SRV를 선언한다. 굴절 누적 pass는 늘 검정을 묶는다. MSAA 판정의 누락 셰이더 목록에 복사 MSAA 판을 더했다. 시험·진단용 `RendererSceneOutput::sceneColorCopy`(복사 pass가 있는 view만). decal Scene 머티리얼 Warning은 `PrepareMaterial`에서 한 번이다.
  - **CPU 짝.** `Renderer/SceneSupply.h`(부호화·해독·ScreenPositionScaleBias·BufferBilinearUVMinMax·화면 UV 넷·point texel·scene texture 값). EngineTests `SceneSupply` 넷(1280×720 view, 원점 (64, 32), 버퍼 1600×900 — 상수가 float라 허용 1e-6).
  - **Sandbox 장면 S**(`MaterialSceneSupply.h/.cpp`, 실행은 `RunSceneSupplyScene`). 장면 E 불투명 면에 `M_SceneDepthFade`(벽 앞 yaw 35°, 벽과 깊이 차 7.0–57.1 cm)와 `M_SceneColorTint`(cube 앞, offset이 cube 가장자리·벽을 읽음)를 셋째 프레임에 더한다. view는 Forward+ 원점·Deferred·원점 (32, 24) 사각형 Forward+(버퍼 336 × 320)·반대쪽 Forward+ 넷, preExposure 0.5, 표본 수 1·4 두 실행이다. 단언: 판 없는 프레임은 복사본 없음, 판 있는 프레임은 대조 view 셋에 복사본·반대쪽 view에 없음, 복사본 = 판 없는 프레임 장면 색의 CPU 부호화(byte ±1, view 사각형 65536 픽셀 전부), SceneColor plane = 복사본 bilinear의 CPU 해독 × 색 × preExposure, DepthFade plane = 깊이 readback·plane view 깊이로 낸 opacity 섞음(4/255 + 3%), 비공허(offset이 결과를 바꾼 픽셀·부분 페이드 픽셀 각 ≥ 64), MSAA 실행의 Forward+ view 표본 수 = 장치 표본 수. plane 윤곽(8-이웃 표지 다름)·view 가장자리 1 픽셀·bilinear 네 texel 퍼짐 > 0.25·사각형 밖 texel은 모호로 빼고 수를 출력한다.
  - **결과.** 장치 7개(D3D12·D3D11과 각 WARP, OpenGL ES, GL core, Vulkan)에서 표본 수 1·4 모두 어긋남 0이다. view마다 복사 65536 픽셀(0이 아닌 것 20039, MSAA 20125), SceneColor plane 1406 픽셀(offset이 결과를 바꾼 것 1248–1256), DepthFade plane 575 픽셀(모두 부분 페이드, 깊이 차 7.00–57.14 cm), 모호 258 픽셀, MSAA 실행 Forward+ view 4표본·Deferred 1표본.
  - **후속.**
    - **RS-T23**: GLES 1표본 view의 장면 깊이 SRV(읽기 전용 attachment와 같은 텍스처 표본은 GLES 3.x에서 feedback loop가 정의되지 않는다 — 깊이 복사본을 읽는 방식, decal 선례와 함께)와 deferred decal pass의 SceneDepth·WorldNormal scene texture 공급(지금은 Warning 한 번과 0). 모바일 단계(RS13) 전에 정한다.
    - **RS-T24**: 굴절 누적 pass의 scene 공급 GPU 값 대조(Refraction 입력에 SceneDepth를 쓰는 시험 머티리얼과 장면).
- **RS5f1 리뷰 반영(개정 226).**
  - **DepthFade 장면 재배치.** 구현 기록의 장면 S는 DepthFade plane 뒤가 평평한 벽(깊이 500 cm 균일)이라 깊이 조회 UV가 틀려도 결과가 같았다. 장면 E 위에 기운 불투명 면 `M_LitConstant`(scale 3, pitch 60°·yaw 35°, 카메라 기준 (470, 70, 20) — 판 없는 기준 프레임에도 있다)을 두고, `M_SceneDepthFade` plane은 카메라를 보게(scale 1.5, (440, 110, 80)) 그 앞에 둔다. plane 뒤 깊이가 texel마다 약 3 cm 바뀌고 일부는 plane보다 앞이다(가려진 픽셀은 판 없는 색 그대로 — CPU 식도 opacity 0). 페이드 거리는 60 → 20 cm, emissive는 (0.2, 0.6, 0.9) → (1.6, 0.4, 1.2)로 바꿔 1 texel 어긋남이 허용 오차를 넘게 한다(원본을 고쳐 `asset-reimport`).
  - **틀린 조회 비공허.** CPU가 틀린 조회 판으로 낸 결과가 기대와 허용 오차보다 크게 다른 픽셀이 판마다 ≥ 64임을 단언한다(대조 view 합). 판은 다음이다.
    - DepthFade 깊이 texel: ±1 texel(x·y 각각), view 안 y 뒤집기, viewRectMin 누락(원점 아닌 view만).
    - SceneColor offset: (ox, −oy), (−ox, oy).
    - preExposure 누락: 해독의 oneOverPreExposure를 1로(SceneColor), emissive의 preExposure를 1로(DepthFade).
  - **공급 함수 실행 시험.** 리뷰가 지적한 대로 RS5f1 장면은 `SceneTextureDefaultUv`(두 단계)·`SceneTextureLookup` id 갈래·`SceneTextureUvFromViewportUv`·`SceneTextureViewSize`·`BufferUvFromViewportUv`·정점 문맥 Scene·"정점 Scene만이면 검정 복사" 렌더러 갈래를 GPU에서 실행하지 않았다. 시험 머티리얼 둘을 더한다(Unlit Translucent, 깊이 값은 창 (d − 기준) ÷ 폭을 saturate해 float16 출력에서 1 texel 차이가 보이게 한다).
    - `M_SceneSupplyProbe`(픽셀 문맥): R = saturate((SceneTexture(SceneDepth).r × SceneTexture(AmbientOcclusion).r − 400) ÷ 150), G = saturate((SceneDepth(ViewportUV A) + SceneTexture(SceneDepth, ViewportUV B).r − 800) ÷ 300), B = saturate(SceneTexture(CustomDepth).r × 10⁻⁶) × 0.25 + SceneTexture(SceneDepth).Size.x ÷ 1024, opacity = SceneTexture(SeparateTranslucency).r. A = (158.5, 104.5) ÷ 256, B = (181.5, 120.5) ÷ 256이다(texel 가운데 — point 표본 경계 모호 없음, 둘 다 기운 면 위). plane은 카메라를 보고(scale 1, (360, 50, −55)) 기운 면·cube 앞에 있다. CPU 기대는 깊이 readback에서 같은 식이고 허용 오차는 0.003 + 0.5%다(Unlit·opacity 1이라 블렌드가 정확하다). 틀린 조회 판: R은 ±1 texel·y 뒤집기, G는 y 뒤집기·viewRectMin 누락이다.
    - `M_SceneSupplyVertexProbe`(정점 문맥): emissive = `VertexInterpolator`(saturate((SceneTexture(SceneDepth).r − 300) ÷ 200)). 반대쪽 view 앞 400 cm에 그 view를 보는 벽(`M_LitConstant`, scale 5)을 두고, plane(scale 1)을 300 cm에 둔다. 네 정점이 모두 벽(깊이 400 cm)을 읽으므로 기대는 0.5 × preExposure다. 그 view는 정점 Scene만 있어 색 복사 pass가 없고 1×1 검정 복사를 묶는 갈래를 지난다(복사 없음 단언은 그대로).
    - `SceneTextureClampUv`는 `UserSceneTexture`(post process 전용)만 부르고 `SceneDepthWithoutWaterAt`은 번역기가 single layer water·post process 밖에서 막으므로 투명 머티리얼로 실행할 수 없다. 두 함수는 CPU 짝 시험과 셰이더 컴파일로만 확인한다(post process·water 단계에서 GPU 대조).
  - **AmbientOcclusion id = 1.** UE `SceneTextureLookup`의 AmbientOcclusion은 화면 AO 텍스처이고 AO가 없으면 흰 텍스처라 1이다. RS5f1은 0을 냈다. RS5f2(실제 AO) 전까지 1을 낸다(`SceneTextureIdAmbientOcclusion` 24 — 셰이더·CPU 짝 같이).
  - **GLES 깊이 feedback Warning.** RS-T23이 정해지기 전에는 GLES 1표본 view가 읽기 전용 깊이 attachment와 같은 텍스처를 표본한다(정의되지 않은 동작). 렌더러가 OpenGL backend에서 그런 투명 pass를 처음 만들 때 Warning 로그 한 번("translucent scene depth reads sample the bound depth attachment; undefined on GLES 3.x until RS-T23")을 낸다.
  - **검정 복사 공유.** 1×1 검정 복사본을 view·pass마다 만들지 않고 프레임 그래프에 한 번 만들어(처음 쓰는 view — `aoWhite`와 같은 틀) 투명 pass(정점 Scene만)와 굴절 누적 pass가 같이 쓴다.
  - **원점 아닌 Deferred view.** 장면 S view를 다섯으로 늘린다: Forward+ 원점, Deferred 원점, Forward+ (32, 24) 사각형, Deferred (32, 24) 사각형, 반대쪽 Forward+. 다섯 모두 readback·대조한다(반대쪽은 정점 probe만).
  - **view마다 복사 하나**는 UE와 같다(UE도 view마다 `AddCopySceneColorPass`). 메모리만 늘고 결과는 같으므로 그대로 둔다.
  - **`render.translucency.standard_separated` 기본 1 → 0**(28.4.1절 — UE 기본, 머티리얼 세션 요청·사용자 승인). self-test 장면 E 굴절 프레임은 view에 분리 켬을 명시하고 둘째 판이 끔이다(대조 내용은 그대로).
  - **`M_Translucent` opacity 0.5 → 0.35**(28.3절 — RS5c2 확인 중 찾은 틈). 장면 E 투명·분리 반투명 대조의 기대값은 `TranslucentOpacity` 표를 따라 바뀐다.
  - **결과(개정 226).** 장치 7개(D3D12·D3D11과 각 WARP, OpenGL ES, GL core, Vulkan)에서 표본 수 1·4 모두 어긋남 0이다(self-test 전체 PASS).
    - 대조 view 넷마다 복사 65536 픽셀(0이 아닌 것 20113, MSAA Forward+ 20215), SceneColor plane 1406 픽셀, DepthFade plane 1740 픽셀(MSAA Forward+ 1764, 깊이 차 2.08–60.00 cm), probe 1122 픽셀, 가려짐 276 픽셀, 모호 488 픽셀이다.
    - 합계: DepthFade 부분 페이드 912 픽셀(MSAA 978), offset이 결과를 바꾼 SceneColor 픽셀 5126–5144, probe 4488, 정점 probe 1600(반대쪽 view, 네 정점 깊이 400.000 cm, 기대 0.25 = 0.5 × preExposure 0.5).
    - 틀린 조회 판이 바꾼 픽셀(1표본 D3D12): DepthFade ±1 texel 912–1044, y 뒤집기 4940, viewRectMin 누락 456, preExposure 누락 5856; SceneColor offset 부호 4832·5210, preExposure 누락 5624; probe R ±1 texel 3312–3440, y 뒤집기 4396; probe G y 뒤집기 4488, viewRectMin 누락 2244. 모두 기준 64를 넘는다.
    - MSAA 실행은 장치 4표본, Forward+ view 셋 4표본, Deferred view 둘 1표본이다.
    - EngineTests `SceneSupply`·`RenderLightTable`·`RendererSettings`·`WorldIntegration_RenderSceneHeightFog` 통과.

### 28.7.1 RS5f2 상세(개정 227)

UE 5.8 근거는 다음이다.

- GBuffer id: `MaterialTemplate.ush:3391–3418`(비-Substrate 갈래 — `GetScreenSpaceData(UV, false)`, 법선을 정규화하지 않는다), `DeferredShadingCommon.ush:1076–1180`(`DecodeGBufferData`), `:1305–1341`(`GetGBufferData` — GBuffer 넷을 표본), `:1350–1358`(`GetScreenSpaceData`), `:1057–1071`(투명 pass는 SubsurfaceProfile 색 조정을 하지 않는다), `SceneTexturesCommon.ush:25–32`(GBuffer·AO 샘플러는 point clamp), `ShadingCommon.ush:56–93`(`GetShadingModelColor`), `:320–333`(`IsSubsurfaceModel`).
- 화면 AO: `MaterialTemplate.ush:3327`(`CalcSceneAO`), `SceneTexturesCommon.ush:148–155`(`.r`), `SceneTextures.cpp:1138, 1195–1198`(AO가 없으면 `GetScreenSpaceAOFallback` 흰 텍스처, 없는 GBuffer는 `Black`).
- forward 경로의 GBuffer id: HLSLMaterialTranslator `:8316–8324`(`NeedsGBuffer` = `UsedSceneTextures & GetGBufferMask()`, forward면 컴파일 오류).
- DBuffer 조회: `MaterialTemplate.ush:3511–3537`(수신 프리미티브 ∧ decal 표시일 때만 DBuffer, 아니면 (0, 0, 0, 1)), `DBufferDecalShared.ush:53–71`(DBuffer가 없는 pass는 mask 0), `:428`(법선 해독), `:441–505`(mask가 0이면 clear 기본값), `DBufferTextures.cpp:124`(point clamp), HLSLMaterialTranslator `:8388–8412`(불투명·마스크 surface만).

- **나눔.**
  - **RS5f2a:** 투명·굴절 누적 pass의 GBuffer id(Deferred view)와 AmbientOcclusion id(두 경로의 실제 화면 AO), Forward+ view의 GBuffer id Warning, RS5f1 리뷰의 사소 셋.
  - **RS5f2b:** 불투명·마스크 base pass(Forward+ `ForwardOpaquePass`·Deferred `GBufferPass`)의 DBuffer 조회. 상세는 RS5f2b를 시작할 때 이 절에 더한다. 큰 틀은 아래와 같다.
    - Forward+ view는 DBuffer(decal이 없으면 clear 값 1×1)를 point로 읽는다.
    - Deferred view는 DBuffer가 없다(Deferred decal은 GBuffer에 쓴다 — 30.5절). 조회는 (0, 0, 0, 1)이다(UE r.DBuffer 0과 같다). 렌더러가 그런 머티리얼을 Deferred view에서 처음 그릴 때 Warning 로그를 한 번 낸다.
    - DBuffer를 묶지 않는 pass(깊이·velocity·그림자)도 UE처럼 (0, 0, 0, 1)이다.
    - **UE 조건 둘(개정 228):** DBuffer를 읽는 것은 수신 프리미티브(`MeshDraw.drawFlags` `MESH_DRAW_FLAG_RECEIVES_DECALS` — 이미 base pass에 있다) ∧ decal 표시 view(UE `View.ShowDecalsMask` — `MaterialTemplate.ush:3513`)일 때만이다. 아니면 Forward+에서도 (0, 0, 0, 1)이다. decal 표시를 끈 view는 DBuffer 기본 셋(clear 값)을 묶으므로 해독이 같은 값이 된다.
    - **좌표:** Forward+ DBuffer는 장면 깊이와 같은 버퍼 크기다(`RendererGpu.cpp` DBuffer desc = depth desc 크기). 그래서 bufferUv × 텍스처 크기 point 식이 원점 아닌 view에서도 맞다. 시험에 원점 아닌 view를 넣는다.
    - **주의(UE와의 차이):** UE의 mask 0 기본값 `DBufferB = (128/255, 128/255.5, 128/255.5, 1)`(`DBufferDecalShared.ush:432` — 분모 오타)은 해독이 (0, −0.00196, −0.00196, 1)이다. Rocks는 clear 값 128/255를 그대로 써 (0, 0, 0, 1)을 낸다. 차이는 8 bit 반 단계보다 작다. UE 오타를 따라가지 않는다.
- **머티리얼 세션 요청**(RS5f2a·RS5f2b가 기다린다).
  - (가) traits `usedSceneTextures`: SceneTextureId 32 bit mask다(UE `UsedSceneTextures` — `SetIsSceneTextureUsed`). 렌더러가 GBuffer mask(아래 id 집합)로 Forward+ Warning을 판정한다.
  - (나) traits `usesDBufferLookup`(UE `bUsesDBufferTextureLookup`)다.
  - (다) 생성 표 `DBufferTextureLookup`의 공급 없는 기본값을 float4(0, 0, 0, 1)로 바꾼다(UE: DBuffer가 없는 pass도 clear 기본값을 해독한 (0, 0, 0, 1)이다).
  - 요청이 들어오기 전에는 RS5f2a의 나머지를 먼저 넣는다. Warning만 그 hash 뒤에 붙인다.
- **GBuffer id 해독**(투명·굴절 누적 pass 공용 `MaterialPassSceneGBufferLookup`, C++ 짝 `SceneSupply.h` `SceneGBufferLookup`).
  - **표본:** GBuffer A–D를 point clamp로 읽는다(UE `PointClampSampler`). texel은 clamp(floor(bufferUv × 텍스처 크기), 0, 크기 − 1)이고 정수 Load다(깊이와 같은 식). GBuffer C는 sRGB 형식이라 Load가 선형 값을 낸다(UE C도 sRGB다).
  - **해독**(UE `DecodeGBufferData`, 정규화 없음 — Rocks `DecodeGBuffer`는 정규화하므로 쓰지 않는다). GBuffer가 없는 자리(Forward+ view의 1×1 검정, Deferred 배경 픽셀의 clear 값 0)도 같은 식으로 해독한다(UE `SystemTextures.Black` 대체와 같다): WorldNormal (−1, −1, −1, 0), ShadingModelColor (0.1, 0.1, 0.2, 1)(Unlit), 나머지 0이다(개정 228).
    - 법선 n = A.rgb × 2 − 1(정규화하지 않는다).
    - metallic = B.r, specular = B.g, roughness = B.b, shading model = `DecodeGBufferShadingModel(B.a)`.
    - baseColor = C.rgb, GBufferAO = C.a(UE `ALLOW_STATIC_LIGHTING`이 아닌 갈래 — Rocks C.a는 머티리얼 AO다, 7.1절). **UE 기본 설정과 다름:** UE 기본 프로젝트는 static lighting을 허용해 MaterialAO가 1이다(C.a가 간접 조도). Rocks GBuffer 배치(C.a = 머티리얼 AO)에서 나온 결정이다.
    - customData = `ShadingModelUsesCustomData(모델)` ? D : 0. D가 없는 프레임은 1×1 검정을 묶는다(UE `Black`).
    - Stored 값은 조정 전 값이다(storedBaseColor = baseColor, storedSpecular = specular).
    - Eye 모델이면 metallic = 0이다(UE `IsEyeModel` — Rocks Eye는 RS9b이므로 그때 갈래가 실제로 쓰인다. 식은 지금 넣는다).
    - specularColor = lerp(0.08 × specular, baseColor, metallic)(UE `ComputeF0`), diffuseColor = baseColor − baseColor × metallic다. 투명 pass라 SubsurfaceProfile 조정은 없다.
  - **id별 값**(UE 순서와 같다).
    - DiffuseColor (diffuseColor, 0), SpecularColor (specularColor, 0), BaseColor (baseColor, 0).
    - SubsurfaceColor: `IsSubsurfaceModel`이면 (customData.rgb², customData.a), 아니면 customData. `IsSubsurfaceModel`은 Subsurface 2·PreintegratedSkin 3·SubsurfaceProfile 5·TwoSidedFoliage 6·Hair 7·Eye 9·SubstrateToon 13이다(UE 번호 그대로 — Rocks에 아직 없는 모델도 표에 둔다).
    - customData는 Rocks `SHADINGMODEL_CUSTOM_DATA_MASK` 모델만 읽는다. 이 mask는 UE `HasCustomGBufferData`보다 좁다(Hair·Eye는 RS9b·RS9c에서 더한다). GBuffer PS가 같은 mask로 쓰므로 값은 UE와 같다.
    - Specular·Metallic·Roughness·MaterialAO(GBufferAO)·Opacity(customData.a)는 스칼라를 네 채널에 복제한다(UE float → float4).
    - WorldNormal (n, 0), ShadingModelColor (`GetShadingModelColor`, 1), ShadingModelID (id, 0, 0, 0), StoredBaseColor (storedBaseColor, 0), StoredSpecular (storedSpecular 세 채널, 0)이다.
    - WorldTangent·Anisotropy는 0이다(UE는 GBuffer F의 anisotropy bit가 없으면 0 — Rocks 기본 profile에는 F가 없다). IsFirstPerson은 0이다(Rocks GBuffer에 선택 출력 mask가 없다 — UE first person bit가 없는 픽셀과 같다).
    - `GetShadingModelColor` 표: Unlit (0.1, 0.1, 0.2), DefaultLit (0.1, 1, 0.1), Subsurface (1, 0.1, 0.1), PreintegratedSkin (0.6, 0.4, 0.1), ClearCoat (0.1, 0.4, 0.4), SubsurfaceProfile (0.2, 0.6, 0.5), TwoSidedFoliage (0.2, 0.2, 0.8), Hair (0.6, 0.1, 0.5), Cloth (0.7, 1, 1), Eye (0.3, 1, 1), SingleLayerWater (0.5, 0.5, 1), ThinTranslucent (1, 0.8, 0.3), 나머지는 흰색이다.
  - **GBuffer id 집합**(UE `MaterialShared.h:962–984` `GetGBufferMask` 그대로): 2–8, 10–12, 21–23, 26–31. DecalMask 21·Velocity 28은 번역기가 투명에서 막지만 mask는 UE와 같게 둔다.
- **AmbientOcclusion id.**
  - 화면 AO 텍스처의 `.r`을 point clamp로 읽어 네 채널에 복제한다(UE `CalcSceneAO`).
  - 텍스처는 Forward+ view의 `forwardIndirectOcclusion`, Deferred view의 `screenAo`(AO decal을 곱한 최종 값 — 30.5절 RS7d4)다. AO가 꺼졌거나 그리지 못한 view는 흰 1×1(`aoWhite`)이다.
  - 투명 조명의 `forwardLight.indirectOcclusion`(흰 자리 — 30.4절 RS7c2)과는 다른 자원이다: 메시 pass 파라미터 `sceneAmbientOcclusion`을 새로 둔다.
- **자원**(메시 pass 파라미터에 더한다 — scene을 읽는 투명 pass와 굴절 누적 pass가 묶는다).
  - `sceneGBufferA`–`D`: Deferred view는 그 view의 GBuffer(1표본 — Deferred view는 MSAA가 아니다, 31.9절)다. Forward+ view와 D가 없는 프레임은 1×1 검정이다(공유 — 검정 복사와 같은 틀). 모두 정수 Load라 샘플러 slot은 늘지 않는다.
  - `sceneAmbientOcclusion`: 위 AO다.
  - **경로 판정 상수는 두지 않는다(개정 228).** Forward+ view는 검정을 묶고 셰이더는 늘 해독한다. "GBuffer 없음"의 정의가 UE 대체 텍스처 하나뿐이다.
  - **SRV 예산(7.4절):** scene을 읽는 투명 pass는 최대 7장(깊이·색 복사 2 + GBuffer 4 + AO 1)을 더 묶는다. 경로가 실행 중에 갈리므로 GBuffer id를 쓰는 머티리얼은 Forward+만 쓰는 형식에서도 넷을 지우지 못한다(UE는 forward에서 컴파일 오류). 컴파일러는 읽지 않는 자원만 지운다. 16장 형식에서 넘으면 7.4절 제약대로 그 형식 쿠킹 오류다.
- **Forward+ view의 GBuffer id.** 값은 검정 해독이다(위 — 개정 228). 렌더러가 `usedSceneTextures` ∩ GBuffer 집합이 빈 집합이 아닌 투명 머티리얼을 Forward+ view에서 처음 그릴 때 Warning 로그를 한 번 낸다("GBuffer scene textures are unavailable in Forward+ views; render material {Index}:{Generation} reads the black GBuffer fallback (reported once)" — 개정 229·230).
- **RS5f1 리뷰 사소 셋.**
  - **정점 probe 경사.** 반대쪽 view의 벽을 기울여(yaw 30°) 네 정점이 서로 다른 깊이를 읽게 한다. 정점 단계 `ScreenAlignedUv`의 y 뒤집기 판이 ≥ 64 픽셀을 바꾸는지 단언한다.
  - **ViewportUV clamp 실행.** `M_SceneSupplyProbe` G에 셋째 점 C = (−0.25, 1.25)의 `SceneDepth(ViewportUV C)`를 더한다(창의 기준·폭을 함께 바꾼다). C는 `BufferBilinearUVMinMax`로 잘려 사각형 모서리 texel 가운데를 읽는다. "clamp 없음" 판(원점 아닌 view에서 사각형 밖 texel)이 ≥ 64 픽셀을 바꾸는지 단언한다.
  - **Warning 문구.** GLES depth feedback Warning을 다른 렌더러 로그처럼 대문자 문장으로 쓰고, backend 범위를 바로잡는다: "Translucent scene depth reads sample the bound depth attachment, which is undefined on OpenGL and OpenGL ES until RS-T23 (reported once)". desktop GL core도 texture barrier 없이는 같다.
- **시험.**
  - **EngineTests(CPU 짝):** 손으로 만든 GBuffer 네 값(DefaultLit·Subsurface·ClearCoat·SubsurfaceProfile·Unlit·Eye, metallic 0과 1 사이)으로 id마다 값을 맞춘다. 법선은 정규화하지 않는 것(길이 ≠ 1인 입력), customData 규칙, ShadingModelColor 표, GBuffer 집합 mask, 검정 해독(WorldNormal (−1, −1, −1, 0)·ShadingModelColor Unlit)을 본다.
  - **Sandbox 장면 S:**
    - 투명 Unlit probe 머티리얼 여섯을 더한다(opacity 1, 출력 [0, 1]).
      - `M_SceneSupplyGBufferNormal`: WorldNormal × 0.5 + 0.5.
      - `M_SceneSupplyGBufferSurface`: (Roughness, Metallic, Specular).
      - `M_SceneSupplyGBufferColor`: BaseColor.
      - `M_SceneSupplyGBufferMisc`: (ShadingModelID ÷ 16, MaterialAO, AmbientOcclusion).
      - `M_SceneSupplyGBufferDerived`: (DiffuseColor.g, SpecularColor.g, ShadingModelColor.g).
      - `M_SceneSupplyGBufferCustom`: (SubsurfaceColor.g, SubsurfaceColor.a, Opacity)(개정 228 — customData 규칙 실행).
    - plane은 기운 면·cube·벽 앞에 두어 법선·모델이 여러 가지가 되게 한다. 배치는 시뮬레이션으로 정한다.
    - **probe 아래 조건(개정 228 — 각 ≥ 64 픽셀, 단언):** Normal 아래 Unlit 불투명 픽셀(A = 0이라 길이 √3 — 정규화 판이 보인다), Derived 아래 metallic 0.1–0.9 픽셀, Custom 아래 Subsurface 또는 TwoSidedFoliage 픽셀과 ClearCoat 픽셀(customData 그대로), Misc 아래 AO < 0.99 픽셀.
    - **AO:** 장면 S의 Forward+ 원점 view와 Deferred 원점 view는 화면 AO를 켠다(나머지 view는 끔 — 흰 대체 갈래). Deferred AO decal 뒤 값을 고르는 것은 CPU 시험과 RS7d4 장면으로 두고 여기서는 보지 않는다.
    - Deferred view 둘은 GBuffer readback(A–D)과 AO readback으로 낸 CPU 값과 맞춘다(허용 0.003 + 0.5%, 픽셀 윤곽·view 가장자리는 모호). 배경 픽셀(GBuffer clear 0)은 검정 해독으로 그대로 대조한다.
    - Forward+ view 셋은 GBuffer 값이 검정 해독(AO 채널은 그 view의 AO)이고, Warning이 한 번이다(self-test 로그 수를 센다 — 머티리얼 traits가 들어온 뒤).
    - 틀린 판(≥ 64 픽셀): 법선 정규화, diffuse가 metallic 무시, F0의 0.08 누락, subsurface 제곱 누락, A·B 채널 순서, y 뒤집기, ShadingModelID 배율, AO를 흰색으로.
  - 끝나면 머티리얼 세션에 hash를 알린다.
- **RS5f2a 구현 기록(개정 229).**
  - **렌더러.** `SceneSupply.h`에 `SceneGBufferSample`·`SceneGBufferSampleOf`·`SceneGBufferLookupValue`·`SceneShadingModelColor`·`SceneTextureIdReadsGBuffer`·`SceneTexturesReadGBuffer`(traits mask ∩ GBuffer 집합)와 id 하나로 값을 내는 `SceneTextureLookupValue(id, inputs)`를 둔다. 셰이더 짝은 `MaterialPassSceneSupply.rsh` `MaterialPassSceneGBufferLookup`이다. 메시 pass 파라미터 `sceneGBufferA`–`D`·`sceneAmbientOcclusion`을 투명 pass와 굴절 누적 pass가 같은 함수로 묶는다.
  - **Forward+ Warning(스펙과 다름).** 렌더 머티리얼 표에는 이름이 없어 Warning은 렌더 머티리얼 id를 쓴다: "GBuffer scene textures are unavailable in Forward+ views; render material {Index}:{Generation} reads the black GBuffer fallback (reported once)"(개정 230 — "reads 0"은 검정 해독 값과 달라 바꿈). 렌더러를 열 때마다 한 번이다(다른 "reported once" 로그와 같다).
  - **시험 배치(스펙과 다름).** GBuffer probe 여섯은 원점 view 묶음과 따로 +Y(yaw 90°)를 보는 옆 view 셋에 둔다. 원점 view의 판·정점 probe 배치를 건드리지 않기 위해서다.
    - 옆 Forward+ 원점(AO 켬), 옆 Deferred 원점(AO 켬), 옆 Deferred 원점 아닌 view(AO 끔 — 흰 대체)다. AO는 원점 view가 아니라 이 옆 view 둘에서 켠다.
    - 장면 S 불투명에 옆 벽, Unlit(0.7), Cloth, TwoSidedFoliage, 가려진 LitOccluded cube(material AO), Subsurface, ClearCoat 판을 더한다. probe는 (±60, 250, {115, 0, −115})에 카메라를 보게 둔다. 배치는 시뮬레이션(`rs5f2a_geom.py`)으로 정했다.
    - 옆 view마다 GBuffer A–D·화면 AO를 readback한다. 기대값은 readback 값을 `SceneGBufferSampleOf`로 해독한 CPU 값이다. 배경 픽셀(깊이 ≥ 1e5)도 대조한다.
  - **정점 probe 경사(스펙과 다름).** 반대쪽 벽을 yaw 30°만 돌리면 y 뒤집기가 같은 깊이 쌍을 바꾸기만 해 판이 보이지 않는다. 두 축으로 기울인다(Rotator(−75, 15, 0)). 네 모서리 깊이가 366–440 cm로 모두 다르다. 기대값은 정점 무게 중심 가중(`IntersectMesh` 무게 출력) × 모서리 값이다.
  - **ViewportUV clamp.** C 아래 사각형 모서리 texel을 덮도록 모서리 판(0.5, (90, 0, 0), (200, −190, −190))을 더한다. 창은 기준 1000·폭 300이다. "clamp 없음" 판은 원점 아닌 view에서만 갈린다.
  - **GBuffer D 없는 형식(GLES — 결정 RN4).** Deferred view는 D 모델 패치(Subsurface·TwoSidedFoliage·ClearCoat·Cloth)를 그리지 않는다. 그 형식에서는 probe 아래 D 모델 픽셀이 0인지 단언하고, Subsurface·ClearCoat 덮음과 "subsurface 제곱 누락" 판은 D가 있는 형식에서만 단언한다. 두 Deferred view의 D 유무가 같은지도 단언한다(형식 성질).
  - **리뷰 반영(개정 230).**
    - **D 기대는 형식 성질.** 장면 S는 Deferred view의 GBuffer D 유무를 readback이 아니라 형식 성질(project 셰이더 라이브러리 `limits.renderTargets` ≥ 5 — 장면 G·H와 같다)로 기대하고, 관측이 같은지 단언한다. D 회귀가 Subsurface·ClearCoat 덮음과 제곱 판을 조용히 끄지 못한다.
    - **Deferred만 그리는 프레임.** 판을 처음 더하는 프레임에서 옆 Forward+ view를 반대쪽(yaw 270°)으로 돌려 Deferred view만 GBuffer probe를 그린다. 그 프레임 뒤 `LogSystem::Flush`(결정적 gate)로 Warning 0을 단언하고, 다음 프레임(Forward+가 probe를 봄)에서 한 번을 단언한다.
    - **자원 거름.** 투명·굴절 누적 pass는 그 pass의 어떤 머티리얼도 GBuffer id를 읽지 않으면 GBuffer 자리에 1×1 검정을, AO id(24)를 읽지 않으면 흰 1×1을 묶는다(traits `usedSceneTextures` — `SceneTexturesReadAmbientOcclusion`). GBuffer·화면 AO 수명을 불필요하게 늘리지 않는다(UE는 GBuffer를 어차피 살려 두므로 결과는 같다).
    - **문구.** Warning "reads the black GBuffer fallback", `SceneSupplyLayout.h` 주석을 검정 해독으로 고침.
    - **남김(리뷰 사소):** AO decal 뒤 값 선택·굴절 누적 pass의 GBuffer·AO 묶기 GPU 대조는 RS-T24, Eye metallic 0은 RS9b에서 GPU로 본다.
  - **결과:** 장치 7개(D3D12·WARP, D3D11·WARP, GLES, GLES on GL core, Vulkan) 1·4표본에서 probe 어긋남 0. D3D12 1표본: 옆 view 판마다 2401–2450 픽셀, 배경 588, AO가 어둡게 한 misc 1508(Forward+)·2057(Deferred), Unlit 1404·부분 metallic 4508·Subsurface 684·ClearCoat 684·material AO 1136. 틀린 판 여덟은 684–18388 픽셀을 바꾼다. Forward+ Warning은 한 번이다. 정점 probe는 1600 픽셀이고 y 뒤집기 판이 1522를 바꾼다. "clamp 없음" 판은 2244를 바꾼다.

### 28.8 RS5g 안개의 대기 기여(개정 237)

**문제.** 월드 장면에서 지평선 바로 위에 검은 띠가 보인다. 안개 기본 색은 UE 5.8과 같이 검정이다(`FogInscatteringLuminance`, 28.6절 개정 88). UE는 대기가 있으면 먼 하늘빛 LUT와 대기 광원이 안개에 빛을 더한다. Rocks는 이 기여를 RS7로 미뤘으나 넣지 않았다. 그래서 안개가 짙어지는 지평선 근처의 하늘·먼 물체가 검은 안개로 덮인다.

**UE 5.8 방식.**
- **켬 조건.** 프로젝트 설정 `r.SupportSkyAtmosphereAffectsHeightFog`(기본 1 — `SkyAtmosphereRendering.cpp:98`)이 셰이더 define `PROJECT_SUPPORT_SKY_ATMOSPHERE_AFFECTS_HEIGHFOG`가 된다(`ShaderCompiler.cpp:4199`).
- **하늘 ambient.** `GetInscatteringColor`(`HeightFogCommon.ush:189–195`)에서 안개 색 += `SkyAtmosphereAmbientContributionColorScale` × `View.SkyAtmosphereHeightFogContribution` × `GetViewDistanceSkyLightColor()`다. 마지막 값은 `DistantSkyLightLutBufferSRV[0].rgb`다(`SkyAtmosphereCommon.ush:356`).
- **방향성.** `HeightFogCommon.ush:320–350`의 방향성 색 = 안개 방향성 색 + `SkyAtmosphereHeightFogContribution` × `AtmosphereLightIlluminanceOnGroundPostTransmittance[i]`이다(광원 0, 그리고 [1].a > 0이면 광원 1). lobe는 `pow(saturate(dot(dir, AtmosphereLightDirection[i])), exponent) × 1/(4π)`다. 1/(4π)는 대기가 없어도 이 define이면 늘 곱한다.
- **먼 하늘빛 LUT.** `RenderDistantSkyLightLutCS`(`SkyAtmosphere.usf:1410–1520`)는 장면마다 한 번 돈다.
  - group 8×8 = 64 thread가 표본 방향 64개로 `IntegrateSingleScatteredLuminance`를 부른다. 위치는 (0, 0, 바닥 + 6 km)이다(`r.SkyAtmosphere.DistantSkyLightLUT.Altitude`). 표본 10 고정, 지면 끔, `MieRayPhase` 거짓(균일 위상), 광원 조도 = 우주 조도 × `SkyAndAerialPerspectiveLuminanceFactor`, AP 거리 배율 1이다.
  - 결과 × `SkyLuminanceFactor`를 groupshared 반씩 더하기(32·16·8·4·2·1)로 합한다. 합 × 4π/64 × 1/(4π)(곧 평균)를 float4 buffer 한 칸에 쓴다. pre-exposure는 없다.
  - 표본 방향은 `FUniformSphereSamplesBuffer`(`SkyAtmosphereRendering.cpp:1218–1258`)다. `FRandomStream(0xDE4DC0DE)`로 i(바깥)·j(안) 차례마다 u0 = (i + frac)/8, u1 = (j + frac)/8을 뽑는다. 방향은 a = 1 − 2u0, b = √(1 − a²), φ = 2πu1, (b cos φ, b sin φ, a)이고 칸은 j·8 + i다.
- **view 값.** `SkyAtmosphereHeightFogContribution` = 대기 `HeightFogContribution`(기본 1), 대기가 없으면 0이다(`SceneRendering.cpp:1622`). `AtmosphereLightIlluminanceOnGroundPostTransmittance[i]` = 대기 광원의 지면 transmittance 뒤 조도, a = 1이다(`:1633`).

**Rocks 결정.**
- **늘 켠다.** UE 기본(프로젝트 설정 1)과 같다. 끄는 설정은 두지 않는다(UE에서도 재시작이 필요한 프로젝트 설정이다). `PROJECT_EXPFOG_MATCHES_VFOG`(UE 기본 0)는 끈 채로 둔다.
- **데이터.** `RenderHeightFogDesc::skyAtmosphereAmbientContributionColorScale`(Vec3d, 기본 흰색)과 `RenderSkyAtmosphereDesc::heightFogContribution`(float ≥ 0, 기본 1)을 더한다. World 값(`HeightFogSettings`·`SkyAtmosphereSettings`)은 이미 있으므로 `RenderLightReader`가 옮긴다.
- **먼 하늘빛 LUT.**
  - compute 타입 `SkyDistantLightLutCompute`(`SkyAtmosphereLuts.rsf`, group 8×8)를 둔다. 장면 LUT 둘(transmittance·다중 산란) 바로 뒤, 대기가 있는 프레임마다 한 번 돈다.
  - 대상은 1×1 `RGBA16Float` 텍스처 `SkyDistantLightLut`다. UE는 float4 structured buffer(32 bit)다. Rocks는 다른 LUT와 같은 형식·쓰기 대상(`lutTarget`)으로 두어 셰이더가 Load 하나로 읽는다. 값 범위는 sky view LUT(같은 RGBA16Float)와 같은 크기라 새 한계가 아니다.
  - 표본 방향 64개는 셰이더가 UE 수열을 그대로 만든다. thread 번호 L(= y·8 + x)의 표본은 UE 칸 L = j·8 + i이고, UE 차례 n = i·8 + j의 분수 둘(2n, 2n + 1번째)을 쓴다. LCG(상태 × 196314165 + 907633515, 분수 = (상태 >> 9) × 2^-23)를 seed 0xDE4DC0DE에서 2n + 2번 돌린다(최대 128번 — 프레임에 한 번인 64 thread라 비용이 작다).
  - CPU 참조는 같은 LCG를 공용 헤더 RenderBase `LcgFractionStream.h`로 쓴다. 지금 `NoiseTextures.cpp` 안의 private `UeOrderStream`을 이 헤더로 옮겨 두 곳이 같이 쓴다(Core `RandomStream`은 PCG라 UE 수열이 아니다).
  - 높이 6 km는 이름 있는 상수 `SkyDistantLightSampleAltitudeKm`이다(UE CVar 기본값 — 바꾸는 설정은 두지 않는다).
  - LUT 적분은 대기 광원 0만 산란한다. **UE와 다름:** UE는 대기 광원 1이 있으면 LUT 셰이더(sky view·aerial perspective·먼 하늘빛)의 `SECOND_ATMOSPHERE_LIGHT_ENABLED` 퍼뮤테이션을 켜 광원 1 산란을 더한다. Rocks LUT는 28.5절부터 광원 0만 적분한다. 광원 1 산란은 후속 RS5g2가 맞춘다(안개 방향성 lobe는 이 단계에서 광원 1까지 UE와 같다).
  - GPU 합은 UE와 같은 반씩 더하기 순서다. CPU 참조는 double로 차례대로 더한다(순서 차이는 대조 허용치보다 훨씬 작다).
- **안개 상수(`HeightFogConstants`).** 칸 둘을 더한다.
  - `skyAtmosphereAmbient`: rgb = 색 배율 × 대기 `heightFogContribution`, 대기가 없으면 0.
  - `atmosphereLightInscattering[2]`: rgb = 대기 `heightFogContribution` × 대기 광원 i의 조명 색(색 × 지면 transmittance — 28.5절 `LightingColor`), a = 광원이 있으면 1. 방향은 기존 `inscatteringLightDirection`(광원 0)과 새 칸 `atmosphereLightDirection1`(광원 1)이다.
  - 대기가 없으면 이 칸들의 rgb·a는 0이다. 그러면 대기 몫은 0이고 1/(4π)만 남는다(UE와 같다).
- **셰이더(`HeightFog.rsh`).**
  - `EvaluateHeightFog`가 `SkyDistantLightLut`를 Load해 안개 색에 `skyAtmosphereAmbient.rgb × LUT.rgb`를 더한다.
  - 방향성은 UE 식이다. 광원 0은 (안개 방향성 색 + 칸 0 rgb)·pow(·)·1/(4π)이다. 칸 1 a > 0이면 광원 1의 (안개 방향성 색 + 칸 1 rgb)·pow(·)·1/(4π)를 더한다. 기존 식에서 빠졌던 1/(4π)도 이것으로 맞춘다(지금 Rocks 방향성 안개는 UE의 4π배다).
  - LUT는 안개 pass(`HeightFogPassParameters`)와 투명 머티리얼 pass(`MeshPassParameters::skyDistantLight` — 투명 pass만 묶는다, `aerialPerspectiveVolume`과 같은 규칙)가 묶는다. 대기가 없는 view는 1×1 검정(기존 빈 볼륨과 같은 방식의 `SkyDistantLightEmpty`)을 묶는다. 머티리얼 pass 파라미터가 바뀌므로 엔진·TestContent를 다시 쿠킹하고 머티리얼 세션에 알린다.
- **CPU 참조.**
  - `Renderer/SkyAtmosphere.h` `BuildSkyDistantLightSamples`(64 방향)와 `ComputeSkyDistantLight`(CPU LUT 표본·같은 합 순서)를 둔다.
  - `Renderer/HeightFog.h` `ComputeHeightFogConstants`는 대기 값(기여·광원 둘)을 받고, `EvaluateHeightFog`는 먼 하늘빛 rgb를 받는다.
- **시험.**
  - 단위: `LcgFractionStream`(UE 식 손 계산 첫 값들), 표본 방향(단위 길이, 64개 평균이 0 가까이), `ComputeSkyDistantLight`(균일 대기에서 대칭, 대기 없음 0), 안개 식(하늘 ambient 덧셈, 방향성 1/(4π), 광원 1 a = 0이면 빠짐).
  - self-test 장면 E: 대기 프레임(일곱째·여덟째·아홉째)에서 LUT 1×1을 읽어 CPU 값과 대조한다(상대 1% + 절대 1e-4). 안개·투명 대조가 이 값을 쓴다. 비공허로 하늘 ambient 몫이 대조 허용치를 넘어야 한다(sky light 시험 (d) — 28.8.1절).
  - 월드 화면: Sandbox 쇼케이스 스냅샷을 직접 보고 지평선 띠가 없는지 확인한다. 기준 영상 `Reference/WorldScene.png`는 다시 만들고 사람 확인은 마지막에 한꺼번에 받는다.
- **후속.** inscattering cubemap(`FogInscatteringColorCubemap`)·볼륨 안개(A25)는 그대로 후속이다. 먼 하늘빛 LUT는 sky light 실시간 capture·구름이 생기면 그쪽에서도 쓴다.
  - RS5g2: LUT의 대기 광원 1 산란(위 'UE와 다름').
  - 머티리얼 식 `SkyAtmosphereDistantLightScatteredLuminance`(`MaterialContext.rsh`의 `MaterialContextSkyAtmosphereDistantLightScatteredLuminance`)는 지금 0이다. 이 LUT를 읽게 바꾸는 일은 머티리얼 쪽 후속이다(UE는 같은 버퍼를 읽는다).

#### 28.8.1 RS5g 구현(개정 238)

- **LUT.**
  - `SkyDistantLightLutCompute`는 다섯째 sky LUT(`SkyAtmosphereLutIndex::DistantSkyLight`)다. 다중 산란 LUT를 함께 읽는다(UE `MULTISCATTERING_APPROX_SAMPLING_ENABLED` 1과 같다 — 지면을 꺼도 다중 산란 몫이 들어간다).
  - 장면 LUT pass(`AddSkyAtmosphereSceneLutPasses`)가 transmittance·다중 산란 바로 뒤에 group 하나로 돈다. sky light capture도 이 LUT를 받아 capture 안개에 하늘 ambient가 들어간다(UE와 같다). `Renderer.cpp`의 두 capture 호출 모두 넘긴다.
  - **수명.** LUT는 graph 텍스처다. 읽는 pass(안개·투명·capture)는 모두 LUT pass 뒤에 기록된다. UE는 pooled buffer라 프레임을 넘어 살지만, Rocks는 프레임마다 다시 만들어 읽는 pass가 앞에 올 일이 없다.
  - **검정 대체.** 대기가 없는 view에 안개나 투명 그리기가 있으면 `CreateSkyAtmosphereBlackLut`(1×1 RGBA16Float 0)를 묶는다. sky light capture의 검정 텍스처도 이 함수로 합쳤다. 스펙의 `SkyDistantLightEmpty`라는 이름 대신 이 함수를 쓴다. 안개 입력 `distantSkyLightLut`가 비면 Error 로그와 `InvalidArgument`다(조용한 대체 없음).
- **안개 태양.** view 안개의 태양은 `AtmosphereLight(0)`이고, 없으면 첫 directional이다(UE `AtmosphereLights[0]`, 없으면 `SimpleDirectionalLight`). UE 방향성 lobe는 `AtmosphereLightDirection[0]`을 쓴다. Rocks에는 대기 광원 방향 override가 없어 이 값은 `inscatteringLightDirection`과 같다.
- **CPU 참조.** `ComputeSkyDistantLightDirection(index)`(범위 밖은 +Z)와 `ComputeSkyDistantLight`다. 스펙의 `BuildSkyDistantLightSamples` 대신 방향 하나씩 만든다. 대기 광원 조도는 `RenderLightTable::AtmosphereLightIlluminanceOnGround`가 주고, `Renderer.cpp`의 `HeightFogAtmosphereOf`가 `HeightFogAtmosphereInputs`를 채운다.
- **1/(4π)와 기준 영상.** 방향성 안개는 대기가 없어도 1/(4π)를 곱한다(UE와 같다). 그래서 방향성 안개가 있는 기준 영상은 다시 만든다. 월드 화면 `Reference/WorldScene.png`를 다시 만들었다. 지평선 아래 검은 띠 자리에 하늘빛 안개가 든다(스냅샷 직접 확인, 사람 확인은 마지막에 한꺼번에).
- **GLES 텍스처 유닛 target(장치 수정).** RS5g 투명 pass에서 OpenGL ES(NVIDIA)만 Modulate 그리기가 버려졌다. 원인은 같은 유닛에 target이 다른 텍스처 둘이 남은 상태다. 유닛 0에 AP 볼륨(3D)을 묶을 때 앞선 깊이 readback의 2D 텍스처가 `GL_TEXTURE_2D`에 남아 있었다. NVIDIA ES profile은 이 유닛을 읽는 그리기를 `GL_INVALID_OPERATION`("program texture usage")으로 버린다. `GlesDevice::BindUnitTexture`가 유닛마다 마지막 target을 기억해 다른 target을 먼저 푼다. 텍스처를 묶는 곳은 모두 이 함수를 쓴다(OpenGLESGraphics 5.5절).
- **시험.**
  - 단위: `RenderBase_LcgFractionStreamMatchesUe`는 seed 0xDE4DC0DE 첫 분수 0.7221493721008301·0.3354811668395996과 seed 0 상태를 고정한다. `SkyAtmosphere_DistantLightDirections`는 방향 0·1을 고정한다. `SkyAtmosphere_DistantSkyLight`, `HeightFog_SkyAtmosphereAmbient`, `HeightFog_AtmosphereLights`를 더했다. 렌더러 셰이더 타입은 74개다.
  - self-test: sky light capture와 장면 E가 GPU LUT를 readback해 CPU와 대조한다. 허용치는 상대 2% + 절대 1e-4다(RGBA16Float 저장과 적분 순서 차이를 덮는다). 결과(2026-12-12)는 모든 장치에서 GPU (0.071472, 0.12427, 0.21399), CPU (0.07153, 0.12438, 0.2142)다(차이 0.15% 이하).
  - 결과(2026-12-12): renderer self-test PASS(lavapipe 포함 8장치), `--self-test` PASS(새 기준 영상).
- **리뷰 반영(개정 239).**
  - **capture 안개 태양.** view 안개와 sky light capture 안개가 같은 광원을 쓴다(`HeightFogSunOf`): 대기 광원 0, 없으면 장면 대표 directional `RenderLightTable::FirstDirectionalLight()`(UE `SimpleDirectionalLight` — 장면 단위)다. 처음 구현은 capture가 대기 광원 0만 넘겨, 대기 태양이 아닌 directional만 있는 장면에서 capture 안개의 방향성이 빠졌다. 대표 directional은 view directional 목록의 첫 광원과 같은 순서(우선순위 높은 순, 같으면 행 순)다. **UE와 다름:** UE는 먼저 추가된 광원이다. Rocks는 행을 다시 써서 추가 순서가 없다.
  - **허용치.** 먼 하늘빛 GPU·CPU 대조를 스펙대로 상대 1%로 좁혔다(측정 차 0.15% 이하).
  - **하늘 ambient 비공허.** sky light 시험 (d)가 하늘 ambient 몫(배율 × 기여 × 먼 하늘빛 × (1 − a))이 대조 허용치를 넘는 texel 수를 세어 0보다 커야 한다고 단언한다.
  - **GLES.** 192번 이상 유닛 갈래는 지금 쓰이지 않는다(유닛 0–32). typed buffer view 위치는 범위 검사가 없어 남기고, 목록이 ES 3.2 core target 전부라고 주석에 적었다.
  - **주의(UE와 같음).** 대기 광원 0이 없고 대표 directional이 대기 광원 1 자신이면, 안개 방향성 색(광원 0 lobe)과 광원 1 lobe가 같은 방향에 둘 다 붙는다. UE도 `SimpleDirectionalLight`가 광원 1이면 같다. 고치지 않는다.

### 28.9 RS5g2 대기 광원 1 산란(개정 240)

**문제.** Rocks 대기 LUT·ray march는 대기 광원 0만 적분한다(28.8절 "UE와 다름"). 대기 광원 1(달, 두 번째 해)을 두면 원반·안개 방향성·표면 조명은 들어가지만 하늘·aerial perspective·먼 하늘빛에는 산란이 없다.

**UE 5.8 방식.**
- `FScene::IsSecondAtmosphereLightEnabled()`는 `AtmosphereLights[1] != nullptr`다(`ScenePrivate.h:2335`). 광원 0이 없어도 광원 1을 0으로 옮기지 않는다.
- 이 값이 `FSecondAtmosphereLight` 퍼뮤테이션(`SECOND_ATMOSPHERE_LIGHT_ENABLED`)을 정한다. 대상은 sky view LUT·카메라 AP 볼륨·먼 하늘빛 LUT·하늘 ray march pass·실시간 sky capture다(`SkyAtmosphereRendering.cpp:1572·1673·1723·1804·1850·2003`, `ReflectionEnvironmentRealTimeCapture.cpp:473`). transmittance·다중 산란 LUT는 광원과 무관하다.
- `IntegrateSingleScatteredLuminance`(`SkyAtmosphere.usf:448–849`)는 광원 1에 광원 0과 같은 항을 더한다.
  - 위상: `MieRayPhase`면 광원 1 방향의 HG·Rayleigh, 아니면 균일 위상.
  - 표본마다 광원 1의 transmittance LUT(`Light1ZenithCosAngle`)·다중 산란 LUT·행성 그림자(`RaySphereIntersectNearest`)를 구한다.
  - source: `S += Light1Illuminance × (PlanetShadow1 × TransmittanceToLight1 × PhaseTimesScattering1 + MultiScatteredLuminance1 × Scattering)`(`:776`).
  - 지면: `L += Light1Illuminance × TransmittanceToLight1 × Throughput × NdotL1 × GroundAlbedo / π`(`:829–832`).
- 광원 1 조도는 광원 0과 같이 우주 조도 × `SkyAndAerialPerspectiveLuminanceFactor`이고, sky view LUT는 두 방향을 같은 기준 축으로 돌린다(`:1371–1375`).

**Rocks 결정.**
- **켬 조건은 UE와 같다.** 대기 광원 1이 있으면 켠다. 광원 0이 없으면 광원 0 몫은 0이다(옮기지 않음).
- **광원 0 항은 늘 계산한다.** 광원 0이 없으면 조도 0·방향 +Z라 몫이 0이다(UE `ClearAtmosphereLightData`, `SceneRendering.cpp:1501–1512`와 같은 값 — NaN 없음). w로 거르는 것은 광원 1뿐이다.
- **퍼뮤테이션 대신 상수 갈래(UE와 다름 — 결과는 같다).** `SkyAtmosphereConstants::atmosphereLight{0,1}Illuminance.w`를 "광원 있음"(1·0)으로 쓴다(RS5g2 전에는 늘 0이고 셰이더가 읽지 않았다). 셰이더는 `atmosphereLight1Illuminance.w > 0`일 때만 광원 1 항을 더한다. view 상수라 갈래가 균일하다. 셰이더 타입 수·쿠킹 조합이 늘지 않는다. 꺼진 view의 비용은 표본마다 균일 갈래 하나다.
- **셰이더(`SkyAtmosphereCommon.rsh`).**
  - `SkyIntegration`에 `light1Direction`·`light1Illuminance`·`useLight1`을 더한다. `SkyLightIntegration(light0Direction, light1Direction)`이 두 방향을 받고 조도·켬을 상수에서 채운다. sky view LUT는 두 방향 모두 `SkyToReferential`로 돌린다.
  - `SkyIntegrate` 표본 갈래와 지면 항에 광원 1 몫을 UE 식대로 더한다. `multiScatteringAsOne`(다중 산란 LUT 계산)은 광원과 무관하므로 그대로다.
  - 부르는 곳 다섯(sky view·AP·먼 하늘빛 LUT, 하늘 pass ray march, sky light capture)이 모두 이 함수를 쓰므로 함께 바뀐다.
- **CPU 참조(`SkyAtmosphere.h`).**
  - 내부 `SkyIntegration`이 광원 둘(방향·조도·있음)을 받는다. `Integrate`는 광원마다 위 항을 더한다.
  - `BuildSkyViewLut`·`BuildSkyAerialPerspectiveVolume`·`ComputeSkyDistantLight`는 광원 하나 대신 `const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount]`를 받는다(하위호환 없이 바꾼다). `EvaluateSkyAtmospherePixel`의 대기 밖 ray march도 두 광원이다.
  - `ComputeSkyAtmosphereConstants`가 w를 채운다.
- **렌더러.** `SkyAtmosphereGpu`는 이미 view 상수로 두 광원을 넘긴다. 바꿀 것이 없다(상수 w만 달라진다).

**시험.**
- **단위(`SkyAtmosphereTests`).**
  - 대칭: 광원 {없음, L}의 sky view LUT·AP 볼륨·먼 하늘빛이 {L, 없음}과 같다.
  - 선형: {L0, L1}의 sky view LUT·AP 볼륨 휘도와 먼 하늘빛이 {L0, 없음} + {없음, L1}과 같다. transmittance(a)는 광원과 무관해 같다. GPU AP 볼륨은 self-test가 CPU 대조로 덮는다.
  - 꺼짐: {L0, 없음}은 지금 값과 같다(광원 1 없는 기존 시험이 그대로 통과).
  - 상수: w가 있음 1·없음 0이다.
- **self-test 장면 E 대기 프레임(리뷰 반영).** 대기 광원 1(index 1)을 하나 더한다(MSAA 장면의 대기 프레임도 같다).
  - 아무것도 비추지 않는 directional이다: lighting channel 0, `castShadows` 거짓, 우선순위 −2(광원 0 −1보다 낮다 — 안개 대체·CSM 광원이 바뀌지 않는다). directional 수는 상한(넷) 안이다. 광원 0과 다른 쪽 높은 하늘에 있고 조도는 광원 0의 절반이다. 원반은 0이다(원반은 28.5절이 이미 시험한다 — UE도 광원 1 원반은 퍼뮤테이션 아래).
  - 기존 대조(GPU LUT 다섯 = CPU, 두 경로 하늘·AP 픽셀 = CPU, 안개·투명 = CPU)는 두 광원 CPU 참조로 그대로 통과해야 한다. 안개 프레임은 광원 1의 안개 방향성 lobe와 먼 하늘빛 ambient가 함께 바뀌고, 기대값은 렌더러가 만든 두 광원 안개 상수와 GPU LUT로 다시 계산된다.
  - 비공허: 광원 1을 뺀 CPU sky view LUT·AP 볼륨·먼 하늘빛과 GPU LUT가 허용치보다 다른 채널이 LUT마다 있어야 한다.
- **sky light 시험 (i)(리뷰 반영).** capture는 하늘 ray march(`SkyLightCapture.rsf`)를 GPU에서 돌리는 곳이다.
  - 달(광원 1만)의 capture는 같은 달을 광원 0에 둔 capture와 같다(셰이더 광원 1 갈래 = 광원 0 갈래).
  - 태양 + 달은 태양 + 달(광원 1만)의 합이다(상대 4e-3 — fp16 cube 둘의 합).
  - 비공허: 태양 + 달이 태양만과 다른 texel이 있다. 먼 하늘빛 LUT는 두 광원 CPU와 같고 태양만 CPU와 다르다.
- **남는 빈칸(후속 RS-T25).** 하늘 pass의 대기 밖 ray march 갈래(`SkyAtmospherePass.rsf`, 카메라가 대기 꼭대기 근처 위)는 광원 수와 무관하게 GPU 시험이 없다. 장면 E 카메라는 대기 안이라 LUT 갈래를 탄다. 같은 `SkyIntegrate`를 capture 시험이 GPU에서 덮는다. CPU 참조 `EvaluateSkyAtmospherePixel`의 대기 밖 갈래는 단위 시험 `SkyAtmosphere_SecondLight`가 대칭·선형으로 덮는다(리뷰 반영). GPU 대기 밖 view 대조는 RS-T25로 둔다.
- **영향.** 장면 E 다른 프레임과 월드 화면은 대기 광원 1이 없어 바뀌지 않는다. 엔진 셰이더만 바뀌므로 엔진 쿠킹을 다시 한다(머티리얼 pass 파라미터는 그대로).

#### 28.9.1 RS5g2 구현(개정 241)

- **셰이더.** `SkyAtmosphereCommon.rsh`에 광원 하나의 표본 source(`SkyLightSampleSource`)와 지면 반사(`SkyLightGroundLuminance`)를 함수로 뺐다. `SkyIntegrate`는 광원 0을 늘, 광원 1을 `useLight1`일 때 더한다. `SkyLightIntegration(light0Direction, light1Direction)`을 부르는 곳 다섯이 모두 두 방향을 넘긴다(sky view LUT는 둘 다 기준 축으로 돌린다).
- **CPU.** `SkyAtmosphere.cpp`도 같은 함수 둘과 `SetSkyIntegrationLights`(조도 = 우주 조도 × skyAndAerialPerspectiveLuminanceFactor, 광원 1은 있을 때만)를 둔다. `BuildSkyViewLut`·`BuildSkyAerialPerspectiveVolume`·`ComputeSkyDistantLight`는 광원 둘 배열을 받는다. 상수 w 값은 `SkyAtmosphereLightPresent`(1)다.
- **렌더러.** 상수 w 말고 바뀐 것이 없다. sky light capture도 같은 view 상수를 쓴다.
- **시험.**
  - 단위 `SkyAtmosphere_SecondLight`: 먼 하늘빛·sky view LUT·AP 볼륨(위로 향한 원뿔 행렬)·대기 밖 카메라(지면 + 100 km, 윗면을 스치는 시선 셋과 바로 아래) 하늘 픽셀 ray march의 대칭과 선형, a·transmittance가 같음, 상수 w.
  - 장면 E·MSAA 장면 대기 프레임에 대기 광원 1을 더했다. 기존 대조는 모두 두 광원 CPU 참조로 통과한다. 광원 1을 뺀 CPU와 다른 채널 수는 sky view 59904, AP 49152, 먼 하늘빛 3이다(장치 8개 모두).
  - sky light (i): 대칭·선형 어긋남 0, 달이 바꾼 texel 18432. 먼 하늘빛은 GPU (0.11169, 0.20081, 0.35718), CPU (0.11177, 0.20104, 0.35764)다.
  - 결과(2026-12-12): renderer self-test PASS(lavapipe 포함 8장치). 엔진·TestContent를 다시 쿠킹했다(엔진 셰이더만 바뀜).
- **구현 리뷰(개정 242).** 중요 없음. 사소 넷을 반영했다: 대기 밖 Evaluate·AP 볼륨 대칭·선형 단위 시험, 28.9절 w 문장의 시점, 헤더 사용 예의 광원 배열. 사소 다섯째(`SkyIntegrate`가 광원 1 위상을 `useLight1`과 상관없이 ray마다 한 번 계산)는 비용이 ray당 상수 몇 개라 그대로 둔다.
