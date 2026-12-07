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
| RS5d | sky atmosphere: UE LUT(transmittance·다중 산란·sky view·aerial perspective 볼륨 — 먼 하늘빛 LUT는 sky light와 함께 RS7), 하늘 pass(깊이 0 픽셀), aerial perspective(안개 pass·투명) | LUT 값 CPU 참조(적분 식), 두 경로 같은 영상 |
| RS5e | 두 경로 투명·안개·하늘 영상 대조, 월드 장면에 안개·대기 | 17절 RS5 (a)–(c) |

### 28.2 RS5a height fog

- **데이터 경로.** `HeightFogComponent`가 Render 상태를 만들면 `RenderSceneSubsystem`이 장면 안개 하나(UE도 장면에서 첫 안개만 쓴다 — `Scene->ExponentialFogs[0]`)를 `SceneChangeList::fog`(바뀐 프레임만, `fogRemoved`)로 보낸다. 값은 UE `FExponentialHeightFogSceneInfo` 변환 그대로다(`SceneCore.cpp:399–407`): 밀도·falloff ÷ 1000, 두 번째 층 높이 = 높이 + offset, 안개 색 = inscattering 휘도, 방향성 색 = 방향성 휘도.
- **view 상수(UE `InitFogConstants` — `FogRendering.cpp:371–445`).** 관측 높이 상한 = min(층 높이 + 65536)(밀도 있는 층만), 원점 접기 = 밀도 × 2^clamp(−falloff × (관측 높이 − 층 높이), −125, 126), `ExponentialFogParameters` (접기₀, falloff₀, 관측 높이 상한, 시작 거리), `…2` (접기₁, falloff₁, 밀도₁, 높이₁), `…3` (밀도₀, 높이₀, 0, cutoff 거리), 색 (rgb, 1 − 최대 불투명도), 방향성 (광원 방향 −dir, 시작 거리 또는 −1), 방향성 색 (색 × 광원 휘도, exponent clamp [1e-6, 1000]). 방향성 광원은 장면 첫 directional(그림자 directional 선택과 같은 규칙)이다. 직교 높이 보정(`r.OrthoFogHeightAdjustment`)과 inscattering cubemap·sky light 영향·볼륨 안개는 후속이다.
- **셰이더 `Fog/HeightFog.rsh`.** UE `GetExponentialHeightFog`(`HeightFogCommon.ush:228–420`)를 옮긴다: 끝 거리(XY 평면), 관측 높이 보정, 시작 거리 교차, 두 층 line integral(`CalculateLineIntegralShared` — Taylor 분기), 방향성 inscattering(`pow(saturate(dot), exponent)` — `PROJECT_EXPFOG_MATCHES_VFOG` 끔·sky atmosphere 영향 없음), cutoff, 최대 불투명도. 결과 (fog 색, 투과율)이다.
- **pass.** 두 경로 모두 불투명 조명 뒤(Deferred는 조명 pass 뒤, Forward+는 base pass 뒤) 전체 화면 PS가 깊이를 읽어 translated 위치를 복원하고 SceneColor에 `dst = fog.rgb + dst × fog.a`로 섞는다(UE 블렌드 `One, SrcAlpha`). 하늘 픽셀(깊이 0)도 안개를 받는다(UE `bFogOnlyOnRenderedOpaque` 기본 거짓) — 거리는 `HeightFogSkyDistance`(UE `UE_OLD_WORLD_MAX` 2,097,152 cm)다. 장면에 안개가 없으면 pass가 없다.
- **CPU 참조.** `Renderer/HeightFog.h`가 view 상수 계산(`ComputeHeightFogConstants`)과 같은 식의 CPU 평가(`EvaluateHeightFog`)를 갖는다. 단위 시험: 손 계산 값(한 층·두 층·시작 거리·끝 거리·cutoff·최대 불투명도·방향성), self-test: 안개 pass 결과 = CPU 참조(채널 2/255 + 2%).

- **구현(개정 78).** 데이터: `RenderHeightFogDesc`(RenderData)·`SceneChangeList::fogChanged`/`fog`(present 거짓이면 없앰), `RenderLightTable::HeightFog()`, `HeightFogComponent`는 광원과 같은 `RenderLightScene` 항목(역할 `Fog` — 광원 목록에 안 들어감, 위치 바뀜은 값 다시 보내기, 설정 바뀜은 Render 상태 다시 만들기)이고 `RenderSceneSubsystem`은 sky와 같은 dirty·in-flight 규칙으로 첫(가장 먼저 추가된) 안개를 보낸다. 상수: 공유 slot `Fog`(`HeightFogConstants` — UE 칸 여섯 + `fogDistances`(끝 거리, 하늘 거리, 카메라 world Z)), `RenderViewResult::fog`·`fogConstants`(방향성 광원 = view 첫 directional). 셰이더: `Fog/HeightFog.rsh`(평가)·`Fog/HeightFogPass.rsf`(엔진 타입 `HeightFogPixel`, 파라미터 View·Fog·`HeightFog`), pass는 `HeightFogGpu`(블렌드 One·SrcAlpha, RGB만). 시험: `HeightFogTests`(수평 광선 투과율은 UE line integral의 f → 0 극한 ln2라 2^(−밀도·ln2·L)), `WorldIntegration_RenderSceneHeightFog`, self-test 4부 장면 E 넷째 프레임(안개 추가 — 둘째 프레임 색을 안개 전 색으로 두 경로 픽셀 모두 대조, 절반 이상 바뀜).

### 28.3 RS5b 투명

