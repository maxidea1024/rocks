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

### 32.4 RS9a2 상세(요지 — 시작 때 보강)

- **설정.** target profile(`Config/TargetProfiles/<Platform>.json5`, RS8c2 `previewGraphicsBackends`와 같은 파일)에 `shaderSettings` 객체를 둔다. 첫 항목 `clearCoatBottomNormal`(bool, 기본 거짓 — UE `r.ClearCoatNormal` 기본 0). 값은 쿠킹 때 엔진·머티리얼 셰이더 컴파일 환경에 `CLEAR_COAT_BOTTOM_NORMAL` 0/1로 들어가고 셰이더 캐시 키에 포함된다(바꾸면 재컴파일 — UE와 같다). 런타임은 쿠킹된 manifest에서 값을 읽어 CPU 참조·self-test가 같은 갈래를 쓴다. RS9b는 같은 객체에 `irisNormal`(UE `r.IrisNormal`)을 더한다.
- **셰이더.** UE `ShadingModelsMaterial.ush:102–121` 인코딩(차이 × 0.25 + 128/255, 머티리얼이 `ClearCoatBottomNormal0`을 내지 않으면 128/255 — 아래 = 위), 해독(`DeferredLightingCommon.ush:325`·`ClearCoatCommon.ush:7`), BxDF 갈래(`ShadingModels.ush:372–460`), 간접광 갈래(`BasePassPixelShader.usf:1295·2010`, `AmbientCubemapComposite.usf:513`, `SkyLightingDiffuseShared.ush:90` `GetClearCoatBottomNormal`)를 옮긴다. tangent 공간 노멀 머티리얼은 아래 법선도 tangent→world로 바꾼다(UE `MATERIAL_TANGENTSPACENORMAL`).
- **시험.** 켬 profile로 쿠킹한 TestContent 셰이더가 따로 필요하므로, Sandbox self-test는 Windows profile을 켬으로 두거나(그때 RS9a1 장면 G의 ClearCoat 대조가 켬 갈래가 된다) 둘째 TestContent를 둔다 — 시작 때 정한다(권장: Windows profile 켬, 끔 갈래는 셰이더 단위 시험과 CPU 참조로 덮는다).

### 32.5 리뷰 반영(설계 교차검증, 2026-12-10)

- 차단: GLES MRT 4에서 D 불가 → RN4 "Forward+ view에서만"(거르기·런타임 거부·장면 G 음성 단언).
- 중요: 간접 확산 기준 원문 정정(`SkyLightDiffuse`·forward 뒷면 SH — TwoSidedFoliage /π 식은 GI 합성 대체 식이라 잘못 골랐다), ClearCoat remap·forward 차이·RG8 허용, D 1×1 범위 밖 Load(분기 안 Load·좌표 자름), D 판정 근거 하나(PS `renderTargetMask`)와 기록 대조, SSS 그림자 순서(depth bias·sharpen 없음·cascade 섞기), 시험 보강(겹침·간접광 단독·mask 거부·golden·투과 연속).
- 사소: independentBlend 없는 장치는 D `Unsupported`(대체 없음), Eye 배치·`r.IrisNormal`, toon은 Substrate 블록·SSS 집합, Cloth 설명(inverse GGX·Neubelt), 줄 번호·공용 헤더 이름, contact shadow 연결점, D는 view 단위.
