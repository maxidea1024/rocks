# 렌더러(Renderer) 설계 — 32. RS9 설계(고급 shading model·광원)

[목차](README.ko.md)

## 32. RS9 설계 — 고급 shading model, rect light·IES·광원 함수 atlas

17절 RS9 행(고급 shading model(GBufferD), rect light·IES·광원 함수 atlas — 선행 RS2·RS3, 머티리얼 MS8(SF3))의 구현 설계다. 이미 정한 규칙은 7.1절(GBuffer D·profile), 13절(결정 RN4 — GLES Deferred D 없음), 14.1·14.2절(`SurfaceAttributes`·번호표), 엔진 셰이더 4.23절(A23 파일 배치)이다. 머티리얼 몫(SF3 번역·쿠킹)은 머티리얼 시스템 12.11절에서 끝났다. 결정은 권장안으로 확정했다. UE 5.8 기준 원문은 `SH/` = `Engine/Shaders/Private/`, `R/` = `Engine/Source/Runtime/Renderer/Private/`, `RC/` = `Engine/Source/Runtime/RenderCore/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`다.

### 32.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 번호 | 0 Unlit … 11 ThinTranslucent, 12 Substrate(내부), 13 `SUBSTRATE_TOON`, 4 bit | `SH/ShadingCommon.ush:20–35` |
| GBufferD를 쓰는 모델 | Subsurface·PreintegratedSkin·ClearCoat·SubsurfaceProfile·TwoSidedFoliage·Hair·Cloth·Eye·Toon. 해독은 `HasCustomGBufferData ? D : 0` | `SH/DeferredShadingCommon.ush:345–358, 756, 1124` |
| GBufferD 형식 | `GBT_Unorm_8_8_8_8`, 기본 layout MRT4 | `RC/GBufferInfo.cpp:372–373, 536–537` |
| 모델별 D 배치 | Subsurface·TwoSidedFoliage: rgb = `sqrt(saturate(SubsurfaceColor))`, a = Opacity. ClearCoat: x = saturate(CustomData0), y = saturate(CustomData1), 바닥층 roughness는 254/255로 자른다. 아래 법선(프로젝트 설정 `r.ClearCoatNormal` 켬 — 전역 정의 `CLEAR_COAT_BOTTOM_NORMAL`, 기본 0)은 (a, z) = (oct(아래) − oct(위)) × 0.25 + 128/255(출력이 없으면 128/255, 끔이면 쓰지 않음). Hair: xy = oct(정점 법선) × 0.5 + 0.5, z = Backlit(CustomData0). Cloth: rgb = 인코딩한 SubsurfaceColor(fuzz 색), a = saturate(CustomData0), `IndirectIrradiance` × (1 − cloth). Eye: x = profile, w = 1 − IrisMask. `IRIS_NORMAL`(프로젝트 설정 `r.IrisNormal`) 켬이면 yz = 홍채 법선 차이·Metallic·Specular = caustic 법선 차이, 끔이면 Metallic = IrisDistance·yz = tangent oct | `SH/ShadingModelsMaterial.ush:47–213`, `SH/DeferredShadingCommon.ush:204–207`, `SH/Definitions.usf:208–210`, `R/DeferredShadingRenderer.cpp:235`, `EN/Private/ShaderCompiler/ShaderCompiler.cpp:3872–3878` |
| 직접광 | 고전 BxDF가 5.8에도 있다: DefaultLit 212, ClearCoat 358, SubsurfaceProfile 592, Cloth 674, Subsurface 716, TwoSided 845, Eye 959, 분기 `IntegrateBxDF` 1137–1165(DefaultLit·SingleLayerWater·ThinTranslucent는 DefaultLit). Toon(1069)은 `SUBSTRATE_ENABLED` 블록(1063–) 안에만 있고 분기도 같은 조건이다(1160–1162) | `SH/ShadingModels.ush` |
| 투과 그림자 | 표면 그림자와 따로 SSS 그림자(`LightAttenuation` y·w)를 같은 PCF의 `bSubsurface` 갈래로 만든다. 순서: 수신 깊이(자르지 않음) + `ProjectionDepthBiasParameters.x` → 표본마다 `exp(−max(수신 − 저장, 0) × density × 깊이 범위)`(저장 > 0.99는 1) → PCF → 과블러 보정 제곱 → fade. sharpen은 표면 그림자만. point 광원은 SSS 그림자(density 갈래)가 없다(표면 그림자 그대로 — SubsurfaceProfile의 광학 깊이 갈래는 point에도 있다, 32.6.1절) | `SH/ShadowProjectionPixelShader.usf:170–176, 276–389, 397, 410–421, 529–566`, `SH/ShadowFilteringCommon.ush:153–159, 184–`, `SH/TransmissionCommon.ush:69`, `SH/DeferredShadingCommon.ush:216–219`, `R/ShadowRendering.h:1245` |
| 간접광 | Deferred sky 확산(`SkyLightDiffuse`): TwoSidedFoliage는 −N 방향 SH × SubsurfaceColor를 더하고, Subsurface는 확산 색 += SubsurfaceColor, Cloth는 확산 색 += fuzz × cloth. Forward는 `bEvaluateBackface`로 뒷면 SH(`SubsurfaceIndirectLighting`) × SubsurfaceColor. ClearCoat 반사: 두 lobe(바닥층 감쇠·위층 반사, PreIntegratedGF) + `RemapClearCoatDiffuseAndSpecularColor`(sky 확산·반사 색 모두). UE forward 반사(`GetImageBasedReflectionLighting`)에는 두 lobe·remap이 없다 | `SH/SkyLightingDiffuseShared.ush:85–140`, `SH/BasePassPixelShader.usf:1328–1377`, `SH/ReflectionEnvironmentPixelShader.usf:196–279, 618`, `SH/ClearCoatCommon.ush:47–`, `SH/ForwardLightingCommon.ush` |
| SSS | profile atlas, 확산 조명 분리 출력, Burley 정규화 화면 공간 SSS(분리형 대체) — 세부는 32.6.1절 | 32.6.1절 |
| toon | shading model 13 + `UToonProfile`(LUT atlas), Substrate 경로 | `SH/Substrate/SubstrateToonBSDF.ush`, `SH/ToonProfile.usf`, `SH/ToonProfileCommon.ush`, `Engine/Classes/Engine/ToonProfile.h` |

- 엔진 셰이더 4.23절은 "고전 평가 함수는 5.7 deprecated, Substrate 단일 slab의 역할·입출력과 공개 문헌으로 구현"(결정 SLD3)이라 적었다. 5.8 원문에도 고전 BxDF가 활성 경로(`SUBSTRATE_ENABLED` 0)로 남아 있으므로, Rocks GBuffer(고전 A–E layout, 7.1절)와 짝이 맞는 이 함수들을 기준 식으로 삼는다(애매하면 UE 5.8). Substrate 경로 차이는 단계마다 차이로 적는다.
- **toon은 RS9 밖이다.** 사용자 요구는 toon 스펙을 먼저 쓰는 것이고(계획 순서상 RS13·FSR/DLSS 뒤), UE 5.8은 toon을 Substrate 경로의 shading model 13과 profile atlas로 둔다. RS9는 그 길을 막지 않게 둔다: 번호 13은 RenderData 번호표에 아직 넣지 않고(쓰는 머티리얼이 없다), GBufferD를 쓰는 모델 집합(`SHADINGMODEL_CUSTOM_DATA_MASK`)과 SSS 그림자 모델 집합(UE `IsSubsurfaceModel` — toon 포함, `SH/DeferredShadingCommon.ush:331`)을 한 곳의 표로 두어 toon 스펙이 행을 더한다.
- PreintegratedSkin(3)은 SubsurfaceProfile이 받는다(14.2절). UE는 별도 BxDF(`SH/ShadingModels.ush:1051`)가 있다 — 차이로 기록.

### 32.2 나눔

| 단계 | 범위 | 완료 기준 |
|---|---|---|
| RS9a1 | GBufferD 연결(base pass MRT4·deferred 해독·Forward+ 레지스터), 직접광 BxDF 넷(Subsurface·TwoSidedFoliage·ClearCoat·Cloth) 두 경로, SSS 투과 그림자, 모델별 간접광(sky 확산·반사), 시험 머티리얼 넷, CPU 참조. ClearCoat는 UE 기본(`r.ClearCoatNormal` 0) 동작 | 아래 32.3절 |
| RS9a2 | 프로젝트 셰이더 설정 — target profile `shaderSettings`(첫 항목 `clearCoatBottomNormal` = UE `r.ClearCoatNormal`, RS9b에서 `irisNormal` = UE `r.IrisNormal`), 엔진·머티리얼 셰이더 전역 정의와 셰이더 키, ClearCoat 아래 법선 인코딩·BxDF·간접광 갈래 | 32.4절 |
| RS9b | SubsurfaceProfile: profile 데이터(UE `USubsurfaceProfile` 필드)·atlas, 확산 조명 분리 출력, Burley 정규화 화면 공간 SSS·재합성, Forward+ 처리, SSS 그림자의 광학 깊이 갈래, Eye(profile을 쓴다) | 32.6절 |
| RS9c | Hair(메시·카드 — `HairBxDF`(`SH/ShadingModels.ush:111`) Marschner 근사, `SH/HairBsdf.ush`, SSS 그림자의 hair 갈래(eye 갈래는 RS9b5 — 32.6.3절). 가닥(strands) 렌더는 범위 밖) | 〃 |
| RS9d | ThinTranslucent(투명 pass), SingleLayerWater(흡수·산란·굴절·합성) | 〃 |
| RS9e | rect light(광원 데이터·통합 — LTC), IES profile atlas, 광원 함수 atlas(머티리얼 domain `LightFunction`) | 〃 |

- 순서 근거: RS9a1은 나머지가 기대는 GBufferD·모델 분기 틀을 만든다. RS9a2는 Rocks에 아직 없는 "프로젝트 단위 셰이더 정의" 경로를 새로 연다(UE는 `r.ClearCoatNormal` 같은 read-only 설정이 셰이더 컴파일 환경과 셰이더 키에 들어간다 — `EN/Private/ShaderCompiler/ShaderCompiler.cpp:3872`, `RC/Shader.cpp:1756`). RS9b는 profile 데이터와 후처리 pass가 크고 Eye가 profile을 쓴다. RS9c Hair는 BxDF가 독립이다. RS9d는 투명·물 합성 경로다. RS9e는 광원 쪽이라 shading model과 독립이고 광원 함수는 머티리얼 domain을 새로 연다. ClearCoat rect light 갈래(`RectGGXApproxLTC`)는 RS9e에서 더한다.
- 연결점: RS10 contact shadow는 SSS 모델에서 D의 opacity를 읽는다(UE `ContactShadowOpacity = CustomData.a` — `SH/DeferredLightingCommon.ush:351`).

### 32.3 RS9a1 상세

- **번호표.** 번호는 `Shading/SurfaceAttributes.rsh` 상수와 `RenderData/MaterialEnums.h` `ShadingModel`에 따로 있었다. 공용 헤더 `Engine/Shaders/Shared/ShadingModelDefinitions.h`(C++·HLSL 공용 전처리 정의 — 기존 `Shared/DecalDefinitions.h` 방식)로 옮겨 번호, GBuffer D 모델 mask(`SHADINGMODEL_CUSTOM_DATA_MASK`), SSS 그림자 모델 mask(`SHADINGMODEL_SUBSURFACE_SHADOW_MASK` — UE `IsSubsurfaceModel` 가운데 평가하는 모델)를 둔다. C++은 열거 값과 static_assert로 대조한다. `SurfaceShading.rsh` `IsShadingModelSupported`에 Subsurface(2)·ClearCoat(4)·TwoSidedFoliage(6)·Cloth(8)을 더한다. RS9a1에서 D mask는 위 넷, SSS mask는 Subsurface·TwoSidedFoliage다(SubsurfaceProfile·Eye는 RS9b, Hair는 RS9c에서 더한다).
- **아래 법선.** 머티리얼 쪽은 이미 있다: `ClearCoatNormalOutput` 노드가 custom 출력 `ClearCoatBottomNormal0`을 만들고 생성 코드가 `MATERIAL_HAS_CUSTOM_OUTPUT_CLEARCOATBOTTOMNORMAL0`·`EvaluateMaterialCustomOutput_ClearCoatBottomNormal0(MaterialInputs)`를 낸다(머티리얼 6.11절 MS2d3, `MaterialSourceWriter.cpp` `CustomOutputDefines`·`CustomOutputFunctions`). 렌더러가 읽는 것은 RS9a2다. RS9a1의 ClearCoat는 UE 기본 프로젝트(`CLEAR_COAT_BOTTOM_NORMAL` 0)와 같다: D의 z·a는 0이고 해독도 읽지 않는다.
- **범위 규칙(두 경로 공용).** `ApplyShadingModelSurfaceRules`(SurfaceShading.rsh)가 UE `SetGBufferForShadingModel`의 saturate·자름을 표면에 적용한다: ClearCoat customData0·1 ∈ [0, 1]·바닥 roughness ≤ 254/255, Cloth customData0 ∈ [0, 1], D 모델의 subsurfaceColor·opacity ∈ [0, 1]. GBuffer base pass와 Forward+ base pass가 모두 부른다(두 경로 같은 값).
- **D 붙이기(view 단위).** 7.1절 profile 규칙대로 D는 쓸 때만 만든다. Deferred view마다, 그 view의 불투명 그리기 항목 가운데 GBuffer PS가 D를 쓰는 것이 하나라도 있으면 그 view의 D(`RGBA8Unorm`, MRT4)를 만든다. E(RS7e)는 아직 없으므로 D는 늘 MRT4다. D도 A·B·C처럼 base pass 시작에 0으로 지운다(기존 GBuffer clear).
- **퍼뮤테이션을 늘리지 않는다(셰이더 컴파일 시간 우선).** 7.1절·14.3절은 GBuffer profile {기본, +D, +E, +D+E}를 퍼뮤테이션 차원으로 적었다. RS9a1은 D 쪽을 머티리얼의 정적 성질로 바꾼다: shading model 집합이 D 모델과 겹치는 머티리얼만 GBuffer PS가 `SV_Target4`를 쓰고, 나머지 머티리얼은 같은 PS 그대로다. 셰이더 판정은 이미 있는 생성 정의 `MATERIAL_SHADING_MODELS`(비트 집합 — `MaterialSourceWriter.cpp:2410`)와 D mask로 `GBufferPass.rsf`가 전처리 때 한다(`GBUFFER_PASS_WRITES_D`) — 머티리얼 번역 변경 없음.
  - **근거는 쿠킹된 셰이더 하나다.** 렌더러는 그리기의 GBuffer PS binding layout `renderTargetMask`(쿠킹 반영 — `ShaderBindingLayout.h`)의 bit 4로 "D를 쓰는가"를 정한다. 머티리얼 traits·인스턴스·대체 머티리얼과 무관하게 실제로 묶을 PS가 근거라 셰이더와 C++ 판정이 어긋날 수 없다.
  - **기록 때 대조.** 파이프라인 키는 "D 있음"(MRT 수·D 형식)과 D write mask를 갖는다. D가 있는 view에서 D를 쓰지 않는 PS의 파이프라인은 D write mask 0이다(PS 출력이 없는 타깃 — 값을 바꾸지 않는다, 지운 0이 남는다). 그리기를 기록할 때 PS가 D를 쓰는데 pass에 D가 없으면(수집 뒤 늦게 온 그리기 등) Error 한 번과 함께 그 그리기를 뺀다(조용한 대체 금지 — RS8c1 기록 대조와 같은 방식).
  - **타깃별 mask가 없는 장치**(`DeviceFeatures::independentBlend` 거짓 — 이제 Vulkan의 드문 장치만)에서는 D를 `Unsupported`로 둔다: D를 쓰는 그리기를 Error 한 번과 함께 뺀다(decal 거부 선례 — `RendererDecals.cpp:434–440`). 정의되지 않은 값을 허용하는 대체는 두지 않는다.
  - **GLES(결정 RN4).** GLES 형식은 MRT 4(`Engine/Config/ShaderFormats/GLES31_PC.json5`·`GLES31_ANDROID.json5` `renderTargets: 4`)이고 base pass가 SceneColor·A·B·C로 넷을 다 쓴다. 13절 RN4 두 선택 가운데 "Forward+ view에서만"을 고른다(쿠킹 오류는 TestContent GLES 쿠킹을 깨뜨린다): GBuffer pass 타입 거르기(`RendererShaderTypes.cpp` `MaterialPassShouldCompile`)가 형식의 `limits.renderTargets` < 5이고 머티리얼이 D 모델을 가지면 컴파일하지 않는다. 런타임 GLES Deferred view에서 그 머티리얼 그리기는 GBuffer PS가 없으므로 Error 한 번과 함께 뺀다(`Unsupported` — 크게 거부). Forward+ view는 그대로 그린다.
  - GBuffer decal(BeforeLighting stage)은 D를 묶지 않는다(decal은 RGB만 써 GBufferB의 shading model을 보존한다). E가 생기면(RS7e) 그때 E 번호 규칙과 함께 다시 정한다.
- **인코딩·해독(`GBufferEncoding.rsh`).** `GBufferData`에 `customData`(float4)를 더하고 32.1절 표의 UE 배치를 그대로 쓴다: Subsurface·TwoSidedFoliage rgb = `sqrt(saturate(subsurfaceColor))`·a = opacity, ClearCoat (customData0, customData1, 0, 0), Cloth rgb = 인코딩한 subsurfaceColor·a = customData0. 해독은 rgb를 제곱하고 `SurfaceAttributes`의 같은 필드로 되돌린다. Cloth의 `IndirectIrradiance` × (1 − cloth)는 UE precomputed 조명(lightmap·volumetric lightmap 조도) 값에 거는 것이라 Rocks(정적 조명 없음)에는 대응 값이 없다 — 차이로 기록하고 정적 조명이 생기면 같은 자리에 건다.
  - **조명 pass의 D 읽기.** D가 없는 view는 빈 1×1(0)을 묶는다. D는 `ShadingModelUsesCustomData`가 참인 픽셀에서만 분기 안에서 Load하고, 좌표는 화면 AO처럼 텍스처 크기 안으로 자른다(`DeferredLighting.rsf` `DeferredScreenAmbientOcclusion` 방식 — HLSL 삼항은 양쪽을 평가하고 범위 밖 Load는 Vulkan·GL에서 정의되지 않는다). D 퍼뮤테이션은 없다.
