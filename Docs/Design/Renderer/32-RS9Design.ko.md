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
| 투과 그림자 | 표면 그림자와 따로 SSS 그림자(`LightAttenuation` y·w)를 같은 PCF의 `bSubsurface` 갈래로 만든다. 순서: 수신 깊이(자르지 않음) + `ProjectionDepthBiasParameters.x` → 표본마다 `exp(−max(수신 − 저장, 0) × density × 깊이 범위)`(저장 > 0.99는 1) → PCF → 과블러 보정 제곱 → fade. sharpen은 표면 그림자만. point 광원은 SSS 그림자가 없다(표면 그림자 그대로) | `SH/ShadowProjectionPixelShader.usf:170–176, 276–389, 397, 410–421, 529–566`, `SH/ShadowFilteringCommon.ush:153–159, 184–`, `SH/TransmissionCommon.ush:69`, `SH/DeferredShadingCommon.ush:216–219`, `R/ShadowRendering.h:1245` |
| 간접광 | Deferred sky 확산(`SkyLightDiffuse`): TwoSidedFoliage는 −N 방향 SH × SubsurfaceColor를 더하고, Subsurface는 확산 색 += SubsurfaceColor, Cloth는 확산 색 += fuzz × cloth. Forward는 `bEvaluateBackface`로 뒷면 SH(`SubsurfaceIndirectLighting`) × SubsurfaceColor. ClearCoat 반사: 두 lobe(바닥층 감쇠·위층 반사, PreIntegratedGF) + `RemapClearCoatDiffuseAndSpecularColor`(sky 확산·반사 색 모두). UE forward 반사(`GetImageBasedReflectionLighting`)에는 두 lobe·remap이 없다 | `SH/SkyLightingDiffuseShared.ush:85–140`, `SH/BasePassPixelShader.usf:1328–1377`, `SH/ReflectionEnvironmentPixelShader.usf:196–279, 618`, `SH/ClearCoatCommon.ush:47–`, `SH/ForwardLightingCommon.ush` |
| SSS | profile atlas, 확산 조명 분리 출력, Burley 정규화 화면 공간 SSS(분리형 대체) | `SH/PostProcessSubsurface*.usf`, `SH/SubsurfaceBurleyNormalized.ush`, `SH/SeparableSSS.ush` |
| toon | shading model 13 + `UToonProfile`(LUT atlas), Substrate 경로 | `SH/Substrate/SubstrateToonBSDF.ush`, `SH/ToonProfile.usf`, `SH/ToonProfileCommon.ush`, `Engine/Classes/Engine/ToonProfile.h` |

- 엔진 셰이더 4.23절은 "고전 평가 함수는 5.7 deprecated, Substrate 단일 slab의 역할·입출력과 공개 문헌으로 구현"(결정 SLD3)이라 적었다. 5.8 원문에도 고전 BxDF가 활성 경로(`SUBSTRATE_ENABLED` 0)로 남아 있으므로, Rocks GBuffer(고전 A–E layout, 7.1절)와 짝이 맞는 이 함수들을 기준 식으로 삼는다(애매하면 UE 5.8). Substrate 경로 차이는 단계마다 차이로 적는다.
- **toon은 RS9 밖이다.** 사용자 요구는 toon 스펙을 먼저 쓰는 것이고(계획 순서상 RS13·FSR/DLSS 뒤), UE 5.8은 toon을 Substrate 경로의 shading model 13과 profile atlas로 둔다. RS9는 그 길을 막지 않게 둔다: 번호 13은 RenderData 번호표에 아직 넣지 않고(쓰는 머티리얼이 없다), GBufferD를 쓰는 모델 집합(`SHADINGMODEL_CUSTOM_DATA_MASK`)과 SSS 그림자 모델 집합(UE `IsSubsurfaceModel` — toon 포함, `SH/DeferredShadingCommon.ush:331`)을 한 곳의 표로 두어 toon 스펙이 행을 더한다.
- PreintegratedSkin(3)은 SubsurfaceProfile이 받는다(14.2절). UE는 별도 BxDF(`SH/ShadingModels.ush:1051`)가 있다 — 차이로 기록.

### 32.2 나눔

| 단계 | 범위 | 완료 기준 |
|---|---|---|
| RS9a1 | GBufferD 연결(base pass MRT4·deferred 해독·Forward+ 레지스터), 직접광 BxDF 넷(Subsurface·TwoSidedFoliage·ClearCoat·Cloth) 두 경로, SSS 투과 그림자, 모델별 간접광(sky 확산·반사), 시험 머티리얼 넷, CPU 참조. ClearCoat는 UE 기본(`r.ClearCoatNormal` 0) 동작 | 아래 32.3절 |
| RS9a2 | 프로젝트 셰이더 설정 — target profile `shaderSettings`(첫 항목 `clearCoatBottomNormal` = UE `r.ClearCoatNormal`, RS9b에서 `irisNormal` = UE `r.IrisNormal`), 엔진·머티리얼 셰이더 전역 정의와 셰이더 키, ClearCoat 아래 법선 인코딩·BxDF·간접광 갈래 | 32.4절 |
| RS9b | SubsurfaceProfile: profile 데이터(UE `USubsurfaceProfile` 필드)·atlas, 확산 조명 분리 출력, Burley 정규화 화면 공간 SSS·재합성, Forward+ 처리, SSS 그림자의 광학 깊이 갈래, Eye(profile을 쓴다) | 시작 때 이 절에 더한다 |
| RS9c | Hair(메시·카드 — `HairBxDF`(`SH/ShadingModels.ush:111`) Marschner 근사, `SH/HairBsdf.ush`, SSS 그림자의 eye·hair 갈래. 가닥(strands) 렌더는 범위 밖) | 〃 |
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