- **지원 범위.** 블렌드 Translucent·Additive·Modulate·AlphaComposite(AlphaHoldout·TranslucentColoredTransmittance는 기존 TODO 그대로 — 머티리얼 진단), shading model Unlit·DefaultLit, Surface 도메인. 조명은 UE `TLM_SurfaceForwardShading`과 같은 Forward+ 직접광(두 경로 모두 — 투명은 늘 forward)이다. UE 기본 `TLM_VolumetricNonDirectional`(조명 볼륨)은 후속(RS7 GI와 함께)이다.
- **셰이더 타입.** 머티리얼 pass 타입 `TranslucentVertex`·`TranslucentPixel`(원문 `BasePass/TranslucentPass.rsf`, 렌더 경로 조건 없음, 파라미터 메시 pass 넷 + `Fog`)은 투명 블렌드 머티리얼만 컴파일한다. 불투명 pass 타입(ForwardOpaque·GBuffer·DepthPass·ShadowDepth 머티리얼 타입)은 불투명·마스크만 컴파일한다(엔진 기본 머티리얼은 불투명이라 그대로).
- **그리기 항목.** 투명 section은 `MeshPass::Translucent` 항목 하나다(depth·velocity·base·그림자 없음 — UE 기본: 투명은 prepass·velocity·그림자 caster가 아니다, `bCastDynamicShadowAsMasked`·`OutputTranslucentVelocity`는 후속). occlusion 간추리기를 받지 않는다(CPU 가시 행 — 후보 그룹 0, 직접 draw).
- **정렬.** view마다 (행, section)마다 묶음 하나(인스턴스 1)를 만들고 카메라 → world bounds 중심 거리 내림차순(UE `SortByDistance` 기본), 같으면 행·section 오름차순이다(결정적).
- **pass.** 안개 pass 뒤 두 경로 모두 SceneColor(Load)에 그린다. 깊이는 읽기 전용 GreaterEqual(UE 투명 깊이 시험), 블렌드는 UE `GetTranslucentBlendState`(`TranslucentRendering.cpp:2433–2470`): Translucent (SrcAlpha, InvSrcAlpha | 0, InvSrcAlpha), Additive (One, One | 0, InvSrcAlpha), Modulate (DestColor, 0, RGB만), AlphaComposite (One, InvSrcAlpha | 0, InvSrcAlpha). PS 출력은 UE `BasePassPixelShader.usf:2319–2331`: 색 C = (emissive + 직접광) × preExposure, 안개 F = `EvaluateHeightFog`(픽셀 translated 위치)에 대해 Translucent (C·F.a + F.rgb, opacity), Additive (C·F.a·opacity, 0), Modulate (lerp(1, C, F.a²), opacity), AlphaComposite (C·F.a + F.rgb·opacity, opacity). 안개 없는 view는 0 상수(투과율 1, 색 0)를 묶는다.
- **pass 셋.** UE Standard·AfterDOF·AfterMotionBlur 셋은 DOF·motion blur(RS6)가 있어야 갈린다 — RS5b는 Standard 하나만 두고 머티리얼 속성 `translucencyPass`는 RS6에서 읽는다.
- **시험.** TestContent `M_Translucent`(emissive (0.9, 0.2, 0.1), opacity 0.5)·`M_Additive`((0.1, 0.3, 0.6), opacity 0.75)·`M_Modulate`((0.5, 0.8, 0.3))·`M_AlphaComposite`((0.2, 0.4, 0.6), opacity 0.6) — 모두 Unlit 상수. self-test 4부 장면 E 다섯째 프레임에 겹치는 투명 plane 넷을 더해 CPU 참조(넷째 프레임 색 위에 뒤 → 앞으로 위 식 — plane 교차는 ray, plane 경계 1 픽셀은 제외)와 두 경로 대조, 정렬 단위 시험(거리·동률 순).

- **구현(개정 80).** 타입: `TranslucentPassNeeded`(블렌드 넷)인 머티리얼은 `TranslucentVertex`·`TranslucentPixel`만 갖고(파라미터 메시 pass 넷 + Fog) depth·base·그림자 타입은 없다(엔진 기본 머티리얼은 쿠킹 완전성 검사 때문에 모두 컴파일). 그리기 항목: `RebuildDrawItems`가 투명 section을 `MeshPass::Translucent` 하나로만 넣고, `AppendTranslucentBatches`가 view 가시 행에서 item마다 batch 하나(인스턴스 1)를 bounds 중심 거리² 내림차순(동률은 행·item 순)으로 만든다(`RenderViewResult::translucentBatches`). GPU: 안개 pass 뒤 투명 pass(색 대상 1, 깊이 읽기 전용 Load), Fog 묶음은 안개 pass와 함께 쓴다. AlphaComposite의 opacity는 Output 노드 `Opacity` 핀이다(UE Substrate `SUBSTRATE_USE_PREMULTALPHA_OVERRIDE` — 표면 opacity는 1), 나머지 셋은 표면 opacity다. Vulkan: 깊이·스텐실 이미지의 SRV 읽기 layout은 `DEPTH_STENCIL_READ_ONLY_OPTIMAL`(descriptor도 같음 — UE와 같이 DepthRead와 합친 읽기 구간이 layout 하나, 투명 pass의 깊이 읽기와 HZB SRV 읽기가 한 구간이 되며 드러남).

### 28.4 RS5c–RS5e

RS5b가 끝난 뒤 이 장에 구현 세부를 더한다(distortion 버퍼, sky atmosphere LUT 크기·형식은 UE 기본 — transmittance 256×64, 다중 산란 32×32, sky view 192×104, aerial perspective 32×32×16).