- **직접광(`DirectLighting.rsh`, 두 경로 공용).** Rocks Deferred 조명 pass와 Forward+ base pass는 같은 `EvaluateDirectLighting`을 부른다(25.3절). UE `IntegrateBxDF`처럼 모델 분기를 둔다. 식은 `SH/ShadingModels.ush`의 ClearCoat(358–590 — 위층 GGX(F0 0.04, coat roughness ≥ 0.02, `RoughnessCompensation`로 구 광원 각 보정)·`(1 − F)²` 감쇠·`RefractClearCoatContext`·`SimpleClearCoatTransmittance`(`SH/BRDF.ush:733–`)·바닥층 GGX, `CLEAR_COAT_BOTTOM_NORMAL` 0·이방 없음 갈래), Subsurface(716–751 — DefaultLit + wrap 확산 back scatter·in scatter·Beer-Lambert 투과 색 HSV 보정), TwoSided(845–957 중 활성 `#else` 갈래 — DefaultLit + wrap NoL·GGX(0.6²) 산란 투과), Cloth(674–714 — GGX와 inverse GGX `D_InvGGX`·`Vis_Cloth`(Neubelt) 반사를 cloth로 lerp)를 옮긴다. Rocks에 없는 면적 광원 항(`FAreaLight` — 길이·rect)은 DefaultLit과 같은 처리로 둔다(diffuse L = specular L — 캡슐 길이 0). 에너지 보존 항(`ComputeGGXSpecEnergyTerms`·`ComputeClothEnergyTermsA`)은 DefaultLit처럼 UE 기본(끔 — 1)이다. Subsurface 투과 색의 기준 거리는 UE `r.SSS.SubSurfaceColorAsTansmittanceAtDistance`(기본 0.15 m, [0.05, 1]로 자름 — `R/SceneRendering.cpp:1976–1978`)이고 Rocks는 CVar `render.subsurface.transmittance_distance`(같은 기본값·범위 — 32.3.1절)로 view 상수에 싣는다. back scatter의 AO는 GBuffer AO(UE `GBufferAO` — Deferred는 C.a, Forward+는 같은 식 `GBufferAmbientOcclusion`)다. 투과 항은 `Transmission × DiffuseScale × TransmissionShadow`로 더한다(`SH/DeferredLightingCommon.ush:410·429`).
- **투과 그림자.** Rocks는 그림자를 조명 pass 안에서 표본하므로(26.7절) SSS 모델 픽셀(SSS mask — 동적 분기)만 같은 단·면 선택으로 SSS 갈래 PCF를 함께 부른다. UE 순서(32.1절 표) 그대로: 수신 깊이는 자르지 않은 선형 깊이 + 그림자 view의 깊이 bias(정규화 — `ShadowViewSetup::depthBias`), 표본 변환은 `saturate(exp(−max(수신 − 저장, 0) × density × 깊이 범위))`(저장 > 0.99는 1), density = `−0.05 × log(1 − min(opacity, 0.99))`(UE `SubsurfaceDensityFromOpacity`), 깊이 범위 = UE `MaxSubjectZ − MinSubjectZ`(cascade `depthRange`, local `farZ − nearZ`), 5×5 PCF, 과블러 보정 제곱, 해상도 fade — sharpen은 하지 않는다. directional은 표면 그림자와 같은 cascade 섞기·마지막 단 fade를 SSS 값에도 적용한다(UE `TransmissionShadow = min(lerp(y, static, DynamicShadowFraction), w)` — Rocks는 정적 그림자·per-object 그림자가 없어 y 그대로). point 광원은 UE처럼 SSS 값 = 표면 그림자다. 그림자 없는 광원은 `TransmissionShadow`·`TransmittanceOrOpticalThickness` 모두 1(UE `:348–349`)이다. 조명은 `TransmissionShadow`를 투과 항에 곱하고, Subsurface는 `TransmittanceOrOpticalThickness`(= 같은 SSS 값)로 투과 색을 보간한다.
  - 그림자 view 데이터(26.7절 — view당 float4 9개)는 늘리지 않는다: 칸 6 z(지금 local만 1/(far − near))를 cascade도 1/depthRange로 채우고, 칸 8 w(비어 있음)에 깊이 bias를 싣는다.
  - UE forward 경로는 SSS 그림자 채널이 없다(`FORWARD_SHADING`이면 표면 그림자 하나 — `SH/ShadowProjectionPixelShader.usf:412–417`). Rocks Forward+는 같은 함수라 두 경로가 같다(차이로 기록).
- **간접광.** 두 경로가 같은 sky·반사 함수(`Lighting/SkyLighting.rsh` — RS7 규칙)를 쓴다.
  - sky 확산(UE `SkyLightDiffuse` — `SH/SkyLightingDiffuseShared.ush:85–140`): TwoSidedFoliage는 `SH(−N) × sky 색 × subsurfaceColor × sky 가시도 곱`을 더하고, Subsurface는 확산 색 += subsurfaceColor, Cloth는 확산 색 += fuzz × cloth. UE forward(`BasePassPixelShader.usf:1328–1377`)는 같은 뒷면 SH(`bEvaluateBackface`)를 `SubsurfaceIndirectLighting × SubsurfaceColor`로 더한다 — 식이 같다.
  - ClearCoat 반사(`SH/ReflectionEnvironmentPixelShader.usf:196–279`): 위층 coat roughness 반사 lobe와 바닥층 반사의 `(1 − F_coat)` 감쇠(PreIntegratedGF 표본), 그리고 `RemapClearCoatDiffuseAndSpecularColor`(`:618`, `SH/ClearCoatCommon.ush:47–`)로 sky 확산·반사 색을 바꾼다. UE forward 반사에는 두 lobe·remap이 없다 — Rocks는 두 경로가 같은 함수라 Forward+도 두 lobe·remap을 쓴다(차이로 기록). PreIntegratedGF가 RG8인 장치(RS8c2 — GL core)는 감쇠 정밀도가 낮으므로 장면 G 허용 오차에 반영한다.
  - 줄은 구현 때 다시 열어 갈래 조건을 그대로 옮겼다(32.3.1절).
- **시험 머티리얼.** TestContent에 `M_ClearCoat`·`M_Subsurface`·`M_TwoSidedFoliage`·`M_Cloth`을 더한다(RS0b3b 시험 머티리얼 형식). 큐브에 입힌다(사용자 지시 — 기준 모델은 큐브).
- **CPU 참조(Sandbox).** `MaterialSceneSelfTest`의 CPU 참조에 네 BxDF·SSS 그림자·간접광을 옮긴다(double). 옮겨 적을 때의 실수를 잡으려고 모델마다 UE 식을 손으로 계산한 golden 값(입력 고정 — N·V·L·색·roughness·opacity·cloth·coat)을 단위 시험에 고정하고 CPU 참조가 그 값을 내는지 본다.
- **self-test 장면 G.** 시험 머티리얼 넷의 큐브와 방향광(그림자)·점광(그림자), sky light, 반사 capture 하나. 단언:
  - (a) Deferred view의 GBufferD 해독값이 CPU 인코딩과 같다(채널 ±1/255).
  - (b) 두 경로 영상 대조(계획 API02, 채널 ±8·2%).
  - (c) 모델별 대표 픽셀(정면·스치는 각·뒷면 투과)이 CPU 참조와 상대 허용 안(PreIntegratedGF RG8 장치는 ClearCoat 반사 허용을 넓힌다).
  - (d) D가 없는 view(DefaultLit만)에서 D를 만들지 않는다(그래프 자원 목록).
  - (e) 투과: 광원 뒤 얇은 면의 뒷면 밝기 > 0이고 그림자 두께가 클수록 줄어든다. 그림자 없는 광원은 SSS 항이 1이다. cascade 경계 양쪽 픽셀의 SSS 값이 연속이다(급한 계단 없음).
  - (f) 겹침: 같은 화면 영역을 D 모델 큐브 → DefaultLit 큐브 순서와 그 반대 순서로 덮은 두 프레임에서, DefaultLit이 이긴 픽셀이 D 없는 프레임의 결과와 bit 단위로 같다(write mask·키·해독 가드를 직접 잡는다).
  - (g) 간접광 단독: 직접광을 끄고 sky·capture만 둔 프레임에서 TwoSidedFoliage 뒷면 SH와 ClearCoat 두 lobe·remap을 CPU 참조와 대조한다.
  - 장치: D3D12·D3D11·Vulkan과 소프트웨어 장치 6개는 두 경로 전부. GLES 두 장치(RS8c2)는 Forward+만 대조하고, Deferred view는 D 모델 그리기가 Error와 함께 빠지는지(음성 단언 — 로그 한 번, 나머지 그리기는 정상)를 본다.
- **단위 시험.** D mask·SSS mask가 16개 모델 비트 전부에서 C++ 표(`RenderData` 열거·Renderer `GBufferEncoding.h`)와 HLSL 공용 정의가 같은지, GBufferD 인코딩 CPU 왕복(모델별), GBuffer pass 거르기(MRT 4 형식 × D 모델 → 컴파일 안 함), 파이프라인 키(D 있음·write mask)가 PS `renderTargetMask`에서 맞게 나오는지, 기록 대조(D 쓰는 PS + D 없는 pass → 빠짐), independentBlend 거짓 caps에서 D 그리기 거부, BxDF golden 값.

### 32.3.1 구현 기록(RS9a1, 개정 160)

- **투과 거리 설정.** CVar는 Rocks 이름 규칙대로 `render.subsurface.transmittance_distance`(m, 기본 `render::DefaultSubsurfaceTransmittanceDistance` 0.15, [0.05, 1]로 자름 — UE와 같다)다. CVar는 렌더 스레드에서 읽을 수 없으므로(읽으면 Fatal) 게임 쪽이 읽어 `ViewDesc::subsurfaceTransmittanceDistance`로 넘긴다. 자름은 `FillViewConstants`가 하고, 유한하지 않은 값은 `ValidateViewDesc`가 거부한다. 반사 capture face view(ViewDesc 없음)는 그 packet에서 마지막으로 만든 view 값을 쓴다.
- **HSV 보정.** 투과 색 보정은 UE `LinearRGB_2_HSV`(`SH/ColorSpace.ush:241–256` — Hocevar·Persson 분기 없는 판)·`HSV_2_LinearRGB`(`:227–239`)와 같은 식이다. 기존 `RgbToHsv`(분기 판)는 FXC X4008(0 나눔 상수 접힘) 경고를 내므로 `ColorSpaces.rsh`에 `RgbToHsvBranchless`(UE 식, ε 1e-10)를 더해 Subsurface에서 쓴다.
- **ClearCoat 간접광 두 층.** Forward+(`ForwardSkyLighting`)와 Deferred(`DeferredSkyLighting`)가 같은 두 층(위층 coat roughness 반사 + `(1 − F_coat)` 감쇠 바닥층)과 색 remap(`SH/ClearCoatCommon.ush:22–42` 상수)을 쓴다. 다만 Forward+ 반사 capture face view는 specular를 지우므로(RS7 capture 규칙) 두 층을 쓰지 않는다.
- **묶음 완결 판정.** `MaterialBundlePasses`는 GBuffer 두 타입을 거르기와 같은 형식 조건(`GBufferPassFitsFormat`)으로 요구한다. 그러지 않으면 GLES(MRT 4)에서 D 모델 머티리얼이 Incomplete로 엔진 기본 머티리얼이 되어 Forward+ view에서도 그려지지 않는다(장면 G 첫 실행이 드러냄). 런타임 Deferred view 거부(`RendererGBuffer.cpp` — Error 한 번)는 그대로다.
- **데스크톱 GL seamless cube.** GL core context는 `GL_TEXTURE_CUBE_MAP_SEAMLESS`를 켠다(UE `OpenGLDrv.cpp:463–467`와 같다 — ES 3.0 이상과 D3D·Vulkan은 늘 seamless). 끄면 GL core 장치만 cube 면 경계에서 다른 장치와 다르게 필터한다.
- **CPU cube 표본(Sandbox).** `SampleCubeArray`는 장치처럼 seamless다: bilinear 발자국이 한 축으로 면을 넘으면 그 texel 중심을 방향으로 바꿔 이웃 면 경계 texel을 읽는다(경계를 따라 어긋남 < 반 texel). 세 면이 만나는 모서리(장치마다 섞는 방법이 다르다)와 면 선택 동점만 뺀다. 전에는 면 경계 1.5 texel을 뺐는데, 거친 표면의 mip(면 4–8 texel)에서는 거의 모든 표본이 빠져 장면 G 간접광 대조가 공허해졌다.
- **장면 G 배치.** 큐브 다섯(D 모델 넷 — 0.8배, (400, ∓110, ±70) — 과 DefaultLit (650, 0, 0)), 먼 곳(y 5000) DefaultLit(`M_LitConstant`) 단독 큐브. view 셋: Forward+, Deferred, 단독 큐브 Deferred((d) — DefaultLit만이면 D를 만들지 않음). 광원: directional((1, 0.35, 0.45) 쪽, 색 (2, 1.9, 1.7))과 point(카메라 옆, 반경 2000, source 반경 3). 프레임: 직접광(그림자 없음) → 그림자 켬 → 그림자 프레임 → 광원 제거·sky light → 간접광 프레임. 큐브 표면 값은 `MaterialSceneShadingModels.cpp` `ShadingModelCubeSurface`와 TestContent `M_ClearCoat`·`M_Subsurface`·`M_TwoSidedFoliage`·`M_Cloth`가 같다.
- **단언 구현.**
  - (a) Deferred view의 GBufferD byte = CPU `EncodeGBuffer`(±1), DefaultLit 큐브 아래는 0 그대로.
  - (b)(c) 직접광 프레임은 그림자 없는 광원으로 CPU 참조(`ForwardLightingReference.cpp` — 네 BxDF를 double로 옮김, Deferred는 `Decode(Encode)` 양자화 표면)와 픽셀마다 대조한다(채널 2/255 + 2%). 두 경로는 서로 8/255 + 2%. 정면(NoL > 0.5)·스치는 각(NoV < 0.35)·뒷면 투과(directional NoL < −0.2) 픽셀 수 하한으로 공허한 통과를 막는다. BxDF golden 값(UE 식을 독립으로 옮긴 계산, 상대 1e-6)은 장치 없이 먼저 본다.
  - (e) 투과는 SSS 값을 직접 읽지 않고 추정한다: directional 뒤·point 앞 픽셀에서 s = 1 + (그림자 프레임 − 그림자 없는 프레임) ÷ 그림자 없는 directional 기여. 최댓값 > 0.02(밝기가 남음), 평균 < 0.9(감쇠), 그림자 프레임이 더 밝지 않음, 얇은 쪽 평균 > 두꺼운 쪽 평균(두께는 CPU 광선이 큐브를 빠져나가는 거리, 평균으로 나눔). cascade 경계 연속은 단언하지 않는다(단 섞기는 RS3 시험이 본다).
  - (f) 겹침은 같은 큐브의 mesh slot 둘(그리기 정렬 키가 mesh 번호 먼저)로 D 모델 → DefaultLit 순서와 그 반대를 만들고, DefaultLit이 이긴 픽셀을 D 모델 큐브를 뺀 프레임과 bit 단위로 대조한다.
  - (g) 간접광은 sky light만(반사 capture 없음 — 합성은 모델과 무관하고 RS7b3 대조가 본다) 두고 CPU sky 항(`ShadingModelIndirectTerm` — 두 경로 셰이더와 같은 식)과 대조한다. Deferred는 읽은 GBuffer A–D를 해독한 표면으로 계산한다. TwoSidedFoliage 뒷면 SH와 ClearCoat 위층 반사가 허용의 두 배를 넘는 픽셀 수 하한을 둔다.
  - GLES 두 장치: Forward+ view는 전부 대조하고, Deferred view는 D 모델 큐브의 밝은 픽셀(Forward+ 최대 채널 > 32/255 — 두 광원을 등진 검은 면은 배경과 구별되지 않는다)이 모두 Forward+와 달라야 한다(그리기가 빠졌다).
- **결과(Windows, 2026-12-10).** D3D12·D3D11(각 WARP 포함)·Vulkan·Vulkan software 장면 G 전부 통과(직접광 어긋남 0, 간접광 어긋남 0, 겹침 차이 0). GLES·GLES on GL core는 Forward+ 전부 통과, Deferred는 D 모델 머티리얼 넷이 Error 한 번씩과 함께 빠진다.

### 32.3.2 리뷰 반영(RS9a1, 개정 162)

- **거부된 머티리얼은 Deferred view의 모든 view pass에서 빠진다.** 전에는 base pass만 뺐고 depth prepass(PositionDepth·MaterialDepth)와 velocity는 그렸다: GLES Deferred에서 D 모델 큐브 자리에 depth만 남아 뒤 물체를 가리고 velocity가 남았다. 이제 `rejectedInDeferredView`(머티리얼 준비 + `GBufferDrawFailure` ≠ 0)가 Deferred view의 depth·velocity 그리기도 건너뛴다. 그림자 pass는 view와 무관하므로(같은 광원을 Forward+ view도 쓴다) 그대로 그린다.
- **판정·target 배치를 자유 함수로.** `GBufferDrawFailureOf`(원인 bit — pass 없음·독립 blend 없음·target 없음, 서로 겹치지 않음)와 `SetBasePassColorTargets`(Forward 1 · GBuffer 4 · D 포함 5, D를 쓰지 않는 머티리얼은 D write mask 없음 — 기존 값 유지)를 `ROCKS_RENDERER_API` 함수로 꺼내 장치 없이 시험한다(`GBufferDrawRulesTests.cpp` — 8 조합 전부).
- **투과 값 맞춤(e 보강).** 추정 s 대신 SSS 그림자 y를 맞춘다: 측정 = (그림자 프레임 − 그림자 없는 프레임) + 그림자 없는 directional 기여, 표면색의 가장 큰 채널에서 CPU 참조(`ExpectedDirect` + 그림자 {y, y})를 이분법(48회)으로 풀고, 그 y로 세 채널을 모두 대조한다(채널 허용 2·참조 절대 + 참조 상대 × (|예측| + |그림자 없는 값|)). 뒷면 투과 f(y) = y·lerp(T, C, y)는 C의 최대 채널에서 단조이므로 해가 하나다. 맞춘 y < 0.5인 픽셀 수 하한 10(감쇠가 실제로 일어남).
- **그림자 프레임 두 경로 대조.** 형식이 D를 받으면 그림자 프레임도 Forward+와 Deferred를 대조한다(경로 허용, 대조 수 ≥ 큐브 수 × 200, 어긋남 0).
- **스치는 각 큐브마다.** 전체 하한(10)에 더해 ClearCoat·Cloth 큐브마다 스치는 각(NoV < 0.35) 픽셀 ≥ 3을 요구한다(위층 Fresnel·sheen이 스치는 각에서 갈린다 — 이 배치의 Subsurface 큐브는 스치는 면이 없다). 출력은 큐브마다 수를 찍는다.
- **golden 추가.** ClearCoat 정면·스치는 각, Cloth 정면을 source 반경 0.2(구 광원 — UE `AreaLightSpecular` 구 경로: SphereSinAlpha·SphereHorizonCosWrap·SphereMaxNoH·EnergyNormalization)로, 범위 밖 ClearCoat(roughness 1, coat 1.5, coat roughness 1.2 — 규칙 적용 뒤 값)를 더한다. UE `EnergyNormalization`은 a2를 `Sphere_a2`로 바꾸지 않는다(`SH/ShadingModels.ush:137–143` — 에너지 배율만 돌려주고 D·Vis는 원래 a2): 독립 계산이 처음 이를 틀려 장치 실행에서 드러났다.
- **CPU 범위 규칙.** `ApplyReferenceSurfaceRules`(셰이더 `ApplyShadingModelSurfaceRules` — UE `SetGBufferForShadingModel`): ClearCoat customData0·1 saturate·바닥 roughness ≤ 254/255, Cloth customData0 saturate, D 모델 subsurfaceColor·opacity saturate. `ReferenceLightContribution`이 먼저 적용한다(범위 밖 입력이 셰이더와 같은 값이 됨).

### 32.4 RS9a2 상세 — ClearCoat 아래 법선(프로젝트 셰이더 설정)

UE `r.ClearCoatNormal`(read-only, 기본 0)은 셰이더 컴파일 환경의 `CLEAR_COAT_BOTTOM_NORMAL`(`SH/Definitions.usf:208–210` 기본 0, `EN/Private/ShaderCompiler/ShaderCompiler.cpp:3872–3874`)이 되어 모든 셰이더 키에 들어간다(`RC/Shader.cpp:1754–1758`). 켜면 ClearCoat 픽셀이 GBuffer D의 z·a에 아래 법선을 싣고 바닥층(확산·반사)이 그 법선을 쓴다. UE 모바일 조건은 `!bIsMobilePlatform || !IsMobileDeferredShadingEnabled || MobileUsesExtendedGBuffer`다. Rocks GLES는 ClearCoat D를 쓰지 않으므로(RN4 — Deferred view에서 D 모델을 그리지 않음) "모바일 deferred면 끔"과 같고, GLES Forward+는 UE 모바일 forward처럼 켬 값을 쓴다.

- **설정(TargetProfile).** `TargetProfile`에 `ROCKS_PROPERTY() ShaderSettings shaderSettings`(JSON은 칸별 병합 — 프로젝트 파일이 칸 하나만 덮는다)를 더하고, 첫 칸은 `bool clearCoatBottomNormal = false`다. UE는 프로젝트 설정(플랫폼 ini로 덮음)이고 Rocks는 엔진 → 프로젝트 층의 플랫폼 profile이라 대응이 같다. RS9b는 같은 struct에 `irisNormal`을 더한다.
- **쿠킹 — 머티리얼 셰이더.** 프로젝트 쿠킹은 profile 값으로 모든 머티리얼 pass job의 job 정의에 `CLEAR_COAT_BOTTOM_NORMAL` 0·1을 넣는다(job 정의는 키에 들어가므로 값을 바꾸면 다시 컴파일 — UE와 같다). 공용 헤더 `Shared/ShadingModelDefinitions.h`가 정의가 없을 때 0을 둔다(엔진 셰이더·시험 컴파일). 머티리얼 artifact의 traits에 그 값을 기록한다(`MaterialShaderTraitsFixed::clearCoatBottomNormal` — 형식 버전 올림). 렌더러는 ClearCoat를 가진 머티리얼의 기록 값이 렌더러 값과 다르면 `Unsupported`로 Error 한 번과 함께 그리지 않는다(엔진 쿠킹의 /Engine 머티리얼은 늘 0으로 컴파일되므로 켬 프로젝트에서 /Engine ClearCoat 머티리얼이 섞이는 경우를 조용히 틀리게 그리지 않는다 — 지금 Engine/Content에 ClearCoat 머티리얼은 없고 규칙은 방어용이다).
- **쿠킹 키·쿠킹 밖 컴파일.** 셰이더 job 키만으로는 부족하다: 머티리얼 artifact(traits 기록) 자체의 쿠킹 키에도 `shaderSettings` 값을 넣는다. 넣지 않으면 끔으로 쿠킹한 artifact가 켬 쿠킹에서 재사용되어 런타임 traits 거부로 머티리얼이 대량으로 빠진다(로그는 크지만 원인은 쿠킹 쪽). 런타임·에디터에서 머티리얼 셰이더를 컴파일하는 경로(Strata 머티리얼 편집, Development `Project` 셰이더 라이브러리 공급자)도 같은 profile 값을 job 정의에 넣는다(값을 얻는 곳은 쿠킹과 같은 `TargetProfile` 해석 — 따로 두지 않는다).
- **쿠킹 — 엔진 셰이더.** 엔진 라이브러리는 프로젝트 없이 한 번 쿠킹되므로 D를 해독하는 엔진 타입(`DeferredLightingPixel` 하나 — 직접광·sky 간접광을 같은 PS가 한다)에 Bool 퍼뮤테이션 차원 `CLEAR_COAT_BOTTOM_NORMAL`을 둔다(둘 다 컴파일 — PS 하나 × 형식이라 시간 영향은 작다). 다른 엔진 타입은 D를 읽지 않는다(GBuffer decal은 D를 묶지 않는다 — 32.3절). 뒤에 D를 해독하는 엔진 타입을 더하면 같은 퍼뮤테이션 차원을 가져야 한다.
- **런타임.** 쿠킹 매니페스트 형식 v8이 `shaderSettings` 비트(bit 0 = clearCoatBottomNormal)를 싣는다(프로젝트 쿠킹이 profile 값, 엔진 매니페스트는 0). 호스트가 프로젝트 매니페스트 값을 `RendererDesc::clearCoatBottomNormal`로 넘기고, `DeferredLightingGpu`가 그 값의 퍼뮤테이션을 찾는다(없으면 Open 실패 — 대체 없음). 반사·sky capture face view도 같은 렌더러 값과 퍼뮤테이션을 쓴다(view마다 바꾸지 않는다).
- **셰이더 — 인코딩(UE `SH/ShadingModelsMaterial.ush:102–121`).** `SurfaceAttributes`에 `clearCoatBottomNormal`(world)을 더한다. 머티리얼이 `ClearCoatBottomNormal0`을 내면 그 값(`tangentSpaceNormal` 머티리얼은 tangent→world 변환·정규화 — UE `:108`, world 공간 머티리얼은 원값 — oct 부호화가 L1 정규화를 한다, 32.4.3절 정정), 내지 않으면 위 법선이다. GBuffer D: `oct3 = (oct(아래) − oct(위)) × 0.25 + 128/255`, a = oct3.x, z = oct3.y(UNORM 저장이 [0, 1]로 자른다). 내지 않는 머티리얼은 128/255 둘이다. 인코딩의 oct(위)는 양자화하지 않은 위 법선이다.
- **셰이더 — 해독.** `oct(아래) = (float2(a, z) × 4 − 512/255) + oct(위)`(UE `SH/DeferredLightingCommon.ush:325–329`, `SH/ClearCoatCommon.ush:5–13` `GetClearCoatBottomNormal`). 해독의 oct(위)는 GBuffer A에서 해독한 법선이다(인코딩과 비대칭 — UE도 같다). Forward+는 같은 식을 float로 왕복한다(UE forward도 `GBuffer.CustomData`를 float로 지나간다 — 차이가 [0, 1] 밖이면 Deferred만 잘린다, 차이로 기록). CPU 참조와 D z·a ±1 대조는 이 비대칭을 그대로 흉내 낸다(인코딩은 원래 위 법선, 해독은 양자화 위 법선).
- **셰이더 — 직접광(UE `SH/ShadingModels.ush:358–520`).**
  - 켬이면 BxDF 입력 N이 아래 법선이다(Deferred·Forward+ 모두 — UE `GetDynamicLighting`·forward `GetDynamicLightingSplit`(`SH/ForwardLightingCommon.ush:243·357`)이 받는 N). `AreaLight`의 NoL·falloff와 확산이 이 N이다.
  - 그림자 수신자 bias의 NoL은 위 법선이다(UE 그림자 투영은 `GBufferData.WorldNormal` — `SH/ShadowProjectionPixelShader.usf:237–249` receiver bias lerp·`:502–507` point slope bias). Rocks `ForwardLightContribution`은 `ForwardLightShadow`에 넘기는 NoL을 위 법선으로 따로 계산한다.
  - 위층은 `Nspec` = 위 법선(`:372–375`)으로 `Init(Nspec)`(`:391`) 문맥을 만들고 `SphereMaxNoH`를 Newton 없이 부른다(`:401` 인자 `CLEAR_COAT_BOTTOM_NORMAL == 0`). 위층 반사는 `AreaLight.NoL`(아래 N 기준, `:425`)·`Falloff`를 그대로 곱한다. 위층 Fresnel과 에너지 정규화는 Nspec 문맥의 VoH를 쓴다.
  - 바닥층(`:443–483`): 위층용 SphereSinAlpha 보정을 되돌린 뒤(`:443–445`) 아래 N으로 NoH·NoV·NoL·VoL·VoH를 다시 계산한다. 다시 계산한 내적은 모두 saturate다 — 특히 `VoL = saturate(dot(V, L))`는 `Init`의 부호 있는 VoL과 달라 `SphereMaxNoH`의 `RoL = 2·NoL·NoV − VoL`이 바뀐다(그대로 옮긴다). 그 뒤 원래 SphereSinAlpha로 `SphereMaxNoH`(Newton), `NoV = saturate(|NoV| + 1e-5)`다. 굴절 문맥·투과·확산·반사는 32.3절 그대로다. Rocks `ForwardSphereMaxNoH`에 Newton 여부 인자를 더한다.
  - remap(`SH/ClearCoatCommon.ush:53`)과 EnvBRDF·specular occlusion의 NoV는 위 법선 기준이다. 이방성 갈래(TempContext X·Y, `:449–466`)는 범위 밖이다(Rocks 이방성 단계에서 연다).
- **셰이더 — 간접광.** sky 확산 SH 방향은 아래 법선(UE `SH/SkyLightingDiffuseShared.ush:90` — Rocks는 DFAO가 없어 `SkyLightingNormal` 그대로)이다. 반사: 바닥층 방향은 `reflect(−V, N아래)`(off-specular 없음 — `SH/ReflectionEnvironmentPixelShader.usf:201–208`), 위층은 위 법선의 거울 방향 `2·dot(V, N위)·N위 − V`(off-specular 없음, 표본 mip은 coat roughness — `:278–279`. `:247`의 off-specular 방향은 계산만 하고 쓰지 않는다. RS9a1 `DeferredSkyLighting`의 `mirror`와 같다)다. EnvBRDF NoV는 위 법선 기준(`:171–172`)이다. UE forward base pass의 bent normal 입력(`SH/BasePassPixelShader.usf:1295–1299`)은 Rocks에 bent normal이 없어 확산 SH 방향과 같다.
- **두 경로 차이(기록).** GBuffer decal이 위 법선을 바꾸면 Deferred에서는 아래 법선이 같이 돈다(차이 저장 — UE도 같다). Forward+ DBuffer는 인코딩 전에 적용되므로 아래 법선이 그대로다.
- **뒤 단계 연결점.** 이방성: UE `MaterialTemplate.ush:4253` `CalculateAnisotropyTangent`가 아래 법선을 쓰고 `PostProcessGBufferHints.usf:283`도 관련된다. GI·RT: `LumenMaterial.ush:885`(Radia), `RayTracingMaterialHitShaders.usf:514`, PathTracing.
- **CPU 참조·golden.** `ForwardLightingReference`에 아래 법선 갈래(그림자 NoL은 위 법선, 바닥층 saturate 재계산)를 옮기고, golden에 켬 갈래 ClearCoat 두 경우(아래 법선 기울임 — 앞 광원, 스치는 시선)를 더한다(끔 갈래 golden은 그대로).
- **시험.**
  - TestContent는 끔(UE 기본)으로 둔다. 장면 G의 ClearCoat 대조(직접광·간접광·GBuffer D)는 끔 갈래를 장치에서 계속 덮는다.
  - 켬 profile로 쿠킹하는 작은 두 번째 시험 프로젝트 `Programs/Sandbox/TestContentClearCoatNormal`(Windows profile `shaderSettings.clearCoatBottomNormal = true`)을 둔다. 머티리얼은 ClearCoat 둘: `M_ClearCoatBottomNormal`(`ClearCoatNormalOutput`에 tangent 공간 상수 법선 (0.35, −0.25, 0.9))과 `M_ClearCoatNoBottomNormal`(출력 없음). Sandbox self-test는 이 프로젝트 매니페스트로 렌더러를 하나 더 열어(렌더러 값 켬) 장면 G 배치에서 ClearCoat 큐브 둘만 그려 대조한다: 직접광·간접광 CPU 참조(큐브 면마다 메시 tangent 기저로 아래 법선), GBuffer D z·a ±1, 출력 없는 머티리얼은 z·a = 128/255이고 결과가 끔 갈래 CPU 참조와 허용 안.
  - 단위 시험: TargetProfile 칸 읽기·병합, 매니페스트 v8 왕복, traits 값 기록, 렌더러 traits 불일치 거부(Error 한 번·Skip), 엔진 퍼뮤테이션 선택(값마다, 없으면 Open 실패), GBuffer D 인코딩·해독(128/255 = 위 법선, 자름 경계, 인코딩·해독 위 법선 비대칭), 셰이더 단위 시험(엔진 PS 두 퍼뮤테이션과 ClearCoat 머티리얼 pass를 두 값으로 컴파일), 쿠킹 증분 시험(profile 값을 바꾸면 머티리얼 artifact와 셰이더를 다시 쿠킹, 같은 값이면 재사용).

### 32.4.2 구현 기록(RS9a2a — 설정·번역·traits·매니페스트·렌더러 선택, 개정 164)

RS9a2는 RS9a2a(설정 흐름 — 셰이더 식은 바꾸지 않는다)와 RS9a2b(셰이더 인코딩·해독·조명, CPU 참조, 두 번째 시험 프로젝트)로 나눈다. RS9a2a에서 설계와 달라진 점:

- **설정 전달은 번역 대상 칸.** 셰이더 job 정의 대신 머티리얼 번역 대상(`MaterialTranslationTarget::clearCoatBottomNormal` — 칸 번호 `MaterialTargetField::ClearCoatBottomNormal` 16)에 싣는다. 쿠킹 `AddProfileTargets`가 프로필 값을 넣고(편집기 재빌드 `MaterialEditorShaderSetRebuilder`도 같은 함수를 지난다), 번역은 ClearCoat를 내는 머티리얼에서만 칸을 읽어 생성 원문 정의 `CLEAR_COAT_BOTTOM_NORMAL 0·1`(모듈 정의 — `/Engine/Generated/Material.rsh`는 조명 원문보다 먼저 include된다)과 `MaterialTranslation::clearCoatBottomNormal`·traits(버전 5)를 낸다. ClearCoat가 없는 머티리얼은 칸을 읽지 않으므로 번역 결과를 두 설정이 공유한다(UE는 모든 셰이더 키가 갈린다 — Rocks가 더 좁다). 번역 키는 대상 칸 전부를 쓴다(키 layout 6).
- **쿠킹 키.** 패키지 쿠킹 키에는 이미 TargetProfile 전체의 리플렉션 해시(`HashTargetProfile` — 칸을 더하면 바뀐다)가 들어가므로 `shaderSettings`를 바꾸면 모든 패키지가 다시 쿠킹된다(머티리얼 artifact 재사용 없음 — 리뷰 M3). 번역 너겟은 위 번역 키로 갈린다.
- **렌더러 칸.** `RendererDesc`가 아니라 GPU 선택을 담는 `RendererGpuDesc::clearCoatBottomNormal`(depthPrepass·msaaSampleCount와 같은 자리)이다. Sandbox 장면은 프로젝트 매니페스트 `shaderSettings`에서 채운다.
- **불일치 거부.** `ClearCoatBottomNormalMismatch(traits, 렌더러 값)` — ClearCoat를 내는 머티리얼만 비교한다. 준비(`PrepareMaterial`) 때 Error 한 번과 함께 그리지 않는다(모든 view — Forward+도 같은 식이 갈린다).
- **엔진 퍼뮤테이션.** `DeferredLightingPixel`에 Bool 차원 `CLEAR_COAT_BOTTOM_NORMAL`(출시, id 1 = 켬 — `DeferredLightingClearCoatBottomNormal`). `OpenDeferredLighting`이 렌더러 값으로 고르고, 타입은 있는데 그 퍼뮤테이션이 없으면 Error와 `Unsupported`(대체 없음).
- **매니페스트 v8.** 헤더 엔진 콘텐츠 설정 digest 뒤 u32 `shaderSettings`(bit 0 = `CookedManifestShaderSettingClearCoatBottomNormal`, 정의 밖 bit는 손상 — 칸 `ShaderSettings`), 병합 판정도 같아야 한다. 값은 `CookedManifestShaderSettingsOf(profile)`(엔진 쿠킹은 엔진 프로필 — 기본 0).
- **시험.** 프로필 칸 병합·모르는 칸 거부, 매니페스트 왕복·정의 밖 bit·헤더 잘림·병합 불일치, traits 왕복·손상 byte, 번역(ClearCoat만 칸을 읽고 정의를 냄 — 두 값), 번역 키가 값으로 갈림, 셰이더 타입 차원, 불일치 판정 8 조합.

### 32.4.3 구현 기록(RS9a2b1 — 셰이더 인코딩·해독·조명, CPU 인코딩·참조, 개정 165)

RS9a2b는 RS9a2b1(셰이더·CPU 짝·golden·단위 시험)과 RS9a2b2(켬 두 번째 시험 프로젝트·장치 self-test)로 나눈다. RS9a2b1에서 정한 점:

- **공용 원문 `Shading/ClearCoatBottomNormal.rsh`.** 기본 정의 `CLEAR_COAT_BOTTOM_NORMAL 0`과 인코딩·해독 함수(배율·중심은 이름 있는 상수)를 둔다. 기본 정의가 생성 정의를 덮지 않도록 이 파일은 `/Engine/Generated/Material.rsh` 뒤에서만 include한다(`MaterialCommon.rsh` 끝·`GBufferEncoding.rsh`·조명 원문). `SurfaceAttributes.rsh`는 Material.rsh 앞이라 include하지 않는다.
- **표면 값.** `SurfaceAttributes`·`ShadingParameters`에 `clearCoatBottomNormal`(world, 기본 위 법선)을 더한다. GBuffer pass는 `EvaluateMaterialClearCoatBottomNormal(inputs)`(custom 출력 `ClearCoatBottomNormal0`이 있으면 그 값, 없으면 `pixelNormal`)를 채우고 `EncodeGBufferCustomData(surface, pixelNormal)`로 양자화 전 위 법선 기준 차이를 쓴다. 해독(`GBufferSurfaceAttributes`)은 아래 법선을 해독한 위 법선으로 두고, 켬·ClearCoat면 D.wz에서 되돌린다.
- **tangent 공간 정의.** 생성 원문에 `MATERIAL_TANGENT_SPACE_NORMAL`(UE `MATERIAL_TANGENTSPACENORMAL` — traits `tangentSpaceNormal`, 32.4.4절 리뷰 반영으로 DeferredDecal 규칙을 뺌)을 더한다. custom 출력은 원값이라 엔진 원문이 이 정의로 world 변환한다. 변환은 pass의 `TransformTangentNormalToWorld`(정규화 포함)이고 UE `:108`도 `normalize`다 — 32.4절의 "정규화하지 않는다"는 잘못 읽은 것이라 정정한다. golden 원문 넷에 정의 줄이 하나씩 늘었다.
- **Forward+ 왕복.** `ForwardShadingParameters(inputs, surface)`가 켬이면 아래 법선을 `pixelNormal` 기준으로 float 인코딩·해독한다(UNORM 자르기 없음 — UE forward와 같다). DBuffer가 바꾼 뒤의 `pixelNormal`이 위 법선이다.
- **직접광.** `ForwardSphereMaxNoH(context, sinAlpha, newton)`(DefaultLit·Cloth는 true). `ForwardClearCoatBxDF(shading, N, Nspec, V, area)`: 위층은 Nspec 문맥·Newton은 `CLEAR_COAT_BOTTOM_NORMAL == 0`, 켬이면 위층 Fresnel 뒤 아래 N으로 내적을 saturate 재계산·원래 sinAlpha로 Newton·NoV 보정. `ForwardLightContribution`은 BxDF 법선(켬 ClearCoat는 아래 법선)으로 area를 만들고 그림자 NoL은 위 법선이다.
- **간접광.** `SkyLightingBottomNormal`이 켬 ClearCoat의 아래 법선을 고른다. 두 sky 함수 모두 SH 확산 방향과 바닥층 반사 방향(아래 법선 거울 — Deferred의 off-specular를 쓰지 않음)을 아래 법선으로, 위층 반사·NoV·specular occlusion은 위 법선으로 둔다.
- **CPU 짝.** `GBufferSurface::clearCoatBottomNormal`, `EncodeGBuffer(surface, clearCoatBottomNormal)`·`DecodeGBuffer(texels, clearCoatBottomNormal)`(32.4.4절 리뷰 반영으로 기본값 없음), 공개 `EncodeClearCoatBottomNormal`·`DecodeClearCoatBottomNormal`(셰이더와 같은 팔면체 식, `ClearCoatBottomNormalCode{a, z}`). Sandbox `ReferenceSurface::clearCoatBottomNormalEnabled`·`clearCoatBottomNormal`과 `SphereMaxNoH` Newton 인자, `ClearCoatTerms(N, Nspec)`의 바닥층 재계산.
- **golden.** UE 식을 독립으로 옮긴 계산으로 켬 ClearCoat 세 경우를 더한다: 아래 법선 (0.35, −0.25, 0.9)·위 법선 +Z에서 앞 광원(반경 0), 앞 광원 구(반경 0.2), 스치는 광원 구. 같은 계산에서 아래 법선 = 위 법선·반경 0이 끔 갈래 golden과 같음을 확인했다(saturate VoL이 앞 광원에서 같다).
- **접힘 선 한계(UE와 같음).** 위 법선이 아래 반구의 팔면체 접힘 선(x = 0·y = 0 — 적도는 사상이 연속이라 해당하지 않는다)에서 GBuffer A 10 bit 반 단계 안이면 양자화가 접힘 쪽을 바꿔 해독의 oct(위)가 인코딩의 oct(위)와 크게 달라지고 아래 법선이 크게 틀린다(표본에서 0.93 rad). 인코딩·해독 비대칭에서 오는 UE 식 그대로의 성질이라 고치지 않는다(UE와 다른 결과를 내지 않음). 단위 시험의 상한 대조는 그 거리(성분 범위 [−1, 1]의 10 bit 한 code 단계 — 뒤집힘이 생기는 반 단계를 덮는다) 안의 표본을 뺀다.
- **단위 시험.** `GBufferEncoding_ClearCoatBottomNormal`(같은 법선 = 128/255·위 법선 해독, 기울인 법선의 저장 값 식, 정규화 무관, 끔이면 z·a = 0·아래 = 위, ClearCoat 밖 모델은 켬에도 쓰지 않음, 차이 2 자름 — 차이 −2는 0.5/255라 아래로는 잘리지 않음, 구 표본 GBuffer 왕복 각 오차 ≤ 0.035 rad — 잰 최댓값 약 0.029), `MaterialSourceWriter_TangentSpaceNormalDefinition`(tangentSpaceNormal 거짓이면 0 — DeferredDecal도, 32.4.4절).

### 32.4.4 구현 기록(RS9a2b2 — 켬 두 번째 시험 프로젝트·장면 H, RS9a2b1 리뷰 반영, 개정 166)

- **두 번째 시험 프로젝트.** `Programs/Sandbox/TestContentClearCoatNormal`(프로젝트 파일 `SandboxClearCoatNormal.rocksproject`, Windows profile은 TestContent와 같은 `shaderFormats`·GLES 미리보기 backend에 `shaderSettings.clearCoatBottomNormal = true`, `alwaysCook /Game/Materials/`·render path 둘). 머티리얼 둘은 TestContent `M_ClearCoat`을 원본으로 만든다(값이 같다): `M_ClearCoatBottomNormal`(`ClearCoatNormalOutput` ← Constant3 (0.35, −0.25, 0.9)), `M_ClearCoatNoBottomNormal`(출력 없음). 쿠킹 산출물 `Saved`·`Intermediate`는 .gitignore와 빌드 증거 제외 목록에 더한다.
- **콘텐츠별 실행.** `RunMaterialSceneChecks`는 콘텐츠마다 `RunContentChecks`를 부른다: TestContent(텍스처 셋, 머티리얼 [0, `TestContentMaterialEnd`), 장면 D–G)와 ClearCoat 아래 법선 콘텐츠(`CookedSelfTestShaders::ClearCoatNormalContent`·`FindClearCoatNormalCook`, 머티리얼 둘, 장면 H). 쿠킹이 없거나 backend 형식이 없으면 콘텐츠마다 [NOT RUN]과 원인, 결과 줄도 콘텐츠마다다. `FillMaterialAdds`는 읽지 않은(다른 콘텐츠의) 머티리얼을 건너뛰고 수를 돌려준다.
- **장면 H.** 장면 G 실행(`RunShadingModelScene`)을 큐브 목록·DefaultLit 단독 view 유무 인자로 일반화했다. 장면 H는 장면 G ClearCoat 자리에 출력 큐브, Subsurface 자리에 출력 없는 큐브를 두고 Forward+·Deferred view 둘로 그린다(단독 view 없음). 대조(`CheckClearCoatNormalScene`·`CheckShadingModelIndirect`):
  - 쿠킹 매니페스트 설정이 켬이다. D를 받는 형식이면 GBuffer D가 CPU 인코딩(켬)과 ±1, 출력 없는 큐브의 z·a = 128 정확히, 출력 큐브의 z·a가 128에서 4 byte보다 먼 픽셀 ≥ 200.
  - 직접광 두 경로가 CPU 참조(켬 — Forward+는 머티리얼 아래 법선, Deferred는 D z·a 왕복 아래 법선)와 2/255 + 2%, 경로 사이 8/255 + 2%.
  - 출력 큐브에서 켬 CPU 값이 끔 갈래와 허용 두 배보다 다른 픽셀 ≥ 50(공허한 통과 방지), 출력 없는 큐브는 끔 갈래 CPU와 참조 허용 안(위층 Newton·바닥층 saturate 차이뿐).
  - 간접광 두 경로가 CPU sky 항(SH 확산 방향·바닥층 반사 방향은 아래 법선, Deferred는 그때 off-specular 없음)과 같고, 위층 반사와 "아래 법선이 간접광을 바꾸는" 픽셀이 각각 ≥ 20.
- **CPU 기저.** 아래 법선 world 값은 셰이더와 같은 tangent 기저로 만든다: Sandbox 머티리얼 메시 tangent를 삼각형 변 대신 면 법선에서 정하는 `FaceTangent`(X 축을 면에 투영 — 면이 X 축에 가까우면 Y 축)로 바꿨다. 면 안 정점이 같은 값이고 큐브·평면 면에서는 축 벡터라 Byte4Snorm에 정확히 들어간다. CPU 픽셀 기하(`ShadingModelPixel::tangent`)는 같은 함수로 world tangent를 내고 쌍법선은 cross(N, T)다. 다른 장면 결과는 바뀌지 않는다(tangent를 쓰는 머티리얼은 decal뿐이고 decal은 decal 기저를 쓴다).
- **RS9a2b1 리뷰 반영.**
  - Forward+는 아래 법선 custom 출력을 pass에서 한 번 평가해 `surface.clearCoatBottomNormal`에 둔다(`ForwardOpaquePass`는 DBuffer 적용 뒤 — 출력이 없으면 decal을 적용한 픽셀 법선, UE `SetGBufferForShadingModel` 순서. `TranslucentPass`도 같다). `ForwardShadingParameters`는 그 값을 float 왕복만 한다(직접광·sky가 출력 그래프를 두 번 평가하지 않는다 — 셰이더 컴파일 시간).
  - golden에 켬 구 광원 두 경우를 더한다: 역광(V·L < 0 — 바닥층 VoL saturate를 빼면 43% 달라짐)과 시선 반대로 기운 아래 법선(N·V < 0 — 바닥층 NoV saturate를 빼면 0.19% 달라짐).
  - `MATERIAL_TANGENT_SPACE_NORMAL`은 traits `tangentSpaceNormal`만 본다(UE `FMaterialResource::IsTangentSpaceNormal`). "DeferredDecal은 늘 tangent 공간"은 번역기 Normal 변환 규칙(`FHLSLMaterialTranslator::IsTangentSpaceNormal` — `LoweringContext`)이라 정의와 따로다. 단위 시험은 tangentSpaceNormal 거짓 decal이 0이다.
  - `EncodeGBuffer`·`DecodeGBuffer`의 설정 인자는 기본값이 없다 — 호출자가 셰이더와 같은 설정을 늘 넘긴다(빠뜨린 배선이 허용 안에서 조용히 지나가지 않게). Sandbox DefaultLit 왕복은 이름 있는 상수 `DefaultLitBottomNormal`(거짓), 장면 G·H는 readback의 쿠킹 설정이다. CPU `EncodedSurface`는 아래 법선(설정 켬이면 표면 값, 아니면 픽셀 법선)을 채운다.
  - 접힘 선 설명에서 적도를 뺐다(팔면체 사상은 적도에서 연속 — 큰 오차는 아래 반구 x = 0·y = 0에서만). 단위 시험의 제외 조건도 아래 반구 축 근처만 남겨 적도 표본을 대조에 넣는다.

### 32.4.5 리뷰 반영(RS9a2b2, 2026-12-10, 개정 167)

- 사소: Forward+ 사용 예(`ForwardLighting.rsh` 머리)에 pass가 `surface.clearCoatBottomNormal`을 채우는 줄을 넣었다 — 새 Forward 계열 pass가 빠뜨리면 켬 ClearCoat 아래 법선이 기본값 +Z가 된다.
- 사소: 장면 H 간접광 "아래 법선이 간접광을 바꾼다" 수의 근거는 Forward+다(Deferred 끔 표면은 바닥층 반사가 off-specular 방향이라 그 차이도 섞인다) — 주석에 적었다.
- 사소: 장면 H는 그림자를 대조하지 않으므로 `RunShadingModelScene(shadowFrames = false)`로 그림자 두 프레임(켬·읽기)을 건너뛴다(렌더러는 프레임 번호의 단조 증가만 요구한다).

### 32.4.1 리뷰 반영(RS9a2 설계 교차검증, 2026-12-10, 개정 163)

- 중요: 위층 간접 반사 방향은 위 법선의 거울 방향(UE `:278–279` — off-specular는 계산만 함), TestContent는 끔 유지·켬 두 번째 프로젝트(출력 없는 ClearCoat 머티리얼 포함).
- 중간: 그림자 수신자 bias NoL은 위 법선, 바닥층 재계산 세부(saturate VoL·SphereSinAlpha 되돌림·Nspec VoH·위 법선 NoV·이방성 범위 밖), 머티리얼 artifact 쿠킹 키에 `shaderSettings`·쿠킹 밖 컴파일 경로·쿠킹 증분 시험.
- 사소: UE 줄 번호·모바일 조건 대응, world 아래 법선 정규화 없음, 인코딩·해독 위 법선 비대칭, decal 두 경로 차이, 뒤 단계 연결점·capture view 값, /Engine ClearCoat 거부는 방어용.

### 32.5 리뷰 반영(설계 교차검증, 2026-12-10)

- 차단: GLES MRT 4에서 D 불가 → RN4 "Forward+ view에서만"(거르기·런타임 거부·장면 G 음성 단언).
- 중요: 간접 확산 기준 원문 정정(`SkyLightDiffuse`·forward 뒷면 SH — TwoSidedFoliage /π 식은 GI 합성 대체 식이라 잘못 골랐다), ClearCoat remap·forward 차이·RG8 허용, D 1×1 범위 밖 Load(분기 안 Load·좌표 자름), D 판정 근거 하나(PS `renderTargetMask`)와 기록 대조, SSS 그림자 순서(depth bias·sharpen 없음·cascade 섞기), 시험 보강(겹침·간접광 단독·mask 거부·golden·투과 연속).
- 사소: independentBlend 없는 장치는 D `Unsupported`(대체 없음), Eye 배치·`r.IrisNormal`, toon은 Substrate 블록·SSS 집합, Cloth 설명(inverse GGX·Neubelt), 줄 번호·공용 헤더 이름, contact shadow 연결점, D는 view 단위.

### 32.6 RS9b 상세 — SubsurfaceProfile(화면 공간 SSS)·Eye

RS9b는 UE `USubsurfaceProfile` 에셋과 그 profile atlas, `SubsurfaceProfile` shading model(5)의 GBuffer D·BxDF, 확산 조명 분리 출력, profile 투과(SSS 그림자 광학 깊이 갈래), 화면 공간 SSS 후처리(Burley 정규화 AFIS·분리형·재합성), Forward+·반투명 처리, Eye(9)를 만든다. 머티리얼 쪽 `MPQ-SubsurfaceProfile`(19-NodeCatalog README — "Renderer SSS 단계(RS9)")도 여기서 닫는다. UE 원문 접두는 32절과 같고 `EP/` = `Engine/Source/Runtime/Engine/Private/`다.

#### 32.6.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| profile 에셋 | `FSubsurfaceProfileStruct`: Burley(`SurfaceAlbedo`·`MeanFreePathColor`·`MeanFreePathDistance`·`WorldUnitScale`·`Tint`·`BoundaryColorBleed`·`Implementation` = AFIS 기본/Separable), 투과(`ExtinctionScale`·`NormalScale`·`DistanceScale`·`ScatteringDistribution`·`IOR`·`TransmissionTintColor`), 이중 반사(`Roughness0`·`Roughness1`·`LobeMix`), 옛 필드(`ScatterRadius`·`SubsurfaceColor`·`FalloffColor`)와 업그레이드 표지(`bEnableBurley`·`bEnableMeanFreePath` — 생성자 기본 거짓). 업그레이드(`UpgradeSeparableToBurley`·`UpgradeDiffuseMeanFreePathToMeanFreePath`)는 PostLoad와 atlas 행마다 적용. 한 프로젝트 최대 256개 | `EN/Classes/Engine/SubsurfaceProfile.h:10, 27–136`, `EP/Rendering/SubsurfaceProfile.cpp:108–155, 524, 897–902` |
| 기본 행 0 | 사람 피부: 기본값에 업그레이드를 적용한 뒤 `ExtinctionScale` × 3.1, `DistanceScale` × 10, `TransmissionTintColor` × `SurfaceAlbedo`. profile 없는 머티리얼과 참조 없는 픽셀이 쓴다 | `EP/Rendering/SubsurfaceProfile.cpp:157–181, 814–827` |
| 머티리얼 참조 | `UMaterialInterface::SubsurfaceProfile`(편집)·`SubsurfaceProfiles`(내부 — Substrate 노드에서 모음), instance `bOverrideSubsurfaceProfile`. 참조 profile마다 이름 붙은 스칼라 파라미터 `__SubsurfaceProfile<Guid>`(값 = 행 번호/255)가 있고, 노드에 profile이 없으면 기본 이름 `__SubsurfaceProfile`(root profile 또는 override). instance override 하나가 root의 모든 profile 파라미터 값을 대체한다 | `EN/Public/Materials/MaterialInterface.h:377–385`, `EN/Public/Materials/MaterialInstance.h:683–685`, `EP/Rendering/SubsurfaceProfile.cpp:798–827`, `EP/Materials/Material.cpp:473–505`, `EP/Materials/MaterialInstance.cpp:5357–5360`, `EP/Materials/MaterialInterface.cpp:2145–2167`, `EP/Materials/MaterialExpressionSubstrate.cpp:165–178` |
| 행 관리 | 추가는 비어 있는 행(1부터)을 다시 쓰고 없으면 끝에 더한다. 제거는 행을 비워 재사용하게 한다(0은 제거 불가). 256 초과는 `check` | `EP/Rendering/SubsurfaceProfile.cpp:183–235`, `EP/Materials/MaterialInterface.cpp:2014, 2161` |
| atlas | 행 = profile(최소 64행), 폭 66, `PF_A16B16G16R16`(UNorm, 지원 안 하는 장치는 RGBA16F에 같은 양자화). 열: TINT_SCALE 0(a = WorldUnitScale × 0.02), SURFACEALBEDO 1, DMFP 2, TRANSMISSION 3(Extinction 인코딩·NormalScale·ScatteringDistribution 인코딩·1/IOR), BOUNDARY_COLOR_BLEED 4(a = Burley 0·Separable 1), DUAL_SPECULAR 5(R0/2·R1/2·LobeMix·평균/2 — 0..1로 자름), KERNEL0·1·2 6·19·28(13·9·6), 투과 profile 34(32) | `EP/Rendering/SubsurfaceProfile.cpp:370–386, 482–660` |
| 행 계산 | 색 필드는 bias 0.009로 아래를 자르고(Tint는 [0, 1]), DMFP(mm) = `GetDiffuseMeanFreePathFromMeanFreePath(albedo, MFP색 × MFP거리) × 10`. A 칸(albedo·DMFP)은 표본 채널 — `r.SSProfilesSamplingChannelSelection`(기본 1 = 최대 MFP, 0 = 최대 DMFP)이 고른 채널 값, DMFP는 인코딩 범위로 자름. ScatterRadius = max(최대 DMFP × 0.1, 0.1)로 커널 셋을 만든 뒤 × WorldUnitScale × 10. 투과 profile 배율은 WorldUnitScale × DistanceScale. 커널 열은 ÷ `TableMaxA`(3) 뒤 a × ScatterRadius / `SUBSURFACE_RADIUS_SCALE`(1024). 양자화는 `(uint16)(값 × 65535.996)` 잘라내기 | `EP/Rendering/SubsurfaceProfile.cpp:453–476, 512–660` |
| 커널 | `ComputeMirroredBSSSKernel`: 표본 2n − 1개, Range = (표본 > 20 ? 3 : 2), 위치 = Range·sign·\|o\|²/Range², 가중 = 면적 × Burley 확산 profile(\|위치\| × ScatterRadius × 10 mm), 위치 × `StepScale` 2, 중심을 앞으로, RGB 합 1로 정규화, 출력은 중심 + 양의 절반 | `EP/Rendering/BurleyNormalizedSSS.cpp:57–169` |
| 투과 profile | `ComputeTransmissionProfileBurley`: 32칸, 거리 = i/32 × 50 mm × 0.1/(WorldUnitScale × DistanceScale), offset 0.6 mm에 같은 배율, albedo White로 Burley 투과 × `TransmissionTintColor`, a = exp(−거리 × ExtinctionScale), 마지막 칸 0 | `EP/Rendering/BurleyNormalizedSSS.cpp:171–218` |
| GBuffer | `SHADINGMODELID_SUBSURFACE_PROFILE`: CustomData.rgb = (id/255, 0, 0), a = Opacity. Opacity ≤ 0.10(`SSSS_OPACITY_THRESHOLD_EPS`)이면 DefaultLit·CustomData 0 | `SH/ShadingModelsMaterial.ush:66–87`, `SH/DeferredShadingCommon.ush:210–213, 1193–1201`, `SH/SubsurfaceProfileCommon.ush:32` |
| 켬 조건 | `View.bSubsurfacePostprocessEnabled` = `r.SubsurfaceScattering` ≠ 0 ∧ show flag Lighting ∧ `r.SSS.Scale` > 0. 이 값이 base color 1·알파 분리를 정한다. show flag SubsurfaceScattering이 꺼지면 Bypass(base color 1은 그대로, 재합성이 되돌림). 후처리는 view에 profile 머티리얼이 있고 forward가 아닐 때만 | `R/PostProcess/PostProcessSubsurface.cpp:250–273, 331–344`, `R/SceneRendering.cpp:1972` |
| 조명 분리 | `SUBSURFACE_CHANNEL_MODE` 1: SceneColor.a = 산란할 빛의 휘도 × preExposure(가산 One·One — rgb·a 모두). 산란 대상은 직접광 확산·투과·sky 확산, 반사는 rgb만, emissive는 알파 0. SSS가 꺼진 view는 알파를 쓰지 않는다(capture 오염 방지). 64bit SceneColor면 checkerboard 없음. 켬 view의 Deferred 해독은 F0를 실제 base color로 계산한 **뒤** BaseColor = 1(반투명은 그대로) | `SH/LightAccumulator.ush:19–22, 85–135`, `SH/DeferredLightingCommon.ush:416, 429`, `SH/DeferredLightPixelShaders.usf:454`, `SH/ReflectionEnvironmentPixelShader.usf:641–651`, `SH/BasePassPixelShader.usf:2339–2350`, `SH/DeferredShadingCommon.ush:1038–1071, 1151–1156`, `R/LightRendering.cpp:2890`, `R/PostProcess/PostProcessSubsurface.cpp:380–422` |
| BxDF | `SubsurfaceProfileBxDF`: 이중 반사(`GetSubsurfaceProfileDualSpecular` — opacity로 lobe를 1까지 섞음), `ComputeGGXSpecEnergyTerms`, Burley 확산, rect light는 LTC. 투과(`USE_TRANSMISSION` — Deferred 광원 PS 퍼뮤테이션에만 있다): SSS 그림자 광학 깊이로 profile 투과 열을 읽고 refract(V, −N, 1/IOR)·HG 근사 위상 | `SH/ShadingModels.ush:592–673`, `SH/SubsurfaceProfileCommon.ush:80–`, `SH/TransmissionCommon.ush`, `R/LightRendering.cpp:921, 3219` |
| 광원 투과 | profile 투과는 광원 `bTransmission`(기본 거짓) ∧ 동적 그림자 ∧ 정적 그림자 아님일 때만 | `EP/Components/LightComponent.cpp:483, 542`, `R/LightRendering.cpp:3150, 3219` |
| SSS 그림자 광학 깊이 | profile은 density 대신 `CalculateEncodedOpticalDepth`(위치를 NormalScale × 0.5로 안쪽으로, [0.15, 5] + 0.25로 자름) — directional·spot, point도 profile은 광학 깊이 갈래가 있다. 과블러 보정 제곱은 광학 깊이에도. directional은 min(y, w). 그림자 투영 pass에 atlas를 묶는다 | `SH/ShadowProjectionPixelShader.usf:361–389, 533–566`, `SH/TransmissionThickness.ush:121–169, 171–`, `SH/DeferredLightingCommon.ush:143` |
| 후처리 | mode: FullRes/HalfRes/Bypass. setup(확산 재구성 → setup 텍스처, 타일 분류) → Burley AFIS(64 표본 중요도 표본 — 표본열은 픽셀·프레임에서 결정적, 품질 history·velocity 재투영, mip) 또는 분리형(가로·세로 — Burley 품질 0이거나 HalfRes + `ForceSeparable`) → 재합성. 재합성: `DiffuseFactor = saturate(a / Luminance(rgb))`로 확산·반사를 나누고 `lerp(확산, SSS, Tint × LerpFactor) × 저장 base color + 반사`, 알파 0. 타일·간접 dispatch·profile id cache(R8_UINT typed UAV load 필요) | `R/PostProcess/PostProcessSubsurface.cpp:345–349, 1330–1900`, `SH/PostProcessSubsurface.usf:468–602, 917–1083`, `SH/SubsurfaceBurleyNormalized.ush`, `SH/SeparableSSS.ush`, `SH/PostProcessSubsurfaceTile.usf` |
| 품질 CVar | `r.SubsurfaceScattering` 1, `r.SSS.Scale` 1, `r.SSS.Filter`, `r.SSS.HalfRes` 1(Epic·Cine 0), `r.SSS.HalfRes.ForceSeparable` 1, `r.SSS.Quality` 0(−1 = 자동 — TAA 꺼짐이면 1, High 묶음 −1, Epic 1), `r.SSS.SampleSet` 2, `r.SSS.Subpixel.Threshold`, `r.SSS.Burley.Quality` 1, `r.SSS.Burley.NumSamplesOverride` 0, `r.SSS.Burley.MinGenerateMipsTileCount` 4000, `r.SSS.Burley.EnableProfileIdCache` 1, `r.SSS.Burley.BilateralFilterKernelFunctionType` 1, `r.SSS.Burley.AlwaysUpdateParametersFromSeparable`, `r.SSProfilesSamplingChannelSelection` 1(atlas 다시 만듦) | `R/PostProcess/PostProcessSubsurface.cpp:1–200`, `EP/Rendering/SubsurfaceProfile.cpp:26–31`, `Config/BaseScalability.ini:865` |
| Forward | desktop forward(`USES_GBUFFER` 0)는 `POST_PROCESS_SUBSURFACE` 0 — 같은 BxDF를 실제 base color로 평가하고 화면 공간 산란은 없다. `USE_TRANSMISSION`이 없어 profile 투과도 0이다(Eye 확산은 Transmission 항이라 남음). mobile은 미리 적분 텍스처(`MATERIAL_SUBSURFACE_PROFILE_USE_CURVATURE`) | `SH/BasePassPixelShader.usf:170, 1266–1272, 1684–1688`, `SH/ForwardLightingCommon.ush:10, 243`, `SH/ShadingModels.ush:652–668, 1032`, `SH/MobileBasePassPixelShader.usf:714` |
| 반투명 | atlas를 묶고 실제 base color(`MATERIALBLENDING_TRANSLUCENT`면 조정 안 함), 투과 없음 | `SH/DeferredShadingCommon.ush:1061–1062` |
| Substrate 병합 | slab마다 profile 번호. Horizontal은 `ForegroundLightingMixFactor` > 0.5인 쪽을 고르고 한쪽만 profile이면 그쪽, 결과 radius 0이면 INVALID. Add는 A가 profile이면 A | `SH/Substrate/Substrate.ush:2944–2966, 3081–3087` |
| Eye | shading model 9: D x = profile, w = 1 − IrisMask, `r.IrisNormal`이면 홍채·caustic 법선 차이(32.1절 표). 확산은 전부 Transmission × TransmissionShadow, SSS 그림자는 density 1 갈래. `UseSubsurfaceProfile`에 포함 — base color 1·산란 대상 | `SH/ShadingModels.ush:959–1050`, `SH/DeferredLightingCommon.ush:429`, `SH/ShadowProjectionPixelShader.usf:295, 311`, `SH/DeferredShadingCommon.ush:341` |

#### 32.6.2 결정

- **이름.** 에셋은 `SubsurfaceProfile`(이미 shading model·머티리얼 필드 `subsurfaceProfiles`가 쓰는 Rocks 이름), 렌더러 표는 `RenderSubsurfaceProfileTable`, atlas는 `SubsurfaceProfileAtlas`. 필드 이름은 UE 의미를 따르되 Rocks 규칙(lowerCamel, bool 접두 없음)이다. 대응은 이 표에만 적는다.
- **에셋 필드·업그레이드.** Rocks 에셋은 업그레이드 뒤 필드만 저장한다(Burley·MFP·투과·이중 반사·`distanceScale`·`implementation`). 옛 필드(`ScatterRadius`·`SubsurfaceColor`·`FalloffColor`)와 업그레이드 표지는 두지 않는다(하위 호환 없음 — Rocks에는 옛 profile이 없다). UE 업그레이드 두 함수는 Rocks 코드로 옮겨 기본 행 0을 만들 때와 교환 임포트(UE 값이 표지 거짓이면)에 쓴다. 차이: UE는 행마다 업그레이드를 다시 부르지만 Rocks 값은 이미 업그레이드됐다.
- **기본 행 0.** UE와 같은 사람 피부 행(기본값 → 업그레이드 → 세 보정)을 코드 상수 경로로 만든다. 참조 없는 `SubsurfaceProfile`·Eye 머티리얼과 profile 번호 0이 쓴다.
- **profile 번호와 머티리얼.** 렌더러가 profile을 등록하면 행(1–255)을 준다(UE 행 재사용 규칙). 머티리얼은 `Material::subsurfaceProfiles` 순 참조 표를 갖고(텍스처 `referencedTextures`와 같은 방식), 번역은 profile마다 "profile 번호" 상수 칸(UE `__SubsurfaceProfile<Guid>`)을, 노드 profile이 없으면 기본 칸(UE `__SubsurfaceProfile`)을 낸다. `RenderMaterialDesc`·`RenderMaterialUpdate`는 참조 순 profile id를 받고, 렌더러가 등록·갱신 때 칸에 행 번호/255를 쓴다. instance override(`subsurfaceProfileOverride`)가 있으면 모든 칸이 override의 번호다(UE와 같다). slab IR은 profile 번호 칸을 갖고 병합은 UE 규칙(Horizontal 0.5 선택·한쪽 우선·radius 0 INVALID, Add는 A 우선)이다 — MaterialSystem 06-IR Surface 문서를 같은 개정에서 고친다.
- **행 관리·실패.** 256 초과 등록과 없는(제거된) profile을 가리키는 머티리얼 등록·갱신은 그 change를 실패로 크게 알린다(UE `check` 대응 — 기본 profile로 조용히 바꾸지 않는다). 한 packet 안에서는 profile 추가 → 머티리얼 추가·갱신 → 머티리얼 제거 → profile 제거 순으로 적용한다.
- **atlas는 CPU에서 만든다(UE와 같다).** profile 수가 작고 변경 때만 계산하며 CPU 값이 시험 기준이다. 형식은 `RGBA16Unorm`, 그 형식을 표본할 수 없는 장치는 `RGBA16Float`에 UE와 같은 양자화(그 사실을 Info 로그로 남김). 행 계산은 32.6.1절 "행 계산"·"커널"·"투과 profile" 식 그대로(잘라내기 양자화 포함)이고, `SamplingChannelSelection` 설정이 바뀌면 다시 만든다.
- **켬 조건(view 값).** UE `bSubsurfacePostprocessEnabled`는 view의 `subsurfaceEnabled` = 설정 `render.subsurface.enable` ∧ show flag Lighting ∧ `render.subsurface.scale` > 0이다. show flag `subsurfaceScattering`(post 설정, 기본 켬)은 Bypass만 고른다. 렌더 스레드는 CVar를 읽지 않으므로 32.3절처럼 호스트가 ViewDesc로 넘긴다. 후처리는 view에 profile 머티리얼 픽셀이 있을 때만(장면의 profile 머티리얼 section 수로 판정) 그리고 Deferred view에서만 돈다.
- **조명 분리.** SceneColor는 RGBA16F라 checkerboard 없이 mode 1이다. 공용 함수 `EvaluateDirectLighting`·`DeferredSkyLighting`이 확산(투과 포함)과 반사를 나눠 돌려주게 API를 바꾼다(Forward+는 합만 쓴다). Deferred 조명 pass는 켬 view의 profile·Eye 픽셀에서 알파 = 산란 휘도 × preExposure를 쓰고, 끔 view·다른 모델은 알파 0이다. 켬 view의 해독은 F0(`MakeShadingParameters`)를 실제 base color로 만든 뒤 확산 base color만 1로 둔다. emissive(GBuffer pass)는 알파 0이다.
- **광원 투과 플래그.** Rocks 광원 `transmission`(World/Lights/LightComponentBase.h:197)을 렌더 광원 데이터로 넘기고, profile 투과는 그 플래그 ∧ 그림자 있는 광원일 때만 켠다(Rocks는 정적 그림자가 없다).
- **SSS 그림자 광학 깊이.** RS9a1 SSS 그림자 PCF(32.3절)에 profile 갈래를 더한다: 표본마다 UE `CalculateEncodedOpticalDepth`(NormalScale은 atlas), 과블러 보정 제곱, directional은 min(y, w), point도 profile 갈래는 광학 깊이. atlas는 직접광을 평가하는 모든 pass(Deferred 조명·Forward+·반투명)에 묶는다. 32.1절 "투과 그림자" 행의 point 문장에 단서를 단다.
- **Forward+.** UE desktop forward와 같다: profile 픽셀은 실제 base color로 BxDF(이중 반사·Burley 확산)를 평가하고 화면 공간 산란·profile 투과는 없다. Eye 확산(Transmission 항)은 남는다. mobile 미리 적분 경로는 Rocks에 mobile shading 경로가 없어 차이로 기록한다(GLES도 Forward+ 같은 BxDF).
- **반투명 pass.** atlas를 묶고 실제 base color, 투과 없음(UE와 같다).
- **GLES Deferred.** RN4(32.5절)대로 D가 없으므로 profile 머티리얼은 Forward+ view에서만 그린다.
- **후처리 pass.** UE 구조 그대로: setup(타일 분류) → Burley AFIS 또는 분리형 → 재합성(알파 0), Bypass는 재합성만. 타일 분류·간접 dispatch(Rocks `DispatchIndirect`), mip, 품질 history(velocity 재투영), profile id cache까지 넣는다. profile id cache는 R8_UINT typed UAV load가 없는 장치에서 끄고 그 사실을 Info 로그로 남긴다(UE `IsProfileIdCacheEnabled`와 같은 판정).
- **설정.** 기존 `render.subsurface.` 묶음 아래 32.6.1절 표의 UE 항목마다 하나(`enable`·`scale`·`filter`·`half_res`·`half_res.force_separable`·`quality`(−1 자동 포함)·`sample_set`·`subpixel_threshold`·`burley.quality`·`burley.num_samples_override`·`burley.min_generate_mips_tile_count`·`burley.profile_id_cache`·`burley.bilateral_filter`·`burley.always_update_from_separable`·`profile.sampling_channel`), 품질 묶음(CVarGroup) 값은 UE scalability와 같다.

#### 32.6.3 나눔

| 단계 | 범위 | 완료 기준 |
|---|---|---|
| RS9b1 | profile 에셋(쿠킹·로드·참조)과 UE 업그레이드 이식, 머티리얼 참조 표·instance override·번역의 profile 칸·slab profile 병합(MPQ 해제), 렌더러 profile 표(행 재사용·한도·순서)·기본 행 0·CPU atlas·업로드, GBuffer D 인코딩·해독(opacity 문턱 → DefaultLit) | 단위 시험: 행 0과 시험 profile 둘의 atlas 열 전부가 UE 식을 옮긴 Python 기준 값과 같다(양자화 뒤 bit, 두 표본 채널 설정), 업그레이드 golden, 행 재사용·256 초과·없는 profile 참조 실패, 문턱 경계(0.10 이하·초과), 병합 규칙. 쿠킹: profile을 바꾸면 참조 머티리얼 artifact는 그대로(번호는 실행 때). self-test 장면 I(profile 큐브 둘 + 참조 없는 큐브): D r = 행/255·a = opacity가 CPU 인코딩과 같다 |
| RS9b2 | BxDF 두 경로(이중 반사·energy·Burley 확산), 공용 조명 함수 확산·반사 분리, 조명 분리(알파·preExposure·켬 gate·F0 순서), 광원 `transmission` 연결, profile 투과(atlas 열·광학 깊이 PCF 갈래·굴절·위상 — Deferred만), Bypass 재합성(휘도 분리 식) | CPU golden(BxDF·투과·광학 깊이). 장면 I: Forward+가 CPU BxDF(투과 0)와 2/255 + 2%, Deferred 알파가 CPU 산란 휘도 × preExposure와 허용 안, 끔 view 알파 0, Bypass가 UE 휘도 분리 식 CPU 재구성과 허용 안, 중성 광원 하나·유전체·투과 끔 조건에서만 Bypass ≈ Forward+, 광원 `transmission` 끔이면 투과 0(음성)·켬이면 뒷면 빛 > 0, 반투명 profile 머티리얼이 실제 base color |
| RS9b3 | setup·분리형(가로·세로, half res·full res)·재합성(full·half, `ComputeFullResLerp`), mode 선택(enable·scale·show flag·profile 픽셀 유무)·설정·품질 묶음 | CPU 분리형 합성곱 기준(같은 atlas 커널)과 픽셀 4/255 + 3%, 평평한 고른 조명 판에서 확산 에너지 보존(합 1% 안), Tint 0이면 Bypass와 bit 같음, profile 픽셀 없는 view는 후처리 pass 없음(graph 대조) |
| RS9b4 | Burley AFIS: 타일 분류·간접 dispatch·mip·품질 history·velocity·profile id cache·bilateral | UE 표본열(R2·픽셀·프레임 결정적)을 같은 식으로 옮긴 CPU Burley로 첫 프레임(history 없음)을 픽셀 4/255 + 3%(대조 ≥ 200 픽셀), 타일 수·간접 인자가 CPU 분류와 같다, 정지 장면 16프레임 뒤 프레임 간 최대 차 1/255 이하, profile id cache 켬·끔 결과 bit 같음 |
| RS9b5 | Eye(9): D 배치, `EyeBxDF`, SSS 그림자 density 1 갈래, base color 1·산란 대상, 프로젝트 셰이더 설정 `irisNormal`(UE `r.IrisNormal`) | CPU golden, 장면 I Eye 큐브(두 경로·그림자 갈래), 설정 켬 시험 프로젝트(32.4절 방식) |

- 순서 근거: atlas와 번호가 나머지 전부의 입력이다. BxDF·조명 분리는 후처리 없이(Bypass) 맞는 화면을 먼저 만든다. 분리형은 Burley보다 작고 half res 기본 경로다. Eye는 profile·후처리를 다 쓰고 그림자 갈래가 Eye 확산의 전부라 같은 단계에 둔다(32.2절 RS9c 행에서 옮김).
- 같은 개정(168)에서 고친 다른 문서: 32.1절 "투과 그림자"·"SSS" 행, 32.2절 RS9c 행, 엔진 셰이더 4.23절 파일 표·11장 대응표(`BuildSubsurfaceProfileAtlas.rsf` → CPU atlas), MaterialSystem 06-IR Surface(profile 번호 칸·병합).

#### 32.6.4 리뷰 반영(RS9b 설계 교차검증, 2026-12-10, 개정 168)

- 막음: Forward+는 profile 투과가 없다(UE `USE_TRANSMISSION`은 Deferred 광원 PS에만 — Rocks Forward+에는 SSS 그림자도 없어 두께 0으로 빛이 샌다). Bypass 기준은 UE 휘도 분리 식의 CPU 재구성이고 Forward+ 대조는 중성 광원 하나·유전체·투과 끔 조건에만.
- 중요: 기본 행 0은 사람 피부(업그레이드 + 세 보정), `DistanceScale`·업그레이드 표지와 함수(Rocks는 업그레이드 뒤 값 저장 + 함수 이식), atlas·커널·투과 식 세부(TableMaxA·ScatterRadius·잘라내기 양자화·표본 채널 설정·Range·StepScale·양의 절반), 조명 분리(F0 순서·공용 함수 확산·반사 분리·알파 preExposure·끔 view 알파 0), 켬 조건(enable·Lighting·scale, show flag는 Bypass, profile 픽셀 있는 Deferred view만), 광원 `transmission` 플래그, SSS 그림자 광학 깊이 갈래(point 포함), Eye 그림자 갈래를 RS9b5로, Substrate profile 번호·병합과 profile마다 머티리얼 칸, 다른 문서 정정을 같은 개정에서.
- 사소: UE 줄 번호, 설정 전부(enable·filter·num samples·mips tile count·subpixel·always update·quality −1·표본 채널)와 ViewDesc 전달, profile id cache 장치 판정·로그, 반투명 결정·시험, 재합성 알파 0, 행 재사용·제거 순서·실패, RS9b4 수치 기준(결정적 표본열 CPU 대조).

#### 32.6.5 RS9b1 상세 — profile 에셋·머티리얼 profile 칸·렌더러 표·atlas·GBuffer D

RS9b1은 두 묶음으로 나눈다. RS9b1a는 에셋·머티리얼·번역·쿠킹·상수 평가(렌더러 밖), RS9b1b는 렌더러 표·atlas·D·월드 연결·Sandbox다. 머티리얼 쪽 문서(MaterialSystem 4·6·9·12장)는 RS9b1a 구현 때 이 절을 가리키는 행을 더한다.

**RS9b1a — 에셋·머티리얼 쪽.**

- **값 구조체.** MaterialSchema `SubsurfaceProfileSettings`(ROCKS_STRUCT — 32.6.2절 필드, UE 기본값·편집 범위 메타): `surfaceAlbedo`·`meanFreePathColor`·`meanFreePathDistance`·`worldUnitScale`·`tint`·`boundaryColorBleed`·`implementation`(ROCKS_ENUM `SubsurfaceImplementation` — `Burley` 0 = UE SIH_AFIS, `Separable` 1)·`extinctionScale`·`normalScale`·`distanceScale`·`scatteringDistribution`·`ior`·`roughness0`·`roughness1`·`lobeMix`·`transmissionTintColor`. 에셋과 렌더러 desc가 같은 구조체를 쓴다. 새 타입·필드는 `ids add --type`·`--field`로 등록하고 EditorMetadata(편집 메타 — 범주·범위·표시 이름) 항목을 더한다.
- **Burley·업그레이드 식.** MaterialSchema `SubsurfaceProfileMath.h`: UE `SubsurfaceScattering::BurleyNormalized`(`EN/Classes/Engine/SubsurfaceScatteringMath.h` — 확산·투과 profile, 세 scaling factor, MFP↔DMFP), `MapFallOffColor2SurfaceAlbedoAndDiffuseMeanFreePath`, 업그레이드 두 함수(`UpgradeSeparableToBurley` — 옛 값 구조체 `SubsurfaceProfileLegacySettings`를 받는다, `UpgradeDiffuseMeanFreePathToMeanFreePath`), 기본 행 0 값 `DefaultSkinSubsurfaceProfile()`(UE 생성자 기본값 → 업그레이드 → 세 보정). 정밀도는 UE와 같게 둔다: `FVector`(double)를 거치는 곳(scaling factor 묶음·MFP↔DMFP 나눗셈·커널 합)은 double, 나머지는 float.
- **에셋.** Material 모듈 `SubsurfaceProfile`(ROCKS_CLASS, `Asset` — ParameterCollection과 같은 자리): `ROCKS_PROPERTY(Edit, Category = "Subsurface Profile", FlattenStruct) material::SubsurfaceProfileSettings settings`. 쿠킹 데이터는 settings 그대로다(atlas는 렌더러가 만든다). 에셋 타입 등록·쿠킹 처리기(리플렉션 그대로 쓰는 단순 에셋 경로)·AssetBrowser 아이콘 표를 더한다.
- **참조 역할·필드.**
  - `MaterialAssetReferenceRole::SubsurfaceProfile`(7 — Hard, 대상 클래스 `SubsurfaceProfile`)을 더하고, 노드 넷(`SurfaceSlab`·`SurfaceEye`·`SurfaceFromShadingModel`·`SurfaceFromAttributes`)의 `subsurfaceProfile` 속성을 그 역할의 에셋 참조로 선언한다(TODO 제거, 기대 클래스 검사).
  - `MaterialBase::subsurfaceProfiles`를 `ObjectRefArray<SubsurfaceProfile>`(Hard)로 바꾼다. 참조 동기화(`SyncMaterialReferences`·`HandlesOf`·`MaterialReferencesInSync`)는 텍스처·컬렉션 선례대로 (역할, AssetId) 정렬·중복 제거로 채운다. Build 의존 hook의 Hard 역할 건너뛰기 목록(`Material/Private/MaterialAssetHooks.cpp:110`)에 넣는다.
  - 레이어 override 인스턴스는 `MaterialInstance::layerSubsurfaceProfiles`(`layerTextures` 선례 — 루트 표와 조상 레이어 표에 없는 것)를 갖고, `ResolveMaterialReferenceTables`·`SyncMaterialInstanceReferences`·`MaterialInstanceReferencesInSync`가 profile 표를 같은 번호 공간 규칙(루트 표 뒤에 사슬 순)으로 다룬다. UE는 이 경우 이름이 맞지 않아 기본값 1.0(행 255)이 되는데, Rocks는 제대로 번호를 준다(차이).
  - override는 다른 override 선례(`overridePhysicalMaterial`)처럼 `MaterialInstance::overrideSubsurfaceProfile`(InlineToggle bool)과 `subsurfaceProfileOverride`(`ObjectRef<SubsurfaceProfile>`)다. 사슬 풀기는 UE `MaterialInstance.cpp:5357–5366`과 같다: 자기부터 부모 쪽으로 처음 토글이 켜진 인스턴스의 값(null이면 override 없음 — 사슬을 끊는다), 없으면 override 없음.
  - 번역 키(`MaterialTranslationKey`)에는 역할 이름과 Guid만 들어가고 profile 내용은 들어가지 않는다.
- **IR·번역.**
  - 새 `SlabValue::SubsurfaceProfileId`(26, `SlabValueCount` 27 — `SurfaceSlab.h`)를 더한다. 값은 IR 연산 `SubsurfaceProfileId(AssetId)` — 노드 profile의 AssetId, 없으면 null Guid(기본)다. 번역은 AssetId만 안다(번호는 쿠킹이 매긴다).
  - `ProfilePending`의 SubsurfaceProfile 갈래(Slab·Eye·FromShadingModel·FromAttributes 호출)는 Pending을 내지 않고 profile을 읽어 표면 기록에 넣은 뒤 lowering을 이어 가는 함수로 바꾼다. `MaterialPrerequisite::SubsurfaceProfile`은 표에서 뺀다(MPQ 해제 — SpecularProfile 갈래는 그대로).
  - 병합(06-IR Surface 개정 93): Horizontal은 `safeMix`(UE `ForegroundLightingMixFactor = saturate(HorizontalMixValue)` — coverage를 섞은 무게가 아니다, `Substrate.ush:2886–2887, 2944–2952`) > 0.5인 쪽, 한쪽만 Profile이면 그쪽, Add는 A 우선. Vertical은 SSS 종류를 min(Base, Diffusion)으로 낮춰 profile을 끈다(`Substrate.ush:3183` 부근 — 결과는 SubsurfaceProfile 모델이 아니다). Select는 slab 칸 전체를 고르므로 번호도 따라간다(`SelectSlab`). 결과는 `SurfaceAttributes.subsurfaceProfile`(float — 행/255)로 나간다(생성 원문 MaterialSourceWriter의 표면 칸).
  - 문턱은 두 곳이다: exporter `ExportProfileThreshold`(slab → 고전 칸 변환 — UE Substrate export)와 셰이더 `ApplyShadingModelSurfaceRules`(고전 칸을 직접 쓰는 머티리얼·픽셀별 shading model 입력·Eye — UE `SetGBufferForShadingModel`, forward도 거친다).
- **상수 연산.**
  - `MaterialConstantOp::SubsurfaceProfile`(새 값, `LastMaterialConstantOp` 갱신 — leaf, 피연산자 0, Float 성분 1). 즉시값 [MaterialConstantTableImmediate]는 profile 표 번호 또는 `DefaultSubsurfaceProfileReference`(이름 있는 상수 — 머티리얼에 profile이 하나도 없음)다.
  - 쿠킹 처리기(`MaterialCookProcessor`의 `ReferenceIndex` 선례)가 AssetId를 artifact 주인 번호 공간의 profile 번호로 바꾼다. 필드에 없으면 컬렉션처럼 "not in the field" 쿠킹 오류다. 기본(null Guid)은 번역이 만난 순서의 첫 profile 번호로 바꾼다(UE 기본 파라미터 = override, 없으면 `SubsurfaceProfiles[0]` — 번역에서 처음 만난 것, `Material.cpp:479–485, 5962`). profile이 없으면 `DefaultSubsurfaceProfileReference`다.
  - 검증(`ValidateMaterialArtifact`·`MaterialArtifactTables`·`ValidateCookedMaterial`)은 번호 < profile 표 수 또는 기본 상수를 본다(손상은 CorruptData). `MaterialConstantProgramVersion`을 올린다(번역 키에 들어간다 — TestContent 재쿠킹).
  - `MaterialConstantInputs`에 `Span<const uint32> subsurfaceProfileRows`(artifact 주인 번호 공간 순 행)와 `uint32 defaultSubsurfaceProfileRow`를 더한다. 평가 값은 행/255(UE `GetSubsurfaceProfileId`)다. 행 결정(override·기본)은 입력을 만드는 쪽이 한다. 번호가 표 밖이면 평가 실패다(UI 머티리얼 표처럼 profile 입력을 주지 않는 쪽이 이 연산을 만나면 실패로 크게 알린다). 상수 접기(9.4절)는 이 연산을 접지 않는다.
- **시험(RS9b1a).**
  - MaterialSchema: 업그레이드·기본 행 0·Burley 함수 golden(UE C++ 식을 독립으로 옮긴 Python 계산 값 — 상대 1e-6), 설정 구조체 기본값이 UE 기본값.
  - Material: 에셋 저장·로드 왕복, 기대 클래스 거부, override 사슬(부모 override 상속, 자식 토글 켬 + null이 끊음).
  - MaterialCompiler: slab 번호·병합(coverage가 다른 두 slab으로 `safeMix` 0.49·0.51, 한쪽만, Add, Vertical 꺼짐, Select 따라감), profile 없는 노드는 기본, 생성 원문 칸.
  - MaterialCook: 참조 동기화 정렬·중복, 노드 profile이 필드에 없음 → 쿠킹 오류, 기본 = 번역 순서 첫 profile, 레이어 override 인스턴스의 새 profile 번호. profile 내용을 바꾸면 머티리얼 cookKey는 바뀌고(Hard 간선) 번역 키·artifact byte·셰이더 job 키는 같다.
  - MaterialRuntime·Schema: 연산 평가, 범위 밖 번호·profile 입력 없음 → 평가 실패, 형태 오류(피연산자·성분) → CorruptData, 접지 않음.

**RS9b1b — 렌더러·월드 쪽.**

- **desc·변경.** RenderData `RenderSubsurfaceProfileDesc`(`SubsurfaceProfileSettings`)·`RenderSubsurfaceProfileId`, `SceneChangeList`의 `subsurfaceProfileAdds`·`subsurfaceProfileUpdates`·`subsurfaceProfileRemoves`(머티리얼 변경과 같은 자리 — 렌더러 전역 표). `RenderMaterialDesc`에 `subsurfaceProfiles`(artifact 주인 번호 공간 순 id)·`subsurfaceProfileCount`(검증 표 크기)·`subsurfaceProfileOverride`(무효 id = 없음)를, `RenderMaterialUpdate`에 같은 둘을 더한다(빈 span은 "새 값", 수는 추가 때와 같다 — 기존 규칙).
- **적용·실패.** profile 추가·갱신은 `AddAndUpdateMaterials` 앞, profile 제거는 `RemoveMaterials` 뒤에 적용하고, 할당은 Reserve 단계(22.3절 개정 23)에 넣어 실패 때 packet 전체가 바뀌지 않는다. 실패 처리는 기존 규칙(Error 로그, `materialContractViolations_`, 그 change 무시): 한도 초과·같은 id 두 번 추가·없는 id 갱신은 그 profile change, 없는 profile을 가리키는 머티리얼은 그 머티리얼 Add·Update 실패다. 머티리얼이 참조 중인 profile 제거는 머티리얼 선례대로 사용자 수로 `Busy` 거부다(행 재사용이 다른 profile을 조용히 가리키지 않게).
- **표.** Renderer `RenderSubsurfaceProfileTable`: 행 0은 `DefaultSkinSubsurfaceProfile()`(제거 불가), 추가는 빈 행(1부터) 재사용 → 끝, 최대 `MaxSubsurfaceProfiles` 256. 머티리얼 상수 입력: override가 있으면 모든 칸과 기본 = override 행, 아니면 칸마다 그 행이고 기본 = 쿠킹이 정한 첫 profile 칸(없으면 0) — UE `Material.cpp:473–505`, `MaterialInstance.cpp:301–337`.
- **atlas.** Renderer `SubsurfaceProfileAtlas.cpp`: `BuildSubsurfaceProfileRow(settings, samplingChannel, format, out uint16[66 × 4])` — 32.6.1절 행 계산(UE `CreateTexture` 순서, bias·`(uint16)(C × 65535.996)` 잘라내기·TableMaxA·ScatterRadius)과 커널·투과. 텍스처는 폭 66 × max(행 수, 64). 형식은 `RGBA16Unorm`이 표본·선형 필터 가능하면 그것(투과 열은 bilinear로 읽는다 — `TransmissionCommon.ush:50`), 아니면 `RGBA16Float`에 UE 순서(`(uint16)(C × 65535.996)` → float32 × 1/65535 → half RTNE, `SubsurfaceProfile.cpp:633–643`)이고 Info 로그를 한 번 남긴다. [0, 1] 밖 값은 자르고 그 행에 Warning을 남긴다(UE는 정의 안 된 변환 — 차이, 32.6.10절). profile 갱신은 그 행만 다시 계산하고 텍스처는 통째로 다시 올린다(32.6.10절 — UE도 텍스처 전체를 다시 만든다). `render.subsurface.profile.sampling_channel`(0·1, 기본 1) 변경은 모든 행을 다시 계산한다. view에는 아직 묶지 않는다(RS9b2).
- **GBuffer D·조명.** `SHADINGMODEL_SUBSURFACE_PROFILE`을 HLSL `SHADINGMODEL_CUSTOM_DATA_MASK`·`IsShadingModelSupported`와 C++ `GBufferCustomDataShadingModels`·`RendererSupportedShadingModels`(static_assert 대조)에 더한다. D rgb = (subsurfaceProfile, 0, 0), a = opacity, 해독은 `surface.subsurfaceProfile`·`opacity`로 되돌린다. 조명은 RS9b2 전까지 직접광·sky 갈래에서 DefaultLit 식이다(검게 나오지 않는다). CPU `GBufferEncoding`도 같다.
- **월드 연결.** WorldIntegration `MaterialRenderCache`(`Private/Materials/MaterialRenderCache.cpp:225–285`)가 머티리얼 desc에 profile id 표(artifact 주인 번호 공간)와 override 사슬 결과를 넣고, profile 에셋을 렌더러에 등록·해제한다(텍스처 사용자 수 선례 — 마지막 사용자가 사라지면 제거 change).
- **Sandbox.** TestContent에 profile 에셋 둘(UE 기본값 하나, 색·거리·Separable·이중 반사를 바꾼 하나)과 머티리얼 넷(profile A, profile B, profile 없음, opacity 0.05인 profile A — 문턱). 호스트는 월드 경로와 같은 규칙으로 등록한다. 장면 I(장면 G 틀 — 큐브 넷): D r = 행/255(A·B는 등록 행, 없음은 0), a = opacity가 CPU 인코딩과 bit, 문턱 큐브는 DefaultLit bit·D 0, 네 큐브 직접광·sky가 DefaultLit CPU 참조와 허용 안(32.3절 허용). atlas readback이 CPU `BuildSubsurfaceProfileRow`(그 장치 형식 갈래)와 bit.
- **시험(RS9b1b).**
  - Renderer 단위: 행 0·시험 profile 둘의 atlas 행이 golden(UE 식을 옮긴 Python 계산 값, 두 표본 채널)과 양자화 값 ±1 LSB(경계 아닌 칸은 bit — libm·CPU마다 1 ulp가 잘라낸 값을 바꿀 수 있다), Unorm·Float 두 갈래를 장치와 무관하게.
  - 표: 행 재사용 뒤 상수 값, 256 초과, 같은 id 두 번, 없는 profile 참조, 참조 중인 profile 제거 `Busy`, Reserve 실패 원자성, override·기본 행 결정, profile 갱신은 그 행만·표본 채널 변경은 전체.
  - GBuffer: 문턱 경계(0.10·0.1001) CPU 왕복.

#### 32.6.6 리뷰 반영(RS9b1 상세 교차검증, 2026-12-10, 개정 169)

- 막음: 번역은 AssetId만 알고 번호는 쿠킹 처리기가 매긴다(`ReferenceIndex` 선례 — 필드에 없으면 쿠킹 오류), 새 `SlabValue`와 Pending 대신 계속 lowering, 참조 역할 `SubsurfaceProfile`·노드 속성 참조 선언·Hard 건너뛰기 목록, RS9b2 전 조명이 0이 되지 않게 셰이더·C++ 지원 집합에 5(DefaultLit 갈래) + 장면 I 단언.
- 중요: 참조 표 정렬은 선례대로·기본은 번역 순서 첫 profile, 레이어 override 인스턴스 `layerSubsurfaceProfiles`, override InlineToggle + 사슬 풀기, 월드 `MaterialRenderCache` 연결·profile 수명, 참조 중 profile 제거 `Busy`, `SceneChangeList` 자리·적용 순서·Reserve 원자성·실패 규칙, Horizontal 무게는 `safeMix`(Vertical 꺼짐·Select 따라감), cookKey는 바뀌고 번역 키·artifact·job 키는 같음·`MaterialConstantProgramVersion` 올림, atlas golden ±1 LSB.
- 사소: 새 연산 형태(leaf·피연산자 0·`LastMaterialConstantOp`), 기본 즉시값 이름 상수, 검증 표 크기 전달, Update 빈 span 규칙, 문턱 두 곳의 이유, Float 갈래 양자화 순서·[0, 1] 자름·필터 판정·두 갈래 CPU 시험, 에셋 메타·stable id·타입 등록.

#### 32.6.7 구현 기록(RS9b1a — 에셋·머티리얼·번역·쿠킹·상수 평가, 2026-12-10, 개정 170)

- **에셋.** `SubsurfaceProfile`(Material 모듈 — `settings : SubsurfaceProfileSettings`, UE 기본값), `MaterialBase::subsurfaceProfiles : ObjectRefArray<SubsurfaceProfile>`(Hard — Material만 채운다), `MaterialInstance::layerSubsurfaceProfiles`(레이어 override 인스턴스)와 `overrideSubsurfaceProfile`(`InlineToggle`)·`subsurfaceProfileOverride`(`EnableIf`), `ResolveMaterialSubsurfaceProfileOverride`(자기부터 부모 쪽 처음 켜진 인스턴스의 값 — 켜졌는데 null이면 끊음, 고리 CorruptData). 참조 번호 공간은 `MaterialReferenceTables`(`textures`·`collections`·`subsurfaceProfiles`) 하나로 묶었고 `ResolveMaterialReferenceTables(registry, access, owner, out)`이 세 표를 함께 푼다(렌더러·UI 머티리얼 표·인스턴스 해석이 이 모양을 쓴다).
- **번역.** IR `SubsurfaceProfile`(98 — Float 스칼라, Uniform, 즉시값 [0]·[1] = asset id, null = 머티리얼 기본). 빈 노드 profile은 값이 없다: Slab은 Profile이 되지 않고(UE `bSSSProfilePlugged`), 고전 preset·Eye의 기본 칸은 `TranslateSurface`가 결과 shading model 집합에 SubsurfaceProfile·Eye가 닿을 때만 채운다 — profile을 읽지 않는 머티리얼에는 상수 칸이 생기지 않는다. 연산 아래 고전 preset은 `LegacyModelSlab`이 기본 칸을 쓴다. 병합: Horizontal은 `safeMix` > `HorizontalProfileMixThreshold`(0.5), 한쪽만 Profile이면 그쪽, Add는 A 우선, Vertical은 0(꺼짐), Select는 slab 칸 전체를 따른다. 생성 원문 칸 `s.subsurfaceProfile`, `SurfaceAttributes.subsurfaceProfile`(float).
- **UE와 맞춘 차이(구현 중 발견).** profile만 꽂히고 SSSMFP가 연결되지 않은 slab은 UE `HasSSS`(`MaterialExpressionSubstrate.cpp:1252–1255` — profile 또는 MFP 연결)처럼 SSS가 있다: SSS 종류는 그대로, MFP만 0이고 접을 때 RadiusScale > 0이면 Profile이다. 이전 Rocks는 MFP 미연결이면 종류를 None으로 내려 profile을 버렸다.
- **쿠킹.** 원본 방문이 `SubsurfaceProfile` 역할의 대상 클래스를 확인한다(아니면 표에 넣지 않는다). 동기화·대조는 세 표 공통 코드(`ReferenceTable`·`SyncField`)다. 처리기는 단계마다 주인 번호를 상수 명령 즉시값 [3]에 넣는다(null → 단계 순서 첫 profile, 없으면 `DefaultSubsurfaceProfileReference` — uint32 최댓값이라 `NoMaterialReference`와 같은 값이므로 profile 번호에는 "있음" 검사를 하지 않는다). 표에 없으면 Error 로그와 InvalidArgument. artifact 빌드는 profile 단계 수 = 링크 수를 본다.
- **상수 평가.** `MaterialConstantInputs`의 `subsurfaceProfileRows`·`defaultSubsurfaceProfileRow`, 값 = 행/255. 렌더러 머티리얼 표와 UI 머티리얼 표는 지금 profile 표 크기 0을 넘긴다(`TODO(RS9b1b)` — 렌더러 profile 표가 들어오면 실제 값).
- **남긴 것.** UnrealExchange는 profile 속성을 여전히 `UnsupportedSetting`으로 버린다(profile 에셋 교환이 없다 — UnrealExchange 8.8절 4번). UE Slab의 `HasSSSProfile` → `SecondRoughnessOrSimpleClearCoat` 기능 표지(profile 이중 specular)는 RS9b2 BxDF 몫이다.
- **시험.** `MaterialSurfaceBsdf_SubsurfaceProfiles`·`_HorizontalProfileChoice`·`_HorizontalProfileSafeMix`(coverage가 다른 두 slab, 0.49·0.51)·`_ProfileOperators`(Add·Vertical·Select), `MaterialSurface_ClassicSubsurfaceProfile`, `MaterialRuntime_EvaluatesSubsurfaceProfileRows`·`_RejectsCorruptPrograms`(형태), `MaterialCook_ProcessorSubsurfaceProfiles`·`_ProcessorDefaultSubsurfaceProfile`·`_ProcessorSubsurfaceProfileOrder`(정렬·중복)·`_ProcessorDefaultIsFirstProfile`·`_ProcessorRejectsWrongProfileClass`·`_ProcessorProfileContentKeepsArtifact`, `Material_SubsurfaceProfileRoundTrip`(Hard 의존)·`_SubsurfaceProfileOverrideChain`, `MaterialInstance_ResolvesStaticPermutationOwner`(레이어 profile 번호), `SubsurfaceProfileMath_*`.

#### 32.6.8 구현 기록(RS9b1b1 — profile 변경·렌더러 표·머티리얼 행, 2026-12-10, 개정 171)

RS9b1b는 넷으로 나눈다: RS9b1b1(desc·변경·profile 표·머티리얼 상수 행), RS9b1b2(atlas — golden ±1 LSB, Unorm·Float 갈래, 표본 채널 CVar), RS9b1b3(GBuffer D·지원 집합·문턱), RS9b1b4(월드 `MaterialRenderCache` 연결·Sandbox 장면 I).

- **desc·변경.** RenderData `RenderSubsurfaceProfileId`(`RenderIds.h` — 다른 렌더 id와 같은 `SlotHandle`), `RenderSubsurfaceProfileDesc`(`settings` 포인터 — packet 수명 동안 빌린다)·`RenderSubsurfaceProfileAdd`·`RenderSubsurfaceProfileUpdate`(`RenderSubsurfaceProfileDesc.h`), `SceneChangeList`의 `subsurfaceProfileAdds`·`subsurfaceProfileUpdates`·`subsurfaceProfileRemoves`. `RenderMaterialDesc`에 `subsurfaceProfiles`·`subsurfaceProfileCount`·`subsurfaceProfileOverride`, `RenderMaterialUpdate`에 `subsurfaceProfiles`·`subsurfaceProfileOverride`.
- **표.** Renderer `RenderSubsurfaceProfileTable`(`MaxSubsurfaceProfiles` 256, `DefaultSubsurfaceProfileRow` 0): 행 0은 `DefaultSkinSubsurfaceProfile()`이고 id가 없다. 추가는 빈 행(1부터)을 다시 쓰고 없으면 끝에 붙인다. 행이 다 차면 `CapacityExceeded`. id 규칙은 머티리얼 표와 같다(null·범위 밖 `InvalidArgument`, 살아 있는 id `AlreadyExists`, 세대 불일치 `StaleHandle`, settings 없음 `InvalidArgument`). 사용자 수가 0이 아니면 제거는 `Busy`다. 지운 행은 기본 값으로 비운다. `ChangedRows`는 추가·갱신·제거된 행(처음엔 행 0)이며 RS9b1b2 atlas가 이 행만 다시 올린다. `Reserve`는 packet의 추가 수만큼 행·id 용량을 먼저 잡는다.
- **머티리얼 행.** `RenderMaterialTable::SetSubsurfaceProfiles`가 profile 표를 건다(렌더러는 생성자에서 건다, UI 머티리얼 표는 걸지 않는다). Add·Update는 수가 `subsurfaceProfileCount`와 다르면 `InvalidArgument`, 죽은 profile·override(또는 표가 없는데 profile을 가리킴)는 `NotFound`다. 새 profile 사용자를 먼저 잡고 옛 것을 놓는다(같은 profile이 사용자 0을 거치지 않는다). Update는 텍스처를 바꾸기 전에 profile 표 용량을 잡아 중간 실패가 없다. Remove는 사용자를 놓는다. 평가는 `ValidateCookedMaterial`에 실제 profile 수를 주고, 상수 입력 행은 override가 있으면 모든 칸과 기본이 override 행, 아니면 칸마다 그 profile 행이고 기본은 행 0이다(쿠킹이 null 기본을 첫 profile 칸으로 이미 바꿨으므로 기본 표지는 profile 없는 머티리얼뿐이다). profile 갱신은 행 값을 바꾸지 않으므로 머티리얼을 다시 평가하지 않는다.
- **적용 순서·실패.** `ApplyFrame`은 profile `Reserve`를 머티리얼 `Reserve` 뒤에 한다(실패 때 packet 전체가 바뀌지 않는다). 순서는 profile 추가·갱신 → 머티리얼 추가·갱신 → … → 머티리얼 제거 → profile 제거다. `OutOfMemory`는 packet 실패로 돌려주고, 그 밖의 profile change 실패(같은 id 두 번, 없는 id 갱신, 쓰는 중 제거 `Busy`, 한도)는 Error 로그와 `materialContractViolations_` 하나씩이며 그 change만 무시한다. 없는 profile을 가리키는 머티리얼은 기존 머티리얼 실패 규칙이다.
- **시험.** `RenderSubsurfaceProfile_RowsReuseAndLimit`(기본 행·재사용·바뀐 행·id 규칙·256 한도·한도 뒤 빈 행 재사용), `_MaterialRowsAndOverride`(상수 = 행/255, override·기본 행, 수 불일치·없는 profile·override, `Busy`, 재사용 행을 새 id로 갱신, 제거 때 사용자 놓음), `_TableWithoutProfiles`(UI 표), `_RendererApplyOrder`(같은 packet 추가→머티리얼, 머티리얼 제거→profile 제거, 실패 change 수). 시험 머티리얼(`RendererTestMaterials.h`)은 `subsurfaceProfiles`(0–3) 옵션으로 칸마다 profile 상수 연산과 기본 연산을 둔 artifact를 만든다.
- **리뷰 반영(개정 172).**
  - 지운 행은 기본 사람 피부(행 0)가 아니라 설정 구조체 기본값이다(UE `RemoveProfile`의 `Settings.Invalidate()` — 생성자 값을 atlas가 행마다 업그레이드하므로 Rocks 기본값과 같은 행, `SubsurfaceProfile.cpp:235, 525`).
  - 머티리얼 Add도 profile 표 용량을 텍스처 복사 전에 잡는다(Update와 같은 순서).
  - `SceneChangeList`의 `subsurfaceProfileRemoves`를 `materialRemoves` 뒤로 옮겨 "멤버 순서 = 적용 순서"를 지킨다.
  - `ApplyFrame` 계약 주석에 부분 적용 예외를 더했다: 머티리얼별 배열 할당 실패면 앞서 적용한 profile 추가·갱신이 남는다.
  - 256 한도를 넘은 profile은 추가되지 않으므로, 그 profile을 가리키는 머티리얼도 추가되지 않는다(`NotFound` — 계약 위반 둘). UE는 상한 검사가 `check`뿐이라 잘못된 번호가 된다. Rocks는 크게 알리는 쪽이다.
  - 시험을 더했다. `_OverrideOnlyMaterial`은 profile 칸 0과 기본 칸, override 행을 본다(UE `MaterialInstance.cpp:309–315`). `_AllocationFailures`는 표 생성자, 추가 Reserve, 머티리얼 Add·Update의 실패 시도를 하나씩 보고, 살아 있는 수·행·바뀐 행·사용자 수가 그대로인지 확인한다. 같은 집합 갱신과 실패한 갱신 뒤의 사용자 수도 본다.

#### 32.6.9 구현 기록(RS9b1b2a — CPU atlas 행, 2026-12-10, 개정 173)

RS9b1b2는 둘로 나눈다: RS9b1b2a(CPU 행 계산·golden), RS9b1b2b(GPU 텍스처·형식 판정·바뀐 행 업로드·표본 채널 설정).

- **공유 배치.** `Engine/Shaders/Shared/SubsurfaceProfileLayout.h`: 열 번호(Tint·albedo·DMFP·투과·경계 번짐·이중 반사·커널 셋·투과 profile), 폭 66·최소 64행, 구현 표지, 인코딩 배율(UE `ENC_*` — float 식 그대로라 bit 같다), 커널 분모. HLSL 해독(RS9b2)과 CPU가 같은 값을 쓴다. UE는 C++와 셰이더에 따로 정의한다(`SubsurfaceProfile.cpp:368` TODO).
- **행 계산.** Renderer `BuildSubsurfaceProfileRow(settings, channel, encoding, out)`(`SubsurfaceProfileAtlas.h`)은 UE `CreateTexture` 순서 그대로다: 색 bias 자름, DMFP(mm), 표본 채널 a, DMFP 인코딩 상한 자름, 커널 셋(`ComputeMirroredBSSSKernel`), 투과 profile(`ComputeTransmissionProfileBurley`), 커널 a 배율, `(uint16)(값 × 65535.996)`이다. 정밀도도 UE를 따른다: 커널 가중 곱·합·정규화와 투과 단위 역수는 double, 나머지는 float. Burley 함수는 RS9b1a의 MaterialSchema 식을 쓴다. Float16 갈래는 같은 uint16 × 1/65535의 half(RTNE)다. UE와 다른 점은 양자화 전 [0, 1] 자름이다(UE는 범위 밖이면 정의 안 된 변환). 이 자름은 UE 설정 범위 안에서도 일어난다(32.6.10절 — 커널 a 포화).
- **golden.** `Renderer/Tests/SubsurfaceProfileAtlasGolden.h`는 UE 식을 독립으로 옮긴 Python(`Tools/SubsurfaceProfileGolden/` — `ue_subsurface.py`·`make_atlas_golden.py`, numpy float32·float64)이 만든 생성 파일이다. 행 0, Scaled(Separable·world 단위 0.5·이중 반사), Wide(G DMFP가 500 mm 상한에서 잘리고 MFP 최대 채널 R과 DMFP 최대 채널 G가 다르다)를 두 표본 채널로 담는다. 양자화 경계 가까운 칸(배율 값과 정수의 거리 < 값 × 1e-6 + 1e-6, 정확한 0·1은 제외) 목록도 함께 둔다.
- **시험.** `SubsurfaceProfileAtlas_GoldenRows`(경계 칸 ±1, 나머지 bit — 첫 실행에서 전부 일치), `_SamplingChannel`(a 두 칸만 다름, Wide DMFP a 65535), `_Float16Path`(numpy float16 확인 칸 + 칸마다 Unorm 변환), `_ClampsOutOfRange`(1 초과·음수 자름, 투과 마지막 칸 0), `_RejectsWrongSize`.

#### 32.6.10 구현 기록(RS9b1b2b — atlas GPU 텍스처·형식·표본 채널, RS9b1b2a 리뷰 반영, 2026-12-10, 개정 174)

- **설계 정정(32.6.5절).** "바뀐 행만 올린다"를 "바뀐 행만 다시 계산하고 텍스처는 통째로 다시 올린다"로 바꿨다. 렌더 그래프는 import 자원에 부분 업로드를 두지 않고(Sampled 그래프 텍스처는 mip 전체 업로드만), UE도 profile이 바뀌면 `FSubsurfaceProfileTexture`가 텍스처 전체를 다시 만든다. 크기는 66 × 64 × 8 byte(33 KB)라 profile 변경 때만 올리면 비용이 작다.
- **CPU 값.** Renderer `SubsurfaceProfileAtlasCache`(`SubsurfaceProfileAtlasCache.h`): `Update(table, channel, encoding)`이 profile 표의 `ChangedRows`만 다시 계산하고 표의 바뀐 행을 비운다. 처음, 표본 채널·인코딩이 바뀔 때, 높이(max(행 수, 64))가 바뀔 때는 새 배열에 모든 행을 계산한 뒤 바꾼다(표 밖 행은 0). 값이 바뀌면 `Revision`이 오르고, 바뀐 것이 없으면 그대로다. 표가 준비되지 않았으면 `NotReady`, 할당 실패는 `OutOfMemory`이고 둘 다 값·높이·revision·표의 바뀐 행을 바꾸지 않는다.
- **형식.** `SubsurfaceProfileAtlasFormat(RGBA16Unorm 능력)`: 표본·선형 필터가 되면 `RGBA16Unorm`, 아니면 `RGBA16Float`. `SubsurfaceAtlasEncodingFor(format)`이 값 인코딩을 준다. RendererGpu는 처음 준비할 때 한 번 고르고, Float이면 Info 로그를 남긴다. 장치를 닫으면 다시 고른다.
- **GPU 텍스처.** 값은 렌더러 전역이고 텍스처는 장면마다 하나다(`SceneBuffers::subsurfaceAtlas`·높이·올린 revision). 한 프레임 그래프에 장면이 여럿이어서, 전역 텍스처 하나를 두면 같은 그래프 안에서 export한 handle과 import할 handle을 구분해야 하기 때문이다. `RendererGpu::PrepareSubsurfaceProfileAtlas`(`RendererSubsurfaceAtlas.cpp` — sky light 준비 뒤)는 다음 순서로 일한다.
  - 캐시를 갱신한다. 실패하면 Error 로그를 한 번 남기고(성공하면 다시 알린다) 옛 값을 쓴다.
  - 장면 텍스처가 없거나, revision이 다르거나, handle이 Failed이면 `CreateTexture`(66 × 높이, Sampled, `SubsurfaceProfileAtlas`)·`UploadTexture`·`ExportTexture`를 한다. 옛 handle은 retired로 보내는데, 그 자리는 export 전에 잡는다.
  - 장면을 지우면 handle을 retired로 보낸다.
  - `LatestSubsurfaceProfileAtlas(scene)`(handle·높이·형식)는 readback용이다(RS9b1b4 장면 I). view에는 RS9b2부터 묶는다.
- **표본 채널.** 렌더 lane은 설정을 읽지 않는다(32.6.2절). 그래서 호스트가 게임 lane에서 `SubsurfaceSamplingChannelSetting()`(설정 `render.subsurface.profile.sampling_channel`, 실행 중 변경, 0·1, 기본 1)을 읽어 lane packet에 싣는다(Sandbox `ScreenPacket::subsurfaceSamplingChannel`). 렌더 lane은 `Record` 전에 `RendererLaneScenes::SetSubsurfaceSamplingChannel`로 넘긴다(→ `Renderer::SetSubsurfaceSamplingChannel`). 채널이 바뀌면 다음 Update가 모든 행을 다시 계산한다. 호스트는 다른 렌더 설정처럼 게임 월드 장면이 있을 때만 읽는다(장면 없는 화면 시험은 CVar snapshot이 없어 읽으면 Fatal이다).
- **검증에서 고친 것.**
  - Sandbox `--renderer-self-test`의 `RendererGpu::Close` 반환 수에 장면마다 atlas 하나를 더했다.
  - 엔진 셰이더 probe `SurfaceShading.RoughnessModel`의 지원 표지 기대값이 RS9a1(Subsurface 지원) 전 그대로였다. 0–3 중 PreintegratedSkin만 지원하지 않는다로 고쳤다.
  - TestContent 쿠킹은 ShaderSystem 16.1절 SSD101(개정 80 — GLES 결합 sampler)이 있어야 게시된다.
- **RS9b1b2a 리뷰 반영.**
  - `BuildSubsurfaceProfileRow`는 `Result<uint32>`로, 양자화 전에 [0, 1] 밖이라 자른 값 수를 돌려준다. NaN은 0으로 자르고 센다. 예전에는 `math::Clamp`가 NaN을 그대로 넘겨 uint16 변환이 정의되지 않았다(MFP 거리 0이면 커널 정규화가 0/0이다).
  - 캐시는 자른 값이 있는 행마다 Warning을 남긴다. 행을 다시 계산할 때만 남기므로 프레임마다 반복되지 않는다.
  - 자름은 UE 설정 범위 안에서도 일어난다. 커널 a 열은 위치 × 1/3 × 반지름 / 1024이고, 반지름은 최대 DMFP(cm) × world 단위 배율 × 10이다. 그래서 최대 DMFP(cm) × world 단위 배율이 51.2를 넘으면 1을 넘는다(예: MFP 50 cm, albedo 0.95, world 단위 배율 1.1). UE는 x64에서 16 bit로 감긴 값이 되고 Rocks는 65535로 포화한다.
  - 헤더 주석과 32.6.9절의 "정상 범위에서는 같은 값"·"다른 점은 하나"를 고쳤다.
  - 나머지 지적은 개정 175에서 반영했다(아래 "RS9b1b2a 리뷰 남은 것").
- **시험.**
  - `SubsurfaceProfileAtlasCache_FirstUpdateBuildsAllRows`(64행, 표 밖 0, 바뀐 행 비움)
  - `_RebuildsOnlyChangedRows`(추가·갱신·제거한 행만, 바뀐 것이 없으면 revision 그대로, 지운 행은 설정 기본값)
  - `_ChannelOrEncodingRebuildsAll`
  - `_GrowsPastMinimumRows`(65행)
  - `_FailuresChangeNothing`(준비 안 된 표 `NotReady`, 첫 할당과 높이를 키우는 할당 실패 뒤 그대로, 다시 하면 성공)
  - `_FormatFollowsDeviceCaps`
  - `SubsurfaceProfileAtlas_KernelRadiusSaturates`(UE 범위 안 커널 a 포화와 자른 수, 배율을 줄이면 0)
  - `_NaNBecomesZero`(MFP 거리 0)
  - `_ClampsOutOfRange`(자른 수 4 — 거칠기 열은 UE도 자르므로 세지 않는다)
  - `_GoldenRows`는 golden profile의 자른 수가 0인지도 본다.
- **RS9b1b2a 리뷰 남은 것(개정 175).**
  - golden 생성기를 저장소 `Tools/SubsurfaceProfileGolden/`로 옮겼다: UE 식 이식 `ue_subsurface.py`(진입점 없음), 머티리얼 식 시험 값 `make_math_golden.py`(C++ float 리터럴 출력), atlas golden 헤더 `make_atlas_golden.py`(인자 없이 헤더를 다시 쓰고 `explore`는 요약만). `Tools/NvttGolden`·`Tools/TextureProcessingProbe`와 같은 자리다.
  - 생성기의 업그레이드도 `FLinearColor / float`를 float 역수 곱으로 한다(UE `Color.h`, C++는 de7dbe9eb부터). Separable 작은 profile의 MFP 색이 1 ulp 바뀌고(시험 값 고침), atlas golden 양자화 값은 그대로다.
  - `SubsurfaceProfileSettings` 기본 MFP 색을 역수 곱 업그레이드 값 (0.21203695, 0.18212554, 0.17358401)로 고쳤다. `SubsurfaceProfileMath_SettingsDefaultsAreUpgradedUnrealDefaults`는 기본값과 `UpgradeSubsurfaceProfile` 결과가 bit 같음을 본다(다른 플랫폼 powf가 1 ulp 다르면 여기서 드러난다).
  - 생성기 주석에 numpy float32 exp·power가 C runtime expf·powf와 2–3 ulp까지 다를 수 있음을 적었다(경계 칸 판정 여유 1e-6 안이고, 판정이 틀리면 거짓 실패 쪽이다).
  - Float16 확인에 half subnormal 칸(DefaultSkin 채널 1의 양자화 값 1–3 칸 둘, `DefaultSkinChannel1HalfSubnormal`)을 더했다. Scaled 행에는 그런 칸이 없다.
  - 시험의 `Shared/SubsurfaceProfileLayout.h` include는 상대 경로로 둔다. 시험 소스 묶음은 EngineTests 컴파일 환경이라 Renderer의 비공개 include 폴더(`Engine/Shaders`)가 보이지 않는다(`GpuSceneTests`와 같다).

#### 32.6.11 구현 기록(RS9b1b3 — GBuffer D·지원 집합·문턱, 2026-12-10, 개정 176)

- **지원 집합.** `SHADINGMODEL_SUBSURFACE_PROFILE`을 HLSL `SHADINGMODEL_CUSTOM_DATA_MASK`·`IsShadingModelSupported`와 C++ `GBufferCustomDataShadingModels`(→ `RendererSupportedShadingModels`, 기존 static_assert 대조)에 더했다. SubsurfaceProfile 머티리얼이 이제 렌더러 traits 검사를 통과하고 GBuffer PS가 D를 쓴다.
- **문턱.** 공용 정의 `SUBSURFACE_PROFILE_OPACITY_EPS` 0.1f(`Shared/ShadingModelDefinitions.h` — UE `SSSS_OPACITY_THRESHOLD_EPS`)와 C++ `SubsurfaceProfileOpacityThreshold`(static_assert로 같은 값)다. 셰이더 `ApplyShadingModelSurfaceRules`는 SubsurfaceProfile이면 `subsurfaceProfile`을 [0, 1]로 자르고, opacity가 문턱 초과가 아니면(NaN 포함) DefaultLit로 바꾼다. 그래서 D는 0이다(DefaultLit는 D를 쓰지 않는다). forward 경로도 같은 함수를 거친다.
- **인코딩.** D = (subsurfaceProfile, 0, 0, opacity), 해독은 `surface.subsurfaceProfile = d.r`·`opacity = d.a`다(`Deferred/GBufferEncoding.rsh`). CPU `GBufferEncoding`도 같은 칸 `GBufferSurface::subsurfaceProfile`과 `ApplyShadingModelSurfaceRules`(셰이더와 같은 규칙 — 공개 함수, RS9b1b4 장면 I의 CPU 참조용)를 둔다. CPU saturate는 NaN을 0으로 둔다(HLSL saturate와 같다).
- **조명.** RS9b2 전까지 직접광·sky 갈래에서 DefaultLit 식 그대로다(별도 갈래가 없으므로 기본 갈래).
- **검증에서 고친 것.**
  - 엔진·TestContent 전체 재쿠킹에서 GLES 머티리얼 장면이 링크 오류였다. 머티리얼 pass PS가 PRIMITIVE 문맥 값으로 GPU Scene 인스턴스 typed buffer를 읽으면 VS와 PS에 같은 이름의 `samplerBuffer`가 다른 유닛으로 선언된다. ShaderSystem 16.1절 SSD102(개정 82)로 typed buffer 이름을 단계별 `<단계>s<순번>`으로 바꿨다(처리기 버전 OpenGL 9).
  - 그리기 기록 실패 Error 로그에 장치 이유를 더했다(`device: ...` — 파이프라인이 `DependencyFailed`면 `Device::LastError`, GLSL 컴파일·링크 로그). 전에는 `DependencyFailed`만 남아 원인을 알 수 없었다.
- **시험.** `GBufferEncoding_SubsurfaceProfile`(행 0·1·7·128·255와 opacity 0.75 → D = {행, 0, 0, 191}, 해독 왕복), `GBufferEncoding_SurfaceRules`(opacity 0·0.05·0.1·−1·NaN → DefaultLit·D 0, 0.1001·0.5·1 유지, profile 값 자름, ClearCoat·Cloth·DefaultLit는 모델이 그대로(ClearCoat·Cloth 칸은 자름)), 지원 집합 기대값에 SubsurfaceProfile. Sandbox `--renderer-self-test`(D3D12·D3D11·WARP·OpenGL ES·GL core·Vulkan)·`--self-test`, UiDemo `--self-test` 통과. 장면 I(D readback·문턱 큐브·atlas readback)는 RS9b1b4다.
- **리뷰 반영(개정 177).**
  - 문턱 정의 이름을 `SUBSURFACE_PROFILE_OPACITY_EPS`로 바꿨다. UE의 `SUBSURFACE_PROFILE_OPACITY_THRESHOLD`는 이 검사를 켜는 스위치(1)라 같은 이름에 값을 두면 UE식 `#if`를 옮길 때 뜻이 엇갈린다.
  - 머티리얼 exporter `ExportProfileThreshold`가 공용 정의를 쓴다(MaterialCompiler private include `Engine/Shaders` — Renderer와 같다). 전에는 같은 0.1을 따로 적었다.
  - CPU `ApplyShadingModelSurfaceRules`의 ClearCoat roughness 자름이 NaN을 0으로 둔다(셰이더 clamp는 fmax → fmin). 전에는 `math::Clamp`가 NaN을 그대로 넘겨 "셰이더와 같은 규칙"이 아니었다.
  - HLSL saturate·clamp의 CPU 흉내를 Renderer `Private/HlslMathReference.h`(`detail::HlslSaturate`·`HlslClamp`) 한 곳에 두고 GBuffer 인코딩과 화면 AO 참조(전 `AoSaturate`)가 함께 쓴다.
  - 시험: NaN opacity의 D가 0, ClearCoat NaN roughness가 0.

#### 32.6.12 RS9b1b4 상세 — 월드 연결·Sandbox 장면 I(2026-12-10, 개정 178)

RS9b1b4는 둘로 나눈다: RS9b1b4a(WorldIntegration — 머티리얼 캐시의 profile 표·override, 장면 연결의 렌더러 profile id), RS9b1b4b(Sandbox TestContent profile 에셋·머티리얼, 장면 I, atlas readback).

**RS9b1b4a — 월드.**

- **머티리얼 캐시.** `MaterialRenderCache::Resolve`가 artifact 주인 번호 공간의 profile 표(`MaterialReferenceTables::subsurfaceProfiles`)와 override(`ResolveMaterialSubsurfaceProfileOverride` — 사슬은 leased 머티리얼부터)를 푼다. 풀기는 `BuildMaterialProfileTable`(WorldIntegration Materials — `BuildMaterialTextureTable`처럼 캐시 밖 함수, 실패하면 빈 표)이 한다. 칸마다 `SubsurfaceProfile` 객체를 풀어 에셋 id와 설정 값을 복사한다(profile은 머티리얼의 Hard 참조라 머티리얼 lease와 함께 로드되어 있다). 칸이 null이거나 풀리지 않으면 그 머티리얼은 `Failed`다(Warning, 엔진 기본 머티리얼로 그린다 — 렌더러는 살아 있는 profile id만 받으므로 빈 칸을 조용히 기본 행으로 바꾸지 않는다). UE는 null profile을 기본 행 0으로 본다(`SubsurfaceProfile.cpp:814–826`). Rocks에서는 쿠킹이 null 기본을 첫 profile 칸으로 이미 바꾸므로(32.6.5절) 런타임 null 칸은 깨진 데이터뿐이고, 그래서 크게 알린다. `MaterialRenderInfo`에 `subsurfaceProfileAssets`·`subsurfaceProfileSettings`(같은 순서), `subsurfaceProfileOverride`(null = 없음)·`subsurfaceProfileOverrideSettings`를 더한다. 렌더러 id는 캐시가 아니라 장면 연결이 매긴다(텍스처 handle과 달리 profile은 렌더러 전역 표의 id다).
- **장면 연결.** `RenderSceneConnection`이 메시·머티리얼처럼 profile 전역 id 표(에셋 id → `SlotHandle`, 사용자 수, 추가 보냄·이번 packet에 실음, 설정 복사)를 갖는다.
  - 사용자는 머티리얼이다. 머티리얼 추가를 BuildFrame에 처음 실을 때 그 머티리얼의 profile 칸마다·override에 하나씩 사용자를 잡고, 잡은 목록(칸 에셋·override)을 연결 쪽에 기록한다(`MaterialProfiles`). 머티리얼 사용자가 0이 되면 자원을 놓기 전에 기록한 목록으로 놓는다 — 그때 캐시 항목을 다시 읽지 않는다(캐시 항목이 Failed가 되거나 재로드로 목록이 바뀌어도 수가 맞다). 같은 profile을 여러 칸이 가리키거나 override와 칸이 같아도 칸마다·override마다 하나씩 잡고 놓는다(대칭). UE는 profile 객체가 로드된 동안 늘 등록한다(`SubsurfaceProfile.cpp:188–200`). Rocks는 렌더러 id 표의 다른 자원과 같이 쓰는 머티리얼이 있을 때만 둔다.
  - 잡기는 머티리얼 단위로 원자적이다(할당·id 한도 실패면 그 머티리얼에서 이번에 잡은 것을 모두 되돌린다). 실패하면 Error 로그를 남기고(실패가 이어지면 머티리얼마다 한 번 — 성공하면 표지를 지운다) 그 프레임에는 그 머티리얼 추가를 싣지 않는다(다음 프레임에 다시 한다). 받아들여지지 않은 packet(Commit(false)) 뒤에도 기록은 남고 다음 packet에 추가를 다시 싣는다(사용자를 다시 잡지 않는다).
  - 추가는 첫 월드 packet의 `subsurfaceProfileAdds`(설정은 arena 복사)이고, 머티리얼 desc 복사본의 `subsurfaceProfiles`(arena)·`subsurfaceProfileCount`·`subsurfaceProfileOverride`를 연결의 id로 채운다. 렌더러 적용 순서(profile 추가 → 머티리얼 추가, 머티리얼 제거 → profile 제거 — 32.6.8절)가 같은 packet 안의 의존을 푼다.
  - 제거는 머티리얼 제거와 같은 Retiring 경로다(마지막 월드 packet 또는 관리용 장면 packet의 `subsurfaceProfileRemoves`, 받아들여진 뒤 id index 재사용). profile 제거는 마지막 사용자 머티리얼의 제거와 같은 packet이거나 그보다 뒤의 packet에 혼자 실린다. 예: M1·M2가 P를 쓰고 M1만 받아들여진 뒤 M1을 놓으면 M1 제거만 실리고, 그 뒤 보낸 적 없는 M2를 놓으면 P 제거가 혼자 실린다. 그래서 월드가 없을 때 관리용 packet 조건에 profile 제거도 센다.
  - 추가를 실은 월드 packet이 없는 프레임(월드 없음·관리용 packet·BuildFrame의 모든 실패 경로 — 배열·id 채우기·월드 변경·view 복사)은 이번 추가 표지를 지운다. 그러지 않으면 Commit(true)가 보내지 않은 추가를 `added`로 만든다(기존 메시·머티리얼에도 있던 결함 — 월드가 생기기 전에 Ready가 된 엔진 기본 머티리얼이 첫 월드 packet에서 렌더러에 없는 id가 될 수 있었다).
  - 한계: 한 packet 안에서 profile 추가가 제거보다 먼저 적용되므로(머티리얼 의존 때문에 바꿀 수 없다) 살아 있는 수가 한도에 가까울 때 대량 교체는 합계가 한도 안이어도 추가가 `CapacityExceeded`일 수 있다.
  - 보낸 적 없는 머티리얼(추가가 받아들여지지 않음)의 profile도 같은 규칙이다: 받아들여지지 않은 profile 추가는 바로 놓고, 받아들여진 것은 제거를 싣는다.
  - profile 설정 갱신(`subsurfaceProfileUpdates`)은 월드 경로에 아직 없다. 에셋 재로드가 머티리얼 캐시에 없기 때문이며 편집기 재로드(Strata) 때 더한다.
  - 렌더러 한도(255 + 기본 행)를 넘으면 렌더러가 계약 위반으로 알리고 그 머티리얼 추가가 실패한다(32.6.8절). 연결은 따로 막지 않는다.
- **시험(WorldIntegration).** 머티리얼 캐시(`MaterialRenderCacheTests` — 쿠킹 패키지·AssetManager·Inline lane): profile 머티리얼이 Ready가 되면 정보의 칸·값·override와 desc 수가 맞고, null 칸은 `Failed`에 빈 span이다. profile 표(`MaterialProfileTableTests`): 칸 에셋 id·값 복사, override·자식의 상속·null override로 끊기, null 칸 NotFound·profile이 아닌 객체 실패(실패하면 빈 표 — 캐시는 `Failed`). 장면 연결(`RenderSceneProfileTests`, 공용 도구는 `RenderSceneTestSupport.h`)은 아래와 같고, 잡기 실패는 연결 allocator의 할당을 한 번에 하나씩 실패시켜 모든 지점을 훑는다. 장면 연결: 두 머티리얼이 같은 profile을 쓰면 추가 하나·사용자 둘, 첫 packet에 profile 추가와 머티리얼 desc의 id, 머티리얼 하나 제거는 profile 제거 없음, 둘 다 제거하면 같은 packet에 머티리얼 제거와 profile 제거, profile 제거가 혼자 실리는 경우(월드가 없으면 관리용 packet), Commit(false) 뒤 다시 실음과 Unuse(제거 없이 바로 놓고 index 재사용), Retiring 중 같은 머티리얼 재사용(새 추가와 옛 제거가 같은 packet), 잡기 실패의 원자성, 월드 둘(profile 추가는 첫 packet), override와 칸이 같은 에셋(사용자 대칭), in-flight 뒤 캐시 항목이 Failed가 된 머티리얼의 Unuse, 월드 없는 Ready 프레임 뒤 첫 월드 packet.

**RS9b1b4b — Sandbox 장면 I.**

- **콘텐츠.** TestContent에 profile 에셋 둘(A: UE 기본값, B: MFP 색·거리·Separable·이중 반사를 바꾼 값)과 머티리얼 넷(profile A, profile B, profile 없음 — 셋 다 opacity 0.6, opacity 0.05인 profile A — 문턱 아래)을 더한다. 형식이 바뀌므로 TestContent를 다시 쿠킹한다. opacity는 × 255가 정수에 가까운 값이다(D a를 bit로 대조한다 — 0.5처럼 x.5인 값은 float → UNORM 반올림이 장치마다 다를 수 있다: D3D 허용 0.6 ULP, 하드웨어 D3D12·D3D11·Vulkan은 127.5를 127로, CPU·WARP는 128로 저장했다).
- **호스트 등록.** Sandbox 머티리얼 장면은 쿠킹 데이터를 직접 읽어 desc를 만든다(`FillMaterialAdds`). 장면 I는 같은 규칙으로 profile 표를 풀어(`ResolveMaterialReferenceTables`·`BuildMaterialProfileTable`) profile 추가를 같은 packet에 싣는다. 모든 Sandbox 머티리얼 장면이 같은 머티리얼 목록을 실으므로 profile 추가도 다섯 장면 packet 모두에 싣는다(profile이 없는 profile 머티리얼 추가는 실패한다). 한계: 장면 I는 `RenderSceneConnection`을 거치지 않으므로 월드 profile 경로는 WorldIntegration 단위 시험이 맡는다. 시험 머티리얼은 칸이 하나이고 override가 없으므로 instance override 행·여러 칸 경로는 렌더러 단위 시험(RS9b1b1 `_OverrideOnlyMaterial` 등)만 본다. 표본 채널은 장면 I가 렌더러에 1을 직접 넘긴다(`SetSubsurfaceSamplingChannel` — 월드가 없는 화면은 설정을 읽지 않는다, 32.6.10절).
- **장면 I.** 장면 G 틀(큐브 넷 — 장면 G D 모델 넷의 자리, 장면 G 광원 둘(directional·point, 그림자 없음)·sky)의 Forward+·Deferred view다. 확인: GBuffer D r = 행/255(A·B는 등록 행, 없음은 기본 행 0), a = opacity가 CPU `EncodeGBuffer(ApplyShadingModelSurfaceRules(…))`와 bit, 문턱 큐브는 shading model DefaultLit·D 0, 네 큐브의 장면 색(두 경로 직접광, sky 간접광)이 DefaultLit CPU 참조와 허용 안(32.3절 허용 — RS9b2 전까지 조명은 DefaultLit 식). atlas readback(`LatestSubsurfaceProfileAtlas`)이 CPU `BuildSubsurfaceProfileRow`(그 장치 형식 갈래, 표본 채널 1)와 bit다. 기대값은 행 번호를 가정하지 않고 표 상태로 만든다: A·B 행은 렌더러 profile 표(`RowOf`)에서 얻어 D r이 그 행과 bit인지 보고(D를 받지 않는 GLES에서도 atlas를 대조한다), 행 0은 기본 사람 피부, A·B 행은 그 설정, 그 밖의 표 안 행은 설정 기본값(지운 행 — 32.6.8절), 표 밖 행은 0이다.
- **구현(개정 181).** `TestMaterial`에 profile 머티리얼 넷을 더하고(TestContent 범위), 로드가 머티리얼마다 `LoadMaterialProfiles`(위 두 함수 — override가 있거나 칸이 넷을 넘으면 원인을 찍고 실패)로 `LoadedContent::profiles`(에셋마다 하나, id = `SlotHandle{위치, 1}`)·머티리얼별 profile id를 채운다. `FillMaterialAdds`가 desc의 `subsurfaceProfiles`·`subsurfaceProfileCount`를 채운다. 장면 I는 `RunShadingModelScene`을 장면 종류 `ShadingModelSceneKind::SubsurfaceProfile`로 쓰고(장면 H의 bool 표지를 종류 enum으로 바꿨다), 렌더러에 표본 채널 1을 준 뒤 마지막에 표 상태(A·B `RowOf`, `RowCount`)와 atlas를 읽는다. 대조는 `CheckSubsurfaceProfileScene`(D·GBuffer B shading model·문턱·두 경로 직접광·atlas 행 전부, B 행이 행 0과 다른지 — 공허한 통과 방지)과 `CheckShadingModelIndirect`(sky)다. GLES(D 없음)는 Deferred 대조를 건너뛰고 Forward+·atlas만 본다. 결과: Sandbox `--renderer-self-test` 통과(D3D12·D3D11·WARP 둘·OpenGL ES·GL core·Vulkan) — 행 1·2/표 3행, atlas 64행(GL core는 Float16 갈래, 나머지는 Unorm16), D·모델·문턱·조명·atlas 어긋남 0.
- **리뷰 반영(개정 182).** 쿠킹된 profile 값 자체를 단언한다(atlas 대조는 같은 값의 CPU 행이라 값은 보지 않았다): A는 `SubsurfaceProfileSettings` 기본값(UE 기본 에셋), B는 바꾼 칸(표면 albedo·MFP 색·거리·tint·Separable·roughness0·1·lobe mix)이 콘텐츠 정의 상수와 같다(모든 칸 비교). D는 두 프레임(직접광·간접광) 모두 CPU와 bit이고, shading model·문턱은 간접광 프레임의 B·D(한 프레임)로 본다. profile 값 배율은 공용 `material::SubsurfaceProfileRowDivisor`를 쓴다. 한계 문장에 override·여러 칸은 렌더러 단위 시험만 본다는 것을 더했다.
