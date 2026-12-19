#include "MaterialSceneSelfTest.h"

#include "ForwardLightingReference.h"
#include "MaterialSceneAmbientOcclusion.h"
#include "MaterialSceneCoverage.h"
#include "MaterialSceneDecals.h"
#include "MaterialSceneMsaa.h"
#include "MaterialSceneNoise.h"
#include "MaterialSceneShadingModels.h"
#include "MaterialSceneSimpleElements.h"
#include "MaterialSceneSkinned.h"
#include "MaterialSceneSkinnedCloth.h"
#include "MaterialSceneSubsurfaceBurley.h"
#include "MaterialSceneSubsurfaceSeparable.h"
#include "MaterialSceneSupply.h"
#include "MaterialSceneShadowCache.h"
#include "MaterialSceneSkyTimeSlice.h"
#include "MaterialSceneVoxelRelight.h"
#include "MaterialSceneViewModes.h"
#include "MaterialSceneViewportTarget.h"
#include "SceneLaneSelfTest.h"
#include "MaterialSceneVolumetricFog.h"
#include "MaterialSceneEnvironmentHoldout.h"
#include "MaterialSceneTranslucentHoldout.h"
#include "MaterialSceneLocalFogVolume.h"
#include "MaterialSceneHeterogeneousVolume.h"
#include "MaterialSceneLightShaft.h"
#include "MaterialSceneVolumeMaterial.h"
#include "MaterialSceneVolumetricCloud.h"
#include "MaterialSceneSupplyDBuffer.h"
#include "MaterialSceneSupplyGBuffer.h"
#include "MaterialSceneSubsurfaceTiles.h"
#include "MaterialSceneTransmission.h"

#include "CookedSelfTestShaders.h"
#include "SandboxGame.h"
#include "SelfTestEnvironment.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/CollisionSettings.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Float16.h>
#include <Renderer/ReflectionCapture.h>
#include <Renderer/SkyLight.h>
#include <Renderer/Distortion.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/SkyLight.h>
#include <Renderer/SkyLightGpu.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Material/Material.generated.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <Material/MaterialReferenceTables.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/NoiseTextures.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderBufferUpload.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/ScreenSpaceReflections.h>
#include <Renderer/SceneSupply.h>
#include <Renderer/ShadowSetup.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Task/WorkerScheduler.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <stdio.h>
#include <string.h>

// 렌더러 RS0b3 self-test 4부다(Docs/Design/Renderer 23.5절 RS0b3c). 시험 콘텐츠 쿠킹의 머티리얼
// 8종을 엔진 에셋 런타임으로 읽어 렌더 lane 없이 그리고 CPU 참조와
// 대조한다(MaterialSceneSelfTest.h).
namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s material scene: %s\n", backendName, what);
    }
}

// 시험 머티리얼이다(Programs/Sandbox/TestContent/Sources/Materials — 23.5절 self-test 4부 목록).
enum class TestMaterial : uint8 {
    UnlitConstant,
    UnlitTexture,
    Masked,
    TwoSided,
    Wpo,
    Pdo,
    SharedSampler,
    SharedSamplerClamp,
    // DefaultLit 상수 표면(RS1d 24.5절 — 장면 E만 쓴다).
    LitConstant,
    // 투명 블렌드 넷(RS5b 28.3절 — Unlit 상수 emissive, 장면 E 다섯째 프레임만 쓴다).
    Translucent,
    Additive,
    Modulate,
    AlphaComposite,
    // 굴절 둘(RS5c 28.4절 — Translucent opacity 0·emissive 0, 장면 E 여섯째 프레임만 쓴다).
    Refraction2D,
    RefractionIor,
    // 화면 AO 소비 대조(RS7c1 30.4절 개정 121 — DefaultLit, AO 0.5·specular 0·metallic 0, 끝의 두
    // 프레임만 장면 E 벽에 쓴다).
    LitOccluded,
    // deferred decal 셋(RS7d2b 30.5절 — 끝의 decal 프레임만 장면 E 벽에 쓴다).
    DecalBaseColor,
    DecalNormalRoughness,
    DecalEmissive,
    // AO decal(RS7d4 30.5절 — 끝의 AO decal 프레임만 장면 E 벽에 쓴다).
    DecalOcclusion,
    // masked coverage(RS8c1 31.10절 — Unlit, alpha to coverage, mask = U, 장면 F만 쓴다).
    MaskedCoverage,
    // GBuffer D 모델 넷(RS9a1 32.3절 — 불투명 단면, 장면 G만 쓴다).
    ClearCoat,
    Subsurface,
    TwoSidedFoliage,
    Cloth,
    // subsurface profile 넷(RS9b1b4b 32.6.12절 — 장면 I만 쓴다): profile A(SP_SkinDefault),
    // profile B(SP_SkinCustom), profile 없음, opacity 0.05인 profile A(문턱 이하).
    ProfileSkinDefault,
    ProfileSkinCustom,
    ProfileNone,
    ProfileBelowThreshold,
    // opacity 1 반투명 profile A(RS9b2b3 32.6.17절 — 장면 I만 쓴다).
    ProfileTranslucent,
    // 투과 법선 배율 0.9 profile T(SP_Transmission — RS9b2c3a 32.7.7절, 장면 I 두께 계단 판 B만
    // 쓴다).
    ProfileTransmission,
    // Eye 둘(RS9b5a 32.10절 — 장면 J만 쓴다): TangentOutput 출력(IrisPlaneNormal), 출력 없음.
    Eye,
    EyeNoTangent,
    // Hair 둘(RS9c 32.11절 — 장면 K만 쓴다).
    Hair,
    HairRough,
    // ThinTranslucent 둘(RS9d2 32.12절 — 장면 L만 쓴다): BeforeDOF, AfterDOF.
    ThinTranslucent,
    ThinTranslucentAfterDof,
    // SingleLayerWater 둘(RS9d3a·b 32.13절 — 장면 M만 쓴다): 굴절 없음, IndexOfRefraction 1.33.
    Water,
    WaterRefract,
    // ClearCoat 아래 법선 둘(RS9a2 32.4절 — Programs/Sandbox/TestContentClearCoatNormal 쿠킹에만
    // 있다, 장면 G 켬 갈래만 쓴다): ClearCoatNormalOutput 상수 tangent 법선, 출력 없음.
    ClearCoatBottomNormal,
    ClearCoatNoBottomNormal,
    // Eye 홍채 법선 둘(RS9b5b 32.10.4절 — 같은 설정 켬 프로젝트에만 있다, 장면 J 켬 갈래만 쓴다):
    // TangentOutput·ClearCoatNormalOutput 출력, 출력 없음.
    EyeIrisNormal,
    EyeIrisNormalNone,
    // noise LUT(MaterialSystem 6.13절 MS2f3 — Unlit, emissive = Noise LUT 함수 셋, noise LUT 장면만
    // 쓴다).
    NoiseLut,
    // 반투명 scene 공급 넷(RS5f1 28.7절 — Unlit Translucent, 장면 S만 쓴다): emissive 상수 ·
    // opacity = DepthFade(1, 20), emissive = SceneColor(offset (0.05, −0.04)) × 색 · opacity 1,
    // 공급 함수 probe 둘(픽셀 문맥 SceneTexture·ViewportUV SceneDepth, 정점 문맥 SceneTexture —
    // 개정 226, 식은 MaterialSceneSupply.h).
    SceneDepthFade,
    SceneColorTint,
    SceneSupplyProbe,
    SceneSupplyVertexProbe,
    // GBuffer probe 여섯(RS5f2a 28.7.1절 — Unlit Translucent opacity 1, 장면 S 옆 view만 쓴다, 식은
    // MaterialSceneSupplyGBuffer.h).
    SceneSupplyGBufferNormal,
    SceneSupplyGBufferSurface,
    SceneSupplyGBufferColor,
    SceneSupplyGBufferMisc,
    SceneSupplyGBufferDerived,
    SceneSupplyGBufferCustom,
    // 분리 반투명 다섯(RS5c3 28.4.2절): 투명 블렌드 넷의 같은 값 AfterDOF 사본(장면 E 굴절 셋째 판·
    // MSAA 장면만 쓴다)과 AfterMotionBlur(Unlit, emissive (0.1, 0.6, 0.3), opacity 0.5 — MSAA
    // 장면만 쓴다)다.
    TranslucentAfterDof,
    AdditiveAfterDof,
    ModulateAfterDof,
    AlphaCompositeAfterDof,
    TranslucentAfterMotionBlur,
    // DBuffer 조회 probe 넷(RS5f2b 28.7.2절 — Unlit 불투명, 장면 S DBuffer view만 쓴다, 식은
    // MaterialSceneSupplyDBuffer.h).
    DBufferLookupColor,
    DBufferLookupNormal,
    DBufferLookupSurface,
    DBufferLookupAlpha,
    // 광원 함수 셋(RS9e4 32.14.7절 — LightFunction 영역, 장면 Q만 쓴다): Abs(LightVector) 무늬,
    // 상수 0.25, TextureCoordinate.r(atlas 비호환).
    LightFunctionPattern,
    LightFunctionConstant,
    LightFunctionCoordinate,
    // SSR 거울 바닥(RS10b 34.2절 — DefaultLit metallic 1, roughness 0.05, 장면 R만 쓴다).
    SsrMirror,
    // 반투명 contact shadow 판 둘(RS10f 34.2절 — DefaultLit Additive, base 0.6, opacity 0.5,
    // contact 켬·끔, 장면 T만 쓴다).
    TranslucentContact,
    TranslucentContactOff,
    // Volume 상수(40.5i절 VF5 — albedo (0.8, 0.6, 0.4), 소멸 0.002/cm, 발광 (0.002, 0, 0), 장면
    // VV만 쓴다).
    VolumeConstant,
    // Volume 반공간(44.5d절 VC4a — 원본 M_VolumeConstant와 같은 albedo, world X ≥ 0에서만 소멸
    // 0.002, 장면 CS 경계 run만 쓴다).
    VolumeHalfSpace,
    // Volume 상수 + 기본값 고급 출력 노드(44.5d절 VC4b — 광원 그림자 ray march, 매질은
    // M_VolumeConstant와 같다, 장면 CL과 맵 없는 CS run).
    VolumeConstantRayMarch,
    // Volume 지면 기여(44.5f절 VC6f — M_VolumeConstantRayMarch + groundContribution, 장면 CL 지면
    // run만 쓴다).
    VolumeGroundContribution,
    // 반투명 위 구름 판(44.5f절 VC6h2 — Unlit Translucent, 발광 (0.2, 0.3, 0.4), opacity 0.5,
    // applyCloudFogging, 장면 CL 반투명 위 구름 run만 쓴다).
    TranslucentCloudFogging,
    // 반투명 holdout 블렌드(46.7절 HO4 — Unlit AlphaHoldout, 발광 (0.9, 0.2, 0.1), opacity 0.35,
    // 장면 TH만 쓴다).
    AlphaHoldout,
    // Volume 빈 공간 건너뛰기(44.5h절 VC7a — M_VolumeConstantRayMarch + 출력 노드 ContainsMatter
    // 1·0, 장면 CL 빈 공간 run만 쓴다).
    VolumeEmptySpaceFull,
    VolumeEmptySpaceNone,
    Count
};

constexpr uint32 TestMaterialCount = static_cast<uint32>(TestMaterial::Count);
// 시험 머티리얼이 ClearCoat 아래 법선 콘텐츠(Programs/Sandbox/TestContentClearCoatNormal)의
// 것인가다. 나머지는 모두 TestContent의 것이다(쿠킹 콘텐츠마다 자기 머티리얼만 읽는다).
constexpr bool IsClearCoatNormalMaterial(uint32 index) noexcept {
    return index == static_cast<uint32>(TestMaterial::ClearCoatBottomNormal) ||
           index == static_cast<uint32>(TestMaterial::ClearCoatNoBottomNormal) ||
           index == static_cast<uint32>(TestMaterial::EyeIrisNormal) ||
           index == static_cast<uint32>(TestMaterial::EyeIrisNormalNone);
}

// 칸 수는 아래 static_assert가 강제한다(병합 때 한 칸이 빠지면 컴파일이 실패한다).
constexpr const char* MaterialPaths[] = {"/Game/Materials/M_UnlitConstant",
                                         "/Game/Materials/M_UnlitTexture",
                                         "/Game/Materials/M_Masked",
                                         "/Game/Materials/M_TwoSided",
                                         "/Game/Materials/M_Wpo",
                                         "/Game/Materials/M_Pdo",
                                         "/Game/Materials/M_SharedSampler",
                                         "/Game/Materials/M_SharedSamplerClamp",
                                         "/Game/Materials/M_LitConstant",
                                         "/Game/Materials/M_Translucent",
                                         "/Game/Materials/M_Additive",
                                         "/Game/Materials/M_Modulate",
                                         "/Game/Materials/M_AlphaComposite",
                                         "/Game/Materials/M_Refraction2D",
                                         "/Game/Materials/M_RefractionIor",
                                         "/Game/Materials/M_LitOccluded",
                                         "/Game/Materials/M_DecalBaseColor",
                                         "/Game/Materials/M_DecalNormalRoughness",
                                         "/Game/Materials/M_DecalEmissive",
                                         "/Game/Materials/M_DecalOcclusion",
                                         "/Game/Materials/M_MaskedCoverage",
                                         "/Game/Materials/M_ClearCoat",
                                         "/Game/Materials/M_Subsurface",
                                         "/Game/Materials/M_TwoSidedFoliage",
                                         "/Game/Materials/M_Cloth",
                                         "/Game/Materials/M_ProfileSkinDefault",
                                         "/Game/Materials/M_ProfileSkinCustom",
                                         "/Game/Materials/M_ProfileNone",
                                         "/Game/Materials/M_ProfileBelowThreshold",
                                         "/Game/Materials/M_ProfileTranslucent",
                                         "/Game/Materials/M_ProfileTransmission",
                                         "/Game/Materials/M_Eye",
                                         "/Game/Materials/M_EyeNoTangent",
                                         "/Game/Materials/M_Hair",
                                         "/Game/Materials/M_HairRough",
                                         "/Game/Materials/M_ThinTranslucent",
                                         "/Game/Materials/M_ThinTranslucentAfterDof",
                                         "/Game/Materials/M_Water",
                                         "/Game/Materials/M_WaterRefract",
                                         "/Game/Materials/M_ClearCoatBottomNormal",
                                         "/Game/Materials/M_ClearCoatNoBottomNormal",
                                         "/Game/Materials/M_EyeIrisNormal",
                                         "/Game/Materials/M_EyeIrisNormalNone",
                                         "/Game/Materials/M_NoiseLut",
                                         "/Game/Materials/M_SceneDepthFade",
                                         "/Game/Materials/M_SceneColorTint",
                                         "/Game/Materials/M_SceneSupplyProbe",
                                         "/Game/Materials/M_SceneSupplyVertexProbe",
                                         "/Game/Materials/M_SceneSupplyGBufferNormal",
                                         "/Game/Materials/M_SceneSupplyGBufferSurface",
                                         "/Game/Materials/M_SceneSupplyGBufferColor",
                                         "/Game/Materials/M_SceneSupplyGBufferMisc",
                                         "/Game/Materials/M_SceneSupplyGBufferDerived",
                                         "/Game/Materials/M_SceneSupplyGBufferCustom",
                                         "/Game/Materials/M_TranslucentAfterDof",
                                         "/Game/Materials/M_AdditiveAfterDof",
                                         "/Game/Materials/M_ModulateAfterDof",
                                         "/Game/Materials/M_AlphaCompositeAfterDof",
                                         "/Game/Materials/M_TranslucentAfterMotionBlur",
                                         "/Game/Materials/M_DBufferLookupColor",
                                         "/Game/Materials/M_DBufferLookupNormal",
                                         "/Game/Materials/M_DBufferLookupSurface",
                                         "/Game/Materials/M_DBufferLookupAlpha",
                                         "/Game/Materials/M_LightFunctionPattern",
                                         "/Game/Materials/M_LightFunctionConstant",
                                         "/Game/Materials/M_LightFunctionCoordinate",
                                         "/Game/Materials/M_SsrMirror",
                                         "/Game/Materials/M_TranslucentContact",
                                         "/Game/Materials/M_TranslucentContactOff",
                                         "/Game/Materials/M_VolumeConstant",
                                         "/Game/Materials/M_VolumeHalfSpace",
                                         "/Game/Materials/M_VolumeConstantRayMarch",
                                         "/Game/Materials/M_VolumeGroundContribution",
                                         "/Game/Materials/M_TranslucentCloudFogging",
                                         "/Game/Materials/M_AlphaHoldout",
                                         "/Game/Materials/M_VolumeEmptySpaceFull",
                                         "/Game/Materials/M_VolumeEmptySpaceNone"};
static_assert(sizeof(MaterialPaths) / sizeof(MaterialPaths[0]) == TestMaterialCount,
              "MaterialPaths has one path per test material");

// 원본(.rmaterial)의 상수 emissive다(선형). 텍스처 머티리얼은 쓰지 않는다.
constexpr float ConstantEmissive[][3] = {
    {0.25f, 0.5f, 0.75f},  {0.0f, 0.0f, 0.0f},   {0.9f, 0.3f, 0.1f}, {0.2f, 0.8f, 0.2f},
    {0.8f, 0.8f, 0.2f},    {0.5f, 0.2f, 0.8f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.01f, 0.01f, 0.01f}, {0.9f, 0.2f, 0.1f},   {0.1f, 0.3f, 0.6f}, {0.5f, 0.8f, 0.3f},
    {0.2f, 0.4f, 0.6f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.01f, 0.01f, 0.01f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {1.0f, 0.5f, 0.25f},   {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {1.6f, 0.4f, 1.2f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.9f, 0.2f, 0.1f}, {0.1f, 0.3f, 0.6f},
    {0.5f, 0.8f, 0.3f},    {0.2f, 0.4f, 0.6f},   {0.1f, 0.6f, 0.3f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.25f, 0.25f, 0.25f}, {0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},    {0.002f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.002f, 0.0f, 0.0f},
    {0.002f, 0.0f, 0.0f},  {0.2f, 0.3f, 0.4f},   {0.9f, 0.2f, 0.1f}, {0.002f, 0.0f, 0.0f},
    {0.002f, 0.0f, 0.0f}};
static_assert(sizeof(ConstantEmissive) / sizeof(ConstantEmissive[0]) == TestMaterialCount,
              "ConstantEmissive has one row per test material");
// 장면 D가 쓰는 시험 머티리얼 수다(M_LitConstant와 투명 머티리얼은 장면 E만).
constexpr uint32 SceneDMaterialCount = static_cast<uint32>(TestMaterial::LitConstant);
// M_LitConstant 원본의 고전 표면 값이다(specular는 기본 0.5).
constexpr double LitBaseColor[3] = {0.8, 0.5, 0.3};
constexpr double LitMetallic = 0.25;
constexpr double LitRoughness = 0.45;
constexpr double LitSpecular = 0.5;
// DefaultLit 표면 GBuffer 왕복의 ClearCoat 아래 법선 설정이다(DefaultLit은 D를 쓰지 않아 설정과
// 무관하다 — 32.4절 RS9a2, EncodeGBuffer·DecodeGBuffer는 설정을 늘 받는다).
constexpr bool DefaultLitBottomNormal = false;

// M_Wpo의 world position offset(cm)이다.
constexpr double WpoOffsetZ = 20.0;
// M_Masked의 clip 값(UE 기본 OpacityMaskClipValue 0.3333)이다.
constexpr double MaskClip = 0.3333;
// 시험 텍스처(16 × 16 사분면 — Checker.png·AlphaMask.png)의 한 변 texel 수다.
constexpr double TestTextureTexels = 16.0;
// 사분면 색(왼쪽 위·오른쪽 위·왼쪽 아래·오른쪽 아래 — Checker.png, sRGB 0·255라 선형 값도
// 같다)이다.
constexpr float CheckerQuadrants[4][3] = {
    {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
// 교체 텍스처(CheckerAlt.png — 둘째 장면이 M_UnlitTexture에 바꿔 끼운다)의 사분면 색이다.
constexpr float CheckerAltQuadrants[4][3] = {
    {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
// 공유 샘플러 머티리얼의 UV 타일링(TextureCoordinate uTiling·vTiling)이다.
constexpr double SharedSamplerTiling = 2.0;
// 사분면 마스크 값(AlphaMask.png byte / 255 — 선형)이다.
constexpr double MaskQuadrants[4] = {40.0 / 255.0, 100.0 / 255.0, 170.0 / 255.0, 230.0 / 255.0};
// 장면 색 대조 허용 오차(선형 채널 — RGBA16Float와 래스터 보간 여유)다.
constexpr float ColorTolerance = 0.01f;
// 엔진 기본 머티리얼(M_DefaultSurface)의 격자다: 칸 parity(floor(x/100)+floor(y/100)+floor(z/100))
// 짝수 0.2, 홀수 0.5(선형 emissive — Engine/SourceArt/Materials/M_DefaultSurface.rmaterial).
constexpr double DefaultGridCell = 100.0;
constexpr float DefaultGridColors[2] = {0.2f, 0.5f};
// 격자선에서 이 거리(cm — 300~550 cm 앞에서 한두 픽셀) 안은 경계로 본다.
constexpr double DefaultGridMargin = 4.0;
// 장면 크기(정사각 — 원근 90°)다.
constexpr int32 SceneSize = 256;
// 카메라 위치다(원점 근처 — 큰 월드 정밀도는 1부가 본다).
constexpr double CameraX = 100.0;
// 시험 프레임 번호의 시작이다.
constexpr uint64 FirstFrame = 1;
constexpr uint32 NoHit = 0xFFFF'FFFFu;
constexpr usize MaxPathBytes = 4096;

enum class Shape : uint8 {
    Cube,
    Plane
};

// 장면 D 인스턴스다. material이 Count면 section 머티리얼이 없다(엔진 기본 머티리얼로 그린다 —
// Renderer 23.6절 RS0b5).
struct SceneInstance {
    Shape shape = Shape::Cube;
    TestMaterial material = TestMaterial::UnlitConstant;
    Mat4d localToWorld;
    // 엔진 기본 머티리얼 벽 뒤에 숨은 인스턴스인가(occlusion 시험 — 27.8절, 화면에 안 보인다)다.
    bool behindWall = false;
    // contact shadow를 드리우지 않는가(34.2절 RS10e1 — RenderInstanceNoContactShadow, 장면 G류
    // 실행만 읽는다)다.
    bool noContactShadow = false;
    // 그림자 맵에 그리지 않는가(RenderInstanceCastShadow 끔 — 34.2절 RS10e2 장면 T, contact shadow
    // 시전 비트도 0이다, 장면 G류 실행만 읽는다)다.
    bool noCastShadow = false;
    // holdout인가(46.5절 HO2 — RenderInstanceAlphaHoldout, 장면 G류 실행만 읽는다)다.
    bool holdout = false;
};

Mat4d Place(const Vec3d& scale, const Rotator<double>& rotation, const Vec3d& offset) noexcept {
    return Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) *
           Mat4d::Translation(Vec3d(CameraX, 0.0, 0.0) + offset);
}

// 장면 D다(카메라 +X를 본다, 300 cm 앞 3 × 3 격자 — plane 한 변이 40 픽셀 남짓이라 타일링한
// 사분면도 경계를 빼고 대조할 픽셀이 남는다). Rotator(90, 0, 0) Plane은 앞면이 카메라를,
// Rotator(-90, 0, 0)은 뒷면이 카메라를 본다.
constexpr double Distance = 300.0;
constexpr double Column = 160.0;
constexpr double Row = 120.0;
const SceneInstance SceneD[] = {
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.8, 0.8, 0.8), Rotator<double>(), Vec3d(Distance, -Column, Row))},
    {Shape::Plane, TestMaterial::UnlitTexture,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, 0.0, Row))},
    {Shape::Plane, TestMaterial::Masked,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, Row))},
    {Shape::Plane, TestMaterial::TwoSided,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(-90.0, 0.0, 0.0), Vec3d(Distance, -Column, 0.0))},
    // 단면 머티리얼의 뒷면 — 그려지지 않아야 한다.
    {Shape::Plane, TestMaterial::UnlitConstant,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(-90.0, 0.0, 0.0), Vec3d(Distance, 0.0, 0.0))},
    {Shape::Plane, TestMaterial::SharedSampler,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, 0.0))},
    {Shape::Cube, TestMaterial::Wpo,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(Distance, -Column, -Row - WpoOffsetZ))},
    {Shape::Cube, TestMaterial::Pdo,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(Distance, 0.0, -Row))},
    {Shape::Plane, TestMaterial::SharedSamplerClamp,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, -Row))},
    // 머티리얼 없는 벽(엔진 기본 머티리얼 — 시야 전체 뒤, world x = 650 cm라 x 격자선을 피한다).
    {Shape::Plane, TestMaterial::Count,
     Place(Vec3d(12.0, 12.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(550.0, 0.0, 0.0))},
    // 벽 뒤(occlusion — 27.8절): 마스크 plane은 셋째 프레임부터 가려지고(머티리얼 depth P1·P2 간접
    // 경로), WPO cube는 bounds 밖으로 움직일 수 있어 늘 제출된다.
    {Shape::Plane, TestMaterial::Masked,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(750.0, 60.0, 0.0)), true},
    {Shape::Cube, TestMaterial::Wpo,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(750.0, -120.0, -WpoOffsetZ)), true}};
constexpr uint32 SceneDCount = sizeof(SceneD) / sizeof(SceneD[0]);
constexpr uint32 SceneDHiddenMasked = SceneDCount - 2;
constexpr uint32 SceneDHiddenWpo = SceneDCount - 1;

// 반사 capture 시험(30.3절 RS7b2)의 영향 반경(cm — 장면을 덮는다)이다.
constexpr double ReflectionCaptureTestRadius = 100000.0;
// 장면 U(35.2절 RS11a) 반사 capture의 카메라 앞 거리(cm — 장면 G 큐브 앞)다.
constexpr double IndirectSceneCaptureDistance = 250.0;
// 장면 U capture 밝기(UE Brightness — capture 몫이 Deferred specular occlusion 뒤에도 충분히
// 보이게)다.
constexpr double IndirectSceneCaptureBrightness = 4.0;

// 장면 B(둘째 장면 — 같은 그래프에 기록)다: 텍스처 머티리얼 plane 하나. 둘째 프레임에서 이 장면의
// packet이 M_UnlitTexture의 텍스처를 바꾼다.
const SceneInstance SceneB[] = {
    {Shape::Plane, TestMaterial::UnlitTexture,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, 0.0, 0.0))}};

// 장면 E directional이 오는 쪽(world — 광원을 향함)이다.
Vec3d SceneESunDirection() noexcept {
    return Vec3d(-1.0, 0.4, 0.6).TryNormalize().Value();
}

// pancaking caster(26.8절 RS3d)다: 벽 위 한 점(카메라 기준)에서 directional 쪽으로 단 깊이 범위
// ±max(R, 5000 cm) 밖에 둔 cube다(카메라 뒤 — 화면에 안 보인다).
constexpr double PancakeDistance = 6000.0;
// 장면 B 반사 capture 넷이 키운 cube array의 cube 수다(1 → 2 → 3 → 5 — 1.5^k, 30.3절 개정 212).
constexpr uint32 ReflectionCaptureTestCubes = 5;
constexpr double PancakeScale = 0.8;
const Vec3d PancakeWallTarget(500.0, 130.0, 110.0);

// 장면 E(광원 장면 — RS1d 24.5절, 같은 그래프의 셋째 장면)다: DefaultLit 벽 plane과 기운 cube.
// 인스턴스는 모두 그림자를 드리운다(RS3d 26.8절).
const SceneInstance SceneE[] = {
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(5.0, 5.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(500.0, 0.0, 0.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.8, 0.8, 0.8), Rotator<double>(20.0, 30.0, 10.0), Vec3d(350.0, -80.0, -40.0))},
    // near(10 cm) 바로 뒤 작은 plane(view z 12 cm — light grid Z 분포의 log2 인자가 0 이하인 깊이,
    // 0단이어야 한다).
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(0.06, 0.06, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(12.0, 7.0, -7.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(PancakeScale, PancakeScale, PancakeScale), Rotator<double>(),
           PancakeWallTarget + SceneESunDirection() * PancakeDistance)}};
constexpr uint32 SceneECount = sizeof(SceneE) / sizeof(SceneE[0]);
constexpr uint32 PancakeInstance = SceneECount - 1;

// 장면 E 다섯째 프레임에 더하는 투명 plane(28.3절 RS5b)이다: 카메라를 향한 plane 넷이 벽·cube
// 앞에서 서로 겹친다(그림자 없음). 뒤부터 Translucent·Additive·Modulate·AlphaComposite다.
const SceneInstance TranslucentPlanes[] = {
    {Shape::Plane, TestMaterial::Translucent,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(260.0, 30.0, -20.0))},
    {Shape::Plane, TestMaterial::Additive,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(240.0, -15.0, -25.0))},
    {Shape::Plane, TestMaterial::Modulate,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(220.0, 20.0, 25.0))},
    {Shape::Plane, TestMaterial::AlphaComposite,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(200.0, -30.0, 20.0))}};
constexpr uint32 TranslucentPlaneCount = sizeof(TranslucentPlanes) / sizeof(TranslucentPlanes[0]);
// 투명 plane 머티리얼 원본의 opacity다(M_Modulate는 opacity가 없다 — 쓰지 않는다).
// M_Translucent 0.35는 op ≠ 1 − op라 색 인자 뒤바뀜도 드러난다(28.3절 개정 226).
constexpr double TranslucentOpacity[TranslucentPlaneCount] = {0.35, 0.75, 1.0, 0.6};

// 장면 E 여섯째 프레임에 더하는 굴절 plane(28.4절 RS5c)이다: 투명 plane 앞, 화면에서 겹치지 않는
// 둘 — 카메라를 향한 2D offset plane과 yaw로 기운 IOR plane이다(그림자 없음).
// IOR plane yaw다. offset ≈ 4.97 × sin(yaw) 픽셀이라 24°는 약 2.02 픽셀로 point 표본이 texel 가운데
// 쪽에 놓인다(28.4.1절 리뷰 반영 — 2D offset plane은 경계 근처 경우, 이 plane은 일반 경우).
constexpr double DistortionIorPlaneYawDegrees = 24.0;
const SceneInstance DistortionPlanes[] = {
    {Shape::Plane, TestMaterial::Refraction2D,
     Place(Vec3d(0.6, 0.6, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(190.0, 35.0, -30.0))},
    {Shape::Plane, TestMaterial::RefractionIor,
     Place(Vec3d(0.6, 0.6, 1.0), Rotator<double>(90.0, DistortionIorPlaneYawDegrees, 0.0),
           Vec3d(185.0, -35.0, 30.0))}};
constexpr uint32 DistortionPlaneCount = sizeof(DistortionPlanes) / sizeof(DistortionPlanes[0]);
// 굴절 plane 머티리얼 원본의 방식과 Refraction 입력 xy다.
constexpr material::RefractionMethod DistortionMethods[DistortionPlaneCount] = {
    material::RefractionMethod::Offset2D, material::RefractionMethod::IndexOfRefraction};
constexpr double DistortionData[DistortionPlaneCount][2] = {{0.5, -0.3}, {1.33, 0.0}};

// 투명 블렌드 시험 머티리얼의 같은 값 AfterDOF 사본이다(28.4.2절 RS5c3 — 넷 밖은 그대로).
constexpr TestMaterial AfterDofCopyOf(TestMaterial material) noexcept {
    return material == TestMaterial::Translucent      ? TestMaterial::TranslucentAfterDof
           : material == TestMaterial::Additive       ? TestMaterial::AdditiveAfterDof
           : material == TestMaterial::Modulate       ? TestMaterial::ModulateAfterDof
           : material == TestMaterial::AlphaComposite ? TestMaterial::AlphaCompositeAfterDof
                                                      : material;
}

// 분리 반투명 pass 판정의 렌더러 pass 이름이다(Renderer/Private의 TraceScopeName 값).
constexpr const char* TranslucentPassLabel = "Renderer.Translucent";
constexpr const char* TranslucentAfterDofPassLabel = "Renderer.TranslucentAfterDOF";
constexpr const char* TranslucentAfterDofModulatePassLabel = "Renderer.TranslucentAfterDOFModulate";
constexpr const char* TranslucencyComposePassLabel = "Renderer.TranslucencyCompose";
constexpr const char* PostTranslucencyComposePassLabel = "Renderer.PostTranslucencyCompose";

// 그래프의 first번 pass부터 이름이 name인 pass 수다.
uint32 CountGraphPasses(const render::RenderGraph& graph, uint32 first, const char* name) noexcept {
    const StringView wanted(name);
    uint32 count = 0;
    for (uint32 index = first; index < graph.PassCount(); ++index) {
        count += graph.PassName(render::GraphPass{index}) == wanted ? 1u : 0u;
    }

    return count;
}

// 장면 E 광원이다(world, 카메라는 (CameraX, 0, 0)에서 +X를 본다): directional(태양 각지름 0.5357°),
// 역제곱 point(source 반경 5 cm), spot(25°), 지수 falloff point, lighting channel 1만인 point(채널
// 0 프리미티브에 닿지 않아야 한다). 광원 0–3은 그림자를 만든다(RS3d 26.8절).
constexpr uint32 SceneEShadowLightCount = 4;

render::RenderLightDesc SceneELight(uint32 index) noexcept {
    render::RenderLightDesc desc;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.castShadows = index < SceneEShadowLightCount;
    switch (index) {
    case 0:
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = SceneESunDirection();
        desc.tangent = Vec3d(0.0, 0.0, 1.0);
        desc.tangent = (desc.tangent - desc.direction * Dot(desc.tangent, desc.direction))
                           .TryNormalize()
                           .Value();
        desc.color = Vec3d(1.5, 1.4, 1.2);
        desc.sourceRadius = static_cast<float>(math::Sin(0.5 * math::DegreesToRadians(0.5357)));
        break;
    case 1:
        desc.position = Vec3d(250.0, 0.0, -120.0);
        desc.attenuationRadius = 800.0;
        desc.sourceRadius = 5.0f;
        desc.softSourceRadius = 8.0f;
        desc.color = Vec3d(60000.0, 50000.0, 40000.0);
        break;
    case 2: {
        desc.kind = render::RenderLightKind::Spot;
        desc.position = Vec3d(250.0, -150.0, 150.0);
        const Vec3d facing = Vec3d(250.0, 90.0, -200.0).TryNormalize().Value();
        desc.direction = -facing;
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.attenuationRadius = 700.0;
        const double cosOuter = math::Cos(math::DegreesToRadians(25.0));
        const double cosInner = math::Cos(math::DegreesToRadians(20.0));
        desc.cosOuterCone = static_cast<float>(cosOuter);
        desc.invCosConeDifference = static_cast<float>(1.0 / (cosInner - cosOuter));
        // 그림자를 빼먹으면 허용 오차를 넘을 만큼 밝다(RS3d 덮임 판정).
        desc.color = Vec3d(360000.0, 360000.0, 480000.0);
        break;
    }
    case 3:
        desc.position = Vec3d(420.0, -40.0, -120.0);
        desc.attenuationRadius = 250.0;
        desc.falloffExponent = 8.0f;
        desc.color = Vec3d(0.6, 0.3, 0.9);
        break;
    default:
        desc.position = Vec3d(420.0, 0.0, 0.0);
        desc.attenuationRadius = 400.0;
        desc.lightingChannels = 2;
        desc.color = Vec3d(1.0e6, 1.0e6, 1.0e6);
        break;
    }

    return desc;
}

constexpr uint32 SceneELightCount = 5;

// ---------------------------------------------------------------------------------------------
// CPU 참조
// ---------------------------------------------------------------------------------------------

// 맞은 곳이다(t, UV, 인스턴스).
struct Hit {
    double t = 1e300;
    double u = 0.0;
    double v = 0.0;
    uint32 instance = NoHit;
};

// 내장 메시의 앞면 부호다(Plane 첫 삼각형의 기하 법선이 +Z면 1 — 앞면은 +Z 쪽에서 보인다).
double FrontSign() noexcept {
    const render::BuiltinMeshData plane = render::GetBuiltinMeshData(render::BuiltinMesh::Plane);
    const float* a = plane.vertices[plane.indices[0]].position;
    const float* b = plane.vertices[plane.indices[1]].position;
    const float* c = plane.vertices[plane.indices[2]].position;
    const double z = (static_cast<double>(b[0]) - a[0]) * (static_cast<double>(c[1]) - a[1]) -
                     (static_cast<double>(b[1]) - a[1]) * (static_cast<double>(c[0]) - a[0]);
    return z > 0.0 ? 1.0 : -1.0;
}

Vec3d PositionOf(const render::BuiltinVertex& vertex) noexcept {
    return Vec3d(vertex.position[0], vertex.position[1], vertex.position[2]);
}

// local 광선과 메시 삼각형의 가장 가까운 교차다(Möller–Trumbore). twoSided가 아니면 앞면만 본다.
bool IntersectMesh(Shape shape, const Vec3d& origin, const Vec3d& direction, bool twoSided,
                   double frontSign, double& bestT, double& u, double& v,
                   Vec3d* faceNormal = nullptr, Span<double> vertexWeights = {}) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(
        shape == Shape::Cube ? render::BuiltinMesh::Cube : render::BuiltinMesh::Plane);
    bool found = false;
    for (usize index = 0; index + 2 < data.indices.Size(); index += 3) {
        const render::BuiltinVertex& a = data.vertices[data.indices[index]];
        const render::BuiltinVertex& b = data.vertices[data.indices[index + 1]];
        const render::BuiltinVertex& c = data.vertices[data.indices[index + 2]];
        const Vec3d pa = PositionOf(a);
        const Vec3d e1 = PositionOf(b) - pa;
        const Vec3d e2 = PositionOf(c) - pa;
        const Vec3d normal = Cross(e1, e2) * frontSign;
        if (!twoSided && Dot(normal, direction) >= 0.0) {
            continue;
        }

        const Vec3d p = Cross(direction, e2);
        const double det = Dot(e1, p);
        if (math::Abs(det) < 1e-12) {
            continue;
        }

        const double inverse = 1.0 / det;
        const Vec3d s = origin - pa;
        const double bu = Dot(s, p) * inverse;
        if (bu < 0.0 || bu > 1.0) {
            continue;
        }

        const Vec3d q = Cross(s, e1);
        const double bv = Dot(direction, q) * inverse;
        if (bv < 0.0 || bu + bv > 1.0) {
            continue;
        }

        const double t = Dot(e2, q) * inverse;
        if (t > 0.0 && t < bestT) {
            bestT = t;
            const double w = 1.0 - bu - bv;
            u = w * a.texCoord[0] + bu * b.texCoord[0] + bv * c.texCoord[0];
            v = w * a.texCoord[1] + bu * b.texCoord[1] + bv * c.texCoord[1];
            if (faceNormal != nullptr) {
                *faceNormal = normal;
            }

            // 맞은 삼각형의 정점별 무게중심 가중이다(다른 정점은 0 — vertexWeights는 정점 수 칸).
            if (vertexWeights.Size() == data.vertices.Size()) {
                for (double& weight : vertexWeights) {
                    weight = 0.0;
                }

                vertexWeights[data.indices[index]] += w;
                vertexWeights[data.indices[index + 1]] += bu;
                vertexWeights[data.indices[index + 2]] += bv;
            }

            found = true;
        }
    }

    return found;
}

uint32 QuadrantOf(double u, double v) noexcept {
    const double fu = u - math::Floor(u);
    const double fv = v - math::Floor(v);
    return (fu < 0.5 ? 0u : 1u) + (fv < 0.5 ? 0u : 2u);
}

// 공유 샘플러 머티리얼이 표본하는 UV다(타일링 뒤 wrap은 그대로 — QuadrantOf가 반복한다, clamp는
// [0, 1]로 자른다 — 가장자리 texel 연장).
void SampledUv(TestMaterial material, double& u, double& v) noexcept {
    if (material != TestMaterial::SharedSampler && material != TestMaterial::SharedSamplerClamp) {
        return;
    }

    u *= SharedSamplerTiling;
    v *= SharedSamplerTiling;
    if (material == TestMaterial::SharedSamplerClamp) {
        u = math::Clamp(u, 0.0, 1.0 - 1e-9);
        v = math::Clamp(v, 0.0, 1.0 - 1e-9);
    }
}

// UV가 사분면 경계·텍스처 가장자리(wrap 이웃)에서 margin texel(mip 0 단위 — 기본 한 texel, mip
// k를 읽으면 2^k) 안인가(필터·래스터 차이로 대조하지 않는다). clamp는 가장자리에서 이웃이 바뀌지
// 않아 사분면 경계만 본다.
bool NearTexelEdge(double u, double v, bool clamp, double margin = 1.0) noexcept {
    const double coordinates[2] = {(u - math::Floor(u)) * TestTextureTexels,
                                   (v - math::Floor(v)) * TestTextureTexels};
    for (const double coordinate : coordinates) {
        const double half = TestTextureTexels / 2.0;
        if (math::Abs(coordinate - half) < margin) {
            return true;
        }

        if (!clamp && (coordinate < margin || coordinate > TestTextureTexels - margin)) {
            return true;
        }
    }

    return false;
}

bool IsTwoSided(TestMaterial material) noexcept {
    return material == TestMaterial::TwoSided;
}

bool IsTextured(TestMaterial material) noexcept {
    return material == TestMaterial::UnlitTexture || material == TestMaterial::SharedSampler ||
           material == TestMaterial::SharedSamplerClamp;
}

// 픽셀 하나의 CPU 참조다: 맞은 인스턴스·UV와 기대 색. id는 경계 판정용(인스턴스 × 4 + 사분면).
struct PixelReference {
    uint32 id = NoHit;
    float color[3] = {};
    bool nearEdge = false;
    // 맞은 점의 view z와 카메라 거리(cm)다(PDO 깊이 확인).
    double viewZ = 0.0;
    double cameraDistance = 0.0;
    // 텍스처를 표본하는 픽셀이면 참이고, 표본 좌표(mip 0 texel 단위, 타일링 뒤 clamp 전 — 미분은
    // 주소 모드 전 좌표로 잰다)다.
    // sampleU·sampleV는 주소 모드를 넣은 표본 UV(경계 판정), clamp는 Clamp 주소인가다.
    bool sampled = false;
    bool clamp = false;
    double texelU = 0.0;
    double texelV = 0.0;
    double sampleU = 0.0;
    double sampleV = 0.0;
};

// 텍스처 표본 픽셀의 LOD 범위다(Renderer 33.4절 — 공유 샘플러 AnisotropicPoint 기준).
struct SampledLodRange {
    double low = 1e300;
    double high = -1e300;
    // 모호로 뺀 픽셀(최근접 mip 경계 근처·스치는 각·사분면이 사라지는 mip·이웃 없음) 수다.
    uint32 ambiguous = 0;
    uint32 sampled = 0;
};

// 최근접 mip 선택이 바뀌는 LOD 경계(x.5) 둘레에서 모호로 볼 폭이다.
constexpr double SampledLodBoundaryMargin = 0.05;
// 이 이방성 비보다 크면 구현마다 이방성 LOD가 달라 모호로 본다.
constexpr double SampledMaxIsotropicRatio = 1.5;
// 시험 텍스처(16 texel)의 사분면이 남는 마지막 mip이다(mip 3 = 2 × 2, mip 4는 평균 한 texel).
constexpr uint32 SampledLastQuadrantMip = 3;
// 장면 D가 렌더러에 주는 render.max_anisotropy다(장치 시작 값 4와 달라 전달을 확인한다).
constexpr uint32 SceneMaxAnisotropy = 8;
// 시험 텍스처(T_MaterialChecker·T_MaterialMask — NoMipmaps 쿠킹, 23.5절 RS0b3b)의 마지막 mip이다.
// 고른 mip은 이것으로 자른다. 지금은 0이라 mip 경계 여유 넓히기는 쓰이지 않고, 이웃이 없는
// 픽셀과 이방성 비가 큰 픽셀만 모호로 뺀다. mip 있는 시험 텍스처가 생기면 이 값만 바꾼다.
constexpr uint32 SampledTextureLastMip = 0;

// 픽셀 (x, y) 중심을 지나는 광선이다(카메라 상대 translated world — near 평면의 점과 그 너머 방향).
void PixelCenterRay(const render::RenderView& view, int32 x, int32 y, Vec3d& origin,
                    Vec3d& direction) noexcept {
    const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
    const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
    const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
    const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w, nearClip.z / nearClip.w);
    const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w, midClip.z / midClip.w);
    origin = view.viewToTranslatedWorld.TransformPoint(nearView);
    direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
}

// 텍스처 표본 픽셀이 읽을 mip을 CPU로 정해 경계 여유와 모호를 고친다(Renderer 33.4절). 머티리얼
// 텍스처는 공유 샘플러 AnisotropicPoint(최근접 mip)로 읽는다.
// - 미분: 같은 인스턴스의 오른쪽(없으면 왼쪽)·아래(없으면 위) 이웃 픽셀의 texel 좌표 차다(하드웨어
//   2 × 2 quad 미분과 같은 차분).
// - LOD 범위: 등방 LOD log2(긴 축)이 위 끝, 이방성 LOD log2(긴 축 / ceil(비), 비는 16까지)가 아래
//   끝이다. 위 끝을 SampledLodBoundaryMargin만큼 올려 고른 최근접 mip이 경계 여유를 정한다(아래
//   끝의 mip은 더 좁은 여유라 위 끝 여유 안이다).
// - 모호: 이웃이 없음, 이방성 비 > SampledMaxIsotropicRatio, 범위 안 mip이 사분면이 사라지는 mip
//   넘음이다. 나머지는 고른 가장 큰 mip k의 texel 폭 2^k로 경계 여유를 넓힌다.
void MarkSampledMips(int32 width, int32 height, Array<PixelReference>& pixels,
                     SampledLodRange* range) noexcept {
    const auto at = [&](int32 x, int32 y) noexcept -> const PixelReference* {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return nullptr;
        }

        return &pixels[static_cast<usize>(y) * width + x];
    };
    const auto sameSurface = [](const PixelReference& first,
                                const PixelReference* second) noexcept {
        return second != nullptr && second->sampled && second->id / 4 == first.id / 4;
    };
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            PixelReference& pixel = pixels[static_cast<usize>(y) * width + x];
            if (!pixel.sampled) {
                continue;
            }

            if (range != nullptr) {
                ++range->sampled;
            }

            const PixelReference* right = at(x + 1, y);
            const PixelReference* left = at(x - 1, y);
            const PixelReference* below = at(x, y + 1);
            const PixelReference* above = at(x, y - 1);
            const PixelReference* horizontal = sameSurface(pixel, right)  ? right
                                               : sameSurface(pixel, left) ? left
                                                                          : nullptr;
            const PixelReference* vertical = sameSurface(pixel, below)   ? below
                                             : sameSurface(pixel, above) ? above
                                                                         : nullptr;
            if (horizontal == nullptr || vertical == nullptr) {
                pixel.nearEdge = true;
                if (range != nullptr) {
                    ++range->ambiguous;
                }

                continue;
            }

            const double dux = horizontal->texelU - pixel.texelU;
            const double dvx = horizontal->texelV - pixel.texelV;
            const double duy = vertical->texelU - pixel.texelU;
            const double dvy = vertical->texelV - pixel.texelV;
            const double lengthX = math::Sqrt(dux * dux + dvx * dvx);
            const double lengthY = math::Sqrt(duy * duy + dvy * dvy);
            const double major = math::Max(lengthX, lengthY);
            const double minor = math::Max(math::Min(lengthX, lengthY), 1e-12);
            const double ratio = major / minor;
            const double isotropic = platform::PlatformMath::Log2(math::Max(major, 1e-12));
            const double anisotropic = platform::PlatformMath::Log2(math::Max(
                major / math::Ceil(math::Min(ratio, double{graphics::MaxMaxAnisotropy})), 1e-12));
            if (range != nullptr) {
                range->low = math::Min(range->low, anisotropic);
                range->high = math::Max(range->high, isotropic);
            }

            // 최근접 mip(LOD 반올림, 음수는 mip 0)의 범위다.
            const auto nearestMip = [](double lod) noexcept {
                return lod <= 0.5 ? 0u : static_cast<uint32>(math::Floor(lod + 0.5));
            };
            const uint32 highestMip =
                math::Min(nearestMip(isotropic + SampledLodBoundaryMargin), SampledTextureLastMip);
            if (ratio > SampledMaxIsotropicRatio || highestMip > SampledLastQuadrantMip) {
                pixel.nearEdge = true;
                if (range != nullptr) {
                    ++range->ambiguous;
                }

                continue;
            }

            if (highestMip > 0) {
                const double margin = static_cast<double>(1u << highestMip);
                pixel.nearEdge = pixel.nearEdge ||
                                 NearTexelEdge(pixel.sampleU, pixel.sampleV, pixel.clamp, margin);
            }
        }
    }
}

// unlitTexture는 M_UnlitTexture가 묶은 텍스처의 사분면 색이다(교체 전 체커, 교체 뒤 CheckerAlt).
// lod가 있으면 텍스처 표본 픽셀의 LOD 범위를 넣는다.
void ReferenceScene(const render::RenderView& view, Span<const SceneInstance> instances,
                    const float (&unlitTexture)[4][3], Array<PixelReference>& out,
                    SampledLodRange* lod = nullptr) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            PixelReference& pixel = out[static_cast<usize>(y) * width + x];
            pixel = PixelReference{};
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            Hit best;
            for (usize index = 0; index < instances.Size(); ++index) {
                const SceneInstance& instance = instances[index];
                Mat4d world = instance.localToWorld;
                if (instance.material == TestMaterial::Wpo) {
                    world = world * Mat4d::Translation(Vec3d(0.0, 0.0, WpoOffsetZ));
                }

                const Mat4d inverse = (world * toCameraRelative).TryInverse().Value();
                double t = best.t;
                double u = 0.0;
                double v = 0.0;
                if (!IntersectMesh(instance.shape, inverse.TransformPoint(origin),
                                   inverse.TransformVector(direction),
                                   IsTwoSided(instance.material), frontSign, t, u, v)) {
                    continue;
                }

                if (instance.material == TestMaterial::Masked &&
                    MaskQuadrants[QuadrantOf(u, v)] < MaskClip) {
                    continue;
                }

                best = Hit{t, u, v, static_cast<uint32>(index)};
            }

            if (best.instance == NoHit) {
                continue;
            }

            const SceneInstance& instance = instances[best.instance];
            const Vec3d hitPoint = origin + direction * best.t;
            pixel.viewZ = view.translatedWorldToView.TransformPoint(hitPoint).z;
            pixel.cameraDistance = hitPoint.Length();
            if (instance.material == TestMaterial::Count) {
                // 엔진 기본 머티리얼: 월드 위치 격자 parity다(id = 인스턴스 × 4 + parity).
                const Vec3d world = hitPoint + view.cameraLocation;
                const double cells[3] = {math::Floor(world.x / DefaultGridCell),
                                         math::Floor(world.y / DefaultGridCell),
                                         math::Floor(world.z / DefaultGridCell)};
                const int64 sum = static_cast<int64>(cells[0] + cells[1] + cells[2]);
                const uint32 parity = static_cast<uint32>(sum & 1);
                pixel.id = best.instance * 4 + parity;
                const double coordinates[3] = {world.x, world.y, world.z};
                for (const double coordinate : coordinates) {
                    const double offset =
                        coordinate - math::Floor(coordinate / DefaultGridCell) * DefaultGridCell;
                    pixel.nearEdge = pixel.nearEdge || offset < DefaultGridMargin ||
                                     offset > DefaultGridCell - DefaultGridMargin;
                }

                for (int channel = 0; channel < 3; ++channel) {
                    pixel.color[channel] = DefaultGridColors[parity];
                }

                continue;
            }

            double u = best.u;
            double v = best.v;
            SampledUv(instance.material, u, v);
            const uint32 quadrant = QuadrantOf(u, v);
            const bool textured = IsTextured(instance.material);
            const bool masked = instance.material == TestMaterial::Masked;
            pixel.id = best.instance * 4 + (textured || masked ? quadrant : 0);
            pixel.nearEdge =
                (textured || masked) &&
                NearTexelEdge(u, v, instance.material == TestMaterial::SharedSamplerClamp);
            if (textured || masked) {
                const double tiling = instance.material == TestMaterial::SharedSampler ||
                                              instance.material == TestMaterial::SharedSamplerClamp
                                          ? SharedSamplerTiling
                                          : 1.0;
                pixel.sampled = true;
                pixel.clamp = instance.material == TestMaterial::SharedSamplerClamp;
                pixel.texelU = best.u * tiling * TestTextureTexels;
                pixel.texelV = best.v * tiling * TestTextureTexels;
                pixel.sampleU = u;
                pixel.sampleV = v;
            }

            const float* color =
                !textured ? ConstantEmissive[static_cast<uint32>(instance.material)]
                : instance.material == TestMaterial::UnlitTexture ? unlitTexture[quadrant]
                                                                  : CheckerQuadrants[quadrant];
            for (int channel = 0; channel < 3; ++channel) {
                pixel.color[channel] = color[channel];
            }
        }
    }

    MarkSampledMips(view.bufferSize.x, view.bufferSize.y, out, lod);
}

// 대조 id 수다(인스턴스 × 사분면, 배경 NoHit은 마지막 칸).
constexpr usize CompareIds = SceneDCount * 4 + 1;

usize CompareIdOf(uint32 id) noexcept {
    return id < CompareIds ? id : CompareIds - 1;
}

// 대조 결과다. 경계 픽셀(이웃 id가 다르거나 텍스처 경계 근처)은 따로 센다: 한 픽셀 밀린 래스터는
// 안쪽 대조를 지나도 경계 어긋남 비율을 올린다.
struct ColorComparison {
    uint32 mismatches = 0;
    uint32 compared = 0;
    uint32 background = 0;
    uint32 boundary = 0;
    uint32 boundaryMismatches = 0;
    uint32 perIdCompared[CompareIds] = {};
};

bool SameColor(Span<const uint16> halves, usize pixel, const float (&expected)[3],
               float (&actual)[3]) noexcept {
    bool same = true;
    for (int channel = 0; channel < 3; ++channel) {
        actual[channel] = Float16{halves[pixel * 4 + channel]}.ToFloat();
        same = same && math::Abs(actual[channel] - expected[channel]) <= ColorTolerance;
    }

    return same;
}

// 경계(이웃 8 픽셀의 id가 다름)와 텍스처 경계 근처를 빼고 장면 색을 대조한다.
ColorComparison CompareColors(const char* label, const render::RenderView& view,
                              Span<const uint16> halves,
                              Span<const PixelReference> reference) noexcept {
    const int32 width = view.bufferSize.x;
    ColorComparison result;
    uint32 firstId = NoHit;
    uint32 firstIdCount = 0;
    // id마다 어긋난 수다.
    uint32 perId[CompareIds] = {};
    int32 minX = width;
    int32 maxX = -1;
    int32 minY = view.bufferSize.y;
    int32 maxY = -1;
    for (int32 y = 1; y + 1 < view.bufferSize.y; ++y) {
        for (int32 x = 1; x + 1 < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            const PixelReference& expected = reference[pixel];
            bool boundary = expected.nearEdge;
            for (int32 dy = -1; dy <= 1 && !boundary; ++dy) {
                for (int32 dx = -1; dx <= 1 && !boundary; ++dx) {
                    boundary =
                        reference[static_cast<usize>(y + dy) * width + x + dx].id != expected.id;
                }
            }

            float actual[3];
            const bool same = SameColor(halves, pixel, expected.color, actual);
            if (boundary) {
                ++result.boundary;
                result.boundaryMismatches += same ? 0u : 1u;
                continue;
            }

            ++result.compared;
            ++result.perIdCompared[CompareIdOf(expected.id)];
            result.background += expected.id == NoHit ? 1u : 0u;
            if (!same) {
                if (result.mismatches < 4) {
                    printf(
                        "    %s (%d, %d) id %u: (%.4f, %.4f, %.4f) expected (%.4f, %.4f, %.4f)\n",
                        label, x, y, expected.id, actual[0], actual[1], actual[2],
                        expected.color[0], expected.color[1], expected.color[2]);
                }

                ++result.mismatches;
                ++perId[CompareIdOf(expected.id)];
                // 어긋난 픽셀의 범위(인스턴스·사분면 id마다 첫 id만)다 — 진단.
                if (firstId == NoHit || firstId == expected.id) {
                    firstId = expected.id;
                    minX = x < minX ? x : minX;
                    maxX = x > maxX ? x : maxX;
                    minY = y < minY ? y : minY;
                    maxY = y > maxY ? y : maxY;
                    ++firstIdCount;
                }
            }
        }
    }

    if (result.mismatches != 0) {
        printf("    %s: id %u has %u mismatches in x %d-%d, y %d-%d\n", label, firstId,
               firstIdCount, minX, maxX, minY, maxY);
        for (usize id = 0; id < CompareIds; ++id) {
            if (perId[id] != 0) {
                printf("    %s: id %u mismatches %u\n", label, static_cast<uint32>(id), perId[id]);
            }
        }
    }

    return result;
}

// ---------------------------------------------------------------------------------------------
// GPU 자원
// ---------------------------------------------------------------------------------------------

// 장치 자원을 잇지 못한 예약 handle을 테이블에서 뺀다(실패 경로 — 장치 자원이 없어 바로 뺀다).
void AbandonHandle(render::RenderHandleTable& handles, render::RenderHandle handle) noexcept {
    if (handles.BeginRetire(handle)) {
        (void)handles.Remove(handle);
    }
}

Result<render::RenderHandle> MakeBuffer(graphics::Device& device,
                                        render::RenderHandleTable& handles,
                                        graphics::BufferUsage usage,
                                        Span<const uint8> bytes) noexcept {
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = usage;
    auto buffer = device.CreateBuffer(desc, bytes);
    if (!buffer) {
        return Result<render::RenderHandle>::Failure(buffer.Error());
    }

    auto handle = handles.Reserve(render::RenderResourceKind::Buffer);
    if (!handle || !handles.BindBuffer(handle.Value(), buffer.Value())) {
        device.Retire(buffer.Value());
        if (handle) {
            AbandonHandle(handles, handle.Value());
        }

        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

int8 SnormByte(double value) noexcept {
    const double clamped = value < -1.0 ? -1.0 : (value > 1.0 ? 1.0 : value);
    return static_cast<int8>(math::Round(clamped * 127.0));
}

// 면 법선(local)의 tangent다: X 축을 면에 투영한다(면이 X 축에 가까우면 Y 축). 면 안 모든 정점이
// 같은 값이라 보간해도 그대로이고, 큐브·평면 면에서는 축 벡터라 Byte4Snorm에 정확히 들어간다 —
// CPU 참조가 tangent 공간 머티리얼 법선(ClearCoat 아래 법선, 32.4절 RS9a2)을 같은 기저로 world로
// 바꾼다.
Vec3d FaceTangent(const Vec3d& normal) noexcept {
    constexpr double AxisLimit = 0.9;
    const Vec3d axis =
        math::Abs(normal.x) < AxisLimit ? Vec3d(1.0, 0.0, 0.0) : Vec3d(0.0, 1.0, 0.0);
    return (axis - normal * Dot(axis, normal)).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
}

// 머티리얼 pass용 메시다(21.5절 location 테이블): 위치·UV는 내장 정점 버퍼(stride 36, offset 0·12),
// tangent·법선은 따로 만든 Byte4Snorm 버퍼(면 법선, tangent는 FaceTangent — w = 1), 색은 없다(공용
// 기본 stream 흰색).
struct MaterialMesh {
    render::RenderHandle vertices;
    render::RenderHandle basis;
    render::RenderHandle indices;
    uint32 vertexCount = 0;
    uint32 indexCount = 0;
    render::RenderVertexStreamDesc streams[4];
    render::RenderMeshSection section;
};

Result<void> MakeMaterialMesh(graphics::Device& device, render::RenderHandleTable& handles,
                              Allocator& allocator, render::BuiltinMesh shape,
                              MaterialMesh& out) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(shape);
    // 정점마다 tangent(4 byte) 다음 법선(4 byte)이다. 면 법선은 그 정점을 쓰는 첫 삼각형에서
    // 얻는다.
    Array<uint8> basis(allocator);
    if (!basis.TryResize(data.vertices.Size() * 8)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double frontSign = FrontSign();
    for (usize index = 0; index + 2 < data.indices.Size(); index += 3) {
        const Vec3d a = PositionOf(data.vertices[data.indices[index]]);
        const Vec3d e1 = PositionOf(data.vertices[data.indices[index + 1]]) - a;
        const Vec3d e2 = PositionOf(data.vertices[data.indices[index + 2]]) - a;
        const Vec3d normal = (Cross(e1, e2) * frontSign).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        const Vec3d tangent = FaceTangent(normal);
        for (usize corner = 0; corner < 3; ++corner) {
            uint8* bytes = basis.Data() + static_cast<usize>(data.indices[index + corner]) * 8;
            const int8 values[8] = {
                SnormByte(tangent.x), SnormByte(tangent.y), SnormByte(tangent.z), SnormByte(1.0),
                SnormByte(normal.x),  SnormByte(normal.y),  SnormByte(normal.z),  SnormByte(1.0)};
            memcpy(bytes, values, sizeof(values));
        }
    }

    auto vertices =
        MakeBuffer(device, handles, graphics::BufferUsage::Vertex | render::MeshBufferReadUsage,
                   Span<const uint8>(reinterpret_cast<const uint8*>(data.vertices.Data()),
                                     data.vertices.Size() * sizeof(render::BuiltinVertex)));
    // 메시 버퍼는 compute가 raw로 읽는다(36.2절 VC2 — voxel화).
    auto tangentBasis = MakeBuffer(
        device, handles, graphics::BufferUsage::Vertex | render::MeshBufferReadUsage, basis.View());
    auto indices =
        MakeBuffer(device, handles, graphics::BufferUsage::Index | render::MeshBufferReadUsage,
                   Span<const uint8>(reinterpret_cast<const uint8*>(data.indices.Data()),
                                     data.indices.Size() * sizeof(uint16)));
    if (!vertices || !tangentBasis || !indices) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    out.vertices = vertices.Value();
    out.basis = tangentBasis.Value();
    out.indices = indices.Value();
    out.vertexCount = static_cast<uint32>(data.vertices.Size());
    out.indexCount = static_cast<uint32>(data.indices.Size());
    const render::RenderBufferRef vertexRef{out.vertices.slot};
    const render::RenderBufferRef basisRef{out.basis.slot};
    out.streams[0] = {vertexRef, 0, sizeof(render::BuiltinVertex), graphics::VertexFormat::Float3,
                      0};
    out.streams[1] = {basisRef, 0, 8, graphics::VertexFormat::Byte4Snorm, 1};
    out.streams[2] = {basisRef, 4, 8, graphics::VertexFormat::Byte4Snorm, 2};
    out.streams[3] = {vertexRef, 12, sizeof(render::BuiltinVertex), graphics::VertexFormat::Float2,
                      3};
    out.section = render::RenderMeshSection{0, out.indexCount};
    return Result<void>::Success();
}

render::RenderMeshDesc MeshDescOf(const MaterialMesh& mesh, bool plane) noexcept {
    render::RenderMeshDesc desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(mesh.streams, 4);
    desc.indices.buffer = render::RenderBufferRef{mesh.indices.slot};
    desc.sections = Span<const render::RenderMeshSection>(&mesh.section, 1);
    desc.bounds.extent = plane ? Vec3d(50.0, 50.0, 0.0) : Vec3d(50.0, 50.0, 50.0);
    desc.bounds.sphereRadius = plane ? 70.72 : 86.61;
    desc.texCoordCount = 1;
    desc.vertexCount = mesh.vertexCount;
    return desc;
}

// 쿠킹 텍스처를 장치에 올려 handle 테이블에 잇는다(lane 없이 — RenderBase 6.5절 업로드 입력 경로).
struct UploadedTexture {
    ObjectHandle object;
    render::RenderHandle handle;
    material::MaterialTextureExtent extent;
    // GPU mip 수와 쿠킹 swizzle(rect source texture — 32.14.5절 RS9e2c)이다.
    uint32 mips = 0;
    graphics::ChannelSwizzle swizzle;
};

Result<Span<const uint8>> ReadBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

Result<render::RenderHandle> UploadTexture(graphics::Device& device,
                                           render::RenderHandleTable& handles, Allocator& allocator,
                                           const Texture& texture, const Package& package,
                                           uint32& outMips,
                                           graphics::ChannelSwizzle& outSwizzle) noexcept {
    PlatformTextureSource converted(allocator);
    auto made = MakePlatformTextureSource(texture.platformData, &ReadBulk,
                                          const_cast<Package*>(&package), converted);
    if (!made) {
        return Result<render::RenderHandle>::Failure(made.Error());
    }

    auto handle = handles.Reserve(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<render::RenderHandle>::Failure(handle.Error());
    }

    render::CookedTextureIssue issue = render::CookedTextureIssue::None;
    auto upload =
        render::PrepareCookedTexture(allocator, converted.source, device, handle.Value(), &issue);
    if (!upload) {
        printf("    texture upload rejected: %s (%s)\n", render::CookedTextureIssueName(issue),
               graphics::PixelFormatName(converted.source.format));
        AbandonHandle(handles, handle.Value());
        return Result<render::RenderHandle>::Failure(upload.Error());
    }

    outMips = upload.Value().desc.mipLevels;
    outSwizzle = converted.swizzle;
    auto created = device.CreateTexture(upload.Value().desc, upload.Value().pixels.View());
    if (!created || !handles.BindTexture(handle.Value(), created.Value())) {
        if (created) {
            device.Retire(created.Value());
        }

        AbandonHandle(handles, handle.Value());
        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

// lane 없는 회수 경로다(RenderHandle.h — BeginRetire → 장치 Retire, GPU 완료 뒤 Remove).
void RetireHandle(graphics::Device& device, render::RenderHandleTable& handles,
                  render::RenderHandle handle, Array<render::RenderHandle>& removals) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto retired = handles.BeginRetire(handle);
    Check(retired.IsOk() && !retired.Value().deferred, "handles retire without leases");
    if (retired) {
        render::ReleaseRetiredResource(device, handle, retired.Value());
        (void)removals.TryPushBack(handle);
    }
}

// ---------------------------------------------------------------------------------------------
// 장면 실행
// ---------------------------------------------------------------------------------------------

// 시험 머티리얼 하나의 profile 칸을 담는 고정 배열 크기다(지금 시험 머티리얼은 칸이 많아야 하나 —
// 이 크기를 넘는 머티리얼은 로드 실패로 알린다).
constexpr uint32 MaxTestMaterialProfiles = 4;

// 쿠킹 콘텐츠에서 읽은 subsurface profile 하나다(에셋 id와 설정 값 복사).
struct LoadedProfile {
    AssetId asset;
    material::SubsurfaceProfileSettings settings;
};

// 읽어 들인 머티리얼과 텍스처다(엔진 에셋 런타임 — lease가 상주를 붙잡는다).
struct LoadedContent {
    explicit LoadedContent(Allocator& allocator) noexcept
        : textures(allocator), textureRefs{Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator)},
          profiles(allocator), profileAdds(allocator) {
        static_assert(TestMaterialCount == 77, "LoadedContent initializes one array per material");
    }

    // 쿠킹 콘텐츠가 읽은 머티리얼이다(그 콘텐츠의 범위 밖은 null — FillMaterialAdds가 건너뛴다).
    const Material* materials[TestMaterialCount] = {};
    // 엔진 기본 머티리얼(EngineDefaultSurfaceMaterialId — /Engine 마운트, 모든 쿠킹에 든다)이다.
    const Material* engineDefault = nullptr;
    Array<UploadedTexture> textures;
    Array<render::RenderTextureRef> textureRefs[TestMaterialCount];
    // 교체 텍스처(T_MaterialCheckerAlt)다 — 둘째 장면 packet이 M_UnlitTexture에 넣는다.
    render::RenderTextureRef swapTexture;
    // 체커(T_MaterialChecker)다 — 장면 O 텍스처 판의 rect source texture(32.14.5절 RS9e2c)다.
    UploadedTexture checkerTexture;
    // 장면 P IES profile 셋(32.14.6절 RS9e3 — /Game/Ies, IesSceneProfileCount 순)과 그 쿠킹
    // texel(R16F → float, CPU 참조)이다.
    UploadedTexture iesTextures[IesSceneProfileCount];
    Array<float>* iesValues[IesSceneProfileCount] = {};
    // 머티리얼들이 쓰는 subsurface profile이다(Renderer 32.6.12절 — 에셋마다 하나, 머티리얼 순으로
    // 처음 나온 차례, 렌더러 id는 SlotHandle{위치, 1}). 월드 경로(MaterialRenderCache)와 같은
    // 규칙으로 푼다(ResolveMaterialReferenceTables·BuildMaterialProfileTable).
    Array<LoadedProfile> profiles;
    // 장면 packet마다 머티리얼 추가와 함께 싣는 profile 추가다(settings는 profiles를 가리킨다 —
    // profiles를 다 채운 뒤 만든다). profile 머티리얼은 같은 packet까지 그 profile이 추가되어야
    // 받아들여진다.
    Array<render::RenderSubsurfaceProfileAdd> profileAdds;
    // 머티리얼의 artifact 주인 번호 공간 순 profile id와 수다(FillMaterialAdds가 desc에 준다).
    render::RenderSubsurfaceProfileId profileIds[TestMaterialCount][MaxTestMaterialProfiles] = {};
    uint32 profileCounts[TestMaterialCount] = {};
    // 프로젝트 쿠킹 매니페스트의 ClearCoat 아래 법선 설정이다(Renderer 32.4절 RS9a2 — 렌더러
    // RendererGpuDesc에 그대로 넘긴다).
    bool clearCoatBottomNormal = false;
    // 같은 매니페스트의 Eye 홍채 법선 설정이다(Renderer 32.10.4절 RS9b5b).
    bool irisNormal = false;
    // 쿠킹 매니페스트 Forward+ screen-space 반사 설정이다(34.2절 RS10d).
    bool forwardScreenSpaceReflections = false;
    // 내장 자원 팩(엔진 렌더 자원 — 렌더러 GPU desc의 noise 시스템 텍스처 출처,
    // Renderer 21.13절)이다.
    const render::BuiltinResources* builtins = nullptr;
};

material::MaterialTextureExtent TextureExtentOf(void* user,
                                                render::RenderTextureRef texture) noexcept {
    const LoadedContent& content = *static_cast<const LoadedContent*>(user);
    for (const UploadedTexture& uploaded : content.textures) {
        if (uploaded.handle.slot == texture.slot) {
            return uploaded.extent;
        }
    }

    return material::MaterialTextureExtent{};
}

// 시험 머티리얼의 렌더 id다(Count — 머티리얼 없음 — 는 null).
render::RenderMaterialId MaterialIdOf(TestMaterial material) noexcept {
    return material == TestMaterial::Count
               ? render::RenderMaterialId{}
               : render::RenderMaterialId{SlotHandle{static_cast<uint32>(material), 1}};
}

// 엔진 기본 머티리얼의 렌더 id다(시험 머티리얼 다음 index).
constexpr render::RenderMaterialId EngineDefaultMaterialId{SlotHandle{TestMaterialCount, 1}};

// TestContent의 subsurface profile 수다(SP_SkinDefault·SP_SkinCustom — 장면 I, SP_Transmission —
// 두 판 두께 계단).
constexpr usize TestContentProfileCount = 3;

// LoadedContent::profiles 위치의 렌더러 profile id다.
render::RenderSubsurfaceProfileId ProfileIdAt(usize position) noexcept {
    return render::RenderSubsurfaceProfileId{SlotHandle{static_cast<uint32>(position), 1}};
}

// 머티리얼 object(시험 머티리얼 index)의 profile 테이블을 월드 경로와 같은 규칙으로 풀어
// content.profiles(에셋마다 하나)와 그 머티리얼의 profile id에 넣는다(Renderer 32.6.12절). 실패는
// 원인을 찍고 거짓이다(풀기 실패, override — 시험 머티리얼은 Material이라 없다, 칸 수 상한, 할당).
// 에셋 Registry 접근 범위 안에서 부른다.
bool LoadMaterialProfiles(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle object, Allocator& allocator, uint32 index,
                          LoadedContent& content) noexcept {
    MaterialReferenceTables tables(allocator);
    MaterialProfileTable table(allocator);
    if (auto resolved = ResolveMaterialReferenceTables(registry, access, object, tables);
        !resolved) {
        printf("    material %s reference tables failed to resolve (%s)\n", MaterialPaths[index],
               ErrorCodeName(resolved.Error()));
        return false;
    }

    if (auto built = BuildMaterialProfileTable(registry, access, tables.subsurfaceProfiles.View(),
                                               object, table);
        !built) {
        printf("    material %s profile table failed to build (%s)\n", MaterialPaths[index],
               ErrorCodeName(built.Error()));
        return false;
    }

    if (!table.overrideProfile.IsNull() || table.assets.Size() > MaxTestMaterialProfiles) {
        printf("    material %s has %zu profile slots (override %s) - the test host takes at most "
               "%u and no override\n",
               MaterialPaths[index], table.assets.Size(),
               table.overrideProfile.IsNull() ? "none" : "set", MaxTestMaterialProfiles);
        return false;
    }

    for (usize slot = 0; slot < table.assets.Size(); ++slot) {
        usize position = 0;
        while (position < content.profiles.Size() &&
               content.profiles[position].asset != table.assets[slot]) {
            ++position;
        }

        if (position == content.profiles.Size() && !content.profiles.TryPushBack(LoadedProfile{
                                                       table.assets[slot], table.settings[slot]})) {
            printf("    material %s profile list could not grow\n", MaterialPaths[index]);
            return false;
        }

        content.profileIds[index][slot] = ProfileIdAt(position);
    }

    content.profileCounts[index] = static_cast<uint32>(table.assets.Size());
    return true;
}

// 화면 AO 프레임 수다(30.4절 RS7c1·개정 121·RS7c3): 품질 50의 level 3·1, 품질 100(level 3·셰이더
// 품질 4), 품질 10(level 1·셰이더 품질 1), 기본 설정 + GTAO 두 프레임(Deferred만 — Forward+ view는
// GTAO 요청을 보지 않고 SSAO다. 첫째는 앞이 SSAO라 흰 이력, 둘째는 첫째 시간 필터 출력이 이력 —
// RS7c3b), 벽을 M_LitOccluded로 바꾸고 광원을 뺀 장면의 기본 설정(level 2 — min·곱 구별).
constexpr uint32 AmbientOcclusionFrameCount = 7;
constexpr uint32 AmbientOcclusionGtaoFrame = 4;
constexpr uint32 AmbientOcclusionGtaoHistoryFrame = 5;
constexpr uint32 AmbientOcclusionOccludedFrame = AmbientOcclusionFrameCount - 1;
constexpr float AmbientOcclusionHighQuality = 100.0f;
constexpr float AmbientOcclusionLowQuality = 10.0f;

// 시험용 그림자 설정이다(RS3d 26.8절): local 해상도(상한 1024)가 fade 해상도보다 작아 fade
// alpha < 1이고, local texel 배율 2배로 256 픽셀 장면에서도 local 그림자가 대조할 만한 해상도다.
// depth prepass 실행은 4096 atlas(강등 없음), prepass 없는 실행은 2048 atlas(두 view CSM 여덟
// 1024 타일만으로 넘쳐 강등이 늘 일어남)다.
constexpr uint32 TestShadowAtlasSize = 4096;
constexpr uint32 TestShadowSmallAtlasSize = 2048;
constexpr uint32 TestShadowCsmResolution = 1024;
constexpr uint32 TestShadowMaxResolution = 1024;
constexpr uint32 TestShadowFadeResolution = 2048;
constexpr float TestShadowTexelsPerPixelScale = 2.0f;

// 장면 E 광원 하나의 그림자(렌더러 그림자 프레임·Forward+ view 광원 데이터에서 읽음)다.
struct LitShadow {
    bool cast = false;
    // 광원 데이터 칸 6의 fade alpha다.
    float fade = 1.0f;
    // local: 면들 가운데 가장 작은 안쪽 해상도와 cot(반화각)이다.
    uint32 inner = 0;
    double cotHalfFov = 1.0;
};

// Forward+ view의 CSM 단 하나(분할과 world texel)다.
struct LitCascade {
    double splitFar = 0.0;
    double fadePlane = 0.0;
    double texel = 0.0;
};

// 읽지 못한 culling 마커다.
constexpr uint32 NoCullingFlag = 0xFFFF'FFFFu;

// 넷째 프레임에 장면 E에 넣는 height fog다(28.2절 RS5a — 두 층·시작 거리·방향성·최대 불투명도를
// 모두 쓴다). 카메라 높이(0) 근처라 장면 물체와 하늘이 모두 눈에 띄게 흐려진다.
render::RenderHeightFogDesc SceneEFog() noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = 0.0008f;
    fog.heightFalloff[0] = 0.0005f;
    fog.height[0] = -50.0;
    fog.density[1] = 0.0003f;
    fog.heightFalloff[1] = 0.002f;
    fog.height[1] = 150.0;
    fog.inscatteringColor = Vec3d(0.3, 0.4, 0.5);
    fog.directionalInscatteringColor = Vec3d(0.5, 0.4, 0.2);
    fog.directionalInscatteringExponent = 4.0f;
    fog.directionalInscatteringStartDistance = 100.0f;
    fog.startDistance = 50.0f;
    fog.maxOpacity = 0.9f;
    return fog;
}

// 일곱째 프레임에 장면 E에 넣는 sky atmosphere다(28.5절 RS5d2 — UE 기본 대기를 InternalInit로 바꾼
// 값). AP 시작 깊이를 0으로 줄여 가까운 장면 물체도 AP 조회 경로를 거치고, 카메라를 지면 위
// SceneEAtmosphereAltitudeKm에 둔다(행성 반경 6360 km에서 float 위치는 약 0.25 m 단위라 지면 바로
// 위 카메라는 GPU float과 CPU double 대조가 지면 교차에서 갈린다 — UE도 같은 float 한계다).
constexpr double SceneEAtmosphereAltitudeKm = 1.0;

// 다섯째 프레임 투명 plane의 instance generation이다(일곱째 프레임이 빼고 아홉째가 하나 큰
// generation으로 다시 더한다 — RenderScene은 뺀 행에 더 새 generation만 받는다).
constexpr uint32 SceneERemovedGeneration = 1;

render::RenderSkyAtmosphereDesc SceneEAtmosphere() noexcept {
    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331);
    atmosphere.mieScattering = Vec3d(0.003996, 0.003996, 0.003996);
    atmosphere.mieAbsorption = Vec3d(0.000444, 0.000444, 0.000444);
    atmosphere.mieExtinction = atmosphere.mieScattering + atmosphere.mieAbsorption;
    atmosphere.absorptionExtinction = Vec3d(0.00065, 0.001881, 0.000085);
    atmosphere.absorptionDensity0LayerWidth = 25.0f;
    atmosphere.absorptionDensity0LinearTerm = 1.0f / 15.0f;
    atmosphere.absorptionDensity0ConstantTerm = 1.0f - 25.0f / 15.0f;
    atmosphere.absorptionDensity1LinearTerm = -1.0f / 15.0f;
    atmosphere.absorptionDensity1ConstantTerm = 1.0f + 25.0f / 15.0f;
    atmosphere.groundAlbedo = Vec3d(0.4, 0.4, 0.4);
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -6360.0 - SceneEAtmosphereAltitudeKm);
    atmosphere.aerialPerspectiveStartDepthKm = 0.0f;
    return atmosphere;
}

// 열째 프레임의 sky light다(30.2절 RS7a2): 대기·안개 없이(위 반구 검정) 아래 반구 단색만
// capture하는 알려진 환경이다(real-time 아님 — 노출 1, 작은 cube).
constexpr uint32 SceneESkyLightResolution = 32;
// 장면 capture sky(30.3절 RS7b5c2)의 줄인 문턱이다(벽 400 cm보다 가깝다 — 벽이 찍힌다).
constexpr double SkyLightNearThreshold = 20.0;
// 장면 E 반사 capture(30.3절 RS7b3)다: 벽·cube 앞 sphere(반경 250 — 벽에 fade 띠)와 겹치는 회전
// box(yaw 20°, 비균일 scale, 전환 60 cm, offset). 반경 오름차순이라 sphere가 위다.
constexpr double SceneEBoxCaptureYawDegrees = 20.0;

render::RenderReflectionCaptureDesc SceneESphereCapture() noexcept {
    render::RenderReflectionCaptureDesc desc;
    desc.position = Vec3d(CameraX + 300.0, 60.0, 40.0);
    desc.influenceRadius = 250.0;
    desc.brightness = 1.5;
    return desc;
}

render::RenderReflectionCaptureDesc SceneEBoxCapture() noexcept {
    render::RenderReflectionCaptureDesc desc;
    desc.shape = render::RenderReflectionCaptureShape::Box;
    desc.position = Vec3d(CameraX + 380.0, -50.0, 0.0);
    desc.captureOffset = Vec3d(-20.0, 10.0, 0.0);
    desc.boxScales = Vec3d(150.0, 200.0, 150.0);
    desc.influenceRadius = desc.boxScales.Length();
    desc.boxTransitionDistance = 60.0;
    // yaw 20°(+Z 축, 행 벡터 — UE FRotationMatrix의 yaw 몫)다.
    const double yaw = math::DegreesToRadians(SceneEBoxCaptureYawDegrees);
    const double c = math::Cos(yaw);
    const double s = math::Sin(yaw);
    const Mat4d rotation = Mat4d::FromRows(Vec4d(c, s, 0.0, 0.0), Vec4d(-s, c, 0.0, 0.0),
                                           Vec4d(0.0, 0.0, 1.0, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0));
    const Mat4d localToWorld = Mat4d::Scale(desc.boxScales) * rotation;
    desc.worldToBox = localToWorld.TryInverse().Value();
    return desc;
}

render::RenderSkyLightDesc SceneESkyLight() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.color = Vec3d(1.5, 1.2, 1.0);
    sky.lowerHemisphereIsBlack = true;
    sky.lowerHemisphereColor = Vec3d(0.6, 0.45, 0.3);
    sky.lowerHemisphereCoverage = 1.0;
    sky.capturePosition = Vec3d(CameraX, 0.0, 0.0);
    sky.realTimeCapture = false;
    sky.cubemapResolution = SceneESkyLightResolution;
    return sky;
}

// 일곱째 프레임의 대기 광원(번호 0)이다: 아무것도 비추지 않는 directional(lighting channel 없음 —
// 장면 색은 둘째 프레임과 같다)이고 낮은 해가 벽 뒤 왼쪽에 있다(원반은 벽에 가린다). 우선순위가
// 낮아 CSM·안개 방향성 광원은 그대로 광원 0이다.
constexpr uint32 SceneEAtmosphereLightRow = SceneELightCount;

render::RenderLightDesc SceneEAtmosphereLight() noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(1.0, -0.35, 0.12).TryNormalize().Value();
    desc.tangent =
        (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
            .TryNormalize()
            .Value();
    desc.color = Vec3d(8.0, 8.0, 8.0);
    desc.sourceRadius = static_cast<float>(math::Sin(0.5 * math::DegreesToRadians(0.5357)));
    desc.lightingChannels = 0;
    desc.forwardShadingPriority = -1;
    desc.atmosphereSunLightIndex = 0;
    return desc;
}

// 대기 광원 1(28.9절 RS5g2)이다: 광원 0과 다른 쪽 높은 하늘의 directional이고 아무것도 비추지
// 않는다(lighting channel 없음·그림자 없음 — 표면 색·그림자 대조를 바꾸지 않는다). 우선순위가
// 광원 0보다 낮아 안개 방향성 광원(대기 광원 0)과 CSM은 그대로다. 원반은 없다(원반은 28.5절이
// 본다). 행은 decal 시험 광원 뒤다.
constexpr uint32 SceneESecondAtmosphereLightRow =
    SceneEAtmosphereLightRow + 1 + DecalTestLightCount;

render::RenderLightDesc SceneESecondAtmosphereLight() noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(-0.45, 0.55, 0.7).TryNormalize().Value();
    desc.tangent =
        (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
            .TryNormalize()
            .Value();
    desc.color = Vec3d(4.0, 4.0, 4.0);
    desc.lightingChannels = 0;
    desc.castShadows = false;
    desc.forwardShadingPriority = -2;
    desc.atmosphereSunLightIndex = 1;
    return desc;
}

// 장면 E 대기 프레임의 대기 광원 둘(CPU 참조)이다. withSecond가 거짓이면 광원 1이 없다(비공허
// 대조 — 광원 1을 뺀 값과 달라야 한다).
void SceneEAtmosphereLights(render::SkyAtmosphereLight (&out)[render::RenderAtmosphereLightCount],
                            bool withSecond = true) noexcept {
    const render::RenderLightDesc sun = SceneEAtmosphereLight();
    const render::RenderLightDesc second = SceneESecondAtmosphereLight();
    out[0] = render::MakeSkyAtmosphereLight(&sun);
    out[1] = render::MakeSkyAtmosphereLight(withSecond ? &second : nullptr);
}

// 한 번의 장면 실행 결과다(장면 D view 하나).
// packet view 수다(반사 capture face view — 30.3절 RS7b2 — 를 뺀다).
usize PacketViewCount(const render::Renderer& renderer) noexcept {
    usize count = 0;
    for (const render::RenderViewResult& view : renderer.Views()) {
        count += view.reflectionCapture ? 0u : 1u;
    }

    return count;
}

struct SceneRun {
    explicit SceneRun(Allocator& allocator) noexcept
        : depth(allocator), color(allocator), swappedColor(allocator), litColor(allocator),
          deferredColor(allocator), deferredLitColor(allocator), litDepth(allocator),
          deferredLitDepth(allocator), gbufferA(allocator), foggedLit(allocator),
          foggedDeferredLit(allocator), translucentLit(allocator),
          translucentDeferredLit(allocator), distortedLit(allocator),
          distortedDeferredLit(allocator), distortedUnseparatedLit(allocator),
          distortedUnseparatedDeferredLit(allocator), distortedAfterDofLit(allocator),
          distortedAfterDofDeferredLit(allocator), skyLit(allocator), skyDeferredLit(allocator),
          skyTransmittance(allocator), skyMultiScattering(allocator), skyViewLut(allocator),
          skyAerialPerspective(allocator), skyDistantLight(allocator), skyLightLit(allocator),
          skyLightDeferredLit(allocator), skyLightCube(allocator), skyLightIrradiance(allocator),
          sceneECaptureArray(allocator), captureViewColor(allocator), captureFaces(allocator),
          skyFoggedLit(allocator), skyFoggedDeferredLit(allocator), skyTranslucentLit(allocator),
          skyTranslucentDeferredLit(allocator), skyNearCube(allocator),
          ambientOcclusion{
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator)},
          ambientOcclusionBaseline(allocator), ambientOcclusionOccludedBaseline(allocator),
          forwardAmbientOcclusion{
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator), AmbientOcclusionFrameReadback(allocator),
              AmbientOcclusionFrameReadback(allocator)},
          forwardAmbientOcclusionBaseline(allocator),
          forwardAmbientOcclusionOccludedBaseline(allocator), decalBaseline(allocator),
          decals(allocator), forwardDecalBaseline(allocator), forwardDecals(allocator),
          ambientOcclusionDecalBaseline(allocator), ambientOcclusionDecals(allocator),
          forwardAmbientOcclusionDecalBaseline(allocator), forwardAmbientOcclusionDecals(allocator),
          captureDecalBaseline(allocator), captureDecals(allocator) {
    }

    // 렌더러에 준 render.max_anisotropy(SceneMaxAnisotropy)를 장치 한도로 자른 기대값과, 장면을
    // 그린 뒤 장치 기본 이방성이다(Renderer 33.2절 — AddScenePasses가 장치에 준다).
    uint32 expectedMaxAnisotropy = 0;
    uint32 deviceMaxAnisotropy = 0;

    render::RenderView view;
    // 둘째 프레임(교체를 같은 그래프의 뒷 장면이 적용 — 교체 전 텍스처)이다.
    Array<uint8> depth;
    Array<uint8> color;
    // 셋째 프레임(교체 뒤 텍스처)의 장면 색이다.
    Array<uint8> swappedColor;
    // 둘째 프레임 장면 E(광원 장면)의 장면 색과 view다.
    Array<uint8> litColor;
    render::RenderView litView;
    // 같은 프레임의 Deferred view(25.5절 RS2c — 같은 카메라, 같은 packet)다: 장면 D·E 장면 색, 장면
    // E 두 경로의 깊이(D32FloatS8Uint의 깊이 plane — float)와 Deferred GBufferA(RGB10A2Unorm).
    Array<uint8> deferredColor;
    Array<uint8> deferredLitColor;
    Array<uint8> litDepth;
    Array<uint8> deferredLitDepth;
    Array<uint8> gbufferA;
    // 넷째 프레임(장면 E에 안개 — 28.2절)의 두 경로 장면 색과 view 안개 상수다.
    Array<uint8> foggedLit;
    Array<uint8> foggedDeferredLit;
    render::HeightFogConstants fogConstants[2];
    bool fogViews = false;
    // 다섯째 프레임(장면 E에 투명 plane 넷 — 28.3절)의 두 경로 장면 색과 투명 batch 수다.
    Array<uint8> translucentLit;
    Array<uint8> translucentDeferredLit;
    uint32 translucentBatches[2] = {};
    // 여섯째 프레임(장면 E에 굴절 plane 둘 — 28.4절, 분리 반투명 켬 — 28.4.1절)의 두 경로 장면 색과
    // 굴절 batch 수, 그 둘째 판(분리 끔)의 두 경로 장면 색이다.
    Array<uint8> distortedLit;
    Array<uint8> distortedDeferredLit;
    Array<uint8> distortedUnseparatedLit;
    Array<uint8> distortedUnseparatedDeferredLit;
    // 셋째 판(투명 plane을 AfterDOF 사본으로 바꾸고 분리 끔 — 28.4.2절 RS5c3)의 두 경로 장면 색과
    // 그 그래프의 장면 E pass 판정이다: 셋째 판에 AfterDOF·AfterDOFModulate pass가 있고 Standard
    // 투명 pass가 없는가, 둘째 판에 Standard 투명 pass가 있고 AfterDOFModulate pass가 없는가.
    Array<uint8> distortedAfterDofLit;
    Array<uint8> distortedAfterDofDeferredLit;
    bool afterDofPasses = false;
    bool unseparatedPasses = false;
    uint32 distortionBatches[2] = {};
    // 일곱째 프레임(장면 E에 sky atmosphere — 28.5절 RS5d2, 안개·투명·굴절 plane은 뺐다)의 두 경로
    // 장면 색, view 대기 값과 Forward view의 LUT 다섯(RGBA16Float — 먼 하늘빛 1×1은 28.8절
    // RS5g)이다.
    Array<uint8> skyLit;
    Array<uint8> skyDeferredLit;
    Array<uint8> skyTransmittance;
    Array<uint8> skyMultiScattering;
    Array<uint8> skyViewLut;
    Array<uint8> skyAerialPerspective;
    Array<uint8> skyDistantLight;
    render::SkyAtmosphereViewData skyViews[2];
    bool skyFrameViews = false;
    // 여덟째 프레임(일곱째 + 안개 — 28.5절 RS5d3)과 아홉째 프레임(여덟째 + 투명 plane 넷)의 두 경로
    // 장면 색, 여덟째 프레임 view 안개 상수, 아홉째 프레임 투명 batch 수다.
    // 열째 프레임(둘째 프레임 장면 + sky light — 30.2절 RS7a2)의 두 경로 장면 색, 장면 sky light
    // capture(convolved cube mip마다 RGBA16Float, SH 8×1 RGBA32Float)와 view preExposure다.
    Array<uint8> skyLightLit;
    Array<uint8> skyLightDeferredLit;
    Array<uint8> skyLightCube;
    Array<uint8> skyLightIrradiance;
    // 렌더러가 고른 PreintegratedGF 형식(같은 규칙 — 30.2절, RG16Unorm 능력)이다.
    graphics::PixelFormat preintegratedGfFormat = graphics::PixelFormat::RG16Unorm;
    // 반사 capture 프레임(30.3절 RS7b2): 장면 B view(capture 위치 = 카메라)의 장면 색·view와 장면
    // cube array의 capture slot 0 mip 0 여섯 면(RGBA16Float), cube 크기, capture job이 있었는가다.
    // 장면 E sky light 프레임의 반사 capture 둘(30.3절 RS7b3 — 셰이딩 순서 desc·slot)과 cube array
    // 전체 mip readback(mip마다 cube × 6면), cube 수·크기다.
    render::RenderReflectionCaptureDesc sceneECaptures[2];
    uint32 sceneECaptureSlots[2] = {};
    uint32 sceneECaptureCount = 0;
    Array<uint8> sceneECaptureArray;
    uint32 sceneECaptureCubes = 0;
    uint32 sceneECaptureSize = 0;
    Array<uint8> captureViewColor;
    render::RenderView captureView;
    Array<uint8> captureFaces;
    uint32 captureSize = 0;
    // 장면 B cube array의 cube 수(둘째 capture 뒤 2 — 확장 복사)다.
    uint32 captureCubes = 0;
    bool captureJob = false;
    uint32 skyLightCubeSize = 0;
    bool skyLightViews = false;
    Array<uint8> skyFoggedLit;
    Array<uint8> skyFoggedDeferredLit;
    Array<uint8> skyTranslucentLit;
    Array<uint8> skyTranslucentDeferredLit;
    // 문턱을 줄인 프레임의 장면 capture sky cube mip 0(30.3절 RS7b5c2 — 문턱 밖 메시가 찍힌다)과 그
    // 프레임이 sky face view를 가졌는가다.
    Array<uint8> skyNearCube;
    uint32 skyNearCubeSize = 0;
    bool skyNearViews = false;
    render::HeightFogConstants skyFogConstants[2];
    bool skyFogViews = false;
    uint32 skyTranslucentBatches[2] = {};
    // 장면 E 그림자(RS3d 26.8절)다.
    LitShadow shadows[SceneELightCount];
    // view마다(0 Forward+, 1 Deferred — 각자 CSM) 단이다.
    LitCascade cascades[2][render::MaxShadowCascades];
    // 셋째 프레임 장면 D view 0의 occlusion 여부와 벽 뒤 인스턴스 마커(27.8절 — 없으면 NoFlag)다.
    bool sceneDOcclusion = false;
    uint32 hiddenMaskedFlag = NoCullingFlag;
    uint32 hiddenWpoFlag = NoCullingFlag;
    uint32 cascadeCount[2] = {};
    // 작은 atlas(강등 경로) 실행인가다.
    bool smallShadowAtlas = false;
    // DBuffer decal 허용(render.dbuffer — 30.5절 개정 148)이다. prepass 끔 실행은 끈다: Forward+
    // view가 prepass 없이 그리는 경로를 그대로 보고, 끔이면 base color·법선 decal을 그리지 않음을
    // 본다(켬이면 Forward+ view는 늘 prepass다).
    bool dbufferDecals = true;
    // 화면 AO 프레임(30.4절 RS7c1 — 장면 E Deferred view, AmbientOcclusionFrameCount)과 AO를 끈
    // 기준 프레임의 Deferred 장면 색 둘(앞 넷의 기준, M_LitOccluded 프레임의 기준)이다.
    AmbientOcclusionFrameReadback ambientOcclusion[AmbientOcclusionFrameCount];
    Array<uint8> ambientOcclusionBaseline;
    Array<uint8> ambientOcclusionOccludedBaseline;
    // 같은 프레임의 장면 E Forward+ view 몫(30.4절 RS7c2)이다.
    AmbientOcclusionFrameReadback forwardAmbientOcclusion[AmbientOcclusionFrameCount];
    Array<uint8> forwardAmbientOcclusionBaseline;
    Array<uint8> forwardAmbientOcclusionOccludedBaseline;
    // decal 기준 프레임과 decal 프레임(30.5절 RS7d2b — 장면 E Deferred view, RS7d3b — Forward+
    // view)이다.
    DecalFrameReadback decalBaseline;
    DecalFrameReadback decals;
    DecalFrameReadback forwardDecalBaseline;
    DecalFrameReadback forwardDecals;
    // AO 기준 프레임과 AO decal 프레임(30.5절 RS7d4 — 두 view)이다.
    DecalFrameReadback ambientOcclusionDecalBaseline;
    DecalFrameReadback ambientOcclusionDecals;
    DecalFrameReadback forwardAmbientOcclusionDecalBaseline;
    DecalFrameReadback forwardAmbientOcclusionDecals;
    // capture decal 두 프레임(30.5절 RS7d5 — decal 없이·decal과 함께 다시 찍은 sphere capture)이다.
    CaptureDecalReadback captureDecalBaseline;
    CaptureDecalReadback captureDecals;
    bool ok = false;
};

// AO 프레임 export 자리(30.4절 RS7c1·RS7c3)다. velocity는 GTAO 시간 필터가 있는 출력만 낸다. 시간
// 필터 출력은 렌더러가 이력으로 export하므로 자리 11은 비워 두고 RendererGpu::LatestGtaoHistory로
// 읽는다.
constexpr uint32 AmbientOcclusionExportCount = 13;
constexpr uint32 AmbientOcclusionVelocityExport = 12;

// 장면 E view 출력의 AO 단계를 export한다(없는 level·Forward+의 GBuffer는 null 그대로).
bool ExportAmbientOcclusion(
    render::RenderGraph& graph, const render::RendererSceneOutput& output,
    render::RenderHandle (&exported)[AmbientOcclusionExportCount]) noexcept {
    const render::GraphTexture textures[AmbientOcclusionExportCount] = {
        output.sceneColor,
        output.depth,
        output.gbufferA,
        output.screenAmbientOcclusion,
        output.ambientOcclusionSetup[0],
        output.ambientOcclusionSetup[1],
        output.ambientOcclusionStep[0],
        output.ambientOcclusionStep[1],
        output.gbufferC,
        output.ambientOcclusionGtaoCombined,
        output.ambientOcclusionGtaoFiltered,
        render::GraphTexture{},
        output.ambientOcclusionGtaoTemporal.IsNull() ? render::GraphTexture{} : output.velocity};
    for (uint32 index = 0; index < AmbientOcclusionExportCount; ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

// AO 프레임 export와 그 view의 최신 HZB를 읽는다(크기는 view 계획 — 실패하면 present 거짓).
void ReadAmbientOcclusion(graphics::Device& device, render::RenderHandleTable& handles,
                          const render::RendererGpu& gpu, render::RenderSceneId scene,
                          const render::RenderHandle (&exported)[AmbientOcclusionExportCount],
                          AmbientOcclusionFrameReadback& out) noexcept {
    const render::RenderView& view = out.view;
    out.present = render::PlanAmbientOcclusion(view.post, view.bufferSize, view.viewRectMin,
                                               view.renderSize, view.renderPath, out.plan);
    const usize pixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
    if (!out.screenExpected) {
        // prepass 없는 Forward+ view는 화면 AO가 없어 장면 색만 읽는다(30.4절 RS7c2).
        auto color = handles.Texture(exported[0]);
        out.present = out.present && color && out.color.TryResize(pixels * 4 * sizeof(uint16)) &&
                      device.ReadTexture(color.Value(), 0, 0, out.color.View()).IsOk();
        if (!out.present) {
            printf("    ambient occlusion scene color readback failed\n");
        }

        return;
    }

    // Forward+는 GBuffer가 없다(깊이 재구성 법선). GTAO 단계는 gtao 계획만이다.
    const usize gbufferPixels = out.plan.normalFromDepth ? 0 : pixels;
    const usize gtaoPixels = out.plan.gtao ? pixels : 0;
    // velocity는 historyReset view에 없다(export도 null).
    const usize velocityPixels =
        out.plan.gtao && !exported[AmbientOcclusionVelocityExport].IsNull() ? pixels : 0;
    // 시간 필터 출력은 렌더러 이력 handle이다(export 자리는 비어 있다).
    const render::RenderHandle temporalHandle =
        out.plan.gtao ? gpu.LatestGtaoHistory(scene, view.id) : render::RenderHandle{};
    struct Read {
        Array<uint8>* bytes;
        usize size;
    };
    const auto setupBytes = [&](uint32 level) noexcept {
        return out.plan.config.levels >= static_cast<int32>(level) + 2
                   ? static_cast<usize>(out.plan.setup[level].extent.x) *
                         out.plan.setup[level].extent.y
                   : usize{0};
    };
    const Read reads[AmbientOcclusionExportCount] = {
        {&out.color, pixels * 4 * sizeof(uint16)},
        {&out.depth, pixels * sizeof(float)},
        {&out.gbufferA, gbufferPixels * sizeof(uint32)},
        {&out.screen, pixels * 4},
        {&out.setup[0], setupBytes(0) * 4 * sizeof(uint16)},
        {&out.setup[1], setupBytes(1) * 4 * sizeof(uint16)},
        {&out.step[0], setupBytes(0) * 4},
        {&out.step[1], setupBytes(1) * 4},
        {&out.gbufferC, gbufferPixels * 4},
        {&out.gtaoCombined, gtaoPixels * 4},
        {&out.gtaoFiltered, gtaoPixels * 4},
        {&out.gtaoTemporal, 0},
        {&out.velocity, velocityPixels * 2 * sizeof(uint16)}};
    for (uint32 index = 0; index < AmbientOcclusionExportCount && out.present; ++index) {
        if (reads[index].size == 0) {
            out.present = exported[index].IsNull();
            continue;
        }

        auto texture = handles.Texture(exported[index]);
        out.present = texture && reads[index].bytes->TryResize(reads[index].size) &&
                      device.ReadTexture(texture.Value(), 0, 0, reads[index].bytes->View()).IsOk();
    }

    // 스텐실 plane(plane 1 — 30.5절 RS7d0)이다. 위 깊이 readback은 float 깊이
    // plane(D32FloatS8Uint)을 전제하므로 다른 형식(D24 대체)이면 해석이 틀려 실패로 알린다.
    if (out.present && gpu.SceneDepthFormat() != graphics::PixelFormat::D32FloatS8Uint) {
        printf("    ambient occlusion depth readback needs D32FloatS8Uint scene depth (got %s)\n",
               graphics::PixelFormatName(gpu.SceneDepthFormat()));
        out.present = false;
    }

    if (out.present) {
        auto depthTexture = handles.Texture(exported[1]);
        out.present = depthTexture && out.stencil.TryResize(pixels) &&
                      device.ReadTexture(depthTexture.Value(), 0, 1, out.stencil.View()).IsOk();
    }

    if (out.present && out.plan.gtao) {
        auto temporal = handles.Texture(temporalHandle);
        out.present = !temporalHandle.IsNull() && temporal &&
                      out.gtaoTemporal.TryResize(gtaoPixels * 4) &&
                      device.ReadTexture(temporal.Value(), 0, 0, out.gtaoTemporal.View()).IsOk();
    }

    const render::RendererHzbHandles hzb = gpu.LatestHzb(scene, view.id);
    auto furthest = handles.Texture(hzb.furthest);
    out.hzbSize = hzb.size;
    out.present =
        out.present && !hzb.IsNull() && furthest &&
        ReadAmbientOcclusionHzb(device, furthest.Value(), gpu.HzbPixelFormat(), hzb.size, out.hzb);
    if (!out.present) {
        printf("    ambient occlusion frame readback failed (levels %d)\n", out.plan.config.levels);
    }
}

// capture decal 프레임의 다시 찍은 capture(이번 프레임 job 하나 — 장면 E sphere)의 mip 0 여섯 면을
// 읽는다(30.5절 RS7d5). 장면 E가 마지막 ApplyFrame이라 ReflectionCaptures()가 그 장면 값이다.
void ReadCaptureDecalFrame(graphics::Device& device, render::RenderHandleTable& handles,
                           const render::RendererGpu& gpu, const render::Renderer& renderer,
                           render::RenderSceneId scene, CaptureDecalReadback& out) noexcept {
    out.present = false;
    const render::ReflectionCaptureFrame& frame = renderer.ReflectionCaptures();
    const render::RendererGpu::ReflectionCaptureHandles captures =
        gpu.LatestReflectionCaptures(scene);
    auto cubeArray = handles.Texture(captures.cubeArray);
    if (frame.jobs.Size() != 1 || !cubeArray || captures.size == 0 ||
        frame.jobs[0].slot >= captures.cubes) {
        printf("    capture decal frame: %u capture jobs, cube array %s, %u cubes\n",
               static_cast<uint32>(frame.jobs.Size()), cubeArray ? "present" : "missing",
               captures.cubes);
        return;
    }

    const usize faceBytes = usize{captures.size} * captures.size * 4 * sizeof(uint16);
    const usize cubeBytes = faceBytes * render::CubeFaceCount;
    Array<uint8> all(out.faces.GetAllocator());
    if (!all.TryResize(cubeBytes * captures.cubes) ||
        !device.ReadTexture(cubeArray.Value(), 0, 0, all.View()).IsOk() ||
        !out.faces.TryResize(cubeBytes)) {
        printf("    capture decal frame: cube array readback failed\n");
        return;
    }

    memcpy(out.faces.Data(), all.Data() + cubeBytes * frame.jobs[0].slot, cubeBytes);
    out.size = captures.size;
    out.position = frame.jobs[0].capturePosition;
    out.present = true;
}

// 장면 E 그림자 프레임을 읽어 확인한다(RS3d 26.8절): 모든 그림자 view가 놓이고(작은 atlas 실행은
// 강등이 있고 넉넉한 atlas 실행은 없다), 그림자 광원 넷이 view 0 광원 데이터에 그림자 view를 갖고
// local fade alpha는 (0, 1)이다.
void ReadLitShadows(const render::Renderer& renderer, SceneRun& out) noexcept {
    const render::ShadowFrame& frame = renderer.Shadows();
    bool placed = !frame.views.IsEmpty();
    out.cascadeCount[0] = 0;
    out.cascadeCount[1] = 0;
    for (const render::ShadowViewSetup& setup : frame.views) {
        placed = placed && setup.placed;
        if (setup.kind == render::ShadowViewKind::Cascade) {
            if (setup.viewIndex < 2 && setup.index < render::MaxShadowCascades) {
                const uint32 viewIndex = setup.viewIndex;
                LitCascade& cascade = out.cascades[viewIndex][setup.index];
                cascade.splitFar = setup.cascade.splitFar;
                cascade.fadePlane = setup.cascade.fadePlane;
                cascade.texel = 2.0 * setup.halfWidth / setup.innerResolution;
                out.cascadeCount[viewIndex] = setup.index + 1 > out.cascadeCount[viewIndex]
                                                  ? setup.index + 1
                                                  : out.cascadeCount[viewIndex];
            }

            continue;
        }

        if (setup.lightRow < SceneELightCount) {
            LitShadow& shadow = out.shadows[setup.lightRow];
            shadow.inner = shadow.inner == 0 || setup.innerResolution < shadow.inner
                               ? setup.innerResolution
                               : shadow.inner;
            shadow.cotHalfFov = setup.cotHalfFov;
        }
    }

    const uint32 atlasSize = out.smallShadowAtlas ? TestShadowSmallAtlasSize : TestShadowAtlasSize;
    const bool packed = frame.atlas.size == atlasSize && frame.atlas.dropped == 0 && placed &&
                        (frame.atlas.demoted > 0) == out.smallShadowAtlas;
    Check(packed, "the scene E shadow atlas places every shadow view and demotes only when small");
    if (!packed) {
        printf("    scene E shadow atlas %u, demoted %u, dropped %u:", frame.atlas.size,
               frame.atlas.demoted, frame.atlas.dropped);
        for (const render::ShadowViewSetup& setup : frame.views) {
            printf(" [kind %u light %u view %u tile %u%s]", static_cast<uint32>(setup.kind),
                   setup.lightRow, setup.viewIndex, setup.tileResolution,
                   setup.placed ? "" : " unplaced");
        }

        printf("\n");
    }

    // view마다 광원 데이터의 그림자 칸(RS3d 리뷰 — 두 view는 각자 CSM): directional은 그 view의
    // cascade 데이터(PackShadowViewData 그대로)를, local은 두 view가 같은 수·fade를 가리킨다.
    bool viewData = PacketViewCount(renderer) == 2;
    for (usize viewIndex = 0; viewData && viewIndex < renderer.Views().Size(); ++viewIndex) {
        const render::RenderViewResult& result = renderer.Views()[viewIndex];
        const Span<const shader::ShaderFloat4> data = result.lightGrid.forwardLightData.View();
        const shader::ShaderFloat4 sun = data[6];
        const usize base = static_cast<usize>(sun.x);
        uint32 cascades = 0;
        for (const render::ShadowViewSetup& setup : frame.views) {
            if (setup.kind != render::ShadowViewKind::Cascade || setup.viewIndex != viewIndex) {
                continue;
            }

            shader::ShaderFloat4 packed[render::ShadowViewFloat4Count];
            render::PackShadowViewData(setup, SceneELight(setup.lightRow), renderer.ShadowConfig(),
                                       result.view.cameraLocation, frame.atlas.size, packed);
            const usize at = base + static_cast<usize>(setup.index) * render::ShadowViewFloat4Count;
            viewData = viewData && at + render::ShadowViewFloat4Count <= data.Size() &&
                       memcmp(&data[at], packed, sizeof(packed)) == 0;
            ++cascades;
        }

        viewData = viewData && result.lights.directional.Size() == 1 &&
                   static_cast<uint32>(sun.y) == cascades && cascades > 0;
        const Span<const shader::ShaderFloat4> first =
            renderer.Views()[0].lightGrid.forwardLightData.View();
        for (uint32 index = 0; index < result.lightGrid.localCount; ++index) {
            const usize at = (1 + index) * render::ForwardLightFloat4Count + 6;
            viewData = viewData &&
                       result.lights.local[index] == renderer.Views()[0].lights.local[index] &&
                       data[at].y == first[at].y && data[at].z == first[at].z;
        }
    }

    Check(viewData, "each scene E view points its directional shadow at its own cascades and "
                    "shares the local shadows");
    const render::RenderViewResult& view = renderer.Views()[0];
    const auto cell = [&](usize slot) noexcept {
        return view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + 6];
    };
    usize slot = 0;
    for (const uint32 row : view.lights.directional) {
        const shader::ShaderFloat4 shadow = cell(slot++);
        if (row < SceneELightCount) {
            out.shadows[row].cast = shadow.y > 0.0f;
            out.shadows[row].fade = shadow.z;
        }
    }

    for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
        const uint32 row = view.lights.local[index];
        const shader::ShaderFloat4 shadow = cell(slot++);
        if (row < SceneELightCount) {
            out.shadows[row].cast = shadow.y > 0.0f;
            out.shadows[row].fade = shadow.z;
        }
    }

    bool cast = out.cascadeCount[0] > 0 && out.cascadeCount[0] == out.cascadeCount[1] &&
                out.shadows[0].fade == 1.0f;
    for (uint32 light = 0; light < SceneELightCount; ++light) {
        cast = cast && out.shadows[light].cast == (light < SceneEShadowLightCount);
        if (light > 0 && light < SceneEShadowLightCount) {
            cast = cast && out.shadows[light].fade > 0.0f && out.shadows[light].fade < 1.0f &&
                   out.shadows[light].inner > 0;
        }
    }

    Check(cast, "scene E lights 0-3 have shadow views and the local shadows fade by resolution");
}

// 장면 D(와 장면 B)를 세 프레임 그린다. 둘째 프레임에서 장면 B packet이 M_UnlitTexture의 텍스처를
// CheckerAlt로 바꾼다(같은 그래프에 먼저 기록한 장면 D는 옛 머티리얼 GPU 자원으로 그려져야 한다 —
// 23.5절 개정 33 자원 놓기 지연). 둘째 프레임 장면 D의 깊이·장면 색과 셋째 프레임(교체 뒤) 장면
// 색을 읽는다.
// 읽은 시험 머티리얼과 엔진 기본 머티리얼(마지막)의 추가 목록이다(content의 쿠킹 데이터를
// 빌린다). 읽지 않은 머티리얼(다른 쿠킹 콘텐츠의 것)은 건너뛰고 채운 수를 돌려준다.
uint32 FillMaterialAdds(const LoadedContent& content,
                        render::RenderMaterialAdd (&adds)[TestMaterialCount + 1]) noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index <= TestMaterialCount; ++index) {
        const bool engineDefault = index == TestMaterialCount;
        if (!engineDefault && content.materials[index] == nullptr) {
            continue;
        }

        const Material& material =
            engineDefault ? *content.engineDefault : *content.materials[index];
        render::RenderMaterialAdd& add = adds[count++];
        add.id = engineDefault ? EngineDefaultMaterialId
                               : MaterialIdOf(static_cast<TestMaterial>(index));
        render::RenderMaterialDesc& materialDesc = add.desc;
        materialDesc.parameters = material.parameters.View();
        materialDesc.artifacts = material.artifacts.View();
        materialDesc.formatArtifacts = material.formatArtifacts.View();
        materialDesc.referencedTextureCount =
            static_cast<uint32>(material.referencedTextures.Size());
        materialDesc.parameterCollectionCount =
            static_cast<uint32>(material.parameterCollections.Size());
        materialDesc.textures = engineDefault ? Span<const render::RenderTextureRef>{}
                                              : content.textureRefs[index].View();
        const uint32 profileCount = engineDefault ? 0u : content.profileCounts[index];
        materialDesc.subsurfaceProfileCount = profileCount;
        materialDesc.subsurfaceProfiles =
            engineDefault ? Span<const render::RenderSubsurfaceProfileId>{}
                          : Span<const render::RenderSubsurfaceProfileId>(content.profileIds[index],
                                                                          profileCount);
    }

    return count;
}

// 장면 E 인스턴스 추가 목록이다(모두 보이고 그림자를 드리운다). meshAdds는 cube·plane 순이다.
void FillSceneEAdds(const render::RenderMeshAdd (&meshAdds)[2],
                    render::RenderMaterialId (&sections)[SceneECount],
                    render::RenderInstanceAdd (&adds)[SceneECount]) noexcept {
    for (uint32 index = 0; index < SceneECount; ++index) {
        sections[index] = MaterialIdOf(SceneE[index].material);
        render::RenderInstanceDesc& instance = adds[index].desc;
        adds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        instance.mesh = meshAdds[SceneE[index].shape == Shape::Cube ? 0 : 1].id;
        instance.localToWorld = SceneE[index].localToWorld;
        instance.actorWorldPosition = SceneE[index].localToWorld.GetTranslation();
        instance.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sections[index], 1);
    }
}

void RunScene(graphics::Device& device, Allocator& allocator, render::RenderHandleTable& handles,
              render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
              const render::SharedConstantSlotTable& slots, LoadedContent& content,
              const MaterialMesh& cube, const MaterialMesh& plane, bool depthPrepass,
              bool dbufferDecals, Array<render::RenderHandle>& removals, SceneRun& out) noexcept {
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    // 반사 capture는 들어온 프레임에 모두 찍는다(30.3절 — 장면 E capture 둘).
    desc.reflectionCapturesPerFrame = 0;
    // prepass를 끈 실행은 셀당 목록 1로 넘친 셀을 만든다(넘친 셀은 가시 local 전체 — 장면 색이
    // 같아야 한다, 24.4절).
    if (!depthPrepass) {
        desc.lightGrid.maxLightsPerCell = 1;
    }

    out.smallShadowAtlas = !depthPrepass;
    out.dbufferDecals = dbufferDecals;
    desc.shadows.atlasMaxSize = depthPrepass ? TestShadowAtlasSize : TestShadowSmallAtlasSize;
    desc.shadows.texelsPerPixelPoint *= TestShadowTexelsPerPixelScale;
    desc.shadows.texelsPerPixelSpot *= TestShadowTexelsPerPixelScale;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    // 장치 기본 이방성은 렌더러가 장면 pass 앞에 준다(33.2절). 끝에 시작 값으로 되돌린다.
    const uint32 previousMaxAnisotropy = device.DefaultMaxAnisotropy();
    renderer.SetMaxAnisotropy(SceneMaxAnisotropy);
    out.expectedMaxAnisotropy = graphics::ClampDeviceMaxAnisotropy(
        SceneMaxAnisotropy, device.Caps().limits.samplerAnisotropy);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = depthPrepass;
    gpuDesc.dbufferDecals = out.dbufferDecals;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the renderer opens with the project shader set and its material context");
    // 끝(실패 포함)에 렌더러 GPU 자원을 닫아 handle을 회수 목록에 넣는다.
    const auto close = [&]() noexcept {
        out.deviceMaxAnisotropy = device.DefaultMaxAnisotropy();
        (void)device.SetDefaultMaxAnisotropy(previousMaxAnisotropy);
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    // 시험 머티리얼과 엔진 기본 머티리얼(마지막)이다.
    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    render::RenderMaterialId sectionsD[SceneDCount];
    render::RenderInstanceAdd addsD[SceneDCount];
    for (uint32 index = 0; index < SceneDCount; ++index) {
        sectionsD[index] = MaterialIdOf(SceneD[index].material);
        render::RenderInstanceDesc& instance = addsD[index].desc;
        addsD[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        instance.mesh = meshAdds[SceneD[index].shape == Shape::Cube ? 0 : 1].id;
        instance.localToWorld = SceneD[index].localToWorld;
        instance.actorWorldPosition = SceneD[index].localToWorld.GetTranslation();
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsD[index], 1);
    }

    const render::RenderMaterialId sectionB = MaterialIdOf(SceneB[0].material);
    render::RenderInstanceAdd addB;
    addB.id = render::RenderInstanceId{SlotHandle{0, 1}};
    addB.desc.mesh = meshAdds[0].id;
    addB.desc.localToWorld = SceneB[0].localToWorld;
    addB.desc.actorWorldPosition = SceneB[0].localToWorld.GetTranslation();
    addB.desc.sectionMaterials = Span<const render::RenderMaterialId>(&sectionB, 1);
    render::RenderMaterialId sectionsE[SceneECount];
    render::RenderInstanceAdd addsE[SceneECount];
    FillSceneEAdds(meshAdds, sectionsE, addsE);

    // 투명 plane(28.3절 RS5b — 다섯째 프레임에 장면 E에 더한다, 그림자를 드리우지 않는다)이다.
    render::RenderMaterialId sectionsT[TranslucentPlaneCount];
    render::RenderInstanceAdd addsT[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        sectionsT[index] = MaterialIdOf(TranslucentPlanes[index].material);
        render::RenderInstanceDesc& instance = addsT[index].desc;
        addsT[index].id =
            render::RenderInstanceId{SlotHandle{SceneECount + index, SceneERemovedGeneration}};
        instance.mesh = meshAdds[1].id;
        instance.localToWorld = TranslucentPlanes[index].localToWorld;
        instance.actorWorldPosition = TranslucentPlanes[index].localToWorld.GetTranslation();
        instance.flags = render::RenderInstanceVisible;
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsT[index], 1);
    }

    // 굴절 plane(28.4절 RS5c — 여섯째 프레임에 장면 E에 더한다)이다.
    render::RenderMaterialId sectionsR[DistortionPlaneCount];
    render::RenderInstanceAdd addsR[DistortionPlaneCount];
    for (uint32 index = 0; index < DistortionPlaneCount; ++index) {
        sectionsR[index] = MaterialIdOf(DistortionPlanes[index].material);
        render::RenderInstanceDesc& instance = addsR[index].desc;
        addsR[index].id =
            render::RenderInstanceId{SlotHandle{SceneECount + TranslucentPlaneCount + index, 1}};
        instance.mesh = meshAdds[1].id;
        instance.localToWorld = DistortionPlanes[index].localToWorld;
        instance.actorWorldPosition = DistortionPlanes[index].localToWorld.GetTranslation();
        instance.flags = render::RenderInstanceVisible;
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsR[index], 1);
    }

    render::RenderLightAdd lightsE[SceneELightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        lightsE[index] = {render::RenderLightId{SlotHandle{index, 1}}, SceneELight(index)};
    }

    // 일곱째 프레임(28.5절 RS5d2): 투명·굴절 plane을 빼고 대기와 대기 광원을 더한다.
    render::RenderInstanceId removesSky[TranslucentPlaneCount + DistortionPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        removesSky[index] = addsT[index].id;
    }

    for (uint32 index = 0; index < DistortionPlaneCount; ++index) {
        removesSky[TranslucentPlaneCount + index] = addsR[index].id;
    }

    // 아홉째 프레임(28.5절 RS5d3): 투명 plane을 다시 더한다(같은 행, 새 generation).
    render::RenderInstanceAdd addsSkyT[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        addsSkyT[index] = addsT[index];
        addsSkyT[index].id =
            render::RenderInstanceId{SlotHandle{SceneECount + index, SceneERemovedGeneration + 1}};
    }

    const render::RenderLightAdd skyLightAdds[render::RenderAtmosphereLightCount] = {
        {render::RenderLightId{SlotHandle{SceneEAtmosphereLightRow, 1}}, SceneEAtmosphereLight()},
        {render::RenderLightId{SlotHandle{SceneESecondAtmosphereLightRow, 1}},
         SceneESecondAtmosphereLight()}};

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = IntVec2(SceneSize, SceneSize);
    // 정확 대조라 jitter가 없어야 한다(29.9절 — 기본 AA는 TAA).
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    // 대조 프레임은 화면 AO 없이 한다(두 경로의 AO 식이 다르다 — AO는 끝의 AO 프레임이 두 경로에
    // 켠다, 30.4절 RS7c1·RS7c2).
    view.post.ambientOcclusionIntensity = 0.0f;
    // 굴절 프레임은 분리 반투명 켬을 대조한다(기본은 UE처럼 끔 — 28.4.1절, 둘째 판이 끔).
    view.translucencyStandardSeparated = true;
    // 장면 D·E는 같은 카메라의 Deferred view도 그린다(25.5절 RS2c — 두 경로 대조, 출력은 Forward+
    // 다음).
    render::ViewDesc deferredView = view;
    deferredView.id = render::ViewId{SlotHandle{1, 1}};
    deferredView.renderPath = render::RenderPath::Deferred;
    const render::ViewDesc bothPaths[] = {view, deferredView};
    // 굴절 프레임 둘째 판의 두 경로 view(분리 반투명 끔 — 28.4.1절 RS5c2)다.
    render::ViewDesc unseparatedPaths[] = {view, deferredView};
    unseparatedPaths[0].translucencyStandardSeparated = false;
    unseparatedPaths[1].translucencyStandardSeparated = false;
    const render::RenderSceneId idD{3, 1, 0};
    const render::RenderSceneId idB{3, 2, 0};
    const render::RenderSceneId idE{3, 3, 0};
    const Material& updated = *content.materials[static_cast<uint32>(TestMaterial::UnlitTexture)];
    const render::RenderMaterialUpdate update{
        MaterialIdOf(TestMaterial::UnlitTexture),
        updated.parameters.View(),
        Span<const render::RenderTextureRef>(&content.swapTexture, 1),
        {},
        {}};
    render::RenderHandle exportedDepth;
    render::RenderHandle exportedColor;
    render::RenderHandle exportedSwapped;
    render::RenderHandle exportedLit;
    render::RenderHandle exportedDeferred;
    render::RenderHandle exportedDeferredLit;
    render::RenderHandle exportedLitDepth;
    render::RenderHandle exportedDeferredLitDepth;
    render::RenderHandle exportedGBufferA;
    // 셋째 프레임 장면 D view 0의 culling 마커(27.8절)와 벽 뒤 인스턴스 후보 번호다.
    render::RenderHandle exportedFlags;
    uint32 hiddenCandidates[2] = {NoCullingFlag, NoCullingFlag};
    uint32 flagCount = 0;
    Array<uint32> sceneDRows(allocator);
    // 넷째 프레임 장면 E(안개)의 두 경로 장면 색이다.
    render::RenderHandle exportedFogged[2];
    const render::RenderHeightFogDesc sceneEFog = SceneEFog();
    const uint64 swapFrame = FirstFrame + 1;
    const uint64 fogFrame = swapFrame + 2;
    // 다섯째 프레임 장면 E(안개 + 투명 — 28.3절)의 두 경로 장면 색이다.
    render::RenderHandle exportedTranslucent[2];
    const uint64 translucentFrame = fogFrame + 1;
    // 여섯째 프레임 장면 E(굴절 — 28.4절, 분리 반투명 켬 — 28.4.1절 RS5c2)의 두 경로 장면 색이다.
    render::RenderHandle exportedDistorted[2];
    const uint64 distortionFrame = translucentFrame + 1;
    // 여섯째 프레임 둘째 판: 같은 장면에서 view 분리 설정만 끈다(28.4절 경로 회귀). 뒤 프레임의
    // 서수는 장면 이야기 순서라 이 판을 세지 않는다.
    render::RenderHandle exportedDistortedUnseparated[2];
    const uint64 distortionUnseparatedFrame = distortionFrame + 1;
    // 여섯째 프레임 셋째 판(28.4.2절 RS5c3): 투명 plane 넷을 같은 id의 AfterDOF 사본 머티리얼로
    // 바꾸고(materialAssignments) 분리 끔 view로 그린다. 대기 프레임이 그 id를 지우므로 되돌리지
    // 않는다. 뒤 프레임 서수에 세지 않는다.
    render::RenderHandle exportedDistortedAfterDof[2];
    const uint64 distortionAfterDofFrame = distortionUnseparatedFrame + 1;
    render::RenderMaterialAssignment afterDofAssignments[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        afterDofAssignments[index] = {
            addsT[index].id, 0, MaterialIdOf(AfterDofCopyOf(TranslucentPlanes[index].material))};
    }

    // 일곱째 프레임 장면 E(sky atmosphere — 28.5절)의 두 경로 장면 색과 Forward view LUT 넷이다.
    render::RenderHandle exportedSky[2];
    render::RenderHandle exportedSkyLuts[5];
    const uint64 skyFrame = distortionAfterDofFrame + 1;
    // 여덟째(대기 + 안개)·아홉째(+ 투명 — 28.5절 RS5d3) 프레임 장면 E의 두 경로 장면 색이다.
    render::RenderHandle exportedSkyFogged[2];
    render::RenderHandle exportedSkyTranslucent[2];
    const uint64 skyFogFrame = skyFrame + 1;
    const uint64 skyTranslucentFrame = skyFogFrame + 1;
    // 열째 프레임 장면 E(sky light — 30.2절 RS7a2, 둘째 프레임 장면으로 되돌림)의 두 경로 장면
    // 색이다.
    render::RenderHandle exportedSkyLight[2];
    const uint64 skyLightFrame = skyTranslucentFrame + 1;
    // 열한째 프레임은 sky light 장면에 투명 판을 되돌린다(투명 pass가 sky 자원을 선언해 흰 텍스처
    // 대체가 없는지 — 아래 NullTextureBindings 단언).
    // 열한째 프레임은 바뀜 없이 sky light 장면을 다시 그린다(30.3절 RS7b3): capture face view는
    // 찍는 프레임에만 있고 장면 그림자 atlas를 나눠 써 그 프레임 packet view 그림자가 강등될 수
    // 있다 — 대조는 다음 프레임이다.
    const uint64 skyLightSettledFrame = skyLightFrame + 1;
    // 다음 프레임은 장면 E sky light의 문턱을 줄여(30.3절 RS7b5c2) 장면 capture가 문턱 밖 메시를
    // 찍게 하고 cube를 읽는다. 그다음 프레임은 되돌린다(같은 값으로 sky와 장면 E 반사 capture를
    // 다시 찍는다 — 투명 판을 되돌리기 전이라 끝의 readback과 셰이딩 대조는 그대로다).
    const uint64 skyNearFrame = skyLightSettledFrame + 1;
    const uint64 skyNearRestoreFrame = skyNearFrame + 1;
    const uint64 skyLightTranslucentFrame = skyNearRestoreFrame + 1;
    // 열두째 프레임은 장면 B에 반사 capture 하나(카메라 위치 — 30.3절 RS7b2)를 더한다. 그 프레임에
    // 찍고 장면 B view 색과 방향으로 대조한다.
    const uint64 reflectionCaptureFrame = skyLightTranslucentFrame + 1;
    // 다음 프레임은 장면 B에 둘째 capture를 더한다 — cube array가 1 → 2 cube로 커지며 slot 0을
    // GPU로 복사한다(30.3절 RS7b4). 끝의 readback은 커진 배열이라 slot 0 방향 대조가 복사를
    // 검증한다.
    const uint64 reflectionCaptureGrowFrame = reflectionCaptureFrame + 1;
    // 그다음 두 프레임(화면 AO 첫 두 프레임과 같이 — 장면 B는 그 뒤 대조하지 않는다)은 장면 B에
    // 셋째· 넷째 capture를 더한다. 배열은 2 → 3 → 5 cube로 커지고(1.5^k 여유), 다섯째 slot은 찍을
    // capture가 없다 — 렌더러가 검고 투명하게 지워야 셰이딩이 만들어지지 않은 층을 읽지
    // 않는다(30.3절 개정 212, 머티리얼 세션 보고: capture 넷에서 그래프 실패).
    const uint64 reflectionCaptureFillFrames[2] = {reflectionCaptureGrowFrame + 1,
                                                   reflectionCaptureGrowFrame + 2};
    // 끝의 여섯 프레임은 장면 E 두 view에 같은 화면 AO 설정을 켠다(30.4절 RS7c1·개정 121 — 품질
    // 50의 level 3·1, 품질 100, 품질 10, 기본 설정 + GTAO 두 프레임(RS7c3 — 같은 카메라라 둘째가
    // 첫째 시간 필터 출력을 이력으로 읽는다). Forward+는 늘 1 level SSAO — RS7c2). 장면은 그대로라
    // 앞 프레임(AO 끔)의 장면 색이 경로마다 소비 대조 기준이다. 그 뒤 프레임은 장면 E 벽을
    // M_LitOccluded로 바꾸고 광원 다섯을 빼(sky와 emissive만) AO 없이 기준을 그리고, 마지막
    // 프레임은 기본 설정(level 2) AO로 min(GBuffer AO, 화면 AO)를 본다.
    const uint64 occludedBaselineFrame = reflectionCaptureGrowFrame + AmbientOcclusionFrameCount;
    const uint64 ambientOcclusionFrames[AmbientOcclusionFrameCount] = {
        reflectionCaptureGrowFrame + 1, reflectionCaptureGrowFrame + 2,
        reflectionCaptureGrowFrame + 3, reflectionCaptureGrowFrame + 4,
        reflectionCaptureGrowFrame + 5, reflectionCaptureGrowFrame + 6,
        occludedBaselineFrame + 1};
    // 끝의 두 프레임(30.5절 RS7d2b): 투명 plane 넷을 빼고 수신 끔 cube를 더한 기준(AO 끔), 그다음
    // 프레임은 벽에 decal 셋을 더한다(카메라·광원은 그대로라 decal 밖은 bit 단위로 같다).
    const uint64 decalBaselineFrame = ambientOcclusionFrames[AmbientOcclusionOccludedFrame] + 1;
    const uint64 decalFrame = decalBaselineFrame + 1;
    // 그 뒤 두 프레임(30.5절 RS7d4): decal 셋 그대로 화면 AO를 켠 기준, 그다음 프레임은 AO decal을
    // 더한다(AO만 쓰는 decal이라 GBuffer·AO 입력이 같다).
    const uint64 ambientOcclusionDecalBaselineFrame = decalFrame + 1;
    const uint64 ambientOcclusionDecalFrame = ambientOcclusionDecalBaselineFrame + 1;
    // 끝의 두 프레임(30.5절 RS7d5): decal 넷을 빼고 장면 E sphere capture를 다시 찍은 기준, 그다음
    // 프레임은 decal 넷을 다시 넣고 같은 capture를 다시 찍는다(capture face view의 decal).
    const uint64 captureDecalBaselineFrame = ambientOcclusionDecalFrame + 1;
    const uint64 captureDecalFrame = captureDecalBaselineFrame + 1;
    render::ViewDesc ambientOcclusionPaths[AmbientOcclusionFrameCount][2];
    for (uint32 index = 0; index < AmbientOcclusionFrameCount; ++index) {
        ambientOcclusionPaths[index][0] = view;
        ambientOcclusionPaths[index][1] = deferredView;
        render::PostSettings& post = ambientOcclusionPaths[index][1].post;
        post = view.post;
        post.ambientOcclusionIntensity = render::PostSettings{}.ambientOcclusionIntensity;
        post.ambientOcclusionLevels = index == 0 ? 3
                                      : index == 1
                                          ? 1
                                          : render::PostSettings::AutomaticAmbientOcclusionLevels;
        post.ambientOcclusionQuality = index == 2   ? AmbientOcclusionHighQuality
                                       : index == 3 ? AmbientOcclusionLowQuality
                                                    : post.ambientOcclusionQuality;
        post.ambientOcclusionMethod =
            index == AmbientOcclusionGtaoFrame || index == AmbientOcclusionGtaoHistoryFrame
                ? render::AmbientOcclusionMethod::Gtao
                : render::AmbientOcclusionMethod::Ssao;
        ambientOcclusionPaths[index][0].post = post;
    }

    const render::RenderMaterialId occludedMaterial = MaterialIdOf(TestMaterial::LitOccluded);
    const render::RenderMaterialAssignment occludedWall{addsE[0].id, 0, occludedMaterial};
    render::RenderLightId occludedLightRemoves[SceneELightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        occludedLightRemoves[index] = lightsE[index].id;
    }

    render::RenderHandle exportedAoOccludedBaseline;
    render::RenderHandle exportedForwardAoBaseline;
    render::RenderHandle exportedForwardAoOccludedBaseline;

    render::RenderHandle exportedAoBaseline;
    render::RenderReflectionCaptureAdd secondCaptureAdd;
    secondCaptureAdd.id = render::RenderReflectionCaptureId{SlotHandle{1, 1}};
    secondCaptureAdd.desc.position = view.cameraLocation + Vec3d(0.0, 200.0, 0.0);
    secondCaptureAdd.desc.influenceRadius = ReflectionCaptureTestRadius;
    render::RenderHandle exportedCaptureView;
    render::RenderReflectionCaptureAdd fillCaptureAdds[2];
    for (uint32 index = 0; index < 2; ++index) {
        fillCaptureAdds[index].id = render::RenderReflectionCaptureId{SlotHandle{2 + index, 1}};
        fillCaptureAdds[index].desc.position =
            view.cameraLocation + Vec3d(0.0, index == 0 ? -200.0 : 0.0, index == 0 ? 0.0 : 200.0);
        fillCaptureAdds[index].desc.influenceRadius = ReflectionCaptureTestRadius;
    }

    render::RenderReflectionCaptureAdd captureAdd;
    captureAdd.id = render::RenderReflectionCaptureId{SlotHandle{0, 1}};
    captureAdd.desc.position = view.cameraLocation;
    captureAdd.desc.influenceRadius = ReflectionCaptureTestRadius;
    bool skyLightTranslucentBatches = false;
    // 열째 프레임이 지운 판을 다음 세대로 되돌린다(같은 세대 재추가는 계약 위반 — RenderScene).
    render::RenderInstanceAdd readdsSkyLight[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        readdsSkyLight[index] = addsSkyT[index];
        readdsSkyLight[index].id =
            render::RenderInstanceId{SlotHandle{SceneECount + index, SceneERemovedGeneration + 2}};
    }
    const render::RenderSkyLightDesc sceneESkyLight = SceneESkyLight();
    const render::RenderReflectionCaptureAdd sceneECaptureAdds[] = {
        {render::RenderReflectionCaptureId{SlotHandle{0, 1}}, SceneESphereCapture()},
        {render::RenderReflectionCaptureId{SlotHandle{1, 1}}, SceneEBoxCapture()}};
    render::RenderInstanceId removesSkyLight[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        removesSkyLight[index] = addsSkyT[index].id;
    }

    // RenderBase 경로는 흰 텍스처 대체가 없어야 한다(Device.h — 선언하지 않은 자원 읽기).
    const uint64 nullBindingsBefore = device.NullTextureBindings();
    render::RenderSkyLightDesc sceneENearSky = sceneESkyLight;
    sceneENearSky.skyDistanceThreshold = SkyLightNearThreshold;
    // decal 프레임 입력이다: 투명 plane 넷 제거, 수신 끔 cube(LitConstant), decal 셋.
    render::RenderInstanceId decalRemoves[TranslucentPlaneCount];
    for (uint32 index = 0; index < TranslucentPlaneCount; ++index) {
        decalRemoves[index] = readdsSkyLight[index].id;
    }

    const render::RenderMaterialId receiveOffMaterial = MaterialIdOf(TestMaterial::LitConstant);
    render::RenderInstanceAdd receiveOffAdd;
    receiveOffAdd.id = render::RenderInstanceId{
        SlotHandle{SceneECount + TranslucentPlaneCount + DistortionPlaneCount, 1}};
    receiveOffAdd.desc.mesh = meshAdds[0].id;
    receiveOffAdd.desc.localToWorld = DecalReceiveOffCube();
    receiveOffAdd.desc.actorWorldPosition = receiveOffAdd.desc.localToWorld.GetTranslation();
    receiveOffAdd.desc.flags = render::RenderInstanceVisible | render::RenderInstanceNoDecals;
    receiveOffAdd.desc.sectionMaterials =
        Span<const render::RenderMaterialId>(&receiveOffMaterial, 1);
    const Span<const DecalTestSpec> decalSpecs = DecalTestSpecs();
    render::RenderDecalAdd decalAdds[DecalTestSpecCount];
    Check(decalSpecs.Size() == DecalTestSpecCount, "the decal test specs match the decal count");
    for (uint32 index = 0; index < decalSpecs.Size() && index < DecalTestSpecCount; ++index) {
        decalAdds[index].id = render::RenderDecalId{SlotHandle{index, 1}};
        decalAdds[index].desc.decalToWorld = decalSpecs[index].decalToWorld;
        decalAdds[index].desc.material = MaterialIdOf(
            decalSpecs[index].kind == DecalTestKind::BaseColor ? TestMaterial::DecalBaseColor
            : decalSpecs[index].kind == DecalTestKind::NormalRoughness
                ? TestMaterial::DecalNormalRoughness
                : TestMaterial::DecalEmissive);
        // 화면 크기 fade를 끈다(fade alpha 1 — 대조 식이 단순하다).
        decalAdds[index].desc.fadeScreenSize = 0.0;
    }

    // decal 두 프레임의 view는 pre-exposure가 1이 아니다(emissive 식의 pre-exposure 곱을 본다).
    render::ViewDesc decalPaths[] = {bothPaths[0], bothPaths[1]};
    for (render::ViewDesc& decalView : decalPaths) {
        decalView.preExposure = DecalTestPreExposure;
    }

    // AO decal 두 프레임의 view는 decal view에 기본 설정 화면 AO(SSAO — TAA 끔이라 무작위 offset이
    // 프레임마다 같다)를 켠다.
    render::ViewDesc ambientOcclusionDecalPaths[] = {decalPaths[0], decalPaths[1]};
    for (uint32 index = 0; index < 2; ++index) {
        ambientOcclusionDecalPaths[index].post =
            ambientOcclusionPaths[AmbientOcclusionOccludedFrame][index].post;
    }

    render::RenderDecalAdd ambientOcclusionDecalAdd;
    ambientOcclusionDecalAdd.id = render::RenderDecalId{SlotHandle{DecalTestSpecCount, 1}};
    ambientOcclusionDecalAdd.desc.decalToWorld = AmbientOcclusionDecalBox();
    ambientOcclusionDecalAdd.desc.material = MaterialIdOf(TestMaterial::DecalOcclusion);
    ambientOcclusionDecalAdd.desc.fadeScreenSize = 0.0;
    // decal 기준 프레임은 AO 시험이 뺀 광원 다섯을 다시 넣고(30.5절 개정 148 — 테이블 규칙상
    // generation을 올린다), base color·법선 decal 위 시험 광원 둘을 더한다(개정 149 — decal 신호가
    // 경로 허용의 두 배를 넘는다).
    render::RenderLightAdd decalLightAdds[SceneELightCount + DecalTestLightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        decalLightAdds[index] = lightsE[index];
        decalLightAdds[index].id = render::RenderLightId{SlotHandle{index, 2}};
    }

    for (uint32 index = 0; index < DecalTestLightCount; ++index) {
        decalLightAdds[SceneELightCount + index] = {
            render::RenderLightId{SlotHandle{SceneEAtmosphereLightRow + 1 + index, 1}},
            DecalTestLight(DecalTestLightKinds[index])};
    }

    // AO decal 기준 프레임에 AO 상자 안 수신 끔 cube 둘째를 더한다(개정 148 — AO stage 스텐실).
    render::RenderInstanceAdd ambientOcclusionReceiveOffAdd = receiveOffAdd;
    ambientOcclusionReceiveOffAdd.id = render::RenderInstanceId{
        SlotHandle{SceneECount + TranslucentPlaneCount + DistortionPlaneCount + 1, 1}};
    ambientOcclusionReceiveOffAdd.desc.localToWorld = AmbientOcclusionReceiveOffCube();
    ambientOcclusionReceiveOffAdd.desc.actorWorldPosition =
        ambientOcclusionReceiveOffAdd.desc.localToWorld.GetTranslation();
    // capture decal 두 프레임 입력이다: decal 넷 제거·generation 2로 다시 추가, sphere capture
    // 갱신(같은 desc — 판이 올라 그 프레임에 다시 찍는다).
    render::RenderDecalId captureDecalRemoves[DecalTestSpecCount + 1];
    render::RenderDecalAdd captureDecalAdds[DecalTestSpecCount + 1];
    for (uint32 index = 0; index < DecalTestSpecCount; ++index) {
        captureDecalAdds[index] = decalAdds[index];
    }

    captureDecalAdds[DecalTestSpecCount] = ambientOcclusionDecalAdd;
    for (uint32 index = 0; index <= DecalTestSpecCount; ++index) {
        captureDecalRemoves[index] = captureDecalAdds[index].id;
        captureDecalAdds[index].id =
            render::RenderDecalId{SlotHandle{captureDecalAdds[index].id.slot.index, 2}};
    }

    const render::RenderReflectionCaptureUpdate captureDecalUpdate{sceneECaptureAdds[0].id,
                                                                   sceneECaptureAdds[0].desc};

    for (uint64 frame = FirstFrame; frame <= captureDecalFrame; ++frame) {
        uint32 aoIndex = AmbientOcclusionFrameCount;
        for (uint32 index = 0; index < AmbientOcclusionFrameCount; ++index) {
            aoIndex = frame == ambientOcclusionFrames[index] ? index : aoIndex;
        }

        // AO 프레임 export(장면 색·깊이·GBufferA·화면 AO·setup 둘·step 둘)다.
        render::RenderHandle exportedAo[AmbientOcclusionExportCount] = {};
        render::RenderHandle exportedForwardAo[AmbientOcclusionExportCount] = {};
        render::RenderHandle exportedDecal[DecalExportCount] = {};
        render::RenderHandle exportedForwardDecal[DecalExportCount] = {};
        DecalFrameReadback* decalReadback =
            frame == decalBaselineFrame                   ? &out.decalBaseline
            : frame == decalFrame                         ? &out.decals
            : frame == ambientOcclusionDecalBaselineFrame ? &out.ambientOcclusionDecalBaseline
            : frame == ambientOcclusionDecalFrame         ? &out.ambientOcclusionDecals
                                                          : nullptr;
        DecalFrameReadback* forwardDecalReadback =
            frame == decalBaselineFrame ? &out.forwardDecalBaseline
            : frame == decalFrame       ? &out.forwardDecals
            : frame == ambientOcclusionDecalBaselineFrame
                ? &out.forwardAmbientOcclusionDecalBaseline
            : frame == ambientOcclusionDecalFrame ? &out.forwardAmbientOcclusionDecals
                                                  : nullptr;
        render::RendererFramePacket packetD;
        packetD.scene = idD;
        packetD.views = Span<const render::ViewDesc>(bothPaths, 2);
        render::RendererFramePacket packetB;
        packetB.scene = idB;
        packetB.views = Span<const render::ViewDesc>(&view, 1);
        render::RendererFramePacket packetE;
        packetE.scene = idE;
        packetE.views = Span<const render::ViewDesc>(bothPaths, 2);
        if (frame == distortionUnseparatedFrame || frame == distortionAfterDofFrame) {
            packetE.views = Span<const render::ViewDesc>(unseparatedPaths, 2);
        }

        if (aoIndex < AmbientOcclusionFrameCount) {
            packetE.views = Span<const render::ViewDesc>(ambientOcclusionPaths[aoIndex], 2);
        }

        if (decalReadback != nullptr) {
            packetE.views = frame >= ambientOcclusionDecalBaselineFrame
                                ? Span<const render::ViewDesc>(ambientOcclusionDecalPaths, 2)
                                : Span<const render::ViewDesc>(decalPaths, 2);
        }

        if (frame == FirstFrame) {
            packetE.changes.adds = addsE;
            packetE.changes.lightAdds = lightsE;
            packetD.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packetD.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packetD.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packetD.changes.meshAdds = meshAdds;
            packetD.changes.adds = addsD;
            packetB.changes.adds = Span<const render::RenderInstanceAdd>(&addB, 1);
        } else if (frame == swapFrame) {
            packetB.changes.materialUpdates = Span<const render::RenderMaterialUpdate>(&update, 1);
        } else if (frame == reflectionCaptureFrame) {
            packetB.changes.reflectionCaptureAdds =
                Span<const render::RenderReflectionCaptureAdd>(&captureAdd, 1);
        } else if (frame == reflectionCaptureGrowFrame) {
            packetB.changes.reflectionCaptureAdds =
                Span<const render::RenderReflectionCaptureAdd>(&secondCaptureAdd, 1);
        } else if (frame == reflectionCaptureFillFrames[0] ||
                   frame == reflectionCaptureFillFrames[1]) {
            packetB.changes.reflectionCaptureAdds = Span<const render::RenderReflectionCaptureAdd>(
                &fillCaptureAdds[frame == reflectionCaptureFillFrames[0] ? 0 : 1], 1);
        } else if (frame == decalBaselineFrame) {
            packetE.changes.removes = decalRemoves;
            packetE.changes.adds = Span<const render::RenderInstanceAdd>(&receiveOffAdd, 1);
            packetE.changes.lightAdds = decalLightAdds;
        } else if (frame == decalFrame) {
            packetE.changes.decalAdds = decalAdds;
        } else if (frame == ambientOcclusionDecalBaselineFrame) {
            packetE.changes.adds =
                Span<const render::RenderInstanceAdd>(&ambientOcclusionReceiveOffAdd, 1);
        } else if (frame == captureDecalBaselineFrame || frame == captureDecalFrame) {
            if (frame == captureDecalBaselineFrame) {
                packetE.changes.decalRemoves = captureDecalRemoves;
            } else {
                packetE.changes.decalAdds = captureDecalAdds;
            }

            packetE.changes.reflectionCaptureUpdates =
                Span<const render::RenderReflectionCaptureUpdate>(&captureDecalUpdate, 1);
        } else if (frame == ambientOcclusionDecalFrame) {
            packetE.changes.decalAdds =
                Span<const render::RenderDecalAdd>(&ambientOcclusionDecalAdd, 1);
        } else if (frame == occludedBaselineFrame) {
            packetE.changes.materialAssignments =
                Span<const render::RenderMaterialAssignment>(&occludedWall, 1);
            packetE.changes.lightRemoves = occludedLightRemoves;
        } else if (frame == fogFrame) {
            packetE.changes.fogChanged = true;
            packetE.changes.fog = sceneEFog;
        } else if (frame == translucentFrame) {
            packetE.changes.adds = addsT;
        } else if (frame == distortionFrame) {
            packetE.changes.adds = addsR;
        } else if (frame == distortionAfterDofFrame) {
            packetE.changes.materialAssignments = afterDofAssignments;
        } else if (frame == skyFrame) {
            packetE.changes.removes = removesSky;
            packetE.changes.fogChanged = true;
            packetE.changes.fog = render::RenderHeightFogDesc{};
            packetE.changes.lightAdds = skyLightAdds;
            packetE.changes.skyAtmosphereChanged = true;
            packetE.changes.skyAtmosphere = SceneEAtmosphere();
        } else if (frame == skyFogFrame) {
            packetE.changes.fogChanged = true;
            packetE.changes.fog = sceneEFog;
        } else if (frame == skyTranslucentFrame) {
            packetE.changes.adds = addsSkyT;
        } else if (frame == skyLightFrame) {
            // 둘째 프레임 장면(투명·안개·대기 없음 — 대기 광원은 lighting channel이 없어 색을
            // 바꾸지 않는다)에 sky light를 더한다.
            packetE.changes.removes = removesSkyLight;
            packetE.changes.fogChanged = true;
            packetE.changes.fog = render::RenderHeightFogDesc{};
            packetE.changes.skyAtmosphereChanged = true;
            packetE.changes.skyAtmosphere = render::RenderSkyAtmosphereDesc{};
            packetE.changes.skyLightChanged = true;
            packetE.changes.skyLight = sceneESkyLight;
            // 반사 capture 둘(30.3절 RS7b3 — 이 프레임에 찍고 같은 프레임에 셰이딩한다)이다.
            packetE.changes.reflectionCaptureAdds = sceneECaptureAdds;
        } else if (frame == skyLightTranslucentFrame) {
            packetE.changes.adds = readdsSkyLight;
        } else if (frame == skyNearFrame || frame == skyNearRestoreFrame) {
            packetE.changes.skyLightChanged = true;
            packetE.changes.skyLight = frame == skyNearFrame ? sceneENearSky : sceneESkyLight;
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            // 단계마다 오류를 남긴다(실패 진단 — 어느 단계인지).
            const char* stage = "none";
            ErrorCode error = ErrorCode::None;
            if (auto applied = renderer.ApplyFrame(packetD, frame); !applied) {
                stage = "apply";
                error = applied.Error();
            } else if (auto uploaded = gpu.UploadScene(device, handles, idD); !uploaded) {
                stage = "upload";
                error = uploaded.Error();
            } else if (auto added = gpu.AddScenePasses(device, handles, graph, cache, idD, outputs,
                                                       frameRetired);
                       !added) {
                stage = "scene passes";
                error = added.Error();
            }

            ok = error == ErrorCode::None && outputs.Size() == 2 &&
                 !outputs[0].sceneColor.IsNull() && !outputs[1].sceneColor.IsNull() &&
                 !outputs[1].gbufferA.IsNull() && outputs[0].gbufferA.IsNull();
            if (!ok) {
                printf(
                    "    scene D frame %llu: failed at %s (%s), outputs %u, scene color %s, graph "
                    "'%.*s'\n",
                    static_cast<unsigned long long>(frame), stage, ErrorCodeName(error),
                    static_cast<uint32>(outputs.Size()),
                    outputs.IsEmpty() || outputs[0].sceneColor.IsNull() ? "null" : "set",
                    static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }
            Check(ok, "scene D applies, uploads and adds the scene passes with a scene color");
            if (ok) {
                out.view = renderer.Views()[0].view;
                // 장면 D view 0의 가시 행(후보 순 — 셋째 프레임 마커 대조, 뒤 장면 적용 전에
                // 복사한다).
                sceneDRows.Clear();
                (void)sceneDRows.TryAppend(renderer.Views()[0].visibleRows.View());
                // 장면 D의 Draw section은 여덟 인스턴스 모두다(머티리얼 판정 Draw).
                Check(renderer.Views()[0].baseBatches.Size() >= SceneDMaterialCount,
                      "every scene D test material has a base pass batch");
                Check(!renderer.Views()[0].materialDepthBatches.IsEmpty(),
                      "masked, WPO and PDO materials have material depth batches");
            }

            ok = ok && renderer.ApplyFrame(packetB, frame).IsOk() &&
                 gpu.UploadScene(device, handles, idB).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, idB, outputs, frameRetired)
                     .IsOk() &&
                 outputs.Size() == 3;
            Check(ok, "scene B applies and draws into the same graph");
            if (ok && frame == reflectionCaptureFrame) {
                // 장면 B는 capture 하나를 이 프레임에 찍는다(packet view 1 + face view 6, 출력은
                // packet view만).
                out.captureJob =
                    renderer.ReflectionCaptures().jobs.Size() == 1 &&
                    renderer.Views().Size() == 1 + render::ReflectionCaptureFaceCount &&
                    renderer.Views()[1].reflectionCapture;
                out.captureView = renderer.Views()[0].view;
                auto color = graph.ExportTexture(outputs[2].sceneColor);
                ok = color.IsOk();
                exportedCaptureView = color ? color.Value() : render::RenderHandle{};
            }

            // 장면 E(광원 장면 — 24.5절)도 같은 그래프에 그린다. 장면 E pass는 이 번호부터다.
            const uint32 sceneEFirstPass = graph.PassCount();
            ok = ok && renderer.ApplyFrame(packetE, frame).IsOk() &&
                 gpu.UploadScene(device, handles, idE).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, idE, outputs, frameRetired)
                     .IsOk() &&
                 outputs.Size() == 5 && !outputs[4].gbufferA.IsNull();
            Check(ok, "scene E (lights) applies and draws into the same graph");
            if (ok && frame == swapFrame) {
                out.litView = renderer.Views()[0].view;
                ReadLitShadows(renderer, out);
                const render::ViewLightGrid& litGrid = renderer.Views()[0].lightGrid;
                Check(litGrid.directionalCount == 1 && litGrid.localCount == SceneELightCount - 1,
                      "scene E sends one directional and four local lights");
                // 셀당 목록 1이면 목록이 모자라 넘친 셀이 생긴다(CPU 참조 목록 합 > 용량).
                render::LightGridReference litReference(allocator);
                const bool built =
                    render::BuildLightGridReference(out.litView, litGrid,
                                                    render::LightGridReferenceMargin, litReference)
                        .IsOk();
                Check(built && (depthPrepass ||
                                litReference.indices.Size() > litGrid.layout.listCapacity),
                      "the small light list overflows cells in the run without a depth prepass");
                auto lit = graph.ExportTexture(outputs[3].sceneColor);
                auto deferredLit = graph.ExportTexture(outputs[4].sceneColor);
                auto litDepth = graph.ExportTexture(outputs[3].depth);
                auto deferredLitDepth = graph.ExportTexture(outputs[4].depth);
                auto gbufferA = graph.ExportTexture(outputs[4].gbufferA);
                auto deferredD = graph.ExportTexture(outputs[1].sceneColor);
                ok = lit && deferredLit && litDepth && deferredLitDepth && gbufferA && deferredD;
                exportedLit = lit ? lit.Value() : render::RenderHandle{};
                exportedDeferredLit = deferredLit ? deferredLit.Value() : render::RenderHandle{};
                exportedLitDepth = litDepth ? litDepth.Value() : render::RenderHandle{};
                exportedDeferredLitDepth =
                    deferredLitDepth ? deferredLitDepth.Value() : render::RenderHandle{};
                exportedGBufferA = gbufferA ? gbufferA.Value() : render::RenderHandle{};
                exportedDeferred = deferredD ? deferredD.Value() : render::RenderHandle{};
            }
            if (ok && frame == fogFrame) {
                // 안개 프레임(28.2절): 같은 카메라·장면이라 둘째 프레임 색이 안개 전 색이다.
                out.fogViews = PacketViewCount(renderer) == 2 && renderer.Views()[0].fog &&
                               renderer.Views()[1].fog;
                for (uint32 path = 0; path < 2 && out.fogViews; ++path) {
                    out.fogConstants[path] = renderer.Views()[path].fogConstants;
                    auto fogged = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && fogged.IsOk();
                    exportedFogged[path] = fogged ? fogged.Value() : render::RenderHandle{};
                }
            }

            if (ok && frame == translucentFrame) {
                // 투명 프레임(28.3절): 넷째 프레임 색 위에 투명 plane 넷이 섞인다.
                for (uint32 path = 0; path < 2 && PacketViewCount(renderer) == 2; ++path) {
                    out.translucentBatches[path] =
                        static_cast<uint32>(renderer.Views()[path].translucentBatches.Size());
                    auto blended = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && blended.IsOk();
                    exportedTranslucent[path] = blended ? blended.Value() : render::RenderHandle{};
                }
            }

            if (ok && frame == distortionUnseparatedFrame) {
                // 굴절 프레임 둘째 판(분리 끔): 다섯째 프레임 색이 굴절 전 색이다.
                for (uint32 path = 0; path < 2 && PacketViewCount(renderer) == 2; ++path) {
                    auto distorted = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && distorted.IsOk();
                    exportedDistortedUnseparated[path] =
                        distorted ? distorted.Value() : render::RenderHandle{};
                }

                out.unseparatedPasses =
                    CountGraphPasses(graph, sceneEFirstPass, TranslucentPassLabel) > 0 &&
                    CountGraphPasses(graph, sceneEFirstPass,
                                     TranslucentAfterDofModulatePassLabel) == 0;
            }

            if (ok && frame == distortionAfterDofFrame) {
                // 셋째 판(28.4.2절 RS5c3): AfterDOF 사본은 분리 설정과 상관없이 휘지 않는다.
                for (uint32 path = 0; path < 2 && PacketViewCount(renderer) == 2; ++path) {
                    auto distorted = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && distorted.IsOk();
                    exportedDistortedAfterDof[path] =
                        distorted ? distorted.Value() : render::RenderHandle{};
                }

                out.afterDofPasses =
                    CountGraphPasses(graph, sceneEFirstPass, TranslucentPassLabel) == 0 &&
                    CountGraphPasses(graph, sceneEFirstPass, TranslucentAfterDofPassLabel) == 2 &&
                    CountGraphPasses(graph, sceneEFirstPass,
                                     TranslucentAfterDofModulatePassLabel) == 2 &&
                    CountGraphPasses(graph, sceneEFirstPass, TranslucencyComposePassLabel) == 2;
            }

            if (ok && frame == distortionFrame) {
                // 굴절 프레임(28.4.1절 — 분리 켬): 넷째 프레임 색이 굴절 전 장면색이다.
                for (uint32 path = 0; path < 2 && PacketViewCount(renderer) == 2; ++path) {
                    out.distortionBatches[path] =
                        static_cast<uint32>(renderer.Views()[path].distortionBatches.Size());
                    auto distorted = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && distorted.IsOk();
                    exportedDistorted[path] =
                        distorted ? distorted.Value() : render::RenderHandle{};
                }
            }

            if (ok && frame == skyFrame) {
                // 대기 프레임(28.5절): 둘째 프레임 색이 하늘 pass 전 색이다(안개·투명·굴절을 뺐다).
                out.skyFrameViews =
                    PacketViewCount(renderer) == 2 && renderer.Views()[0].skyAtmosphere &&
                    renderer.Views()[1].skyAtmosphere && renderer.Views()[0].skyAtmosphereMainPass;
                for (uint32 path = 0; path < 2 && out.skyFrameViews; ++path) {
                    out.skyViews[path] = renderer.Views()[path].skyAtmosphereView;
                    auto sky = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && sky.IsOk();
                    exportedSky[path] = sky ? sky.Value() : render::RenderHandle{};
                }

                const render::GraphTexture luts[5] = {
                    outputs[3].skyTransmittanceLut, outputs[3].skyMultiScatteringLut,
                    outputs[3].skyViewLut, outputs[3].skyAerialPerspectiveVolume,
                    outputs[3].skyDistantLightLut};
                for (uint32 index = 0; index < 5 && out.skyFrameViews; ++index) {
                    auto lut = luts[index].IsNull()
                                   ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                   : graph.ExportTexture(luts[index]);
                    ok = ok && lut.IsOk();
                    exportedSkyLuts[index] = lut ? lut.Value() : render::RenderHandle{};
                }
            }

            if (ok && (frame == skyFogFrame || frame == skyTranslucentFrame)) {
                // 대기 위 안개·투명 프레임(28.5절 RS5d3): 일곱째 프레임 색 위에 안개, 그 위에
                // 투명이다.
                const bool fogged = frame == skyFogFrame;
                out.skyFogViews =
                    out.skyFogViews || (fogged && PacketViewCount(renderer) == 2 &&
                                        renderer.Views()[0].fog && renderer.Views()[1].fog);
                for (uint32 path = 0; path < 2 && PacketViewCount(renderer) == 2; ++path) {
                    if (fogged) {
                        out.skyFogConstants[path] = renderer.Views()[path].fogConstants;
                    } else {
                        out.skyTranslucentBatches[path] =
                            static_cast<uint32>(renderer.Views()[path].translucentBatches.Size());
                    }

                    auto color = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && color.IsOk();
                    render::RenderHandle* exported =
                        fogged ? exportedSkyFogged : exportedSkyTranslucent;
                    exported[path] = color ? color.Value() : render::RenderHandle{};
                }
            }

            if (ok && frame == skyNearFrame) {
                out.skyNearViews = renderer.SkyLight().captureViews;
            }

            if (ok && frame == skyLightTranslucentFrame) {
                skyLightTranslucentBatches = PacketViewCount(renderer) == 2 &&
                                             !renderer.Views()[0].translucentBatches.IsEmpty() &&
                                             !renderer.Views()[1].translucentBatches.IsEmpty();
            }

            if (ok && frame == skyLightSettledFrame) {
                // 반사 capture 셰이딩 순서(30.3절 RS7b3 — 반경 오름차순)와 slot이다.
                const render::ReflectionCaptureFrame& captures = renderer.ReflectionCaptures();
                out.sceneECaptureCount = static_cast<uint32>(captures.shadingDescs.Size());
                for (uint32 index = 0; index < out.sceneECaptureCount && index < 2; ++index) {
                    out.sceneECaptures[index] = captures.shadingDescs[index];
                    out.sceneECaptureSlots[index] = captures.shadingSlots[index];
                }
                // sky light 프레임(30.2절 RS7a2): 둘째 프레임 색이 sky 전 색이다.
                out.skyLightViews = PacketViewCount(renderer) == 2 && renderer.SkyLight().present;
                for (uint32 path = 0; path < 2 && out.skyLightViews; ++path) {
                    auto lit = graph.ExportTexture(outputs[3 + path].sceneColor);
                    ok = ok && lit.IsOk();
                    exportedSkyLight[path] = lit ? lit.Value() : render::RenderHandle{};
                }
            }

            if (ok && frame == reflectionCaptureGrowFrame) {
                auto baseline = graph.ExportTexture(outputs[4].sceneColor);
                auto forwardBaseline = graph.ExportTexture(outputs[3].sceneColor);
                ok = baseline.IsOk() && forwardBaseline.IsOk();
                exportedAoBaseline = baseline ? baseline.Value() : render::RenderHandle{};
                exportedForwardAoBaseline =
                    forwardBaseline ? forwardBaseline.Value() : render::RenderHandle{};
            }

            if (ok && frame == occludedBaselineFrame) {
                auto baseline = graph.ExportTexture(outputs[4].sceneColor);
                auto forwardBaseline = graph.ExportTexture(outputs[3].sceneColor);
                ok = baseline.IsOk() && forwardBaseline.IsOk();
                exportedAoOccludedBaseline = baseline ? baseline.Value() : render::RenderHandle{};
                exportedForwardAoOccludedBaseline =
                    forwardBaseline ? forwardBaseline.Value() : render::RenderHandle{};
            }

            if (ok && aoIndex < AmbientOcclusionFrameCount) {
                ok = PacketViewCount(renderer) == 2;
                if (ok) {
                    out.ambientOcclusion[aoIndex].view = renderer.Views()[1].view;
                    out.ambientOcclusion[aoIndex].clipToPrevClip =
                        renderer.Views()[1].clipToPrevClip;
                    out.forwardAmbientOcclusion[aoIndex].view = renderer.Views()[0].view;
                    // prepass 없는 Forward+ view는 화면 AO가 없다(30.4절 RS7c2). DBuffer 허용이면
                    // Forward+ view는 늘 prepass다(30.5절 개정 148).
                    out.forwardAmbientOcclusion[aoIndex].screenExpected =
                        depthPrepass || dbufferDecals;
                    ok = ExportAmbientOcclusion(graph, outputs[4], exportedAo) &&
                         ExportAmbientOcclusion(graph, outputs[3], exportedForwardAo);
                }
            }

            if (ok && decalReadback != nullptr) {
                ok = PacketViewCount(renderer) == 2;
                if (ok) {
                    decalReadback->view = renderer.Views()[1].view;
                    forwardDecalReadback->view = renderer.Views()[0].view;
                    // 화면 AO는 AO decal 두 프레임의 Deferred view만 읽는다(다른 decal 프레임은
                    // AO가 꺼져 1×1 흰 텍스처다).
                    const bool aoDecalFrame = frame == ambientOcclusionDecalBaselineFrame ||
                                              frame == ambientOcclusionDecalFrame;
                    ok = ExportDecalFrame(graph, outputs[4], aoDecalFrame, exportedDecal) &&
                         ExportDecalFrame(graph, outputs[3], false, exportedForwardDecal);
                }
            }

            if (ok && frame == swapFrame) {
                auto depth = graph.ExportTexture(outputs[0].depth);
                auto color = graph.ExportTexture(outputs[0].sceneColor);
                ok = depth && color;
                exportedDepth = depth ? depth.Value() : render::RenderHandle{};
                exportedColor = color ? color.Value() : render::RenderHandle{};
            } else if (ok && frame == swapFrame + 1) {
                auto color = graph.ExportTexture(outputs[0].sceneColor);
                auto flags = graph.ExportBuffer(outputs[0].cullingFlags,
                                                graphics::ResourceAccess::SrvCompute);
                ok = color.IsOk() && flags.IsOk();
                exportedSwapped = color ? color.Value() : render::RenderHandle{};
                exportedFlags = flags ? flags.Value() : render::RenderHandle{};
                out.sceneDOcclusion = outputs[0].occlusion;
                hiddenCandidates[0] = hiddenCandidates[1] = NoCullingFlag;
                for (usize candidate = 0; candidate < sceneDRows.Size(); ++candidate) {
                    if (sceneDRows[candidate] == SceneDHiddenMasked) {
                        hiddenCandidates[0] = static_cast<uint32>(candidate);
                    }

                    if (sceneDRows[candidate] == SceneDHiddenWpo) {
                        hiddenCandidates[1] = static_cast<uint32>(candidate);
                    }
                }

                flagCount = static_cast<uint32>(sceneDRows.Size());
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the material scene graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the frame");
        if (ok && frame == ambientOcclusionDecalFrame) {
            // 장면 E 반사 capture array 전체 mip(30.3절 RS7b3)이다. capture decal 프레임(RS7d5)이
            // sphere capture를 다시 찍기 전에 읽는다(sky light 프레임에 찍은 값 그대로 — 그 뒤
            // 바뀐 장면은 capture를 다시 찍지 않는다).
            const render::RendererGpu::ReflectionCaptureHandles captures =
                gpu.LatestReflectionCaptures(idE);
            auto cubeArray = handles.Texture(captures.cubeArray);
            out.sceneECaptureCubes = captures.cubes;
            out.sceneECaptureSize = captures.size;
            bool read = cubeArray && captures.size != 0 && captures.cubes != 0;
            usize total = 0;
            for (uint32 mip = 0; read && mip < render::SkyLightCubeMipCount(captures.size); ++mip) {
                total += usize{captures.cubes} * render::CubeFaceCount * (captures.size >> mip) *
                         (captures.size >> mip) * 4 * sizeof(uint16);
            }

            read = read && out.sceneECaptureArray.TryResize(total);
            usize offset = 0;
            for (uint32 mip = 0; read && mip < render::SkyLightCubeMipCount(captures.size); ++mip) {
                const usize bytes = usize{captures.cubes} * render::CubeFaceCount *
                                    (captures.size >> mip) * (captures.size >> mip) * 4 *
                                    sizeof(uint16);
                read = device
                           .ReadTexture(cubeArray.Value(), mip, 0,
                                        Span<uint8>(out.sceneECaptureArray.Data() + offset, bytes))
                           .IsOk();
                offset += bytes;
            }

            if (!read) {
                out.sceneECaptureArray.Clear();
            }
        }

        if (ok && (frame == captureDecalBaselineFrame || frame == captureDecalFrame)) {
            ReadCaptureDecalFrame(device, handles, gpu, renderer, idE,
                                  frame == captureDecalFrame ? out.captureDecals
                                                             : out.captureDecalBaseline);
        }

        if (ok && frame == skyNearFrame) {
            // 문턱을 줄여 찍은 sky cube의 mip 0이다(되돌리는 다음 프레임이 놓기 전에 읽는다).
            const render::RendererGpu::SkyLightHandles nearHandles = gpu.LatestSkyLight(idE);
            auto nearCube = handles.Texture(nearHandles.cube);
            const usize bytes = usize{render::CubeFaceCount} * nearHandles.size * nearHandles.size *
                                4 * sizeof(uint16);
            out.skyNearCubeSize = nearHandles.size;
            if (!nearCube || nearHandles.size == 0 || !out.skyNearCube.TryResize(bytes) ||
                !device.ReadTexture(nearCube.Value(), 0, 0, out.skyNearCube.View()).IsOk()) {
                out.skyNearCube.Clear();
            }
        }

        if (ok && aoIndex < AmbientOcclusionFrameCount) {
            // 이 프레임의 HZB는 다음 프레임이 놓으므로 바로 읽는다.
            ReadAmbientOcclusion(device, handles, gpu, idE, exportedAo,
                                 out.ambientOcclusion[aoIndex]);
            ReadAmbientOcclusion(device, handles, gpu, idE, exportedForwardAo,
                                 out.forwardAmbientOcclusion[aoIndex]);
        }

        if (ok && decalReadback != nullptr) {
            ReadDecalFrame(device, handles, gpu, exportedDecal, *decalReadback);
            ReadDecalFrame(device, handles, gpu, exportedForwardDecal, *forwardDecalReadback);
        }

        for (const render::RenderHandle handle : exportedDecal) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : exportedForwardDecal) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : exportedAo) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : exportedForwardAo) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    if (auto baseline = handles.Texture(exportedAoBaseline);
        !baseline ||
        !out.ambientOcclusionBaseline.TryResize(static_cast<usize>(SceneSize) * SceneSize * 4 *
                                                sizeof(uint16)) ||
        !device.ReadTexture(baseline.Value(), 0, 0, out.ambientOcclusionBaseline.View()).IsOk()) {
        out.ambientOcclusionBaseline.Clear();
    }

    RetireHandle(device, handles, exportedAoBaseline, removals);
    if (auto baseline = handles.Texture(exportedAoOccludedBaseline);
        !baseline ||
        !out.ambientOcclusionOccludedBaseline.TryResize(static_cast<usize>(SceneSize) * SceneSize *
                                                        4 * sizeof(uint16)) ||
        !device.ReadTexture(baseline.Value(), 0, 0, out.ambientOcclusionOccludedBaseline.View())
             .IsOk()) {
        out.ambientOcclusionOccludedBaseline.Clear();
    }

    RetireHandle(device, handles, exportedAoOccludedBaseline, removals);
    // Forward+ 기준 둘(30.4절 RS7c2)이다.
    const struct {
        render::RenderHandle handle;
        Array<uint8>* bytes;
    } forwardBaselines[] = {
        {exportedForwardAoBaseline, &out.forwardAmbientOcclusionBaseline},
        {exportedForwardAoOccludedBaseline, &out.forwardAmbientOcclusionOccludedBaseline}};
    for (const auto& baseline : forwardBaselines) {
        auto texture = handles.Texture(baseline.handle);
        if (!texture ||
            !baseline.bytes->TryResize(static_cast<usize>(SceneSize) * SceneSize * 4 *
                                       sizeof(uint16)) ||
            !device.ReadTexture(texture.Value(), 0, 0, baseline.bytes->View()).IsOk()) {
            baseline.bytes->Clear();
        }

        RetireHandle(device, handles, baseline.handle, removals);
    }

    Check(skyLightTranslucentBatches,
          "the sky light scene draws its translucent planes on both paths");
    Check(device.NullTextureBindings() == nullBindingsBefore,
          "the material scene binds no fallback texture (every pass declares what it reads)");
    // 둘째 프레임 장면 D의 깊이(깊이 plane float)·장면 색(RGBA16Float)과 셋째 프레임 장면 색을
    // 읽는다.
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    auto depthTexture = handles.Texture(exportedDepth);
    auto colorTexture = handles.Texture(exportedColor);
    auto swappedTexture = handles.Texture(exportedSwapped);
    auto litTexture = handles.Texture(exportedLit);
    out.ok = depthTexture && colorTexture && swappedTexture && litTexture &&
             out.litColor.TryResize(pixels * 4 * sizeof(uint16)) &&
             device.ReadTexture(litTexture.Value(), 0, 0, out.litColor.View()).IsOk() &&
             out.depth.TryResize(pixels * sizeof(float)) &&
             out.color.TryResize(pixels * 4 * sizeof(uint16)) &&
             out.swappedColor.TryResize(pixels * 4 * sizeof(uint16)) &&
             device.ReadTexture(depthTexture.Value(), 0, 0, out.depth.View()).IsOk() &&
             device.ReadTexture(colorTexture.Value(), 0, 0, out.color.View()).IsOk() &&
             device.ReadTexture(swappedTexture.Value(), 0, 0, out.swappedColor.View()).IsOk();
    Check(out.ok, "the scene depth and scene colors read back");
    // Deferred view 값(25.5절 RS2c)이다.
    const struct {
        render::RenderHandle handle;
        Array<uint8>* bytes;
        usize texelBytes;
    } deferredReads[] = {{exportedDeferred, &out.deferredColor, 4 * sizeof(uint16)},
                         {exportedDeferredLit, &out.deferredLitColor, 4 * sizeof(uint16)},
                         {exportedLitDepth, &out.litDepth, sizeof(float)},
                         {exportedDeferredLitDepth, &out.deferredLitDepth, sizeof(float)},
                         {exportedGBufferA, &out.gbufferA, sizeof(uint32)}};
    bool deferredRead = out.ok;
    for (const auto& read : deferredReads) {
        auto texture = handles.Texture(read.handle);
        deferredRead = deferredRead && texture && read.bytes->TryResize(pixels * read.texelBytes) &&
                       device.ReadTexture(texture.Value(), 0, 0, read.bytes->View()).IsOk();
        RetireHandle(device, handles, read.handle, removals);
    }

    Check(deferredRead, "the deferred view colors, depths and GBufferA read back");
    out.ok = out.ok && deferredRead;
    RetireHandle(device, handles, exportedDepth, removals);
    RetireHandle(device, handles, exportedColor, removals);
    RetireHandle(device, handles, exportedSwapped, removals);
    // 벽 뒤 인스턴스 마커(27.8절)다.
    if (auto flagBuffer = handles.Buffer(exportedFlags); flagBuffer && flagCount > 0) {
        Array<uint32> flags(allocator);
        if (flags.TryResize(flagCount) &&
            device
                .ReadBuffer(
                    flagBuffer.Value(), 0,
                    Span<uint8>(reinterpret_cast<uint8*>(flags.Data()), flagCount * sizeof(uint32)))
                .IsOk()) {
            out.hiddenMaskedFlag =
                hiddenCandidates[0] < flagCount ? flags[hiddenCandidates[0]] : NoCullingFlag;
            out.hiddenWpoFlag =
                hiddenCandidates[1] < flagCount ? flags[hiddenCandidates[1]] : NoCullingFlag;
        }
    }

    RetireHandle(device, handles, exportedFlags, removals);
    RetireHandle(device, handles, exportedLit, removals);
    // 안개 프레임 장면 색(28.2절)이다.
    Array<uint8>* foggedBytes[2] = {&out.foggedLit, &out.foggedDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedFogged[path]);
        const bool read =
            texture && foggedBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, foggedBytes[path]->View()).IsOk();
        if (!read) {
            foggedBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedFogged[path], removals);
    }

    // 투명 프레임 장면 색(28.3절)이다.
    Array<uint8>* translucentBytes[2] = {&out.translucentLit, &out.translucentDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedTranslucent[path]);
        const bool read =
            texture && translucentBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, translucentBytes[path]->View()).IsOk();
        if (!read) {
            translucentBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedTranslucent[path], removals);
    }

    // 굴절 프레임 장면 색(28.4절)이다.
    Array<uint8>* distortedBytes[2] = {&out.distortedLit, &out.distortedDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedDistorted[path]);
        const bool read =
            texture && distortedBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, distortedBytes[path]->View()).IsOk();
        if (!read) {
            distortedBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedDistorted[path], removals);
    }

    Array<uint8>* unseparatedBytes[2] = {&out.distortedUnseparatedLit,
                                         &out.distortedUnseparatedDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedDistortedUnseparated[path]);
        const bool read =
            texture && unseparatedBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, unseparatedBytes[path]->View()).IsOk();
        if (!read) {
            unseparatedBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedDistortedUnseparated[path], removals);
    }

    Array<uint8>* afterDofBytes[2] = {&out.distortedAfterDofLit, &out.distortedAfterDofDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedDistortedAfterDof[path]);
        const bool read =
            texture && afterDofBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, afterDofBytes[path]->View()).IsOk();
        if (!read) {
            afterDofBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedDistortedAfterDof[path], removals);
    }

    // 대기 프레임 장면 색과 LUT 넷(28.5절)이다.
    Array<uint8>* skyBytes[2] = {&out.skyLit, &out.skyDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedSky[path]);
        const bool read = texture && skyBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
                          device.ReadTexture(texture.Value(), 0, 0, skyBytes[path]->View()).IsOk();
        if (!read) {
            skyBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedSky[path], removals);
    }

    // 대기 위 안개·투명 프레임 장면 색(28.5절 RS5d3)이다.
    render::RenderHandle* skyOverHandles[4] = {&exportedSkyFogged[0], &exportedSkyFogged[1],
                                               &exportedSkyTranslucent[0],
                                               &exportedSkyTranslucent[1]};
    Array<uint8>* skyOverBytes[4] = {&out.skyFoggedLit, &out.skyFoggedDeferredLit,
                                     &out.skyTranslucentLit, &out.skyTranslucentDeferredLit};
    for (uint32 index = 0; index < 4; ++index) {
        auto texture = handles.Texture(*skyOverHandles[index]);
        const bool read =
            texture && skyOverBytes[index]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, skyOverBytes[index]->View()).IsOk();
        if (!read) {
            skyOverBytes[index]->Clear();
        }

        RetireHandle(device, handles, *skyOverHandles[index], removals);
    }

    Array<uint8>* lutBytes[5] = {&out.skyTransmittance, &out.skyMultiScattering, &out.skyViewLut,
                                 &out.skyAerialPerspective, &out.skyDistantLight};
    const usize lutTexels[5] = {
        static_cast<usize>(render::SkyTransmittanceLutWidth) * render::SkyTransmittanceLutHeight,
        static_cast<usize>(render::SkyMultiScatteringLutSize) * render::SkyMultiScatteringLutSize,
        static_cast<usize>(render::SkyViewLutWidth) * render::SkyViewLutHeight,
        static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
            render::SkyAerialPerspectiveLutSize * render::SkyAerialPerspectiveLutDepth,
        1};
    for (uint32 index = 0; index < 5; ++index) {
        auto texture = handles.Texture(exportedSkyLuts[index]);
        const bool read = texture &&
                          lutBytes[index]->TryResize(lutTexels[index] * render::SkyLutChannels *
                                                     sizeof(uint16)) &&
                          device.ReadTexture(texture.Value(), 0, 0, lutBytes[index]->View()).IsOk();
        if (!read) {
            lutBytes[index]->Clear();
        }

        RetireHandle(device, handles, exportedSkyLuts[index], removals);
    }

    // sky light 프레임 장면 색과 장면 capture(30.2절 RS7a2 — RendererGpu가 export한 handle)다.
    Array<uint8>* skyLightBytes[2] = {&out.skyLightLit, &out.skyLightDeferredLit};
    for (uint32 path = 0; path < 2; ++path) {
        auto texture = handles.Texture(exportedSkyLight[path]);
        const bool read =
            texture && skyLightBytes[path]->TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(texture.Value(), 0, 0, skyLightBytes[path]->View()).IsOk();
        if (!read) {
            skyLightBytes[path]->Clear();
        }

        RetireHandle(device, handles, exportedSkyLight[path], removals);
    }

    // 반사 capture(30.3절 RS7b2): 장면 B view 색과 cube array slot 0 mip 0 여섯 면이다.
    {
        const render::RendererGpu::ReflectionCaptureHandles captures =
            gpu.LatestReflectionCaptures(idB);
        auto captureView = handles.Texture(exportedCaptureView);
        auto cubeArray = handles.Texture(captures.cubeArray);
        out.captureSize = captures.size;
        out.captureCubes = captures.cubes;
        const usize faceBytes = usize{captures.size} * captures.size * 4 * sizeof(uint16);
        bool read =
            captureView && cubeArray && captures.size != 0 && captures.cubes >= 1 &&
            out.captureViewColor.TryResize(pixels * 4 * sizeof(uint16)) &&
            device.ReadTexture(captureView.Value(), 0, 0, out.captureViewColor.View()).IsOk() &&
            out.captureFaces.TryResize(faceBytes * render::ReflectionCaptureFaceCount *
                                       captures.cubes);
        // mip 0의 모든 층(cube × 6면 — 층 = slot × 6 + face)을 한 번에 읽는다(plane 0).
        read = read && device.ReadTexture(cubeArray.Value(), 0, 0, out.captureFaces.View()).IsOk();

        if (!read) {
            printf("    reflection capture readback failed: view %d, array %d, size %u, cubes %u\n",
                   captureView ? 1 : 0, cubeArray ? 1 : 0, captures.size, captures.cubes);
            out.captureViewColor.Clear();
            out.captureFaces.Clear();
        }

        RetireHandle(device, handles, exportedCaptureView, removals);
    }

    const render::RendererGpu::SkyLightHandles skyHandles = gpu.LatestSkyLight(idE);
    out.skyLightCubeSize = skyHandles.size;
    // 렌더러의 선택 함수를 거치지 않고 UE 규칙(SystemTextures.cpp:539–543)으로 따로 정한다 — 선택이
    // 틀리면 CPU 참조 테이블의 양자화가 달라 장면 E 대조가 어긋난다.
    out.preintegratedGfFormat =
        graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(graphics::PixelFormat::RG16Unorm),
                                     graphics::PixelFormatCaps::Sampled |
                                         graphics::PixelFormatCaps::Filterable)
            ? graphics::PixelFormat::RG16Unorm
            : graphics::PixelFormat::RG8Unorm;
    auto skyCube = handles.Texture(skyHandles.cube);
    auto skyIrradiance = handles.Texture(skyHandles.irradiance);
    bool skyRead = skyCube && skyIrradiance && skyHandles.size != 0;
    usize skyCubeBytes = 0;
    for (uint32 mip = 0; skyRead && mip < render::SkyLightCubeMipCount(skyHandles.size); ++mip) {
        skyCubeBytes += usize{render::CubeFaceCount} * (skyHandles.size >> mip) *
                        (skyHandles.size >> mip) * 4 * sizeof(uint16);
    }

    skyRead =
        skyRead && out.skyLightCube.TryResize(skyCubeBytes) &&
        out.skyLightIrradiance.TryResize(render::SkyIrradianceElementCount * 4 * sizeof(float));
    usize skyOffset = 0;
    for (uint32 mip = 0; skyRead && mip < render::SkyLightCubeMipCount(skyHandles.size); ++mip) {
        const usize bytes = usize{render::CubeFaceCount} * (skyHandles.size >> mip) *
                            (skyHandles.size >> mip) * 4 * sizeof(uint16);
        skyRead = device
                      .ReadTexture(skyCube.Value(), mip, 0,
                                   Span<uint8>(out.skyLightCube.Data() + skyOffset, bytes))
                      .IsOk();
        skyOffset += bytes;
    }

    skyRead = skyRead &&
              device.ReadTexture(skyIrradiance.Value(), 0, 0, out.skyLightIrradiance.View()).IsOk();
    if (!skyRead) {
        out.skyLightCube.Clear();
        out.skyLightIrradiance.Clear();
    }

    close();
}

// 장면 E MSAA 실행(31.9절 RS8b3)의 프레임이다: 1에 장면을 더하고 2–4는 조명만(시간을 잰다), 5에
// 안개·대기·대기 광원을 더하고 6–8은 안개·대기(시간을 잰다), 9에 결과를 export한다. 잰 프레임은
// 장면·안개를 더한 프레임 바로 뒤 MsaaSceneTimedFrames개다.
constexpr uint32 MsaaSceneTimedFrames = 3;
constexpr uint64 MsaaSceneSkyFrame = FirstFrame + 1 + MsaaSceneTimedFrames;
constexpr uint64 MsaaSceneExportFrame = MsaaSceneSkyFrame + 1 + MsaaSceneTimedFrames;
// 프레임마다 world y로 움직이는 기운 cube(장면 E 둘째 인스턴스)와 그 거리(cm)다(velocity·TAA 이력).
constexpr uint32 MsaaSceneMovingInstance = 1;
constexpr double MsaaSceneCubeStep = 2.0;
constexpr double MsaaSceneNanosecondsPerMillisecond = 1.0e6;
// 분리 반투명 plane 수(AfterDOF 사본 넷 + AfterMotionBlur 하나 — 28.4.2절 RS5c3)와 AfterMotionBlur
// plane이다: 카메라 앞 420 cm(움직이는 cube 350 cm 뒤, 벽 500 cm 앞), 한 변 100 cm, 중심 (y, z)
// = (−30, −30)이라 왼쪽 아래 일부가 export 프레임 cube(y −64 cm) 뒤에 가린다.
constexpr uint32 MsaaSceneSeparatedPlaneCount = TranslucentPlaneCount + 1;
const Mat4d MsaaSceneAfterMotionBlurPlane =
    Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(420.0, -30.0, -30.0));

// AfterMotionBlur plane의 CPU 기하(28.4.2절 RS5c3)다: 픽셀 중심 광선이 plane 앞면에 맞으면 그 점의
// 장치 깊이(reversed-Z), 아니면 0이다(불투명 가림은 보지 않는다).
void ReferenceAfterMotionBlurDepth(const render::RenderView& view, Array<float>& out) noexcept {
    const usize pixels = static_cast<usize>(view.bufferSize.x) * view.bufferSize.y;
    if (!out.TryResize(pixels)) {
        out.Clear();
        return;
    }

    const double frontSign = FrontSign();
    const Mat4d inverse = (MsaaSceneAfterMotionBlurPlane * Mat4d::Translation(-view.cameraLocation))
                              .TryInverse()
                              .Value();
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < view.bufferSize.x; ++x) {
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            double t = 1e300;
            double u = 0.0;
            double v = 0.0;
            float depth = 0.0f;
            if (IntersectMesh(Shape::Plane, inverse.TransformPoint(origin),
                              inverse.TransformVector(direction), false, frontSign, t, u, v)) {
                const Vec3d hit = origin + direction * t;
                const Vec4d clip =
                    view.translatedWorldToClip.TransformVector4(Vec4d(hit.x, hit.y, hit.z, 1.0));
                depth = static_cast<float>(clip.z / clip.w);
            }

            out[static_cast<usize>(y) * view.bufferSize.x + x] = depth;
        }
    }
}

// 장면 E를 렌더러 표본 수 samples로 그려 마지막 프레임을 읽는다(31.9절 RS8b3). view는 Forward+
// 대조(AA 없음)·같은 카메라 Deferred·Forward+ TAA 셋이고 prepass를 켠다. 그림자 설정은 prepass 켬
// 실행(RunScene)과 같다.
void RunMsaaScene(graphics::Device& device, Allocator& allocator,
                  render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                  render::ShaderSet& projectShaders, const render::SharedConstantSlotTable& slots,
                  LoadedContent& content, const MaterialMesh& cube, const MaterialMesh& plane,
                  uint32 samples, Array<render::RenderHandle>& removals,
                  MsaaSceneReadback& out) noexcept {
    out.requestedSamples = samples;
    out.size = IntVec2(SceneSize, SceneSize);
    render::MsaaResolveShaders unpack;
    const bool unpackOpen = samples == 1 || render::OpenMsaaResolve(engineShaders, unpack).IsOk();
    Check(unpackOpen, "the MSAA unpack shaders open for the MSAA scene run");
    if (!unpackOpen) {
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.texelsPerPixelPoint *= TestShadowTexelsPerPixelScale;
    desc.shadows.texelsPerPixelSpot *= TestShadowTexelsPerPixelScale;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    gpuDesc.msaaSampleCount = samples;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the MSAA scene renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    render::RenderMaterialId sectionsE[SceneECount];
    render::RenderInstanceAdd addsE[SceneECount];
    FillSceneEAdds(meshAdds, sectionsE, addsE);
    render::RenderLightAdd lightsE[SceneELightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        lightsE[index] = {render::RenderLightId{SlotHandle{index, 1}}, SceneELight(index)};
    }

    const render::RenderLightAdd atmosphereLights[render::RenderAtmosphereLightCount] = {
        {render::RenderLightId{SlotHandle{SceneEAtmosphereLightRow, 1}}, SceneEAtmosphereLight()},
        {render::RenderLightId{SlotHandle{SceneESecondAtmosphereLightRow, 1}},
         SceneESecondAtmosphereLight()}};
    // 대기 프레임에 더하는 분리 반투명 plane(28.4.2절 RS5c3)이다: 장면 E 투명 plane 자리의 AfterDOF
    // 사본 넷과 일부가 움직이는 cube 뒤인 AfterMotionBlur plane 하나다.
    render::RenderMaterialId sectionsSeparated[MsaaSceneSeparatedPlaneCount];
    render::RenderInstanceAdd addsSeparated[MsaaSceneSeparatedPlaneCount];
    for (uint32 index = 0; index < MsaaSceneSeparatedPlaneCount; ++index) {
        const bool afterMotionBlur = index == TranslucentPlaneCount;
        const Mat4d& localToWorld =
            afterMotionBlur ? MsaaSceneAfterMotionBlurPlane : TranslucentPlanes[index].localToWorld;
        sectionsSeparated[index] =
            MaterialIdOf(afterMotionBlur ? TestMaterial::TranslucentAfterMotionBlur
                                         : AfterDofCopyOf(TranslucentPlanes[index].material));
        render::RenderInstanceDesc& instance = addsSeparated[index].desc;
        addsSeparated[index].id = render::RenderInstanceId{SlotHandle{SceneECount + index, 1}};
        instance.mesh = meshAdds[1].id;
        instance.localToWorld = localToWorld;
        instance.actorWorldPosition = localToWorld.GetTranslation();
        instance.flags = render::RenderInstanceVisible;
        instance.sectionMaterials =
            Span<const render::RenderMaterialId>(&sectionsSeparated[index], 1);
    }

    // Forward+ 대조 view는 jitter·화면 AO가 없다(RunScene view와 같다).
    render::ViewDesc views[MsaaSceneViewCount];
    render::ViewDesc& forward = views[MsaaSceneForwardView];
    forward.id = render::ViewId{SlotHandle{MsaaSceneForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = out.size;
    forward.bufferSize = out.size;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    views[MsaaSceneDeferredView] = forward;
    views[MsaaSceneDeferredView].id = render::ViewId{SlotHandle{MsaaSceneDeferredView, 1}};
    views[MsaaSceneDeferredView].renderPath = render::RenderPath::Deferred;
    views[MsaaSceneTemporalView] = forward;
    views[MsaaSceneTemporalView].id = render::ViewId{SlotHandle{MsaaSceneTemporalView, 1}};
    views[MsaaSceneTemporalView].post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    const render::RenderSceneId sceneId{3, 3, 0};
    double timedNanoseconds[2] = {};
    for (uint64 frame = FirstFrame; frame <= MsaaSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = sceneId;
        packet.views = Span<const render::ViewDesc>(views, MsaaSceneViewCount);
        render::RenderInstanceTransform moved;
        moved.id = addsE[MsaaSceneMovingInstance].id;
        moved.localToWorld =
            SceneE[MsaaSceneMovingInstance].localToWorld *
            Mat4d::Translation(
                Vec3d(0.0, MsaaSceneCubeStep * static_cast<double>(frame - FirstFrame), 0.0));
        moved.actorWorldPosition = moved.localToWorld.GetTranslation();
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = meshAdds;
            packet.changes.adds = addsE;
            packet.changes.lightAdds = lightsE;
        } else {
            packet.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
        }

        if (frame == MsaaSceneSkyFrame) {
            packet.changes.fogChanged = true;
            packet.changes.fog = SceneEFog();
            packet.changes.skyAtmosphereChanged = true;
            packet.changes.skyAtmosphere = SceneEAtmosphere();
            packet.changes.lightAdds = atmosphereLights;
            packet.changes.adds = addsSeparated;
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[MsaaSceneExportCount] = {};
        bool ok = true;
        uint64 started = 0;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, sceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, sceneId, outputs, frameRetired)
                     .IsOk() &&
                 outputs.Size() == MsaaSceneViewCount;
            Check(ok, "the MSAA scene applies, uploads and adds the scene passes of three views");
            if (!ok) {
                printf("    msaa scene %ux frame %llu: graph '%.*s'\n", samples,
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            bool* historyCopied = nullptr;
            if (ok && frame == MsaaSceneExportFrame) {
                const render::RendererSceneOutput& deferred = outputs[MsaaSceneDeferredView];
                out.forwardSamples = outputs[MsaaSceneForwardView].sampleCount;
                out.deferredSamples = deferred.sampleCount;
                out.temporalSamples = outputs[MsaaSceneTemporalView].sampleCount;
                out.deferredWithoutMsaa = deferred.sceneColorMsaa.IsNull() &&
                                          deferred.depthMsaa.IsNull() &&
                                          deferred.velocityMsaa.IsNull();
                out.temporalFromHistory = !renderer.Views()[MsaaSceneTemporalView].historyReset;
                out.floatDepth = gpu.SceneDepthFormat() == graphics::PixelFormat::D32FloatS8Uint;
                out.deviceFloatDepth = graphics::HasPixelFormatCaps(
                    device.GetPixelFormatCaps(graphics::PixelFormat::D32FloatS8Uint),
                    graphics::PixelFormatCaps::DepthStencil | graphics::PixelFormatCaps::Sampled);
                out.deviceSamples =
                    render::SelectMsaaSampleCount(device, gpu.SceneDepthFormat(), samples);
                out.postComposePasses =
                    CountGraphPasses(graph, 0, PostTranslucencyComposePassLabel);
                ReferenceAfterMotionBlurDepth(renderer.Views()[MsaaSceneForwardView].view,
                                              out.afterMotionBlurPlaneDepth);
                ok = ExportMsaaSceneFrame(
                    graph, cache, engineShaders, unpack, outputs[MsaaSceneForwardView],
                    outputs[MsaaSceneTemporalView], out.size, exported, historyCopied);
                Check(ok, "the MSAA scene outputs export");
            }

            started = platform::MonotonicNanoseconds();
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the MSAA scene graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
            if (ok && historyCopied != nullptr) {
                ok = *historyCopied;
                Check(ok, "the MSAA scene TAA history copies");
            }
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the MSAA scene frame");
        const double elapsed = static_cast<double>(platform::MonotonicNanoseconds() - started);
        if (frame > FirstFrame && frame < MsaaSceneSkyFrame) {
            timedNanoseconds[0] += elapsed;
        } else if (frame > MsaaSceneSkyFrame && frame < MsaaSceneExportFrame) {
            timedNanoseconds[1] += elapsed;
        }

        if (ok && frame == MsaaSceneExportFrame) {
            ReadMsaaSceneFrame(device, handles, exported, out);
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    out.litFrameMs =
        timedNanoseconds[0] / MsaaSceneTimedFrames / MsaaSceneNanosecondsPerMillisecond;
    out.skyFogFrameMs =
        timedNanoseconds[1] / MsaaSceneTimedFrames / MsaaSceneNanosecondsPerMillisecond;
    close();
}

// 장면 F(31.10절 RS8c1)다: M_MaskedCoverage plane 하나가 view 전체를 덮는다. Rotator(90, 0, 0)이면
// local X(U)가 world +Z라 U는 화면 행을 따라 바뀌고 한 행 안에서 일정하다. 카메라 앞 300 cm, 배율
// 8(한 변 800 cm), z −60 cm에 두어 view 안 U가 약 0.20…0.95다(clip 0.3333과 4x 마지막 경계 U ≈
// 0.9167이 view 안, plane 가장자리는 view 밖).
const SceneInstance CoveragePlane{
    Shape::Plane, TestMaterial::MaskedCoverage,
    Place(Vec3d(8.0, 8.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(300.0, 0.0, -60.0))};
// 장면 F는 둘째 프레임을 읽는다(첫 프레임이 장면을 더한다).
constexpr uint64 CoverageSceneExportFrame = FirstFrame + 1;

// 픽셀 중심 광선이 장면 F plane에 맞은 곳의 U다(맞지 않으면 CoverageSceneMissU).
void ReferenceCoverageU(const render::RenderView& view, Array<double>& out) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const Mat4d inverse = (CoveragePlane.localToWorld * toCameraRelative).TryInverse().Value();
    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            double t = 1e300;
            double u = 0.0;
            double v = 0.0;
            const bool hit =
                IntersectMesh(Shape::Plane, inverse.TransformPoint(origin),
                              inverse.TransformVector(direction), false, frontSign, t, u, v);
            out[static_cast<usize>(y) * width + x] = hit ? u : CoverageSceneMissU;
        }
    }
}

// 장면 F를 렌더러 표본 수 samples로 그려 마지막 프레임을 읽는다(31.10절 RS8c1). view는 Forward+(AA
// 없음)와 같은 카메라 Deferred 둘이고 prepass를 켠다. 광원·그림자가 없다(Unlit).
void RunCoverageScene(graphics::Device& device, Allocator& allocator,
                      render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                      render::ShaderSet& projectShaders,
                      const render::SharedConstantSlotTable& slots, LoadedContent& content,
                      const MaterialMesh& plane, uint32 samples,
                      Array<render::RenderHandle>& removals, CoverageSceneReadback& out) noexcept {
    out.requestedSamples = samples;
    out.size = IntVec2(SceneSize, SceneSize);
    render::MsaaResolveShaders unpack;
    const bool unpackOpen = samples == 1 || render::OpenMsaaResolve(engineShaders, unpack).IsOk();
    Check(unpackOpen, "the MSAA unpack shaders open for the coverage scene run");
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    if (!unpackOpen || !out.u.TryResize(pixels)) {
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    gpuDesc.msaaSampleCount = samples;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the coverage scene renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdd{render::RenderMeshId{SlotHandle{0, 1}},
                                        MeshDescOf(plane, true)};
    const render::RenderMaterialId section = MaterialIdOf(CoveragePlane.material);
    render::RenderInstanceAdd instanceAdd;
    instanceAdd.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instanceAdd.desc.mesh = meshAdd.id;
    instanceAdd.desc.localToWorld = CoveragePlane.localToWorld;
    instanceAdd.desc.actorWorldPosition = CoveragePlane.localToWorld.GetTranslation();
    // plane이 그림자를 드리우고 directional이 그림자를 만든다(Unlit이라 색은 바뀌지 않는다): 그림자
    // pass가 view 0 View 블록을 먼저 채우는 경로(RendererGpu viewZeroCommitted)를 MSAA view 0이
    // 읽게 한다.
    instanceAdd.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    instanceAdd.desc.sectionMaterials = Span<const render::RenderMaterialId>(&section, 1);
    const render::RenderLightAdd shadowLight{render::RenderLightId{SlotHandle{0, 1}},
                                             SceneELight(0)};
    render::ViewDesc views[CoverageSceneViewCount];
    render::ViewDesc& forward = views[CoverageSceneForwardView];
    forward.id = render::ViewId{SlotHandle{CoverageSceneForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = out.size;
    forward.bufferSize = out.size;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    views[CoverageSceneDeferredView] = forward;
    views[CoverageSceneDeferredView].id = render::ViewId{SlotHandle{CoverageSceneDeferredView, 1}};
    views[CoverageSceneDeferredView].renderPath = render::RenderPath::Deferred;
    const render::RenderSceneId sceneId{4, 4, 0};
    for (uint64 frame = FirstFrame; frame <= CoverageSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = sceneId;
        packet.views = Span<const render::ViewDesc>(views, CoverageSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instanceAdd, 1);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&shadowLight, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[CoverageSceneExportCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, sceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, sceneId, outputs, frameRetired)
                     .IsOk() &&
                 outputs.Size() == CoverageSceneViewCount;
            Check(ok, "the coverage scene applies, uploads and adds the scene passes of two views");
            if (!ok) {
                printf("    coverage scene %ux frame %llu: graph '%.*s'\n", samples,
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            if (ok && frame == CoverageSceneExportFrame) {
                out.forwardSamples = outputs[CoverageSceneForwardView].sampleCount;
                out.deferredSamples = outputs[CoverageSceneDeferredView].sampleCount;
                out.floatDepth = gpu.SceneDepthFormat() == graphics::PixelFormat::D32FloatS8Uint;
                out.deviceFloatDepth = graphics::HasPixelFormatCaps(
                    device.GetPixelFormatCaps(graphics::PixelFormat::D32FloatS8Uint),
                    graphics::PixelFormatCaps::DepthStencil | graphics::PixelFormatCaps::Sampled);
                out.deviceSamples =
                    render::SelectMsaaSampleCount(device, gpu.SceneDepthFormat(), samples);
                for (const render::ShadowViewSetup& setup : renderer.Shadows().views) {
                    out.shadowPlaced = out.shadowPlaced || setup.placed;
                }

                ReferenceCoverageU(renderer.Views()[CoverageSceneForwardView].view, out.u);
                ok = ExportCoverageSceneFrame(
                    graph, cache, engineShaders, unpack, outputs[CoverageSceneForwardView],
                    outputs[CoverageSceneDeferredView], out.size, exported);
                Check(ok, "the coverage scene outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the coverage scene graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the coverage scene frame");
        if (ok && frame == CoverageSceneExportFrame) {
            ReadCoverageSceneFrame(device, handles, exported, out);
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// ---------------------------------------------------------------------------------------------
// 장면 S(반투명 scene 공급 — Renderer 28.7절 RS5f1)
// ---------------------------------------------------------------------------------------------

// 장면 S의 불투명 면이다(첫 프레임에 장면 E와 함께 — 판 없는 기준에도 있다, 그림자 없음).
// - 기운 면은 pitch 60°·yaw 35°라 DepthFade plane과 probe 뒤 깊이가 texel마다 약 3 cm 바뀐다(28.7절
//   개정 226 — 평평한 벽은 조회 UV가 틀려도 결과가 같았다).
// - 반대쪽 벽은 반대쪽 view 앞 약 400 cm에서 두 축으로 기울어(pitch −75°·yaw 15°) 정점 probe 네
//   정점이 서로 다른 깊이(약 367–440 cm)를 읽는다(28.7.1절 RS5f2a — yaw만 기울이면 위아래 정점이
//   같은 열이라 y 뒤집기 판이 보이지 않는다).
// - 모서리 plane은 +X view 사각형 왼쪽 아래 모서리 texel을 200 cm에서 덮는다(probe 점 C의 clamp 된
//   표본 — 28.7.1절 RS5f2a).
// - 옆 벽과 그 앞의 조각(Unlit·Cloth·기운 TwoSidedFoliage·LitOccluded cube·Subsurface·ClearCoat)은
//   +Y view의 GBuffer probe 뒤다(28.7.1절 RS5f2a — probe마다 아래 조건 셋: Normal 아래 Unlit, Misc
//   아래 머티리얼 AO와 cube·벽 사이 화면 AO, Custom 아래 Subsurface와 ClearCoat, Derived 아래
//   metallic 0.25 벽).
const SceneInstance SceneSupplyOpaque[] = {
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(3.0, 3.0, 1.0), Rotator<double>(60.0, 35.0, 0.0), Vec3d(470.0, 70.0, 20.0))},
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(5.0, 5.0, 1.0), Rotator<double>(-75.0, 15.0, 0.0), Vec3d(-400.0, 0.0, 0.0))},
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(0.5, 0.5, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(200.0, -190.0, -190.0))},
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(5.0, 5.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(0.0, 400.0, 0.0))},
    {Shape::Plane, TestMaterial::UnlitConstant,
     Place(Vec3d(0.7, 0.7, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(100.0, 340.0, 140.0))},
    {Shape::Plane, TestMaterial::Cloth,
     Place(Vec3d(0.7, 0.7, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-100.0, 340.0, 140.0))},
    {Shape::Plane, TestMaterial::TwoSidedFoliage,
     Place(Vec3d(0.7, 0.7, 1.0), Rotator<double>(70.0, 110.0, 0.0), Vec3d(90.0, 340.0, -10.0))},
    {Shape::Cube, TestMaterial::LitOccluded,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(20.0, 30.0, 10.0), Vec3d(-90.0, 375.0, 0.0))},
    {Shape::Plane, TestMaterial::Subsurface,
     Place(Vec3d(0.5, 0.5, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-40.0, 340.0, -150.0))},
    {Shape::Plane, TestMaterial::ClearCoat,
     Place(Vec3d(0.5, 0.5, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-120.0, 340.0, -130.0))}};
constexpr uint32 SceneSupplyOpaqueCount = sizeof(SceneSupplyOpaque) / sizeof(SceneSupplyOpaque[0]);
// 장면 S의 투명 plane이다(그림자 없음). M_SceneDepthFade는 카메라를 보고 기운 면 앞에 있어 일부는
// 기운 면에 가리고 일부는 페이드 거리 20 cm 안이다. M_SceneColorTint는 cube 앞에 있고 offset
// (0.05, −0.04)가 cube 가장자리와 벽을 읽는다. probe는 기운 면·cube 앞이고, 정점 probe는 반대쪽 벽
// 앞 300 cm다(반대쪽 view만 본다). 앞의 셋은 화면에서 서로 겹치지 않는다. GBuffer probe 여섯은 옆
// view 앞 250 cm의 2열 × 3행이다(Normal·Surface / Color·Misc / Derived·Custom — 화면 왼쪽부터).
const SceneInstance SceneSupplyPlanes[] = {
    {Shape::Plane, TestMaterial::SceneDepthFade,
     Place(Vec3d(1.5, 1.5, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(440.0, 110.0, 80.0))},
    {Shape::Plane, TestMaterial::SceneColorTint,
     Place(Vec3d(0.8, 0.8, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(260.0, -45.0, -15.0))},
    {Shape::Plane, TestMaterial::SceneSupplyProbe,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(360.0, 50.0, -55.0))},
    {Shape::Plane, TestMaterial::SceneSupplyVertexProbe,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(-90.0, 0.0, 0.0), Vec3d(-300.0, 0.0, 0.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferNormal,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(60.0, 250.0, 115.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferSurface,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-60.0, 250.0, 115.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferColor,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(60.0, 250.0, 0.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferMisc,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-60.0, 250.0, 0.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferDerived,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(60.0, 250.0, -115.0))},
    {Shape::Plane, TestMaterial::SceneSupplyGBufferCustom,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 90.0, 0.0), Vec3d(-60.0, 250.0, -115.0))}};
constexpr uint32 SceneSupplyPlaneCount = sizeof(SceneSupplyPlanes) / sizeof(SceneSupplyPlanes[0]);
constexpr uint8 SceneSupplyPlaneMarks[SceneSupplyPlaneCount] = {
    SceneSupplyDepthFadePlane,    SceneSupplyColorTintPlane,     SceneSupplyProbePlane,
    SceneSupplyVertexProbePlane,  SceneSupplyGBufferNormalPlane, SceneSupplyGBufferSurfacePlane,
    SceneSupplyGBufferColorPlane, SceneSupplyGBufferMiscPlane,   SceneSupplyGBufferDerivedPlane,
    SceneSupplyGBufferCustomPlane};
constexpr uint32 SceneSupplyVertexProbeInstance = 3;
static_assert(SceneSupplyPlaneMarks[SceneSupplyVertexProbeInstance] == SceneSupplyVertexProbePlane,
              "the vertex probe instance carries the vertex probe mark");
// 장면 S의 DBuffer 조회 불투명 면이다(28.7.2절 RS5f2b): −Y view 앞 400 cm 벽(decal 상자 밖)과 250
// cm의 Unlit probe 넷(2열 × 2행 — Color·Normal / Surface·Alpha, 화면 왼쪽 위부터)이다. probe는
// 카메라를 보고(+Y 법선) decal을 받는다.
const SceneInstance SceneSupplyDBufferOpaque[] = {
    {Shape::Plane, TestMaterial::LitConstant,
     Place(Vec3d(5.0, 5.0, 1.0), Rotator<double>(90.0, -90.0, 0.0), Vec3d(0.0, -400.0, 0.0))},
    {Shape::Plane, TestMaterial::DBufferLookupColor,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, -90.0, 0.0), Vec3d(-70.0, -250.0, 65.0))},
    {Shape::Plane, TestMaterial::DBufferLookupNormal,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, -90.0, 0.0), Vec3d(70.0, -250.0, 65.0))},
    {Shape::Plane, TestMaterial::DBufferLookupSurface,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, -90.0, 0.0), Vec3d(-70.0, -250.0, -65.0))},
    {Shape::Plane, TestMaterial::DBufferLookupAlpha,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, -90.0, 0.0), Vec3d(70.0, -250.0, -65.0))}};
constexpr uint32 SceneSupplyDBufferOpaqueCount =
    sizeof(SceneSupplyDBufferOpaque) / sizeof(SceneSupplyDBufferOpaque[0]);
// 면마다의 probe 마커다(벽은 probe가 아니다).
constexpr uint8 SceneSupplyDBufferMarks[SceneSupplyDBufferOpaqueCount] = {
    SceneSupplyNoPlane, SceneSupplyDBufferColorProbe, SceneSupplyDBufferNormalProbe,
    SceneSupplyDBufferSurfaceProbe, SceneSupplyDBufferAlphaProbe};
// DBuffer decal이다(world — 투영 축 local X가 −Y, 반 두께 30 cm). base color decal은 probe 면
// 가운데, 법선 decal은 probe 면이 local x 0.85(깊이 끝 fade 0.6)에 오게 카메라 쪽으로 옮긴다.
// 상자마다 probe 일부만 덮어 덮인 픽셀과 clear 픽셀이 함께 남는다. Alpha probe는 base color 상자와
// 작은 법선 상자가 함께 덮는다.
struct SceneSupplyDBufferDecal {
    bool baseColor = true;
    Vec3d center;
    double halfX = 0.0;
    double halfZ = 0.0;
};
constexpr double SceneSupplyDBufferDecalHalfDepth = 30.0;
constexpr double SceneSupplyDBufferProbeY = -250.0;
constexpr double SceneSupplyDBufferNormalDecalY =
    SceneSupplyDBufferProbeY + 0.85 * SceneSupplyDBufferDecalHalfDepth;
const SceneSupplyDBufferDecal SceneSupplyDBufferDecals[] = {
    {true, Vec3d(-10.0, SceneSupplyDBufferProbeY, 105.0), 60.0, 60.0},
    {false, Vec3d(210.0, SceneSupplyDBufferNormalDecalY, 105.0), 60.0, 60.0},
    {false, Vec3d(-10.0, SceneSupplyDBufferNormalDecalY, -105.0), 60.0, 60.0},
    {true, Vec3d(210.0, SceneSupplyDBufferProbeY, -105.0), 60.0, 60.0},
    {false, Vec3d(160.0, SceneSupplyDBufferNormalDecalY, -50.0), 30.0, 30.0}};
constexpr uint32 SceneSupplyDBufferDecalCount =
    sizeof(SceneSupplyDBufferDecals) / sizeof(SceneSupplyDBufferDecals[0]);
// DBuffer view의 yaw(도 — −Y)다.
constexpr double SceneSupplyDBufferYawDegrees = -90.0;
// 원점이 아닌 view 사각형의 시작(픽셀)과 버퍼 여유다(사각형 오른쪽·아래에도 여유가 남는다).
constexpr int32 SceneSupplyOffsetRectMinX = 32;
constexpr int32 SceneSupplyOffsetRectMinY = 24;
constexpr int32 SceneSupplyOffsetBufferPadX = 48;
constexpr int32 SceneSupplyOffsetBufferPadY = 40;
// 반대쪽을 보는 view와 옆 view의 yaw(도)다.
constexpr double SceneSupplyAwayYawDegrees = 180.0;
constexpr double SceneSupplySideYawDegrees = 90.0;
// 첫 프레임이 장면을 더하고, 둘째 프레임이 판 없는 기준을 읽고, 셋째 프레임이 판을 더하되 옆
// Forward+ view가 반대쪽을 봐 Deferred view만 GBuffer probe를 그리고(Warning 없음 단언), 넷째
// 프레임이 판을 읽는다.
constexpr uint64 SceneSupplyBaselineFrame = FirstFrame + 1;
constexpr uint64 SceneSupplyDeferredOnlyFrame = SceneSupplyBaselineFrame + 1;
constexpr uint64 SceneSupplyPlaneFrame = SceneSupplyDeferredOnlyFrame + 1;
// 셋째 프레임에서 옆 Forward+ view를 돌리는 각(도 — probe 반대쪽 −Y)이다.
constexpr double SceneSupplyTurnAwayDegrees = 180.0;
// view마다의 export 자리다(판 없는 장면 색, 판 있는 장면 색·복사본·깊이, Deferred 옆 view의
// GBuffer A–D, AO를 켠 view의 화면 AO).
constexpr uint32 SceneSupplyBaselineExport = 0;
constexpr uint32 SceneSupplyResultExport = 1;
constexpr uint32 SceneSupplyCopyExport = 2;
constexpr uint32 SceneSupplyDepthExport = 3;
// GBuffer는 A부터 D까지 이어진 네 칸이다.
constexpr uint32 SceneSupplyGBufferAExport = 4;
constexpr uint32 SceneSupplyGBufferCount = 4;
constexpr uint32 SceneSupplyAmbientOcclusionExport =
    SceneSupplyGBufferAExport + SceneSupplyGBufferCount;
// Forward+ DBuffer view의 DBuffer A–C(이어진 세 칸 — 28.7.2절 RS5f2b)다.
constexpr uint32 SceneSupplyDBufferAExport = SceneSupplyAmbientOcclusionExport + 1;
constexpr uint32 SceneSupplyDBufferCount = 3;
constexpr uint32 SceneSupplyExportCount = SceneSupplyDBufferAExport + SceneSupplyDBufferCount;
constexpr render::RenderSceneId SceneSupplySceneId{8, 8, 0};

// 윤곽(래스터 덮임이 픽셀 중심 판정과 갈릴 수 있는 픽셀)이다. 8-이웃과 원래 마커가 다른 마커 있는
// 픽셀을 SceneSupplySilhouette로 바꾼다.
void MarkSceneSupplySilhouettes(const IntVec2& bufferSize, Array<uint8>& marks) noexcept {
    Array<uint8> original(marks.GetAllocator());
    if (!original.TryResize(marks.Size())) {
        return;
    }

    for (usize index = 0; index < marks.Size(); ++index) {
        original[index] = marks[index];
    }

    const int32 width = bufferSize.x;
    for (int32 y = 0; y < bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize texel = static_cast<usize>(y) * width + x;
            if (original[texel] == SceneSupplyNoPlane) {
                continue;
            }

            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    const int32 nx = x + dx;
                    const int32 ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= width || ny >= bufferSize.y) {
                        continue;
                    }

                    if (original[static_cast<usize>(ny) * width + nx] != original[texel]) {
                        marks[texel] = SceneSupplySilhouette;
                    }
                }
            }
        }
    }
}

// 장면 S plane 마커와 plane 픽셀의 view 깊이(cm), 정점 probe 픽셀의 정점 가중이다. 픽셀 중심
// 광선으로 view 사각형 안만 정하고(밖은 NoPlane), 8-이웃과 마커가 다른 plane 픽셀은
// 윤곽(Silhouette)이다.
void ReferenceSceneSupplyPlanes(const render::RenderView& view, Array<uint8>& marks,
                                Array<float>& pixelDepth, Array<float>& vertexWeights) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    Mat4d inverses[SceneSupplyPlaneCount];
    for (uint32 index = 0; index < SceneSupplyPlaneCount; ++index) {
        inverses[index] =
            (SceneSupplyPlanes[index].localToWorld * toCameraRelative).TryInverse().Value();
    }

    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize texel = static_cast<usize>(y) * width + x;
            marks[texel] = SceneSupplyNoPlane;
            pixelDepth[texel] = 0.0f;
            float* weights = vertexWeights.Data() + texel * SceneSupplyVertexProbeCorners;
            for (uint32 corner = 0; corner < SceneSupplyVertexProbeCorners; ++corner) {
                weights[corner] = 0.0f;
            }

            const int32 rx = x - view.viewRectMin.x;
            const int32 ry = y - view.viewRectMin.y;
            if (rx < 0 || ry < 0 || rx >= view.renderSize.x || ry >= view.renderSize.y) {
                continue;
            }

            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, rx, ry, origin, direction);
            double best = 1e300;
            for (uint32 index = 0; index < SceneSupplyPlaneCount; ++index) {
                double t = best;
                double u = 0.0;
                double v = 0.0;
                double corners[SceneSupplyVertexProbeCorners] = {};
                if (!IntersectMesh(Shape::Plane, inverses[index].TransformPoint(origin),
                                   inverses[index].TransformVector(direction), false, frontSign, t,
                                   u, v, nullptr, Span<double>(corners))) {
                    continue;
                }

                best = t;
                marks[texel] = SceneSupplyPlaneMarks[index];
                pixelDepth[texel] = static_cast<float>(
                    view.translatedWorldToView.TransformPoint(origin + direction * t).z);
                for (uint32 corner = 0; corner < SceneSupplyVertexProbeCorners; ++corner) {
                    weights[corner] = index == SceneSupplyVertexProbeInstance
                                          ? static_cast<float>(corners[corner])
                                          : 0.0f;
                }
            }
        }
    }

    MarkSceneSupplySilhouettes(view.bufferSize, marks);
}

// 장면 S DBuffer view 픽셀의 probe 마커다(28.7.2절 RS5f2b — 픽셀 중심 광선이 맞은 가장 가까운
// DBuffer 면의 마커, view 사각형 밖과 벽은 SceneSupplyNoPlane, 이웃과 다른 probe 픽셀은 윤곽).
void ReferenceSceneSupplyDBufferProbes(const render::RenderView& view,
                                       Array<uint8>& marks) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    Mat4d inverses[SceneSupplyDBufferOpaqueCount];
    for (uint32 index = 0; index < SceneSupplyDBufferOpaqueCount; ++index) {
        inverses[index] =
            (SceneSupplyDBufferOpaque[index].localToWorld * toCameraRelative).TryInverse().Value();
    }

    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize texel = static_cast<usize>(y) * width + x;
            marks[texel] = SceneSupplyNoPlane;
            const int32 rx = x - view.viewRectMin.x;
            const int32 ry = y - view.viewRectMin.y;
            if (rx < 0 || ry < 0 || rx >= view.renderSize.x || ry >= view.renderSize.y) {
                continue;
            }

            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, rx, ry, origin, direction);
            double best = 1e300;
            for (uint32 index = 0; index < SceneSupplyDBufferOpaqueCount; ++index) {
                double t = best;
                double u = 0.0;
                double v = 0.0;
                if (IntersectMesh(Shape::Plane, inverses[index].TransformPoint(origin),
                                  inverses[index].TransformVector(direction), false, frontSign, t,
                                  u, v)) {
                    best = t;
                    marks[texel] = SceneSupplyDBufferMarks[index];
                }
            }
        }
    }

    MarkSceneSupplySilhouettes(view.bufferSize, marks);
}

// 정점 probe 정점(내장 plane 메시)의 화면 정렬 uv point texel이다(정점 문맥 SceneTextureDefaultUv —
// 28.7절 개정 226). 모든 정점이 카메라 앞이고 view 사각형 안일 때만 projected다.
void ProjectSceneSupplyVertexProbe(const render::RenderView& view,
                                   SceneSupplyViewReadback& out) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(render::BuiltinMesh::Plane);
    out.vertexProbeProjected = data.vertices.Size() == SceneSupplyVertexProbeCorners;
    if (!out.vertexProbeProjected) {
        return;
    }

    const Mat4d toTranslated = SceneSupplyPlanes[SceneSupplyVertexProbeInstance].localToWorld *
                               Mat4d::Translation(-view.cameraLocation);
    render::SceneSupplyView supply;
    supply.renderSize = Vec2d(view.renderSize.x, view.renderSize.y);
    supply.viewRectMin = Vec2d(view.viewRectMin.x, view.viewRectMin.y);
    supply.bufferSize = Vec2d(view.bufferSize.x, view.bufferSize.y);
    for (uint32 corner = 0; corner < SceneSupplyVertexProbeCorners; ++corner) {
        const Vec3d translated = toTranslated.TransformPoint(PositionOf(data.vertices[corner]));
        const Vec4d clip = view.translatedWorldToClip.TransformVector4(
            Vec4d(translated.x, translated.y, translated.z, 1.0));
        if (clip.w <= 0.0) {
            out.vertexProbeProjected = false;
            return;
        }

        const Vec2d uv = render::SceneScreenAlignedUv(clip, supply);
        const IntVec2 texel = render::ScenePointTexel(uv, view.bufferSize);
        out.vertexProbeTexels[corner] = texel;
        out.vertexProbeProjected = out.vertexProbeProjected && texel.x >= view.viewRectMin.x &&
                                   texel.y >= view.viewRectMin.y &&
                                   texel.x < view.viewRectMin.x + view.renderSize.x &&
                                   texel.y < view.viewRectMin.y + view.renderSize.y;
    }
}

// 장면 S를 렌더러 표본 수 samples로 그려 판 없는 프레임과 판 있는 프레임을 읽는다(28.7절 RS5f1과
// 개정 226, 28.7.1절 RS5f2a). view는 Forward+·Deferred 원점 사각형, Forward+·Deferred 원점이 아닌
// 사각형, 반대쪽 Forward+(AA·화면 AO 없음)와 +Y 옆 view 셋(MaterialSceneSupply.h)이고 모두
// preExposure SceneSupplyPreExposure, prepass 켬이다. 그림자 설정은 RunMsaaScene과 같다.
void RunSceneSupplyFrames(graphics::Device& device, Allocator& allocator,
                          render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                          render::ShaderSet& projectShaders,
                          const render::SharedConstantSlotTable& slots, LoadedContent& content,
                          const MaterialMesh& cube, const MaterialMesh& plane, uint32 samples,
                          Array<render::RenderHandle>& removals, LogSystem& logs,
                          const SceneSupplyWarningSink& sink, SceneSupplyReadback& out) noexcept {
    out.requestedSamples = samples;
    out.expectsGBufferD = projectShaders.Library().Facts().limits.renderTargets >=
                          render::GBufferPassTargetsWithCustomData;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.texelsPerPixelPoint *= TestShadowTexelsPerPixelScale;
    desc.shadows.texelsPerPixelSpot *= TestShadowTexelsPerPixelScale;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    gpuDesc.msaaSampleCount = samples;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene supply renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    render::RenderMaterialId sectionsE[SceneECount];
    render::RenderInstanceAdd addsE[SceneECount];
    FillSceneEAdds(meshAdds, sectionsE, addsE);
    render::RenderLightAdd lightsE[SceneELightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        lightsE[index] = {render::RenderLightId{SlotHandle{index, 1}}, SceneELight(index)};
    }

    // 첫 프레임은 장면 E와 장면 S 불투명 면, DBuffer 조회 면과 decal을 함께 더한다.
    render::RenderMaterialId sectionsOpaque[SceneSupplyOpaqueCount];
    render::RenderMaterialId sectionsDBuffer[SceneSupplyDBufferOpaqueCount];
    render::RenderInstanceAdd
        addsFirst[SceneECount + SceneSupplyOpaqueCount + SceneSupplyDBufferOpaqueCount];
    for (uint32 index = 0; index < SceneECount; ++index) {
        addsFirst[index] = addsE[index];
    }

    for (uint32 index = 0; index < SceneSupplyOpaqueCount; ++index) {
        sectionsOpaque[index] = MaterialIdOf(SceneSupplyOpaque[index].material);
        render::RenderInstanceAdd& add = addsFirst[SceneECount + index];
        add.id = render::RenderInstanceId{SlotHandle{SceneECount + index, 1}};
        add.desc.mesh =
            SceneSupplyOpaque[index].shape == Shape::Cube ? meshAdds[0].id : meshAdds[1].id;
        add.desc.localToWorld = SceneSupplyOpaque[index].localToWorld;
        add.desc.actorWorldPosition = SceneSupplyOpaque[index].localToWorld.GetTranslation();
        add.desc.flags = render::RenderInstanceVisible;
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsOpaque[index], 1);
    }

    // DBuffer 조회 면의 id는 투명 plane 다음이다(28.7.2절 RS5f2b).
    for (uint32 index = 0; index < SceneSupplyDBufferOpaqueCount; ++index) {
        sectionsDBuffer[index] = MaterialIdOf(SceneSupplyDBufferOpaque[index].material);
        render::RenderInstanceAdd& add = addsFirst[SceneECount + SceneSupplyOpaqueCount + index];
        add.id = render::RenderInstanceId{
            SlotHandle{SceneECount + SceneSupplyOpaqueCount + SceneSupplyPlaneCount + index, 1}};
        add.desc.mesh = meshAdds[1].id;
        add.desc.localToWorld = SceneSupplyDBufferOpaque[index].localToWorld;
        add.desc.actorWorldPosition = SceneSupplyDBufferOpaque[index].localToWorld.GetTranslation();
        add.desc.flags = render::RenderInstanceVisible;
        add.desc.sectionMaterials =
            Span<const render::RenderMaterialId>(&sectionsDBuffer[index], 1);
    }

    render::RenderDecalAdd decalAdds[SceneSupplyDBufferDecalCount];
    for (uint32 index = 0; index < SceneSupplyDBufferDecalCount; ++index) {
        const SceneSupplyDBufferDecal& decal = SceneSupplyDBufferDecals[index];
        decalAdds[index].id = render::RenderDecalId{SlotHandle{index, 1}};
        decalAdds[index].desc.decalToWorld =
            Mat4d::FromRows(Vec4d(0.0, -SceneSupplyDBufferDecalHalfDepth, 0.0, 0.0),
                            Vec4d(decal.halfX, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, decal.halfZ, 0.0),
                            Vec4d(decal.center.x, decal.center.y, decal.center.z, 1.0));
        decalAdds[index].desc.material = MaterialIdOf(
            decal.baseColor ? TestMaterial::DecalBaseColor : TestMaterial::DecalNormalRoughness);
        // 화면 크기 fade를 끈다.
        decalAdds[index].desc.fadeScreenSize = 0.0;
    }

    render::RenderMaterialId sectionsS[SceneSupplyPlaneCount];
    render::RenderInstanceAdd addsS[SceneSupplyPlaneCount];
    for (uint32 index = 0; index < SceneSupplyPlaneCount; ++index) {
        sectionsS[index] = MaterialIdOf(SceneSupplyPlanes[index].material);
        render::RenderInstanceDesc& instance = addsS[index].desc;
        addsS[index].id =
            render::RenderInstanceId{SlotHandle{SceneECount + SceneSupplyOpaqueCount + index, 1}};
        instance.mesh = meshAdds[1].id;
        instance.localToWorld = SceneSupplyPlanes[index].localToWorld;
        instance.actorWorldPosition = SceneSupplyPlanes[index].localToWorld.GetTranslation();
        instance.flags = render::RenderInstanceVisible;
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsS[index], 1);
    }

    render::ViewDesc views[SceneSupplyViewCount];
    render::ViewDesc& forward = views[SceneSupplyForwardView];
    forward.id = render::ViewId{SlotHandle{SceneSupplyForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = IntVec2(SceneSize, SceneSize);
    forward.bufferSize = forward.renderSize;
    forward.preExposure = SceneSupplyPreExposure;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    views[SceneSupplyDeferredView] = forward;
    views[SceneSupplyDeferredView].id = render::ViewId{SlotHandle{SceneSupplyDeferredView, 1}};
    views[SceneSupplyDeferredView].renderPath = render::RenderPath::Deferred;
    views[SceneSupplyOffsetForwardView] = forward;
    views[SceneSupplyOffsetForwardView].id =
        render::ViewId{SlotHandle{SceneSupplyOffsetForwardView, 1}};
    views[SceneSupplyOffsetForwardView].viewRectMin =
        IntVec2(SceneSupplyOffsetRectMinX, SceneSupplyOffsetRectMinY);
    views[SceneSupplyOffsetForwardView].bufferSize =
        IntVec2(SceneSupplyOffsetRectMinX + SceneSize + SceneSupplyOffsetBufferPadX,
                SceneSupplyOffsetRectMinY + SceneSize + SceneSupplyOffsetBufferPadY);
    views[SceneSupplyOffsetDeferredView] = views[SceneSupplyOffsetForwardView];
    views[SceneSupplyOffsetDeferredView].id =
        render::ViewId{SlotHandle{SceneSupplyOffsetDeferredView, 1}};
    views[SceneSupplyOffsetDeferredView].renderPath = render::RenderPath::Deferred;
    views[SceneSupplyAwayView] = forward;
    views[SceneSupplyAwayView].id = render::ViewId{SlotHandle{SceneSupplyAwayView, 1}};
    views[SceneSupplyAwayView].cameraRotation =
        Rotator<double>(0.0, SceneSupplyAwayYawDegrees, 0.0);
    // 옆 view 셋(28.7.1절 RS5f2a)이다: Forward+·Deferred 원점은 화면 AO를 켜고(기본 세기), Deferred
    // 원점이 아닌 사각형은 끈다(흰 1×1 대체 갈래).
    const uint32 sides[] = {SceneSupplySideForwardView, SceneSupplySideDeferredView,
                            SceneSupplySideOffsetDeferredView};
    for (const uint32 index : sides) {
        views[index] = index == SceneSupplySideOffsetDeferredView
                           ? views[SceneSupplyOffsetDeferredView]
                           : forward;
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].cameraRotation = Rotator<double>(0.0, SceneSupplySideYawDegrees, 0.0);
        views[index].renderPath = index == SceneSupplySideForwardView
                                      ? render::RenderPath::ForwardPlus
                                      : render::RenderPath::Deferred;
        if (index != SceneSupplySideOffsetDeferredView) {
            views[index].post.ambientOcclusionIntensity =
                render::PostSettings{}.ambientOcclusionIntensity;
        }

        out.views[index].ambientOcclusionOn = index != SceneSupplySideOffsetDeferredView;
    }

    // −Y를 보는 DBuffer view 셋(28.7.2절 RS5f2b)이다: Forward+·Deferred 원점, Forward+ 원점이 아닌
    // 사각형(AA·화면 AO 없음).
    const uint32 dbufferViews[] = {SceneSupplyDBufferForwardView, SceneSupplyDBufferDeferredView,
                                   SceneSupplyDBufferOffsetForwardView};
    for (const uint32 index : dbufferViews) {
        views[index] = index == SceneSupplyDBufferOffsetForwardView
                           ? views[SceneSupplyOffsetForwardView]
                           : forward;
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].cameraRotation = Rotator<double>(0.0, SceneSupplyDBufferYawDegrees, 0.0);
        views[index].renderPath = index == SceneSupplyDBufferDeferredView
                                      ? render::RenderPath::Deferred
                                      : render::RenderPath::ForwardPlus;
    }

    for (uint64 frame = FirstFrame; frame <= SceneSupplyPlaneFrame; ++frame) {
        const double sideForwardYaw = frame == SceneSupplyDeferredOnlyFrame
                                          ? SceneSupplySideYawDegrees + SceneSupplyTurnAwayDegrees
                                          : SceneSupplySideYawDegrees;
        views[SceneSupplySideForwardView].cameraRotation =
            Rotator<double>(0.0, sideForwardYaw, 0.0);
        render::RendererFramePacket packet;
        packet.scene = SceneSupplySceneId;
        packet.views = Span<const render::ViewDesc>(views, SceneSupplyViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = meshAdds;
            packet.changes.adds = addsFirst;
            packet.changes.lightAdds = lightsE;
            packet.changes.decalAdds = decalAdds;
        } else if (frame == SceneSupplyDeferredOnlyFrame) {
            packet.changes.adds = addsS;
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[SceneSupplyViewCount][SceneSupplyExportCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, SceneSupplySceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, SceneSupplySceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == SceneSupplyViewCount &&
                 PacketViewCount(renderer) == SceneSupplyViewCount;
            Check(ok, "the scene supply scene applies, uploads and adds the scene passes of all "
                      "views");
            if (!ok) {
                printf("    scene supply %ux frame %llu: graph '%.*s'\n", samples,
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            for (uint32 index = 0; ok && index < SceneSupplyViewCount; ++index) {
                const render::RendererSceneOutput& output = outputs[index];
                SceneSupplyViewReadback& view = out.views[index];
                if (frame == SceneSupplyBaselineFrame) {
                    view.copyWithoutPlanes = !output.sceneColorCopy.IsNull();
                    auto baseline = graph.ExportTexture(output.sceneColor);
                    ok = baseline.IsOk();
                    exported[index][SceneSupplyBaselineExport] =
                        baseline ? baseline.Value() : render::RenderHandle{};
                } else if (frame == SceneSupplyPlaneFrame) {
                    const render::RenderView& rendered = renderer.Views()[index].view;
                    view.bufferSize = rendered.bufferSize;
                    view.viewRectMin = rendered.viewRectMin;
                    view.renderSize = rendered.renderSize;
                    view.preExposure = rendered.preExposure;
                    view.sampleCount = output.sampleCount;
                    const Vec4 invDeviceZ =
                        render::ComputeInvDeviceZToWorldZTransform(rendered.viewToClip);
                    view.invDeviceZToWorldZ[0] = invDeviceZ.x;
                    view.invDeviceZToWorldZ[1] = invDeviceZ.y;
                    view.invDeviceZToWorldZ[2] = invDeviceZ.z;
                    view.invDeviceZToWorldZ[3] = invDeviceZ.w;
                    view.copyWithPlanes = !output.sceneColorCopy.IsNull();
                    const usize pixels = static_cast<usize>(rendered.bufferSize.x) *
                                         static_cast<usize>(rendered.bufferSize.y);
                    if (view.planes.TryResize(pixels) && view.pixelDepth.TryResize(pixels) &&
                        view.vertexProbeWeights.TryResize(pixels * SceneSupplyVertexProbeCorners)) {
                        ReferenceSceneSupplyPlanes(rendered, view.planes, view.pixelDepth,
                                                   view.vertexProbeWeights);
                    }

                    ProjectSceneSupplyVertexProbe(rendered, view);

                    auto result = graph.ExportTexture(output.sceneColor);
                    auto depth = graph.ExportTexture(output.depth);
                    auto copy = output.sceneColorCopy.IsNull()
                                    ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                    : graph.ExportTexture(output.sceneColorCopy);
                    ok = result.IsOk() && depth.IsOk();
                    exported[index][SceneSupplyResultExport] =
                        result ? result.Value() : render::RenderHandle{};
                    exported[index][SceneSupplyDepthExport] =
                        depth ? depth.Value() : render::RenderHandle{};
                    exported[index][SceneSupplyCopyExport] =
                        copy ? copy.Value() : render::RenderHandle{};
                    // Deferred 옆 view의 GBuffer(D는 그 프레임에 있을 때만)와 AO를 켠 view의 화면
                    // AO다(28.7.1절 RS5f2a).
                    const bool side =
                        index >= SceneSupplyMainViewCount && index < SceneSupplyDBufferForwardView;
                    if (side && views[index].renderPath == render::RenderPath::Deferred) {
                        const render::GraphTexture gbuffers[] = {output.gbufferA, output.gbufferB,
                                                                 output.gbufferC, output.gbufferD};
                        for (uint32 slot = 0; ok && slot < 4; ++slot) {
                            if (gbuffers[slot].IsNull()) {
                                ok = slot == 3;
                                continue;
                            }

                            auto gbuffer = graph.ExportTexture(gbuffers[slot]);
                            ok = gbuffer.IsOk();
                            exported[index][SceneSupplyGBufferAExport + slot] =
                                gbuffer ? gbuffer.Value() : render::RenderHandle{};
                        }
                    }

                    if (ok && side && view.ambientOcclusionOn) {
                        auto occlusion =
                            output.screenAmbientOcclusion.IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                : graph.ExportTexture(output.screenAmbientOcclusion);
                        ok = occlusion.IsOk();
                        exported[index][SceneSupplyAmbientOcclusionExport] =
                            occlusion ? occlusion.Value() : render::RenderHandle{};
                    }

                    // Forward+ DBuffer view의 DBuffer다(decal이 보이므로 view 크기 셋이어야 한다 —
                    // 28.7.2절 RS5f2b). probe 마커도 여기서 낸다.
                    if (index >= SceneSupplyDBufferForwardView) {
                        if (view.dbufferProbes.TryResize(pixels)) {
                            ReferenceSceneSupplyDBufferProbes(rendered, view.dbufferProbes);
                        }

                        if (views[index].renderPath == render::RenderPath::ForwardPlus) {
                            const render::GraphTexture dbuffers[] = {
                                output.dbufferA, output.dbufferB, output.dbufferC};
                            for (uint32 slot = 0; ok && slot < SceneSupplyDBufferCount; ++slot) {
                                auto dbuffer =
                                    dbuffers[slot].IsNull()
                                        ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                        : graph.ExportTexture(dbuffers[slot]);
                                ok = dbuffer.IsOk();
                                exported[index][SceneSupplyDBufferAExport + slot] =
                                    dbuffer ? dbuffer.Value() : render::RenderHandle{};
                            }
                        }
                    }
                }
            }

            if (ok && frame == SceneSupplyPlaneFrame) {
                out.deviceSamples =
                    render::SelectMsaaSampleCount(device, gpu.SceneDepthFormat(), samples);
            }

            Check(ok, "the scene supply outputs export");
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene supply graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene supply frame");
        if (frame == SceneSupplyDeferredOnlyFrame) {
            out.deferredOnlyFlushed = logs.Flush();
            out.deferredOnlyWarnings = sink.ForwardGBufferWarnings();
        }

        const auto read = [&](render::RenderHandle handle, Array<uint8>& bytes, usize texelBytes,
                              const IntVec2& size) noexcept {
            auto texture = handles.Texture(handle);
            const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
            return texture && bytes.TryResize(count * texelBytes) &&
                   device.ReadTexture(texture.Value(), 0, 0, bytes.View()).IsOk();
        };
        for (uint32 index = 0; ok && index < SceneSupplyViewCount; ++index) {
            SceneSupplyViewReadback& view = out.views[index];
            const IntVec2 size = views[index].bufferSize;
            const usize colorBytes = 4 * sizeof(uint16);
            if (frame == SceneSupplyBaselineFrame) {
                view.present = read(exported[index][SceneSupplyBaselineExport], view.baseline,
                                    colorBytes, size);
            } else if (frame == SceneSupplyPlaneFrame) {
                view.present =
                    view.present &&
                    read(exported[index][SceneSupplyResultExport], view.result, colorBytes, size) &&
                    read(exported[index][SceneSupplyDepthExport], view.depth, sizeof(float),
                         size) &&
                    (!view.copyWithPlanes ||
                     read(exported[index][SceneSupplyCopyExport], view.copy, 4, size));
                Array<uint8>* const gbuffers[] = {&view.gbufferA, &view.gbufferB, &view.gbufferC,
                                                  &view.gbufferD};
                for (uint32 slot = 0; view.present && slot < 4; ++slot) {
                    const render::RenderHandle handle =
                        exported[index][SceneSupplyGBufferAExport + slot];
                    if (!handle.IsNull()) {
                        view.present = read(handle, *gbuffers[slot], 4, size);
                    }
                }

                const render::RenderHandle occlusion =
                    exported[index][SceneSupplyAmbientOcclusionExport];
                if (view.present && !occlusion.IsNull()) {
                    view.present = read(occlusion, view.ambientOcclusion, 4, size);
                }

                Array<uint8>* const dbuffers[] = {&view.dbufferA, &view.dbufferB, &view.dbufferC};
                for (uint32 slot = 0; view.present && slot < SceneSupplyDBufferCount; ++slot) {
                    const render::RenderHandle handle =
                        exported[index][SceneSupplyDBufferAExport + slot];
                    if (!handle.IsNull()) {
                        view.present = read(handle, *dbuffers[slot], 4, size);
                    }
                }
            }
        }

        for (const auto& row : exported) {
            for (const render::RenderHandle handle : row) {
                RetireHandle(device, handles, handle, removals);
            }
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 S 실행이다. 렌더러 Warning을 세는 LogSystem을 그 동안 설치한다(Forward+ GBuffer 읽기
// Warning 한 번 — 28.7.1절 RS5f2a). Stop이 sink까지 flush한 뒤 수를 읽는다.
void RunSceneSupplyScene(graphics::Device& device, Allocator& allocator,
                         render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                         render::ShaderSet& projectShaders,
                         const render::SharedConstantSlotTable& slots, LoadedContent& content,
                         const MaterialMesh& cube, const MaterialMesh& plane, uint32 samples,
                         Array<render::RenderHandle>& removals, SceneSupplyReadback& out) noexcept {
    SceneSupplyWarningSink sink;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig = LogSystemConfig::ForTool();
    logConfig.globalMinimum = LogLevel::Warning;
    LogSystem logs(logAllocator, logConfig);
    out.warningsCaptured = logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    {
        LogInstallScope installed(logs);
        RunSceneSupplyFrames(device, allocator, handles, engineShaders, projectShaders, slots,
                             content, cube, plane, samples, removals, logs, sink, out);
    }

    logs.Stop();
    out.forwardGBufferWarnings = sink.ForwardGBufferWarnings();
    out.deferredDBufferWarnings = sink.DeferredDBufferWarnings();
    out.warningsCaptured = out.warningsCaptured && logs.RemoveSink(sink).IsOk();
}

// ---------------------------------------------------------------------------------------------
// noise LUT 장면(MaterialSystem 6.13절 MS2f3 — MPQ-NoiseTexture 후속 b)
// ---------------------------------------------------------------------------------------------

// noise LUT 장면이다: 장면 F와 같은 배치의 plane(view 전체를 덮는다)에 M_NoiseLut를 입힌다.
const SceneInstance NoisePlane{Shape::Plane, TestMaterial::NoiseLut, CoveragePlane.localToWorld};
// 둘째 프레임을 읽는다(첫 프레임이 장면을 더한다).
constexpr uint64 NoiseSceneExportFrame = FirstFrame + 1;
// 렌더러 장면 id다(실행마다 렌더러를 새로 만든다).
constexpr render::RenderSceneId NoiseSceneId{7, 7, 0};

// 픽셀 중심 광선이 noise plane에 맞은 곳의 UV다(픽셀마다 둘 — 맞지 않으면 NoiseSceneMissUv 둘).
void ReferenceNoiseUv(const render::RenderView& view, Array<double>& out) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const Mat4d inverse = (NoisePlane.localToWorld * toCameraRelative).TryInverse().Value();
    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            double t = 1e300;
            double u = 0.0;
            double v = 0.0;
            const bool hit =
                IntersectMesh(Shape::Plane, inverse.TransformPoint(origin),
                              inverse.TransformVector(direction), false, frontSign, t, u, v);
            const usize pixel = static_cast<usize>(y) * width + x;
            out[pixel * NoiseSceneUvComponents] = hit ? u : NoiseSceneMissUv;
            out[pixel * NoiseSceneUvComponents + 1] = hit ? v : NoiseSceneMissUv;
        }
    }
}

// noise LUT 장면을 그려 마지막 프레임의 두 view 장면 색을 읽는다(6.13절 MS2f3). view는 Forward+와
// 같은 카메라 Deferred이고(AA 없음) 광원이 없다(Unlit). 렌더러 GPU desc가 내장 팩을 받아 메시
// pass가 noise 시스템 텍스처를 묶는다(Renderer 21.13절).
// 장면 W(skinned 메시 — 38.5a절 RS12a)다: 기둥 하나(바닥 판 위, 그림자 directional)를 mode대로
// GPU skinning(pose·bind) 또는 CPU skinning 정적 메시로 그리고 두 경로 장면 색·깊이와 Deferred
// GBuffer A를 읽는다.
bool ReadExported(graphics::Device& device, render::RenderHandleTable& handles,
                  render::RenderHandle handle, usize bytes, Array<uint8>& out) noexcept;

// 볼륨 구름 깊이 넷(RGBA16Float — min/max 갈래, 44.5g절 VC8c)의 (x, y)만 RG16Float로 제자리에서
// 다시 묶는다. keep이 있으면 묶기 전 값을 거기에 복사한다. 실패: 크기가 texel 8 byte의 배수가
// 아니거나 복사 자리를 잡지 못함.
bool RepackCloudDepthMinMax(Array<uint8>& depth, Array<uint8>* keep) noexcept {
    constexpr usize SourceBytes = 8;
    constexpr usize TargetBytes = 4;
    if (depth.Size() % SourceBytes != 0) {
        return false;
    }

    if (keep != nullptr) {
        if (!keep->TryResize(depth.Size())) {
            return false;
        }

        for (usize index = 0; index < depth.Size(); ++index) {
            (*keep)[index] = depth[index];
        }
    }

    const usize texels = depth.Size() / SourceBytes;
    for (usize texel = 0; texel < texels; ++texel) {
        for (usize byte = 0; byte < TargetBytes; ++byte) {
            depth[texel * TargetBytes + byte] = depth[texel * SourceBytes + byte];
        }
    }

    return depth.TryResize(texels * TargetBytes).IsOk();
}

// 세 프레임이다(velocity run의 pose 유지는 가운데 프레임에 결정 pose를 보낸다 — 38.5b절).
constexpr uint64 SkinnedSceneExportFrame = FirstFrame + 2;
constexpr render::RenderSceneId SkinnedSceneId{12, 1, 0};
constexpr uint32 SkinnedSceneForwardView = 0;
constexpr uint32 SkinnedSceneDeferredView = 1;
constexpr uint32 SkinnedSceneViewCount = 2;
constexpr uint32 SkinnedSceneExports = 7;
// 기둥·바닥 자리(cm)와 바닥 배율이다.
constexpr double SkinnedSceneColumnX = 400.0;
constexpr double SkinnedSceneFloorZ = -60.0;
constexpr double SkinnedSceneFloorScale = 4.0;

void RunSkinnedScene(graphics::Device& device, Allocator& allocator,
                     render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                     render::ShaderSet& projectShaders,
                     const render::SharedConstantSlotTable& slots, LoadedContent& content,
                     const MaterialMesh& plane, uint32 influences, SkinnedSceneMode mode,
                     Array<render::RenderHandle>& removals, SkinnedSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    SkinnedSceneGeometry geometry(allocator);
    if (!BuildSkinnedSceneGeometry(influences, FrontSign(), geometry)) {
        Check(false, "scene W builds its column");
        return;
    }

    render::RenderSkinBone pose[SkinnedSceneBones];
    render::RenderSkinBone previousPose[SkinnedSceneBones];
    SkinnedScenePose(1.0, pose);
    SkinnedScenePose(SkinnedScenePreviousFraction, previousPose);
    // 정점 stream: 위치, 기저(tangent·법선 Byte4Snorm — 한 버퍼), UV, 영향 번호·가중치(영향 8개면
    // 두 벌이 한 버퍼 — stride 8)다. CPU skinning run은 위치·기저를 CPU로 skin하고 영향이 없다.
    // 천 run(38.5e절 세부 RS12e3)이다: GPU는 천 섹션 메시·천 갱신, CPU는 천 참조 정적 메시다.
    const bool gpuCloth = mode == SkinnedSceneMode::GpuCloth ||
                          mode == SkinnedSceneMode::GpuClothMultiple ||
                          mode == SkinnedSceneMode::GpuClothChange;
    const bool cpuCloth =
        mode == SkinnedSceneMode::CpuCloth || mode == SkinnedSceneMode::CpuClothMultiple;
    const bool skinned = mode != SkinnedSceneMode::CpuPosed && mode != SkinnedSceneMode::CpuMorph &&
                         mode != SkinnedSceneMode::CpuTranslucent && !cpuCloth;
    // 투명 run(38.5d절 RS12d3)은 기둥 section 머티리얼이 M_Translucent다.
    const bool translucentRun =
        mode == SkinnedSceneMode::GpuTranslucent || mode == SkinnedSceneMode::CpuTranslucent;
    // morph run(38.5c절 RS12c)이다: GPU는 morph 메시, CPU는 morph·skin한 정적 메시다.
    const bool morphRun = mode == SkinnedSceneMode::GpuMorph ||
                          mode == SkinnedSceneMode::CpuMorph ||
                          mode == SkinnedSceneMode::GpuMorphChange;
    SkinnedSceneMorphData morphs(allocator);
    if (morphRun && !BuildSkinnedSceneMorphs(geometry, morphs)) {
        Check(false, "scene W builds its morph targets");
        return;
    }

    const SkinnedSceneClothKind clothKind =
        mode == SkinnedSceneMode::GpuClothMultiple || mode == SkinnedSceneMode::CpuClothMultiple
            ? SkinnedSceneClothKind::Multiple
            : SkinnedSceneClothKind::Single;
    SkinnedSceneCloth cloth(allocator);
    Array<ClothRenderVertex> clothReference(allocator);
    if ((gpuCloth || cpuCloth) &&
        (!BuildSkinnedSceneCloth(geometry, clothKind, cloth) ||
         (cpuCloth && !DeformSkinnedSceneCloth(geometry, cloth, false, clothReference)))) {
        Check(false, "scene W builds its cloth data");
        return;
    }

    // GPU 천 run은 아래 뚜껑 삼각형(위 뚜껑 앞 — index 끝에서 둘째 뚜껑)을 앞으로 옮겨 섹션 0(천
    // 아님)으로 두고 나머지를 천 섹션 1로 둔다.
    if (gpuCloth) {
        const usize bottomCap = geometry.indices.Size() - SkinnedSceneCapIndexCount * 2;
        uint16 cap[SkinnedSceneCapIndexCount];
        memcpy(cap, geometry.indices.Data() + bottomCap, sizeof(cap));
        // 기하 순서가 바뀌어 다른 삼각형을 옮기지 않게 옮길 index가 모두 바닥(z 0)인지 본다.
        bool bottom = true;
        for (const uint16 index : cap) {
            bottom = bottom && geometry.vertices[index].position.z == 0.0;
        }

        if (!bottom) {
            Check(false, "scene W cloth bottom cap is the second last cap");
            return;
        }

        memmove(geometry.indices.Data() + SkinnedSceneCapIndexCount, geometry.indices.Data(),
                bottomCap * sizeof(uint16));
        memcpy(geometry.indices.Data(), cap, sizeof(cap));
    }

    const usize vertexCount = geometry.vertices.Size();
    const uint32 influenceStride = influences > 4 ? 8u : 4u;
    Array<float> positions(allocator);
    Array<int8> basis(allocator);
    Array<float> uvs(allocator);
    Array<uint8> boneIndices(allocator);
    Array<uint8> boneWeights(allocator);
    if (!positions.TryResize(vertexCount * 3) || !basis.TryResize(vertexCount * 8) ||
        !uvs.TryResize(vertexCount * 2) || !boneIndices.TryResize(vertexCount * influenceStride) ||
        !boneWeights.TryResize(vertexCount * influenceStride)) {
        Check(false, "scene W allocates its vertex streams");
        return;
    }

    for (usize index = 0; index < vertexCount; ++index) {
        const SkinnedSceneVertex vertex =
            mode == SkinnedSceneMode::CpuMorph
                ? MorphSkinnedSceneVertex(geometry.vertices[index], morphs, index,
                                          SkinnedSceneMorphWeights)
                : geometry.vertices[index];
        Vec3d position = vertex.position;
        Vec3d normal = vertex.normal;
        Vec3d tangent = vertex.tangent;
        if (!skinned) {
            SkinSkinnedSceneVertex(vertex, pose, position, normal, tangent);
        }

        if (cpuCloth) {
            position = clothReference[index].position;
            normal = clothReference[index].tangentZ;
            tangent = clothReference[index].tangentX;
        }

        positions[index * 3] = static_cast<float>(position.x);
        positions[index * 3 + 1] = static_cast<float>(position.y);
        positions[index * 3 + 2] = static_cast<float>(position.z);
        const int8 values[8] = {SnormByte(tangent.x), SnormByte(tangent.y), SnormByte(tangent.z),
                                SnormByte(1.0),       SnormByte(normal.x),  SnormByte(normal.y),
                                SnormByte(normal.z),  SnormByte(1.0)};
        memcpy(basis.Data() + index * 8, values, sizeof(values));
        uvs[index * 2] = static_cast<float>(vertex.u);
        uvs[index * 2 + 1] = static_cast<float>(vertex.v);
        for (uint32 slot = 0; slot < influenceStride; ++slot) {
            boneIndices[index * influenceStride + slot] = vertex.bones[slot];
            boneWeights[index * influenceStride + slot] = vertex.weights[slot];
        }
    }

    const auto bytesOf = [](const auto& values) noexcept {
        return Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                 values.Size() * sizeof(values[0]));
    };
    const graphics::BufferUsage vertexUsage =
        graphics::BufferUsage::Vertex | render::MeshBufferReadUsage;
    auto positionBuffer = MakeBuffer(device, handles, vertexUsage, bytesOf(positions));
    auto basisBuffer = MakeBuffer(device, handles, vertexUsage, bytesOf(basis));
    auto uvBuffer = MakeBuffer(device, handles, vertexUsage, bytesOf(uvs));
    auto indicesBuffer = MakeBuffer(device, handles, vertexUsage, bytesOf(boneIndices));
    auto weightsBuffer = MakeBuffer(device, handles, vertexUsage, bytesOf(boneWeights));
    auto indexBuffer =
        MakeBuffer(device, handles, graphics::BufferUsage::Index | render::MeshBufferReadUsage,
                   bytesOf(geometry.indices));
    // morph 자료 버퍼(GPU morph run만 — 없으면 4 byte 자리)다.
    const uint32 morphPlaceholder = 0;
    const bool gpuMorph = morphRun && skinned;
    auto morphOffsetsBuffer = MakeBuffer(
        device, handles, render::MeshBufferReadUsage,
        gpuMorph ? bytesOf(morphs.offsets)
                 : Span<const uint8>(reinterpret_cast<const uint8*>(&morphPlaceholder), 4));
    auto morphEntriesBuffer = MakeBuffer(
        device, handles, render::MeshBufferReadUsage,
        gpuMorph ? bytesOf(morphs.entries)
                 : Span<const uint8>(reinterpret_cast<const uint8*>(&morphPlaceholder), 4));
    // 천 매핑 버퍼(GPU 천 run만 — 64 byte 배치, 없으면 4 byte 자리)다.
    auto clothMappingsBuffer = MakeBuffer(
        device, handles, render::MeshBufferReadUsage,
        gpuCloth ? bytesOf(cloth.mappingBytes)
                 : Span<const uint8>(reinterpret_cast<const uint8*>(&morphPlaceholder), 4));
    const auto retireBuffers = [&]() noexcept {
        const Result<render::RenderHandle>* buffers[] = {
            &positionBuffer,     &basisBuffer,        &uvBuffer,
            &indicesBuffer,      &weightsBuffer,      &indexBuffer,
            &morphOffsetsBuffer, &morphEntriesBuffer, &clothMappingsBuffer};
        for (const Result<render::RenderHandle>* buffer : buffers) {
            if (*buffer) {
                RetireHandle(device, handles, buffer->Value(), removals);
            }
        }
    };
    if (!positionBuffer || !basisBuffer || !uvBuffer || !indicesBuffer || !weightsBuffer ||
        !indexBuffer || !morphOffsetsBuffer || !morphEntriesBuffer || !clothMappingsBuffer) {
        Check(false, "scene W uploads its column buffers");
        retireBuffers();
        return;
    }

    const render::RenderBufferRef positionRef{positionBuffer.Value().slot};
    const render::RenderBufferRef basisRef{basisBuffer.Value().slot};
    const render::RenderBufferRef uvRef{uvBuffer.Value().slot};
    const render::RenderBufferRef indicesRef{indicesBuffer.Value().slot};
    const render::RenderBufferRef weightsRef{weightsBuffer.Value().slot};
    render::RenderVertexStreamDesc streams[8];
    uint32 streamCount = 0;
    streams[streamCount++] = {positionRef, 0, 12, graphics::VertexFormat::Float3, 0};
    streams[streamCount++] = {basisRef, 0, 8, graphics::VertexFormat::Byte4Snorm, 1};
    streams[streamCount++] = {basisRef, 4, 8, graphics::VertexFormat::Byte4Snorm, 2};
    streams[streamCount++] = {uvRef, 0, 8, graphics::VertexFormat::Float2, 3};
    if (skinned) {
        streams[streamCount++] = {indicesRef, 0, influenceStride, graphics::VertexFormat::UByte4,
                                  render::RenderMeshBoneIndicesLocation};
        streams[streamCount++] = {weightsRef, 0, influenceStride,
                                  graphics::VertexFormat::UByte4Unorm,
                                  render::RenderMeshBoneWeightsLocation};
        if (influences > 4) {
            streams[streamCount++] = {indicesRef, 4, influenceStride,
                                      graphics::VertexFormat::UByte4,
                                      render::RenderMeshBoneIndicesExtraLocation};
            streams[streamCount++] = {weightsRef, 4, influenceStride,
                                      graphics::VertexFormat::UByte4Unorm,
                                      render::RenderMeshBoneWeightsExtraLocation};
        }
    }

    const uint32 indexCount = static_cast<uint32>(geometry.indices.Size());
    const render::RenderMeshSection section{0, indexCount};
    // GPU 천 run은 섹션 둘이다(아래 뚜껑, 옆면·위 뚜껑 — 천 섹션).
    const render::RenderMeshSection clothMeshSections[] = {
        {0, SkinnedSceneCapIndexCount},
        {SkinnedSceneCapIndexCount, indexCount - SkinnedSceneCapIndexCount}};
    const uint32 sectionCount =
        gpuCloth ? static_cast<uint32>(sizeof(clothMeshSections) / sizeof(clothMeshSections[0]))
                 : 1u;
    render::RenderMeshDesc columnDesc;
    columnDesc.streams = Span<const render::RenderVertexStreamDesc>(streams, streamCount);
    columnDesc.indices.buffer = render::RenderBufferRef{indexBuffer.Value().slot};
    columnDesc.sections =
        gpuCloth ? Span<const render::RenderMeshSection>(clothMeshSections, sectionCount)
                 : Span<const render::RenderMeshSection>(&section, 1);
    columnDesc.bounds.center = Vec3d(0.0, 0.0, SkinnedSceneHeight * 0.5);
    columnDesc.bounds.extent = Vec3d(SkinnedSceneHeight, SkinnedSceneHeight, SkinnedSceneHeight);
    columnDesc.bounds.sphereRadius = SkinnedSceneHeight * 2.0;
    columnDesc.texCoordCount = 1;
    columnDesc.vertexCount = static_cast<uint32>(vertexCount);
    columnDesc.boneCount = skinned ? SkinnedSceneBones : 0u;
    columnDesc.influencesPerVertex = skinned ? influences : 0u;
    if (gpuMorph) {
        columnDesc.morphTargetCount = SkinnedSceneMorphCount;
        columnDesc.morphOffsets.buffer = render::RenderBufferRef{morphOffsetsBuffer.Value().slot};
        columnDesc.morphEntries.buffer = render::RenderBufferRef{morphEntriesBuffer.Value().slot};
    }

    // 천 섹션은 메시 정점 전부를 구간으로 한다(아래 뚜껑 정점은 skin만 매핑).
    render::RenderMeshClothSection clothSection;
    if (gpuCloth) {
        clothSection.section = 1;
        clothSection.dataIndex = 0;
        clothSection.firstVertex = 0;
        clothSection.vertexCount = static_cast<uint32>(vertexCount);
        clothSection.influenceCount = cloth.influenceCount;
        clothSection.requiredSimVertices = cloth.requiredSimVertices;
        clothSection.mappingsBuffer = render::RenderBufferRef{clothMappingsBuffer.Value().slot};
        clothSection.mappingsOffset = 0;
        columnDesc.clothSections = Span<const render::RenderMeshClothSection>(&clothSection, 1);
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene W renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }

        retireBuffers();
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, columnDesc},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    // 섹션 머티리얼 없음 — 엔진 기본 머티리얼(두 run이 같은 머티리얼)이다.
    const render::RenderMaterialId noMaterial{};
    render::RenderInstanceAdd instanceAdds[2];
    instanceAdds[0].id = render::RenderInstanceId{SlotHandle{0, 1}};
    instanceAdds[0].desc.kind =
        skinned ? render::RenderInstanceKind::SkinnedMesh : render::RenderInstanceKind::StaticMesh;
    instanceAdds[0].desc.mesh = meshAdds[0].id;
    instanceAdds[0].desc.localToWorld =
        Mat4d::Translation(Vec3d(SkinnedSceneColumnX, 0.0, SkinnedSceneFloorZ));
    instanceAdds[1].id = render::RenderInstanceId{SlotHandle{1, 1}};
    instanceAdds[1].desc.mesh = meshAdds[1].id;
    instanceAdds[1].desc.localToWorld =
        Mat4d::Scale(Vec3d(SkinnedSceneFloorScale, SkinnedSceneFloorScale, 1.0)) *
        Mat4d::Translation(Vec3d(SkinnedSceneColumnX, 0.0, SkinnedSceneFloorZ));
    for (render::RenderInstanceAdd& add : instanceAdds) {
        add.desc.actorWorldPosition = add.desc.localToWorld.GetTranslation();
        add.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&noMaterial, 1);
    }

    const render::RenderMaterialId columnMaterial =
        translucentRun ? MaterialIdOf(TestMaterial::Translucent) : noMaterial;
    const render::RenderMaterialId columnMaterials[] = {columnMaterial, columnMaterial};
    instanceAdds[0].desc.sectionMaterials =
        Span<const render::RenderMaterialId>(columnMaterials, sectionCount);

    render::RenderLightAdd light;
    light.id = render::RenderLightId{SlotHandle{0, 1}};
    // 카메라 쪽 위에서 비추는 그림자 directional이다(기둥 그림자가 바닥에 진다).
    light.desc.kind = render::RenderLightKind::Directional;
    light.desc.castShadows = true;
    light.desc.direction = Vec3d(1.0, 0.35, 0.45).TryNormalize().Value();
    light.desc.tangent = (Vec3d(0.0, 0.0, 1.0) -
                          light.desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), light.desc.direction))
                             .TryNormalize()
                             .Value();
    light.desc.color = Vec3d(2.0, 1.9, 1.7);
    // morph 메시의 결정·이전 가중치다(38.5c절 RS12c — 아니면 비움).
    const Span<const float> morphWeights =
        gpuMorph ? Span<const float>(SkinnedSceneMorphWeights, SkinnedSceneMorphCount)
                 : Span<const float>();
    const Span<const float> previousMorphWeights =
        gpuMorph ? Span<const float>(SkinnedScenePreviousMorphWeights, SkinnedSceneMorphCount)
                 : Span<const float>();
    const render::RenderSkinPose poses[] = {
        {instanceAdds[0].id, Span<const render::RenderSkinBone>(pose, SkinnedSceneBones), true,
         morphWeights}};
    // velocity run의 이전 pose(첫 프레임 — teleport)와 결정 pose(teleport 아님)다(38.5b절 RS12b).
    const render::RenderSkinPose previousPoses[] = {
        {instanceAdds[0].id, Span<const render::RenderSkinBone>(previousPose, SkinnedSceneBones),
         true, previousMorphWeights}};
    const render::RenderSkinPose movedPoses[] = {
        {instanceAdds[0].id, Span<const render::RenderSkinBone>(pose, SkinnedSceneBones), false,
         morphWeights}};
    const bool velocityRun =
        mode == SkinnedSceneMode::GpuPoseChange || mode == SkinnedSceneMode::GpuPoseTeleport ||
        mode == SkinnedSceneMode::GpuPoseHeld || mode == SkinnedSceneMode::GpuMorphChange;
    // 천 갱신(38.5e절 세부 RS12e3)이다: 결정 값과 velocity run의 이전 값(world scale 1).
    const render::RenderClothData clothData[] = {
        {0, cloth.current.positions.View(), cloth.current.normals.View(),
         SkinnedSceneClothColumns(cloth.current.clothToLocal)},
        {0, cloth.previous.positions.View(), cloth.previous.normals.View(),
         SkinnedSceneClothColumns(cloth.previous.clothToLocal)}};
    const render::RenderClothUpdate clothUpdates[] = {
        {instanceAdds[0].id, Span<const render::RenderClothData>(&clothData[0], 1),
         cloth.blendWeight, Vec3(1.0f, 1.0f, 1.0f), false},
        {instanceAdds[0].id, Span<const render::RenderClothData>(&clothData[1], 1),
         cloth.blendWeight, Vec3(1.0f, 1.0f, 1.0f), false}};
    render::ViewDesc views[SkinnedSceneViewCount];
    render::ViewDesc& forward = views[SkinnedSceneForwardView];
    forward.id = render::ViewId{SlotHandle{SkinnedSceneForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = out.size;
    forward.bufferSize = out.size;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    views[SkinnedSceneDeferredView] = forward;
    views[SkinnedSceneDeferredView].id = render::ViewId{SlotHandle{SkinnedSceneDeferredView, 1}};
    views[SkinnedSceneDeferredView].renderPath = render::RenderPath::Deferred;
    for (uint64 frame = FirstFrame; frame <= SkinnedSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = SkinnedSceneId;
        packet.views = Span<const render::ViewDesc>(views, SkinnedSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 2);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(instanceAdds, 2);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
            if (mode == SkinnedSceneMode::GpuPosed || mode == SkinnedSceneMode::GpuMorph ||
                mode == SkinnedSceneMode::GpuTranslucent || gpuCloth) {
                packet.changes.skinPoses = Span<const render::RenderSkinPose>(poses, 1);
            } else if (velocityRun) {
                packet.changes.skinPoses = Span<const render::RenderSkinPose>(previousPoses, 1);
            }
        }

        if (frame == SkinnedSceneExportFrame - 1 && mode == SkinnedSceneMode::GpuPoseHeld) {
            packet.changes.skinPoses = Span<const render::RenderSkinPose>(movedPoses, 1);
        }

        if (frame == SkinnedSceneExportFrame &&
            (mode == SkinnedSceneMode::GpuPoseChange || mode == SkinnedSceneMode::GpuMorphChange)) {
            packet.changes.skinPoses = Span<const render::RenderSkinPose>(movedPoses, 1);
        }

        if (frame == SkinnedSceneExportFrame && mode == SkinnedSceneMode::GpuPoseTeleport) {
            packet.changes.skinPoses = Span<const render::RenderSkinPose>(poses, 1);
        }

        // 천: 영향 하나는 프레임마다 같은 값(같은 값 갱신은 움직임 아님), 영향 다섯은 첫 프레임만,
        // velocity run은 이전 값 두 프레임 뒤 내보내는 프레임에 결정 값이다.
        if (mode == SkinnedSceneMode::GpuCloth ||
            (mode == SkinnedSceneMode::GpuClothMultiple && frame == FirstFrame)) {
            packet.changes.clothUpdates =
                Span<const render::RenderClothUpdate>(&clothUpdates[0], 1);
        }

        if (mode == SkinnedSceneMode::GpuClothChange) {
            packet.changes.clothUpdates = Span<const render::RenderClothUpdate>(
                &clothUpdates[frame == SkinnedSceneExportFrame ? 0 : 1], 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[SkinnedSceneExports] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, SkinnedSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, SkinnedSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == SkinnedSceneViewCount;
            Check(ok, "scene W applies, uploads and adds the scene passes of two views");
            if (!ok) {
                printf("    scene W frame %llu: graph '%.*s'\n",
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            if (ok && frame == SkinnedSceneExportFrame) {
                const render::RendererSceneOutput& forwardOut = outputs[SkinnedSceneForwardView];
                const render::RendererSceneOutput& deferredOut = outputs[SkinnedSceneDeferredView];
                const render::GraphTexture textures[SkinnedSceneExports] = {
                    forwardOut.sceneColor, deferredOut.sceneColor, forwardOut.depth,
                    deferredOut.depth,     deferredOut.gbufferA,   forwardOut.velocity,
                    deferredOut.velocity};
                out.forwardView = renderer.Views()[SkinnedSceneForwardView].view;
                out.deferredView = renderer.Views()[SkinnedSceneDeferredView].view;
                for (uint32 index = 0; ok && index < SkinnedSceneExports; ++index) {
                    auto handle =
                        textures[index].IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(textures[index]);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene W outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene W graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene W frame");
        if (ok && frame == SkinnedSceneExportFrame) {
            const usize pixels = static_cast<usize>(out.size.x) * out.size.y;
            Array<uint8>* targets[SkinnedSceneExports] = {
                &out.forwardColor, &out.deferredColor,   &out.forwardDepth,    &out.deferredDepth,
                &out.gbufferA,     &out.forwardVelocity, &out.deferredVelocity};
            const usize sizes[SkinnedSceneExports] = {
                pixels * 8, pixels * 8, pixels * sizeof(float), pixels * sizeof(float), pixels * 4,
                pixels * 4, pixels * 4};
            out.present = true;
            for (uint32 index = 0; index < SkinnedSceneExports; ++index) {
                out.present =
                    out.present &&
                    ReadExported(device, handles, exported[index], sizes[index], *targets[index]) &&
                    !exported[index].IsNull();
            }

            Check(out.present, "scene W outputs read back");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 W 천 run(38.5e절 세부 RS12e3 — 영향 4개)이다. GPU 천 run 셋을 같은 값의 CPU 참조 정적 메시
// run과 대조하고, 같은 pose GPU skinned run(posed — 천 없음)과 다른 픽셀(천이 움직인 자리) 하한을
// 본다. 영향 하나 run(같은 값 갱신)은 velocity가 없어야 하고 velocity run은 CPU 참조 이전·현재
// 위치의 투영 차와 같아야 한다. readback 다섯이 호출자 frame에 쌓이지 않게 따로 둔다(장면 V·구름
// 묶음과 같은 이유).
ROCKS_NOINLINE void RunSkinnedClothScenes(
    graphics::Device& device, Allocator& allocator, render::RenderHandleTable& handles,
    render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
    const render::SharedConstantSlotTable& slots, LoadedContent& content, const MaterialMesh& plane,
    const SkinnedSceneReadback& posed, Array<render::RenderHandle>& removals) noexcept {
    SkinnedSceneReadback clothRun(allocator);
    SkinnedSceneReadback cpuClothRun(allocator);
    SkinnedSceneReadback multipleRun(allocator);
    SkinnedSceneReadback cpuMultipleRun(allocator);
    SkinnedSceneReadback changeRun(allocator);
    const struct {
        SkinnedSceneMode mode;
        SkinnedSceneReadback* readback;
    } clothRuns[] = {{SkinnedSceneMode::GpuCloth, &clothRun},
                     {SkinnedSceneMode::CpuCloth, &cpuClothRun},
                     {SkinnedSceneMode::GpuClothMultiple, &multipleRun},
                     {SkinnedSceneMode::CpuClothMultiple, &cpuMultipleRun},
                     {SkinnedSceneMode::GpuClothChange, &changeRun}};
    for (const auto& run : clothRuns) {
        RunSkinnedScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                        plane, SkinnedSceneClothInfluences, run.mode, removals, *run.readback);
    }

    CheckSkinnedScene("cloth single", clothRun, cpuClothRun, posed, &Check);
    CheckSkinnedScene("cloth multiple", multipleRun, cpuMultipleRun, posed, &Check);
    CheckSkinnedScene("cloth change", changeRun, cpuClothRun, posed, &Check);
    const Vec3d columnOrigin(SkinnedSceneColumnX, 0.0, SkinnedSceneFloorZ);
    CheckSkinnedClothVelocity("cloth single", clothRun, SkinnedSceneClothKind::Single, FrontSign(),
                              columnOrigin, false, allocator, &Check);
    CheckSkinnedClothVelocity("cloth change", changeRun, SkinnedSceneClothKind::Single, FrontSign(),
                              columnOrigin, true, allocator, &Check);
}

// 장면 X(단순 요소 일반 경로 — 39.5a절 RS13a)다: 상자 하나(엔진 기본 머티리얼)와 World·Foreground
// 단순 요소 집합을 Forward+·Deferred view로 그리고 두 장면 색을 읽는다.
constexpr render::RenderSceneId SimpleSceneId{13, 1, 0};
constexpr uint64 SimpleSceneExportFrame = FirstFrame + 1;
constexpr uint32 SimpleSceneViewCount = 2;

void RunSimpleElementScene(graphics::Device& device, Allocator& allocator,
                           render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                           render::ShaderSet& projectShaders,
                           const render::SharedConstantSlotTable& slots, LoadedContent& content,
                           const MaterialMesh& cube, SimpleSceneMode mode,
                           Array<render::RenderHandle>& removals,
                           SimpleSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene X renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId noMaterial{};
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Translation(SimpleSceneCubeCenter);
    instance.desc.actorWorldPosition = SimpleSceneCubeCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&noMaterial, 1);
    // 수집은 run 종류다(39.5b절 RS13b — Debug는 PC9b, Editor는 에디터 view면 PC9a).
    const render::RenderSimpleElementCollection collection =
        mode == SimpleSceneMode::Debug    ? render::RenderSimpleElementCollection::Debug
        : mode == SimpleSceneMode::Normal ? render::RenderSimpleElementCollection::Normal
                                          : render::RenderSimpleElementCollection::Editor;
    // sprite 시험 텍스처(39.5c절 RS13c — RGBA8 Unorm 4×4)를 올린다.
    uint8 texels[SimpleSceneSpriteTextureBytes] = {};
    FillSimpleSceneSpriteTexels(texels);
    graphics::TextureDesc spriteTextureDesc;
    spriteTextureDesc.width = SimpleSceneSpriteTextureSize;
    spriteTextureDesc.height = SimpleSceneSpriteTextureSize;
    spriteTextureDesc.format = graphics::PixelFormat::RGBA8Unorm;
    auto spriteHandle = handles.Reserve(render::RenderResourceKind::Texture);
    auto spriteTexture =
        spriteHandle
            ? device.CreateTexture(spriteTextureDesc,
                                   Span<const uint8>(texels, SimpleSceneSpriteTextureBytes))
            : Result<graphics::TextureHandle>::Failure(spriteHandle.Error());
    const bool spriteReady = spriteHandle && spriteTexture &&
                             handles.BindTexture(spriteHandle.Value(), spriteTexture.Value());
    Check(spriteReady, "scene X uploads its sprite texture");
    if (!spriteReady) {
        if (spriteTexture) {
            device.Retire(spriteTexture.Value());
        }

        if (spriteHandle) {
            AbandonHandle(handles, spriteHandle.Value());
        }

        close();
        return;
    }

    const render::RenderSimpleSprite sprite =
        SimpleSceneSprite(render::RenderTextureRef{spriteHandle.Value().slot});
    render::RenderSimpleElementSet sets[2];
    sets[0].collection = collection;
    sets[1].collection = collection;
    sets[0].lines = SimpleSceneWorldLines();
    sets[0].points = SimpleSceneWorldPoints();
    sets[0].sprites = Span<const render::RenderSimpleSprite>(&sprite, 1);
    sets[0].triangles = SimpleSceneWorldTriangles();
    sets[1].group = render::RenderDepthGroup::Foreground;
    sets[1].lines = SimpleSceneForegroundLines();
    render::ViewDesc views[SimpleSceneViewCount];
    views[0].id = render::ViewId{SlotHandle{0, 1}};
    views[0].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[0].renderSize = out.size;
    views[0].bufferSize = out.size;
    views[0].post.antiAliasing = render::AntiAliasingMethod::None;
    views[0].post.ambientOcclusionIntensity = 0.0f;
    views[0].editorView = mode == SimpleSceneMode::Editor;
    views[1] = views[0];
    views[1].id = render::ViewId{SlotHandle{1, 1}};
    views[1].renderPath = render::RenderPath::Deferred;
    for (uint64 frame = FirstFrame; frame <= SimpleSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = SimpleSceneId;
        packet.views = Span<const render::ViewDesc>(views, SimpleSceneViewCount);
        packet.simpleElements = Span<const render::RenderSimpleElementSet>(sets, 2);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[SimpleSceneViewCount * 2] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, SimpleSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, SimpleSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == SimpleSceneViewCount;
            Check(ok, "scene X applies, uploads and adds the scene passes of two views");
            if (ok && frame == SimpleSceneExportFrame) {
                out.forwardView = renderer.Views()[0].view;
                out.deferredView = renderer.Views()[1].view;
                for (uint32 index = 0; ok && index < SimpleSceneViewCount * 2; ++index) {
                    const render::RendererSceneOutput& viewOutput =
                        outputs[index % SimpleSceneViewCount];
                    const render::GraphTexture texture = index < SimpleSceneViewCount
                                                             ? viewOutput.sceneColor
                                                             : viewOutput.displayColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                out.editorPasses = gpu.LastFrameEditorCompositePasses();
                out.debugPasses = gpu.LastFrameDebugCompositePasses();

                Check(ok, "scene X outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene X graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene X frame");
        if (ok && frame == SimpleSceneExportFrame) {
            const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
            const usize displayBytes = static_cast<usize>(out.size.x) * out.size.y * 4;
            out.present =
                ReadExported(device, handles, exported[0], bytes, out.forwardColor) &&
                ReadExported(device, handles, exported[1], bytes, out.deferredColor) &&
                ReadExported(device, handles, exported[2], displayBytes, out.forwardDisplay) &&
                ReadExported(device, handles, exported[3], displayBytes, out.deferredDisplay);
            Check(out.present, "scene X outputs read back");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    RetireHandle(device, handles, spriteHandle.Value(), removals);
    close();
}

// 장면 Y(볼륨 안개 — 40.5b·40.5c절 VF2·VF3)다: 긴 상자(엔진 기본 머티리얼, 그림자 드리움)와 투명
// 판을 균일 안개·그림자 directional 아래 Forward+·Deferred view로 그리고 두 장면 색을 읽는다.
// mode가 Off면 같은 장면에서 볼륨 안개만 끄고, Cut이면 네 프레임 중 넷째가 cut(frameIndex는 첫
// 프레임과 같다), NoConservativeDepth면 보수 깊이만 끈다. view frameIndex는 프레임 번호다(jitter).
constexpr render::RenderSceneId VolumetricFogSceneId{14, 1, 0};
// 장면 Q 상수 광원 함수 머티리얼 emissive(아래 정의)다.
Vec3d LightFunctionConstantEmissive(const Vec3d&) noexcept;

void RunVolumetricFogScene(graphics::Device& device, Allocator& allocator,
                           render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                           render::ShaderSet& projectShaders,
                           const render::SharedConstantSlotTable& slots, LoadedContent& content,
                           const MaterialMesh& cube, const MaterialMesh& plane,
                           VolumetricFogSceneMode mode, Array<render::RenderHandle>& removals,
                           VolumetricFogSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    const bool volumetric = mode != VolumetricFogSceneMode::Off;
    const uint64 lastFrame =
        FirstFrame + (mode == VolumetricFogSceneMode::Cut ? VolumetricFogSceneMaxFrames : 2) - 1;
    const float* plateEmissive = ConstantEmissive[static_cast<uint32>(TestMaterial::Translucent)];
    out.plateEmissive = Vec3d(plateEmissive[0], plateEmissive[1], plateEmissive[2]);
    out.plateOpacity = TranslucentOpacity[0];
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    desc.volumetricFog.conservativeDepth = mode != VolumetricFogSceneMode::NoConservativeDepth;
    desc.volumetricFog.filteringQuality = mode == VolumetricFogSceneMode::Bicubic    ? 1u
                                          : mode == VolumetricFogSceneMode::Tricubic ? 2u
                                                                                     : 0u;
    // sky run(40.5b절 VF2r)은 capture 전 첫 프레임의 history를 섞지 않게 시간 재투영을 끈다.
    const bool skyRun =
        mode == VolumetricFogSceneMode::Sky || mode == VolumetricFogSceneMode::SkyOverride;
    if (skyRun) {
        desc.volumetricFog.temporalReprojection = false;
    }

    out.overrideColors = mode == VolumetricFogSceneMode::SkyOverride;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene Y renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    const render::RenderMaterialId noMaterial{};
    const render::RenderMaterialId plateMaterial = MaterialIdOf(TestMaterial::Translucent);
    render::RenderInstanceAdd instances[2];
    instances[0].id = render::RenderInstanceId{SlotHandle{0, 1}};
    instances[0].desc.mesh = meshAdds[0].id;
    instances[0].desc.localToWorld =
        Mat4d::Scale(VolumetricFogSceneBoxScale) * Mat4d::Translation(VolumetricFogSceneBoxCenter);
    instances[0].desc.actorWorldPosition = VolumetricFogSceneBoxCenter;
    instances[0].desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    instances[0].desc.sectionMaterials = Span<const render::RenderMaterialId>(&noMaterial, 1);
    // 판은 앞면이 카메라를 본다(Rotator(90, 0, 0) — 장면 D와 같다).
    instances[1].id = render::RenderInstanceId{SlotHandle{1, 1}};
    instances[1].desc.mesh = meshAdds[1].id;
    instances[1].desc.localToWorld = MakeRotation(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion()) *
                                     Mat4d::Translation(VolumetricFogScenePlateCenter);
    instances[1].desc.actorWorldPosition = VolumetricFogScenePlateCenter;
    instances[1].desc.flags = render::RenderInstanceVisible;
    instances[1].desc.sectionMaterials = Span<const render::RenderMaterialId>(&plateMaterial, 1);
    render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                 VolumetricFogSceneLight()};
    // 광원 함수 run(40.5d절 VF4)은 directional에 상수 광원 함수를 건다. atlas 값은 √회색값의 R8
    // 양자화이고 셰이더가 제곱한다(32.14.7절 — fade는 이 거리에서 1).
    if (mode == VolumetricFogSceneMode::LightFunction) {
        light.desc.lightFunctionMaterial = MaterialIdOf(TestMaterial::LightFunctionConstant);
        const double stored =
            math::Round(math::Sqrt(LightFunctionConstantEmissive(Vec3d()).x) * 255.0) / 255.0;
        out.lightFunctionScale = stored * stored;
    }

    // 구름 그림자 run(44.5d절 VC4b4)은 해를 대기 광원 0으로 하고 구름 그림자를 켠다(표면 강도 0.5).
    // 구름은 장면 CL 층의 균일 머티리얼이고 화면에 그리지 않는다(맵만 만든다). 볼륨 그림자 끔 run은
    // 해의 castVolumetricShadow를 끈다(CPU 배율 1).
    const bool cloudRun = mode == VolumetricFogSceneMode::CloudShadow ||
                          mode == VolumetricFogSceneMode::CloudShadowNoVolumetric;
    render::RenderVolumetricCloudDesc cloud;
    if (cloudRun) {
        light.desc.atmosphereSunLightIndex = 0;
        light.desc.castCloudShadows = true;
        light.desc.cloudShadowOnSurfaceStrength = VolumetricFogSceneCloudSurfaceStrength;
        light.desc.castVolumetricShadow = mode == VolumetricFogSceneMode::CloudShadow;
        cloud = VolumetricCloudSceneCloud();
        cloud.material = MaterialIdOf(TestMaterial::VolumeConstant);
        cloud.renderInMainPass = false;
        const double transmittance = VolumetricCloudSceneUniformTransmittance(light.desc);
        out.cloudShadowScale =
            light.desc.castVolumetricShadow
                ? 1.0 + (transmittance - 1.0) * VolumetricFogSceneCloudSurfaceStrength
                : 1.0;
    }

    render::ViewDesc views[VolumetricFogSceneViewCount];
    views[0].id = render::ViewId{SlotHandle{0, 1}};
    views[0].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[0].renderSize = out.size;
    views[0].bufferSize = out.size;
    views[0].post.antiAliasing = render::AntiAliasingMethod::None;
    views[0].post.ambientOcclusionIntensity = 0.0f;
    views[1] = views[0];
    views[1].id = render::ViewId{SlotHandle{1, 1}};
    views[1].renderPath = render::RenderPath::Deferred;
    for (uint64 frame = FirstFrame; frame <= lastFrame; ++frame) {
        // jitter frame은 프레임 번호다. cut run의 마지막 프레임은 cut이고 첫 프레임과 같은
        // frameIndex다.
        const bool cutFrame = mode == VolumetricFogSceneMode::Cut && frame == lastFrame;
        for (render::ViewDesc& view : views) {
            view.frameIndex = static_cast<uint32>(cutFrame ? FirstFrame : frame);
            view.cut = cutFrame;
        }

        // 켬·보수 깊이 끔 run은 첫 프레임 장면 색도 읽는다(cut 대조 기준, history 없는 보수 깊이
        // 대조).
        const bool exportFirst = (mode == VolumetricFogSceneMode::On ||
                                  mode == VolumetricFogSceneMode::NoConservativeDepth) &&
                                 frame == FirstFrame;
        render::RendererFramePacket packet;
        packet.scene = VolumetricFogSceneId;
        packet.views = Span<const render::ViewDesc>(views, VolumetricFogSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 2);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(instances, 2);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
            packet.changes.fogChanged = true;
            packet.changes.fog = VolumetricFogSceneFog(volumetric);
            if (out.overrideColors) {
                packet.changes.fog.overrideLightColorsWithFogInscatteringColors = true;
                packet.changes.fog.directionalInscatteringColor =
                    VolumetricFogSceneDirectionalInscattering;
            }

            if (skyRun) {
                packet.changes.skyLightChanged = true;
                packet.changes.skyLight = VolumetricFogSceneSkyLight();
                packet.changes.skyLight.capturePosition = Vec3d(CameraX, 0.0, 0.0);
            }

            if (cloudRun) {
                packet.changes.volumetricCloudChanged = true;
                packet.changes.volumetricCloud = cloud;
            }
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[VolumetricFogSceneViewCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, VolumetricFogSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, VolumetricFogSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == VolumetricFogSceneViewCount;
            Check(ok, "scene Y applies, uploads and adds the scene passes of two views");
            if (ok) {
                out.historyViews[frame - FirstFrame] = gpu.LastFrameVolumetricFogHistoryViews();
                out.frames = static_cast<uint32>(frame - FirstFrame + 1);
            }

            if (ok && (frame == lastFrame || exportFirst)) {
                for (uint32 index = 0; ok && index < VolumetricFogSceneViewCount; ++index) {
                    const render::RenderViewResult& result = renderer.Views()[index];
                    if (frame == lastFrame) {
                        out.views[index] = result.view;
                        out.fogConstants[index] = result.fogConstants;
                        out.volumes[index] = result.volumetricFog;
                    }

                    const render::GraphTexture texture = outputs[index].sceneColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene Y outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene Y graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene Y frame");
        if (ok && (frame == lastFrame || exportFirst)) {
            const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
            Array<uint8>* targets = frame == lastFrame ? out.colors : out.firstColors;
            const bool read = ReadExported(device, handles, exported[0], bytes, targets[0]) &&
                              ReadExported(device, handles, exported[1], bytes, targets[1]);
            Check(read, "scene Y outputs read back");
            if (frame == lastFrame) {
                out.present = read;
            }
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    // 구름 그림자 run은 두 view 모두 대기 광원 0의 맵이 있는지 본다(44.5d절 VC4b4).
    if (cloudRun && out.present) {
        out.cloudShadowMap = true;
        for (const render::ViewDesc& view : views) {
            out.cloudShadowMap =
                out.cloudShadowMap &&
                !gpu.LatestVolumetricCloudShadow(VolumetricFogSceneId, view.id, 0).map.IsNull();
        }
    }

    // sky run은 마지막 조도 SH와 셰이딩 sky 색을 읽는다(CPU 열의 sky 항 — 40.5b절 VF2r).
    if (skyRun && out.present) {
        const render::SkyLightFrame& skyFrame = renderer.SkyLight();
        const render::RendererGpu::SkyLightHandles skyHandles =
            gpu.LatestSkyLight(VolumetricFogSceneId);
        auto irradiance = handles.Texture(skyHandles.irradiance);
        Array<uint8> bytes(allocator);
        const bool read = skyFrame.present && irradiance &&
                          bytes.TryResize(render::SkyIrradianceElementCount * 4 * sizeof(float)) &&
                          device.ReadTexture(irradiance.Value(), 0, 0, bytes.View()).IsOk();
        Check(read, "scene Y sky irradiance reads back");
        if (read) {
            for (uint32 element = 0; element < render::SkyIrradianceElementCount; ++element) {
                float values[4] = {};
                memcpy(values, bytes.Data() + element * sizeof(values), sizeof(values));
                out.skyIrradiance[element] = Vec4d(values[0], values[1], values[2], values[3]);
            }

            out.skyColor = skyFrame.desc.color * static_cast<double>(skyFrame.colorScale);
            out.skyIntensity = skyFrame.desc.volumetricScatteringIntensity;
            out.sky = true;
        }
    }

    close();
}

// 장면 LF(지역 안개 볼륨 — 40.5e절 LFV1)다: 물체 없이 볼륨 넷과 directional 하나를
// Forward+·Deferred view로 그리고 두 장면 색을 읽는다. mode가 Off면 설정을 끄고, PrioritySwap이면 A
// 우선순위를 낮추고, HeightFog면 균일 height fog를 더한다.
constexpr render::RenderSceneId LocalFogVolumeSceneId{23, 1, 0};

void RunLocalFogVolumeScene(graphics::Device& device, Allocator& allocator,
                            render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                            render::ShaderSet& projectShaders,
                            const render::SharedConstantSlotTable& slots, LoadedContent& content,
                            LocalFogVolumeSceneMode mode, Array<render::RenderHandle>& removals,
                            LocalFogVolumeSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.localFogVolume.enabled =
        mode != LocalFogVolumeSceneMode::Off && mode != LocalFogVolumeSceneMode::VolumetricFog;
    desc.localFogVolume.tilePixelSize = LocalFogVolumeSceneTilePixelSize;
    // 볼륨 안개 run(40.5f절 LFV2)은 한 프레임이라 시간 재투영을 끈다(froxel 중심 표본 — CPU 열과
    // 같다).
    const bool volumetric = LocalFogVolumeSceneVolumetric(mode);
    desc.localFogVolume.renderIntoVolumetricFog = !LocalFogVolumeSceneNotInto(mode);
    if (mode == LocalFogVolumeSceneMode::ZeroDensity) {
        desc.localFogVolume.maxDensityIntoVolumetricFog = 0.0f;
    }

    if (volumetric) {
        desc.volumetricFog.temporalReprojection = false;
    }

    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene LF renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    render::RenderLocalFogVolumeAdd volumes[LocalFogVolumeSceneVolumeCount];
    for (uint32 index = 0; index < LocalFogVolumeSceneVolumeCount; ++index) {
        volumes[index].id = render::RenderLocalFogVolumeId{SlotHandle{index, 1}};
        volumes[index].desc = LocalFogVolumeSceneVolume(index, mode);
    }

    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                       LocalFogVolumeSceneLight()};
    render::ViewDesc views[LocalFogVolumeSceneViewCount];
    views[0].id = render::ViewId{SlotHandle{0, 1}};
    views[0].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[0].renderSize = out.size;
    views[0].bufferSize = out.size;
    views[0].post.antiAliasing = render::AntiAliasingMethod::None;
    views[0].post.ambientOcclusionIntensity = 0.0f;
    views[1] = views[0];
    views[1].id = render::ViewId{SlotHandle{1, 1}};
    views[1].renderPath = render::RenderPath::Deferred;
    render::RendererFramePacket packet;
    packet.scene = LocalFogVolumeSceneId;
    packet.views = Span<const render::ViewDesc>(views, LocalFogVolumeSceneViewCount);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
    packet.changes.localFogVolumeAdds =
        Span<const render::RenderLocalFogVolumeAdd>(volumes, LocalFogVolumeSceneVolumeCount);
    if (mode == LocalFogVolumeSceneMode::HeightFog ||
        mode == LocalFogVolumeSceneMode::HeightFogHidden || volumetric) {
        packet.changes.fogChanged = true;
        packet.changes.fog = LocalFogVolumeSceneFog(volumetric);
        // 안개 숨김 run(44.5f절 VC6c1)은 주 pass에 그리지 않는다.
        packet.changes.fog.renderInMainPass = !LocalFogVolumeSceneFogHidden(mode);
    }

    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool;
    graphDesc.arena = &arena;
    graphDesc.frame = FirstFrame;
    Array<render::RenderHandle> frameRetired(allocator);
    render::RenderHandle exported[LocalFogVolumeSceneViewCount] = {};
    bool ok = true;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, FirstFrame).IsOk() &&
             gpu.UploadScene(device, handles, LocalFogVolumeSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, LocalFogVolumeSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == LocalFogVolumeSceneViewCount;
        Check(ok, "scene LF applies, uploads and adds the scene passes of two views");
        if (ok) {
            const render::RenderViewResult& result = renderer.Views()[0];
            out.view = result.view;
            out.fogConstants = result.fogConstants;
            out.volumetricFog = result.volumetricFog;
            out.lighting = result.localFogVolumeLighting;
            out.volumes.intoVolumetricFog = result.localFogVolumes.intoVolumetricFog;
            out.volumes.maxDensityIntoVolumetricFog =
                result.localFogVolumes.maxDensityIntoVolumetricFog;
            out.volumes.volumetricFogEmissive = result.localFogVolumes.volumetricFogEmissive;
            out.volumes.tiles = result.localFogVolumes.tiles;
            out.volumes.tilePixelSize = result.localFogVolumes.tilePixelSize;
            out.volumes.tileStride = result.localFogVolumes.tileStride;
            out.volumes.globalStartDistance = result.localFogVolumes.globalStartDistance;
            ok = out.volumes.instances.TryAppend(result.localFogVolumes.instances.View()).IsOk() &&
                 out.volumes.tileData.TryAppend(result.localFogVolumes.tileData.View()).IsOk();
            for (uint32 index = 0; ok && index < LocalFogVolumeSceneViewCount; ++index) {
                const render::GraphTexture texture = outputs[index].sceneColor;
                auto handle =
                    texture.IsNull()
                        ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                        : graph.ExportTexture(texture);
                ok = handle.IsOk();
                exported[index] = handle ? handle.Value() : render::RenderHandle{};
            }

            Check(ok, "scene LF outputs export");
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene LF graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the scene LF frame");
    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported[0], bytes, out.colors[0]) &&
                      ReadExported(device, handles, exported[1], bytes, out.colors[1]);
        Check(out.present, "scene LF outputs read back");
    }

    for (const render::RenderHandle handle : exported) {
        RetireHandle(device, handles, handle, removals);
    }

    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 EH(환경 holdout — 46.6절 HO3)다: Unlit 상수 큐브 하나와 판마다 장면 E 안개·대기를 Forward+·
// Deferred view로 그리고 두 장면 색을 읽는다(MaterialSceneEnvironmentHoldout.h).
constexpr render::RenderSceneId EnvironmentHoldoutSceneId{28, 1, 0};
constexpr double EnvironmentHoldoutSceneBoxHalf = 60.0;
const Vec3d EnvironmentHoldoutSceneBoxCenter(500.0, 0.0, 0.0);

void RunEnvironmentHoldoutScene(graphics::Device& device, Allocator& allocator,
                                render::RenderHandleTable& handles,
                                render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
                                const render::SharedConstantSlotTable& slots,
                                LoadedContent& content, const MaterialMesh& cube,
                                EnvironmentHoldoutSceneMode mode,
                                Array<render::RenderHandle>& removals,
                                EnvironmentHoldoutSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.supportPrimitiveAlphaHoldout = EnvironmentHoldoutSceneSupport(mode);
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene EH renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterial = MaterialIdOf(TestMaterial::UnlitConstant);
    const double boxScale = EnvironmentHoldoutSceneBoxHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Scale(Vec3d(boxScale, boxScale, boxScale)) *
                                 Mat4d::Translation(EnvironmentHoldoutSceneBoxCenter);
    instance.desc.actorWorldPosition = EnvironmentHoldoutSceneBoxCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    const render::RenderLightAdd lights[render::RenderAtmosphereLightCount] = {
        {render::RenderLightId{SlotHandle{0, 1}}, SceneEAtmosphereLight()},
        {render::RenderLightId{SlotHandle{1, 1}}, SceneESecondAtmosphereLight()}};
    render::ViewDesc views[EnvironmentHoldoutSceneViewCount];
    views[0].id = render::ViewId{SlotHandle{0, 1}};
    views[0].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[0].renderSize = out.size;
    views[0].bufferSize = out.size;
    views[0].post.antiAliasing = render::AntiAliasingMethod::None;
    views[0].post.ambientOcclusionIntensity = 0.0f;
    views[0].post.screenSpaceReflectionIntensity = 0.0f;
    views[0].post.propagateAlpha = EnvironmentHoldoutScenePropagate(mode);
    views[1] = views[0];
    views[1].id = render::ViewId{SlotHandle{1, 1}};
    views[1].renderPath = render::RenderPath::Deferred;
    render::RendererFramePacket packet;
    packet.scene = EnvironmentHoldoutSceneId;
    packet.views = Span<const render::ViewDesc>(views, EnvironmentHoldoutSceneViewCount);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
    packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
    if (EnvironmentHoldoutSceneFog(mode)) {
        packet.changes.fogChanged = true;
        packet.changes.fog = SceneEFog();
        packet.changes.fog.holdout = EnvironmentHoldoutSceneHoldout(mode);
    }

    if (EnvironmentHoldoutSceneAtmosphere(mode)) {
        packet.changes.lightAdds =
            Span<const render::RenderLightAdd>(lights, render::RenderAtmosphereLightCount);
        packet.changes.skyAtmosphereChanged = true;
        packet.changes.skyAtmosphere = SceneEAtmosphere();
        packet.changes.skyAtmosphere.holdout = EnvironmentHoldoutSceneHoldout(mode);
    }

    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool;
    graphDesc.arena = &arena;
    graphDesc.frame = FirstFrame;
    Array<render::RenderHandle> frameRetired(allocator);
    render::RenderHandle exported[EnvironmentHoldoutSceneViewCount] = {};
    bool ok = true;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, FirstFrame).IsOk() &&
             gpu.UploadScene(device, handles, EnvironmentHoldoutSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, EnvironmentHoldoutSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == EnvironmentHoldoutSceneViewCount;
        Check(ok, "scene EH applies, uploads and adds the scene passes of two views");
        for (uint32 index = 0; ok && index < EnvironmentHoldoutSceneViewCount; ++index) {
            const render::GraphTexture texture = outputs[index].sceneColor;
            auto handle = texture.IsNull()
                              ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                              : graph.ExportTexture(texture);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        Check(ok, "scene EH outputs export");
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene EH graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the scene EH frame");
    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported[0], bytes, out.colors[0]) &&
                      ReadExported(device, handles, exported[1], bytes, out.colors[1]);
        Check(out.present, "scene EH outputs read back");
    }

    for (const render::RenderHandle handle : exported) {
        RetireHandle(device, handles, handle, removals);
    }

    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 TH(반투명 holdout — 46.7절 HO4, 소비자 판 46.8절 HO5)다: Unlit 상수 큐브(물 판은 M_Water)와
// 그 앞 반투명 큐브(판마다 머티리얼·holdout 플래그·렌더러 지원·분리가 다르다)를 전파 켠
// Forward+·Deferred view로 그리고 두 장면 색을 읽는다(MaterialSceneTranslucentHoldout.h).
constexpr render::RenderSceneId TranslucentHoldoutSceneId{29, 1, 0};
constexpr double TranslucentHoldoutSceneBoxHalf = 60.0;
const Vec3d TranslucentHoldoutSceneBoxCenter(600.0, 0.0, 0.0);
constexpr double TranslucentHoldoutScenePlateHalf = 40.0;
const Vec3d TranslucentHoldoutScenePlateCenter(400.0, 0.0, 40.0);

void RunTranslucentHoldoutScene(graphics::Device& device, Allocator& allocator,
                                render::RenderHandleTable& handles,
                                render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
                                const render::SharedConstantSlotTable& slots,
                                LoadedContent& content, const MaterialMesh& cube,
                                TranslucentHoldoutSceneMode mode,
                                Array<render::RenderHandle>& removals,
                                TranslucentHoldoutSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.supportPrimitiveAlphaHoldout = TranslucentHoldoutSceneSupport(mode);
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene TH renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const bool water = TranslucentHoldoutSceneWater(mode);
    const render::RenderMaterialId boxMaterial =
        MaterialIdOf(water ? TestMaterial::Water : TestMaterial::UnlitConstant);
    TestMaterial plateTestMaterial = TestMaterial::Translucent;
    if (TranslucentHoldoutSceneAlphaHoldoutBlend(mode)) {
        plateTestMaterial = TestMaterial::AlphaHoldout;
    } else if (mode == TranslucentHoldoutSceneMode::RefractionHoldout) {
        plateTestMaterial = TestMaterial::RefractionIor;
    } else if (mode == TranslucentHoldoutSceneMode::AfterDofHoldout) {
        plateTestMaterial = TestMaterial::TranslucentAfterDof;
    }

    const render::RenderMaterialId plateMaterial = MaterialIdOf(plateTestMaterial);
    const double boxScale = TranslucentHoldoutSceneBoxHalf / SimpleSceneCubeHalf;
    const double plateScale = TranslucentHoldoutScenePlateHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instances[2];
    instances[0].id = render::RenderInstanceId{SlotHandle{0, 1}};
    instances[0].desc.mesh = meshAdds[0].id;
    instances[0].desc.localToWorld = Mat4d::Scale(Vec3d(boxScale, boxScale, boxScale)) *
                                     Mat4d::Translation(TranslucentHoldoutSceneBoxCenter);
    instances[0].desc.actorWorldPosition = TranslucentHoldoutSceneBoxCenter;
    instances[0].desc.flags =
        render::RenderInstanceVisible | (water ? render::RenderInstanceAlphaHoldout : 0u);
    instances[0].desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    instances[1].id = render::RenderInstanceId{SlotHandle{1, 1}};
    instances[1].desc.mesh = meshAdds[0].id;
    instances[1].desc.localToWorld = Mat4d::Scale(Vec3d(plateScale, plateScale, plateScale)) *
                                     Mat4d::Translation(TranslucentHoldoutScenePlateCenter);
    instances[1].desc.actorWorldPosition = TranslucentHoldoutScenePlateCenter;
    instances[1].desc.flags =
        render::RenderInstanceVisible |
        (TranslucentHoldoutSceneInstanceHoldout(mode) ? render::RenderInstanceAlphaHoldout : 0u);
    instances[1].desc.sectionMaterials = Span<const render::RenderMaterialId>(&plateMaterial, 1);
    const uint32 instanceCount = TranslucentHoldoutSceneHasTranslucent(mode) ? 2u : 1u;
    render::ViewDesc views[TranslucentHoldoutSceneViewCount];
    views[0].id = render::ViewId{SlotHandle{0, 1}};
    views[0].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[0].renderSize = out.size;
    views[0].bufferSize = out.size;
    views[0].post.antiAliasing = render::AntiAliasingMethod::None;
    views[0].post.ambientOcclusionIntensity = 0.0f;
    views[0].post.screenSpaceReflectionIntensity = 0.0f;
    views[0].post.propagateAlpha = true;
    views[0].translucencyStandardSeparated = TranslucentHoldoutSceneSeparated(mode);
    views[1] = views[0];
    views[1].id = render::ViewId{SlotHandle{1, 1}};
    views[1].renderPath = render::RenderPath::Deferred;
    render::RendererFramePacket packet;
    packet.scene = TranslucentHoldoutSceneId;
    packet.views = Span<const render::ViewDesc>(views, TranslucentHoldoutSceneViewCount);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
    packet.changes.adds = Span<const render::RenderInstanceAdd>(instances, instanceCount);
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool;
    graphDesc.arena = &arena;
    graphDesc.frame = FirstFrame;
    Array<render::RenderHandle> frameRetired(allocator);
    render::RenderHandle exported[TranslucentHoldoutSceneViewCount] = {};
    bool ok = true;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, FirstFrame).IsOk() &&
             gpu.UploadScene(device, handles, TranslucentHoldoutSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, TranslucentHoldoutSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == TranslucentHoldoutSceneViewCount;
        Check(ok, "scene TH applies, uploads and adds the scene passes of two views");
        for (uint32 index = 0; ok && index < TranslucentHoldoutSceneViewCount; ++index) {
            const render::GraphTexture texture = outputs[index].sceneColor;
            auto handle = texture.IsNull()
                              ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                              : graph.ExportTexture(texture);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        Check(ok, "scene TH outputs export");
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene TH graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the scene TH frame");
    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported[0], bytes, out.colors[0]) &&
                      ReadExported(device, handles, exported[1], bytes, out.colors[1]);
        Check(out.present, "scene TH outputs read back");
    }

    for (const render::RenderHandle handle : exported) {
        RetireHandle(device, handles, handle, removals);
    }

    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 LS(광선 축 — 40.5g절 LS1b)다: 해를 가리는 상자 하나와 균일 안개를 Forward+ view 하나로
// 그리고 장면 색과 렌더러의 광선 축 값을 읽는다. mode가 가림·bloom·덮어쓰기·설정·보기 모드를
// 정한다.
constexpr render::RenderSceneId LightShaftSceneId{25, 1, 0};

void RunLightShaftScene(graphics::Device& device, Allocator& allocator,
                        render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                        render::ShaderSet& projectShaders,
                        const render::SharedConstantSlotTable& slots, LoadedContent& content,
                        const MaterialMesh& cube, LightShaftSceneMode mode,
                        Array<render::RenderHandle>& removals,
                        LightShaftSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.lightShaft.enabled = mode != LightShaftSceneMode::QualityOff;
    desc.lightShaft.allowTemporalAntiAliasing = mode != LightShaftSceneMode::TemporalOff;
    const bool temporal = LightShaftSceneTemporal(mode);
    const uint32 frames = temporal ? LightShaftSceneTemporalFrames : 1u;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene LS renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterial = MaterialIdOf(TestMaterial::LitConstant);
    const double boxScale = LightShaftSceneBoxHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Scale(Vec3d(boxScale, boxScale, boxScale)) *
                                 Mat4d::Translation(LightShaftSceneBoxCenter);
    instance.desc.actorWorldPosition = LightShaftSceneBoxCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                       LightShaftSceneSun(mode)};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.post.antiAliasing =
        temporal ? render::AntiAliasingMethod::TemporalAA : render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    if (mode == LightShaftSceneMode::Unlit) {
        view.viewMode = render::RenderViewMode::Unlit;
    }

    render::RendererFramePacket packet;
    packet.scene = LightShaftSceneId;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
    packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
    // 지역 안개 run(44.5f절 VC6c1 리뷰 반영)은 height fog 없이 비주입 지역 안개 볼륨 하나를 둔다.
    const render::RenderLocalFogVolumeAdd localFog{render::RenderLocalFogVolumeId{SlotHandle{0, 1}},
                                                   LightShaftSceneLocalFogVolume()};
    if (LightShaftSceneLocalFog(mode)) {
        packet.changes.localFogVolumeAdds =
            Span<const render::RenderLocalFogVolumeAdd>(&localFog, 1);
    } else {
        packet.changes.fogChanged = true;
        packet.changes.fog = LightShaftSceneFog();
    }

    bool ok = true;
    render::RenderHandle exported;
    Array<render::RenderHandle> frameRetired(allocator);
    for (uint32 frameIndex = 0; ok && frameIndex < frames; ++frameIndex) {
        const uint64 frame = FirstFrame + frameIndex;
        const bool last = frameIndex + 1 == frames;
        // 첫 프레임과 cut run의 둘째 프레임은 cut이다(40.5h절 LS1c — history를 버린다).
        view.frameIndex = frameIndex;
        view.cut = frameIndex == 0 || (mode == LightShaftSceneMode::TemporalCut && frameIndex == 1);
        render::RendererFramePacket framePacket = packet;
        if (frameIndex > 0) {
            framePacket.changes = render::SceneChangeList{};
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(framePacket, frame).IsOk() &&
                 gpu.UploadScene(device, handles, LightShaftSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, LightShaftSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
            Check(ok, "scene LS applies, uploads and adds the scene passes");
            out.histories[frameIndex] = gpu.LastFrameLightShaftHistories();
            if (ok && last) {
                const render::RenderViewResult& result = renderer.Views()[0];
                out.view = result.view;
                out.occlusion = result.lightShaftOcclusion;
                out.blurPasses = result.lightShaftBlurPasses;
                out.firstPassDistance = result.lightShaftFirstPassDistance;
                ok = out.blooms.TryAppend(result.lightShaftBlooms.View()).IsOk();
                auto handle = graph.ExportTexture(outputs[0].sceneColor);
                ok = ok && handle.IsOk();
                exported = handle ? handle.Value() : render::RenderHandle{};
                Check(ok, "scene LS output exports");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene LS graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene LS frame");
    }

    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported, bytes, out.color);
        Check(out.present, "scene LS output reads back");
    }

    RetireHandle(device, handles, exported, removals);
    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 VV(볼륨 머티리얼 voxel화 — 40.5i절 VF5)다: 볼륨 안개 위 Volume 상수 머티리얼 상자 하나를
// Forward+ view 하나로 그리고 장면 색과 안개 view 값을 읽는다. mode가 상자 유무·숨김을 정한다.
constexpr render::RenderSceneId VolumeMaterialSceneId{26, 1, 0};

void RunVolumeMaterialScene(graphics::Device& device, Allocator& allocator,
                            render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                            render::ShaderSet& projectShaders,
                            const render::SharedConstantSlotTable& slots, LoadedContent& content,
                            const MaterialMesh& cube, VolumeMaterialSceneMode mode,
                            Array<render::RenderHandle>& removals,
                            VolumeMaterialSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.volumetricFog.temporalReprojection = false;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene VV renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId volumeMaterial = MaterialIdOf(TestMaterial::VolumeConstant);
    const double boxScale = VolumeMaterialSceneBoxHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Scale(Vec3d(boxScale, boxScale, boxScale)) *
                                 Mat4d::Translation(VolumeMaterialSceneBoxCenter);
    instance.desc.actorWorldPosition = VolumeMaterialSceneBoxCenter;
    instance.desc.flags =
        mode == VolumeMaterialSceneMode::HiddenBox ? 0u : render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&volumeMaterial, 1);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                       VolumeMaterialSceneSun()};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    render::RendererFramePacket packet;
    packet.scene = VolumeMaterialSceneId;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
    if (mode != VolumeMaterialSceneMode::NoBox) {
        packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
    }

    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
    packet.changes.fogChanged = true;
    packet.changes.fog = VolumeMaterialSceneFog();
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool;
    graphDesc.arena = &arena;
    graphDesc.frame = FirstFrame;
    Array<render::RenderHandle> frameRetired(allocator);
    render::RenderHandle exported;
    bool ok = true;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, FirstFrame).IsOk() &&
             gpu.UploadScene(device, handles, VolumeMaterialSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, VolumeMaterialSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
        Check(ok, "scene VV applies, uploads and adds the scene passes");
        if (ok) {
            const render::RenderViewResult& result = renderer.Views()[0];
            out.view = result.view;
            out.fogConstants = result.fogConstants;
            out.volumetricFog = result.volumetricFog;
            auto handle = graph.ExportTexture(outputs[0].sceneColor);
            ok = handle.IsOk();
            exported = handle ? handle.Value() : render::RenderHandle{};
            Check(ok, "scene VV output exports");
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene VV graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the scene VV frame");
    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported, bytes, out.color);
        Check(out.present, "scene VV output reads back");
    }

    RetireHandle(device, handles, exported, removals);
    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 HV(이종 볼륨 — 47.5b절 HV2)다: Volume 상수 머티리얼 이종 볼륨 하나를 view 하나로 그리고 장면
// 색을 읽는다. mode가 볼륨 유무·show flag·경로·숨김을 정한다.
constexpr render::RenderSceneId HeterogeneousVolumeSceneId{30, 1, 0};

void RunHeterogeneousVolumeScene(
    graphics::Device& device, Allocator& allocator, render::RenderHandleTable& handles,
    render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
    const render::SharedConstantSlotTable& slots, LoadedContent& content, const MaterialMesh& cube,
    HeterogeneousVolumeSceneMode mode, Array<render::RenderHandle>& removals,
    HeterogeneousVolumeSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    // 조명 캐시 방식(47.5c절 HV3 — Cinematic에서 run마다)이다. jitter·CLOD는 끈다(47.5d절 HV5 —
    // CPU 참조와 같은 step), 축소 run은 배율 2(업샘플 bilinear·필터 Gaussian 3×3 — 기본값)다.
    desc.heterogeneousVolume.lightingCacheMode = HeterogeneousVolumeSceneCacheMode(mode);
    desc.heterogeneousVolume.jitter = false;
    desc.heterogeneousVolume.continuousLod = false;
    if (mode == HeterogeneousVolumeSceneMode::Downsampled) {
        desc.heterogeneousVolume.downsampleFactor = 2.0f;
        desc.heterogeneousVolume.upsampleMode = 2;
        desc.heterogeneousVolume.filterMode = 2;
    }

    // 그림자 run(47.5e절 HV6a)은 Beer 그림자 맵을 켠다(끔 run은 같은 장면의 기준). AVSM run
    // 둘(47.5e절 HV6b)은 방식 0이고, 자기 그림자 run은 조명 캐시가 AVSM 맵을 표본한다.
    desc.heterogeneousVolume.shadows = mode == HeterogeneousVolumeSceneMode::Shadow ||
                                       mode == HeterogeneousVolumeSceneMode::ShadowAvsm ||
                                       mode == HeterogeneousVolumeSceneMode::SelfShadowAvsm ||
                                       mode == HeterogeneousVolumeSceneMode::VoxelGridShadow;
    if (mode == HeterogeneousVolumeSceneMode::ShadowAvsm ||
        mode == HeterogeneousVolumeSceneMode::SelfShadowAvsm) {
        desc.heterogeneousVolume.shadowType = 0;
    }

    desc.heterogeneousVolume.lightingCacheUseAvsm =
        mode == HeterogeneousVolumeSceneMode::SelfShadowAvsm;
    // 반투명 합성(47.5e절 HV6c1 — Beer 카메라 맵, composition 0이라 반투명 앞 합성)과 AVSM 카메라
    // 맵·겹친 볼륨(HV6c2 — 종류 0)이다.
    const bool avsmCamera = mode == HeterogeneousVolumeSceneMode::TranslucentFrontAvsm ||
                            mode == HeterogeneousVolumeSceneMode::OverlappingVolumes ||
                            mode == HeterogeneousVolumeSceneMode::VoxelGridCameraMap;
    desc.heterogeneousVolume.translucencyComposite =
        mode == HeterogeneousVolumeSceneMode::TranslucentFrontComposite || avsmCamera;
    desc.heterogeneousVolume.translucencyType = avsmCamera ? 0 : 1;
    desc.heterogeneousVolume.supportOverlappingVolumes =
        mode == HeterogeneousVolumeSceneMode::OverlappingVolumes;
    // preshading run(47.5f절 HV7a — 기본 형식과 R16Float)이다. CLOD를 껐으니 굽기 해상도는 볼륨
    // 해상도다.
    desc.heterogeneousVolume.preshading = mode == HeterogeneousVolumeSceneMode::Preshading ||
                                          mode == HeterogeneousVolumeSceneMode::PreshadingR16;
    if (mode == HeterogeneousVolumeSceneMode::PreshadingR16) {
        desc.heterogeneousVolume.preshadingPixelFormat = 0;
    }

    // voxel 격자 run(47.5f절 HV7b1)은 격자 pipeline이다(그림자 run은 종류 1 그대로 — 격자 맵은
    // 늘 AVSM).
    if (mode == HeterogeneousVolumeSceneMode::VoxelGridShadow ||
        mode == HeterogeneousVolumeSceneMode::VoxelGridCameraMap) {
        desc.heterogeneousVolume.shadowPipeline = 1;
    }

    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene HV renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderHeterogeneousVolumeAdd volume{
        render::RenderHeterogeneousVolumeId{SlotHandle{0, 1}},
        HeterogeneousVolumeSceneVolume(MaterialIdOf(TestMaterial::VolumeConstant),
                                       mode != HeterogeneousVolumeSceneMode::Hidden, mode)};
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                       HeterogeneousVolumeSceneSun(mode)};
    // 그림자 run의 바닥(DefaultLit 상자 — 그림자를 드리우지 않는다)이다.
    const render::RenderMeshAdd floorMesh{render::RenderMeshId{SlotHandle{0, 1}},
                                          MeshDescOf(cube, false)};
    const render::RenderMaterialId floorMaterial = MaterialIdOf(TestMaterial::LitOccluded);
    render::RenderInstanceAdd floor;
    floor.id = render::RenderInstanceId{SlotHandle{0, 1}};
    floor.desc.mesh = floorMesh.id;
    floor.desc.localToWorld =
        Mat4d::Scale(HeterogeneousVolumeSceneFloorHalf * (1.0 / SimpleSceneCubeHalf)) *
        Mat4d::Translation(HeterogeneousVolumeSceneFloorCenter);
    floor.desc.actorWorldPosition = HeterogeneousVolumeSceneFloorCenter;
    floor.desc.flags = render::RenderInstanceVisible;
    floor.desc.sectionMaterials = Span<const render::RenderMaterialId>(&floorMaterial, 1);
    // 반투명 run의 볼륨 앞 판(Unlit 반투명 상자)이다.
    const render::RenderMaterialId planeMaterial =
        MaterialIdOf(TestMaterial::TranslucentCloudFogging);
    render::RenderInstanceAdd plane;
    plane.id = render::RenderInstanceId{SlotHandle{0, 1}};
    plane.desc.mesh = floorMesh.id;
    plane.desc.localToWorld =
        Mat4d::Scale(HeterogeneousVolumeScenePlaneHalf * (1.0 / SimpleSceneCubeHalf)) *
        Mat4d::Translation(HeterogeneousVolumeScenePlaneCenter);
    plane.desc.actorWorldPosition = HeterogeneousVolumeScenePlaneCenter;
    plane.desc.flags = render::RenderInstanceVisible;
    plane.desc.sectionMaterials = Span<const render::RenderMaterialId>(&planeMaterial, 1);
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.renderPath = mode == HeterogeneousVolumeSceneMode::ForwardPlus
                          ? render::RenderPath::ForwardPlus
                          : render::RenderPath::Deferred;
    view.heterogeneousVolumes = mode != HeterogeneousVolumeSceneMode::ShowFlagOff;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    render::RendererFramePacket packet;
    packet.scene = HeterogeneousVolumeSceneId;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    if (mode != HeterogeneousVolumeSceneMode::NoVolume) {
        packet.changes.heterogeneousVolumeAdds =
            Span<const render::RenderHeterogeneousVolumeAdd>(&volume, 1);
    }

    if (HeterogeneousVolumeSceneShadowRun(mode)) {
        packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&floorMesh, 1);
        packet.changes.adds = Span<const render::RenderInstanceAdd>(&floor, 1);
    } else if (HeterogeneousVolumeSceneTranslucentRun(mode)) {
        packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&floorMesh, 1);
        packet.changes.adds = Span<const render::RenderInstanceAdd>(&plane, 1);
    }

    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool;
    graphDesc.arena = &arena;
    graphDesc.frame = FirstFrame;
    Array<render::RenderHandle> frameRetired(allocator);
    render::RenderHandle exported;
    bool ok = true;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, FirstFrame).IsOk() &&
             gpu.UploadScene(device, handles, HeterogeneousVolumeSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, HeterogeneousVolumeSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
        Check(ok, "scene HV applies, uploads and adds the scene passes");
        if (ok) {
            out.view = renderer.Views()[0].view;
            auto handle = graph.ExportTexture(outputs[0].sceneColor);
            ok = handle.IsOk();
            exported = handle ? handle.Value() : render::RenderHandle{};
            Check(ok, "scene HV output exports");
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene HV graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the scene HV frame");
    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported, bytes, out.color);
        Check(out.present, "scene HV output reads back");
    }

    RetireHandle(device, handles, exported, removals);
    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 CL(볼륨 구름 — 44.5b절 VC2)이다: 위를 보는 카메라로 구름 층과 가림 상자를 Forward+ view
// 하나로 그리고 장면 색과 추적 결과 둘을 읽는다. mode가 구름 유무를 정한다.
constexpr render::RenderSceneId VolumetricCloudSceneId{27, 1, 0};

void RunVolumetricCloudScene(graphics::Device& device, Allocator& allocator,
                             render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                             render::ShaderSet& projectShaders,
                             const render::SharedConstantSlotTable& slots, LoadedContent& content,
                             const MaterialMesh& cube, VolumetricCloudSceneMode mode,
                             Array<render::RenderHandle>& removals,
                             VolumetricCloudSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    const render::VolumetricCloudRenderTarget target = render::VolumetricCloudRenderTargetOf(
        IntVec2(), out.size, VolumetricCloudSceneRenderTargetMode(mode), 0u,
        render::VolumetricRenderTargetDefaultScale);
    out.traceSize = target.traceSize;
    out.reconstructSize = target.reconstructSize;
    out.firstFrame = FirstFrame;
    out.mode = mode;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.volumetricCloud.renderTargetMode = VolumetricCloudSceneRenderTargetMode(mode);
    desc.volumetricCloud.shadowMapTemporalNewFrameWeight = VolumetricCloudSceneShadowWeight(mode);
    // 맵을 만들지 않는 run 하나는 CVar render.volumetric_cloud.shadow_map을 끈다(44.5d절).
    desc.volumetricCloud.shadowMap = mode != VolumetricCloudSceneMode::CloudShadowDisabled;
    // sky AO run 하나는 CVar render.volumetric_cloud.sky_ao를 끈다(44.5e절 VC5b).
    desc.volumetricCloud.skyAo = mode != VolumetricCloudSceneMode::CloudSkyAoDisabled;
    // 공중 원근 끔 run은 CVar render.volumetric_cloud.enable_aerial_perspective_sampling을
    // 끈다(44.5f절 VC6a).
    desc.volumetricCloud.aerialPerspectiveSampling = !VolumetricCloudSceneAerialDisabled(mode);
    // 고품질 공중 원근 run(44.5f절 VC6h1)은 CVar
    // render.volumetric_cloud.high_quality_aerial_perspective를 켠다.
    desc.volumetricCloud.highQualityAerialPerspective = VolumetricCloudSceneHighQuality(mode);
    // 빈 공간 run(44.5h절 VC7a)은 CVar render.volumetric_cloud.empty_space_skipping을 켠다.
    desc.volumetricCloud.emptySpaceSkipping = VolumetricCloudSceneEmptySpace(mode);
    // local 광원 켬 run(44.5h절 VC7b)은 CVar render.volumetric_cloud.enable_local_lights_sampling을
    // 켠다.
    desc.volumetricCloud.localLightsSampling = mode == VolumetricCloudSceneMode::CloudLocalLight;
    // PS 강제 run(44.5g절 VC8a)은 CVar render.volumetric_cloud.disable_compute를 켠다.
    desc.volumetricCloud.disableCompute = mode == VolumetricCloudSceneMode::CloudPixelShader ||
                                          mode == VolumetricCloudSceneMode::CloudOrthoPixelShader;
    // 반투명 위 구름 soft run(44.5f절 VC6h2)은 CVar
    // render.volumetric_cloud.soft_blending_distance_on_translucent를 1e5 km로 둔다.
    if (mode == VolumetricCloudSceneMode::CloudOnTranslucentSoft) {
        desc.volumetricCloud.softBlendingDistanceOnTranslucentKm =
            VolumetricCloudOnTranslucentSoftKm;
    }
    // 늦은 안개의 반투명 위 구름 run(44.5f절 VC6h3)은 CVar
    // render.volumetric_cloud.apply_fog_late.cloud_on_translucent를 켠다.
    const bool cloudOnTranslucentFog = mode == VolumetricCloudSceneMode::CloudOnTranslucentFogLate;
    desc.volumetricCloud.applyFogLateCloudOnTranslucent = cloudOnTranslucentFog;
    // 구름 holdout run(44.5f절 VC6i)은 holdout run만 렌더러 primitive alpha holdout 지원을 켠다.
    desc.supportPrimitiveAlphaHoldout = VolumetricCloudSceneHoldout(mode);
    // 안개 run(44.5f절 VC6b)은 CVar render.volumetric_cloud.apply_fog_late·apply_fog_on_all_pixel을
    // run마다 고른다.
    desc.volumetricCloud.applyFogLate = mode != VolumetricCloudSceneMode::CloudFogInTrace;
    desc.volumetricCloud.applyFogOnAllPixel = mode == VolumetricCloudSceneMode::CloudFogAllPixel;
    // 실시간 capture run(44.5f절 VC6d1)은 먼 sky light 표본을 끈다(구름이 직전 capture SH를 읽지
    // 않아 CPU 층 참조·프레임 사이 대조가 그대로 맞는다).
    const bool realTimeCapture = VolumetricCloudSceneRealTimeCapture(mode);
    // 표본마다 대기 투과율 run(44.5f절 VC6f)도 끈다(대기 하늘빛을 빼 CPU 참조가 해 몫만 본다).
    desc.volumetricCloud.distantSkyLightSampling =
        !realTimeCapture && mode != VolumetricCloudSceneMode::CloudPerSample;
    // 실시간 capture 불투명 그림자 run(44.5f절 VC6d3)은 CVar
    // render.sky_light.real_time_capture.shadow_from_opaque를 켠다.
    desc.volumetricCloud.skyCaptureShadowFromOpaque =
        mode == VolumetricCloudSceneMode::CloudOpaqueShadowRealTime;
    // 볼륨 안개는 CPU 열 참조가 그대로 맞게 jitter·history·장면 깊이 컬링 없이 그린다.
    desc.volumetricFog.temporalReprojection = false;
    desc.volumetricFog.conservativeDepth = false;
    desc.localFogVolume.renderIntoVolumetricFog = VolumetricCloudSceneLocalFogInto(mode);
    desc.localFogVolume.maxDensityIntoVolumetricFog = VolumetricCloudSceneLocalFogMaxDensity;
    // 불투명 그림자를 끄는 run은 CVar
    // render.volumetric_cloud.shadow.sample_atmospheric_light_shadowmap을 끈다(44.5d절 VC4b2).
    desc.volumetricCloud.sampleAtmosphericLightShadowmap =
        mode != VolumetricCloudSceneMode::CloudOpaqueShadowDisabled;
    // 정점 run(44.5d절 VC4b3b)은 BootCVar render.support_cloud_shadow_on_forward_lit_translucent·
    // render.water.single_layer_water.support_cloud_shadow 값을 run마다 고른다.
    desc.volumetricCloud.cloudShadowOnForwardLitTranslucent =
        VolumetricCloudSceneTranslucentFlag(mode);
    desc.volumetricCloud.cloudShadowOnSingleLayerWater = VolumetricCloudSceneWaterFlag(mode);
    // capture run(44.5f절 VC6c2)의 반사 capture cube 크기다.
    desc.reflectionCaptureResolution = VolumetricCloudCaptureResolution;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    // MSAA run(44.5f절 VC6g)은 MSAA 4×다(Forward+ — 장면 CL은 Deferred가 아니다).
    gpuDesc.msaaSampleCount = VolumetricCloudSceneSampleCount(mode);
    // capture run(44.5f절 VC6c2)은 필터 전 face 장면 색 cube를 시험 readback으로 받는다(개정 453
    // — 시험 호스트만 켠다).
    gpuDesc.exportCaptureFaces = true;
    // sky light capture run(44.5d절 VC4b5b)은 매 프레임 여섯 면을 모두 찍는다(시간 분할 끔).
    const bool skyCapture = VolumetricCloudSceneSkyCapture(mode);
    if (skyCapture) {
        gpuDesc.skyLightTimeSlice.enabled = false;
    }

    // 실시간 capture run(44.5f절 VC6d1)은 시간 분할 run만 시간 분할한다.
    if (realTimeCapture) {
        gpuDesc.skyLightTimeSlice.enabled =
            mode == VolumetricCloudSceneMode::CloudSkyRealTimeSliced;
    }

    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene CL renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    // 표면 run(44.5d절 VC4b3)은 가림 상자 대신 DefaultLit 바닥(M_LitOccluded)이고, 정점
    // run(VC4b3b)은 반투명 DefaultLit 판(M_TranslucentContactOff) 또는 물 판(M_Water)이다.
    const bool surface = VolumetricCloudSceneSurface(mode);
    const bool vertex = VolumetricCloudSceneVertex(mode);
    // 대기 run(44.5d절 VC4b5)은 물체 없이 장면 E 대기만 그린다(모든 픽셀이 하늘).
    const bool sky = VolumetricCloudSceneSky(mode);
    // 대기를 두는 run이다: 대기 run과 공중 원근 run(44.5f절 VC6a — 구름은 주 pass에 그린다), 실시간
    // capture 대기 run(44.5f절 VC6d2)이다.
    const bool atmosphere =
        sky || VolumetricCloudSceneAerial(mode) || VolumetricCloudSceneRealTimeAtmosphere(mode);
    TestMaterial boxTestMaterial =
        surface ? TestMaterial::LitOccluded : TestMaterial::UnlitConstant;
    if (vertex) {
        boxTestMaterial = VolumetricCloudSceneVertexWater(mode)
                              ? TestMaterial::Water
                              : TestMaterial::TranslucentContactOff;
    }

    // 물 위 구름 run(44.5f절 VC6j)은 가림 상자가 물 상자다.
    if (VolumetricCloudSceneWater(mode)) {
        boxTestMaterial = TestMaterial::Water;
    }

    // 반투명 위 구름 run(44.5f절 VC6h2)은 가림 상자 대신 구름 층 위 반투명 판이다.
    const bool cloudOnTranslucent = VolumetricCloudSceneOnTranslucent(mode);
    if (cloudOnTranslucent) {
        boxTestMaterial = TestMaterial::TranslucentCloudFogging;
    }

    const render::RenderMaterialId boxMaterial = MaterialIdOf(boxTestMaterial);
    const double boxScale = VolumetricCloudSceneBoxHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Scale(Vec3d(boxScale, boxScale, boxScale)) *
                                 Mat4d::Translation(VolumetricCloudSceneBoxCenter);
    instance.desc.actorWorldPosition = VolumetricCloudSceneBoxCenter;
    if (surface) {
        const Vec3d half = vertex ? VolumetricCloudScenePlateHalf : VolumetricCloudSceneFloorHalf;
        instance.desc.localToWorld = Mat4d::Scale(half * (1.0 / SimpleSceneCubeHalf)) *
                                     Mat4d::Translation(VolumetricCloudSceneFloorCenter);
        instance.desc.actorWorldPosition = VolumetricCloudSceneFloorCenter;
    }

    if (cloudOnTranslucent) {
        instance.desc.localToWorld =
            Mat4d::Scale(VolumetricCloudSceneCloudPlateHalf * (1.0 / SimpleSceneCubeHalf)) *
            Mat4d::Translation(VolumetricCloudSceneCloudPlateCenter);
        instance.desc.actorWorldPosition = VolumetricCloudSceneCloudPlateCenter;
    }

    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    // 불투명 그림자 run(44.5d절 VC4b2)은 층 위에 그림자를 드리우는 상자를 더 둔다.
    const double casterScale = VolumetricCloudSceneCasterHalf / SimpleSceneCubeHalf;
    render::RenderInstanceAdd instances[2] = {instance, instance};
    instances[1].id = render::RenderInstanceId{SlotHandle{1, 1}};
    instances[1].desc.localToWorld = Mat4d::Scale(Vec3d(casterScale, casterScale, casterScale)) *
                                     Mat4d::Translation(VolumetricCloudSceneCasterCenter);
    instances[1].desc.actorWorldPosition = VolumetricCloudSceneCasterCenter;
    instances[1].desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    usize instanceCount = VolumetricCloudSceneOpaqueCaster(mode) ? 2 : 1;
    instanceCount = atmosphere ? 0 : instanceCount;
    // local 광원 run(44.5h절 VC7b)은 층 아래 point light를 더한다.
    render::RenderLightDesc localLight;
    localLight.kind = render::RenderLightKind::Point;
    localLight.position = VolumetricCloudLocalLightPosition;
    localLight.color = Vec3d(VolumetricCloudLocalLightLevel, VolumetricCloudLocalLightLevel,
                             VolumetricCloudLocalLightLevel);
    localLight.attenuationRadius = VolumetricCloudLocalLightRadius;
    localLight.cosOuterCone = render::RenderPointLightCosOuterCone;
    localLight.invCosConeDifference = render::RenderPointLightInvCosConeDifference;
    localLight.volumetricScatteringIntensity = 1.0f;
    const render::RenderLightAdd lights[] = {
        {render::RenderLightId{SlotHandle{0, 1}}, VolumetricCloudSceneSun(mode)},
        {render::RenderLightId{SlotHandle{1, 1}}, localLight}};
    const usize lightCount = VolumetricCloudSceneLocalLight(mode) ? 2 : 1;
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = VolumetricCloudSceneCamera(mode);
    view.cameraRotation = VolumetricCloudSceneRotation(mode);
    view.renderPath = VolumetricCloudSceneDeferred(mode) ? render::RenderPath::Deferred
                                                         : render::RenderPath::ForwardPlus;
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    // 구름 holdout run(44.5f절 VC6i)은 출력 알파 전파를 run마다 고른다.
    view.post.propagateAlpha = VolumetricCloudScenePropagate(mode);
    // 직교 run(44.5f절 VC6e — MSAA 판 VC6g 포함)이다.
    const bool orthographic = VolumetricCloudSceneOrtho(mode);
    if (orthographic) {
        view.projection = render::ViewProjection::Orthographic;
        view.orthoWidth = VolumetricCloudOrthoWidth;
    }

    render::RendererFramePacket packet;
    packet.scene = VolumetricCloudSceneId;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds =
        Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
    packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
    packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
    packet.changes.adds = Span<const render::RenderInstanceAdd>(instances, instanceCount);
    packet.changes.lightAdds = Span<const render::RenderLightAdd>(lights, lightCount);
    const bool withCloud = !VolumetricCloudSceneWithoutCloud(mode);
    // 안개 run(44.5f절 VC6b)이다.
    if (VolumetricCloudSceneFog(mode)) {
        packet.changes.fogChanged = true;
        packet.changes.fog = VolumetricCloudSceneFogDesc(mode);
    }

    const render::RenderLocalFogVolumeAdd localFog{render::RenderLocalFogVolumeId{SlotHandle{0, 1}},
                                                   VolumetricCloudSceneLocalFogDesc()};
    if (VolumetricCloudSceneLocalFog(mode)) {
        packet.changes.localFogVolumeAdds =
            Span<const render::RenderLocalFogVolumeAdd>(&localFog, 1);
    }

    // capture run(44.5f절 VC6c2)은 원점에 반사 capture를 둔다(첫 프레임에 찍는다). 비실시간 sky
    // light capture run은 sky light를 구름과 함께 첫 프레임에 넣는다(그때 장면을 찍는다).
    render::RenderReflectionCaptureAdd captureAdd;
    captureAdd.id = render::RenderReflectionCaptureId{SlotHandle{0, 1}};
    captureAdd.desc.influenceRadius = VolumetricCloudCaptureInfluenceRadius;
    // capture 표면 run(44.5f절 VC6d1)은 표면 카메라 위치에서 바닥을 찍는다.
    if (VolumetricCloudSceneSurface(mode)) {
        captureAdd.desc.position = VolumetricCloudSceneSurfaceCamera;
    }
    if (VolumetricCloudSceneCapture(mode)) {
        packet.changes.reflectionCaptureAdds =
            Span<const render::RenderReflectionCaptureAdd>(&captureAdd, 1);
    }

    if (VolumetricCloudSceneCapturedSky(mode) || realTimeCapture) {
        packet.changes.skyLightChanged = true;
        packet.changes.skyLight = VolumetricCloudSceneSkyLight(mode);
    }

    if (withCloud) {
        packet.changes.volumetricCloudChanged = true;
        packet.changes.volumetricCloud = VolumetricCloudSceneCloud();
        // 공중 원근 분리 run(44.5f절 VC6a2)은 Mie·Rayleigh 시작·fade 거리를 둔다.
        if (mode == VolumetricCloudSceneMode::CloudAerialSeparated) {
            ApplyVolumetricCloudAerialSeparated(packet.changes.volumetricCloud);
        }
        // 장면 CL·맵 없는 CS run은 ray march 머티리얼, 맵을 만들거나 읽는 CS run은 노드 없는
        // 머티리얼(경계 run은 반공간)이다(44.5d절 VC4b).
        TestMaterial cloudMaterial = TestMaterial::VolumeConstant;
        if (mode == VolumetricCloudSceneMode::CloudEmptySpaceFull) {
            // 빈 공간 run(44.5h절 VC7a)은 출력 노드 머티리얼이다(매질은 ray march 머티리얼과 같다).
            cloudMaterial = TestMaterial::VolumeEmptySpaceFull;
        } else if (mode == VolumetricCloudSceneMode::CloudEmptySpaceNone) {
            cloudMaterial = TestMaterial::VolumeEmptySpaceNone;
        } else if (mode == VolumetricCloudSceneMode::CloudGround) {
            // 지면 run(44.5f절 VC6f)은 지면 기여 머티리얼이다.
            cloudMaterial = TestMaterial::VolumeGroundContribution;
        } else if (VolumetricCloudSceneRayMarchShadow(mode)) {
            cloudMaterial = TestMaterial::VolumeConstantRayMarch;
        } else if (mode == VolumetricCloudSceneMode::CloudShadowBoundary || surface || sky) {
            cloudMaterial = TestMaterial::VolumeHalfSpace;
        }

        packet.changes.volumetricCloud.material = MaterialIdOf(cloudMaterial);
        // 실시간 capture 표시 끔 run(44.5f절 VC6d1)이다.
        packet.changes.volumetricCloud.visibleInRealTimeSkyCaptures =
            mode != VolumetricCloudSceneMode::CloudSkyRealTimeHidden;
        // 대기 run은 구름을 그리지 않고 맵만 만든다(Renderer.cpp volumetricCloudShadowWanted는 주
        // pass 그리기와 따로 본다).
        packet.changes.volumetricCloud.renderInMainPass =
            !sky && mode != VolumetricCloudSceneMode::CloudCaptureHidden;
        // 표본마다 대기 투과율 run(44.5f절 VC6f)이다.
        packet.changes.volumetricCloud.usePerSampleAtmosphericLightTransmittance =
            mode == VolumetricCloudSceneMode::CloudPerSample;
        // 구름 holdout run(44.5f절 VC6i)이다.
        packet.changes.volumetricCloud.holdout = VolumetricCloudSceneHoldout(mode);
    }

    if (atmosphere) {
        packet.changes.skyAtmosphereChanged = true;
        packet.changes.skyAtmosphere = SceneEAtmosphere();
        if (mode == VolumetricCloudSceneMode::CloudAerialStart) {
            packet.changes.skyAtmosphere.aerialPerspectiveStartDepthKm =
                VolumetricCloudAerialStartKm;
        }

        // 공중 원근 숨김 run(44.5f절)은 대기를 주 pass에 그리지 않는다.
        if (mode == VolumetricCloudSceneMode::CloudAerialHidden) {
            packet.changes.skyAtmosphere.renderInMainPass = false;
        }

        out.skyAtmosphere = packet.changes.skyAtmosphere;
    }

    // sky light capture run(44.5d절 VC4b5b)은 sky light를 첫 프레임에, 구름을 둘째 프레임에 넣는다.
    render::SceneChangeList cloudChanges;
    if (skyCapture) {
        packet.changes.skyLightChanged = true;
        packet.changes.skyLight = VolumetricCloudSceneSkyLight(mode);
        cloudChanges.volumetricCloudChanged = packet.changes.volumetricCloudChanged;
        cloudChanges.volumetricCloud = packet.changes.volumetricCloud;
        packet.changes.volumetricCloudChanged = false;
    }

    // 1/2 추적 run은 프레임마다 렌더러가 export한 맵 공간 오프셋을 기록하고 그 프레임의 최종 맵이
    // 추적 맵의 CPU 복제·2×2 축소인지 본다(44.5d절 — 오프셋이 프레임마다 돈다).
    const auto readShadowFrame = [&](uint32 frameIndex) noexcept {
        const render::RendererGpu::VolumetricCloudShadowHandles shadow =
            gpu.LatestVolumetricCloudShadow(VolumetricCloudSceneId, view.id, 0);
        Array<uint8> traced(allocator);
        Array<uint8> map(allocator);
        const bool read =
            !shadow.traced.IsNull() && !shadow.map.IsNull() &&
            ReadExported(device, handles, shadow.traced,
                         static_cast<usize>(shadow.tracedSize.x) * shadow.tracedSize.y * 8,
                         traced) &&
            ReadExported(device, handles, shadow.map,
                         static_cast<usize>(shadow.mapSize.x) * shadow.mapSize.y * 8, map);
        Check(read, "scene CS half tracing frame cloud shadow maps read back");
        out.shadowFrameOffsets[frameIndex] = shadow.space.tracingOffset;
        out.shadowFrameFiltered[frameIndex] =
            read && VolumetricCloudShadowSceneFilteredMatches(traced, shadow.tracedSize, map,
                                                              shadow.mapSize, shadow.space);
        ++out.shadowFrameCount;
    };

    const uint32 frames = VolumetricCloudSceneFrames(mode);
    Array<render::RenderHandle> frameRetired(allocator);
    // 장면 색, 구름 추적 둘, 대기 run의 sky view LUT·AP 볼륨, 분리 run의 분리 AP 볼륨이다.
    render::RenderHandle exported[7] = {};
    const bool separatedAerial = mode == VolumetricCloudSceneMode::CloudAerialSeparated;
    bool ok = true;
    bool cloudExported = false;
    for (uint32 frameIndex = 0; ok && frameIndex < frames; ++frameIndex) {
        const uint64 frame = FirstFrame + frameIndex;
        const bool last = frameIndex + 1 == frames;
        // 첫 프레임은 cut이다(history 없음 — 44.5c절).
        view.frameIndex = frameIndex;
        view.cut = frameIndex == 0;
        render::RendererFramePacket framePacket = packet;
        if (frameIndex > 0) {
            framePacket.changes =
                skyCapture && frameIndex == 1 ? cloudChanges : render::SceneChangeList{};
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(framePacket, frame).IsOk() &&
             gpu.UploadScene(device, handles, VolumetricCloudSceneId).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, VolumetricCloudSceneId, outputs,
                                frameRetired)
                 .IsOk() &&
             outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
        Check(ok, "scene CL applies, uploads and adds the scene passes");
        if (ok) {
            cloudExported = !outputs[0].volumetricCloudColor.IsNull() &&
                            !outputs[0].volumetricCloudDepth.IsNull();
            // 직교 view(44.5f절 VC6e)는 직접 배치라 추적 텍스처가 없다.
            Check(cloudExported == (withCloud && !sky && !orthographic &&
                                    mode != VolumetricCloudSceneMode::CloudCaptureHidden),
                  "scene CL traces the volumetric cloud exactly when the main pass draws one");
        }

        if (ok && last) {
            out.sampleCount = outputs[0].sampleCount;
            out.view = renderer.Views()[0].view;
            out.skyView = renderer.Views()[0].skyAtmosphereView;
            out.cloudSettings = renderer.Views()[0].volumetricCloudSettings;
            out.volumetricFog = renderer.Views()[0].volumetricFog;
            out.fogConstants = renderer.Views()[0].fogConstants;
            const render::LocalFogVolumeView& localFogVolumes = renderer.Views()[0].localFogVolumes;
            out.localFogVolumes.globalStartDistance = localFogVolumes.globalStartDistance;
            out.localFogVolumes.intoVolumetricFog = localFogVolumes.intoVolumetricFog;
            out.localFogVolumes.maxDensityIntoVolumetricFog =
                localFogVolumes.maxDensityIntoVolumetricFog;
            out.localFogVolumes.volumetricFogEmissive = localFogVolumes.volumetricFogEmissive;
            out.localFogVolumeLighting = renderer.Views()[0].localFogVolumeLighting;
            Check(out.localFogVolumes.instances.TryAppend(localFogVolumes.instances.View()).IsOk(),
                  "scene CL copies its local fog volumes");
            out.lastFrame = frame;
            auto handle = graph.ExportTexture(outputs[0].sceneColor);
            ok = handle.IsOk();
            exported[0] = handle ? handle.Value() : render::RenderHandle{};
            Check(ok, "scene CL output exports");
            if (ok && cloudExported) {
                auto color = graph.ExportTexture(outputs[0].volumetricCloudColor);
                auto depth = graph.ExportTexture(outputs[0].volumetricCloudDepth);
                ok = color.IsOk() && depth.IsOk();
                exported[1] = color ? color.Value() : render::RenderHandle{};
                exported[2] = depth ? depth.Value() : render::RenderHandle{};
                Check(ok, "scene CL cloud tracing textures export");
            }

            // 안개 든 재구성 색(44.5f절 VC6h3)은 렌더러가 history로 export한 재구성 결과와 다른
            // 텍셀이라 따로 export한다(같은 텍스처를 묶었다면 export가 실패한다).
            if (ok && cloudOnTranslucentFog) {
                ok = !outputs[0].volumetricCloudOnTranslucentColor.IsNull();
                auto onTranslucent =
                    ok ? graph.ExportTexture(outputs[0].volumetricCloudOnTranslucentColor)
                       : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
                ok = onTranslucent.IsOk();
                exported[6] = onTranslucent ? onTranslucent.Value() : render::RenderHandle{};
                Check(ok, "scene CL exports the fogged clouds bound to translucency");
            }

            if (ok && atmosphere) {
                ok = !outputs[0].skyViewLut.IsNull() &&
                     !outputs[0].skyAerialPerspectiveVolume.IsNull();
                Check(ok, "scene CS sky run builds its sky view LUT and aerial perspective volume");
            }

            if (ok && atmosphere) {
                auto skyView = graph.ExportTexture(outputs[0].skyViewLut);
                auto aerial = graph.ExportTexture(outputs[0].skyAerialPerspectiveVolume);
                ok = skyView.IsOk() && aerial.IsOk();
                exported[3] = skyView ? skyView.Value() : render::RenderHandle{};
                exported[4] = aerial ? aerial.Value() : render::RenderHandle{};
                if (ok && separatedAerial) {
                    auto separated = graph.ExportTexture(outputs[0].skyAerialPerspectiveSeparated);
                    ok = separated.IsOk();
                    exported[5] = separated ? separated.Value() : render::RenderHandle{};
                }

                Check(ok,
                      "scene CS sky run exports its sky view LUT and aerial perspective volume");
            }
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the scene CL graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
        Check(device.WaitIdle().IsOk(), "the device finishes the scene CL frame");
        if (ok && mode == VolumetricCloudSceneMode::CloudShadowHalf) {
            readShadowFrame(frameIndex);
        }

        // sky light capture run: 첫 프레임(구름 없음)과 마지막 프레임의 convolved cube mip 0이다.
        if (ok && skyCapture && (frameIndex == 0 || last)) {
            const render::RendererGpu::SkyLightHandles skyHandles =
                gpu.LatestSkyLight(VolumetricCloudSceneId);
            auto skyCube = handles.Texture(skyHandles.cube);
            Array<uint8>& captured = frameIndex == 0 ? out.skyCaptureClear : out.skyCaptureClouded;
            const usize bytes = usize{render::CubeFaceCount} * skyHandles.size * skyHandles.size *
                                4 * sizeof(uint16);
            const bool read = skyCube && skyHandles.size != 0 && captured.TryResize(bytes) &&
                              device.ReadTexture(skyCube.Value(), 0, 0, captured.View()).IsOk();
            Check(read, "scene CS sky capture run reads back its sky light cube");
            out.skyCaptureSize = skyHandles.size;
            if (!read) {
                captured.Clear();
            }
        }
    }

    if (ok) {
        const usize bytes = static_cast<usize>(out.size.x) * out.size.y * 8;
        out.present = ReadExported(device, handles, exported[0], bytes, out.color);
        const usize texels = static_cast<usize>(out.traceSize.x) * out.traceSize.y;
        // 재구성 run(Mode 0·2 — 44.5g절 VC8e1)은 렌더러 history를 읽고, 그 표지로 min/max
        // 갈래(44.5g절 VC8c — Mode 0만, 깊이 넷)를 안다.
        const bool reconstructed =
            render::VolumetricCloudRenderTargetReconstructs(target.mode) && withCloud && !sky;
        render::RendererGpu::VolumetricCloudHistoryHandles history;
        if (reconstructed) {
            history = gpu.LatestVolumetricCloudHistory(VolumetricCloudSceneId, view.id);
        }

        out.minMax = history.minMax;
        out.minMaxExpected =
            reconstructed && target.mode == 0 && device.Info().backend != graphics::Backend::OpenGL;
        out.traceComputeExpected =
            device.Info().backend != graphics::Backend::OpenGL && !out.cloudSettings.disableCompute;
        const usize depthBytes = out.minMax ? 8 : 4;
        if (cloudExported) {
            out.present =
                out.present &&
                ReadExported(device, handles, exported[1], texels * 8, out.cloudColor) &&
                ReadExported(device, handles, exported[2], texels * depthBytes, out.cloudDepth) &&
                (!out.minMax || RepackCloudDepthMinMax(out.cloudDepth, nullptr));
        }

        // 시간 run: 렌더러가 history로 export한 마지막 재구성 결과를 읽는다(렌더러 소유 handle).
        if (reconstructed) {
            const usize halfTexels =
                static_cast<usize>(out.reconstructSize.x) * out.reconstructSize.y;
            out.reconstructFrameId = history.frameId;
            out.present = out.present && !history.color.IsNull() &&
                          history.size == out.reconstructSize &&
                          ReadExported(device, handles, history.color, halfTexels * 8,
                                       out.reconstructColor) &&
                          ReadExported(device, handles, history.depth, halfTexels * depthBytes,
                                       out.reconstructDepth);
            if (out.minMax) {
                out.present =
                    out.present && !history.secondary.IsNull() &&
                    ReadExported(device, handles, history.secondary, halfTexels * 8,
                                 out.reconstructSecondary) &&
                    RepackCloudDepthMinMax(out.reconstructDepth, &out.reconstructDepthMinMax);
            }
        }

        if (cloudOnTranslucentFog) {
            const usize halfTexels =
                static_cast<usize>(out.reconstructSize.x) * out.reconstructSize.y;
            out.present = out.present && ReadExported(device, handles, exported[6], halfTexels * 8,
                                                      out.cloudOnTranslucentColor);
        }

        Check(out.present, "scene CL output reads back");
        if (atmosphere) {
            const usize skyViewBytes =
                static_cast<usize>(render::SkyViewLutWidth) * render::SkyViewLutHeight * 8;
            const usize aerialBytes = static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                                      render::SkyAerialPerspectiveLutSize *
                                      render::SkyAerialPerspectiveLutDepth * 8;
            out.skyPresent =
                ReadExported(device, handles, exported[3], skyViewBytes, out.skyViewLut) &&
                ReadExported(device, handles, exported[4], aerialBytes, out.skyAerialPerspective) &&
                (!separatedAerial || ReadExported(device, handles, exported[5], aerialBytes * 2,
                                                  out.skyAerialPerspectiveSeparated));
            Check(out.skyPresent, "scene CS sky run reads back its sky LUTs");
        }

        // 구름 그림자 맵(44.5d절 VC4a): 렌더러가 export한 해의 대기 광원 번호(대기 광원 1 run만
        // 1)의 추적·최종 맵을 읽는다.
        out.shadowLight = VolumetricCloudSceneSunIndex(mode);
        const render::RendererGpu::VolumetricCloudShadowHandles shadow =
            gpu.LatestVolumetricCloudShadow(VolumetricCloudSceneId, view.id, out.shadowLight);
        out.shadowPresent = !shadow.traced.IsNull() && !shadow.map.IsNull();
        if (out.shadowPresent) {
            out.shadowTracedSize = shadow.tracedSize;
            out.shadowMapSize = shadow.mapSize;
            out.shadowSpace = shadow.space;
            const usize tracedBytes =
                static_cast<usize>(shadow.tracedSize.x) * shadow.tracedSize.y * 8;
            const usize mapBytes = static_cast<usize>(shadow.mapSize.x) * shadow.mapSize.y * 8;
            const bool shadowRead =
                ReadExported(device, handles, shadow.traced, tracedBytes, out.shadowTraced) &&
                ReadExported(device, handles, shadow.map, mapBytes, out.shadowMap);
            Check(shadowRead, "scene CS cloud shadow maps read back");
            out.shadowPresent = shadowRead;
        }

        // 구름 sky AO 맵(44.5e절 VC5b): 칸 VolumetricCloudSkyAoSlot의 추적·최종 맵이다.
        const render::RendererGpu::VolumetricCloudShadowHandles skyAo =
            gpu.LatestVolumetricCloudShadow(VolumetricCloudSceneId, view.id,
                                            render::VolumetricCloudSkyAoSlot);
        out.skyAoPresent = !skyAo.traced.IsNull() && !skyAo.map.IsNull();
        if (out.skyAoPresent) {
            out.skyAoTracedSize = skyAo.tracedSize;
            out.skyAoMapSize = skyAo.mapSize;
            out.skyAoSpace = skyAo.space;
            const bool skyAoRead =
                ReadExported(device, handles, skyAo.traced,
                             static_cast<usize>(skyAo.tracedSize.x) * skyAo.tracedSize.y * 8,
                             out.skyAoTraced) &&
                ReadExported(device, handles, skyAo.map,
                             static_cast<usize>(skyAo.mapSize.x) * skyAo.mapSize.y * 8,
                             out.skyAoMap);
            Check(skyAoRead, "scene CS cloud sky AO maps read back");
            out.skyAoPresent = skyAoRead;
        }

        // capture run(44.5f절 VC6c2): 반사 capture는 렌더러가 시험 readback으로 export한 face 장면
        // 색 cube(필터 전 mip 0)와 face view, 첫 face view의 capture 구름 그림자 맵 공간을 읽는다.
        if (VolumetricCloudSceneCapture(mode)) {
            const render::RendererGpu::ReflectionCaptureHandles captures =
                gpu.LatestReflectionCaptures(VolumetricCloudSceneId);
            auto faces = handles.Texture(captures.faces);
            const usize bytes =
                usize{render::CubeFaceCount} * captures.size * captures.size * 4 * sizeof(uint16);
            const bool read =
                faces && captures.size == VolumetricCloudCaptureResolution &&
                out.captureFaces.TryResize(bytes) &&
                device.ReadTexture(faces.Value(), 0, 0, out.captureFaces.View()).IsOk();
            Check(read, "scene CL capture run reads back its reflection capture faces");
            out.captureSize = read ? captures.size : 0u;
            Check(out.captureViews.TryResize(VolumetricCloudCaptureFaceCount).IsOk(),
                  "scene CL capture run allocates its capture face views");
            uint32 faceViews = 0;
            for (const render::RenderViewResult& captureView : renderer.Views()) {
                if (!captureView.reflectionCapture || captureView.skyLightCapture ||
                    captureView.captureFace >= out.captureViews.Size()) {
                    continue;
                }

                out.captureViews[captureView.captureFace] = captureView.view;
                ++faceViews;
                const render::RendererGpu::VolumetricCloudShadowHandles captureShadow =
                    gpu.LatestVolumetricCloudShadow(VolumetricCloudSceneId, captureView.view.id, 0);
                if (captureView.captureFace == 0) {
                    out.captureCloudSettings = captureView.volumetricCloudSettings;
                    out.captureShadowPresent = !captureShadow.map.IsNull();
                    out.captureShadowSpace = captureShadow.space;
                    out.captureShadowMapSize = captureShadow.mapSize;
                } else if (!captureShadow.map.IsNull()) {
                    // job마다 맵 하나다(첫 face view가 만든다 — 개정 453).
                    ++out.captureShadowOtherFaces;
                }
            }

            Check(faceViews == VolumetricCloudCaptureFaceCount,
                  "scene CL capture run renders the six capture face views");
        }

        // 비실시간 sky light capture run은 렌더러가 시험 readback으로 export한 필터 전 face 장면
        // 색 cube와 sky face view를 읽는다(개정 453).
        if (VolumetricCloudSceneCapturedSky(mode)) {
            const render::RendererGpu::SkyLightHandles skyHandles =
                gpu.LatestSkyLight(VolumetricCloudSceneId);
            auto skyFaces = handles.Texture(skyHandles.captureFaces);
            const usize bytes = usize{render::CubeFaceCount} * skyHandles.size * skyHandles.size *
                                4 * sizeof(uint16);
            const bool read =
                skyFaces && skyHandles.size != 0 && out.captureFaces.TryResize(bytes) &&
                device.ReadTexture(skyFaces.Value(), 0, 0, out.captureFaces.View()).IsOk();
            Check(read, "scene CL sky light capture run reads back its sky light capture faces");
            out.captureSize = read ? skyHandles.size : 0u;
            Check(out.captureViews.TryResize(VolumetricCloudCaptureFaceCount).IsOk(),
                  "scene CL sky light capture run allocates its capture face views");
            uint32 faceViews = 0;
            for (const render::RenderViewResult& captureView : renderer.Views()) {
                if (captureView.skyLightCapture &&
                    captureView.captureFace < out.captureViews.Size()) {
                    out.captureViews[captureView.captureFace] = captureView.view;
                    ++faceViews;
                }
            }

            Check(faceViews == VolumetricCloudCaptureFaceCount,
                  "scene CL sky light capture run renders the six sky face views");
        }

        // 실시간 capture run(44.5f절 VC6d1)은 렌더러가 시험 readback으로 export한 필터 전 capture
        // cube(시간 분할이면 이어 쓰는 cube)와 Renderer의 저해상도 구름 face view·capture 노출을
        // 읽는다.
        if (realTimeCapture) {
            const render::RendererGpu::SkyLightHandles skyHandles =
                gpu.LatestSkyLight(VolumetricCloudSceneId);
            auto skyFaces = handles.Texture(skyHandles.captureFaces);
            const usize bytes = usize{render::CubeFaceCount} * skyHandles.size * skyHandles.size *
                                4 * sizeof(uint16);
            const bool read =
                skyFaces && skyHandles.size == VolumetricCloudCaptureResolution &&
                out.captureFaces.TryResize(bytes) &&
                device.ReadTexture(skyFaces.Value(), 0, 0, out.captureFaces.View()).IsOk();
            Check(read, "scene CL real-time capture run reads back its sky light capture cube");
            out.captureSize = read ? skyHandles.size : 0u;
            const render::SkyLightFrame& skyFrame = renderer.SkyLight();
            out.captureExposure = skyFrame.exposure;
            const bool viewsMade =
                out.captureViews.TryResize(VolumetricCloudCaptureFaceCount).IsOk();
            Check(viewsMade, "scene CL real-time capture run allocates its cloud face views");
            if (viewsMade && skyFrame.cloud) {
                for (uint32 face = 0; face < VolumetricCloudCaptureFaceCount; ++face) {
                    out.captureViews[face] = skyFrame.cloudFaces[face].view;
                }
            }

            // 대기 run(44.5f절 VC6d2)은 렌더러가 export한 capture 위치 360 AP 볼륨·export face 구름
            // 추적 결과와 capture 대기 view 값을 읽는다.
            if (VolumetricCloudSceneRealTimeAtmosphere(mode)) {
                out.captureSkyView = skyFrame.atmosphereView;
                const usize aerialBytes = static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                                          render::SkyAerialPerspectiveLutSize *
                                          render::SkyAerialPerspectiveLutDepth * 8;
                const render::RenderView& exportView =
                    skyFrame.cloudFaces[render::SkyCloudCaptureExportFace].view;
                const usize faceSize =
                    skyFrame.cloud ? static_cast<usize>(exportView.renderSize.x) : 0u;
                const bool cloudRead =
                    skyFrame.cloud && skyFrame.atmosphere &&
                    ReadExported(device, handles, skyHandles.cloudAerialPerspective, aerialBytes,
                                 out.captureAerialPerspective) &&
                    ReadExported(device, handles, skyHandles.cloudTraceColor,
                                 faceSize * faceSize * 8, out.captureCloudColor) &&
                    ReadExported(device, handles, skyHandles.cloudTraceDepth,
                                 faceSize * faceSize * 4, out.captureCloudDepth);
                Check(cloudRead, "scene CL real-time capture atmosphere run reads back its 360 "
                                 "aerial perspective volume and cloud face trace");
            }
        }
    }

    for (const render::RenderHandle handle : exported) {
        if (!handle.IsNull()) {
            RetireHandle(device, handles, handle, removals);
        }
    }

    for (const render::RenderHandle handle : frameRetired) {
        RetireHandle(device, handles, handle, removals);
    }

    close();
}

// 장면 Z(view 출력 대상 — 41.6a절 RS14a)다: 장면 X의 상자(엔진 기본 머티리얼)를 view 일곱으로
// 그린다. 기준 view 셋은 렌더러의 표시 텍스처를 export하고, 대상 셋(RGBA8 sRGB 렌더 타깃 — UI 렌더
// 타깃과 같은 형식)은 그래프 밖 handle로 바로 읽는다.
constexpr render::RenderSceneId ViewportTargetSceneId{15, 1, 0};
constexpr uint64 ViewportTargetExportFrame = FirstFrame + 1;
constexpr uint32 ViewportTargetViewCount = 7;
constexpr uint32 ViewportTargetCount = 3;
// view 순서다: 기준 전체·왼쪽·오른쪽, 대상 A 전체, 대상 B 왼쪽·오른쪽, 대상 C 가운데.
constexpr uint32 ViewportReferenceFull = 0;
constexpr uint32 ViewportReferenceLeft = 1;
constexpr uint32 ViewportReferenceRight = 2;
constexpr uint32 ViewportTargetFull = 3;
constexpr uint32 ViewportTargetLeft = 4;
constexpr uint32 ViewportTargetRight = 5;
constexpr uint32 ViewportTargetCenter = 6;

void RunViewportTargetScene(graphics::Device& device, Allocator& allocator,
                            render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                            render::ShaderSet& projectShaders,
                            const render::SharedConstantSlotTable& slots, LoadedContent& content,
                            const MaterialMesh& cube, Array<render::RenderHandle>& removals,
                            ViewportTargetReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    // 대상 셋을 만든다(렌더 타깃 — 초기 픽셀 없음).
    render::RenderHandle targets[ViewportTargetCount] = {};
    bool targetsReady = true;
    for (render::RenderHandle& target : targets) {
        graphics::TextureDesc targetDesc;
        targetDesc.width = SceneSize;
        targetDesc.height = SceneSize;
        targetDesc.format = render::RendererDisplayFormat;
        targetDesc.usage = graphics::TextureUsage::RenderTarget;
        auto reserved = handles.Reserve(render::RenderResourceKind::Texture);
        auto created = reserved ? device.CreateTexture(targetDesc, Span<const uint8>())
                                : Result<graphics::TextureHandle>::Failure(reserved.Error());
        if (reserved && created && handles.BindTexture(reserved.Value(), created.Value())) {
            target = reserved.Value();
            continue;
        }

        if (created) {
            device.Retire(created.Value());
        }

        if (reserved) {
            AbandonHandle(handles, reserved.Value());
        }

        targetsReady = false;
    }

    const auto retireTargets = [&]() noexcept {
        for (const render::RenderHandle target : targets) {
            if (!target.IsNull()) {
                RetireHandle(device, handles, target, removals);
            }
        }
    };
    Check(targetsReady, "scene Z creates its output targets");
    if (!targetsReady) {
        retireTargets();
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene Z renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }

        retireTargets();
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId noMaterial{};
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Translation(SimpleSceneCubeCenter);
    instance.desc.actorWorldPosition = SimpleSceneCubeCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&noMaterial, 1);
    const IntVec2 half(ViewportTargetHalf, SceneSize);
    render::ViewDesc views[ViewportTargetViewCount];
    views[ViewportReferenceFull].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[ViewportReferenceFull].renderSize = out.size;
    views[ViewportReferenceFull].bufferSize = out.size;
    views[ViewportReferenceFull].post.antiAliasing = render::AntiAliasingMethod::None;
    views[ViewportReferenceFull].post.ambientOcclusionIntensity = 0.0f;
    views[ViewportReferenceLeft] = views[ViewportReferenceFull];
    views[ViewportReferenceLeft].renderSize = half;
    views[ViewportReferenceLeft].bufferSize = half;
    views[ViewportReferenceRight] = views[ViewportReferenceLeft];
    views[ViewportReferenceRight].outputRectMin = IntVec2(ViewportTargetHalf, 0);
    views[ViewportReferenceRight].outputSize = half;
    views[ViewportTargetFull] = views[ViewportReferenceFull];
    views[ViewportTargetFull].outputTarget = render::RenderTextureRef{targets[0].slot};
    views[ViewportTargetFull].outputTargetSize = out.size;
    views[ViewportTargetLeft] = views[ViewportReferenceLeft];
    views[ViewportTargetLeft].outputTarget = render::RenderTextureRef{targets[1].slot};
    views[ViewportTargetLeft].outputTargetSize = out.size;
    views[ViewportTargetRight] = views[ViewportReferenceRight];
    views[ViewportTargetRight].outputTarget = render::RenderTextureRef{targets[1].slot};
    views[ViewportTargetRight].outputTargetSize = out.size;
    views[ViewportTargetCenter] = views[ViewportReferenceFull];
    views[ViewportTargetCenter].renderSize = IntVec2(ViewportTargetHalf, ViewportTargetHalf);
    views[ViewportTargetCenter].bufferSize = views[ViewportTargetCenter].renderSize;
    views[ViewportTargetCenter].outputRectMin =
        IntVec2(ViewportTargetCenterMin, ViewportTargetCenterMin);
    views[ViewportTargetCenter].outputSize = views[ViewportTargetCenter].renderSize;
    views[ViewportTargetCenter].outputTarget = render::RenderTextureRef{targets[2].slot};
    views[ViewportTargetCenter].outputTargetSize = out.size;
    views[ViewportTargetCenter].outputClear = LinearColor(1.0f, 0.0f, 0.0f, 1.0f);
    for (uint32 index = 0; index < ViewportTargetViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
    }

    const uint32 referenceViews[] = {ViewportReferenceFull, ViewportReferenceLeft,
                                     ViewportReferenceRight};
    for (uint64 frame = FirstFrame; frame <= ViewportTargetExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = ViewportTargetSceneId;
        packet.views = Span<const render::ViewDesc>(views, ViewportTargetViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[3] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, ViewportTargetSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, ViewportTargetSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == ViewportTargetViewCount;
            Check(ok, "scene Z applies, uploads and adds the scene passes of seven views");
            if (ok && frame == ViewportTargetExportFrame) {
                for (uint32 index = 0; ok && index < 3; ++index) {
                    const render::GraphTexture texture =
                        outputs[referenceViews[index]].displayColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene Z reference outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene Z graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene Z frame");
        if (ok && frame == ViewportTargetExportFrame) {
            const usize fullBytes = static_cast<usize>(SceneSize) * SceneSize * 4;
            const usize halfBytes = static_cast<usize>(ViewportTargetHalf) * SceneSize * 4;
            out.present =
                ReadExported(device, handles, exported[0], fullBytes, out.referenceFull) &&
                ReadExported(device, handles, exported[1], halfBytes, out.referenceLeft) &&
                ReadExported(device, handles, exported[2], fullBytes, out.referenceRight) &&
                ReadExported(device, handles, targets[0], fullBytes, out.targetA) &&
                ReadExported(device, handles, targets[1], fullBytes, out.targetB) &&
                ReadExported(device, handles, targets[2], fullBytes, out.targetC);
            Check(out.present, "scene Z outputs read back");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 VM(편집 보기 모드 — 42.5a절 RN6a)이다: 장면 Y의 directional 광원·높이·볼륨 안개 아래
// M_LitConstant 상자를 Lit(Forward+)·Unlit(Forward+)·Unlit(Deferred) view 셋으로 그리고 둘째
// 프레임의 표시 텍스처를 읽는다.
constexpr render::RenderSceneId ViewModeSceneId{17, 1, 0};
constexpr uint64 ViewModeSceneExportFrame = FirstFrame + 1;

void RunViewModeScene(graphics::Device& device, Allocator& allocator,
                      render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                      render::ShaderSet& projectShaders,
                      const render::SharedConstantSlotTable& slots, LoadedContent& content,
                      const MaterialMesh& cube, Array<render::RenderHandle>& removals,
                      ViewModeSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    // Unlit 기대 색이다(M_LitConstant 원본 값의 CPU 참조).
    const float* emissive = ConstantEmissive[static_cast<uint32>(TestMaterial::LitConstant)];
    ReferenceSurface surface;
    surface.baseColor = Vec3d(LitBaseColor[0], LitBaseColor[1], LitBaseColor[2]);
    surface.metallic = LitMetallic;
    surface.specular = LitSpecular;
    surface.roughness = LitRoughness;
    surface.emissive = Vec3d(emissive[0], emissive[1], emissive[2]);
    const Vec3d unlit = ReferenceUnlitViewColor(surface);
    out.unlitLinear[0] = unlit.x;
    out.unlitLinear[1] = unlit.y;
    out.unlitLinear[2] = unlit.z;

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene VM renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId litMaterial = MaterialIdOf(TestMaterial::LitConstant);
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Translation(SimpleSceneCubeCenter);
    instance.desc.actorWorldPosition = SimpleSceneCubeCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&litMaterial, 1);
    // 장면 Y의 directional 광원과 높이·볼륨 안개다(Unlit에서는 둘 다 보이지 않아야 한다).
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}},
                                       VolumetricFogSceneLight()};
    render::ViewDesc views[ViewModeSceneViewCount];
    views[ViewModeSceneLitForward].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[ViewModeSceneLitForward].renderSize = out.size;
    views[ViewModeSceneLitForward].bufferSize = out.size;
    views[ViewModeSceneLitForward].post.antiAliasing = render::AntiAliasingMethod::None;
    views[ViewModeSceneLitForward].post.ambientOcclusionIntensity = 0.0f;
    views[ViewModeSceneUnlitForward] = views[ViewModeSceneLitForward];
    views[ViewModeSceneUnlitForward].viewMode = render::RenderViewMode::Unlit;
    views[ViewModeSceneUnlitDeferred] = views[ViewModeSceneUnlitForward];
    views[ViewModeSceneUnlitDeferred].renderPath = render::RenderPath::Deferred;
    for (uint32 index = 0; index < ViewModeSceneViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
    }

    for (uint64 frame = FirstFrame; frame <= ViewModeSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = ViewModeSceneId;
        packet.views = Span<const render::ViewDesc>(views, ViewModeSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
            packet.changes.fogChanged = true;
            packet.changes.fog = VolumetricFogSceneFog(true);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[ViewModeSceneViewCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, ViewModeSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, ViewModeSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == ViewModeSceneViewCount;
            Check(ok, "scene VM applies, uploads and adds the scene passes of three views");
            if (ok && frame == ViewModeSceneExportFrame) {
                for (uint32 index = 0; ok && index < ViewModeSceneViewCount; ++index) {
                    const render::GraphTexture texture = outputs[index].displayColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene VM outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene VM graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene VM frame");
        if (ok && frame == ViewModeSceneExportFrame) {
            const usize bytes = static_cast<usize>(SceneSize) * SceneSize * 4;
            out.present = true;
            for (uint32 index = 0; index < ViewModeSceneViewCount; ++index) {
                out.present = out.present && ReadExported(device, handles, exported[index], bytes,
                                                          out.images[index]);
            }

            Check(out.present, "scene VM outputs read back");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 VO(보기 모드 재정의 — 42.5b절 RN6b)다: 안개·sky·반사 capture 없이 directional 광원 하나 아래
// 상자 둘(M_LitConstant, M_LitOccluded — 발광 없는 DefaultLit)을 view 여섯(Lit·Detail Lighting
// 둘·Lighting Only·Reflections 둘)으로 그리고 둘째 프레임 표시 텍스처를 읽는다.
constexpr render::RenderSceneId ViewOverrideSceneId{20, 1, 0};
constexpr uint64 ViewOverrideSceneExportFrame = FirstFrame + 1;
// 상자 중심 y(cm — 카메라 앞 양옆)와 광원 쪽 방향(앞면 −X를 비스듬히 비춘다)이다.
constexpr double ViewOverrideSceneBoxOffsetY = 80.0;
const Vec3d ViewOverrideSceneToLight(-0.6, 0.3, 0.75);
constexpr double ViewOverrideSceneLightLevel = 3.0;

void RunViewOverrideScene(graphics::Device& device, Allocator& allocator,
                          render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                          render::ShaderSet& projectShaders,
                          const render::SharedConstantSlotTable& slots, LoadedContent& content,
                          const MaterialMesh& cube, Array<render::RenderHandle>& removals,
                          ViewOverrideSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene VO renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterials[ViewOverrideSceneBoxCount] = {
        MaterialIdOf(TestMaterial::LitConstant), MaterialIdOf(TestMaterial::LitOccluded)};
    render::RenderInstanceAdd instances[ViewOverrideSceneBoxCount];
    Vec3d faceCenters[ViewOverrideSceneBoxCount];
    for (uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
        const Vec3d center =
            SimpleSceneCubeCenter +
            Vec3d(0.0, box == 0 ? -ViewOverrideSceneBoxOffsetY : ViewOverrideSceneBoxOffsetY, 0.0);
        faceCenters[box] = center - Vec3d(SimpleSceneCubeHalf, 0.0, 0.0);
        instances[box].id = render::RenderInstanceId{SlotHandle{box, 1}};
        instances[box].desc.mesh = meshAdds[0].id;
        instances[box].desc.localToWorld = Mat4d::Translation(center);
        instances[box].desc.actorWorldPosition = center;
        instances[box].desc.flags = render::RenderInstanceVisible;
        instances[box].desc.sectionMaterials =
            Span<const render::RenderMaterialId>(&boxMaterials[box], 1);
    }

    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = ViewOverrideSceneToLight.TryNormalize().Value();
    sun.tangent = (Vec3d(0.0, 0.0, 1.0) - sun.direction * Dot(Vec3d(0.0, 0.0, 1.0), sun.direction))
                      .TryNormalize()
                      .Value();
    sun.color = Vec3d(ViewOverrideSceneLightLevel, ViewOverrideSceneLightLevel,
                      ViewOverrideSceneLightLevel);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}}, sun};
    render::ViewDesc views[ViewOverrideSceneViewCount];
    views[ViewOverrideSceneLitForward].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[ViewOverrideSceneLitForward].renderSize = out.size;
    views[ViewOverrideSceneLitForward].bufferSize = out.size;
    views[ViewOverrideSceneLitForward].post.antiAliasing = render::AntiAliasingMethod::None;
    views[ViewOverrideSceneLitForward].post.ambientOcclusionIntensity = 0.0f;
    views[ViewOverrideSceneLitForward].post.screenSpaceReflectionIntensity = 0.0f;
    // view마다 노출이 달라지지 않게 수동 노출(EV100 0)이다(view 사이 픽셀 대조).
    views[ViewOverrideSceneLitForward].post.exposureMethod = render::AutoExposureMethod::Manual;
    views[ViewOverrideSceneLitForward].post.applyPhysicalCameraExposure = false;
    const render::RenderViewMode modes[ViewOverrideSceneViewCount] = {
        render::RenderViewMode::Lit,
        render::RenderViewMode::DetailLighting,
        render::RenderViewMode::DetailLighting,
        render::RenderViewMode::LightingOnly,
        render::RenderViewMode::Reflections,
        render::RenderViewMode::Reflections};
    const bool deferredViews[ViewOverrideSceneViewCount] = {false, false, true, false, false, true};
    for (uint32 index = 0; index < ViewOverrideSceneViewCount; ++index) {
        views[index] = views[ViewOverrideSceneLitForward];
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].viewMode = modes[index];
        views[index].renderPath =
            deferredViews[index] ? render::RenderPath::Deferred : render::RenderPath::ForwardPlus;
    }

    for (uint64 frame = FirstFrame; frame <= ViewOverrideSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = ViewOverrideSceneId;
        packet.views = Span<const render::ViewDesc>(views, ViewOverrideSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds =
                Span<const render::RenderInstanceAdd>(instances, ViewOverrideSceneBoxCount);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[ViewOverrideSceneViewCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, ViewOverrideSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, ViewOverrideSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == ViewOverrideSceneViewCount;
            Check(ok, "scene VO applies, uploads and adds the scene passes of six views");
            if (ok && frame == ViewOverrideSceneExportFrame) {
                for (uint32 index = 0; ok && index < ViewOverrideSceneViewCount; ++index) {
                    const render::GraphTexture texture = outputs[index].displayColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene VO outputs export");
                // 상자 앞면 가운데의 픽셀이다(Lit view 투영 — 모든 view가 같은 카메라).
                for (const render::RenderViewResult& result : renderer.Views()) {
                    if (result.view.id != views[ViewOverrideSceneLitForward].id) {
                        continue;
                    }

                    for (uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
                        const Vec3d relative = faceCenters[box] - result.view.cameraLocation;
                        const Vec4d clip = result.view.translatedWorldToClip.TransformVector4(
                            Vec4d(relative.x, relative.y, relative.z, 1.0));
                        out.probes[box] =
                            IntVec2(static_cast<int32>((clip.x / clip.w * 0.5 + 0.5) * out.size.x),
                                    static_cast<int32>((0.5 - clip.y / clip.w * 0.5) * out.size.y));
                    }
                }
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene VO graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene VO frame");
        if (ok && frame == ViewOverrideSceneExportFrame) {
            const usize bytes = static_cast<usize>(SceneSize) * SceneSize * 4;
            out.present = true;
            for (uint32 index = 0; index < ViewOverrideSceneViewCount; ++index) {
                out.present = out.present && ReadExported(device, handles, exported[index], bytes,
                                                          out.images[index]);
            }

            for (uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
                out.present = out.present && out.probes[box].x >= ViewOverrideSceneProbeHalf &&
                              out.probes[box].x + ViewOverrideSceneProbeHalf <= out.size.x &&
                              out.probes[box].y >= ViewOverrideSceneProbeHalf &&
                              out.probes[box].y + ViewOverrideSceneProbeHalf <= out.size.y;
            }

            Check(out.present, "scene VO outputs read back with both boxes on screen");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 VW(편집 Wireframe — 42.5c절 RN6c)다: 안개·sky 없이 directional 광원 하나 아래 상자 둘
// (M_LitConstant 색 (0, 255, 255), M_Wpo — 위로 20 cm, 색 (255, 0, 255))을 view 셋(Lit, Wireframe
// Forward+·Deferred)으로 그리고 둘째 프레임 표시 텍스처를 읽는다. 렌더러에 장치의 wireframe 채우기
// 능력을 넣는다(없으면 Wireframe view는 Lit이다).
constexpr render::RenderSceneId WireframeSceneId{21, 1, 0};
// M_Wpo의 world position offset z(cm — TestContent M_Wpo.rmaterial)다.
constexpr double WireframeSceneWpoZ = 20.0;
const Color WireframeSceneColors[WireframeSceneBoxCount] = {Color(0, 255, 255, 255),
                                                            Color(255, 0, 255, 255)};
constexpr uint32 WireframeSceneCornerCount = 8;

void RunWireframeScene(graphics::Device& device, Allocator& allocator,
                       render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                       render::ShaderSet& projectShaders,
                       const render::SharedConstantSlotTable& slots, LoadedContent& content,
                       const MaterialMesh& cube, Array<render::RenderHandle>& removals,
                       WireframeSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.wireframeFill = device.Caps().features.wireframeFill;
    for (uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
        const uint8 channels[3] = {WireframeSceneColors[box].r, WireframeSceneColors[box].g,
                                   WireframeSceneColors[box].b};
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.expectedColor[box][channel] = WireframeSceneExpectedByte(channels[channel]);
        }
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    renderer.SetWireframeFill(out.wireframeFill);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene VW renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterials[WireframeSceneBoxCount] = {
        MaterialIdOf(TestMaterial::LitConstant), MaterialIdOf(TestMaterial::Wpo)};
    render::RenderInstanceAdd instances[WireframeSceneBoxCount];
    Vec3d centers[WireframeSceneBoxCount];
    for (uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
        centers[box] =
            SimpleSceneCubeCenter +
            Vec3d(0.0, box == 0 ? -ViewOverrideSceneBoxOffsetY : ViewOverrideSceneBoxOffsetY, 0.0);
        instances[box].id = render::RenderInstanceId{SlotHandle{box, 1}};
        instances[box].desc.mesh = meshAdds[0].id;
        instances[box].desc.localToWorld = Mat4d::Translation(centers[box]);
        instances[box].desc.actorWorldPosition = centers[box];
        instances[box].desc.flags = render::RenderInstanceVisible;
        instances[box].desc.wireframeColor = WireframeSceneColors[box];
        instances[box].desc.sectionMaterials =
            Span<const render::RenderMaterialId>(&boxMaterials[box], 1);
    }

    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = ViewOverrideSceneToLight.TryNormalize().Value();
    sun.tangent = (Vec3d(0.0, 0.0, 1.0) - sun.direction * Dot(Vec3d(0.0, 0.0, 1.0), sun.direction))
                      .TryNormalize()
                      .Value();
    sun.color = Vec3d(ViewOverrideSceneLightLevel, ViewOverrideSceneLightLevel,
                      ViewOverrideSceneLightLevel);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}}, sun};
    render::ViewDesc views[WireframeSceneViewCount];
    views[WireframeSceneLitForward].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    views[WireframeSceneLitForward].renderSize = out.size;
    views[WireframeSceneLitForward].bufferSize = out.size;
    views[WireframeSceneLitForward].post.antiAliasing = render::AntiAliasingMethod::None;
    views[WireframeSceneLitForward].post.ambientOcclusionIntensity = 0.0f;
    views[WireframeSceneLitForward].post.screenSpaceReflectionIntensity = 0.0f;
    views[WireframeSceneLitForward].post.exposureMethod = render::AutoExposureMethod::Manual;
    views[WireframeSceneLitForward].post.applyPhysicalCameraExposure = false;
    const render::RenderViewMode modes[WireframeSceneViewCount] = {
        render::RenderViewMode::Lit, render::RenderViewMode::Wireframe,
        render::RenderViewMode::Wireframe};
    const bool deferredViews[WireframeSceneViewCount] = {false, false, true};
    for (uint32 index = 0; index < WireframeSceneViewCount; ++index) {
        views[index] = views[WireframeSceneLitForward];
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].viewMode = modes[index];
        views[index].renderPath =
            deferredViews[index] ? render::RenderPath::Deferred : render::RenderPath::ForwardPlus;
    }

    for (uint64 frame = FirstFrame; frame <= ViewOverrideSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = WireframeSceneId;
        packet.views = Span<const render::ViewDesc>(views, WireframeSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds =
                Span<const render::RenderInstanceAdd>(instances, WireframeSceneBoxCount);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[WireframeSceneViewCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, WireframeSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, WireframeSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == WireframeSceneViewCount;
            Check(ok, "scene VW applies, uploads and adds the scene passes of three views");
            if (ok && frame == ViewOverrideSceneExportFrame) {
                for (uint32 index = 0; ok && index < WireframeSceneViewCount; ++index) {
                    const render::GraphTexture texture = outputs[index].displayColor;
                    auto handle =
                        texture.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(texture);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene VW outputs export");
                // 상자마다 꼭짓점 여덟의 화면 경계다(Lit view 투영 — 모든 view가 같은 카메라). 상자
                // 1은 WPO 위치이고, WPO 없는 위쪽 경계와의 차가 이동 픽셀이다.
                for (const render::RenderViewResult& result : renderer.Views()) {
                    if (result.view.id != views[WireframeSceneLitForward].id) {
                        continue;
                    }

                    const auto project = [&](const Vec3d& world) noexcept {
                        const Vec3d relative = world - result.view.cameraLocation;
                        const Vec4d clip = result.view.translatedWorldToClip.TransformVector4(
                            Vec4d(relative.x, relative.y, relative.z, 1.0));
                        return Vec2d((clip.x / clip.w * 0.5 + 0.5) * out.size.x,
                                     (0.5 - clip.y / clip.w * 0.5) * out.size.y);
                    };
                    double unshiftedTop = static_cast<double>(out.size.y);
                    for (uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
                        const double lift = box == 1 ? WireframeSceneWpoZ : 0.0;
                        Vec2d low(static_cast<double>(out.size.x), static_cast<double>(out.size.y));
                        Vec2d high(-1.0, -1.0);
                        for (uint32 corner = 0; corner < WireframeSceneCornerCount; ++corner) {
                            const Vec3d offset(
                                (corner & 1u) != 0 ? SimpleSceneCubeHalf : -SimpleSceneCubeHalf,
                                (corner & 2u) != 0 ? SimpleSceneCubeHalf : -SimpleSceneCubeHalf,
                                (corner & 4u) != 0 ? SimpleSceneCubeHalf : -SimpleSceneCubeHalf);
                            const Vec2d at = project(centers[box] + offset + Vec3d(0.0, 0.0, lift));
                            low = Vec2d(math::Min(low.x, at.x), math::Min(low.y, at.y));
                            high = Vec2d(math::Max(high.x, at.x), math::Max(high.y, at.y));
                            if (box == 1) {
                                unshiftedTop =
                                    math::Min(unshiftedTop, project(centers[box] + offset).y);
                            }
                        }

                        out.boundsMin[box] = IntVec2(static_cast<int32>(math::Floor(low.x)),
                                                     static_cast<int32>(math::Floor(low.y)));
                        out.boundsMax[box] = IntVec2(static_cast<int32>(math::Floor(high.x)),
                                                     static_cast<int32>(math::Floor(high.y)));
                        if (box == 1) {
                            out.wpoShiftPixels = static_cast<int32>(math::Floor(unshiftedTop)) -
                                                 out.boundsMin[box].y;
                        }
                    }
                }
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene VW graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene VW frame");
        if (ok && frame == ViewOverrideSceneExportFrame) {
            const usize bytes = static_cast<usize>(SceneSize) * SceneSize * 4;
            out.present = true;
            for (uint32 index = 0; index < WireframeSceneViewCount; ++index) {
                out.present = out.present && ReadExported(device, handles, exported[index], bytes,
                                                          out.images[index]);
            }

            for (uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
                out.present = out.present && out.boundsMin[box].x >= 0 &&
                              out.boundsMin[box].y >= 0 && out.boundsMax[box].x < out.size.x &&
                              out.boundsMax[box].y < out.size.y;
            }

            Check(out.present, "scene VW outputs read back with both boxes on screen");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// 장면 PR(Project 집합 교체 — MaterialSystem 11.6절 MDS-3 세부 MRD19)이다: M_LitConstant 상자
// 하나를 Lit view로 프레임 셋 그린다. 1 = 쿠킹 Project 집합, 2 = null로 교체(판정 문맥이 떨어져
// 머티리얼이 Wait이고, Project 집합이 없는 view는 머티리얼 pass를 그리지 않아 장면 색·표시 색이
// 없다 — 25.4절), 3 = 같은 쿠킹 byte로 새로 연 집합(다른 epoch)으로 교체하고 문맥을 다시 건다.
// 3은 1과 같은 화면(±1)이다. 교체가 lease를 옮기는지도 본다.
constexpr render::RenderSceneId ProjectSwapSceneId{22, 1, 0};
constexpr uint64 ProjectSwapFrameCount = 3;

void RunProjectSwapScene(graphics::Device& device, Allocator& allocator,
                         render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                         render::ShaderSet& projectShaders, const render::EngineShaderHost& host,
                         StringView formatId, LoadedContent& content, const MaterialMesh& cube,
                         Array<render::RenderHandle>& removals) noexcept {
    // 같은 쿠킹 byte로 두 번째 Project 집합을 연다(다른 epoch).
    Array<uint8> bytes(allocator);
    render::CookedShaderLibrarySource* source = host.CookedLibraries();
    const bool read =
        source != nullptr &&
        source->ReadLibrary(formatId, shader::ShaderLibraryKind::Project, bytes).IsOk();
    render::ShaderSetDesc setDesc;
    setDesc.allocator = &allocator;
    setDesc.device = &device;
    setDesc.registry = &host.Registry();
    setDesc.library = shader::ShaderLibraryKind::Project;
    setDesc.formatId = formatId;
    render::ShaderSet second(setDesc);
    const bool secondReady = read && second.OpenCooked(Move(bytes)).IsOk() &&
                             second.WaitUntilSettled() == render::ShaderSetState::Ready &&
                             second.Epoch() != projectShaders.Epoch();
    Check(secondReady, "scene PR opens a second project shader set from the same cooked bytes");
    if (!secondReady) {
        second.Retire();
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const render::RendererGpuMaterialHooks hooks{&content, &TextureExtentOf};
    const uint32 leasesBefore = projectShaders.LeaseCount();
    const bool opened =
        gpu.Open(engineShaders, &projectShaders, host.SharedConstantSlots()).IsOk() &&
        gpu.InstallMaterialContext(handles, hooks).IsOk();
    Check(opened && projectShaders.LeaseCount() == leasesBefore + 1,
          "the scene PR renderer opens and holds a project shader set lease");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }

        cache.Clear();
        second.Retire();
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterial = MaterialIdOf(TestMaterial::LitConstant);
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Translation(SimpleSceneCubeCenter);
    instance.desc.actorWorldPosition = SimpleSceneCubeCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = ViewOverrideSceneToLight.TryNormalize().Value();
    sun.tangent = (Vec3d(0.0, 0.0, 1.0) - sun.direction * Dot(Vec3d(0.0, 0.0, 1.0), sun.direction))
                      .TryNormalize()
                      .Value();
    sun.color = Vec3d(ViewOverrideSceneLightLevel, ViewOverrideSceneLightLevel,
                      ViewOverrideSceneLightLevel);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}}, sun};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = view.renderSize;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    Array<uint8> images[ProjectSwapFrameCount] = {Array<uint8>(allocator), Array<uint8>(allocator),
                                                  Array<uint8>(allocator)};
    bool ok = true;
    for (uint64 index = 0; ok && index < ProjectSwapFrameCount; ++index) {
        const uint64 frame = FirstFrame + index;
        // 프레임 첫머리 교체다(RendererLaneScenes::SetProjectShaders와 같은 순서).
        if (index == 1) {
            ok = gpu.ReplaceProjectShaders(cache, nullptr).IsOk() &&
                 !gpu.MaterialContextInstalled() && projectShaders.LeaseCount() == leasesBefore;
            Check(ok, "scene PR replaces the project set with null and drops the material context");
        } else if (index == 2) {
            ok = gpu.ReplaceProjectShaders(cache, &second).IsOk() &&
                 gpu.InstallMaterialContext(handles, hooks).IsOk() && second.LeaseCount() >= 1;
            Check(ok, "scene PR replaces the project set with a new one and installs the context");
        }

        render::RendererFramePacket packet;
        packet.scene = ProjectSwapSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (index == 0) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            // 실패한 단계와 오류를 남긴다(어느 단계인지 모르면 원인을 못 찾는다).
            const char* step = "replace";
            Result<void> stepResult = Result<void>::Success();
            if (ok) {
                step = "apply";
                stepResult = renderer.ApplyFrame(packet, frame);
            }

            if (ok && stepResult) {
                step = "upload";
                stepResult = gpu.UploadScene(device, handles, ProjectSwapSceneId);
            }

            if (ok && stepResult) {
                step = "passes";
                stepResult = gpu.AddScenePasses(device, handles, graph, cache, ProjectSwapSceneId,
                                                outputs, frameRetired);
            }

            // null 집합 프레임은 view 출력 하나에 장면 색·표시 색이 없어야 한다.
            const bool nullFrame = index == 1;
            const bool outputsMatch =
                outputs.Size() == 1 &&
                (nullFrame ? outputs[0].sceneColor.IsNull() && outputs[0].displayColor.IsNull()
                           : !outputs[0].displayColor.IsNull());
            if (ok && stepResult && !outputsMatch) {
                step = "outputs";
                stepResult = Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (ok && stepResult && !nullFrame) {
                step = "export";
                auto handle = graph.ExportTexture(outputs[0].displayColor);
                exported = handle ? handle.Value() : render::RenderHandle{};
                stepResult =
                    handle ? Result<void>::Success() : Result<void>::Failure(handle.Error());
            }

            if (ok && stepResult) {
                step = "execute";
                stepResult = graph.Execute();
            }

            ok = ok && stepResult.IsOk();
            if (!ok) {
                printf("    scene PR frame %llu failed at %s: %s\n",
                       static_cast<unsigned long long>(index), step,
                       stepResult ? "earlier check" : ErrorCodeName(stepResult.Error()));
            }

            Check(ok, "scene PR frame records and executes");
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene PR frame");
        const usize bytesPerImage = static_cast<usize>(SceneSize) * SceneSize * 4;
        if (index != 1) {
            ok = ok && ReadExported(device, handles, exported, bytesPerImage, images[index]);
            RetireHandle(device, handles, exported, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }
    }

    if (ok) {
        uint32 worstSame = 0;
        uint32 litBytes = 0;
        for (usize byte = 0; byte < images[0].Size(); ++byte) {
            const uint32 same = static_cast<uint32>(math::Abs(static_cast<int32>(images[0][byte]) -
                                                              static_cast<int32>(images[2][byte])));
            worstSame = math::Max(worstSame, same);
            litBytes += images[0][byte] != 0 ? 1u : 0u;
        }

        printf("    scene PR: swapped set worst difference %u, first frame non-zero bytes %u, null "
               "set frame without scene color\n",
               worstSame, litBytes);
        Check(worstSame <= 1 && litBytes > 0,
              "scene PR draws the same image after swapping to a new project set");
    }

    close();
    Check(second.LeaseCount() == 0 && projectShaders.LeaseCount() == leasesBefore,
          "scene PR releases the project shader set leases");
}

// 장면 ES(엔진 집합 교체 — Renderer 23.10절 RS0b6)다: M_LitConstant 상자 하나를 Lit view로 프레임
// 셋 그린다. 같은 쿠킹 byte로 연 엔진 집합 둘(first·second)을 쓴다(공용 엔진 집합은 다른 장면이
// 쓰므로 Retire하지 않는다). 1 = first, 2 = second로 교체하고 first를 Retire한다(호스트 교체와 같은
// 순서 — 옛 cache 항목 회수 뒤), 3 = 같은 집합 교체(아무 일 없음). 2·3은 옛 집합이 Retired라 엔진
// pass·HZB·light grid·후처리·머티리얼 pass를 새 집합으로 다시 만들어야 그려지고, 1과 같은 화면(±1)
// 이다. lease가 옮겨 가는지도 본다.
constexpr render::RenderSceneId EngineSwapSceneId{24, 1, 0};
constexpr uint64 EngineSwapFrameCount = 3;

void RunEngineSwapScene(graphics::Device& device, Allocator& allocator,
                        render::RenderHandleTable& handles, render::ShaderSet& projectShaders,
                        const render::EngineShaderHost& host, StringView formatId,
                        LoadedContent& content, const MaterialMesh& cube,
                        Array<render::RenderHandle>& removals) noexcept {
    // 같은 쿠킹 byte로 엔진 집합 둘을 연다(다른 epoch).
    render::CookedShaderLibrarySource* source = host.CookedLibraries();
    render::ShaderSetDesc setDesc;
    setDesc.allocator = &allocator;
    setDesc.device = &device;
    setDesc.registry = &host.Registry();
    setDesc.library = shader::ShaderLibraryKind::Engine;
    setDesc.formatId = formatId;
    render::ShaderSet first(setDesc);
    render::ShaderSet second(setDesc);
    bool setsReady = source != nullptr;
    render::ShaderSet* const sets[] = {&first, &second};
    for (render::ShaderSet* set : sets) {
        Array<uint8> bytes(allocator);
        setsReady =
            setsReady &&
            source->ReadLibrary(formatId, shader::ShaderLibraryKind::Engine, bytes).IsOk() &&
            set->OpenCooked(Move(bytes)).IsOk() &&
            set->WaitUntilSettled() == render::ShaderSetState::Ready;
    }

    setsReady = setsReady && first.Epoch() != second.Epoch();
    Check(setsReady, "scene ES opens two engine shader sets from the same cooked bytes");
    if (!setsReady) {
        first.Retire();
        second.Retire();
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const render::RendererGpuMaterialHooks hooks{&content, &TextureExtentOf};
    const bool opened = gpu.Open(first, &projectShaders, host.SharedConstantSlots()).IsOk() &&
                        gpu.InstallMaterialContext(handles, hooks).IsOk();
    Check(opened && first.LeaseCount() == 1,
          "the scene ES renderer opens and holds an engine shader set lease");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }

        cache.Clear();
        first.Retire();
        second.Retire();
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)}};
    const render::RenderMaterialId boxMaterial = MaterialIdOf(TestMaterial::LitConstant);
    render::RenderInstanceAdd instance;
    instance.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instance.desc.mesh = meshAdds[0].id;
    instance.desc.localToWorld = Mat4d::Translation(SimpleSceneCubeCenter);
    instance.desc.actorWorldPosition = SimpleSceneCubeCenter;
    instance.desc.flags = render::RenderInstanceVisible;
    instance.desc.sectionMaterials = Span<const render::RenderMaterialId>(&boxMaterial, 1);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = ViewOverrideSceneToLight.TryNormalize().Value();
    sun.tangent = (Vec3d(0.0, 0.0, 1.0) - sun.direction * Dot(Vec3d(0.0, 0.0, 1.0), sun.direction))
                      .TryNormalize()
                      .Value();
    sun.color = Vec3d(ViewOverrideSceneLightLevel, ViewOverrideSceneLightLevel,
                      ViewOverrideSceneLightLevel);
    const render::RenderLightAdd light{render::RenderLightId{SlotHandle{0, 1}}, sun};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = view.renderSize;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    Array<uint8> images[EngineSwapFrameCount] = {Array<uint8>(allocator), Array<uint8>(allocator),
                                                 Array<uint8>(allocator)};
    bool ok = true;
    for (uint64 index = 0; ok && index < EngineSwapFrameCount; ++index) {
        const uint64 frame = FirstFrame + index;
        // 프레임 첫머리 교체다(RendererLaneScenes::SetEngineShaders와 같은 자리). 둘째 프레임은
        // 호스트 교체처럼 옛 집합을 Retire한다(옛 집합 항목은 NotReady가 된다).
        if (index == 1) {
            ok = gpu.ReplaceEngineShaders(cache, second).IsOk() && first.LeaseCount() == 0 &&
                 second.LeaseCount() == 1;
            first.Retire();
            Check(ok, "scene ES replaces the engine set and moves the lease to the new one");
        } else if (index == 2) {
            // 파이프라인 cache 항목도 lease를 잡으므로 교체 전후 수가 같아야 한다.
            const uint32 leasesBefore = second.LeaseCount();
            ok = gpu.ReplaceEngineShaders(cache, second).IsOk() &&
                 second.LeaseCount() == leasesBefore;
            Check(ok, "scene ES replacing the engine set with the same set changes nothing");
        }

        render::RendererFramePacket packet;
        packet.scene = EngineSwapSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (index == 0) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance, 1);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(&light, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            // 실패한 단계와 오류를 남긴다(어느 단계인지 모르면 원인을 못 찾는다).
            const char* step = "replace";
            Result<void> stepResult = Result<void>::Success();
            if (ok) {
                step = "apply";
                stepResult = renderer.ApplyFrame(packet, frame);
            }

            if (ok && stepResult) {
                step = "upload";
                stepResult = gpu.UploadScene(device, handles, EngineSwapSceneId);
            }

            if (ok && stepResult) {
                step = "passes";
                stepResult = gpu.AddScenePasses(device, handles, graph, cache, EngineSwapSceneId,
                                                outputs, frameRetired);
            }

            if (ok && stepResult && (outputs.Size() != 1 || outputs[0].displayColor.IsNull())) {
                step = "outputs";
                stepResult = Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (ok && stepResult) {
                step = "export";
                auto handle = graph.ExportTexture(outputs[0].displayColor);
                exported = handle ? handle.Value() : render::RenderHandle{};
                stepResult =
                    handle ? Result<void>::Success() : Result<void>::Failure(handle.Error());
            }

            if (ok && stepResult) {
                step = "execute";
                stepResult = graph.Execute();
            }

            ok = ok && stepResult.IsOk();
            if (!ok) {
                printf("    scene ES frame %llu failed at %s: %s\n",
                       static_cast<unsigned long long>(index), step,
                       stepResult ? "earlier check" : ErrorCodeName(stepResult.Error()));
            }

            Check(ok, "scene ES frame records and executes");
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene ES frame");
        const usize bytesPerImage = static_cast<usize>(SceneSize) * SceneSize * 4;
        ok = ok && ReadExported(device, handles, exported, bytesPerImage, images[index]);
        RetireHandle(device, handles, exported, removals);
        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }
    }

    if (ok) {
        uint32 worstSwapped = 0;
        uint32 worstSame = 0;
        uint32 litBytes = 0;
        for (usize byte = 0; byte < images[0].Size(); ++byte) {
            const int32 base = static_cast<int32>(images[0][byte]);
            worstSwapped =
                math::Max(worstSwapped, static_cast<uint32>(math::Abs(base - images[1][byte])));
            worstSame =
                math::Max(worstSame, static_cast<uint32>(math::Abs(base - images[2][byte])));
            litBytes += images[0][byte] != 0 ? 1u : 0u;
        }

        printf("    scene ES: swapped set worst difference %u, same set worst difference %u, "
               "first frame non-zero bytes %u\n",
               worstSwapped, worstSame, litBytes);
        Check(worstSwapped <= 1 && worstSame <= 1 && litBytes > 0,
              "scene ES draws the same image after swapping to a new engine set");
    }

    close();
    Check(first.LeaseCount() == 0 && second.LeaseCount() == 0,
          "scene ES releases the engine shader set leases");
}

// 장면 SC(whole-scene 그림자 캐시 — 43.5c절 BW3a·43.5d절 BW3b)다: 수신 벽(정적), 정적 상자 A(spot
// 근처 — point 영향 밖), Movable 상자 B, 그림자 spot·point·directional을 프레임 여덟로 그린다(추가,
// 변경 없음, B 이동, A 이동, 변경 없음, directional 방향 변경, 변경 없음 둘). cacheEnabled가
// 거짓이면 캐시(local·CSM)를 끈 렌더러다. 프레임마다 표시 텍스처와 그림자 atlas, view마다 캐시
// 방식과 상자 A 시전 여부를 읽는다.
constexpr render::RenderSceneId ShadowCacheSceneId{18, 1, 0};
const Vec3d ShadowCacheSceneWall(600.0, 0.0, 0.0);
constexpr double ShadowCacheSceneWallScale = 6.0;
const Vec3d ShadowCacheSceneStaticBox(450.0, -60.0, -50.0);
const Vec3d ShadowCacheSceneStaticBoxMoved(450.0, -60.0, -10.0);
const Vec3d ShadowCacheSceneMovableBox(450.0, 60.0, -50.0);
const Vec3d ShadowCacheSceneMovableBoxMoved(450.0, 90.0, -50.0);
const Vec3d ShadowCacheSceneSpot(250.0, -60.0, 0.0);
const Vec3d ShadowCacheScenePoint(250.0, 420.0, 0.0);
constexpr double ShadowCacheSceneSpotRadius = 900.0;
constexpr double ShadowCacheScenePointRadius = 300.0;
constexpr float ShadowCacheSceneSpotCosOuter = 0.7f;
constexpr float ShadowCacheSceneSpotInvConeDifference = 10.0f;
constexpr double ShadowCacheSceneLightLevel = 20.0;
// directional은 카메라 뒤 위에서 온다(광원 쪽 — UE light direction). 프레임 6에 조금 돌린다.
const Vec3d ShadowCacheSceneSun(-1.0, 0.3, 0.8);
const Vec3d ShadowCacheSceneSunTurned(-1.0, 0.4, 0.8);
constexpr double ShadowCacheSceneSunLevel = 2.0;
constexpr uint32 ShadowCacheSceneStaticBoxRow = 1;
constexpr uint32 ShadowCacheSceneSunTurnStep = 5;

// 광원 쪽 방향 toward(정규화 전)의 directional 방향·접선이다(접선 = +Z를 방향에 직교화).
render::RenderLightTransform ShadowCacheSceneSunTransform(const Vec3d& toward) noexcept {
    render::RenderLightTransform transform;
    transform.id = render::RenderLightId{SlotHandle{2, 1}};
    transform.direction = toward.TryNormalize().Value();
    transform.tangent = (Vec3d(0.0, 0.0, 1.0) -
                         transform.direction * Dot(Vec3d(0.0, 0.0, 1.0), transform.direction))
                            .TryNormalize()
                            .Value();
    return transform;
}

void RunShadowCacheScene(graphics::Device& device, Allocator& allocator,
                         render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                         render::ShaderSet& projectShaders,
                         const render::SharedConstantSlotTable& slots, LoadedContent& content,
                         const MaterialMesh& cube, const MaterialMesh& plane, bool cacheEnabled,
                         Array<render::RenderHandle>& removals,
                         ShadowCacheSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    out.cacheEnabled = cacheEnabled;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    desc.shadows.cache.cacheWholeScene = cacheEnabled;
    desc.shadows.cache.csmCaching = cacheEnabled;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene SC renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    const render::RenderMaterialId noMaterial{};
    const auto instance = [&](uint32 index, uint32 mesh, const Mat4d& localToWorld,
                              const Vec3d& position, uint32 extraFlags) noexcept {
        render::RenderInstanceAdd add;
        add.id = render::RenderInstanceId{SlotHandle{index, 1}};
        add.desc.mesh = meshAdds[mesh].id;
        add.desc.localToWorld = localToWorld;
        add.desc.actorWorldPosition = position;
        add.desc.flags =
            render::RenderInstanceVisible | render::RenderInstanceCastShadow | extraFlags;
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&noMaterial, 1);
        return add;
    };
    // 벽은 앞면이 카메라를 본다(Rotator(90, 0, 0) — 장면 D와 같다).
    const render::RenderInstanceAdd instances[] = {
        instance(0, 1,
                 Mat4d::Scale(Vec3d(ShadowCacheSceneWallScale, ShadowCacheSceneWallScale,
                                    ShadowCacheSceneWallScale)) *
                     MakeRotation(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion()) *
                     Mat4d::Translation(ShadowCacheSceneWall),
                 ShadowCacheSceneWall, 0u),
        instance(1, 0, Mat4d::Translation(ShadowCacheSceneStaticBox), ShadowCacheSceneStaticBox,
                 0u),
        instance(2, 0, Mat4d::Translation(ShadowCacheSceneMovableBox), ShadowCacheSceneMovableBox,
                 render::RenderInstanceMovable)};
    render::RenderLightDesc spot;
    spot.kind = render::RenderLightKind::Spot;
    spot.position = ShadowCacheSceneSpot;
    // direction은 광원 쪽을 가리킨다(UE light direction — 장면 E spot과 같다): +X 벽을 비춘다.
    spot.direction = Vec3d(-1.0, 0.0, 0.0);
    spot.tangent = Vec3d(0.0, 0.0, 1.0);
    spot.color =
        Vec3d(ShadowCacheSceneLightLevel, ShadowCacheSceneLightLevel, ShadowCacheSceneLightLevel);
    spot.attenuationRadius = ShadowCacheSceneSpotRadius;
    spot.cosOuterCone = ShadowCacheSceneSpotCosOuter;
    spot.invCosConeDifference = ShadowCacheSceneSpotInvConeDifference;
    spot.castShadows = true;
    render::RenderLightDesc point = spot;
    point.kind = render::RenderLightKind::Point;
    point.position = ShadowCacheScenePoint;
    point.attenuationRadius = ShadowCacheScenePointRadius;
    point.cosOuterCone = render::RenderPointLightCosOuterCone;
    point.invCosConeDifference = render::RenderPointLightInvCosConeDifference;
    const render::RenderLightTransform sunPlaced =
        ShadowCacheSceneSunTransform(ShadowCacheSceneSun);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = sunPlaced.direction;
    sun.tangent = sunPlaced.tangent;
    sun.color = Vec3d(ShadowCacheSceneSunLevel, ShadowCacheSceneSunLevel, ShadowCacheSceneSunLevel);
    sun.castShadows = true;
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, spot},
                                             {render::RenderLightId{SlotHandle{1, 1}}, point},
                                             {sunPlaced.id, sun}};
    const render::RenderLightTransform sunTurned =
        ShadowCacheSceneSunTransform(ShadowCacheSceneSunTurned);
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    out.frames.Clear();
    for (uint32 step = 0; step < ShadowCacheSceneFrames; ++step) {
        if (!out.frames.TryPushBack(ShadowCacheSceneReadback::Frame(allocator))) {
            Check(false, "scene SC reserves its frame readbacks");
            close();
            return;
        }
    }

    for (uint32 step = 0; step < ShadowCacheSceneFrames; ++step) {
        const uint64 frame = FirstFrame + step;
        render::RendererFramePacket packet;
        packet.scene = ShadowCacheSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        render::RenderInstanceTransform moved;
        if (step == 0) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 2);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(instances, 3);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(lights, 3);
        } else if (step == ShadowCacheSceneSunTurnStep) {
            packet.changes.lightTransforms =
                Span<const render::RenderLightTransform>(&sunTurned, 1);
        } else if (step == 2 || step == 3) {
            const bool movable = step == 2;
            const Vec3d to =
                movable ? ShadowCacheSceneMovableBoxMoved : ShadowCacheSceneStaticBoxMoved;
            moved.id = instances[movable ? 2 : 1].id;
            moved.localToWorld = Mat4d::Translation(to);
            moved.actorWorldPosition = to;
            packet.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[2] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, ShadowCacheSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, ShadowCacheSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == 1 && !outputs[0].shadowAtlas.IsNull();
            Check(ok, "scene SC applies, uploads and adds the scene passes with a shadow atlas");
            if (ok) {
                const render::GraphTexture textures[] = {outputs[0].displayColor,
                                                         outputs[0].shadowAtlas};
                for (uint32 index = 0; ok && index < 2; ++index) {
                    auto handle = graph.ExportTexture(textures[index]);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene SC display and shadow atlas export");
                ShadowCacheSceneReadback::Frame& record = out.frames[step];
                record.kinds.Clear();
                record.modes.Clear();
                record.staticBox.Clear();
                const Span<const render::ShadowCacheMode> modes = gpu.LastFrameShadowCacheModes();
                const render::ShadowFrame& shadows = renderer.Shadows();
                for (usize index = 0; ok && index < shadows.views.Size() && index < modes.Size();
                     ++index) {
                    const render::ShadowViewBatches& range = shadows.ranges[index];
                    bool listed = false;
                    for (uint32 caster = 0; caster < range.staticCasterCount; ++caster) {
                        listed = listed ||
                                 shadows.staticCasters[range.staticCasterOffset + caster].row ==
                                     ShadowCacheSceneStaticBoxRow;
                    }

                    ok = record.kinds.TryPushBack(static_cast<uint8>(shadows.views[index].kind)) &&
                         record.modes.TryPushBack(static_cast<uint8>(modes[index])) &&
                         record.staticBox.TryPushBack(static_cast<uint8>(listed ? 1 : 0));
                }
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene SC graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene SC frame");
        if (ok) {
            const usize displayBytes = static_cast<usize>(SceneSize) * SceneSize * 4;
            const usize atlasSize = renderer.Shadows().atlas.size;
            const usize atlasBytes =
                atlasSize * atlasSize *
                graphics::GetPixelFormatInfo(render::RendererShadowAtlasFormat).blockBytes;
            ok = ReadExported(device, handles, exported[0], displayBytes,
                              out.frames[step].display) &&
                 ReadExported(device, handles, exported[1], atlasBytes, out.frames[step].atlas);
            Check(ok, "scene SC outputs read back");
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }

        out.present = step + 1 == ShadowCacheSceneFrames;
    }

    close();
}

// 장면 SK(실시간 sky light capture 시간 분할 — 43.5e절 BW4)다: 대기와 대기 광원(해 — 장면 E의
// 일곱째 프레임 광원)이 있는 실시간 capture sky만 있는 장면을 그린다(메시 없음 — sky 자원만 본다).
// sliced가 거짓이면 시간 분할을 끈 렌더러다. 프레임 1에 해를 돌린다. 프레임마다 렌더러의 ready
// cube와 irradiance를 읽는다.
constexpr render::RenderSceneId SkyTimeSliceSceneId{19, 1, 0};
constexpr uint32 SkyTimeSliceSceneResolution = 32;
constexpr uint32 SkyTimeSliceSceneSunTurnFrame = 1;
const Vec3d SkyTimeSliceSceneSunTurned(1.0, -0.35, 0.45);

void RunSkyTimeSliceScene(graphics::Device& device, Allocator& allocator,
                          render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                          render::ShaderSet& projectShaders,
                          const render::SharedConstantSlotTable& slots, LoadedContent& content,
                          bool sliced, Array<render::RenderHandle>& removals,
                          SkyTimeSliceSceneReadback& out) noexcept {
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.skyLightTimeSlice.enabled = sliced;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene SK renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderLightAdd lights[] = {
        {render::RenderLightId{SlotHandle{0, 1}}, SceneEAtmosphereLight()}};
    render::RenderLightTransform turned;
    turned.id = lights[0].id;
    turned.direction = SkyTimeSliceSceneSunTurned.TryNormalize().Value();
    turned.tangent =
        (Vec3d(0.0, 0.0, 1.0) - turned.direction * Dot(Vec3d(0.0, 0.0, 1.0), turned.direction))
            .TryNormalize()
            .Value();
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.color = Vec3d(1.0, 1.0, 1.0);
    sky.capturePosition = Vec3d(CameraX, 0.0, 0.0);
    sky.realTimeCapture = true;
    sky.cubemapResolution = SkyTimeSliceSceneResolution;
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = view.renderSize;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    out.frames.Clear();
    for (uint32 step = 0; step < SkyTimeSliceSceneFrames; ++step) {
        if (!out.frames.TryPushBack(SkyTimeSliceSceneReadback::Frame(allocator))) {
            Check(false, "scene SK reserves its frame readbacks");
            close();
            return;
        }
    }

    for (uint32 step = 0; step < SkyTimeSliceSceneFrames; ++step) {
        const uint64 frame = FirstFrame + step;
        render::RendererFramePacket packet;
        packet.scene = SkyTimeSliceSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (step == 0) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(lights, 1);
            packet.changes.skyAtmosphereChanged = true;
            packet.changes.skyAtmosphere = SceneEAtmosphere();
            packet.changes.skyLightChanged = true;
            packet.changes.skyLight = sky;
        } else if (step == SkyTimeSliceSceneSunTurnFrame) {
            packet.changes.lightTransforms = Span<const render::RenderLightTransform>(&turned, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, SkyTimeSliceSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, SkyTimeSliceSceneId, outputs,
                                    frameRetired)
                     .IsOk();
            Check(ok, "scene SK applies, uploads and adds the scene passes");
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene SK graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene SK frame");
        if (ok) {
            const render::RendererGpu::SkyLightHandles skyHandles =
                gpu.LatestSkyLight(SkyTimeSliceSceneId);
            auto skyCube = handles.Texture(skyHandles.cube);
            auto skyIrradiance = handles.Texture(skyHandles.irradiance);
            SkyTimeSliceSceneReadback::Frame& record = out.frames[step];
            ok = skyCube && skyIrradiance && skyHandles.size == SkyTimeSliceSceneResolution;
            usize cubeBytes = 0;
            const uint32 mips = render::SkyLightCubeMipCount(SkyTimeSliceSceneResolution);
            for (uint32 mip = 0; mip < mips; ++mip) {
                cubeBytes += usize{render::CubeFaceCount} * (SkyTimeSliceSceneResolution >> mip) *
                             (SkyTimeSliceSceneResolution >> mip) * 4 * sizeof(uint16);
            }

            ok = ok && record.cube.TryResize(cubeBytes) &&
                 record.irradiance.TryResize(render::SkyIrradianceElementCount * 4 * sizeof(float));
            usize offset = 0;
            for (uint32 mip = 0; ok && mip < mips; ++mip) {
                const usize bytes = usize{render::CubeFaceCount} *
                                    (SkyTimeSliceSceneResolution >> mip) *
                                    (SkyTimeSliceSceneResolution >> mip) * 4 * sizeof(uint16);
                ok = device
                         .ReadTexture(skyCube.Value(), mip, 0,
                                      Span<uint8>(record.cube.Data() + offset, bytes))
                         .IsOk();
                offset += bytes;
            }

            ok = ok &&
                 device.ReadTexture(skyIrradiance.Value(), 0, 0, record.irradiance.View()).IsOk();
            Check(ok, "scene SK sky cube and irradiance read back");
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }

        out.present = step + 1 == SkyTimeSliceSceneFrames;
    }

    close();
}

// 장면 VR(voxel 시간 분할 재조명 — 36.6b절 BW5b)이다: M_LitConstant 바닥과 상자 둘을 directional
// 빛 하나로 모드 1·bounce 1·재조명 예산 VoxelRelightSceneBudget으로 그린다. 프레임 1에 상자 하나를
// 옮기고 대기 brick이 0이 될 때까지 더 그린 뒤 그 프레임의 voxel 자원을 읽는다.
constexpr render::RenderSceneId VoxelRelightSceneId{21, 1, 0};
const Vec3d VoxelRelightSceneFloor(300.0, 0.0, -100.0);
constexpr double VoxelRelightSceneFloorScale = 4.0;
const Vec3d VoxelRelightSceneBoxA(300.0, -80.0, -50.0);
const Vec3d VoxelRelightSceneBoxB(300.0, 80.0, -50.0);
const Vec3d VoxelRelightSceneBoxBMoved(300.0, 140.0, -50.0);
const Vec3d VoxelRelightSceneSunToward(-0.4, 0.3, 1.0);
constexpr double VoxelRelightSceneSunLevel = 3.0;

void RunVoxelRelightScene(graphics::Device& device, Allocator& allocator,
                          render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                          render::ShaderSet& projectShaders,
                          const render::SharedConstantSlotTable& slots, LoadedContent& content,
                          const MaterialMesh& cube, const MaterialMesh& plane, bool movableBox,
                          Array<render::RenderHandle>& removals,
                          VoxelRelightSceneReadback& out) noexcept {
    out.movable = movableBox;
    render::VoxelConeTracingSettings& settings = out.settings;
    settings.levels = 2;
    settings.pagesPerAxis = 8;
    settings.minVoxelSize = 10.0f;
    settings.brickPoolResolution = 128;
    settings.brickUpdatesPerFrame = 512;
    settings.integrationMode = 1;
    settings.bounces = 1;
    settings.temporalFilter = false;
    settings.translucencyVolume = false;
    settings.relightBudget = VoxelRelightSceneBudget;
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.voxelConeTracing = settings;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene VR renderer opens with its material context");
    // 호스트가 장치의 GI 능력을 렌더러에 알린다(장면 V와 같다 — 없으면 VoxelConeTracing 요청이
    // None으로 낮아진다).
    renderer.SetIndirectLightingCaps(gpu.IndirectLightingCapsFor(device));
    // Wireframe 보기 모드 능력(42.5c절 RN6c)도 이 장치의 것이다.
    renderer.SetWireframeFill(device.Caps().features.wireframeFill);
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    const render::RenderMaterialId litMaterial = MaterialIdOf(TestMaterial::LitConstant);
    const auto instance = [&](uint32 index, uint32 mesh, const Mat4d& localToWorld,
                              const Vec3d& position, uint32 extraFlags) noexcept {
        render::RenderInstanceAdd add;
        add.id = render::RenderInstanceId{SlotHandle{index, 1}};
        add.desc.mesh = meshAdds[mesh].id;
        add.desc.localToWorld = localToWorld;
        add.desc.actorWorldPosition = position;
        add.desc.flags =
            render::RenderInstanceVisible | render::RenderInstanceCastShadow | extraFlags;
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&litMaterial, 1);
        return add;
    };
    const render::RenderInstanceAdd instances[] = {
        instance(0, 1,
                 Mat4d::Scale(Vec3d(VoxelRelightSceneFloorScale, VoxelRelightSceneFloorScale,
                                    VoxelRelightSceneFloorScale)) *
                     Mat4d::Translation(VoxelRelightSceneFloor),
                 VoxelRelightSceneFloor, 0u),
        instance(1, 0, Mat4d::Translation(VoxelRelightSceneBoxA), VoxelRelightSceneBoxA, 0u),
        instance(2, 0, Mat4d::Translation(VoxelRelightSceneBoxB), VoxelRelightSceneBoxB,
                 movableBox ? render::RenderInstanceMovable : 0u)};
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = VoxelRelightSceneSunToward.TryNormalize().Value();
    sun.tangent = (Vec3d(0.0, 0.0, 1.0) - sun.direction * Dot(Vec3d(0.0, 0.0, 1.0), sun.direction))
                      .TryNormalize()
                      .Value();
    sun.color =
        Vec3d(VoxelRelightSceneSunLevel, VoxelRelightSceneSunLevel, VoxelRelightSceneSunLevel);
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    render::RenderInstanceTransform moved;
    moved.id = instances[2].id;
    moved.localToWorld = Mat4d::Translation(VoxelRelightSceneBoxBMoved);
    moved.actorWorldPosition = VoxelRelightSceneBoxBMoved;
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = view.renderSize;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    for (uint32 step = 0; step < VoxelRelightSceneMaxFrames; ++step) {
        const uint64 frame = FirstFrame + step;
        render::RendererFramePacket packet;
        packet.scene = VoxelRelightSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (step == 0) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(meshAdds, 2);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(instances, 3);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(lights, 1);
        } else if (step == VoxelRelightSceneMoveFrame) {
            packet.changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, VoxelRelightSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, VoxelRelightSceneId, outputs,
                                    frameRetired)
                     .IsOk();
            Check(ok, "scene VR applies, uploads and adds the scene passes");
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene VR graph executes");
            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene VR frame");
        const render::RendererGpu::VoxelConeTracingInfo info =
            gpu.LatestVoxelConeTracing(VoxelRelightSceneId, view.id);
        ok = ok && out.pending.TryPushBack(info.relightPending) &&
             out.injected.TryPushBack(info.injectedBricks);
        // 프레임 0 opacity atlas와 옮긴 프레임의 갱신 층(36.6c절 BW5c)이다.
        if (ok && step == 0) {
            auto first = handles.Texture(info.atlas);
            const usize resolution = settings.brickPoolResolution;
            ok = first && out.firstAtlas.TryResize(resolution * resolution * resolution * 4) &&
                 device.ReadTexture(first.Value(), 0, 0, out.firstAtlas.View()).IsOk();
            Check(ok, "scene VR first frame opacity atlas reads back");
        }

        if (ok && step == VoxelRelightSceneMoveFrame) {
            out.movedUpdates = static_cast<uint32>(info.updates.Size());
            for (const render::VoxelPageUpdate& update : info.updates) {
                out.movedDynamicUpdates +=
                    update.brick >= render::VoxelDynamicFirstBrick(settings) ? 1u : 0u;
            }
        }
        const bool drained = ok && step > VoxelRelightSceneMoveFrame && info.relightPending == 0;
        if (drained) {
            // 대기가 비었다: 이 프레임의 voxel 자원을 읽는다(장면 V와 같은 readback).
            VoxelSceneViewReadback& voxel = out.voxel;
            const usize resolution = settings.brickPoolResolution;
            const usize texels = resolution * resolution * resolution;
            auto atlas = handles.Texture(info.atlas);
            auto table = handles.Texture(info.pageTable);
            auto radiance = handles.Texture(info.radianceAtlas);
            bool read = info.clipmap != nullptr && atlas && table && radiance;
            Array<uint8>* const materialBytes[3] = {&voxel.albedo, &voxel.normal, &voxel.emissive};
            const usize materialTexelBytes[3] = {4, 4, 8};
            for (uint32 index = 0; read && index < 3; ++index) {
                auto material = handles.Texture(info.materialAtlases[index]);
                read =
                    material &&
                    materialBytes[index]->TryResize(texels * materialTexelBytes[index]) &&
                    device.ReadTexture(material.Value(), 0, 0, materialBytes[index]->View()).IsOk();
            }

            read = read && voxel.atlas.TryResize(texels * 4) &&
                   voxel.pageTable.TryResize(info.clipmap->PageTableTexelCount()) &&
                   voxel.radiance.TryResize(texels * 8) &&
                   device.ReadTexture(atlas.Value(), 0, 0, voxel.atlas.View()).IsOk() &&
                   device
                       .ReadTexture(table.Value(), 0, 0,
                                    Span<uint8>(reinterpret_cast<uint8*>(voxel.pageTable.Data()),
                                                voxel.pageTable.Size() * sizeof(uint32)))
                       .IsOk() &&
                   device.ReadTexture(radiance.Value(), 0, 0, voxel.radiance.View()).IsOk();
            for (uint32 level = 0; read && level < settings.levels; ++level) {
                voxel.origins[level] = info.clipmap->WindowOrigin(level);
            }

            voxel.lights.Clear();
            if (const render::RenderScene* lit = renderer.FindScene(VoxelRelightSceneId)) {
                const render::RenderLightTable& table = lit->Lights();
                for (uint32 row = 0; row < table.RowCount(); ++row) {
                    if (table.IsRowAlive(row)) {
                        (void)voxel.lights.TryPushBack(render::VoxelInjectLightFrom(
                            table.Desc(row), table.LightingColor(row)));
                    }
                }
            }

            if (!read || voxel.lights.IsEmpty()) {
                printf(
                    "    scene VR readback at frame %u: clipmap %d atlas %d table %d radiance %d "
                    "materials %d %d %d lights %u\n",
                    step, info.clipmap != nullptr ? 1 : 0, info.atlas.IsNull() ? 0 : 1,
                    info.pageTable.IsNull() ? 0 : 1, info.radianceAtlas.IsNull() ? 0 : 1,
                    info.materialAtlases[0].IsNull() ? 0 : 1,
                    info.materialAtlases[1].IsNull() ? 0 : 1,
                    info.materialAtlases[2].IsNull() ? 0 : 1,
                    static_cast<uint32>(voxel.lights.Size()));
            }

            Check(read && !voxel.lights.IsEmpty(), "scene VR voxel resources read back");
            out.drainedFrame = step;
            out.present = read;
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok || drained) {
            break;
        }
    }

    printf("    scene VR frames:");
    for (usize index = 0; index < out.pending.Size(); ++index) {
        printf(" %u/%u", out.injected[index], out.pending[index]);
    }

    printf(" (injected/pending)\n");
    close();
}

void RunNoiseScene(graphics::Device& device, Allocator& allocator,
                   render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                   render::ShaderSet& projectShaders, const render::SharedConstantSlotTable& slots,
                   LoadedContent& content, const MaterialMesh& plane,
                   Array<render::RenderHandle>& removals, NoiseSceneReadback& out) noexcept {
    out.size = IntVec2(SceneSize, SceneSize);
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    if (!out.uv.TryResize(pixels * NoiseSceneUvComponents)) {
        Check(false, "the noise LUT scene allocates its reference UVs");
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the noise LUT scene renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    // 내장 팩 noise 텍스처가 장치에서 RenderBase 테이블과 byte 단위로 같은가(11.5절 — 값 대조의
    // 전제).
    {
        const render::BuiltinTexture sources[] = {render::BuiltinTexture::PerlinGradient2D,
                                                  render::BuiltinTexture::PerlinGradient3D};
        const Span<const uint8> tables[] = {render::PerlinGradient2DTexels(),
                                            render::PerlinGradient3DTexels()};
        static_assert(sizeof(sources) / sizeof(sources[0]) == sizeof(tables) / sizeof(tables[0]),
                      "one table per builtin noise texture");
        bool same = content.builtins != nullptr;
        for (usize index = 0; same && index < sizeof(sources) / sizeof(sources[0]); ++index) {
            Array<uint8> bytes(allocator);
            const bool read =
                bytes.TryResize(tables[index].Size()) &&
                device.ReadTexture(content.builtins->Texture(sources[index]), 0, 0, bytes.View())
                    .IsOk();
            same = read && memcmp(bytes.Data(), tables[index].Data(), tables[index].Size()) == 0;
            if (!same) {
                printf("    noise LUT scene: builtin noise texture %u %s\n",
                       static_cast<unsigned>(index),
                       read ? "differs from its table" : "could not be read back");
            }
        }

        Check(same, "the builtin noise textures hold the RenderBase tables on the device");
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdd{render::RenderMeshId{SlotHandle{0, 1}},
                                        MeshDescOf(plane, true)};
    const render::RenderMaterialId section = MaterialIdOf(NoisePlane.material);
    render::RenderInstanceAdd instanceAdd;
    instanceAdd.id = render::RenderInstanceId{SlotHandle{0, 1}};
    instanceAdd.desc.mesh = meshAdd.id;
    instanceAdd.desc.localToWorld = NoisePlane.localToWorld;
    instanceAdd.desc.actorWorldPosition = NoisePlane.localToWorld.GetTranslation();
    instanceAdd.desc.flags = render::RenderInstanceVisible;
    instanceAdd.desc.sectionMaterials = Span<const render::RenderMaterialId>(&section, 1);
    render::ViewDesc views[NoiseSceneViewCount];
    render::ViewDesc& forward = views[NoiseSceneForwardView];
    forward.id = render::ViewId{SlotHandle{NoiseSceneForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = out.size;
    forward.bufferSize = out.size;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    views[NoiseSceneDeferredView] = forward;
    views[NoiseSceneDeferredView].id = render::ViewId{SlotHandle{NoiseSceneDeferredView, 1}};
    views[NoiseSceneDeferredView].renderPath = render::RenderPath::Deferred;
    for (uint64 frame = FirstFrame; frame <= NoiseSceneExportFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = NoiseSceneId;
        packet.views = Span<const render::ViewDesc>(views, NoiseSceneViewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&instanceAdd, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[NoiseSceneViewCount] = {};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, NoiseSceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, NoiseSceneId, outputs,
                                    frameRetired)
                     .IsOk() &&
                 outputs.Size() == NoiseSceneViewCount;
            Check(ok,
                  "the noise LUT scene applies, uploads and adds the scene passes of two views");
            if (!ok) {
                printf("    noise LUT scene frame %llu: graph '%.*s'\n",
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            if (ok && frame == NoiseSceneExportFrame) {
                ReferenceNoiseUv(renderer.Views()[NoiseSceneForwardView].view, out.uv);
                ok = ExportNoiseSceneFrame(graph, outputs[NoiseSceneForwardView],
                                           outputs[NoiseSceneDeferredView], exported);
                Check(ok, "the noise LUT scene outputs export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the noise LUT scene graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the noise LUT scene frame");
        if (ok && frame == NoiseSceneExportFrame) {
            ReadNoiseSceneFrame(device, handles, exported, out);
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    close();
}

// ---------------------------------------------------------------------------------------------
// 장면 G(32.3절 RS9a1 — shading model)
// ---------------------------------------------------------------------------------------------

// 장면 G 큐브다(카메라 +X를 본다): GBuffer D 모델 넷은 400 cm 앞 2 × 2, DefaultLit은 그 뒤
// 가운데다. 기울여 면 셋이 보이고 스치는 각 면이 생긴다. 순서는 ShadingModelCube* 번호다.
constexpr double ShadingModelCubeScale = 0.8;
const SceneInstance ShadingModelCubes[ShadingModelCubeCount] = {
    {Shape::Cube, TestMaterial::ClearCoat,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(25.0, 35.0, 15.0), Vec3d(400.0, -110.0, 70.0))},
    {Shape::Cube, TestMaterial::Subsurface,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(-20.0, -30.0, 10.0), Vec3d(400.0, 110.0, 70.0))},
    {Shape::Cube, TestMaterial::TwoSidedFoliage,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(15.0, -40.0, -20.0), Vec3d(400.0, -110.0, -70.0))},
    {Shape::Cube, TestMaterial::Cloth,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(-25.0, 25.0, -10.0), Vec3d(400.0, 110.0, -70.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(20.0, 45.0, 0.0), Vec3d(650.0, 0.0, 0.0))}};
// 장면 R(34.2절 RS10b — screen-space 반사)이다: 바닥 둘(왼쪽 거울 M_SsrMirror roughness 0.05,
// 오른쪽 M_LitConstant roughness 0.45 — Medium 품질 fade가 0.3에서 0, contact shadow 시전 끔 —
// 34.4절 RS10e1 GBuffer A.a 비트)과 그 위 Unlit 큐브 셋,
// 바닥 끝 뒤의 Unlit 벽이다(벽 반사는 짧은 ray라 Low 8 step도 맞는 픽셀이 많다).
constexpr uint32 ScreenSpaceReflectionInstanceCount = 6;
// 장면 R 마지막 프레임 export 수다(SSR·깊이·velocity — 시간 필터 출력은 렌더러가 history로 이미
// export해 RendererGpu::LatestScreenSpaceReflectionHistory로 읽는다, 34.2절 RS10c).
constexpr uint32 ScreenSpaceReflectionExportCount = 3;
const SceneInstance ScreenSpaceReflectionInstances[ScreenSpaceReflectionInstanceCount] = {
    {Shape::Cube, TestMaterial::SsrMirror,
     Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, -100.0, -120.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, 100.0, -120.0)),
     false, true},
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(0.0, 20.0, 0.0), Vec3d(450.0, -90.0, -80.0))},
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(0.0, -15.0, 0.0), Vec3d(600.0, 40.0, -80.0))},
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.5, 0.5, 1.2), Rotator<double>(0.0, 0.0, 0.0), Vec3d(700.0, -150.0, -60.0))},
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.2, 4.0, 1.6), Rotator<double>(0.0, 0.0, 0.0), Vec3d(820.0, 0.0, -40.0))}};
// 장면 T(34.2절 RS10e2 — contact shadow)다: 바닥 둘(왼쪽 M_LitConstant, 오른쪽 M_Subsurface — 감쇠
// 수신자), 그 위 M_LitConstant 큐브 셋(시전, contact 시전 끔, 그림자 맵 없음 — 그림자 맵이 가리지
// 않아 비시전 세기의 가림이 보인다, 두 바닥에 걸친다)과 뒤 벽이다. 광원은 장면 G directional(먼 쪽
// 위 — 그림자가 카메라 쪽으로 진다)이다.
constexpr uint32 ContactShadowInstanceCount = 6;
const SceneInstance ContactShadowInstances[ContactShadowInstanceCount] = {
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, -100.0, -120.0))},
    {Shape::Cube, TestMaterial::Subsurface,
     Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, 100.0, -120.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(0.0, 20.0, 0.0), Vec3d(450.0, -110.0, -95.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(0.0, -15.0, 0.0), Vec3d(620.0, -60.0, -95.0)),
     false, true},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.7, 0.7, 0.7), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, 20.0, -85.0)), false,
     false, true},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.2, 4.0, 1.6), Rotator<double>(0.0, 0.0, 0.0), Vec3d(820.0, 0.0, -40.0))}};
// 장면 T 판의 contact 설정이다: 화면 길이 판(0.25, 시전 0.5·비시전 1)과 WS 길이 판(80 cm, 시전 1·
// 비시전 0.6)이다.
constexpr float ContactSceneScreenLength = 0.25f;
constexpr float ContactSceneScreenCasting = 0.5f;
constexpr float ContactSceneScreenNonCasting = 1.0f;
constexpr float ContactSceneWorldLength = 80.0f;
constexpr float ContactSceneWorldCasting = 1.0f;
constexpr float ContactSceneWorldNonCasting = 0.6f;
// 장면 T 반투명 판(34.4절 RS10f)이다: 바닥 둘·뒤 벽과 그림자 맵 없는 선반(배경 — 판 없는 판은 이
// 넷)에 카메라를 보는 Additive 세로 판(선반 바로 아래 — 머티리얼은 판마다 켬·끔)을 더한다.
// directional은 카메라 쪽 위에서 비춰(판 면이 빛을 받는다 — 장면 T 기본 directional은 먼 쪽이라
// 카메라 쪽 면이 어둡다) contact ray가 위·카메라 쪽으로 가 선반 밑을 지난다. 광원 contact 길이는
// 0이다(불투명 배경은 contact가 없다).
constexpr uint32 ContactShadowTranslucentBackgroundCount = 4;
const SceneInstance ContactShadowTranslucentInstances[ContactShadowTranslucentBackgroundCount + 1] =
    {{Shape::Cube, TestMaterial::LitConstant,
      Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, -100.0, -120.0))},
     {Shape::Cube, TestMaterial::Subsurface,
      Place(Vec3d(6.0, 2.0, 0.04), Rotator<double>(0.0, 0.0, 0.0), Vec3d(500.0, 100.0, -120.0))},
     {Shape::Cube, TestMaterial::LitConstant,
      Place(Vec3d(0.4, 1.2, 0.05), Rotator<double>(0.0, 0.0, 0.0), Vec3d(290.0, 0.0, -40.0)), false,
      false, true},
     {Shape::Cube, TestMaterial::LitConstant,
      Place(Vec3d(0.2, 4.0, 1.6), Rotator<double>(0.0, 0.0, 0.0), Vec3d(820.0, 0.0, -40.0))},
     {Shape::Cube, TestMaterial::TranslucentContactOff,
      Place(Vec3d(0.02, 0.9, 0.6), Rotator<double>(0.0, 0.0, 0.0), Vec3d(300.0, 0.0, -75.0))}};
// 반투명 판들의 directional 방향(광원 쪽 — 카메라 쪽 위, 정규화 전)과 광원 세기다.
constexpr double ContactSceneTranslucentLightDirection[3] = {-0.5, 0.2, 0.84};
constexpr float ContactSceneTranslucentCasting = 1.0f;
constexpr float ContactSceneTranslucentNonCasting = 0.6f;

// DefaultLit만 보는 Deferred view(32.3절 (d))의 카메라 y와 그 앞 큐브다(장면 G 큐브는 그 view 밖).
constexpr double ShadingModelLoneViewY = 5000.0;
const SceneInstance ShadingModelLoneCube{
    Shape::Cube, TestMaterial::LitConstant,
    Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
          Rotator<double>(20.0, 45.0, 0.0), Vec3d(400.0, ShadingModelLoneViewY, 0.0))};
// 장면 G 큐브 다섯 + (외톨이 큐브 또는 장면 I 투과 판 둘 — 32.7.7절)이다.
constexpr uint32 ShadingModelInstanceCount = ShadingModelCubeCount + 2;
// 장면 H 큐브다(32.4절 RS9a2b2 — 순서는 ClearCoatNormalCube*): 아래 법선 출력 큐브는 장면 G
// ClearCoat 큐브 자리·회전, 출력 없는 큐브는 장면 G Subsurface 큐브 자리·회전이다.
const SceneInstance ClearCoatNormalCubes[ClearCoatNormalCubeCount] = {
    {Shape::Cube, TestMaterial::ClearCoatBottomNormal,
     ShadingModelCubes[ShadingModelCubeClearCoat].localToWorld},
    {Shape::Cube, TestMaterial::ClearCoatNoBottomNormal,
     ShadingModelCubes[ShadingModelCubeSubsurface].localToWorld}};
// 장면 J 큐브다(32.10절 RS9b5a — 순서는 EyeCube*): 장면 G ClearCoat·Subsurface 큐브 자리·회전.
const SceneInstance EyeCubes[EyeCubeCount] = {
    {Shape::Cube, TestMaterial::Eye, ShadingModelCubes[ShadingModelCubeClearCoat].localToWorld},
    {Shape::Cube, TestMaterial::EyeNoTangent,
     ShadingModelCubes[ShadingModelCubeSubsurface].localToWorld}};
// 장면 K 큐브다(32.11절 RS9c — 순서는 HairCube*): 장면 G ClearCoat·Subsurface 큐브 자리·회전.
// contact shadow 시전을 끈다(그림자 없는 directional에도 Hair는 묵시 길이로 추적한다 — 34.2절
// RS10e2, UE. 비시전 세기 0이라 Hair 조명 CPU 대조가 contact와 무관하다).
const SceneInstance HairCubes[HairCubeCount] = {
    {Shape::Cube, TestMaterial::Hair, ShadingModelCubes[ShadingModelCubeClearCoat].localToWorld,
     false, true},
    {Shape::Cube, TestMaterial::HairRough,
     ShadingModelCubes[ShadingModelCubeSubsurface].localToWorld, false, true}};
// 장면 L 큐브다(32.12절 RS9d2 — 순서는 ThinCube*): 배경 LitConstant 둘은 ThinTranslucent 큐브와
// 같은 카메라 광선 위 뒤쪽(거리 550 cm, 두 배 크기 — 앞 큐브를 덮는다)이다.
const SceneInstance ThinCubes[ThinCubeCount] = {
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(2.0, 2.0, 2.0), Rotator<double>(20.0, 45.0, 0.0), Vec3d(650.0, -201.67, 0.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(2.0, 2.0, 2.0), Rotator<double>(20.0, 45.0, 0.0), Vec3d(650.0, 201.67, 0.0))},
    {Shape::Cube, TestMaterial::ThinTranslucent,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(25.0, 35.0, 15.0), Vec3d(400.0, -110.0, 0.0))},
    {Shape::Cube, TestMaterial::ThinTranslucentAfterDof,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(-20.0, -30.0, 10.0), Vec3d(400.0, 110.0, 0.0))}};
// 장면 M 큐브다(32.13절 RS9d3a — 순서는 WaterCube*): 배경은 장면 L과 같고 물 큐브는 ThinTranslucent
// 큐브 자리다.
const SceneInstance WaterCubes[WaterCubeCount] = {
    ThinCubes[0],
    ThinCubes[1],
    {Shape::Cube, TestMaterial::Water,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(25.0, 35.0, 15.0), Vec3d(400.0, -110.0, 0.0))},
    {Shape::Cube, TestMaterial::WaterRefract,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           Rotator<double>(-20.0, -30.0, 10.0), Vec3d(400.0, 110.0, 0.0))}};
// 장면 J 켬 갈래 큐브다(32.10.4절 RS9b5b — 설정 켬 프로젝트, 순서는 EyeCube*).
const SceneInstance EyeIrisNormalCubes[EyeCubeCount] = {
    {Shape::Cube, TestMaterial::EyeIrisNormal,
     ShadingModelCubes[ShadingModelCubeClearCoat].localToWorld},
    {Shape::Cube, TestMaterial::EyeIrisNormalNone,
     ShadingModelCubes[ShadingModelCubeSubsurface].localToWorld}};
// 장면 I 큐브다(32.6.12절 RS9b1b4b — 순서는 SubsurfaceProfileCube*): 장면 G D 모델 넷의 자리·회전.
// 단 B 큐브(SP_SkinCustom)는 -X 면 법선이 카메라와 point 광원의 half vector가 되게 돌려(32.6.13절
// RS9b2a) 그 면에 반사 하이라이트가 생긴다 — 이중 lobe와 단일 lobe의 차가 보이는 자리다.
constexpr Rotator<double> SubsurfaceProfileHighlightRotation(0.0, 21.6, 0.0);
// 반투명 profile 큐브(32.6.17절 RS9b2b3)도 장면 G DefaultLit 큐브 자리에서 -X 면 법선이 그 면
// 중심의 카메라·point 광원 half vector가 되게 돈다(기본 profile lobe 차가 하이라이트에서만 보인다).
constexpr Rotator<double> SubsurfaceTranslucentHighlightRotation(-7.6, 4.4, 0.0);
const SceneInstance SubsurfaceProfileCubes[SubsurfaceProfileCubeCount] = {
    {Shape::Cube, TestMaterial::ProfileSkinDefault, ShadingModelCubes[0].localToWorld},
    {Shape::Cube, TestMaterial::ProfileSkinCustom,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           SubsurfaceProfileHighlightRotation, Vec3d(400.0, 110.0, 70.0))},
    {Shape::Cube, TestMaterial::ProfileNone, ShadingModelCubes[2].localToWorld},
    {Shape::Cube, TestMaterial::ProfileBelowThreshold, ShadingModelCubes[3].localToWorld},
    {Shape::Cube, TestMaterial::ProfileTranslucent,
     Place(Vec3d(ShadingModelCubeScale, ShadingModelCubeScale, ShadingModelCubeScale),
           SubsurfaceTranslucentHighlightRotation, Vec3d(650.0, 0.0, 0.0))}};
// 장면 I 투과 프레임의 얇은 profile 판(32.6.19절·32.7절 — 큐브 다섯 뒤 instance,
// M_ProfileSkinDefault)의 경우마다 배치다.
SceneInstance SubsurfaceTransmissionPlateInstance(uint32 transmissionCase) noexcept {
    return SceneInstance{Shape::Cube, TestMaterial::ProfileSkinDefault,
                         Place(Vec3d(SubsurfaceTransmissionPlateThickness(transmissionCase),
                                     SubsurfaceTransmissionPlateExtent(transmissionCase),
                                     SubsurfaceTransmissionPlateExtent(transmissionCase)),
                               SubsurfaceTransmissionPlateRotation(transmissionCase),
                               SubsurfaceTransmissionPlatePosition(transmissionCase))};
}

// 두께 계단 경우의 판 B(M_ProfileTransmission — 32.7.7절)다.
SceneInstance SubsurfaceTransmissionPlateBInstance() noexcept {
    return SceneInstance{Shape::Cube, TestMaterial::ProfileTransmission,
                         Place(Vec3d(SubsurfaceTransmissionPlateBThickness,
                                     SubsurfaceTransmissionPlateExtent(TransmissionCaseSteps),
                                     SubsurfaceTransmissionPlateExtent(TransmissionCaseSteps)),
                               SubsurfaceTransmissionPlateRotation(TransmissionCaseSteps),
                               Vec3d(SubsurfaceTransmissionPlateBPosition[0],
                                     SubsurfaceTransmissionPlateBPosition[1],
                                     SubsurfaceTransmissionPlateBPosition[2]))};
}

static_assert(SubsurfaceTransmissionInstanceCount <= ShadingModelInstanceCount,
              "the transmission plate fits the scene G instance table");

// 장면 G 광원이다: directional은 큐브 뒤 위에서 와(광원 쪽 (1, 0.35, 0.45)) 카메라가 보는 면이 뒷면
// 투과를 받고, 역제곱 point는 카메라 쪽 위에서 정면을 비춘다. shadows면 둘 다 그림자를 만든다.
// kind가 캡슐(장면 N — 32.14절 RS9e1)·rect(장면 O — RS9e2b)면 point 자리가 그 광원이다.
render::RenderLightDesc ShadingModelLight(uint32 index, bool shadows,
                                          ShadingModelSceneKind kind) noexcept {
    render::RenderLightDesc desc;
    desc.castShadows = shadows;
    if (index == ShadingModelLightDirectional) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(1.0, 0.35, 0.45).TryNormalize().Value();
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.color = Vec3d(2.0, 1.9, 1.7);
    } else {
        desc.position = Vec3d(CameraX + 40.0, -80.0, 140.0);
        desc.attenuationRadius = 2000.0;
        desc.sourceRadius = 3.0f;
        desc.color = Vec3d(180000.0, 170000.0, 160000.0);
        if (kind == ShadingModelSceneKind::Capsule) {
            desc.sourceLength = CapsuleSceneSourceLength;
            desc.tangent =
                Vec3d(CapsuleSceneTangent[0], CapsuleSceneTangent[1], CapsuleSceneTangent[2]);
        } else if (kind == ShadingModelSceneKind::IesPoint || kind == ShadingModelSceneKind::Spot ||
                   kind == ShadingModelSceneKind::IesSpot ||
                   kind == ShadingModelSceneKind::LightFunctionPoint ||
                   kind == ShadingModelSceneKind::LightFunctionSpot ||
                   kind == ShadingModelSceneKind::LightFunctionFade ||
                   kind == ShadingModelSceneKind::LightFunctionIncompatible) {
            // 장면 P point·spot은 큐브 중심을 향한다(IES 틀 — direction은 비추는 방향의 반대).
            const Vec3d target(RectSceneTarget[0], RectSceneTarget[1], RectSceneTarget[2]);
            desc.direction = (desc.position - target).TryNormalize().Value();
            desc.tangent =
                (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                    .TryNormalize()
                    .Value();
            if (kind != ShadingModelSceneKind::IesPoint &&
                kind != ShadingModelSceneKind::LightFunctionPoint) {
                desc.kind = render::RenderLightKind::Spot;
                const double cosOuter = math::Cos(math::DegreesToRadians(IesSceneSpotOuterDegrees));
                const double cosInner = math::Cos(math::DegreesToRadians(IesSceneSpotInnerDegrees));
                desc.cosOuterCone = static_cast<float>(cosOuter);
                desc.invCosConeDifference = static_cast<float>(1.0 / (cosInner - cosOuter));
            }
        } else if (kind == ShadingModelSceneKind::Rect ||
                   kind == ShadingModelSceneKind::RectBarnDoor ||
                   kind == ShadingModelSceneKind::RectTexture ||
                   kind == ShadingModelSceneKind::RectTextureScaled ||
                   kind == ShadingModelSceneKind::IesRect ||
                   kind == ShadingModelSceneKind::LightFunctionRect) {
            // 면이 큐브 중심을 비춘다(direction은 비추는 방향의 반대).
            const Vec3d target(RectSceneTarget[0], RectSceneTarget[1], RectSceneTarget[2]);
            desc.kind = render::RenderLightKind::Rect;
            desc.direction = (desc.position - target).TryNormalize().Value();
            desc.tangent =
                (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                    .TryNormalize()
                    .Value();
            desc.sourceRadius = RectSceneHalfWidth;
            desc.sourceLength = RectSceneHalfHeight;
            desc.color =
                desc.color * (1.0 / (0.5 * 4.0 * RectSceneHalfWidth * RectSceneHalfHeight));
            if (kind == ShadingModelSceneKind::RectBarnDoor) {
                desc.rectBarnCosAngle =
                    static_cast<float>(math::Cos(math::DegreesToRadians(RectSceneBarnDoorDegrees)));
                desc.rectBarnLength = RectSceneBarnDoorLength;
            }
        }
    }

    return desc;
}

// 장면 O 텍스처 판(32.14.5절 RS9e2c)이면 rect 광원에 체커 source texture와 배율·offset을 싣는다.
void ApplyRectSceneTexture(const LoadedContent& content, ShadingModelSceneKind kind,
                           render::RenderLightDesc& desc) noexcept {
    if ((kind != ShadingModelSceneKind::RectTexture &&
         kind != ShadingModelSceneKind::RectTextureScaled) ||
        desc.kind != render::RenderLightKind::Rect) {
        return;
    }

    const UploadedTexture& texture = content.checkerTexture;
    const float* scaleOffset = kind == ShadingModelSceneKind::RectTexture
                                   ? RectSceneTextureScaleOffset
                                   : RectSceneTextureScaledScaleOffset;
    desc.rectSourceTexture = render::RenderTextureRef{texture.handle.slot};
    desc.rectSourceTextureMips = texture.mips;
    desc.rectSourceTextureSize[0] = texture.extent.x;
    desc.rectSourceTextureSize[1] = texture.extent.y;
    desc.rectSourceTextureSwizzle = texture.swizzle;
    for (uint32 index = 0; index < 4; ++index) {
        desc.rectSourceTextureScaleOffset[index] = scaleOffset[index];
    }
}

// 장면 Q 무늬·상수 머티리얼의 emissive다(원본 M_LightFunctionPattern·M_LightFunctionConstant).
Vec3d LightFunctionPatternEmissive(const Vec3d& lightVector) noexcept {
    return Vec3d(math::Abs(lightVector.x), math::Abs(lightVector.y), math::Abs(lightVector.z));
}

Vec3d LightFunctionConstantEmissive(const Vec3d&) noexcept {
    return Vec3d(0.25, 0.25, 0.25);
}

// 장면 Q(32.14.7절 RS9e4)면 광원에 그 판의 광원 함수를 싣는다: point 판은 point 무늬·directional
// 상수, spot 판은 spot·directional 모두 무늬(slot 공유), rect 판은 무늬(cone 30°), fade 판은 spot
// 무늬(짧은 fade), 비호환 판은 spot에 TextureCoordinate 머티리얼(렌더러가 빼므로 CPU 참조에
// 없다)이다.
void ApplyLightFunctionScene(ShadingModelSceneReadback& out,
                             render::RenderLightDesc& desc) noexcept {
    const ShadingModelSceneKind kind = out.kind;
    const bool scene = kind == ShadingModelSceneKind::LightFunctionPoint ||
                       kind == ShadingModelSceneKind::LightFunctionSpot ||
                       kind == ShadingModelSceneKind::LightFunctionRect ||
                       kind == ShadingModelSceneKind::LightFunctionFade ||
                       kind == ShadingModelSceneKind::LightFunctionIncompatible;
    if (!scene) {
        return;
    }

    const bool directional = desc.kind == render::RenderLightKind::Directional;
    TestMaterial material = TestMaterial::LightFunctionPattern;
    if (directional) {
        if (kind == ShadingModelSceneKind::LightFunctionPoint) {
            material = TestMaterial::LightFunctionConstant;
        } else if (kind != ShadingModelSceneKind::LightFunctionSpot) {
            return;
        }
    } else if (kind == ShadingModelSceneKind::LightFunctionIncompatible) {
        material = TestMaterial::LightFunctionCoordinate;
    }

    desc.lightFunctionMaterial = MaterialIdOf(material);
    if (kind == ShadingModelSceneKind::LightFunctionRect) {
        desc.lightFunctionConeTan = static_cast<float>(
            math::Tan(math::DegreesToRadians(LightFunctionSceneRectConeDegrees)));
    } else if (kind == ShadingModelSceneKind::LightFunctionFade) {
        desc.lightFunctionFadeDistance = LightFunctionSceneFadeDistance;
        desc.lightFunctionDisabledBrightness = LightFunctionSceneDisabledBrightness;
    }

    // CPU slot(무늬·상수)은 판마다 한 번 만든다(비호환 머티리얼은 렌더러 배정 밖이라 넣지 않는다).
    if (!out.lightFunctionsPresent) {
        out.lightFunctions[0].material = MaterialIdOf(TestMaterial::LightFunctionPattern);
        out.lightFunctions[1].material = MaterialIdOf(TestMaterial::LightFunctionConstant);
        const bool built =
            BuildReferenceLightFunctionSlot(&LightFunctionPatternEmissive, out.lightFunctions[0]) &&
            BuildReferenceLightFunctionSlot(&LightFunctionConstantEmissive, out.lightFunctions[1]);
        Check(built, "scene Q CPU light function slots allocate");
        out.lightFunctionsPresent = built;
    }
}

// 장면 P(32.14.6절 RS9e3)면 point 자리 광원에 그 판의 IES profile을 싣고 CPU 참조 texel을 둔다:
// point는 축 대칭 고리, spot은 사분면 십자, rect는 대칭 없음 profile이다.
void ApplyIesSceneProfile(const LoadedContent& content, ShadingModelSceneReadback& out,
                          render::RenderLightDesc& desc) noexcept {
    uint32 profile = IesSceneProfileCount;
    if (out.kind == ShadingModelSceneKind::IesPoint) {
        profile = 0;
    } else if (out.kind == ShadingModelSceneKind::IesSpot) {
        profile = 1;
    } else if (out.kind == ShadingModelSceneKind::IesRect) {
        profile = 2;
    }

    if (profile == IesSceneProfileCount || desc.kind == render::RenderLightKind::Directional) {
        return;
    }

    const UploadedTexture& texture = content.iesTextures[profile];
    const Array<float>* values = content.iesValues[profile];
    Check(!texture.handle.IsNull() && values != nullptr &&
              texture.extent.x == IesSceneProfileSide && texture.extent.y == IesSceneProfileSide &&
              values->Size() == usize{IesSceneProfileSide} * IesSceneProfileSide,
          "scene P IES profile is the 256 x 256 cooked profile with CPU texels");
    if (texture.handle.IsNull() || values == nullptr) {
        return;
    }

    desc.iesTexture = render::RenderTextureRef{texture.handle.slot};
    desc.iesTextureMips = texture.mips;
    out.lightProfile.texture = desc.iesTexture;
    out.lightProfile.width = texture.extent.x;
    out.lightProfile.height = texture.extent.y;
    out.lightProfile.values.Clear();
    out.lightProfilePresent = out.lightProfile.values.TryAppend(values->View()).IsOk();
    Check(out.lightProfilePresent, "scene P IES profile texels copy");
}

// 장면 O 텍스처 판의 CPU atlas다: 체커(16 × 16 사분면, 선형 값 = sRGB 0·255)를 렌더러와 같은
// 배치·채움·필터로 만든다. GLES 장치는 셰이더가 source texture를 읽지 않아 만들지 않는다.
void BuildRectSceneAtlas(const graphics::Device& device, const LoadedContent& content,
                         ShadingModelSceneReadback& out) noexcept {
    out.rectAtlasPresent = false;
    const bool textured = out.kind == ShadingModelSceneKind::RectTexture ||
                          out.kind == ShadingModelSceneKind::RectTextureScaled;
    if (!textured || device.Info().backend == graphics::Backend::OpenGL) {
        return;
    }

    const UploadedTexture& texture = content.checkerTexture;
    const graphics::ChannelSwizzle& swizzle = texture.swizzle;
    const bool rgbIdentity = swizzle.red == graphics::SwizzleSource::Red &&
                             swizzle.green == graphics::SwizzleSource::Green &&
                             swizzle.blue == graphics::SwizzleSource::Blue;
    Check(!texture.handle.IsNull() && texture.mips == 1 && rgbIdentity &&
              texture.extent.x == static_cast<uint32>(TestTextureTexels) &&
              texture.extent.y == static_cast<uint32>(TestTextureTexels),
          "scene O checker source texture is the 16 x 16 quadrant texture without mips");
    constexpr uint32 Side = static_cast<uint32>(TestTextureTexels);
    Vec3d checker[Side * Side];
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const float* color =
                CheckerQuadrants[(x >= Side / 2 ? 1u : 0u) + (y >= Side / 2 ? 2u : 0u)];
            checker[y * Side + x] = Vec3d(color[0], color[1], color[2]);
        }
    }

    const float* scaleOffset = out.kind == ShadingModelSceneKind::RectTexture
                                   ? RectSceneTextureScaleOffset
                                   : RectSceneTextureScaledScaleOffset;
    out.rectAtlasPresent = BuildReferenceRectAtlas(Span<const Vec3d>(checker, Side * Side), Side,
                                                   Side, scaleOffset, out.rectAtlas);
    Check(out.rectAtlasPresent, "scene O CPU source texture atlas builds");
}

// 장면 G view 순서다: Forward+, 같은 카메라 Deferred, DefaultLit만 보는 Deferred.
constexpr uint32 ShadingModelForwardView = 0;
constexpr uint32 ShadingModelDeferredView = 1;
constexpr uint32 ShadingModelLoneView = 2;
constexpr uint32 ShadingModelViewCount = 3;
// 장면 G 프레임이다: 더함 → 직접광(그림자 없음) → 그림자 켬 → 그림자 프레임 → 광원 빼고 sky light
// → 간접광 프레임.
constexpr uint64 ShadingModelDirectFrame = FirstFrame + 1;
constexpr uint64 ShadingModelShadowFrame = FirstFrame + 2;
constexpr uint64 ShadingModelShadowedFrame = FirstFrame + 3;
constexpr uint64 ShadingModelSkyFrame = FirstFrame + 4;
constexpr uint64 ShadingModelIndirectFrame = FirstFrame + 5;
// 장면 I만: 투과 프레임(32.6.19절 RS9b2c1)이다 — sky light를 끄고 얇은 profile 판과 투과
// directional을 더하고, 다음 프레임에 읽고, 그다음 프레임에 같은 광원의 투과를 끄고 읽는다.
constexpr uint64 ShadingModelTransmissionSetupFrame = FirstFrame + 6;
constexpr uint64 ShadingModelTransmissionFrame = FirstFrame + 7;
constexpr uint64 ShadingModelTransmissionOffFrame = FirstFrame + 8;
// 장면 I만: spot·point 투과 프레임(32.7절 RS9b2c2)이다 — 광원을 바꾸고 판을 그 배치로 옮긴 다음
// 프레임에 읽는다.
constexpr uint64 ShadingModelSpotSetupFrame = FirstFrame + 9;
constexpr uint64 ShadingModelSpotFrame = FirstFrame + 10;
constexpr uint64 ShadingModelPointSetupFrame = FirstFrame + 11;
constexpr uint64 ShadingModelPointFrame = FirstFrame + 12;
// 장면 I만: point 퇴화 축 투과 프레임(32.7.6절 — 판 아래 point)이다.
constexpr uint64 ShadingModelPointAxisSetupFrame = FirstFrame + 13;
constexpr uint64 ShadingModelPointAxisFrame = FirstFrame + 14;
// 장면 I만: 두께 계단 투과 프레임(32.7.7절 RS9b2c3a — directional, 판 A·B)이다.
constexpr uint64 ShadingModelStepsSetupFrame = FirstFrame + 15;
constexpr uint64 ShadingModelStepsFrame = FirstFrame + 16;
// 장면 I만: cascade 전환 투과 프레임(32.7.8절 RS9b2c3b1 — directional 단 둘)이다.
constexpr uint64 ShadingModelCascadeSetupFrame = FirstFrame + 17;
constexpr uint64 ShadingModelCascadeFrame = FirstFrame + 18;
// 장면 I만: point 면 경계 투과 프레임(32.7.9절 RS9b2c3b2)이다.
constexpr uint64 ShadingModelPointEdgeSetupFrame = FirstFrame + 19;
constexpr uint64 ShadingModelPointEdgeFrame = FirstFrame + 20;
// 장면 I만: sky atmosphere·height fog를 켜고 graph pass 순서만 보는 프레임이다(32.6.13절 RS9b2b —
// 재합성 자리, 픽셀은 대조하지 않는다).
constexpr uint64 ShadingModelPassOrderFrame = FirstFrame + 21;
// 장면 I만: Burley 품질 history 수명 프레임(32.9.5절 RS9b4b2)이다 — FullRes Burley 둘(첫 프레임은
// history 없음, 둘째는 이어 씀), 강제 분리형(history를 버린다), Burley(다시 없음), cut
// Burley(UE처럼 이어 씀), HalfRes Burley(산란 extent가 달라 없음) 순이다.
constexpr uint64 ShadingModelBurleyFirstFrame = FirstFrame + 22;
constexpr uint64 ShadingModelBurleyContinueFrame = FirstFrame + 23;
constexpr uint64 ShadingModelBurleySeparableFrame = FirstFrame + 24;
constexpr uint64 ShadingModelBurleyRestartFrame = FirstFrame + 25;
constexpr uint64 ShadingModelBurleyCutFrame = FirstFrame + 26;
constexpr uint64 ShadingModelBurleyExtentFrame = FirstFrame + 27;
// history r(이동 평균 표본 수 ÷ 64)로 이어 썼는지 본다: history 없이 8표본이면 0.2 × 8 ÷ 64 =
// 0.025(RGBA16Float 허용 안), 직전 history(정지 카메라 — 같은 texel)를 이어 쓰면 0.8 × 직전 r + 0.2
// × N ÷ 64 ≥ 0.045다. 이어 쓴 판정 문턱과 프레임마다 그런 픽셀의 최소 수다.
constexpr double BurleyFreshHistoryR = 0.025;
constexpr double BurleyFreshHistoryTolerance = 1.0e-3;
constexpr double BurleyContinuedHistoryR = 0.04;
constexpr uint32 BurleyMinimumHistoryPixels = 64;
// HalfRes Burley 프레임의 subpixel 문턱이다(중심 CDF ≤ 1인 모든 산란 픽셀이 passthrough가 아니다).
constexpr float BurleyExtentFrameThreshold = 2.0f;
// Burley 첫 프레임 export 수(GBuffer A·B·C·D, 조명 뒤 색, 깊이, Setup, SubpassOne, profile id
// cache와 타일 종류 OR·목록·개수)다.
constexpr uint32 BurleyTextureExportCount = 9;
constexpr uint32 BurleyBufferExportCount = 3;
// 장면 I는 view 자리 2를 산란 끔 Deferred view(같은 카메라, subsurfaceEnable 거짓)로 쓴다.
constexpr uint32 SubsurfaceScatterOffView = ShadingModelLoneView;
// pass 순서 대조의 렌더러 pass 이름이다(Renderer/Private의 TraceScopeName 값).
constexpr const char* DeferredLightingPassLabel = "Renderer.DeferredLighting";
// 반사 합성 pass(34.2절 RS10a — 조명 pass 바로 뒤)다.
constexpr const char* ReflectionEnvironmentPassLabel = "Renderer.ReflectionEnvironment";
constexpr const char* SubsurfaceRecombinePassLabel = "Renderer.SubsurfaceRecombine";
constexpr const char* SkyAtmospherePassLabel = "Renderer.SkyAtmosphere";
constexpr const char* HeightFogPassLabel = "Renderer.HeightFog";

// 픽셀 중심 광선의 CPU 기하다(32.3절 — 큐브 × 8 + local 면 번호, world 위치·법선, 카메라 쪽,
// 뒷면이면 directional 쪽으로 큐브를 지나는 거리). instances는 큐브(id 순)다.
void ReferenceShadingModelPixels(const render::RenderView& view,
                                 Span<const SceneInstance> instances, const Vec3d& towardLight,
                                 Array<ShadingModelPixel>& out) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    Mat4d inverses[ShadingModelInstanceCount];
    if (instances.Size() > ShadingModelInstanceCount) {
        Check(false, "scene G CPU geometry instances fit the instance table");
        return;
    }

    for (usize index = 0; index < instances.Size(); ++index) {
        inverses[index] = (instances[index].localToWorld * toCameraRelative).TryInverse().Value();
    }

    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < view.bufferSize.x; ++x) {
            ShadingModelPixel& pixel = out[static_cast<usize>(y) * view.bufferSize.x + x];
            pixel = ShadingModelPixel{};
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            double bestT = 1e300;
            Vec3d bestLocal;
            for (usize index = 0; index < instances.Size(); ++index) {
                double u = 0.0;
                double v = 0.0;
                Vec3d localNormal;
                if (IntersectMesh(instances[index].shape, inverses[index].TransformPoint(origin),
                                  inverses[index].TransformVector(direction), false, frontSign,
                                  bestT, u, v, &localNormal)) {
                    pixel.id = static_cast<uint32>(index) * 8;
                    bestLocal = localNormal.TryNormalize().Value();
                    pixel.normal = instances[index]
                                       .localToWorld.TransformVector(localNormal)
                                       .TryNormalize()
                                       .Value();
                }
            }

            if (pixel.id == ShadingModelSceneMiss) {
                continue;
            }

            // local 면 번호(주축 × 2 + 부호)다 — 기운 큐브의 면을 가른다.
            const double ax = math::Abs(bestLocal.x);
            const double ay = math::Abs(bestLocal.y);
            const double az = math::Abs(bestLocal.z);
            const uint32 axis = ax >= ay && ax >= az ? 0u : (ay >= az ? 1u : 2u);
            pixel.id += axis * 2 + (bestLocal[axis] > 0.0 ? 1u : 0u);
            pixel.tangent = instances[pixel.id / 8]
                                .localToWorld.TransformVector(FaceTangent(bestLocal))
                                .TryNormalize()
                                .Value();
            const Vec3d translated = origin + direction * bestT;
            pixel.position = translated + view.cameraLocation;
            pixel.toCamera = (direction * -1.0).TryNormalize().Value();
            if (Dot(pixel.normal, towardLight) < 0.0) {
                // 뒷면: 광원 쪽으로 큐브 안을 지나 나가는 면까지의 거리다(양면 교차).
                const usize cube = pixel.id / 8;
                const Vec3d start = translated + towardLight * 0.01;
                double exitT = 1e300;
                double u = 0.0;
                double v = 0.0;
                if (IntersectMesh(instances[cube].shape, inverses[cube].TransformPoint(start),
                                  inverses[cube].TransformVector(towardLight), true, frontSign,
                                  exitT, u, v)) {
                    pixel.thickness = exitT;
                }
            }
        }
    }
}

// 렌더러 출력 가운데 view id의 것이다(없으면 null).
const render::RendererSceneOutput* FindOutput(const Array<render::RendererSceneOutput>& outputs,
                                              render::ViewId id) noexcept {
    for (const render::RendererSceneOutput& output : outputs) {
        if (output.view == id) {
            return &output;
        }
    }

    return nullptr;
}

// export한 텍스처 하나를 읽는다(handle이 null이면 비운다). 실패하면 거짓이다.
bool ReadExported(graphics::Device& device, render::RenderHandleTable& handles,
                  render::RenderHandle handle, usize bytes, Array<uint8>& out) noexcept;

// 장면 I Burley history 수명 프레임 하나를 대조한다(32.9.5절 RS9b4b2). history는 렌더러가 export한
// 새 history다(LatestSubsurfaceHistory — 렌더러 소유, retire하지 않는다).
void CheckBurleyHistoryLifetime(graphics::Device& device, render::RenderHandleTable& handles,
                                render::RenderHandle history, uint64 frame, IntVec2 extent,
                                const uint32 (&tileCounts)[3], Allocator& allocator) noexcept {
    char what[192];
    if (frame == ShadingModelBurleySeparableFrame) {
        Check(history.IsNull(), "scene I forced separable frame drops the Burley quality history");
        return;
    }

    const usize count = static_cast<usize>(extent.x) * static_cast<usize>(extent.y);
    Array<uint8> bytes(allocator);
    const bool read = !history.IsNull() &&
                      ReadExported(device, handles, history, count * 4 * sizeof(uint16), bytes);
    snprintf(what, sizeof(what), "scene I Burley frame %llu exports its quality history",
             static_cast<unsigned long long>(frame - FirstFrame));
    Check(read, what);
    if (!read) {
        return;
    }

    uint32 fresh = 0;
    uint32 continued = 0;
    uint32 written = 0;
    double maximum = 0.0;
    for (usize index = 0; index < count; ++index) {
        // r 채널 half(little endian)다.
        const usize offset = index * 4 * sizeof(uint16);
        const uint16 value = static_cast<uint16>(bytes[offset] | (bytes[offset + 1] << 8));
        const double r = Float16{value}.ToFloat();
        fresh += math::Abs(r - BurleyFreshHistoryR) < BurleyFreshHistoryTolerance ? 1u : 0u;
        continued += r >= BurleyContinuedHistoryR ? 1u : 0u;
        written += r != 0.0 ? 1u : 0u;
        maximum = math::Max(maximum, r);
    }

    printf("    %s scene I Burley frame %llu: tiles AFIS %u SEPARABLE %u passthrough %u, history "
           "%u written (max r %.4f), %u fresh, %u continued\n",
           backendName, static_cast<unsigned long long>(frame - FirstFrame), tileCounts[0],
           tileCounts[1], tileCounts[2], written, maximum, fresh, continued);

    // 첫 프레임·강제 분리형 뒤·extent가 바뀐 프레임은 새로 시작하고, 둘째·cut 프레임은 이어 쓴다.
    const bool expectContinued =
        frame == ShadingModelBurleyContinueFrame || frame == ShadingModelBurleyCutFrame;
    const bool expectFresh = frame == ShadingModelBurleyFirstFrame ||
                             frame == ShadingModelBurleyRestartFrame ||
                             frame == ShadingModelBurleyExtentFrame;
    if (expectContinued == expectFresh) {
        Check(false, "scene I Burley history frame has one expected lifetime");
        return;
    }

    snprintf(what, sizeof(what),
             "scene I Burley frame %llu %s the previous quality history (%u fresh, %u continued "
             "pixels)",
             static_cast<unsigned long long>(frame - FirstFrame),
             expectContinued ? "continues" : "starts without", fresh, continued);
    Check(expectContinued ? continued >= BurleyMinimumHistoryPixels && continued > fresh
                          : continued == 0 && fresh >= BurleyMinimumHistoryPixels,
          what);
}

bool ReadExported(graphics::Device& device, render::RenderHandleTable& handles,
                  render::RenderHandle handle, usize bytes, Array<uint8>& out) noexcept {
    if (handle.IsNull()) {
        out.Clear();
        return true;
    }

    auto texture = handles.Texture(handle);
    const bool ok = texture && out.TryResize(bytes) &&
                    device.ReadTexture(texture.Value(), 0, 0, out.View()).IsOk();
    if (!ok) {
        out.Clear();
    }

    return ok;
}

// 산란 타일 분류 버퍼 수(마커·목록·개수·간접 인자 — 32.8.3절 RS9b3a)다.
constexpr uint32 SubsurfaceTileBufferCount = 4;
// 산란 setup·분리형 export(깊이·Setup·SubpassOne·SubpassTwo — 32.8.4절 RS9b3b) 수다.
constexpr uint32 SubsurfaceSeparableTextureCount = 4;
// View 상수 frameIndexMod8의 주기다(UE StateFrameIndexMod8 — Renderer RenderView).
constexpr uint64 ViewFrameIndexModulus = 8;

// 장면 G export 자리다.
constexpr uint32 ShadingModelExportForward = 0;
constexpr uint32 ShadingModelExportDeferred = 1;
constexpr uint32 ShadingModelExportGBufferA = 2;
constexpr uint32 ShadingModelExportGBufferB = 3;
constexpr uint32 ShadingModelExportGBufferC = 4;
constexpr uint32 ShadingModelExportGBufferD = 5;
// 장면 I 산란 켬 Deferred view의 재합성 전·뒤 장면 색이다(Deferred 자리는 산란 끔 view).
constexpr uint32 ShadingModelExportScatterLit = 6;
constexpr uint32 ShadingModelExportScatterFinal = 7;
constexpr uint32 ShadingModelExportCount = 8;

// pass 순서 프레임 graph의 재합성 자리(32.6.13절 RS9b2b)를 읽는다: 재합성 pass 수, 바로 앞이 반사
// 합성 pass이고 그 앞이 Deferred 조명인가(34.2절 RS10a — UE도 산란 pass는 반사·sky 합성 뒤), 그
// 뒤에 sky atmosphere pass가 있고 그 뒤에 height fog pass가 있는가다. 산란 pass 이름
// 앞부분이다(Renderer SubsurfaceTilesGpu·SubsurfaceSeparableGpu — 타일 분류·clear· setup·분리형,
// Renderer.SubsurfaceTileMark 등).
constexpr char SubsurfaceTilePassPrefix[] = "Renderer.Subsurface";

void ReadRecombinePassOrder(const render::RenderGraph& graph,
                            ShadingModelSceneReadback& out) noexcept {
    const StringView lighting(DeferredLightingPassLabel);
    const StringView reflection(ReflectionEnvironmentPassLabel);
    const StringView recombine(SubsurfaceRecombinePassLabel);
    const StringView atmosphere(SkyAtmospherePassLabel);
    const StringView fog(HeightFogPassLabel);
    out.passOrderPresent = true;
    bool recombineSeen = false;
    for (uint32 index = 0; index < graph.PassCount(); ++index) {
        const StringView name = graph.PassName(render::GraphPass{index});
        if (name == recombine) {
            ++out.recombinePasses;
            recombineSeen = true;
            // 조명 pass와 재합성 사이에는 산란 pass(타일 분류 — 32.8.3절 RS9b3a, UE
            // AddSubsurfaceViewPass 순서)만 있다.
            uint32 previous = index;
            while (previous > 0 && graph.PassName(render::GraphPass{previous - 1})
                                       .StartsWith(StringView(SubsurfaceTilePassPrefix))) {
                --previous;
            }

            out.recombineAfterLighting =
                previous > 1 && graph.PassName(render::GraphPass{previous - 1}) == reflection &&
                graph.PassName(render::GraphPass{previous - 2}) == lighting;
        } else if (name == atmosphere && recombineSeen) {
            out.atmosphereAfterRecombine = true;
        } else if (name == fog && out.atmosphereAfterRecombine) {
            out.fogAfterAtmosphere = true;
        }
    }
}

// 장면 R(34.2절 RS10b) 프레임 readback이다: 마지막 직전 프레임 뒤 TAA history(다음 프레임 SSR이
// 추적 — 시간 필터 판은 그 대신 필터 출력 history와 직전 노출), 마지막 프레임 뒤 SSR·깊이·
// velocity·(시간 필터 판) 필터 출력·HZB furthest·view 상수다.
void ReadScreenSpaceReflectionFrame(
    graphics::Device& device, render::RenderHandleTable& handles, const render::RendererGpu& gpu,
    const render::Renderer& renderer, render::RenderSceneId scene, render::ViewId view,
    uint64 frame, uint64 lastFrame,
    const render::RenderHandle (&exported)[ScreenSpaceReflectionExportCount],
    ShadingModelSceneReadback& out) noexcept {
    const usize pixels = static_cast<usize>(out.size.x) * out.size.y;
    if (frame + 1 == lastFrame && out.ssrTemporalView) {
        const render::RendererGpu::ScreenSpaceReflectionHistoryInfo history =
            gpu.LatestScreenSpaceReflectionHistory(scene, view);
        auto texture = handles.Texture(history.handle);
        const usize bytes =
            static_cast<usize>(history.extent.x) * history.extent.y * 4 * sizeof(uint16);
        out.ssrTemporalHistoryExtent = history.extent;
        out.ssrTemporalHistoryPresent =
            !history.handle.IsNull() && texture && out.ssrTemporalHistory.TryResize(bytes) &&
            device.ReadTexture(texture.Value(), 0, 0, out.ssrTemporalHistory.View()).IsOk();
        Check(out.ssrTemporalHistoryPresent, "scene R SSR temporal history reads back");
        // 직전 노출(29.3절 — 노출이 없는 view면 셰이더는 1을 쓴다)이다.
        const render::RenderHandle exposureHandle = gpu.LatestExposure(scene, view);
        auto exposure = handles.Texture(exposureHandle);
        float texel[4] = {};
        out.ssrExposurePresent =
            !exposureHandle.IsNull() && exposure &&
            device
                .ReadTexture(exposure.Value(), 0, 0,
                             Span<uint8>(reinterpret_cast<uint8*>(texel), sizeof(texel)))
                .IsOk();
        out.ssrExposure = texel[0];
        return;
    }

    if (frame + 1 == lastFrame) {
        const render::RendererGpu::TemporalHistoryInfo history =
            gpu.LatestTemporalHistory(scene, view);
        auto texture = handles.Texture(history.handle);
        const usize bytes =
            static_cast<usize>(history.size.x) * history.size.y * 4 * sizeof(uint16);
        out.ssrHistorySize = history.size;
        out.ssrHistoryPreExposure = history.preExposure;
        out.ssrHistoryRectMin = history.rectMin;
        out.ssrHistoryRectSize = history.rectSize;
        out.ssrHistoryTemporalAA = history.temporalAA;
        out.ssrHistoryPresent =
            !history.handle.IsNull() && texture && out.ssrHistory.TryResize(bytes) &&
            device.ReadTexture(texture.Value(), 0, 0, out.ssrHistory.View()).IsOk();
        Check(out.ssrHistoryPresent, "scene R TAA history reads back");
        return;
    }

    if (frame != lastFrame) {
        return;
    }

    // 끈 비교 판은 SSR export가 없다(장면 색은 장면 G readback이 읽는다).
    if (out.ssrCvarQuality == 0) {
        out.ssrPresent = true;
        return;
    }

    // Forward+ SSR 판(34.4절 RS10d2)은 Deferred SSR export를 읽지 않는다(Forward+ view의 HZB·
    // 상수만).
    bool read = !exported[1].IsNull() &&
                (out.ssrForwardView ||
                 (!exported[0].IsNull() && ReadExported(device, handles, exported[0],
                                                        pixels * 4 * sizeof(uint16), out.ssr))) &&
                ReadExported(device, handles, exported[1], pixels * sizeof(float), out.ssrDepth);
    out.ssrVelocityPresent = !out.ssrForwardView && !exported[2].IsNull();
    if (read && out.ssrVelocityPresent) {
        read = ReadExported(device, handles, exported[2], pixels * 2 * sizeof(uint16),
                            out.ssrVelocity);
    }

    // 시간 필터 출력(렌더러가 export한 이번 프레임 history)은 시간 필터 판에만 있다(TAA 판에
    // 있으면 틀렸다 — 34.2절 RS10c).
    const render::RendererGpu::ScreenSpaceReflectionHistoryInfo temporal =
        gpu.LatestScreenSpaceReflectionHistory(scene, view);
    out.ssrTemporalPresent = !temporal.handle.IsNull();
    Check(out.ssrTemporalPresent == out.ssrTemporalView,
          "scene R runs the SSR temporal filter exactly on the view without temporal AA");
    if (read && out.ssrTemporalPresent) {
        auto texture = handles.Texture(temporal.handle);
        read = temporal.extent == out.size && texture &&
               out.ssrTemporal.TryResize(pixels * 4 * sizeof(uint16)) &&
               device.ReadTexture(texture.Value(), 0, 0, out.ssrTemporal.View()).IsOk();
    }

    const render::RendererHzbHandles hzb = gpu.LatestHzb(scene, view);
    auto furthest = handles.Texture(hzb.furthest);
    out.ssrHzbSize = hzb.size;
    read = read && !hzb.IsNull() && furthest &&
           ReadAmbientOcclusionHzb(device, furthest.Value(), gpu.HzbPixelFormat(), hzb.size,
                                   out.ssrHzb);
    bool found = false;
    for (const render::RenderViewResult& result : renderer.Views()) {
        if (result.view.id == view && !result.reflectionCapture) {
            out.ssrConstants = result.constants;
            out.ssrClipToPrevClip = result.clipToPrevClip;
            out.ssrPreExposure = result.view.preExposure;
            out.ssrPost = result.view.post;
            out.ssrFrameIndex = result.view.frameIndex;
            found = true;
        }
    }

    out.ssrPresent = read && found;
    Check(out.ssrPresent, "scene R frame reads back");
}

// 장면 G를 그려 세 프레임(직접광·그림자·간접광)을 읽는다(32.3절 RS9a1). view는 Forward+·같은 카메라
// Deferred·(loneView면) DefaultLit만 보는 Deferred이고 prepass를 켠다. 화면 AO·AA는 끈다. cubes는
// 대조 큐브(id 순 — 장면 G는 ShadingModelCubes, ClearCoat 아래 법선 콘텐츠는
// ClearCoatNormalCubes)다. shadowFrames가 거짓이면 그림자 두 프레임(켬·읽기)을 건너뛴다(장면 H는
// 그림자를 대조하지 않는다 — 프레임 번호는 단조 증가만 요구한다). 장면 I(out.kind)는 셋째 view
// 자리에 산란 끔 Deferred view(같은 카메라)를 두고, 켬 view의 재합성 전·뒤 장면 색을 더 읽고, 끝에
// height fog를 켠 pass 순서 프레임을 더한다(32.6.13절 RS9b2b). 장면 R은 Deferred view에
// TAA를 켠다(34.2절 RS10b).
void RunShadingModelScene(graphics::Device& device, Allocator& allocator,
                          render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                          render::ShaderSet& projectShaders,
                          const render::SharedConstantSlotTable& slots, LoadedContent& content,
                          const MaterialMesh& cube, Span<const SceneInstance> cubes, bool loneView,
                          bool shadowFrames, Array<render::RenderHandle>& removals,
                          ShadingModelSceneReadback& out) noexcept {
    const uint32 instanceCount = static_cast<uint32>(cubes.Size()) + (loneView ? 1u : 0u);
    // 장면 I는 셋째 view 자리에 산란 끔 Deferred view를 둔다(32.6.13절 RS9b2b).
    const bool profileScene = out.kind == ShadingModelSceneKind::SubsurfaceProfile;
    const bool thirdView = loneView || profileScene;
    const uint32 viewCount = thirdView ? ShadingModelViewCount : ShadingModelLoneView;
    const uint64 lastFrame =
        profileScene ? ShadingModelBurleyExtentFrame : ShadingModelIndirectFrame;
    if (instanceCount > ShadingModelInstanceCount) {
        Check(false, "scene G cube list fits the instance table");
        return;
    }

    out.size = IntVec2(SceneSize, SceneSize);
    out.deferredCustomData = projectShaders.Library().Facts().limits.renderTargets >=
                             render::GBufferPassTargetsWithCustomData;
    out.clearCoatBottomNormal = content.clearCoatBottomNormal;
    out.irisNormal = content.irisNormal;
    out.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    for (uint32 index = 0; index < ShadingModelLightCount; ++index) {
        out.lights[index] = ShadingModelLight(index, false, out.kind);
        ApplyRectSceneTexture(content, out.kind, out.lights[index]);
        ApplyIesSceneProfile(content, out, out.lights[index]);
        ApplyLightFunctionScene(out, out.lights[index]);
    }

    // 장면 V 태양 그림자 맵 run(36.6e절 BW5e)은 directional이 처음부터 그림자를 드리운다(VoxelSun
    // view는 그림자 directional에만 생긴다).
    if (out.kind == ShadingModelSceneKind::VoxelConeTracing && out.voxelSettings.sunShadowMap) {
        out.lights[ShadingModelLightDirectional].castShadows = true;
    }

    // 장면 T(34.2절 RS10e2)는 directional에 contact 설정을 싣는다(광원 끈 판은 확산·반사 배율 0 —
    // 그림자·광원 데이터 배치는 같다).
    const bool contactScene = out.kind == ShadingModelSceneKind::ContactShadows;
    if (contactScene) {
        render::RenderLightDesc& directional = out.lights[ShadingModelLightDirectional];
        directional.contactShadowLength = out.contactLength;
        directional.contactShadowLengthInWorldSpace = out.contactWorldSpace;
        directional.contactShadowCastingIntensity = out.contactCastingIntensity;
        directional.contactShadowNonCastingIntensity = out.contactNonCastingIntensity;
        if (out.contactLightOff) {
            directional.diffuseScale = 0.0f;
            directional.specularScale = 0.0f;
        }

        // 반투명 판들(34.4절 RS10f)은 directional이 카메라 쪽 위에서 비춘다.
        if (out.contactTranslucentLight) {
            directional.direction = Vec3d(ContactSceneTranslucentLightDirection[0],
                                          ContactSceneTranslucentLightDirection[1],
                                          ContactSceneTranslucentLightDirection[2])
                                        .TryNormalize()
                                        .Value();
            // tangent는 방향과 직교하는 단위 벡터여야 한다(장면 G directional과 같은 식 — +Z 투영).
            directional.tangent =
                (Vec3d(0.0, 0.0, 1.0) -
                 directional.direction * Dot(Vec3d(0.0, 0.0, 1.0), directional.direction))
                    .TryNormalize()
                    .Value();
        }

        // point 광원은 빛을 내지 않는다(34.4절 RS10f — 반투명 머티리얼 규칙은 모든 광원을
        // 추적하므로 directional 몫만 남긴다, 장면 T 모든 판).
        render::RenderLightDesc& point = out.lights[ShadingModelLightPoint];
        point.diffuseScale = 0.0f;
        point.specularScale = 0.0f;
    }

    BuildRectSceneAtlas(device, content, out);

    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    if (!out.pixels.TryResize(pixels)) {
        Check(false, "scene G CPU geometry allocates");
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    desc.shadows.atlasMaxSize = TestShadowAtlasSize;
    desc.shadows.csmResolution = TestShadowCsmResolution;
    desc.shadows.maxResolution = TestShadowMaxResolution;
    desc.supportPrimitiveAlphaHoldout = out.alphaHoldoutSupport;
    desc.shadows.fadeResolution = TestShadowFadeResolution;
    out.shadowSettings = desc.shadows;
    render::Renderer renderer(allocator, desc);
    // 월드가 없는 화면은 설정을 읽지 않으므로 표본 채널을 직접 준다(32.6.12절 — 장면 I atlas 기준).
    renderer.SetSubsurfaceSamplingChannel(SubsurfaceProfileSceneChannel);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = true;
    // 장면 R(34.2절 RS10b)만 SSR 품질 상한을 쓴다(끈 비교 판은 0).
    const bool ssrScene = out.kind == ShadingModelSceneKind::ScreenSpaceReflections;
    // 장면 V(36.4a절 VC3b)는 그 run의 voxel 설정을 쓴다.
    const bool voxelScene = out.kind == ShadingModelSceneKind::VoxelConeTracing;
    if (voxelScene) {
        gpuDesc.voxelConeTracing = out.voxelSettings;
    }
    if (ssrScene) {
        gpuDesc.screenSpaceReflectionQuality = out.ssrCvarQuality;
    }

    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene G renderer opens with its material context");
    // 동적 GI 방식 능력은 이 장치의 것이다(36.4a절 — lane 없는 시험이 넣는다).
    if (opened) {
        renderer.SetIndirectLightingCaps(gpu.IndirectLightingCapsFor(device));
        renderer.SetWireframeFill(device.Caps().features.wireframeFill);
    }
    // 머티리얼 noise 시스템 텍스처(Renderer 21.13절): 문맥이 팩 텍스처에 이은 handle을 갖고, 팩이
    // 없는 렌더러는 문맥 설치가 실패한다(음성 — 장면 G 실행에서 한 번).
    if (opened) {
        const render::RendererGpu::SystemTextureHandles system = gpu.SystemTextures();
        auto gradient = handles.Texture(system.perlinNoiseGradient);
        auto volume = handles.Texture(system.perlinNoise3D);
        Check(content.builtins != nullptr && gradient && volume &&
                  gradient.Value() ==
                      content.builtins->Texture(render::BuiltinTexture::PerlinGradient2D) &&
                  volume.Value() ==
                      content.builtins->Texture(render::BuiltinTexture::PerlinGradient3D),
              "the material context binds the builtin noise system textures");
    }

    if (opened && out.kind == ShadingModelSceneKind::ShadingModels) {
        render::Renderer bareRenderer(allocator, desc);
        render::RendererGpu bare(allocator, bareRenderer, render::RendererGpuDesc{});
        const bool bareOpened = bare.Open(engineShaders, &projectShaders, slots).IsOk();
        auto installed = bareOpened ? bare.InstallMaterialContext(handles)
                                    : Result<void>::Failure(ErrorCode::NotReady);
        Check(bareOpened && !installed && installed.Error() == ErrorCode::InvalidArgument,
              "a renderer without the builtin resource pack refuses the material context");
        Array<render::RenderHandle> bareClosed(allocator);
        bare.Close(device, bareClosed);
        for (const render::RenderHandle handle : bareClosed) {
            RetireHandle(device, handles, handle, removals);
        }
    }
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    const render::RenderMeshAdd meshAdd{render::RenderMeshId{SlotHandle{0, 1}},
                                        MeshDescOf(cube, false)};
    render::RenderMaterialId sections[ShadingModelInstanceCount];
    render::RenderInstanceAdd instanceAdds[ShadingModelInstanceCount];
    for (uint32 index = 0; index < instanceCount; ++index) {
        const SceneInstance& instance = index < cubes.Size() ? cubes[index] : ShadingModelLoneCube;
        sections[index] = MaterialIdOf(instance.material);
        instanceAdds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        render::RenderInstanceDesc& instanceDesc = instanceAdds[index].desc;
        instanceDesc.mesh = meshAdd.id;
        instanceDesc.localToWorld = instance.localToWorld;
        instanceDesc.actorWorldPosition = instance.localToWorld.GetTranslation();
        instanceDesc.flags =
            render::RenderInstanceVisible |
            (instance.noCastShadow ? 0u : render::RenderInstanceCastShadow) |
            (instance.noContactShadow ? render::RenderInstanceNoContactShadow : 0u) |
            (instance.holdout ? render::RenderInstanceAlphaHoldout : 0u);
        instanceDesc.sectionMaterials = Span<const render::RenderMaterialId>(&sections[index], 1);
    }

    render::RenderLightAdd lightAdds[ShadingModelLightCount];
    render::RenderLightUpdate lightUpdates[ShadingModelLightCount];
    render::RenderLightId lightIds[ShadingModelLightCount];
    for (uint32 index = 0; index < ShadingModelLightCount; ++index) {
        lightIds[index] = render::RenderLightId{SlotHandle{index, 1}};
        lightAdds[index] = render::RenderLightAdd{lightIds[index], out.lights[index]};
        // 그림자 프레임은 같은 광원(장면 O 텍스처 판의 source texture 포함)에 그림자만 켠다.
        render::RenderLightDesc shadowed = out.lights[index];
        shadowed.castShadows = true;
        lightUpdates[index] = render::RenderLightUpdate{lightIds[index], shadowed};
    }

    // 장면 I 투과 프레임(32.6.19절 RS9b2c1·32.7절 RS9b2c2)의 판 instance(큐브 뒤 번호 — 경우마다
    // 배치를 옮긴다)와 경우마다의 투과 광원(앞 광원들 뒤 번호 — sky 프레임이 앞 광원을 뺐다)이다.
    const uint32 plateIndex = static_cast<uint32>(cubes.Size());
    const render::RenderInstanceId plateId{SlotHandle{plateIndex, 1}};
    render::RenderInstanceAdd plateAdd;
    render::RenderInstanceTransform plateMoves[TransmissionCaseCount];
    render::RenderMaterialId plateSection =
        MaterialIdOf(SubsurfaceTransmissionPlateInstance(TransmissionCaseDirectional).material);
    render::RenderLightAdd transmissionLightAdds[TransmissionCaseCount];
    render::RenderLightId transmissionLightIds[TransmissionCaseCount];
    // 두께 계단 경우의 판 B instance(판 A 뒤 번호 — 그 경우에 더하고 pass 순서 프레임에 뺀다)다.
    const render::RenderInstanceId plateBId{SlotHandle{plateIndex + 1, 1}};
    render::RenderInstanceAdd plateBAdd;
    render::RenderMaterialId plateBSection =
        MaterialIdOf(SubsurfaceTransmissionPlateBInstance().material);
    if (profileScene) {
        for (uint32 transmissionCase = 0; transmissionCase < TransmissionCaseCount;
             ++transmissionCase) {
            SubsurfaceTransmissionCase& transmission = out.transmissionCases[transmissionCase];
            transmission.plate = SubsurfaceTransmissionPlateInstance(transmissionCase).localToWorld;
            transmission.light = SubsurfaceTransmissionLight(
                transmissionCase, transmission.plate.GetTranslation(), true);
            if (transmissionCase == TransmissionCaseCascadeBlend) {
                // 카메라는 +X를 본다(회전 없음) — 판 가운데 view 깊이는 X 차다.
                SetSubsurfaceTransmissionCascades(transmission.light,
                                                  transmission.plate.GetTranslation().x - CameraX,
                                                  render::ViewDesc{}.nearPlane, desc.shadows);
            }
            plateMoves[transmissionCase] = render::RenderInstanceTransform{
                plateId, transmission.plate, transmission.plate.GetTranslation(), true};
            transmissionLightIds[transmissionCase] =
                render::RenderLightId{SlotHandle{ShadingModelLightCount + transmissionCase, 1}};
            transmissionLightAdds[transmissionCase] =
                render::RenderLightAdd{transmissionLightIds[transmissionCase], transmission.light};
        }

        SubsurfaceTransmissionCase& steps = out.transmissionCases[TransmissionCaseSteps];
        steps.hasPlateB = true;
        steps.plateB = SubsurfaceTransmissionPlateBInstance().localToWorld;
        plateBAdd.id = plateBId;
        plateBAdd.desc.mesh = meshAdd.id;
        plateBAdd.desc.localToWorld = steps.plateB;
        plateBAdd.desc.actorWorldPosition = steps.plateB.GetTranslation();
        plateBAdd.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        plateBAdd.desc.sectionMaterials = Span<const render::RenderMaterialId>(&plateBSection, 1);
        plateAdd.id = plateId;
        plateAdd.desc.mesh = meshAdd.id;
        plateAdd.desc.localToWorld = out.transmissionCases[TransmissionCaseDirectional].plate;
        plateAdd.desc.actorWorldPosition = plateAdd.desc.localToWorld.GetTranslation();
        plateAdd.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        plateAdd.desc.sectionMaterials = Span<const render::RenderMaterialId>(&plateSection, 1);
        for (uint32 index = 0; index < cubes.Size(); ++index) {
            out.transmissionCubes[index] = cubes[index].localToWorld;
        }
    }

    const render::RenderLightUpdate transmissionLightOff{
        transmissionLightIds[TransmissionCaseDirectional],
        SubsurfaceTransmissionLight(
            TransmissionCaseDirectional,
            out.transmissionCases[TransmissionCaseDirectional].plate.GetTranslation(), false)};

    render::RenderSkyLightDesc sky = SceneESkyLight();
    out.skyColor = sky.color;
    render::ViewDesc views[ShadingModelViewCount];
    render::ViewDesc& forward = views[ShadingModelForwardView];
    forward.id = render::ViewId{SlotHandle{ShadingModelForwardView, 1}};
    forward.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    forward.renderSize = out.size;
    forward.bufferSize = out.size;
    forward.post.antiAliasing = render::AntiAliasingMethod::None;
    forward.post.ambientOcclusionIntensity = 0.0f;
    // 장면 G holdout 판(46.5절 HO2)은 알파 전파를 판마다 준다(나머지 장면은 끔).
    forward.post.propagateAlpha = out.alphaHoldoutPropagate;
    // 장면 V(36.4a절 VC3b)는 두 view의 GI가 VoxelConeTracing이다(SSAO 끔 — 화면 AO = voxel 가시도).
    if (out.kind == ShadingModelSceneKind::VoxelConeTracing) {
        forward.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    }

    // 장면 U(35.2절 RS11a)는 간접광 세기와 GI 요청을 모든 view에 준다.
    if (out.kind == ShadingModelSceneKind::IndirectLighting) {
        forward.post.indirectLightingIntensity = out.indirectIntensity;
        forward.post.dynamicGlobalIlluminationMethod = out.indirectGiRequest;
    }

    views[ShadingModelDeferredView] = forward;
    views[ShadingModelDeferredView].id = render::ViewId{SlotHandle{ShadingModelDeferredView, 1}};
    views[ShadingModelDeferredView].renderPath = render::RenderPath::Deferred;
    // 장면 R은 Deferred view에 TAA를 켠다(SSR이 이전 프레임 history를 추적한다 — UE와 같다).
    if (out.kind == ShadingModelSceneKind::ScreenSpaceReflections) {
        // 시간 필터 판(34.4절 RS10c)은 AA 없이 그린다(SSR 시간 필터가 돈다).
        views[ShadingModelDeferredView].post.antiAliasing =
            out.ssrTemporalView ? render::AntiAliasingMethod::None
                                : render::AntiAliasingMethod::TemporalAA;
        views[ShadingModelDeferredView].post.screenSpaceReflectionQuality = out.ssrPostQuality;
        // Forward+ SSR 판(34.4절 RS10d2)은 Forward+ view도 TAA다(추적 색이 그 view의 TAA history).
        // AA 없는 변형(RS10d3)은 장면 색 추출을 추적한다.
        if (out.ssrForwardView) {
            views[ShadingModelForwardView].post.antiAliasing =
                out.ssrForwardTemporalAA ? render::AntiAliasingMethod::TemporalAA
                                         : render::AntiAliasingMethod::None;
        }
    }
    // 장면 U 요청이 이 장치에서 결정된 방식이다(36.4a절 — CheckIndirectLightingRequest의 기대).
    out.indirectGiResolved =
        render::ResolveIndirectLightingMethods(forward.post, renderer.GetIndirectLightingCaps()).gi;
    views[ShadingModelLoneView] = views[ShadingModelDeferredView];
    views[ShadingModelLoneView].id = render::ViewId{SlotHandle{ShadingModelLoneView, 1}};
    views[ShadingModelLoneView].cameraLocation = Vec3d(CameraX, ShadingModelLoneViewY, 0.0);
    if (profileScene) {
        views[SubsurfaceScatterOffView] = views[ShadingModelDeferredView];
        views[SubsurfaceScatterOffView].id =
            render::ViewId{SlotHandle{SubsurfaceScatterOffView, 1}};
        views[SubsurfaceScatterOffView].subsurfaceEnable = false;
    }

    // 장면 J(32.10절 RS9b5a)는 Deferred view의 산란을 끈다(Eye 픽셀이 실제 base color로 조명된다).
    if (out.kind == ShadingModelSceneKind::Eye) {
        views[ShadingModelDeferredView].subsurfaceEnable = false;
    }

    const render::RenderSceneId sceneId{5, 5, 0};
    // sky capture(30.2절 — 간접광 대조의 SH·cube)와 EnvBRDF 테이블 형식(장면 E와 같은 UE 규칙)을
    // 읽는다.
    bool skyCaptureRead = false;
    const auto readSkyCapture = [&]() noexcept {
        skyCaptureRead = true;
        const render::RendererGpu::SkyLightHandles skyHandles = gpu.LatestSkyLight(sceneId);
        out.skyCubeSize = skyHandles.size;
        out.preintegratedGfFormat =
            graphics::HasPixelFormatCaps(
                device.GetPixelFormatCaps(graphics::PixelFormat::RG16Unorm),
                graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable)
                ? graphics::PixelFormat::RG16Unorm
                : graphics::PixelFormat::RG8Unorm;
        auto skyCube = handles.Texture(skyHandles.cube);
        auto skyIrradiance = handles.Texture(skyHandles.irradiance);
        bool skyRead = out.present && skyCube && skyIrradiance && skyHandles.size != 0;
        usize skyCubeBytes = 0;
        for (uint32 mip = 0; skyRead && mip < render::SkyLightCubeMipCount(skyHandles.size);
             ++mip) {
            skyCubeBytes += usize{render::CubeFaceCount} * (skyHandles.size >> mip) *
                            (skyHandles.size >> mip) * 4 * sizeof(uint16);
        }

        skyRead =
            skyRead && out.skyCube.TryResize(skyCubeBytes) &&
            out.skyIrradiance.TryResize(render::SkyIrradianceElementCount * 4 * sizeof(float));
        usize skyOffset = 0;
        for (uint32 mip = 0; skyRead && mip < render::SkyLightCubeMipCount(skyHandles.size);
             ++mip) {
            const usize bytes = usize{render::CubeFaceCount} * (skyHandles.size >> mip) *
                                (skyHandles.size >> mip) * 4 * sizeof(uint16);
            skyRead = device
                          .ReadTexture(skyCube.Value(), mip, 0,
                                       Span<uint8>(out.skyCube.Data() + skyOffset, bytes))
                          .IsOk();
            skyOffset += bytes;
        }

        skyRead = skyRead &&
                  device.ReadTexture(skyIrradiance.Value(), 0, 0, out.skyIrradiance.View()).IsOk();
        Check(!out.present || skyRead, "scene G sky light capture reads back");
        if (!skyRead) {
            out.skyCube.Clear();
            out.skyIrradiance.Clear();
        }
    };

    // 장면 U(35.2절 RS11a)의 반사 capture다(큐브 앞 — 첫 프레임에 광원과 함께 그린다).
    render::RenderReflectionCaptureAdd indirectCapture;
    indirectCapture.id = render::RenderReflectionCaptureId{SlotHandle{0, 1}};
    indirectCapture.desc.position = Vec3d(CameraX + IndirectSceneCaptureDistance, 0.0, 0.0);
    indirectCapture.desc.influenceRadius = ReflectionCaptureTestRadius;
    indirectCapture.desc.brightness = IndirectSceneCaptureBrightness;
    out.present = true;
    for (uint64 frame = FirstFrame; frame <= lastFrame; ++frame) {
        if (!shadowFrames &&
            (frame == ShadingModelShadowFrame || frame == ShadingModelShadowedFrame)) {
            continue;
        }

        render::RendererFramePacket packet;
        packet.scene = sceneId;
        // 산란 타일 분류(32.8.3절 RS9b3a): 장면 I 직접광 프레임은 FullRes·낮은 문턱(passthrough
        // 타일이 생긴다), 나머지 프레임은 기본(HalfRes·문턱 1)이다.
        const bool fullResTiles = profileScene && frame == ShadingModelDirectFrame;
        views[ShadingModelDeferredView].subsurfaceHalfRes = !fullResTiles;
        // 분리형 대조(32.8.4절)는 FullRes에서도 강제 분리형이다(32.9.4절 — burley.quality 0).
        // Burley AFIS 대조는 합성 self-test가 한다.
        views[ShadingModelDeferredView].subsurfaceBurleyQuality = fullResTiles ? 0u : 1u;
        // 간접광 프레임(HalfRes 대조)은 CDF 분포 가운데 문턱이다(리뷰 반영).
        views[ShadingModelDeferredView].subsurfaceSubpixelThreshold =
            fullResTiles ? SubsurfaceTileTestThreshold
            : profileScene && frame == ShadingModelIndirectFrame
                ? SubsurfaceTileHalfResThreshold
                : render::DefaultSubsurfaceSubpixelThreshold;
        // Burley history 수명 프레임(32.9.5절 RS9b4b2): 강제 분리형 프레임만 burley.quality 0,
        // HalfRes 프레임은 half_res.force_separable 0으로 Burley를 탄다. cut 프레임만 카메라
        // cut이다.
        const bool burleyFrame = profileScene && frame >= ShadingModelBurleyFirstFrame;
        if (burleyFrame) {
            render::ViewDesc& deferred = views[ShadingModelDeferredView];
            deferred.subsurfaceHalfRes = frame == ShadingModelBurleyExtentFrame;
            deferred.subsurfaceHalfResForceSeparable = false;
            deferred.subsurfaceBurleyQuality = frame == ShadingModelBurleySeparableFrame ? 0u : 1u;
            deferred.cut = frame == ShadingModelBurleyCutFrame;
            // HalfRes에서 장면 I Burley profile 픽셀은 중심 CDF가 1이다(산란이 반 픽셀 안 — 측정:
            // 기본 문턱 1이면 AFIS 타일 0). 문턱을 1보다 크게 두어 AFIS 타일을 남긴다.
            if (frame == ShadingModelBurleyExtentFrame) {
                deferred.subsurfaceSubpixelThreshold = BurleyExtentFrameThreshold;
            }
        }
        // 장면 V 시간 필터 run(36.4e절 VC7b)은 직접광 프레임부터 두 view 카메라를 옮긴다.
        if (voxelScene && out.voxelSettings.temporalFilter) {
            const Vec3d location = frame >= ShadingModelDirectFrame
                                       ? Vec3d(CameraX, 0.0, 0.0) + out.voxelTemporalShift
                                       : Vec3d(CameraX, 0.0, 0.0);
            views[ShadingModelForwardView].cameraLocation = location;
            views[ShadingModelDeferredView].cameraLocation = location;
        }

        packet.views = Span<const render::ViewDesc>(views, viewCount);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
            packet.changes.adds =
                Span<const render::RenderInstanceAdd>(instanceAdds, instanceCount);
            packet.changes.lightAdds = lightAdds;
            if (out.kind == ShadingModelSceneKind::IndirectLighting) {
                packet.changes.reflectionCaptureAdds =
                    Span<const render::RenderReflectionCaptureAdd>(&indirectCapture, 1);
            }
        } else if (frame == ShadingModelShadowFrame) {
            packet.changes.lightUpdates = lightUpdates;
        } else if (frame == ShadingModelSkyFrame) {
            packet.changes.lightRemoves = lightIds;
            packet.changes.skyLightChanged = true;
            packet.changes.skyLight = sky;
        } else if (frame == ShadingModelTransmissionSetupFrame) {
            packet.changes.skyLightChanged = true;
            packet.changes.skyLight = render::RenderSkyLightDesc{};
            packet.changes.adds = Span<const render::RenderInstanceAdd>(&plateAdd, 1);
            packet.changes.lightAdds = Span<const render::RenderLightAdd>(
                &transmissionLightAdds[TransmissionCaseDirectional], 1);
        } else if (frame == ShadingModelTransmissionOffFrame) {
            packet.changes.lightUpdates =
                Span<const render::RenderLightUpdate>(&transmissionLightOff, 1);
        } else if (frame == ShadingModelSpotSetupFrame || frame == ShadingModelPointSetupFrame ||
                   frame == ShadingModelPointAxisSetupFrame ||
                   frame == ShadingModelStepsSetupFrame || frame == ShadingModelCascadeSetupFrame ||
                   frame == ShadingModelPointEdgeSetupFrame) {
            // 앞 경우의 광원을 빼고 이 경우의 광원을 더하고 판을 그 배치로 옮긴다(32.7절). 두께
            // 계단 경우는 판 B도 더한다(32.7.7절).
            const uint32 next =
                frame == ShadingModelSpotSetupFrame        ? TransmissionCaseSpot
                : frame == ShadingModelPointSetupFrame     ? TransmissionCasePoint
                : frame == ShadingModelPointAxisSetupFrame ? TransmissionCasePointAxis
                : frame == ShadingModelStepsSetupFrame     ? TransmissionCaseSteps
                : frame == ShadingModelCascadeSetupFrame   ? TransmissionCaseCascadeBlend
                                                           : TransmissionCasePointEdge;
            // 판 B는 두께 계단 경우에만 있다(그 설정 프레임에 더하고 다음 경우 설정 프레임에 뺀다).
            if (next == TransmissionCaseSteps) {
                packet.changes.adds = Span<const render::RenderInstanceAdd>(&plateBAdd, 1);
            } else if (next == TransmissionCaseCascadeBlend) {
                packet.changes.removes = Span<const render::RenderInstanceId>(&plateBId, 1);
            }

            packet.changes.lightRemoves =
                Span<const render::RenderLightId>(&transmissionLightIds[next - 1], 1);
            packet.changes.lightAdds =
                Span<const render::RenderLightAdd>(&transmissionLightAdds[next], 1);
            packet.changes.transforms =
                Span<const render::RenderInstanceTransform>(&plateMoves[next], 1);
        } else if (frame == ShadingModelPassOrderFrame) {
            // 마지막 투과 광원(cascade 전환)은 남긴다(pass 순서 프레임은 투과 광원이 있는 graph의
            // 순서를 본다 — 픽셀 대조는 없다).
            packet.changes.fogChanged = true;
            packet.changes.fog = SceneEFog();
            packet.changes.skyAtmosphereChanged = true;
            packet.changes.skyAtmosphere = SceneEAtmosphere();
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported[ShadingModelExportCount] = {};
        // 산란 타일 분류 버퍼 export(마커·목록·개수·간접 인자)와 그 readback 자리다(장면 I 직접광·
        // 간접광 프레임 — 아니면 SubsurfaceTileFrameCount).
        render::RenderHandle tileExports[SubsurfaceTileBufferCount] = {};
        render::RenderHandle separableExports[SubsurfaceSeparableTextureCount] = {};
        // Burley 첫 프레임(32.9.5절 RS9b4b2)의 텍스처·버퍼 export다.
        render::RenderHandle burleyTextureExports[BurleyTextureExportCount] = {};
        render::RenderHandle burleyBufferExports[BurleyBufferExportCount] = {};
        // Burley 수명 프레임의 타일 종류 개수(AFIS·SEPARABLE·Passthrough — 진단 출력)다.
        render::RenderHandle burleyCountsExport;
        uint32 burleyTileCounts[3] = {};
        const uint32 tileSlot = !profileScene                        ? SubsurfaceTileFrameCount
                                : frame == ShadingModelDirectFrame   ? SubsurfaceTileFrameFullRes
                                : frame == ShadingModelIndirectFrame ? SubsurfaceTileFrameHalfRes
                                                                     : SubsurfaceTileFrameCount;
        // 투과 경우를 읽는 프레임(TransmissionCase* — 아니면 TransmissionCaseCount)과 directional
        // 끔 프레임이다.
        const uint32 transmissionCase =
            frame == ShadingModelTransmissionFrame ? TransmissionCaseDirectional
            : frame == ShadingModelSpotFrame       ? TransmissionCaseSpot
            : frame == ShadingModelPointFrame      ? TransmissionCasePoint
            : frame == ShadingModelPointAxisFrame  ? TransmissionCasePointAxis
            : frame == ShadingModelStepsFrame      ? TransmissionCaseSteps
            : frame == ShadingModelCascadeFrame    ? TransmissionCaseCascadeBlend
            : frame == ShadingModelPointEdgeFrame  ? TransmissionCasePointEdge
                                                   : TransmissionCaseCount;
        const bool transmissionFrame =
            transmissionCase != TransmissionCaseCount || frame == ShadingModelTransmissionOffFrame;
        const bool exportFrame = frame == ShadingModelDirectFrame ||
                                 frame == ShadingModelShadowedFrame ||
                                 frame == ShadingModelIndirectFrame || transmissionFrame;
        // 장면 R 마지막 프레임의 SSR·깊이·velocity export다.
        render::RenderHandle ssrExported[ScreenSpaceReflectionExportCount] = {};
        // 장면 T 그림자 프레임의 Deferred 깊이 export다(34.2절 RS10e2).
        render::RenderHandle contactDepthExport;
        // 장면 V 마지막 프레임 export다(Forward+·Deferred 깊이, Forward+·Deferred 화면 AO — 36.4a절
        // VC3b, GBuffer A는 간접광 프레임 export가 읽는다).
        render::RenderHandle voxelExports[4] = {};
        // 장면 V 직접광 프레임 export다(Forward+·Deferred 깊이, Deferred GBuffer A,
        // Forward+·Deferred 화면 irradiance — 36.4b절 VC4c).
        render::RenderHandle voxelDirectExports[7] = {};
        // 장면 V 직접광 프레임 Deferred 반투명 GI 볼륨(36.4e절 VC7a)이다.
        render::RenderHandle voxelTranslucencyExport{};
        // 장면 V 태양 맵 run 직접광 프레임의 장면 그림자 atlas(36.6e절 BW5e)다.
        render::RenderHandle voxelSunAtlasExport{};
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, sceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, sceneId, outputs, frameRetired)
                     .IsOk();
            const render::RendererSceneOutput* forwardOutput =
                FindOutput(outputs, views[ShadingModelForwardView].id);
            const render::RendererSceneOutput* deferredOutput =
                FindOutput(outputs, views[ShadingModelDeferredView].id);
            const render::RendererSceneOutput* loneOutput =
                thirdView ? FindOutput(outputs, views[ShadingModelLoneView].id) : nullptr;
            ok = ok && forwardOutput != nullptr && deferredOutput != nullptr &&
                 (!thirdView || loneOutput != nullptr);
            if (ok && frame == ShadingModelPassOrderFrame) {
                ReadRecombinePassOrder(graph, out);
            }
            Check(ok, "scene G applies, uploads and adds the scene passes of every view");
            if (!ok) {
                printf("    scene G frame %llu: graph '%.*s'\n",
                       static_cast<unsigned long long>(frame),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            if (ok && exportFrame) {
                render::GraphTexture textures[ShadingModelExportCount] = {
                    forwardOutput->sceneColor, deferredOutput->sceneColor, {}, {}, {}, {}, {}, {}};
                // 장면 I: Deferred 자리는 산란 끔 view, 켬 view는 재합성 전·뒤 둘이다.
                if (profileScene) {
                    textures[ShadingModelExportDeferred] = loneOutput->sceneColor;
                    textures[ShadingModelExportScatterLit] =
                        deferredOutput->sceneColorBeforeSubsurface;
                    textures[ShadingModelExportScatterFinal] = deferredOutput->sceneColor;
                }

                if (frame == ShadingModelDirectFrame) {
                    out.view = renderer.Views()[ShadingModelForwardView].view;
                    ReferenceShadingModelPixels(out.view, cubes,
                                                out.lights[ShadingModelLightDirectional].direction,
                                                out.pixels);
                    out.deferredHasCustomData = !deferredOutput->gbufferD.IsNull();
                    out.defaultLitViewHasCustomData =
                        loneView && loneOutput != nullptr && !loneOutput->gbufferD.IsNull();
                    out.deferredDefaultLitLighting = deferredOutput->deferredLightingDefaultLit;
                    out.defaultLitViewDefaultLitLighting =
                        loneView && loneOutput != nullptr && loneOutput->deferredLightingDefaultLit;
                    out.deferredRecombined = !deferredOutput->sceneColorBeforeSubsurface.IsNull();
                    out.forwardRecombined = !forwardOutput->sceneColorBeforeSubsurface.IsNull();
                    out.scatterOffRecombined =
                        profileScene && !loneOutput->sceneColorBeforeSubsurface.IsNull();
                    textures[ShadingModelExportGBufferD] = deferredOutput->gbufferD;
                } else if (frame == ShadingModelShadowedFrame) {
                    for (const render::ShadowViewSetup& setup : renderer.Shadows().views) {
                        out.directionalShadowPlaced =
                            out.directionalShadowPlaced ||
                            (setup.placed && setup.kind == render::ShadowViewKind::Cascade);
                    }
                } else if (transmissionFrame) {
                    // 투과 켬 프레임(32.6.19절·32.7절): 판까지 넣은 CPU 기하, 셰이더가 읽는 광원
                    // 데이터(산란 끔·켬 Deferred view), 그림자 view 설정을 그 경우에 복사한다.
                    if (transmissionCase != TransmissionCaseCount) {
                        SubsurfaceTransmissionCase& transmission =
                            out.transmissionCases[transmissionCase];
                        SceneInstance instances[SubsurfaceTransmissionInstanceCount];
                        for (uint32 index = 0; index < cubes.Size(); ++index) {
                            instances[index] = cubes[index];
                        }

                        instances[SubsurfaceTransmissionPlate] =
                            SubsurfaceTransmissionPlateInstance(transmissionCase);
                        // 판 B는 두께 계단 경우에만 있다(32.7.7절).
                        instances[SubsurfaceTransmissionPlateB] =
                            SubsurfaceTransmissionPlateBInstance();
                        const usize instanceCount = transmission.hasPlateB
                                                        ? SubsurfaceTransmissionInstanceCount
                                                        : SubsurfaceTransmissionInstanceCount - 1;
                        out.transmissionView = renderer.Views()[ShadingModelDeferredView].view;
                        out.transmissionViewIndex[SubsurfaceTransmissionScatterOff] =
                            SubsurfaceScatterOffView;
                        out.transmissionViewIndex[SubsurfaceTransmissionScatterOn] =
                            ShadingModelDeferredView;
                        bool copied = transmission.pixels.TryResize(pixels).IsOk();
                        if (copied) {
                            ReferenceShadingModelPixels(
                                out.transmissionView,
                                Span<const SceneInstance>(instances, instanceCount),
                                transmission.light.direction, transmission.pixels);
                        }

                        for (uint32 view = 0; copied && view < SubsurfaceTransmissionDeferredViews;
                             ++view) {
                            const auto& data = renderer.Views()[out.transmissionViewIndex[view]]
                                                   .lightGrid.forwardLightData;
                            copied = transmission.lightData[view].TryResize(data.Size()).IsOk();
                            for (usize index = 0; copied && index < data.Size(); ++index) {
                                transmission.lightData[view][index] = data[index];
                            }
                        }

                        const auto& shadowViews = renderer.Shadows().views;
                        copied = copied && transmission.shadowViews.TryResize(shadowViews.Size());
                        for (usize index = 0; copied && index < shadowViews.Size(); ++index) {
                            transmission.shadowViews[index] = shadowViews[index];
                        }

                        Check(copied, "scene I transmission CPU data copies");
                        ok = ok && copied;
                    }
                } else {
                    textures[ShadingModelExportGBufferA] = deferredOutput->gbufferA;
                    textures[ShadingModelExportGBufferB] = deferredOutput->gbufferB;
                    textures[ShadingModelExportGBufferC] = deferredOutput->gbufferC;
                    textures[ShadingModelExportGBufferD] = deferredOutput->gbufferD;
                }

                for (uint32 index = 0; ok && index < ShadingModelExportCount; ++index) {
                    if (textures[index].IsNull()) {
                        continue;
                    }

                    auto handle = graph.ExportTexture(textures[index]);
                    ok = handle.IsOk();
                    exported[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                Check(ok, "scene G outputs export");
                // 장면 R(34.2절 RS10b·RS10c): 마지막 프레임 SSR·깊이·velocity(있으면)·시간 필터
                // 출력(있으면)과 그 상수다.
                if (ok && ssrScene && frame == lastFrame) {
                    // Forward+ SSR 판(RS10d2)은 Forward+ view 깊이만이다(위치를 다시 만든다).
                    const render::GraphTexture ssrTextures[ScreenSpaceReflectionExportCount] = {
                        out.ssrForwardView ? render::GraphTexture{}
                                           : deferredOutput->screenSpaceReflections,
                        out.ssrForwardView ? forwardOutput->depth : deferredOutput->depth,
                        out.ssrForwardView ? render::GraphTexture{} : deferredOutput->velocity};
                    out.ssrTemporalSetup = deferredOutput->screenSpaceReflectionTemporalSetup;
                    for (uint32 index = 0; ok && index < ScreenSpaceReflectionExportCount;
                         ++index) {
                        if (ssrTextures[index].IsNull()) {
                            continue;
                        }

                        auto handle = graph.ExportTexture(ssrTextures[index]);
                        ok = handle.IsOk();
                        ssrExported[index] = handle ? handle.Value() : render::RenderHandle{};
                    }

                    Check(ok, "scene R outputs export");
                }

                // 장면 V 직접광 프레임(36.4b절 VC4c): 깊이·GBuffer A·화면 irradiance다.
                if (ok && voxelScene && frame == ShadingModelDirectFrame) {
                    const render::GraphTexture directTextures[7] = {
                        forwardOutput->depth,
                        deferredOutput->depth,
                        deferredOutput->gbufferA,
                        forwardOutput->screenIndirectIrradiance,
                        deferredOutput->screenIndirectIrradiance,
                        deferredOutput->gbufferB,
                        deferredOutput->screenVoxelSpecular};
                    // 모드 0은 irradiance가 두 view 공용 검은 1×1이라 export하지
                    // 않는다(ReadExported는 null handle을 빈 값으로 둔다).
                    // 모드 2는 GBuffer B·화면 반사(36.4d절 VC6)도 읽는다.
                    const uint32 directCount = out.voxelSettings.integrationMode >= 2   ? 7u
                                               : out.voxelSettings.integrationMode >= 1 ? 5u
                                                                                        : 3u;
                    for (uint32 index = 0; ok && index < directCount; ++index) {
                        // 시간 필터 run(36.4e절 VC7b)은 렌더러가 irradiance·반사를 history로
                        // export한다(그 handle에서 읽는다).
                        if (out.voxelSettings.temporalFilter &&
                            (index == 3 || index == 4 || index == 6)) {
                            continue;
                        }

                        auto handle =
                            directTextures[index].IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                                : graph.ExportTexture(directTextures[index]);
                        ok = handle.IsOk();
                        voxelDirectExports[index] =
                            handle ? handle.Value() : render::RenderHandle{};
                    }

                    Check(ok, "scene V direct frame depth, GBuffer A and irradiance export");
                    // 반투명 GI 볼륨(36.4e절 VC7a)은 모드 ≥ 1·볼륨 켬일 때만 있다.
                    const bool volumeExpected = out.voxelSettings.integrationMode >= 1 &&
                                                out.voxelSettings.translucencyVolume;
                    const render::GraphTexture volume = deferredOutput->voxelTranslucencyVolume;
                    Check(volume.IsNull() != volumeExpected,
                          "scene V translucency volume exists only when it is turned on");
                    if (ok && !volume.IsNull()) {
                        auto handle = graph.ExportTexture(volume);
                        ok = handle.IsOk();
                        voxelTranslucencyExport = handle ? handle.Value() : render::RenderHandle{};
                        Check(ok, "scene V translucency volume export");
                    }

                    if (ok && out.voxelSettings.sunShadowMap) {
                        auto handle =
                            deferredOutput->shadowAtlas.IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                                : graph.ExportTexture(deferredOutput->shadowAtlas);
                        ok = handle.IsOk();
                        voxelSunAtlasExport = handle ? handle.Value() : render::RenderHandle{};
                        Check(ok, "scene V sun shadow map run exports the shadow atlas");
                    }
                }

                // 장면 V(36.4a절 VC3b): 마지막 프레임의 깊이·GBuffer A·화면 AO다.
                if (ok && voxelScene && frame == lastFrame) {
                    const render::GraphTexture voxelTextures[4] = {
                        forwardOutput->depth, deferredOutput->depth,
                        forwardOutput->screenAmbientOcclusion,
                        deferredOutput->screenAmbientOcclusion};
                    for (uint32 index = 0; ok && index < 4; ++index) {
                        auto handle =
                            voxelTextures[index].IsNull()
                                ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                                : graph.ExportTexture(voxelTextures[index]);
                        ok = handle.IsOk();
                        voxelExports[index] = handle ? handle.Value() : render::RenderHandle{};
                    }

                    Check(ok, "scene V depth and screen AO export");
                    for (uint32 path = 0; ok && path < 2; ++path) {
                        const render::ViewId id =
                            views[path == VoxelSceneForwardPath ? ShadingModelForwardView
                                                                : ShadingModelDeferredView]
                                .id;
                        for (const render::RenderViewResult& result : renderer.Views()) {
                            if (result.view.id == id && !result.reflectionCapture &&
                                !result.skyLightCapture) {
                                out.voxel[path].view = result.view;
                            }
                        }
                    }
                }

                // 장면 T(34.2절 RS10e2): 그림자 프레임 Deferred 깊이와 셰이더가 읽은 광원
                // 데이터·view 상수다.
                if (ok && contactScene && frame == ShadingModelShadowedFrame) {
                    auto handle =
                        deferredOutput->depth.IsNull()
                            ? Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument)
                            : graph.ExportTexture(deferredOutput->depth);
                    ok = handle.IsOk();
                    contactDepthExport = handle ? handle.Value() : render::RenderHandle{};
                    bool copied = false;
                    for (const render::RenderViewResult& result : renderer.Views()) {
                        if (result.view.id != views[ShadingModelDeferredView].id ||
                            result.reflectionCapture) {
                            continue;
                        }

                        out.contactConstants = result.constants;
                        const auto& data = result.lightGrid.forwardLightData;
                        copied = out.contactLightData.TryResize(data.Size()).IsOk();
                        for (usize index = 0; copied && index < data.Size(); ++index) {
                            out.contactLightData[index] = data[index];
                        }
                    }

                    ok = ok && copied;
                    Check(ok, "scene T shadowed frame depth, light data and view constants export");
                }
                // GBuffer D를 받지 못하는 형식은 Deferred view가 profile을 그리지 않아 타일이 없다.
                if (ok && tileSlot < SubsurfaceTileFrameCount && out.deferredCustomData) {
                    const render::GraphBuffer tileBuffers[SubsurfaceTileBufferCount] = {
                        deferredOutput->subsurfaceTileFlags, deferredOutput->subsurfaceTileLists,
                        deferredOutput->subsurfaceTileCounts,
                        deferredOutput->subsurfaceTileDispatch};
                    for (uint32 index = 0; ok && index < SubsurfaceTileBufferCount; ++index) {
                        ok = !tileBuffers[index].IsNull();
                        auto handle =
                            ok ? graph.ExportBuffer(tileBuffers[index],
                                                    graphics::ResourceAccess::SrvCompute)
                               : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
                        ok = handle.IsOk();
                        tileExports[index] = handle ? handle.Value() : render::RenderHandle{};
                    }

                    SubsurfaceTileReadback& tiles = out.subsurfaceTiles[tileSlot];
                    tiles.halfRes = tileSlot == SubsurfaceTileFrameHalfRes;
                    tiles.threshold = views[ShadingModelDeferredView].subsurfaceSubpixelThreshold;
                    tiles.subsurfaceScale = views[ShadingModelDeferredView].subsurfaceScale;
                    tiles.recombineMode = deferredOutput->subsurfaceRecombineMode;
                    tiles.tileDimension = deferredOutput->subsurfaceTileDimension;
                    Check(ok, "scene I subsurface tile buffers exist and export");
                    // setup·분리형 입력 깊이와 결과 셋이다(32.8.4절 RS9b3b).
                    const render::GraphTexture separableTextures[SubsurfaceSeparableTextureCount] =
                        {deferredOutput->depth, deferredOutput->subsurfaceSetup,
                         deferredOutput->subsurfaceSubpassOne,
                         deferredOutput->subsurfaceSubpassTwo};
                    for (uint32 index = 0; ok && index < SubsurfaceSeparableTextureCount; ++index) {
                        ok = !separableTextures[index].IsNull();
                        auto handle =
                            ok ? graph.ExportTexture(separableTextures[index])
                               : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
                        ok = handle.IsOk();
                        separableExports[index] = handle ? handle.Value() : render::RenderHandle{};
                    }

                    tiles.frameIndexMod8 = static_cast<uint32>(frame % ViewFrameIndexModulus);
                    tiles.sampleSet = views[ShadingModelDeferredView].subsurfaceSampleSet;
                    tiles.bilinear = views[ShadingModelDeferredView].subsurfaceBilinearFilter;
                    Check(ok, "scene I subsurface separable textures exist and export");
                }
            }

            // 첫 프레임은 아래 대조 export가 개수 버퍼를 함께 export한다(한 버퍼는 한 번만).
            if (ok && burleyFrame && frame != ShadingModelBurleyFirstFrame &&
                out.deferredCustomData && !deferredOutput->subsurfaceTileCounts.IsNull()) {
                auto counts = graph.ExportBuffer(deferredOutput->subsurfaceTileCounts,
                                                 graphics::ResourceAccess::SrvCompute);
                ok = counts.IsOk();
                burleyCountsExport = counts ? counts.Value() : render::RenderHandle{};
            }

            if (ok && frame == ShadingModelBurleyFirstFrame && out.deferredCustomData) {
                const render::GraphTexture textures[BurleyTextureExportCount] = {
                    deferredOutput->gbufferA,
                    deferredOutput->gbufferB,
                    deferredOutput->gbufferC,
                    deferredOutput->gbufferD,
                    deferredOutput->sceneColorBeforeSubsurface,
                    deferredOutput->depth,
                    deferredOutput->subsurfaceSetup,
                    deferredOutput->subsurfaceSubpassOne,
                    deferredOutput->subsurfaceProfileIds};
                for (uint32 index = 0; ok && index < BurleyTextureExportCount; ++index) {
                    ok = !textures[index].IsNull();
                    auto handle =
                        ok ? graph.ExportTexture(textures[index])
                           : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
                    ok = handle.IsOk();
                    burleyTextureExports[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                const render::GraphBuffer buffers[BurleyBufferExportCount] = {
                    deferredOutput->subsurfaceTileTypeFlags, deferredOutput->subsurfaceTileLists,
                    deferredOutput->subsurfaceTileCounts};
                for (uint32 index = 0; ok && index < BurleyBufferExportCount; ++index) {
                    ok = !buffers[index].IsNull();
                    auto handle =
                        ok ? graph.ExportBuffer(buffers[index],
                                                graphics::ResourceAccess::SrvCompute)
                           : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
                    ok = handle.IsOk();
                    burleyBufferExports[index] = handle ? handle.Value() : render::RenderHandle{};
                }

                SubsurfaceBurleyReadback& burley = out.subsurfaceBurley;
                const render::ViewDesc& deferred = views[ShadingModelDeferredView];
                burley.tileDimension = deferredOutput->subsurfaceTileDimension;
                burley.frameNumber = static_cast<uint32>(frame);
                burley.frameIndexMod8 = static_cast<uint32>(frame % ViewFrameIndexModulus);
                burley.subsurfaceScale = deferred.subsurfaceScale;
                burley.minMipsTileCount = deferred.subsurfaceBurleyMinMipsTileCount;
                burley.profileIdCache = deferred.subsurfaceBurleyProfileIdCache;
                burley.bilateralNormal = deferred.subsurfaceBurleyBilateralNormal;
                Check(ok, "scene I Burley frame outputs exist and export");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene G graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene G frame");
        if (ok && ssrScene) {
            ReadScreenSpaceReflectionFrame(
                device, handles, gpu, renderer, sceneId,
                views[out.ssrForwardView ? ShadingModelForwardView : ShadingModelDeferredView].id,
                frame, lastFrame, ssrExported, out);
        }

        for (const render::RenderHandle handle : ssrExported) {
            if (!handle.IsNull()) {
                RetireHandle(device, handles, handle, removals);
            }
        }

        if (ok && contactScene && frame == ShadingModelShadowedFrame) {
            out.contactPresent = !contactDepthExport.IsNull() &&
                                 ReadExported(device, handles, contactDepthExport,
                                              pixels * sizeof(float), out.contactDepth);
            Check(out.contactPresent, "scene T shadowed frame depth reads back");
        }

        // voxel 반사 history다. 반사를 추적하지 않는 Forward+ view는 1×1 0이다(36.6a절 BW5a):
        // 그 값을 읽어 0인지 보고 화면 크기 0으로 채운다(대조 함수는 두 경로를 같은 크기로 본다).
        const auto readVoxelSpecular = [&](uint32 path, render::RenderHandle handle, usize pixels,
                                           Array<uint8>& specularOut) noexcept {
            if (path != VoxelSceneForwardPath) {
                return ReadExported(device, handles, handle, pixels * 8, specularOut);
            }

            uint8 single[8] = {};
            auto texture = handles.Texture(handle);
            bool zero =
                texture && device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(single, 8)).IsOk();
            for (const uint8 byte : single) {
                zero = zero && byte == 0;
            }

            Check(zero, "scene V Forward+ voxel specular target is a 1x1 zero (not traced)");
            if (!zero || !specularOut.TryResize(pixels * 8)) {
                return false;
            }

            for (uint8& byte : specularOut) {
                byte = 0;
            }

            return true;
        };
        // 장면 V 시간 필터 run(36.4e절 VC7b)의 첫 프레임 history(irradiance·반사·device Z)다.
        if (ok && voxelScene && out.voxelSettings.temporalFilter && frame == FirstFrame) {
            const usize temporalPixels = static_cast<usize>(out.size.x) * out.size.y;
            for (uint32 path = 0; path < 2; ++path) {
                const render::RendererGpu::VoxelConeTracingInfo info = gpu.LatestVoxelConeTracing(
                    sceneId, views[path == VoxelSceneForwardPath ? ShadingModelForwardView
                                                                 : ShadingModelDeferredView]
                                 .id);
                VoxelSceneViewReadback& voxel = out.voxel[path];
                const bool read =
                    !info.historyLighting.IsNull() && !info.historySpecular.IsNull() &&
                    !info.historyDepth.IsNull() &&
                    ReadExported(device, handles, info.historyLighting, temporalPixels * 8,
                                 voxel.temporalFirstLighting) &&
                    readVoxelSpecular(path, info.historySpecular, temporalPixels,
                                      voxel.temporalFirstSpecular) &&
                    ReadExported(device, handles, info.historyDepth, temporalPixels * sizeof(float),
                                 voxel.temporalFirstDepth);
                Check(read, "scene V temporal first frame history reads back");
            }
        }

        // 장면 V 직접광 프레임(36.4b절 VC4b): 광원이 있는 프레임의 radiance atlas와 그 장면
        // 광원이다 (radiance는 매 프레임 새로 만들고 다음 프레임에 retire — 그 프레임에 읽는다).
        if (ok && voxelScene && frame == ShadingModelDirectFrame) {
            const usize directPixels = static_cast<usize>(out.size.x) * out.size.y;
            const bool directRead =
                ReadExported(device, handles, voxelDirectExports[0], directPixels * sizeof(float),
                             out.voxel[VoxelSceneForwardPath].directDepth) &&
                ReadExported(device, handles, voxelDirectExports[1], directPixels * sizeof(float),
                             out.voxel[VoxelSceneDeferredPath].directDepth) &&
                ReadExported(device, handles, voxelDirectExports[2], directPixels * sizeof(uint32),
                             out.voxel[VoxelSceneDeferredPath].directGBufferA) &&
                ReadExported(device, handles, voxelDirectExports[3], directPixels * 8,
                             out.voxel[VoxelSceneForwardPath].irradiance) &&
                ReadExported(device, handles, voxelDirectExports[4], directPixels * 8,
                             out.voxel[VoxelSceneDeferredPath].irradiance) &&
                ReadExported(device, handles, voxelDirectExports[5], directPixels * 4,
                             out.voxel[VoxelSceneDeferredPath].directGBufferB) &&
                ReadExported(device, handles, voxelDirectExports[6], directPixels * 8,
                             out.voxel[VoxelSceneDeferredPath].specular);
            Check(directRead, "scene V direct frame irradiance reads back");
            // 시간 필터 run(36.4e절 VC7b): 둘째 프레임 출력은 렌더러 history handle에서, 재투영
            // 행렬은 그 프레임 view 결과에서 읽는다.
            if (out.voxelSettings.temporalFilter) {
                for (uint32 path = 0; path < 2; ++path) {
                    const render::ViewId id =
                        views[path == VoxelSceneForwardPath ? ShadingModelForwardView
                                                            : ShadingModelDeferredView]
                            .id;
                    const render::RendererGpu::VoxelConeTracingInfo info =
                        gpu.LatestVoxelConeTracing(sceneId, id);
                    VoxelSceneViewReadback& temporal = out.voxel[path];
                    const bool read = !info.historyLighting.IsNull() &&
                                      !info.historySpecular.IsNull() &&
                                      ReadExported(device, handles, info.historyLighting,
                                                   directPixels * 8, temporal.irradiance) &&
                                      readVoxelSpecular(path, info.historySpecular, directPixels,
                                                        temporal.specular);
                    temporal.temporalFrame = info.temporalFrame;
                    for (const render::RenderViewResult& result : renderer.Views()) {
                        if (result.view.id == id && !result.reflectionCapture &&
                            !result.skyLightCapture) {
                            temporal.temporalClipToPrevClip = result.clipToPrevClip;
                        }
                    }

                    Check(read, "scene V temporal second frame output reads back");
                }
            }
            VoxelSceneViewReadback& voxel = out.voxel[VoxelSceneDeferredPath];
            if (!voxelTranslucencyExport.IsNull()) {
                voxel.translucencyGrid = IntVec2(0, 0);
                for (const render::RenderViewResult& result : renderer.Views()) {
                    if (result.view.id == views[ShadingModelDeferredView].id &&
                        !result.reflectionCapture && !result.skyLightCapture) {
                        voxel.translucencyGrid =
                            render::VoxelTranslucencyGridSize(result.view.renderSize);
                    }
                }

                const usize volumeBytes = static_cast<usize>(voxel.translucencyGrid.x) *
                                          render::VoxelTranslucencySliceCount *
                                          voxel.translucencyGrid.y * 8;
                const bool volumeRead =
                    volumeBytes != 0 && ReadExported(device, handles, voxelTranslucencyExport,
                                                     volumeBytes, voxel.translucencyVolume);
                Check(volumeRead, "scene V translucency volume reads back");
            }

            const render::RendererGpu::VoxelConeTracingInfo info =
                gpu.LatestVoxelConeTracing(sceneId, views[ShadingModelDeferredView].id);
            const usize resolution = out.voxelSettings.brickPoolResolution;
            // 다시 주입한 단계 비트(43.5a절 BW1 — 0이면 직전 radiance를 이어 썼다)다.
            out.voxelInjectedLevels = info.injectedLevels;
            // 전파가 있으면 직접 주입 R₀도 읽는다(36.4c절 VC5).
            if (!info.directRadianceAtlas.IsNull()) {
                auto direct = handles.Texture(info.directRadianceAtlas);
                const usize directBytes = resolution * resolution * resolution * 8;
                const bool directRadianceRead =
                    direct && voxel.directRadiance.TryResize(directBytes) &&
                    device.ReadTexture(direct.Value(), 0, 0, voxel.directRadiance.View()).IsOk();
                Check(directRadianceRead, "scene V direct voxel radiance reads back");
            }

            auto radiance = handles.Texture(info.radianceAtlas);
            const bool read =
                !info.radianceAtlas.IsNull() && radiance &&
                voxel.radiance.TryResize(resolution * resolution * resolution * 8) &&
                device.ReadTexture(radiance.Value(), 0, 0, voxel.radiance.View()).IsOk();
            // 6방향 텍스처(36.6d절 BW5d — 방향 run만)다.
            if (out.voxelSettings.directional) {
                const render::RenderHandle directionalHandles[2] = {info.directionalOdd,
                                                                    info.directionalEven};
                Array<uint8>* const directionalBytes[2] = {&voxel.directionalOdd,
                                                           &voxel.directionalEven};
                bool directionalRead = true;
                for (uint32 parity = 0; directionalRead && parity < 2; ++parity) {
                    const graphics::TextureDesc desc =
                        render::VoxelDirectionalDesc(out.voxelSettings, parity == 0);
                    auto texture = handles.Texture(directionalHandles[parity]);
                    directionalRead =
                        !directionalHandles[parity].IsNull() && texture &&
                        directionalBytes[parity]->TryResize(static_cast<usize>(desc.width) *
                                                            desc.height * desc.depth * 8) &&
                        device.ReadTexture(texture.Value(), 0, 0, directionalBytes[parity]->View())
                            .IsOk();
                }

                Check(directionalRead, "scene V directional textures read back");
            }
            // voxel 전용 태양 그림자(36.6e절 BW5e): Deferred view의 VoxelSun 자료(world)와 그 광원
            // 행이다.
            voxel.sunShadowMap = false;
            uint32 sunRow = 0;
            if (out.voxelSettings.sunShadowMap) {
                const render::ShadowFrame& shadows = renderer.Shadows();
                const Span<const render::RenderViewResult> results = renderer.Views();
                for (usize viewIndex = 0; viewIndex < results.Size(); ++viewIndex) {
                    if (results[viewIndex].view.id != views[ShadingModelDeferredView].id) {
                        continue;
                    }

                    for (const render::ShadowViewSetup& setup : shadows.views) {
                        if (setup.kind == render::ShadowViewKind::VoxelSun &&
                            setup.viewIndex == viewIndex && setup.index < render::VoxelMaxLevels) {
                            voxel.sunLevels[setup.index] =
                                render::MakeVoxelSunLevel(setup, Vec3d(0.0, 0.0, 0.0));
                            voxel.sunShadowMap = voxel.sunShadowMap || setup.placed;
                            sunRow = setup.lightRow;
                        }
                    }
                }

                voxel.sunAtlasSize = shadows.atlas.size;
                Array<uint8> atlasBytes(allocator);
                const usize atlasTexels =
                    static_cast<usize>(voxel.sunAtlasSize) * voxel.sunAtlasSize;
                const bool atlasRead = voxel.sunShadowMap &&
                                       ReadExported(device, handles, voxelSunAtlasExport,
                                                    atlasTexels * sizeof(uint16), atlasBytes) &&
                                       atlasBytes.Size() == atlasTexels * sizeof(uint16) &&
                                       voxel.sunDepth.TryResize(atlasTexels);
                if (atlasRead) {
                    for (usize texel = 0; texel < atlasTexels; ++texel) {
                        uint16 value = 0;
                        memcpy(&value, atlasBytes.Data() + texel * sizeof(uint16), sizeof(value));
                        voxel.sunDepth[texel] = static_cast<float>(value) / 65535.0f;
                    }
                }

                Check(atlasRead,
                      "scene V sun shadow map views are placed and the atlas reads back");
                voxel.sunShadowMap = voxel.sunShadowMap && atlasRead;
            }

            voxel.lights.Clear();
            if (const render::RenderScene* lit = renderer.FindScene(sceneId)) {
                const render::RenderLightTable& table = lit->Lights();
                for (uint32 row = 0; row < table.RowCount(); ++row) {
                    if (table.IsRowAlive(row)) {
                        if (row == sunRow) {
                            voxel.sunLightIndex = static_cast<uint32>(voxel.lights.Size());
                        }

                        (void)voxel.lights.TryPushBack(render::VoxelInjectLightFrom(
                            table.Desc(row), table.LightingColor(row)));
                    }
                }
            }

            Check(read && !voxel.lights.IsEmpty(),
                  "scene V direct frame voxel radiance reads back");
        }

        if (ok && voxelScene && frame == lastFrame) {
            const usize voxelPixels = static_cast<usize>(out.size.x) * out.size.y;
            const bool depthFloat = gpu.SceneDepthFormat() == graphics::PixelFormat::D32FloatS8Uint;
            bool read = depthFloat &&
                        ReadExported(device, handles, voxelExports[0], voxelPixels * sizeof(float),
                                     out.voxel[VoxelSceneForwardPath].depth) &&
                        ReadExported(device, handles, voxelExports[1], voxelPixels * sizeof(float),
                                     out.voxel[VoxelSceneDeferredPath].depth) &&
                        ReadExported(device, handles, voxelExports[2], voxelPixels * 4,
                                     out.voxel[VoxelSceneForwardPath].screen) &&
                        ReadExported(device, handles, voxelExports[3], voxelPixels * 4,
                                     out.voxel[VoxelSceneDeferredPath].screen);
            // brick atlas·페이지 테이블·창 원점은 view마다 렌더러 상태다(렌더러 소유 handle).
            for (uint32 path = 0; read && path < 2; ++path) {
                const render::RendererGpu::VoxelConeTracingInfo info = gpu.LatestVoxelConeTracing(
                    sceneId, views[path == VoxelSceneForwardPath ? ShadingModelForwardView
                                                                 : ShadingModelDeferredView]
                                 .id);
                VoxelSceneViewReadback& voxel = out.voxel[path];
                read = info.clipmap != nullptr && !info.atlas.IsNull() && !info.pageTable.IsNull();
                if (!read) {
                    break;
                }

                const usize resolution = out.voxelSettings.brickPoolResolution;
                const usize texels = resolution * resolution * resolution;
                auto atlas = handles.Texture(info.atlas);
                auto table = handles.Texture(info.pageTable);
                // 재질 atlas 셋(36.4b절 VC4a)이다.
                Array<uint8>* const materialBytes[3] = {&voxel.albedo, &voxel.normal,
                                                        &voxel.emissive};
                const usize materialTexelBytes[3] = {4, 4, 8};
                for (uint32 index = 0; read && index < 3; ++index) {
                    auto material = handles.Texture(info.materialAtlases[index]);
                    read = !info.materialAtlases[index].IsNull() && material &&
                           materialBytes[index]->TryResize(texels * materialTexelBytes[index]) &&
                           device.ReadTexture(material.Value(), 0, 0, materialBytes[index]->View())
                               .IsOk();
                }

                read =
                    atlas && table &&
                    voxel.atlas.TryResize(resolution * resolution * resolution * 4) &&
                    voxel.pageTable.TryResize(info.clipmap->PageTableTexelCount()) &&
                    device.ReadTexture(atlas.Value(), 0, 0, voxel.atlas.View()).IsOk() &&
                    device
                        .ReadTexture(table.Value(), 0, 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(voxel.pageTable.Data()),
                                                 voxel.pageTable.Size() * sizeof(uint32)))
                        .IsOk();
                for (uint32 level = 0; level < out.voxelSettings.levels && level < 8; ++level) {
                    voxel.origins[level] = info.clipmap->WindowOrigin(level);
                }
            }

            out.voxelPresent = read;
            Check(out.voxelPresent, "scene V voxel frame reads back");
        }

        for (const render::RenderHandle handle : voxelExports) {
            if (!handle.IsNull()) {
                RetireHandle(device, handles, handle, removals);
            }
        }

        for (const render::RenderHandle handle : voxelDirectExports) {
            if (!handle.IsNull()) {
                RetireHandle(device, handles, handle, removals);
            }
        }

        RetireHandle(device, handles, voxelTranslucencyExport, removals);
        RetireHandle(device, handles, voxelSunAtlasExport, removals);

        if (!contactDepthExport.IsNull()) {
            RetireHandle(device, handles, contactDepthExport, removals);
        }

        if (ok && frame == ShadingModelBurleyFirstFrame && out.deferredCustomData) {
            SubsurfaceBurleyReadback& burley = out.subsurfaceBurley;
            const usize tileCount = static_cast<usize>(burley.tileDimension.x) *
                                    static_cast<usize>(burley.tileDimension.y);
            const usize targetBytes = pixels * 4;
            const usize halfBytes = pixels * 4 * sizeof(uint16);
            Array<uint8>* targets[BurleyTextureExportCount] = {
                &burley.gbufferA, &burley.gbufferB,   &burley.gbufferC,
                &burley.gbufferD, &burley.lit,        &burley.depth,
                &burley.setup,    &burley.subpassOne, &burley.profileIds};
            const usize sizes[BurleyTextureExportCount] = {
                targetBytes, targetBytes, targetBytes,
                targetBytes, halfBytes,   pixels * sizeof(float),
                halfBytes,   halfBytes,   pixels * sizeof(uint32)};
            bool read = tileCount > 0;
            for (uint32 index = 0; read && index < BurleyTextureExportCount; ++index) {
                read = ReadExported(device, handles, burleyTextureExports[index], sizes[index],
                                    *targets[index]);
            }

            const usize counts[BurleyBufferExportCount] = {
                tileCount, tileCount * render::SubsurfaceTileTypeCount,
                render::SubsurfaceTileTypeCount};
            Array<uint32>* bufferTargets[BurleyBufferExportCount] = {&burley.typeFlags,
                                                                     &burley.lists, &burley.counts};
            for (uint32 index = 0; read && index < BurleyBufferExportCount; ++index) {
                auto buffer = handles.Buffer(burleyBufferExports[index]);
                read = buffer && bufferTargets[index]->TryResize(counts[index]) &&
                       device
                           .ReadBuffer(
                               buffer.Value(), 0,
                               Span<uint8>(reinterpret_cast<uint8*>(bufferTargets[index]->Data()),
                                           counts[index] * sizeof(uint32)))
                           .IsOk();
            }

            burley.present = read;
            if (read) {
                burleyTileCounts[0] = burley.counts[render::SubsurfaceTileTypeAfis];
                burleyTileCounts[1] = burley.counts[render::SubsurfaceTileTypeSeparable];
                burleyTileCounts[2] = burley.counts[render::SubsurfaceTileTypePassthrough];
            }

            Check(read, "scene I Burley frame outputs read back");
        }

        for (const render::RenderHandle handle : burleyTextureExports) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : burleyBufferExports) {
            RetireHandle(device, handles, handle, removals);
        }

        if (ok && !burleyCountsExport.IsNull()) {
            uint32 counts[render::SubsurfaceTileTypeCount] = {};
            auto buffer = handles.Buffer(burleyCountsExport);
            if (buffer &&
                device
                    .ReadBuffer(buffer.Value(), 0,
                                Span<uint8>(reinterpret_cast<uint8*>(counts), sizeof(counts)))
                    .IsOk()) {
                burleyTileCounts[0] = counts[render::SubsurfaceTileTypeAfis];
                burleyTileCounts[1] = counts[render::SubsurfaceTileTypeSeparable];
                burleyTileCounts[2] = counts[render::SubsurfaceTileTypePassthrough];
            }
        }

        RetireHandle(device, handles, burleyCountsExport, removals);
        if (ok && burleyFrame && out.deferredCustomData) {
            const IntVec2 scatterExtent = frame == ShadingModelBurleyExtentFrame
                                              ? IntVec2((out.size.x + 1) / 2, (out.size.y + 1) / 2)
                                              : out.size;
            CheckBurleyHistoryLifetime(
                device, handles,
                gpu.LatestSubsurfaceHistory(sceneId, views[ShadingModelDeferredView].id), frame,
                scatterExtent, burleyTileCounts, allocator);
        }

        if (ok && exportFrame) {
            const usize colorBytes = pixels * 4 * sizeof(uint16);
            const usize targetBytes = pixels * 4;
            bool read = true;
            if (frame == ShadingModelDirectFrame) {
                read = ReadExported(device, handles, exported[ShadingModelExportForward],
                                    colorBytes, out.directForward) &&
                       ReadExported(device, handles, exported[ShadingModelExportDeferred],
                                    colorBytes, out.directDeferred) &&
                       ReadExported(device, handles, exported[ShadingModelExportGBufferD],
                                    targetBytes, out.gbufferD) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterLit],
                                    colorBytes, out.directScatterLit) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterFinal],
                                    colorBytes, out.directScatterFinal);
            } else if (frame == ShadingModelShadowedFrame) {
                read = ReadExported(device, handles, exported[ShadingModelExportForward],
                                    colorBytes, out.shadowedForward) &&
                       ReadExported(device, handles, exported[ShadingModelExportDeferred],
                                    colorBytes, out.shadowedDeferred);
            } else if (transmissionFrame) {
                Array<uint8>* targets = transmissionCase != TransmissionCaseCount
                                            ? out.transmissionCases[transmissionCase].on
                                            : out.transmissionOff;
                read = ReadExported(device, handles, exported[ShadingModelExportForward],
                                    colorBytes, targets[TransmissionTargetForward]) &&
                       ReadExported(device, handles, exported[ShadingModelExportDeferred],
                                    colorBytes, targets[TransmissionTargetDeferred]) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterLit],
                                    colorBytes, targets[TransmissionTargetScatterLit]) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterFinal],
                                    colorBytes, targets[TransmissionTargetScatterFinal]);
                // 경우는 켬 프레임을 읽으면 있다(directional은 끔 프레임까지 — 끔이 켬 뒤다).
                if (transmissionCase != TransmissionCaseCount) {
                    out.transmissionCases[transmissionCase].present = read;
                } else {
                    out.transmissionCases[TransmissionCaseDirectional].present =
                        out.transmissionCases[TransmissionCaseDirectional].present && read;
                }
            } else {
                read = ReadExported(device, handles, exported[ShadingModelExportForward],
                                    colorBytes, out.indirectForward) &&
                       ReadExported(device, handles, exported[ShadingModelExportDeferred],
                                    colorBytes, out.indirectDeferred) &&
                       ReadExported(device, handles, exported[ShadingModelExportGBufferA],
                                    targetBytes, out.indirectGbufferA) &&
                       ReadExported(device, handles, exported[ShadingModelExportGBufferB],
                                    targetBytes, out.indirectGbufferB) &&
                       ReadExported(device, handles, exported[ShadingModelExportGBufferC],
                                    targetBytes, out.indirectGbufferC) &&
                       ReadExported(device, handles, exported[ShadingModelExportGBufferD],
                                    targetBytes, out.indirectGbufferD) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterLit],
                                    colorBytes, out.indirectScatterLit) &&
                       ReadExported(device, handles, exported[ShadingModelExportScatterFinal],
                                    colorBytes, out.indirectScatterFinal);
            }

            Check(read, "scene G frame textures read back");
            out.present = out.present && read;
        }

        if (ok && tileSlot < SubsurfaceTileFrameCount && out.deferredCustomData) {
            SubsurfaceTileReadback& tiles = out.subsurfaceTiles[tileSlot];
            const usize tileCount = static_cast<usize>(tiles.tileDimension.x) *
                                    static_cast<usize>(tiles.tileDimension.y);
            const usize counts[SubsurfaceTileBufferCount] = {
                tileCount, tileCount * render::SubsurfaceTileTypeCount,
                render::SubsurfaceTileTypeCount,
                render::SubsurfaceTileTypeCount * render::SubsurfaceTileDispatchUints};
            Array<uint32>* targets[SubsurfaceTileBufferCount] = {&tiles.flags, &tiles.lists,
                                                                 &tiles.counts, &tiles.dispatch};
            bool read = tileCount > 0;
            for (uint32 index = 0; read && index < SubsurfaceTileBufferCount; ++index) {
                auto buffer = handles.Buffer(tileExports[index]);
                read = buffer && targets[index]->TryResize(counts[index]) &&
                       device
                           .ReadBuffer(buffer.Value(), 0,
                                       Span<uint8>(reinterpret_cast<uint8*>(targets[index]->Data()),
                                                   counts[index] * sizeof(uint32)))
                           .IsOk();
            }

            tiles.present = read;
            Check(read, "scene I subsurface tile buffers read back");
            // 산란 extent(HalfRes는 ⌈장면 ÷ 2⌉)의 RGBA16Float 셋과 장면 깊이다.
            const IntVec2 scatterExtent =
                tiles.halfRes ? IntVec2((out.size.x + 1) / 2, (out.size.y + 1) / 2) : out.size;
            const usize scatterBytes = static_cast<usize>(scatterExtent.x) *
                                       static_cast<usize>(scatterExtent.y) * 4 * sizeof(uint16);
            const bool separableRead =
                ReadExported(device, handles, separableExports[0], pixels * sizeof(float),
                             tiles.depth) &&
                ReadExported(device, handles, separableExports[1], scatterBytes, tiles.setup) &&
                ReadExported(device, handles, separableExports[2], scatterBytes,
                             tiles.subpassOne) &&
                ReadExported(device, handles, separableExports[3], scatterBytes, tiles.subpassTwo);
            tiles.separablePresent = separableRead;
            Check(separableRead, "scene I subsurface separable textures read back");
        }

        for (const render::RenderHandle handle : tileExports) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : separableExports) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : exported) {
            RetireHandle(device, handles, handle, removals);
        }

        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            out.present = false;
            break;
        }

        // 장면 I 투과 프레임은 sky light를 끄므로 sky capture는 간접광 프레임 직후에 읽는다.
        if (frame == ShadingModelIndirectFrame) {
            readSkyCapture();
        }
    }

    if (!skyCaptureRead) {
        readSkyCapture();
    }

    // 장면 I: 렌더러 profile 테이블 상태(A·B 행, 행 수)와 atlas readback이다(32.6.12절 — 기대값은
    // 행 번호를 가정하지 않고 이 테이블 상태로 만든다). profile 변경은 첫 프레임에만 실으므로
    // 마지막 프레임 뒤의 테이블은 그 프레임 atlas가 반영한 테이블과 같다.
    if (out.kind == ShadingModelSceneKind::SubsurfaceProfile) {
        const render::RenderSubsurfaceProfileTable& table = renderer.SubsurfaceProfiles();
        const TestMaterial profileMaterials[SubsurfaceProfileSceneProfiles] = {
            TestMaterial::ProfileSkinDefault, TestMaterial::ProfileSkinCustom,
            TestMaterial::ProfileTransmission};
        bool live = true;
        for (uint32 index = 0; index < SubsurfaceProfileSceneProfiles; ++index) {
            const uint32 material = static_cast<uint32>(profileMaterials[index]);
            const render::RenderSubsurfaceProfileId id = content.profileIds[material][0];
            live = live && content.profileCounts[material] == 1 && table.Contains(id) &&
                   id.slot.index < content.profiles.Size();
            if (live) {
                out.subsurfaceProfileRows[index] = table.RowOf(id);
                out.subsurfaceProfiles[index] = content.profiles[id.slot.index].settings;
            }
        }

        out.subsurfaceTableRows = table.RowCount();
        Check(live, "scene I profiles are live in the renderer profile table");
        const render::RendererGpu::SubsurfaceAtlasHandles atlas =
            gpu.LatestSubsurfaceProfileAtlas(sceneId);
        auto atlasTexture = handles.Texture(atlas.texture);
        const usize atlasBytes =
            usize{atlas.height} * render::SubsurfaceAtlasRowValues * sizeof(uint16);
        const bool atlasRead =
            out.present && live && atlasTexture && atlas.height != 0 &&
            out.subsurfaceAtlas.TryResize(atlasBytes) &&
            device.ReadTexture(atlasTexture.Value(), 0, 0, out.subsurfaceAtlas.View()).IsOk();
        Check(atlasRead, "scene I subsurface profile atlas reads back");
        if (atlasRead) {
            out.subsurfaceAtlasHeight = atlas.height;
            out.subsurfaceAtlasFormat = atlas.format;
        } else {
            out.subsurfaceAtlas.Clear();
        }
    }

    close();
}

// 겹침 실행(32.3절 (f))이다: depth prepass 끔(Deferred base pass가 깊이를 쓰므로 가려진 그리기가
// 먼저 오면 그 GBuffer를 덮어쓴다), Deferred view 하나, 그림자 없는 장면 G 광원. 두 쌍 모두 앞이
// DefaultLit이고 뒤가 D 모델이다. 묶음은 메시 번호 순이라(InstanceBatches — 메시, 컬, 머티리얼)
// 쌍 0은 D 모델(메시 0)을 먼저, 쌍 1은 DefaultLit(메시 0)을 먼저 그린다. 셋째 프레임에서 D 모델
// 큐브를 빼고 넷째 프레임을 읽는다.
constexpr uint32 OverlapPairCount = 2;
const SceneInstance OverlapFronts[OverlapPairCount] = {
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(15.0, 30.0, 0.0), Vec3d(300.0, -90.0, 0.0))},
    {Shape::Cube, TestMaterial::LitConstant,
     Place(Vec3d(0.5, 0.5, 0.5), Rotator<double>(-15.0, -30.0, 0.0), Vec3d(300.0, 90.0, 0.0))}};
const SceneInstance OverlapBacks[OverlapPairCount] = {
    {Shape::Cube, TestMaterial::Subsurface,
     Place(Vec3d(0.8, 0.8, 0.8), Rotator<double>(10.0, 20.0, 0.0), Vec3d(450.0, -90.0, 0.0))},
    {Shape::Cube, TestMaterial::ClearCoat,
     Place(Vec3d(0.8, 0.8, 0.8), Rotator<double>(-10.0, -20.0, 0.0), Vec3d(450.0, 90.0, 0.0))}};
constexpr uint64 OverlapWithFrame = FirstFrame + 1;
constexpr uint64 OverlapRemoveFrame = FirstFrame + 2;
constexpr uint64 OverlapWithoutFrame = FirstFrame + 3;

// 픽셀마다 DefaultLit 앞 큐브가 뒤 D 모델 큐브를 가린 쌍 번호다(경계 1 픽셀은 뺀다).
void ReferenceOverlapWinners(const render::RenderView& view, Array<uint32>& out) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const int32 width = view.bufferSize.x;
    const int32 height = view.bufferSize.y;
    Array<uint32>& winners = out;
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            Vec3d origin;
            Vec3d direction;
            PixelCenterRay(view, x, y, origin, direction);
            uint32 winner = ShadingModelSceneMiss;
            for (uint32 pair = 0; pair < OverlapPairCount; ++pair) {
                const Mat4d front =
                    (OverlapFronts[pair].localToWorld * toCameraRelative).TryInverse().Value();
                const Mat4d back =
                    (OverlapBacks[pair].localToWorld * toCameraRelative).TryInverse().Value();
                double frontT = 1e300;
                double backT = 1e300;
                double u = 0.0;
                double v = 0.0;
                const bool frontHit =
                    IntersectMesh(Shape::Cube, front.TransformPoint(origin),
                                  front.TransformVector(direction), false, frontSign, frontT, u, v);
                const bool backHit =
                    IntersectMesh(Shape::Cube, back.TransformPoint(origin),
                                  back.TransformVector(direction), false, frontSign, backT, u, v);
                if (frontHit && backHit && frontT < backT) {
                    winner = pair;
                }
            }

            winners[static_cast<usize>(y) * width + x] = winner;
        }
    }

    // 경계(이웃 8 픽셀이 다른 쌍) 픽셀을 뺀다 — 둘째 목록에 마커를 모은 뒤 지운다.
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            const uint32 winner = winners[pixel] & ~0x8000'0000u;
            if (winner == (ShadingModelSceneMiss & ~0x8000'0000u)) {
                continue;
            }

            bool interior = x > 0 && y > 0 && x + 1 < width && y + 1 < height;
            for (int32 dy = -1; interior && dy <= 1; ++dy) {
                for (int32 dx = -1; interior && dx <= 1; ++dx) {
                    const uint32 neighbor =
                        winners[static_cast<usize>(y + dy) * width + x + dx] & ~0x8000'0000u;
                    interior = neighbor == winner;
                }
            }

            if (!interior) {
                winners[pixel] |= 0x8000'0000u;
            }
        }
    }

    for (uint32& winner : winners) {
        if ((winner & 0x8000'0000u) != 0) {
            winner = ShadingModelSceneMiss;
        }
    }
}

void RunShadingModelOverlap(graphics::Device& device, Allocator& allocator,
                            render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                            render::ShaderSet& projectShaders,
                            const render::SharedConstantSlotTable& slots, LoadedContent& content,
                            const MaterialMesh& cube, Array<render::RenderHandle>& removals,
                            ShadingModelOverlapReadback& out) noexcept {
    out.deferredCustomData = projectShaders.Library().Facts().limits.renderTargets >=
                             render::GBufferPassTargetsWithCustomData;
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    if (!out.winners.TryResize(pixels)) {
        Check(false, "scene G overlap CPU reference allocates");
        return;
    }

    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    // SSR은 장면 R만 켠다(34.2절 RS10b — 다른 장면의 CPU 참조에는 SSR이 없다).
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = content.builtins;
    gpuDesc.clearCoatBottomNormal = content.clearCoatBottomNormal;
    gpuDesc.irisNormal = content.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = content.forwardScreenSpaceReflections;
    gpuDesc.depthPrepass = false;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the scene G overlap renderer opens with its material context");
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    const uint32 materialAddCount = FillMaterialAdds(content, materialAdds);
    // 같은 큐브 메시를 두 번호로 더한다(묶음 순서 — 메시 0이 먼저).
    const render::RenderMeshAdd meshAdds[2] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(cube, false)}};
    constexpr uint32 InstanceCount = OverlapPairCount * 2;
    render::RenderMaterialId sections[InstanceCount];
    render::RenderInstanceAdd instanceAdds[InstanceCount];
    render::RenderInstanceId backIds[OverlapPairCount];
    for (uint32 index = 0; index < InstanceCount; ++index) {
        const uint32 pair = index / 2;
        const bool back = (index % 2) == 1;
        const SceneInstance& instance = back ? OverlapBacks[pair] : OverlapFronts[pair];
        // 쌍 0: 뒤 D 모델이 메시 0(먼저), 쌍 1: 앞 DefaultLit이 메시 0(먼저).
        const uint32 mesh = pair == 0 ? (back ? 0u : 1u) : (back ? 1u : 0u);
        sections[index] = MaterialIdOf(instance.material);
        instanceAdds[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        render::RenderInstanceDesc& instanceDesc = instanceAdds[index].desc;
        instanceDesc.mesh = meshAdds[mesh].id;
        instanceDesc.localToWorld = instance.localToWorld;
        instanceDesc.actorWorldPosition = instance.localToWorld.GetTranslation();
        instanceDesc.flags = render::RenderInstanceVisible;
        instanceDesc.sectionMaterials = Span<const render::RenderMaterialId>(&sections[index], 1);
        if (back) {
            backIds[pair] = instanceAdds[index].id;
        }
    }

    render::RenderLightAdd lightAdds[ShadingModelLightCount];
    for (uint32 index = 0; index < ShadingModelLightCount; ++index) {
        lightAdds[index] = render::RenderLightAdd{
            render::RenderLightId{SlotHandle{index, 1}},
            ShadingModelLight(index, false, ShadingModelSceneKind::ShadingModels)};
    }

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = view.renderSize;
    view.renderPath = render::RenderPath::Deferred;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    const render::RenderSceneId sceneId{6, 6, 0};
    out.present = true;
    for (uint64 frame = FirstFrame; frame <= OverlapWithoutFrame; ++frame) {
        render::RendererFramePacket packet;
        packet.scene = sceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (frame == FirstFrame) {
            packet.changes.materialAdds =
                Span<const render::RenderMaterialAdd>(materialAdds, materialAddCount);
            packet.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packet.changes.subsurfaceProfileAdds = content.profileAdds.View();
            packet.changes.meshAdds = meshAdds;
            packet.changes.adds = instanceAdds;
            packet.changes.lightAdds = lightAdds;
        } else if (frame == OverlapRemoveFrame) {
            packet.changes.removes = backIds;
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        render::RenderHandle exported{};
        const bool exportFrame = frame == OverlapWithFrame || frame == OverlapWithoutFrame;
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            ok = renderer.ApplyFrame(packet, frame).IsOk() &&
                 gpu.UploadScene(device, handles, sceneId).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, sceneId, outputs, frameRetired)
                     .IsOk() &&
                 FindOutput(outputs, view.id) != nullptr;
            Check(ok, "scene G overlap applies, uploads and adds the scene passes");
            if (ok && exportFrame) {
                const render::RendererSceneOutput& output = *FindOutput(outputs, view.id);
                if (frame == OverlapWithFrame) {
                    out.overlapHasCustomData = !output.gbufferD.IsNull();
                    ReferenceOverlapWinners(renderer.Views()[0].view, out.winners);
                } else {
                    out.removedHasCustomData = !output.gbufferD.IsNull();
                }

                auto handle = graph.ExportTexture(output.sceneColor);
                ok = handle.IsOk();
                exported = handle ? handle.Value() : render::RenderHandle{};
                Check(ok, "scene G overlap scene color exports");
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the scene G overlap graph executes");
            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the scene G overlap frame");
        if (ok && exportFrame) {
            const bool read = ReadExported(device, handles, exported, pixels * 4 * sizeof(uint16),
                                           frame == OverlapWithFrame ? out.withCustomData
                                                                     : out.withoutCustomData);
            Check(read, "scene G overlap scene color reads back");
            out.present = out.present && read;
        }

        RetireHandle(device, handles, exported, removals);
        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            out.present = false;
            break;
        }
    }

    close();
}

// 깊이 버퍼 값(NDC z)을 view z로 되돌린다(행 벡터 clip = (x, y, z, 1)·M — RendererSelfTest와 같다).
double ViewZOfDepth(const Mat4d& viewToClip, double depth) noexcept {
    return (viewToClip.At(3, 2) - depth * viewToClip.At(3, 3)) /
           (depth * viewToClip.At(2, 3) - viewToClip.At(2, 2));
}

// 보이는 대조 id(인스턴스 × 사분면)마다 안쪽 대조 픽셀이 이만큼은 있어야 한다(경계만 남은 id는
// 대조가 비어 위치 오류를 놓친다).
constexpr uint32 MinComparedPerId = 6;
// 경계 픽셀 가운데 어긋나도 되는 비율이다(래스터 규칙·보간 차이). 한 픽셀 밀리면 한쪽 경계 전부가
// 어긋나 넘는다.
constexpr double MaxBoundaryMismatchRatio = 0.1;

// 장면 색 하나를 CPU 참조와 대조한다(색, id별 대조 수, 경계 어긋남 비율).
void CheckColors(const char* label, const SceneRun& run, Span<const uint8> color,
                 Span<const PixelReference> reference) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    const ColorComparison result = CompareColors(
        label, run.view,
        Span<const uint16>(reinterpret_cast<const uint16*>(color.Data()), pixels * 4), reference);
    if (result.mismatches != 0) {
        printf("    %s: %u of %u compared pixels differ from the CPU reference\n", label,
               result.mismatches, result.compared);
    }

    Check(result.mismatches == 0, "the scene color matches the CPU material reference");
    Check(result.compared > pixels / 4 && result.compared > result.background,
          "material pixels are compared");
    uint32 referenceIds[CompareIds] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        ++referenceIds[CompareIdOf(reference[pixel].id)];
    }

    for (usize id = 0; id + 1 < CompareIds; ++id) {
        if (referenceIds[id] != 0 && result.perIdCompared[id] < MinComparedPerId) {
            printf("    %s: id %u has %u visible and %u compared pixels\n", label,
                   static_cast<uint32>(id), referenceIds[id], result.perIdCompared[id]);
            Check(false, "every visible material region has interior pixels compared");
        }
    }

    const double boundaryRatio =
        result.boundary == 0 ? 0.0
                             : static_cast<double>(result.boundaryMismatches) / result.boundary;
    if (boundaryRatio > MaxBoundaryMismatchRatio) {
        printf("    %s: %u of %u boundary pixels differ\n", label, result.boundaryMismatches,
               result.boundary);
    }

    Check(boundaryRatio <= MaxBoundaryMismatchRatio,
          "boundary pixels mostly match the CPU reference (no raster shift)");
}

// 장면 D 대조: 장면 색 = CPU 참조(둘째 프레임은 교체 전 체커, 셋째 프레임은 CheckerAlt), PDO
// 인스턴스 깊이 = 기하 깊이 + 10 cm.
// 장면 E(광원 장면)의 장면 색을 CPU 조명 참조(ForwardLightingReference — 같은 식)와 대조한다.
// 경계(이웃 8 픽셀의 인스턴스·면이 다름)는 뺀다. 허용 오차는 채널 2/255 + 2%다(24.5절).
// CPU 조명 참조의 닫힌 꼴 확인이다(GPU 식과 독립 — 같은 해석 오류를 공유하지 않게): roughness 1,
// source 0, 수직 입사(N = V = L)에서 D = 1/π, Vis = 1/4, F = F0이라 반사 = F0/(4π), 확산 =
// DiffuseColor/π.
void CheckLightingReferenceClosedForm() noexcept {
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    const Vec3d normal(0.0, 0.0, 1.0);
    constexpr double ReferencePi = 3.14159265358979323846;
    ReferenceSurface gray;
    gray.baseColor = Vec3d(0.5, 0.5, 0.5);
    gray.roughness = 1.0;
    const Vec3d dielectric = ReferenceDirectLighting(gray, Vec3d(), normal, normal,
                                                     Span<const render::RenderLightDesc>(&sun, 1));
    // 비금속 F0 = 0.08 × 0.5 = 0.04.
    const double expectedGray = (0.5 + 0.04 / 4.0) / ReferencePi;
    ReferenceSurface red;
    red.baseColor = Vec3d(1.0, 0.0, 0.0);
    red.metallic = 1.0;
    red.roughness = 1.0;
    const Vec3d metal = ReferenceDirectLighting(red, Vec3d(), normal, normal,
                                                Span<const render::RenderLightDesc>(&sun, 1));
    const double expectedRed = 1.0 / (4.0 * ReferencePi);
    // 정규화 cos(1e-5 더함)과 roughness 하한만큼의 차이다.
    constexpr double ClosedFormTolerance = 1e-4;
    Check(math::Abs(dielectric.x - expectedGray) < ClosedFormTolerance &&
              math::Abs(dielectric.z - expectedGray) < ClosedFormTolerance &&
              math::Abs(metal.x - expectedRed) < ClosedFormTolerance &&
              math::Abs(metal.y) < ClosedFormTolerance,
          "the CPU lighting reference matches the closed form at normal incidence");
}

// 그림자 CPU 참조(RS3d 26.8절)다. 표면 → 광원 ray는 법선·ray 쪽으로 이만큼(cm) 띄워 시작한다.
constexpr double ShadowRayOffset = 0.5;
// 반그림자 반경 = 그 그림자 world texel × 이 수 + 여유(cm)이고 접평면 위 이만큼의 점을 본다.
constexpr double PenumbraTexels = 6.0;
constexpr double PenumbraMargin = 1.0;
constexpr uint32 PenumbraSamples = 8;
// 수신면 기울기: PCF 번짐은 texel ÷ (n·L)로 늘어난다 — n·L은 이 값 아래로 내리지 않는다(리뷰).
constexpr double PenumbraMinCosine = 0.25;
// 광원마다(와 pancaking cube가) 가린 대조 픽셀이 이보다 많아야 한다. 가림을 세는 픽셀은 그 광원
// 그림자를 빼먹었을 때의 차이(기여 × fade)가 어느 채널에서 허용 오차의 이 배수를 넘는 곳이다 —
// 덮임 확인이 곧 "그림자를 빼먹으면 불일치"다(리뷰).
constexpr uint32 MinShadowedPixels = 100;
constexpr double ShadowCoverageToleranceMultiple = 2.0;
// 가림 마커 비트: 광원 i는 1 << i, pancaking cube가 directional을 가림은 이 비트다.
constexpr uint32 PancakeShadowBit = 1u << SceneELightCount;

// 카메라 기준(translated) 점에서 광원 쪽 ray를 가리는 장면 E 인스턴스다(없으면 NoHit). inverses는
// 인스턴스마다 (localToWorld × 카메라 기준 이동)의 역행렬이다.
uint32 ShadowOccluder(const Vec3d& translated, const Vec3d& normal,
                      const render::RenderLightDesc& light, const Vec3d& cameraLocation,
                      const Mat4d (&inverses)[SceneECount], double frontSign) noexcept {
    Vec3d toLight = light.direction;
    double maxT = 1e300;
    const Vec3d lightPosition = light.position - cameraLocation;
    if (light.kind != render::RenderLightKind::Directional) {
        const Vec3d offset = lightPosition - translated;
        const double distance = offset.Length();
        if (!(distance > 4.0 * ShadowRayOffset)) {
            return NoHit;
        }

        toLight = offset / distance;
    }

    const Vec3d start = translated + normal * ShadowRayOffset + toLight * ShadowRayOffset;
    Vec3d direction = toLight;
    if (light.kind != render::RenderLightKind::Directional) {
        // 띄운 시작점에서 광원까지다(광원을 지나지 않는다 — 리뷰).
        const Vec3d offset = lightPosition - start;
        maxT = offset.Length();
        direction = offset / maxT;
    }

    const Vec3d origin = start;
    toLight = direction;
    double bestT = maxT;
    uint32 occluder = NoHit;
    for (uint32 index = 0; index < SceneECount; ++index) {
        double u = 0.0;
        double v = 0.0;
        if (IntersectMesh(SceneE[index].shape, inverses[index].TransformPoint(origin),
                          inverses[index].TransformVector(toLight), true, frontSign, bestT, u, v)) {
            occluder = index;
        }
    }

    return occluder;
}

// 장면 E 경로 수(0 Forward+ view 0, 1 Deferred view 1 — 각자 CSM·반그림자 마커)다.
constexpr uint32 LitPathCount = 2;

// 반그림자 반경(cm)이다: directional은 그 경로 view의 픽셀 view 깊이 단 world texel(FadePlane 뒤
// 전환 구간이면 다음 단과 큰 값), local은 광원 거리에서 면 한 texel이다(두 경로가 같다).
double PenumbraRadius(const SceneRun& run, uint32 light, const render::RenderLightDesc& desc,
                      double viewDepth, double lightDistance, uint32 path) noexcept {
    double texel = 0.0;
    if (desc.kind == render::RenderLightKind::Directional) {
        const uint32 count = run.cascadeCount[path];
        const LitCascade* cascades = run.cascades[path];
        for (uint32 index = 0; index < count; ++index) {
            if (viewDepth < cascades[index].splitFar || index + 1 == count) {
                texel = cascades[index].texel;
                if (viewDepth > cascades[index].fadePlane && index + 1 < count) {
                    texel = math::Max(texel, cascades[index + 1].texel);
                }

                break;
            }
        }
    } else {
        const LitShadow& shadow = run.shadows[light];
        texel = 2.0 * lightDistance /
                (shadow.cotHalfFov * static_cast<double>(shadow.inner > 0 ? shadow.inner : 1u));
    }

    return PenumbraTexels * texel + PenumbraMargin;
}

void CheckLitScene(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    CheckLightingReferenceClosedForm();
    const render::RenderView& view = run.litView;
    const int32 width = view.bufferSize.x;
    const int32 height = view.bufferSize.y;
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    render::RenderLightDesc lights[SceneELightCount];
    for (uint32 index = 0; index < SceneELightCount; ++index) {
        lights[index] = SceneELight(index);
    }

    ReferenceSurface surface;
    surface.baseColor = Vec3d(LitBaseColor[0], LitBaseColor[1], LitBaseColor[2]);
    surface.metallic = LitMetallic;
    surface.roughness = LitRoughness;
    surface.specular = LitSpecular;
    const float* emissive = ConstantEmissive[static_cast<uint32>(TestMaterial::LitConstant)];
    // 픽셀마다 (인스턴스 × 8 + 면 축) id와 기대 색이다.
    const usize pixels = static_cast<usize>(width) * height;
    Array<uint32> ids(allocator);
    Array<Vec3d> expected(allocator);
    // Deferred 참조(25.5절 RS2c): CPU 법선과 GBuffer 양자화를 거친
    // 표면(DecodeGBuffer(EncodeGBuffer))의 조명이다.
    Array<Vec3d> normals(allocator);
    Array<Vec3d> expectedDeferred(allocator);
    // 그림자(RS3d 26.8절): 반그림자 마커(경로 비트 — 그 경로는 대조 안 함)와 가림 마커 비트다.
    Array<uint32> penumbra(allocator);
    Array<uint32> shadowBits(allocator);
    // 광원마다 픽셀 중심 가림·기여 비트와 반그림자 반경(픽셀 — 화면 경계 넓히기)이다.
    Array<uint32> occludedBits(allocator);
    Array<uint32> contributesBits(allocator);
    Array<float> penumbraPixels(allocator);
    if (!ids.TryResize(pixels) || !expected.TryResize(pixels) || !normals.TryResize(pixels) ||
        !expectedDeferred.TryResize(pixels) || !penumbra.TryResize(pixels) ||
        !shadowBits.TryResize(pixels) || !occludedBits.TryResize(pixels) ||
        !contributesBits.TryResize(pixels) ||
        !penumbraPixels.TryResize(pixels * SceneELightCount * LitPathCount)) {
        Check(false, "the lit CPU reference allocates");
        return;
    }

    Mat4d inverses[SceneECount];
    for (uint32 index = 0; index < SceneECount; ++index) {
        inverses[index] = (SceneE[index].localToWorld * toCameraRelative).TryInverse().Value();
    }

    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            ids[pixel] = NoHit;
            penumbra[pixel] = 0;
            shadowBits[pixel] = 0;
            occludedBits[pixel] = 0;
            contributesBits[pixel] = 0;
            const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
            const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
            const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
            const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w,
                                 nearClip.z / nearClip.w);
            const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w,
                                midClip.z / midClip.w);
            const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
            const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
            double bestT = 1e300;
            uint32 bestInstance = NoHit;
            Vec3d bestNormal;
            for (uint32 index = 0; index < SceneECount; ++index) {
                const Mat4d world = SceneE[index].localToWorld * toCameraRelative;
                const Mat4d inverse = world.TryInverse().Value();
                double u = 0.0;
                double v = 0.0;
                Vec3d localNormal;
                if (IntersectMesh(SceneE[index].shape, inverse.TransformPoint(origin),
                                  inverse.TransformVector(direction), false, frontSign, bestT, u, v,
                                  &localNormal)) {
                    bestInstance = index;
                    // 회전·균일 scale이라 법선은 행렬로 옮겨 정규화한다.
                    bestNormal = SceneE[index]
                                     .localToWorld.TransformVector(localNormal)
                                     .TryNormalize()
                                     .Value();
                }
            }

            if (bestInstance == NoHit) {
                continue;
            }

            const Vec3d translated = origin + direction * bestT;
            const Vec3d world = translated + view.cameraLocation;
            const Vec3d toCamera = (-translated).TryNormalize().Value();
            // 광원마다 표면 → 광원 ray 가림(그림자 값 0 → 기여 × (1 − fade))이고, 접평면 위
            // 반그림자 반경의 점들과 가림이 다르면 반그림자다(RS3d 26.8절).
            double shadowFactors[SceneELightCount];
            const double viewDepth = view.translatedWorldToView.TransformPoint(translated).z;
            Vec3d tangent = Cross(bestNormal, math::Abs(bestNormal.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0)
                                                                            : Vec3d(1.0, 0.0, 0.0))
                                .TryNormalize()
                                .Value();
            const Vec3d bitangent = Cross(bestNormal, tangent);
            Vec3d lighting;
            // 광원마다 그림자를 빼먹었을 때 늘어날 값(덮임 판정)과 pancaking cube 가림이다.
            Vec3d missing[SceneELightCount];
            bool pancaked = false;
            for (uint32 light = 0; light < SceneELightCount; ++light) {
                shadowFactors[light] = 1.0;
                const Vec3d unshadowed =
                    ReferenceDirectLighting(surface, world, bestNormal, toCamera,
                                            Span<const render::RenderLightDesc>(&lights[light], 1));
                // 기여가 없는 광원(뒷면·범위 밖)은 그림자를 보지 않는다(반그림자 판정에서 뺀다).
                const bool contributes =
                    unshadowed.x > 0.0 || unshadowed.y > 0.0 || unshadowed.z > 0.0;
                if (run.shadows[light].cast && contributes) {
                    const uint32 occluder =
                        ShadowOccluder(translated, bestNormal, lights[light], view.cameraLocation,
                                       inverses, frontSign);
                    const double lightDistance = (lights[light].position - world).Length();
                    // 그 깊이 정면 픽셀 한 변(cm)이다(반경을 픽셀로 — 비스듬한 면은 더 넓게 뺀다,
                    // 보수적).
                    const double pixelSize = 2.0 * viewDepth / (view.viewToClip.At(0, 0) * width);
                    contributesBits[pixel] |= 1u << light;
                    occludedBits[pixel] |= occluder != NoHit ? 1u << light : 0u;
                    const Vec3d lightDirection =
                        lights[light].kind == render::RenderLightKind::Directional
                            ? lights[light].direction
                            : (lights[light].position - world) / lightDistance;
                    const double slope =
                        1.0 / math::Max(Dot(bestNormal, lightDirection), PenumbraMinCosine);
                    for (uint32 path = 0; path < LitPathCount; ++path) {
                        const double radius = PenumbraRadius(run, light, lights[light], viewDepth,
                                                             lightDistance, path) *
                                              slope;
                        penumbraPixels[(pixel * SceneELightCount + light) * LitPathCount + path] =
                            static_cast<float>(radius / math::Max(pixelSize, 1e-6));
                        const uint32 pathBit = 1u << path;
                        for (uint32 sample = 0;
                             sample < PenumbraSamples && (penumbra[pixel] & pathBit) == 0;
                             ++sample) {
                            const double angle = 2.0 * math::Pi<double> * sample / PenumbraSamples;
                            // 여덟 점 사이 호로 경계가 빠지지 않게 반경을 1/cos(π/8)만큼 늘린다.
                            const Vec3d offset =
                                (tangent * math::Cos(angle) + bitangent * math::Sin(angle)) *
                                (radius / math::Cos(math::Pi<double> / PenumbraSamples));
                            const bool occluded =
                                ShadowOccluder(translated + offset, bestNormal, lights[light],
                                               view.cameraLocation, inverses, frontSign) != NoHit;
                            penumbra[pixel] |= occluded != (occluder != NoHit) ? pathBit : 0u;
                        }
                    }

                    if (occluder != NoHit) {
                        shadowFactors[light] = 1.0 - run.shadows[light].fade;
                        missing[light] = unshadowed * run.shadows[light].fade;
                        pancaked = pancaked || (light == 0 && occluder == PancakeInstance);
                    }
                }

                lighting = lighting + unshadowed * shadowFactors[light];
            }

            // id: 인스턴스 × 8 + 법선 방향(면마다 다르다 — 경계 판정).
            const uint32 face = (bestNormal.x > 0.5 ? 1u : 0u) | (bestNormal.y > 0.5 ? 2u : 0u) |
                                (bestNormal.z > 0.5 ? 4u : 0u);
            ids[pixel] = bestInstance * 8 + face;
            expected[pixel] =
                Vec3d(emissive[0] + lighting.x, emissive[1] + lighting.y, emissive[2] + lighting.z);
            normals[pixel] = bestNormal;
            for (uint32 light = 0; light < SceneELightCount; ++light) {
                bool detectable = false;
                for (int channel = 0; channel < 3; ++channel) {
                    const double tolerance = 2.0 / 255.0 + 0.02 * expected[pixel][channel];
                    detectable = detectable || missing[light][channel] >
                                                   ShadowCoverageToleranceMultiple * tolerance;
                }

                if (detectable) {
                    shadowBits[pixel] |= 1u << light;
                    shadowBits[pixel] |= light == 0 && pancaked ? PancakeShadowBit : 0u;
                }
            }

            render::GBufferSurface encoded;
            encoded.normal =
                Vec3(static_cast<float>(bestNormal.x), static_cast<float>(bestNormal.y),
                     static_cast<float>(bestNormal.z));
            encoded.baseColor = Vec3(static_cast<float>(surface.baseColor.x),
                                     static_cast<float>(surface.baseColor.y),
                                     static_cast<float>(surface.baseColor.z));
            encoded.metallic = static_cast<float>(surface.metallic);
            encoded.specular = static_cast<float>(surface.specular);
            encoded.roughness = static_cast<float>(surface.roughness);
            const render::GBufferSurface stored = render::DecodeGBuffer(
                render::EncodeGBuffer(encoded, {DefaultLitBottomNormal}), {DefaultLitBottomNormal});
            ReferenceSurface quantized = surface;
            quantized.baseColor = Vec3d(stored.baseColor.x, stored.baseColor.y, stored.baseColor.z);
            quantized.metallic = stored.metallic;
            quantized.specular = stored.specular;
            quantized.roughness = stored.roughness;
            Vec3d deferredLighting;
            for (uint32 light = 0; light < SceneELightCount; ++light) {
                deferredLighting =
                    deferredLighting +
                    ReferenceDirectLighting(
                        quantized, world, Vec3d(stored.normal.x, stored.normal.y, stored.normal.z),
                        toCamera, Span<const render::RenderLightDesc>(&lights[light], 1)) *
                        shadowFactors[light];
            }

            expectedDeferred[pixel] =
                Vec3d(emissive[0] + deferredLighting.x, emissive[1] + deferredLighting.y,
                      emissive[2] + deferredLighting.z);
        }
    }

    // 화면 가림 경계 넓히기(RS3d 26.8절): 그 광원 기여가 있는 이웃 두 픽셀의 가림이 다르면
    // 경계이고, 경계 픽셀의 반그림자 반경(픽셀) 원 안의 기여 픽셀을 뺀다.
    for (uint32 light = 0; light < SceneELightCount; ++light) {
        const uint32 bit = 1u << light;
        for (int32 y = 0; y < height; ++y) {
            for (int32 x = 0; x < width; ++x) {
                const usize pixel = static_cast<usize>(y) * width + x;
                if ((contributesBits[pixel] & bit) == 0) {
                    continue;
                }

                const bool occluded = (occludedBits[pixel] & bit) != 0;
                bool edge = false;
                const int32 neighbors[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& step : neighbors) {
                    const int32 nx = x + step[0];
                    const int32 ny = y + step[1];
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                        continue;
                    }

                    const usize next = static_cast<usize>(ny) * width + nx;
                    edge = edge || ((contributesBits[next] & bit) != 0 &&
                                    ((occludedBits[next] & bit) != 0) != occluded);
                }

                if (!edge) {
                    continue;
                }

                for (uint32 path = 0; path < LitPathCount; ++path) {
                    const float radius =
                        penumbraPixels[(pixel * SceneELightCount + light) * LitPathCount + path];
                    const int32 reach = static_cast<int32>(radius) + 1;
                    for (int32 dy = -reach; dy <= reach; ++dy) {
                        for (int32 dx = -reach; dx <= reach; ++dx) {
                            const int32 px = x + dx;
                            const int32 py = y + dy;
                            if (px < 0 || py < 0 || px >= width || py >= height ||
                                static_cast<float>(dx * dx + dy * dy) > radius * radius) {
                                continue;
                            }

                            const usize stamped = static_cast<usize>(py) * width + px;
                            if ((contributesBits[stamped] & bit) != 0) {
                                penumbra[stamped] |= 1u << path;
                            }
                        }
                    }
                }
            }
        }
    }

    const Span<const uint16> halves(reinterpret_cast<const uint16*>(run.litColor.Data()),
                                    run.litColor.Size() / sizeof(uint16));
    const Span<const uint16> deferredHalves(
        reinterpret_cast<const uint16*>(run.deferredLitColor.Data()),
        run.deferredLitColor.Size() / sizeof(uint16));
    const uint32* gbufferA = reinterpret_cast<const uint32*>(run.gbufferA.Data());
    uint32 compared = 0;
    uint32 mismatches = 0;
    // Deferred 대조(25.5절 RS2c): 양자화 표면 CPU 참조, Forward+와의 차이(채널 8/255 + 2% — 중간
    // roughness 장면 조건, MRD10), GBufferA 법선(10 bit — 각 오차 상한).
    uint32 deferredMismatches = 0;
    uint32 pathMismatches = 0;
    uint32 normalMismatches = 0;
    constexpr double PathTolerance = 8.0 / 255.0;
    constexpr double PathRelativeTolerance = 0.02;
    constexpr double GBufferNormalAngleBound = 0.002;
    uint32 perInstance[SceneECount] = {};
    uint32 shadowed[SceneELightCount + 1] = {};
    for (int32 y = 1; y + 1 < height; ++y) {
        for (int32 x = 1; x + 1 < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            if (ids[pixel] == NoHit) {
                continue;
            }

            bool boundary = false;
            for (int32 dy = -1; dy <= 1 && !boundary; ++dy) {
                for (int32 dx = -1; dx <= 1 && !boundary; ++dx) {
                    boundary = ids[static_cast<usize>(y + dy) * width + x + dx] != ids[pixel];
                }
            }

            // 경로마다 반그림자 밖에서만 대조한다(두 경로 차이는 둘 다 밖).
            const bool forwardCompared = (penumbra[pixel] & 1u) == 0;
            const bool deferredCompared = (penumbra[pixel] & 2u) == 0;
            if (boundary || (!forwardCompared && !deferredCompared)) {
                continue;
            }

            if (forwardCompared) {
                ++compared;
                ++perInstance[ids[pixel] / 8];
                for (uint32 bit = 0; bit <= SceneELightCount; ++bit) {
                    shadowed[bit] += (shadowBits[pixel] >> bit) & 1u;
                }
            }

            bool same = true;
            float actual[3];
            for (int channel = 0; channel < 3; ++channel) {
                actual[channel] = Float16{halves[pixel * 4 + channel]}.ToFloat();
                const double want = expected[pixel][channel];
                const double tolerance = 2.0 / 255.0 + 0.02 * want;
                same = same && (!forwardCompared || math::Abs(actual[channel] - want) <= tolerance);
            }

            bool deferredSame = true;
            bool pathSame = true;
            float deferredActual[3];
            for (int channel = 0; channel < 3; ++channel) {
                deferredActual[channel] = Float16{deferredHalves[pixel * 4 + channel]}.ToFloat();
                const double want = expectedDeferred[pixel][channel];
                deferredSame = deferredSame &&
                               (!deferredCompared || math::Abs(deferredActual[channel] - want) <=
                                                         2.0 / 255.0 + 0.02 * want);
                pathSame =
                    pathSame && (!forwardCompared || !deferredCompared ||
                                 math::Abs(deferredActual[channel] - actual[channel]) <=
                                     PathTolerance + PathRelativeTolerance * actual[channel]);
            }

            const render::GBufferTexels texels{gbufferA[pixel], {}, {}};
            const Vec3 decoded = render::DecodeGBuffer(texels, {DefaultLitBottomNormal}).normal;
            const double cosine =
                math::Clamp(decoded.x * normals[pixel].x + decoded.y * normals[pixel].y +
                                decoded.z * normals[pixel].z,
                            -1.0, 1.0);
            const bool normalSame = math::Acos(cosine) <= GBufferNormalAngleBound;
            if (!deferredSame || !pathSame || !normalSame) {
                if (deferredMismatches + pathMismatches + normalMismatches < 4) {
                    printf("    %s deferred (%d, %d) id %u: (%.4f, %.4f, %.4f) forward (%.4f, "
                           "%.4f, %.4f) expected (%.4f, %.4f, %.4f), normal (%.4f, %.4f, %.4f) "
                           "expected (%.4f, %.4f, %.4f)\n",
                           label, x, y, ids[pixel], deferredActual[0], deferredActual[1],
                           deferredActual[2], actual[0], actual[1], actual[2],
                           expectedDeferred[pixel].x, expectedDeferred[pixel].y,
                           expectedDeferred[pixel].z, decoded.x, decoded.y, decoded.z,
                           normals[pixel].x, normals[pixel].y, normals[pixel].z);
                }

                deferredMismatches += deferredSame ? 0u : 1u;
                pathMismatches += pathSame ? 0u : 1u;
                normalMismatches += normalSame ? 0u : 1u;
            }

            if (!same) {
                if (mismatches < 4) {
                    printf("    %s lit (%d, %d) id %u: (%.4f, %.4f, %.4f) expected (%.4f, %.4f, "
                           "%.4f)\n",
                           label, x, y, ids[pixel], actual[0], actual[1], actual[2],
                           expected[pixel].x, expected[pixel].y, expected[pixel].z);
                }

                ++mismatches;
            }
        }
    }

    // 작은 atlas 실행은 cube를 비추는 local 그림자가 64 타일까지 강등되어 반그림자가 cube를 덮는다
    // — cube 대조 수는 강등 없는 실행에서만 요구한다(RS3d 26.8절).
    const bool shown = perInstance[0] > 1000 && perInstance[2] > 100 &&
                       (run.smallShadowAtlas || perInstance[1] > 100);
    if (!shown) {
        printf("    %s lit: compared pixels per instance %u, %u, %u\n", label, perInstance[0],
               perInstance[1], perInstance[2]);
    }

    Check(shown, "scene E shows the lit wall, the lit cube and the plane just past the near plane");
    // 그림자 덮임(RS3d 26.8절 — 강등 없는 실행): directional·point·spot과 pancaking cube가 대조
    // 픽셀을 가린다.
    // 작은 atlas 실행은 강등된 local을 빼고 Forward+ directional(view 0 CSM은 강등되지 않는다)과
    // pancaking만 본다.
    const bool covered = shadowed[0] > MinShadowedPixels &&
                         shadowed[SceneELightCount] > MinShadowedPixels &&
                         (run.smallShadowAtlas ||
                          (shadowed[1] > MinShadowedPixels && shadowed[2] > MinShadowedPixels));
    Check(covered, "scene E shadows from the directional, point and spot lights and the pancaked "
                   "far caster cover compared pixels");
    if (!covered) {
        printf("    %s shadowed pixels: directional %u, point %u, spot %u, exponent point %u, "
               "pancaked %u\n",
               label, shadowed[0], shadowed[1], shadowed[2], shadowed[3],
               shadowed[SceneELightCount]);
    }
    Check(mismatches == 0, "DefaultLit scene color matches the CPU lighting reference");
    if (mismatches != 0) {
        printf("    %s lit: %u of %u pixels differ\n", label, mismatches, compared);
    }

    Check(deferredMismatches == 0,
          "deferred scene color matches the CPU lighting reference of the quantized GBuffer");
    Check(pathMismatches == 0, "deferred and Forward+ scene colors agree within 8/255 + 2%");
    Check(normalMismatches == 0, "GBufferA normals match the CPU normals within 10 bits");
    if (deferredMismatches + pathMismatches + normalMismatches != 0) {
        printf("    %s deferred: %u reference, %u path, %u normal mismatches of %u pixels\n", label,
               deferredMismatches, pathMismatches, normalMismatches, compared);
    }

    // 두 경로는 같은 depth prepass(또는 같은 위치 불변 base pass)라 깊이가 bit로 같다.
    Check(run.litDepth.Size() == run.deferredLitDepth.Size() &&
              memcmp(run.litDepth.Data(), run.deferredLitDepth.Data(), run.litDepth.Size()) == 0,
          "deferred and Forward+ scene depths are bit identical");
}

// 안개 대조 허용 오차(28.2절 — 채널 2/255 + 2%)와 안개가 바꿔야 하는 픽셀 비율 하한이다.
constexpr double FogTolerance = 2.0 / 255.0;
constexpr double FogRelativeTolerance = 0.02;
constexpr double FogChangedPixelRatio = 0.5;
// 안개가 바꾼 것으로 치는 채널 차이다.
constexpr double FogChangeThreshold = 4.0 / 255.0;
// 하늘 픽셀 방향을 얻는 근평면 device 깊이(reversed-Z)다.
constexpr double FogNearDeviceDepth = 1.0;

// 안개 대조 한 번의 입력이다: 두 경로의 안개 전·뒤 장면 색, view 안개 상수와 먼 하늘빛 LUT
// 값(28.8절 RS5g — GPU readback, 대기가 없으면 0)이다.
struct FogFrame {
    const Array<uint8>* before[2];
    const Array<uint8>* after[2];
    const render::HeightFogConstants* constants;
    bool views;
    Vec3d distantSkyLight;
};

// 안개 프레임 대조(28.2절 RS5a): 두 경로마다 안개 뒤 색 = CPU 안개 색 + 안개 전 색 × CPU
// 투과율이고, 픽셀 절반 이상이 눈에 띄게 바뀐다. 대기 위 안개(28.5절 RS5d3 — 여덟째 프레임)도 같은
// 식이다(하늘 pass가 먼저 섞였다).
void CheckFogFrame(const char* label, const SceneRun& run, const FogFrame& frame) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Check(frame.views, "both scene E views carry the height fog constants on the fog frame");
    const Array<uint8>* const(&before)[2] = frame.before;
    const Array<uint8>* const(&after)[2] = frame.after;
    const float* depths = reinterpret_cast<const float*>(run.litDepth.Data());
    const render::RenderView& view = run.litView;
    for (uint32 path = 0; path < 2; ++path) {
        const bool sized = frame.views && after[path]->Size() == pixels * 4 * sizeof(uint16) &&
                           before[path]->Size() == after[path]->Size() &&
                           run.litDepth.Size() == pixels * sizeof(float);
        Check(sized, "the fogged scene E colors read back");
        if (!sized) {
            continue;
        }

        const uint16* pre = reinterpret_cast<const uint16*>(before[path]->Data());
        const uint16* post = reinterpret_cast<const uint16*>(after[path]->Data());
        uint32 mismatches = 0;
        uint32 changed = 0;
        for (int32 y = 0; y < SceneSize; ++y) {
            for (int32 x = 0; x < SceneSize; ++x) {
                const usize pixel = static_cast<usize>(y) * SceneSize + x;
                const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
                const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
                const double depth = depths[pixel];
                const bool sky = !(depth > 0.0);
                const Vec4d clip(ndcX, ndcY, sky ? FogNearDeviceDepth : depth, 1.0);
                const Vec4d homogeneous = view.clipToTranslatedWorld.TransformVector4(clip);
                Vec3d receiver = Vec3d(homogeneous.x, homogeneous.y, homogeneous.z) / homogeneous.w;
                if (sky) {
                    receiver = receiver * (render::HeightFogSkyDistance / receiver.Length());
                }

                const render::HeightFogSample fog = render::EvaluateHeightFog(
                    frame.constants[path], receiver, frame.distantSkyLight);
                const double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
                bool pixelMismatch = false;
                bool pixelChanged = false;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double source = Float16{pre[pixel * 4 + channel]}.ToFloat();
                    const double actual = Float16{post[pixel * 4 + channel]}.ToFloat();
                    const double expected = fogColor[channel] + source * fog.transmittance;
                    const double tolerance =
                        FogTolerance + FogRelativeTolerance * math::Abs(expected);
                    pixelMismatch = pixelMismatch || !(math::Abs(actual - expected) <= tolerance);
                    pixelChanged = pixelChanged || math::Abs(actual - source) > FogChangeThreshold;
                    if (!(math::Abs(actual - expected) <= tolerance) && mismatches == 0) {
                        printf(
                            "    %s fog path %u pixel (%d, %d) channel %u: %f, expected %f (source "
                            "%f, T %f, depth %g)\n",
                            label, path, x, y, channel, actual, expected, source, fog.transmittance,
                            depth);
                    }
                }

                mismatches += pixelMismatch ? 1u : 0u;
                changed += pixelChanged ? 1u : 0u;
            }
        }

        Check(mismatches == 0, "the fog pass matches the CPU height fog reference on both paths");
        Check(static_cast<double>(changed) >= FogChangedPixelRatio * static_cast<double>(pixels),
              "the height fog visibly changes most scene E pixels");
        if (mismatches != 0 || static_cast<double>(changed) < FogChangedPixelRatio * pixels) {
            printf("    %s fog path %u: %u mismatches, %u changed of %u\n", label, path, mismatches,
                   changed, static_cast<uint32>(pixels));
        }
    }
}

void CheckFog(const char* label, const SceneRun& run) noexcept {
    CheckFogFrame(label, run,
                  FogFrame{{&run.litColor, &run.deferredLitColor},
                           {&run.foggedLit, &run.foggedDeferredLit},
                           run.fogConstants,
                           run.fogViews,
                           Vec3d()});
}

// CPU 하늘 pass 값에서 AP 볼륨 조회 경로를 고르는 device 깊이다(0이 아니면 AP — 위치는 따로 준다).
constexpr double SkyAerialPerspectiveDeviceDepth = 1.0;

// 투명 plane 하나마다 대조해야 하는 최소 픽셀 수다(28.3절 — 경계·가림 밖).
constexpr uint32 TranslucentMinCoveredPixels = 256;
// 광선 교차의 초기 거리(무한)다.
constexpr double TranslucentNoHitT = 1e300;

// 픽셀 중심 광선이 맞는 투명 plane(28.3절)이다: 불투명 깊이보다 앞에서 맞는 plane 비트와 맞은
// 점(translated world)이다.
struct TranslucentRay {
    uint32 mask = 0;
    Vec3d hits[TranslucentPlaneCount];
};

TranslucentRay TraceTranslucent(const render::RenderView& view, const float* depths,
                                const Mat4d (&inverses)[TranslucentPlaneCount], double frontSign,
                                int32 x, int32 y) noexcept {
    TranslucentRay ray;
    const usize pixel = static_cast<usize>(y) * SceneSize + x;
    const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
    const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
    const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
    const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w, nearClip.z / nearClip.w);
    const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w, midClip.z / midClip.w);
    const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
    const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
    // 불투명 표면까지의 거리다(하늘은 무한).
    const double depth = depths[pixel];
    double opaqueDistance = TranslucentNoHitT;
    if (depth > 0.0) {
        const Vec4d homogeneous =
            view.clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, depth, 1.0));
        opaqueDistance =
            (Vec3d(homogeneous.x, homogeneous.y, homogeneous.z) / homogeneous.w).Length();
    }

    for (uint32 plane = 0; plane < TranslucentPlaneCount; ++plane) {
        double t = TranslucentNoHitT;
        double u = 0.0;
        double v = 0.0;
        if (IntersectMesh(Shape::Plane, inverses[plane].TransformPoint(origin),
                          inverses[plane].TransformVector(direction), true, frontSign, t, u, v)) {
            const Vec3d hit = origin + direction * t;
            if (hit.Length() < opaqueDistance) {
                ray.mask |= 1u << plane;
                ray.hits[plane] = hit;
            }
        }
    }

    return ray;
}

// 투명 plane의 뒤 → 앞 순서다(bounds 중심까지 거리 — 렌더러와 같은 기준).
void TranslucentBackToFront(const render::RenderView& view,
                            uint32 (&order)[TranslucentPlaneCount]) noexcept {
    auto distanceOf = [&](uint32 plane) noexcept {
        return (TranslucentPlanes[plane].localToWorld.GetTranslation() - view.cameraLocation)
            .LengthSquared();
    };
    for (uint32 plane = 0; plane < TranslucentPlaneCount; ++plane) {
        order[plane] = plane;
    }

    for (uint32 i = 1; i < TranslucentPlaneCount; ++i) {
        for (uint32 j = i; j > 0 && distanceOf(order[j]) > distanceOf(order[j - 1]); --j) {
            const uint32 swap = order[j];
            order[j] = order[j - 1];
            order[j - 1] = swap;
        }
    }
}

// 픽셀 하나에서 맞은 투명 plane을 뒤 → 앞으로 분리 누적한 값이다(28.3절 UE 블렌드·출력 식, plane
// 점의 CPU 안개 — 28.4.1절 RS5c2 분리 꼴). 장면 S 위 직접 블렌드는
// CompositeSeparatedTranslucency(S, 이 값)와 같다(단위 시험
// Distortion_SeparatedAccumulationMatchesDirectBlend). skyLuts가 있으면 안개를 AP 위에
// 얹는다(28.5절 RS5d3). covered가 있으면 맞은 plane마다 센다.
render::SeparatedTranslucency
SeparatedTranslucentPlanes(const SceneRun& run, uint32 path, const TranslucentRay& ray,
                           const uint32 (&order)[TranslucentPlaneCount],
                           const render::HeightFogConstants& fogConstants,
                           const Vec3d& distantSkyLight, const render::SkyAtmosphereLuts* skyLuts,
                           double ndcX, double ndcY, uint32* covered) noexcept {
    render::SeparatedTranslucency separated;
    for (uint32 step = 0; step < TranslucentPlaneCount; ++step) {
        const uint32 plane = order[step];
        if ((ray.mask & (1u << plane)) == 0) {
            continue;
        }

        if (covered != nullptr) {
            ++covered[plane];
        }

        const TestMaterial material = TranslucentPlanes[plane].material;
        const render::HeightFogSample fog =
            render::EvaluateHeightFog(fogConstants, ray.hits[plane], distantSkyLight);
        double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
        double fogAlpha = fog.transmittance;
        if (skyLuts != nullptr) {
            // 안개를 AP 위에(UE GetAerialPerspectiveLuminanceTransmittanceWithFogOver): rgb = 안개
            // + AP × 안개 투과율, 투과율은 곱이다.
            const render::RenderSkyAtmosphereDesc atmosphere = SceneEAtmosphere();
            render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
            SceneEAtmosphereLights(lights);
            const render::SkyAtmospherePixel ap = render::EvaluateSkyAtmospherePixel(
                atmosphere, run.skyViews[path], lights, *skyLuts,
                ray.hits[plane].TryNormalize().Value(), SkyAerialPerspectiveDeviceDepth,
                ray.hits[plane], ndcX, ndcY);
            const double apColor[3] = {ap.luminance.x, ap.luminance.y, ap.luminance.z};
            for (uint32 channel = 0; channel < 3; ++channel) {
                fogColor[channel] += apColor[channel] * fogAlpha;
            }

            fogAlpha *= ap.transmittance;
        }

        const double opacity = TranslucentOpacity[plane];
        const float* emissive = ConstantEmissive[static_cast<uint32>(material)];
        double rgb[3];
        double alpha = opacity;
        BlendMode mode = BlendMode::Translucent;
        for (uint32 channel = 0; channel < 3; ++channel) {
            switch (material) {
            case TestMaterial::Translucent:
                // (C·F.a + F.rgb, opacity), SrcAlpha·InvSrcAlpha.
                rgb[channel] = emissive[channel] * fogAlpha + fogColor[channel];
                break;
            case TestMaterial::Additive:
                // (C·F.a·opacity, 0), One·One.
                mode = BlendMode::Additive;
                alpha = 0.0;
                rgb[channel] = emissive[channel] * fogAlpha * opacity;
                break;
            case TestMaterial::Modulate:
                // lerp(1, C, F.a²), DestColor·Zero.
                mode = BlendMode::Modulate;
                rgb[channel] = 1.0 + (emissive[channel] - 1.0) * fogAlpha * fogAlpha;
                break;
            default:
                // AlphaComposite: (C·F.a + F.rgb·opacity, opacity), One·InvSrcAlpha.
                mode = BlendMode::AlphaComposite;
                rgb[channel] = emissive[channel] * fogAlpha + fogColor[channel] * opacity;
                break;
            }
        }

        render::AccumulateSeparatedTranslucency(separated, mode, Vec3d(rgb[0], rgb[1], rgb[2]),
                                                alpha);
    }

    return separated;
}

// 투명 프레임 대조(28.3절 RS5b): 두 경로마다 넷째 프레임(안개) 색 위에 맞은 plane을 뒤 → 앞으로
// UE 블렌드·출력 식(plane 점의 CPU 안개)으로 섞은 색과 같다. plane·가림 경계 1 픽셀은 뺀다.
// 투명 대조 한 번의 입력이다: 두 경로의 투명 전·뒤 장면 색, 투명 batch 수, view 안개 상수와 대기가
// 있으면 CPU LUT(안개를 AP 위에 얹는다 — 28.5절 RS5d3, 없으면 null)다.
struct TranslucentFrame {
    const Array<uint8>* before[2];
    const Array<uint8>* after[2];
    const uint32* batches;
    const render::HeightFogConstants* fogConstants;
    const render::SkyAtmosphereLuts* skyLuts;
    // 먼 하늘빛 LUT 값(28.8절 RS5g — 대기가 없으면 0)이다.
    Vec3d distantSkyLight;
};

void CheckTranslucentFrame(const char* label, const SceneRun& run, const TranslucentFrame& frame,
                           Allocator& allocator) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Check(frame.batches[0] == TranslucentPlaneCount && frame.batches[1] == TranslucentPlaneCount,
          "both scene E views draw one translucent batch per translucent plane");
    const Array<uint8>* const(&before)[2] = frame.before;
    const Array<uint8>* const(&after)[2] = frame.after;
    const render::RenderView& view = run.litView;
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    Mat4d inverses[TranslucentPlaneCount];
    for (uint32 plane = 0; plane < TranslucentPlaneCount; ++plane) {
        inverses[plane] =
            (TranslucentPlanes[plane].localToWorld * toCameraRelative).TryInverse().Value();
    }

    uint32 order[TranslucentPlaneCount];
    TranslucentBackToFront(view, order);
    const bool depthRead = run.litDepth.Size() == pixels * sizeof(float);
    Array<uint8> masks(allocator);
    const bool sized = depthRead && masks.TryResize(pixels);
    Check(sized, "the translucent check has the scene E depth");
    if (!sized) {
        return;
    }

    const float* depths = reinterpret_cast<const float*>(run.litDepth.Data());
    for (int32 y = 0; y < SceneSize; ++y) {
        for (int32 x = 0; x < SceneSize; ++x) {
            masks[static_cast<usize>(y) * SceneSize + x] =
                static_cast<uint8>(TraceTranslucent(view, depths, inverses, frontSign, x, y).mask);
        }
    }

    for (uint32 path = 0; path < 2; ++path) {
        const bool read = after[path]->Size() == pixels * 4 * sizeof(uint16) &&
                          before[path]->Size() == after[path]->Size();
        Check(read, "the translucent scene E colors read back");
        if (!read) {
            continue;
        }

        const uint16* pre = reinterpret_cast<const uint16*>(before[path]->Data());
        const uint16* post = reinterpret_cast<const uint16*>(after[path]->Data());
        uint32 mismatches = 0;
        uint32 covered[TranslucentPlaneCount] = {};
        for (int32 y = 1; y + 1 < SceneSize; ++y) {
            for (int32 x = 1; x + 1 < SceneSize; ++x) {
                const usize pixel = static_cast<usize>(y) * SceneSize + x;
                bool edge = false;
                for (int32 dy = -1; dy <= 1; ++dy) {
                    for (int32 dx = -1; dx <= 1; ++dx) {
                        edge = edge || masks[static_cast<usize>(y + dy) * SceneSize + x + dx] !=
                                           masks[pixel];
                    }
                }

                if (edge) {
                    continue;
                }

                const TranslucentRay ray =
                    TraceTranslucent(view, depths, inverses, frontSign, x, y);
                const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
                const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
                // 직접 블렌드 = 분리 누적의 합성(S·a·T + C — 28.4.1절 동치)이다.
                const render::SeparatedTranslucency separated = SeparatedTranslucentPlanes(
                    run, path, ray, order, frame.fogConstants[path], frame.distantSkyLight,
                    frame.skyLuts, ndcX, ndcY, covered);
                const Vec4d composed = render::CompositeSeparatedTranslucency(
                    Vec4d(Float16{pre[pixel * 4 + 0]}.ToFloat(),
                          Float16{pre[pixel * 4 + 1]}.ToFloat(),
                          Float16{pre[pixel * 4 + 2]}.ToFloat(), 1.0),
                    separated);
                const double expected[3] = {composed.x, composed.y, composed.z};

                bool pixelMismatch = false;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double actual = Float16{post[pixel * 4 + channel]}.ToFloat();
                    const double tolerance =
                        FogTolerance + FogRelativeTolerance * math::Abs(expected[channel]);
                    if (!(math::Abs(actual - expected[channel]) <= tolerance)) {
                        if (mismatches == 0 && !pixelMismatch) {
                            printf("    %s translucent path %u pixel (%d, %d) mask %u channel %u: "
                                   "%f, expected %f (source %f)\n",
                                   label, path, x, y, ray.mask, channel, actual, expected[channel],
                                   Float16{pre[pixel * 4 + channel]}.ToFloat());
                        }

                        pixelMismatch = true;
                    }
                }

                mismatches += pixelMismatch ? 1u : 0u;
            }
        }

        Check(mismatches == 0,
              "the translucent pass matches the CPU blend reference on both paths");
        bool coveredAll = true;
        for (uint32 plane = 0; plane < TranslucentPlaneCount; ++plane) {
            coveredAll = coveredAll && covered[plane] >= TranslucentMinCoveredPixels;
        }

        Check(coveredAll, "every translucent plane covers enough checked pixels");
        if (mismatches != 0 || !coveredAll) {
            printf("    %s translucent path %u: %u mismatches, covered %u %u %u %u\n", label, path,
                   mismatches, covered[0], covered[1], covered[2], covered[3]);
        }
    }
}

void CheckTranslucent(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    CheckTranslucentFrame(label, run,
                          TranslucentFrame{{&run.foggedLit, &run.foggedDeferredLit},
                                           {&run.translucentLit, &run.translucentDeferredLit},
                                           run.translucentBatches,
                                           run.fogConstants,
                                           nullptr,
                                           Vec3d()},
                          allocator);
}

// 픽셀 좌표를 장면 안으로 묶는다.
int32 ClampScenePixel(int32 value) noexcept {
    return value < 0 ? 0 : (value >= SceneSize ? SceneSize - 1 : value);
}

// 굴절이 눈에 띄게 바꿔야 하는 픽셀 수 하한이다(28.4절).
constexpr uint32 DistortionMinChangedPixels = 64;
// 하늘(깊이 0)의 view 깊이다(깊이 가중 1 — 셰이더 DISTORTION_SKY_VIEW_DEPTH와 같은 뜻).
constexpr double DistortionSkyViewDepth = 3.0e38;

// 픽셀 중심 광선이 맞는 굴절 plane(28.4절)이다: 불투명 깊이보다 앞에서 맞는 가장 가까운
// plane(없으면 NoHit), 맞은 점(translated world)과 그 면의 world 법선이다.
struct DistortionRay {
    uint32 plane = NoHit;
    Vec3d hit;
    Vec3d normal;
};

DistortionRay TraceDistortion(const render::RenderView& view, const float* depths,
                              const Mat4d (&inverses)[DistortionPlaneCount], double frontSign,
                              int32 x, int32 y) noexcept {
    DistortionRay ray;
    const usize pixel = static_cast<usize>(y) * SceneSize + x;
    const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
    const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
    const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
    const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w, nearClip.z / nearClip.w);
    const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w, midClip.z / midClip.w);
    const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
    const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
    const double depth = depths[pixel];
    double opaqueDistance = TranslucentNoHitT;
    if (depth > 0.0) {
        const Vec4d homogeneous =
            view.clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, depth, 1.0));
        opaqueDistance =
            (Vec3d(homogeneous.x, homogeneous.y, homogeneous.z) / homogeneous.w).Length();
    }

    double best = TranslucentNoHitT;
    for (uint32 plane = 0; plane < DistortionPlaneCount; ++plane) {
        double t = TranslucentNoHitT;
        double u = 0.0;
        double v = 0.0;
        Vec3d localNormal;
        if (IntersectMesh(Shape::Plane, inverses[plane].TransformPoint(origin),
                          inverses[plane].TransformVector(direction), false, frontSign, t, u, v,
                          &localNormal)) {
            const Vec3d hit = origin + direction * t;
            if (hit.Length() < opaqueDistance && hit.Length() < best) {
                best = hit.Length();
                ray.plane = plane;
                ray.hit = hit;
                ray.normal = DistortionPlanes[plane]
                                 .localToWorld.TransformVector(localNormal)
                                 .TryNormalize()
                                 .Value();
            }
        }
    }

    return ray;
}

// 버퍼 픽셀 중심의 view 깊이다(셰이더 DistortionViewDepth와 같다 — 하늘은 큰 값).
double DistortionViewDepthAt(const render::RenderView& view, const float* depths, int32 x,
                             int32 y) noexcept {
    const double depth = depths[static_cast<usize>(y) * SceneSize + x];
    if (!(depth > 0.0)) {
        return DistortionSkyViewDepth;
    }

    const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
    const Vec4d viewPoint = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, depth, 1.0));
    return viewPoint.z / viewPoint.w;
}

// 굴절 프레임 대조(28.4절 RS5c): 두 경로마다 굴절 plane 픽셀은 다섯째 프레임 색을 CPU offset
// 위치에서 point로 표본한 값, 나머지는 다섯째 프레임 색 그대로다. plane·가림 경계 1 픽셀은 뺀다.
// 굴절 point 표본 위치가 texel 경계에 가까우면 모호로 뺀다(28.4.1절). GPU offset은 RGBA16Float에
// 누적하므로 오차가 offset 크기에 비례한다(float16 반 ulp = 2^-11 상대). 창은 축마다 |offset 픽셀|
// × 상대 몫(반 ulp 넷) + 바닥 값이다.
constexpr double DistortionOffsetRelativeError = 1.0 / 512.0;
constexpr double DistortionPointAmbiguityFloorPixels = 1.0e-3;
// 분리 반투명 항목(a < 1, T ≠ 1, C > 0)이 있다고 보는 최소 차이다(28.4.1절 비공허).
constexpr double SeparatedTermEpsilon = 1.0e-3;

// 굴절 대조(28.4절 RS5c·28.4.1절 RS5c2): 여섯째 프레임(분리 켬)은 넷째 프레임(안개) 색을 CPU offset
// 위치에서 point 표본한 값 × a·T + C(투명 plane 넷의 분리 누적 — 굴절 plane은 opacity 0·emissive
// 0이라 기여 0), 그 둘째 판(분리 끔)은 다섯째 프레임(투명) 색을 같은 위치에서 point 표본한 값이다.
// 굴절·투명 plane 경계 1 픽셀과 texel 경계에 가까운 표본은 뺀다.
void CheckDistortion(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Check(run.distortionBatches[0] == DistortionPlaneCount &&
              run.distortionBatches[1] == DistortionPlaneCount,
          "both scene E views draw one distortion batch per refractive plane");
    const Array<uint8>* fogged[2] = {&run.foggedLit, &run.foggedDeferredLit};
    const Array<uint8>* translucent[2] = {&run.translucentLit, &run.translucentDeferredLit};
    const Array<uint8>* separatedAfter[2] = {&run.distortedLit, &run.distortedDeferredLit};
    const Array<uint8>* unseparatedAfter[2] = {&run.distortedUnseparatedLit,
                                               &run.distortedUnseparatedDeferredLit};
    // 셋째 판(28.4.2절 RS5c3 — AfterDOF 사본, 분리 끔)은 분리 켬 기대와 같다.
    const Array<uint8>* afterDofAfter[2] = {&run.distortedAfterDofLit,
                                            &run.distortedAfterDofDeferredLit};
    Check(
        run.afterDofPasses && run.unseparatedPasses,
        "AfterDOF materials draw in the AfterDOF passes and compose, Before DOF materials draw in "
        "the standard translucent pass");
    const render::RenderView& view = run.litView;
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    Mat4d inverses[DistortionPlaneCount];
    for (uint32 plane = 0; plane < DistortionPlaneCount; ++plane) {
        inverses[plane] =
            (DistortionPlanes[plane].localToWorld * toCameraRelative).TryInverse().Value();
    }

    Mat4d translucentInverses[TranslucentPlaneCount];
    for (uint32 plane = 0; plane < TranslucentPlaneCount; ++plane) {
        translucentInverses[plane] =
            (TranslucentPlanes[plane].localToWorld * toCameraRelative).TryInverse().Value();
    }

    uint32 order[TranslucentPlaneCount];
    TranslucentBackToFront(view, order);
    // 굴절 plane 번호(+1)와 투명 plane 비트를 한 값으로 둔 경계 판정 mask다.
    Array<uint16> masks(allocator);
    const bool sized = run.litDepth.Size() == pixels * sizeof(float) && masks.TryResize(pixels);
    Check(sized, "the distortion check has the scene E depth");
    if (!sized) {
        return;
    }

    const float* depths = reinterpret_cast<const float*>(run.litDepth.Data());
    for (int32 y = 0; y < SceneSize; ++y) {
        for (int32 x = 0; x < SceneSize; ++x) {
            const uint32 plane = TraceDistortion(view, depths, inverses, frontSign, x, y).plane;
            const uint32 translucentMask =
                TraceTranslucent(view, depths, translucentInverses, frontSign, x, y).mask;
            masks[static_cast<usize>(y) * SceneSize + x] =
                static_cast<uint16>((plane == NoHit ? 0u : plane + 1u) | (translucentMask << 4u));
        }
    }

    render::DistortionView distortionView;
    distortionView.renderWidth = SceneSize;
    distortionView.renderHeight = SceneSize;
    distortionView.bufferWidth = SceneSize;
    distortionView.bufferHeight = SceneSize;
    distortionView.viewToClip00 = view.viewToClip.m[0];
    const usize bytes = pixels * 4 * sizeof(uint16);
    for (uint32 path = 0; path < 2; ++path) {
        const bool read = separatedAfter[path]->Size() == bytes &&
                          unseparatedAfter[path]->Size() == bytes &&
                          afterDofAfter[path]->Size() == bytes && fogged[path]->Size() == bytes &&
                          translucent[path]->Size() == bytes;
        Check(read, "the distorted scene E colors read back with and without separation");
        if (!read) {
            continue;
        }

        const uint16* foggedColor = reinterpret_cast<const uint16*>(fogged[path]->Data());
        const uint16* translucentColor = reinterpret_cast<const uint16*>(translucent[path]->Data());
        const uint16* separatedColor =
            reinterpret_cast<const uint16*>(separatedAfter[path]->Data());
        const uint16* unseparatedColor =
            reinterpret_cast<const uint16*>(unseparatedAfter[path]->Data());
        const uint16* afterDofColor = reinterpret_cast<const uint16*>(afterDofAfter[path]->Data());
        auto at = [](const uint16* image, int32 x, int32 y, uint32 channel) noexcept {
            x = ClampScenePixel(x);
            y = ClampScenePixel(y);
            return static_cast<double>(
                Float16{image[(static_cast<usize>(y) * SceneSize + x) * 4 + channel]}.ToFloat());
        };
        uint32 separatedMismatches = 0;
        uint32 unseparatedMismatches = 0;
        uint32 ambiguous = 0;
        uint32 changed = 0;
        uint32 switched = 0;
        uint32 gpuSwitched = 0;
        uint32 afterDofMismatches = 0;
        uint32 afterDofSwitched = 0;
        uint32 afterDofGpuSwitched = 0;
        uint32 movedBehindAlpha = 0;
        uint32 movedBehindTransmittance = 0;
        uint32 movedBehindColor = 0;
        uint32 covered[DistortionPlaneCount] = {};
        // plane마다 대조한 point 표본 위치가 texel 경계에서 가장 가까웠던 거리(픽셀)다(출력용).
        double boundaryMargin[DistortionPlaneCount] = {0.5, 0.5};
        for (int32 y = 1; y + 1 < SceneSize; ++y) {
            for (int32 x = 1; x + 1 < SceneSize; ++x) {
                const usize pixel = static_cast<usize>(y) * SceneSize + x;
                bool edge = false;
                for (int32 dy = -1; dy <= 1; ++dy) {
                    for (int32 dx = -1; dx <= 1; ++dx) {
                        edge = edge || masks[static_cast<usize>(y + dy) * SceneSize + x + dx] !=
                                           masks[pixel];
                    }
                }

                if (edge) {
                    continue;
                }

                // 표본 위치(buffer 픽셀, 중심 = +0.5)다. 굴절이 없으면 제자리다.
                double sampleX = x + 0.5;
                double sampleY = y + 0.5;
                const DistortionRay ray = TraceDistortion(view, depths, inverses, frontSign, x, y);
                if (ray.plane != NoHit) {
                    ++covered[ray.plane];
                    render::DistortionSurface surface;
                    surface.method = DistortionMethods[ray.plane];
                    surface.viewNormal = view.translatedWorldToView.TransformVector(ray.normal)
                                             .TryNormalize()
                                             .Value();
                    surface.data =
                        Vec2d(DistortionData[ray.plane][0], DistortionData[ray.plane][1]);
                    const render::DistortionOffset offset =
                        render::ComputeDistortionOffset(surface, distortionView);
                    if (!offset.clipped) {
                        const int32 targetX = ClampScenePixel(
                            static_cast<int32>(math::Floor(sampleX + offset.offset.x * SceneSize)));
                        const int32 targetY = ClampScenePixel(
                            static_cast<int32>(math::Floor(sampleY + offset.offset.y * SceneSize)));
                        const double pixelDepth =
                            view.translatedWorldToView.TransformPoint(ray.hit).z;
                        const double weight = render::DistortionDepthWeight(
                            DistortionViewDepthAt(view, depths, targetX, targetY), pixelDepth, 0.0);
                        const double movedX = sampleX + offset.offset.x * weight * SceneSize;
                        const double movedY = sampleY + offset.offset.y * weight * SceneSize;
                        // view 가장자리 texel 중심 밖이면 제자리(UE BufferBilinearUVMinMax)다.
                        if (movedX >= 0.5 && movedX <= SceneSize - 0.5 && movedY >= 0.5 &&
                            movedY <= SceneSize - 0.5) {
                            sampleX = movedX;
                            sampleY = movedY;
                        }
                    }
                }

                // point 표본 texel이다(UE SF_Point — floor). 경계에 가까우면 모호다.
                const double fractionX = sampleX - math::Floor(sampleX);
                const double fractionY = sampleY - math::Floor(sampleY);
                const double windowX =
                    math::Abs(sampleX - (x + 0.5)) * DistortionOffsetRelativeError +
                    DistortionPointAmbiguityFloorPixels;
                const double windowY =
                    math::Abs(sampleY - (y + 0.5)) * DistortionOffsetRelativeError +
                    DistortionPointAmbiguityFloorPixels;
                if (math::Min(fractionX, 1.0 - fractionX) < windowX ||
                    math::Min(fractionY, 1.0 - fractionY) < windowY) {
                    ++ambiguous;
                    continue;
                }

                if (ray.plane != NoHit) {
                    boundaryMargin[ray.plane] =
                        math::Min(boundaryMargin[ray.plane],
                                  math::Min(math::Min(fractionX, 1.0 - fractionX),
                                            math::Min(fractionY, 1.0 - fractionY)));
                }

                const int32 texelX = static_cast<int32>(math::Floor(sampleX));
                const int32 texelY = static_cast<int32>(math::Floor(sampleY));
                const bool moved = texelX != x || texelY != y;
                const TranslucentRay translucentRay =
                    TraceTranslucent(view, depths, translucentInverses, frontSign, x, y);
                const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
                const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
                const render::SeparatedTranslucency separated = SeparatedTranslucentPlanes(
                    run, path, translucentRay, order, run.fogConstants[path], Vec3d(), nullptr,
                    ndcX, ndcY, nullptr);
                const Vec4d composed = render::CompositeSeparatedTranslucency(
                    Vec4d(at(foggedColor, texelX, texelY, 0), at(foggedColor, texelX, texelY, 1),
                          at(foggedColor, texelX, texelY, 2), 1.0),
                    separated);
                const double separatedExpected[3] = {composed.x, composed.y, composed.z};
                const double transmittance[3] = {separated.transmittance.x,
                                                 separated.transmittance.y,
                                                 separated.transmittance.z};
                const double color[3] = {separated.color.x, separated.color.y, separated.color.z};
                bool hasTransmittance = false;
                bool hasColor = false;
                bool pixelSeparatedMismatch = false;
                bool pixelUnseparatedMismatch = false;
                bool pixelChanged = false;
                bool pixelSwitched = false;
                bool pixelGpuSwitched = false;
                bool pixelAfterDofMismatch = false;
                bool pixelAfterDofGpuSwitched = false;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    hasTransmittance = hasTransmittance || math::Abs(transmittance[channel] - 1.0) >
                                                               SeparatedTermEpsilon;
                    hasColor = hasColor || color[channel] > SeparatedTermEpsilon;
                    const double unseparatedExpected =
                        at(translucentColor, texelX, texelY, channel);
                    const double separatedActual = at(separatedColor, x, y, channel);
                    const double unseparatedActual = at(unseparatedColor, x, y, channel);
                    const double separatedTolerance =
                        FogTolerance + FogRelativeTolerance * math::Abs(separatedExpected[channel]);
                    const double unseparatedTolerance =
                        FogTolerance + FogRelativeTolerance * math::Abs(unseparatedExpected);
                    pixelChanged = pixelChanged || math::Abs(unseparatedActual -
                                                             at(translucentColor, x, y, channel)) >
                                                       FogChangeThreshold;
                    pixelSwitched = pixelSwitched ||
                                    math::Abs(separatedExpected[channel] - unseparatedExpected) >
                                        separatedTolerance + unseparatedTolerance;
                    pixelGpuSwitched =
                        pixelGpuSwitched || math::Abs(separatedActual - unseparatedActual) >
                                                separatedTolerance + unseparatedTolerance;
                    const double afterDofActual = at(afterDofColor, x, y, channel);
                    pixelAfterDofGpuSwitched =
                        pixelAfterDofGpuSwitched || math::Abs(afterDofActual - unseparatedActual) >
                                                        separatedTolerance + unseparatedTolerance;
                    if (!(math::Abs(afterDofActual - separatedExpected[channel]) <=
                          separatedTolerance)) {
                        if (afterDofMismatches == 0 && !pixelAfterDofMismatch) {
                            printf("    %s distortion after DOF path %u pixel (%d, %d) plane %d "
                                   "channel %u: %f, expected %f (texel %d, %d)\n",
                                   label, path, x, y,
                                   ray.plane == NoHit ? -1 : static_cast<int32>(ray.plane), channel,
                                   afterDofActual, separatedExpected[channel], texelX, texelY);
                        }

                        pixelAfterDofMismatch = true;
                    }

                    if (!(math::Abs(separatedActual - separatedExpected[channel]) <=
                          separatedTolerance)) {
                        if (separatedMismatches == 0 && !pixelSeparatedMismatch) {
                            printf("    %s distortion separated path %u pixel (%d, %d) plane %d "
                                   "channel %u: %f, expected %f (texel %d, %d, a %f, T %f, C %f)\n",
                                   label, path, x, y,
                                   ray.plane == NoHit ? -1 : static_cast<int32>(ray.plane), channel,
                                   separatedActual, separatedExpected[channel], texelX, texelY,
                                   separated.alpha, transmittance[channel], color[channel]);
                        }

                        pixelSeparatedMismatch = true;
                    }

                    if (!(math::Abs(unseparatedActual - unseparatedExpected) <=
                          unseparatedTolerance)) {
                        if (unseparatedMismatches == 0 && !pixelUnseparatedMismatch) {
                            printf("    %s distortion unseparated path %u pixel (%d, %d) plane %d "
                                   "channel %u: %f, expected %f (texel %d, %d)\n",
                                   label, path, x, y,
                                   ray.plane == NoHit ? -1 : static_cast<int32>(ray.plane), channel,
                                   unseparatedActual, unseparatedExpected, texelX, texelY);
                        }

                        pixelUnseparatedMismatch = true;
                    }
                }

                separatedMismatches += pixelSeparatedMismatch ? 1u : 0u;
                unseparatedMismatches += pixelUnseparatedMismatch ? 1u : 0u;
                changed += pixelChanged ? 1u : 0u;
                switched += pixelSwitched && !pixelSeparatedMismatch ? 1u : 0u;
                gpuSwitched += pixelGpuSwitched ? 1u : 0u;
                afterDofMismatches += pixelAfterDofMismatch ? 1u : 0u;
                afterDofSwitched += pixelSwitched && !pixelAfterDofMismatch ? 1u : 0u;
                afterDofGpuSwitched += pixelAfterDofGpuSwitched ? 1u : 0u;
                movedBehindAlpha += moved && separated.alpha < 1.0 - SeparatedTermEpsilon ? 1u : 0u;
                movedBehindTransmittance += moved && hasTransmittance ? 1u : 0u;
                movedBehindColor += moved && hasColor ? 1u : 0u;
            }
        }

        Check(separatedMismatches == 0,
              "the separated distortion composite matches the CPU reference on both paths");
        Check(unseparatedMismatches == 0,
              "the unseparated distortion passes match the CPU refraction reference on both paths");
        bool coveredAll = true;
        for (uint32 plane = 0; plane < DistortionPlaneCount; ++plane) {
            coveredAll = coveredAll && covered[plane] >= TranslucentMinCoveredPixels;
        }

        Check(coveredAll && changed >= DistortionMinChangedPixels,
              "every refractive plane covers enough checked pixels and visibly moves the scene");
        // 분리가 결과를 바꾸고(켬·끔 기대가 다르고 GPU가 켬에 맞음), 설정이 실제로 경로를 바꾸며,
        // 굴절로 옮긴 픽셀에서 a·T·C가 각각 쓰인다(28.4.1절 비공허).
        Check(switched >= DistortionMinChangedPixels && gpuSwitched >= DistortionMinChangedPixels,
              "separated translucency keeps translucent planes behind refraction unbent");
        Check(movedBehindAlpha >= TranslucentMinCoveredPixels &&
                  movedBehindTransmittance >= TranslucentMinCoveredPixels &&
                  movedBehindColor >= TranslucentMinCoveredPixels,
              "refracted pixels cover separated alpha, transmittance and color");
        // AfterDOF 사본은 분리 설정과 상관없이 휘지 않는다(28.4.2절 RS5c3 — 켬 기대, 비공허
        // (1)·(3); (2)는 위 a·T·C 개수와 같은 픽셀이다).
        Check(afterDofMismatches == 0,
              "After DOF translucency composes over the refracted scene like the separated "
              "reference on both paths");
        Check(afterDofSwitched >= DistortionMinChangedPixels &&
                  afterDofGpuSwitched >= DistortionMinChangedPixels,
              "After DOF translucency stays unbent with standard separation off");
        printf(
            "    %s distortion path %u: separated %u / unseparated %u / after DOF %u mismatches, "
            "%u ambiguous, %u changed, %u switched (GPU %u, after DOF %u / %u), refracted with "
            "a %u, T %u, C %u, covered %u %u, texel boundary margin %.3f %.3f px\n",
            label, path, separatedMismatches, unseparatedMismatches, afterDofMismatches, ambiguous,
            changed, switched, gpuSwitched, afterDofSwitched, afterDofGpuSwitched, movedBehindAlpha,
            movedBehindTransmittance, movedBehindColor, covered[0], covered[1], boundaryMargin[0],
            boundaryMargin[1]);
    }
}

// sky atmosphere 대조 허용 오차다(28.5절 — LUT는 채널 상대 2% + 절대 1e-4, float16 저장).
constexpr double SkyLutTolerance = 1.0e-4;
constexpr double SkyLutRelativeTolerance = 0.02;
// 하늘 픽셀이 바뀌었다고 보는 최소 차이다.
constexpr double SkyChangeThreshold = 1.0 / 255.0;
// 화면 방향을 만드는 두 NDC 깊이(셰이더 SkyScreenDirection과 같다)다.
constexpr double SkyNearDeviceDepth = 1.0;
constexpr double SkyMidDeviceDepth = 0.5;

Vec3d SkyUnproject(const Mat4d& clipToTranslatedWorld, double ndcX, double ndcY,
                   double depth) noexcept {
    const Vec4d point = clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, depth, 1.0));
    return Vec3d(point.x, point.y, point.z) / point.w;
}

// 대기 위 안개·투명 대조(28.5절 RS5d3): 여덟째 프레임은 일곱째 프레임 색 위의 안개(같은 CPU 안개
// 식), 아홉째 프레임은 여덟째 프레임 색 위의 투명 plane(안개를 AP 위에 얹은 CPU 블렌드)이다.
void CheckSkyOver(const char* label, const SceneRun& run, const render::SkyAtmosphereLuts& luts,
                  Allocator& allocator) noexcept {
    // 안개의 하늘 ambient는 GPU 먼 하늘빛 LUT readback을 쓴다(값 자체는 CheckSkyAtmosphere가 CPU와
    // 대조한다 — 28.8절 RS5g).
    Vec3d distant;
    if (run.skyDistantLight.Size() == render::SkyLutChannels * sizeof(uint16)) {
        const uint16* texel = reinterpret_cast<const uint16*>(run.skyDistantLight.Data());
        distant = Vec3d(Float16{texel[0]}.ToFloat(), Float16{texel[1]}.ToFloat(),
                        Float16{texel[2]}.ToFloat());
    }

    String fogLabel(allocator);
    (void)fogLabel.TryAppend(StringView(label));
    (void)fogLabel.TryAppend(StringView(" over the sky atmosphere"));
    CheckFogFrame(fogLabel.CStr(), run,
                  FogFrame{{&run.skyLit, &run.skyDeferredLit},
                           {&run.skyFoggedLit, &run.skyFoggedDeferredLit},
                           run.skyFogConstants,
                           run.skyFogViews,
                           distant});
    CheckTranslucentFrame(fogLabel.CStr(), run,
                          TranslucentFrame{{&run.skyFoggedLit, &run.skyFoggedDeferredLit},
                                           {&run.skyTranslucentLit, &run.skyTranslucentDeferredLit},
                                           run.skyTranslucentBatches,
                                           run.skyFogConstants,
                                           &luts,
                                           distant},
                          allocator);
}

// 대기 프레임 대조(28.5절 RS5d2): (1) Forward view의 GPU LUT 넷이 CPU LUT와 같다, (2) 두 경로마다
// 모든 픽셀이 CPU 하늘 pass 값(하늘은 sky view LUT + 원반, 불투명은 AP 볼륨)을 둘째 프레임 색 위에
// 섞은 값과 같다(dst = L + dst × T), (3) 하늘 픽셀이 모두 바뀌고 지평선 위에서 대기 해 쪽이
// 반대쪽보다 밝다(Mie 앞 산란).
void CheckSkyAtmosphere(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Check(run.skyFrameViews, "both scene E views carry the sky atmosphere on the sky frame");
    const render::RenderSkyAtmosphereDesc atmosphere = SceneEAtmosphere();
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    SceneEAtmosphereLights(lights);
    const render::RenderView& view = run.litView;
    render::SkyAtmosphereLuts luts(allocator);
    const bool built =
        run.skyFrameViews &&
        render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance).IsOk() &&
        render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                           luts.multiScattering)
            .IsOk() &&
        render::BuildSkyViewLut(atmosphere, run.skyViews[0], lights, luts, luts.skyView).IsOk() &&
        render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyViews[0], lights,
                                                view.clipToTranslatedWorld, luts,
                                                luts.aerialPerspective)
            .IsOk();
    Check(built, "the CPU sky atmosphere LUTs build");
    if (!built) {
        return;
    }

    // 먼 하늘빛 LUT(28.8절 RS5g — 1×1, a 0)의 CPU 값이다.
    Array<float> distantCpu(allocator);
    const Vec3d distant = render::ComputeSkyDistantLight(atmosphere, lights, luts);
    const bool distantSized = distantCpu.TryResize(render::SkyLutChannels).IsOk();
    Check(distantSized, "the CPU distant sky light value is stored");
    if (distantSized) {
        distantCpu[0] = static_cast<float>(distant.x);
        distantCpu[1] = static_cast<float>(distant.y);
        distantCpu[2] = static_cast<float>(distant.z);
        distantCpu[3] = 0.0f;
    }

    const struct {
        const char* name;
        const Array<uint8>* gpu;
        const Array<float>* cpu;
    } lutChecks[] = {{"transmittance", &run.skyTransmittance, &luts.transmittance},
                     {"multi-scattering", &run.skyMultiScattering, &luts.multiScattering},
                     {"sky view", &run.skyViewLut, &luts.skyView},
                     {"aerial perspective", &run.skyAerialPerspective, &luts.aerialPerspective},
                     {"distant sky light", &run.skyDistantLight, &distantCpu}};
    for (const auto& lut : lutChecks) {
        const bool sized = lut.gpu->Size() == lut.cpu->Size() * sizeof(uint16);
        Check(sized, "the sky atmosphere LUTs read back");
        if (!sized) {
            printf("    %s sky %s LUT: %u bytes, expected %u\n", label, lut.name,
                   static_cast<uint32>(lut.gpu->Size()),
                   static_cast<uint32>(lut.cpu->Size() * sizeof(uint16)));
            continue;
        }

        const uint16* gpu = reinterpret_cast<const uint16*>(lut.gpu->Data());
        uint32 mismatches = 0;
        double worst = 0.0;
        usize worstIndex = 0;
        for (usize index = 0; index < lut.cpu->Size(); ++index) {
            const double expected = (*lut.cpu)[index];
            const double actual = Float16{gpu[index]}.ToFloat();
            const double tolerance =
                SkyLutTolerance + SkyLutRelativeTolerance * math::Abs(expected);
            const double ratio = math::Abs(actual - expected) / tolerance;
            if (ratio > worst) {
                worst = ratio;
                worstIndex = index;
            }

            if (!(math::Abs(actual - expected) <= tolerance)) {
                if (mismatches == 0) {
                    printf("    %s sky %s LUT texel %u channel %u: %g, expected %g\n", label,
                           lut.name, static_cast<uint32>(index / render::SkyLutChannels),
                           static_cast<uint32>(index % render::SkyLutChannels), actual, expected);
                }

                ++mismatches;
            }
        }

        Check(mismatches == 0, "the GPU sky atmosphere LUTs match the CPU reference");
        if (mismatches != 0) {
            printf("    %s sky %s LUT: %u mismatching channels, worst texel %u channel %u at %g x "
                   "tolerance\n",
                   label, lut.name, mismatches,
                   static_cast<uint32>(worstIndex / render::SkyLutChannels),
                   static_cast<uint32>(worstIndex % render::SkyLutChannels), worst);
        }
    }

    // 비공허(28.9절 RS5g2): 광원 1을 뺀 CPU LUT(sky view·AP·먼 하늘빛)와 GPU LUT가 허용치보다
    // 다른 채널이 있어야 한다 — GPU가 광원 1을 실제로 산란했다.
    render::SkyAtmosphereLight firstOnly[render::RenderAtmosphereLightCount];
    SceneEAtmosphereLights(firstOnly, false);
    render::SkyAtmosphereLuts withoutSecond(allocator);
    Array<float> distantWithoutSecond(allocator);
    const Vec3d distantFirst = render::ComputeSkyDistantLight(atmosphere, firstOnly, luts);
    const bool builtWithout =
        render::BuildSkyViewLut(atmosphere, run.skyViews[0], firstOnly, luts, withoutSecond.skyView)
            .IsOk() &&
        render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyViews[0], firstOnly,
                                                view.clipToTranslatedWorld, luts,
                                                withoutSecond.aerialPerspective)
            .IsOk() &&
        distantWithoutSecond.TryResize(render::SkyLutChannels).IsOk();
    Check(builtWithout, "the CPU sky atmosphere LUTs without the second light build");
    if (builtWithout) {
        distantWithoutSecond[0] = static_cast<float>(distantFirst.x);
        distantWithoutSecond[1] = static_cast<float>(distantFirst.y);
        distantWithoutSecond[2] = static_cast<float>(distantFirst.z);
        distantWithoutSecond[3] = 0.0f;
        const struct {
            const char* name;
            const Array<uint8>* gpu;
            const Array<float>* cpu;
        } secondChecks[] = {
            {"sky view", &run.skyViewLut, &withoutSecond.skyView},
            {"aerial perspective", &run.skyAerialPerspective, &withoutSecond.aerialPerspective},
            {"distant sky light", &run.skyDistantLight, &distantWithoutSecond}};
        for (const auto& lut : secondChecks) {
            if (lut.gpu->Size() != lut.cpu->Size() * sizeof(uint16)) {
                continue;
            }

            const uint16* gpu = reinterpret_cast<const uint16*>(lut.gpu->Data());
            uint32 differing = 0;
            for (usize index = 0; index < lut.cpu->Size(); ++index) {
                const double expected = (*lut.cpu)[index];
                const double actual = Float16{gpu[index]}.ToFloat();
                const double tolerance =
                    SkyLutTolerance + SkyLutRelativeTolerance * math::Abs(expected);
                differing += math::Abs(actual - expected) > tolerance ? 1u : 0u;
            }

            printf("    %s sky %s LUT: %u channels differ from the CPU LUT without the second "
                   "atmosphere light\n",
                   label, lut.name, differing);
            Check(differing > 0, "the GPU sky atmosphere LUTs scatter the second atmosphere light");
        }
    }

    const Array<uint8>* before[2] = {&run.litColor, &run.deferredLitColor};
    const Array<uint8>* after[2] = {&run.skyLit, &run.skyDeferredLit};
    const Array<uint8>* depthBytes[2] = {&run.litDepth, &run.deferredLitDepth};
    for (uint32 path = 0; path < 2; ++path) {
        const bool sized = after[path]->Size() == pixels * 4 * sizeof(uint16) &&
                           before[path]->Size() == after[path]->Size() &&
                           depthBytes[path]->Size() == pixels * sizeof(float);
        Check(sized, "the sky atmosphere scene E colors read back");
        if (!sized) {
            continue;
        }

        const uint16* pre = reinterpret_cast<const uint16*>(before[path]->Data());
        const uint16* post = reinterpret_cast<const uint16*>(after[path]->Data());
        const float* depths = reinterpret_cast<const float*>(depthBytes[path]->Data());
        uint32 mismatches = 0;
        uint32 skyPixels = 0;
        uint32 skyChanged = 0;
        double towardDot = -2.0;
        double awayDot = 2.0;
        double towardLuminance = 0.0;
        double awayLuminance = 0.0;
        for (int32 y = 0; y < SceneSize; ++y) {
            for (int32 x = 0; x < SceneSize; ++x) {
                const usize pixel = static_cast<usize>(y) * SceneSize + x;
                const double ndcX = (x + 0.5) / SceneSize * 2.0 - 1.0;
                const double ndcY = 1.0 - (y + 0.5) / SceneSize * 2.0;
                const double depth = depths[pixel];
                const bool sky = !(depth > 0.0);
                const Vec3d nearPoint =
                    SkyUnproject(view.clipToTranslatedWorld, ndcX, ndcY, SkyNearDeviceDepth);
                const Vec3d midPoint =
                    SkyUnproject(view.clipToTranslatedWorld, ndcX, ndcY, SkyMidDeviceDepth);
                const Vec3d direction = (midPoint - nearPoint).TryNormalize().Value();
                const Vec3d translated =
                    sky ? Vec3d() : SkyUnproject(view.clipToTranslatedWorld, ndcX, ndcY, depth);
                const render::SkyAtmospherePixel expected = render::EvaluateSkyAtmospherePixel(
                    atmosphere, run.skyViews[path], lights, luts, direction, sky ? 0.0 : depth,
                    translated, ndcX, ndcY);
                const double luminance[3] = {expected.luminance.x, expected.luminance.y,
                                             expected.luminance.z};
                bool pixelMismatch = false;
                bool pixelChanged = false;
                double actualSum = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double source = Float16{pre[pixel * 4 + channel]}.ToFloat();
                    const double actual = Float16{post[pixel * 4 + channel]}.ToFloat();
                    const double value = luminance[channel] + source * expected.transmittance;
                    const double tolerance = FogTolerance + FogRelativeTolerance * math::Abs(value);
                    const bool off = !(math::Abs(actual - value) <= tolerance);
                    if (off && mismatches == 0 && !pixelMismatch) {
                        printf("    %s sky path %u pixel (%d, %d) channel %u: %f, expected %f "
                               "(source %f, T %f, depth %g)\n",
                               label, path, x, y, channel, actual, value, source,
                               expected.transmittance, depth);
                    }

                    pixelMismatch = pixelMismatch || off;
                    pixelChanged = pixelChanged || math::Abs(actual - source) > SkyChangeThreshold;
                    actualSum += actual;
                }

                mismatches += pixelMismatch ? 1u : 0u;
                // 지평선 아래 하늘 픽셀은 sky view LUT가 지면을 비추지 않아(UE Ground 끔) 거의
                // 0이다.
                if (sky && direction.z > 0.0) {
                    ++skyPixels;
                    skyChanged += pixelChanged ? 1u : 0u;
                    const double toward = Dot(direction, lights[0].direction);
                    if (toward > towardDot) {
                        towardDot = toward;
                        towardLuminance = actualSum;
                    }

                    if (toward < awayDot) {
                        awayDot = toward;
                        awayLuminance = actualSum;
                    }
                }
            }
        }

        Check(mismatches == 0, "the sky atmosphere pass matches the CPU reference on both paths");
        Check(skyPixels > 0 && skyChanged == skyPixels,
              "the sky atmosphere changes every sky pixel above the horizon");
        Check(towardLuminance > awayLuminance,
              "the sky is brighter toward the atmosphere sun than away from it");
        if (mismatches != 0 || skyChanged != skyPixels || !(towardLuminance > awayLuminance)) {
            printf("    %s sky path %u: %u mismatches, %u of %u sky pixels changed, toward %f "
                   "(dot %f), away %f (dot %f)\n",
                   label, path, mismatches, skyChanged, skyPixels, towardLuminance, towardDot,
                   awayLuminance, awayDot);
        }
    }

    CheckSkyOver(label, run, luts, allocator);
}

// sky light 대조 허용(상대·절대 — half 장면 색, 하드웨어 trilinear subtexel, Deferred GBuffer
// 양자화)과 cube 면 선택 동점에서 뺄 폭이다.
constexpr double SkyLightRelativeTolerance = 4.0e-3;
constexpr double SkyLightAbsoluteTolerance = 2.0e-3;
constexpr double SkyLightFaceTieWidth = 1.0e-3;
// sky 기여가 눈에 띄어야 하는 픽셀 비율과 그 기준(공허한 통과 방지 — sky 항 > 장면 색 1%), specular
// 항만으로 허용의 두 배를 넘어야 하는 픽셀 비율(cube·off-specular·EnvBRDF 오류가 허용 안에 숨지
// 않게)이다.
constexpr double SkyLightMinimumChangedRatio = 0.5;
// 장면 capture sky(30.3절 RS7b5c2) 시험 값이다: 위 반구로 보는 texel 방향 z 하한, 단색과 대조하는
// 아래 반구 z 상한(지평선에서 먼 texel — 필터 번짐 제외), 위 반구가 넘으면 안 되는 밝기(아래 색
// 최대 채널 대비 — 필터가 섞는 몫은 1% 미만, 직접광 받은 메시는 그보다 훨씬 밝다), 아래 반구 단색
// 대조 허용(상대), 메시가 찍혔다고 보는 texel 변화(절대)와 그런 위 반구 texel 비율이다.
constexpr double SkySceneCaptureUpperZ = 0.2;
constexpr double SkySceneCaptureLowerZ = 0.7;
constexpr double SkySceneCaptureLeakRatio = 0.05;
constexpr double SkySceneCaptureLowerTolerance = 0.05;
constexpr double SkySceneCaptureMeshChange = 0.01;
constexpr double SkySceneCaptureMinimumMeshRatio = 0.02;
// 반사 capture 시험(30.3절 RS7b2)의 view 픽셀 이웃이 균일하다고 보는
// 허용(장면 색 RGBA16Float), 대조 허용(상대·절대 — half 반올림 두 번), +X face에서 대조해야 하는
// 최소 texel 비율(공허한 통과 방지)이다.
constexpr double ReflectionCaptureUniformTolerance = 1.0e-3;
constexpr double ReflectionCaptureRelativeTolerance = 2.0e-3;
constexpr double ReflectionCaptureAbsoluteTolerance = 1.0e-4;
constexpr double ReflectionCaptureMinimumComparedRatio = 0.2;
// mip 0 GGX 필터의 번짐 반경(texel — roughness 0.056, 표본 E.y ≤ 0.995의 최대 반각 약 2.5°, 128
// texel face에서 약 3.5 texel)이다.
constexpr int32 ReflectionCaptureFilterRadius = 4;
constexpr double SkyLightVisibleFraction = 0.01;
// 반사 capture가 sky만의 반사를 눈에 띄게 바꿨다고 보는 차이(선형 radiance)와 그런 픽셀의 최소
// 비율(공허한 통과 방지 — 30.3절 RS7b3)이다.
constexpr double ReflectionCaptureVisibleDelta = 0.01;
constexpr double ReflectionCaptureMinimumVisibleRatio = 0.05;
constexpr double SkyLightMinimumSpecularRatio = 0.1;
// UE 유전체 F0 배율(0.08 × specular)과 EnvBRDF F90 배율(saturate(50 F0.g))이다.
constexpr double SkyLightDielectricF0Scale = 0.08;
constexpr double SkyLightF90Scale = 50.0;

// 방향의 cube 면(0–5 — +X −X +Y −Y +Z −Z)과 면 좌표 [−1, 1](셰이더 cube 표본과 같은 축 규칙),
// 가장 큰 성분과 둘째 성분이다.
void CubeFaceCoordinates(const Vec3d& direction, uint32& face, double& u, double& v, double& major,
                         double& second) noexcept {
    const double ax = math::Abs(direction.x);
    const double ay = math::Abs(direction.y);
    const double az = math::Abs(direction.z);
    if (ax >= ay && ax >= az) {
        face = direction.x >= 0.0 ? 0u : 1u;
        u = (face == 0 ? -direction.z : direction.z) / ax;
        v = -direction.y / ax;
        major = ax;
        second = ay > az ? ay : az;
    } else if (ay >= az) {
        face = direction.y >= 0.0 ? 2u : 3u;
        u = direction.x / ay;
        v = (face == 2 ? direction.z : -direction.z) / ay;
        major = ay;
        second = ax > az ? ax : az;
    } else {
        face = direction.z >= 0.0 ? 4u : 5u;
        u = (face == 4 ? direction.x : -direction.x) / az;
        v = -direction.y / az;
        major = az;
        second = ax > ay ? ax : ay;
    }
}

// CubeFaceCoordinates의 역이다(면 평면 위 점 — 정규화 전 방향).
Vec3d CubeFaceDirection(uint32 face, double u, double v) noexcept {
    switch (face) {
    case 0:
        return Vec3d(1.0, -v, -u);
    case 1:
        return Vec3d(-1.0, -v, u);
    case 2:
        return Vec3d(u, 1.0, v);
    case 3:
        return Vec3d(u, -1.0, -v);
    case 4:
        return Vec3d(u, -v, 1.0);
    default:
        return Vec3d(-u, -v, -1.0);
    }
}

// cube(array) readback(mip마다 면 faces개 × size² × RGBA16Float, 층 = cube × 6 + face)의 trilinear
// RGBA 표본이다(cube firstFace ÷ 6). 장치 cube 표본처럼 면 경계를 넘는 bilinear 발자국은 이웃 면의
// 경계 texel을 읽는다(D3D·Vulkan·ES는 늘, 데스크톱 GL은 GL_TEXTURE_CUBE_MAP_SEAMLESS). 세 면이
// 만나는 모서리(장치마다 섞는 방법이 다르다)와 면 선택 동점 가까이면 valid가 거짓이다.
Vec4d SampleCubeArray(Span<const uint8> bytes, uint32 size, uint32 faces, uint32 firstFace,
                      const Vec3d& direction, double lod, bool& valid) noexcept {
    const uint32 mipCount = render::SkyLightCubeMipCount(size);
    const double clamped = lod < 0.0 ? 0.0 : (lod > mipCount - 1 ? mipCount - 1 : lod);
    const uint32 low = static_cast<uint32>(platform::PlatformMath::Floor(clamped));
    const uint32 high = low + 1 < mipCount ? low + 1 : low;
    const double fraction = clamped - low;
    uint32 face = 0;
    double u = 0.0;
    double v = 0.0;
    double major = 0.0;
    double second = 0.0;
    CubeFaceCoordinates(direction, face, u, v, major, second);
    if (major - second < SkyLightFaceTieWidth * major) {
        valid = false;
        return Vec4d();
    }

    const uint32 mips[2] = {low, high};
    Vec4d values[2];
    usize offset = 0;
    usize offsets[16] = {};
    for (uint32 mip = 0; mip < mipCount; ++mip) {
        offsets[mip] = offset;
        offset += usize{faces} * (size >> mip) * (size >> mip) * 4 * sizeof(uint16);
    }

    for (uint32 index = 0; index < 2; ++index) {
        const uint32 s = size >> mips[index];
        const int32 last = static_cast<int32>(s) - 1;
        const double px = (u * 0.5 + 0.5) * s - 0.5;
        const double py = (v * 0.5 + 0.5) * s - 0.5;
        const int32 x0 = static_cast<int32>(platform::PlatformMath::Floor(px));
        const int32 y0 = static_cast<int32>(platform::PlatformMath::Floor(py));
        const double fx = px - x0;
        const double fy = py - y0;
        const auto read = [&](uint32 texelFace, int32 x, int32 y) noexcept {
            const usize base =
                offsets[mips[index]] +
                ((usize{firstFace + texelFace} * s + y) * s + x) * 4 * sizeof(uint16);
            uint16 halves[4];
            platform::MemoryCopy(halves, bytes.Data() + base, sizeof(halves));
            return Vec4d(platform::PlatformMath::HalfToFloat(halves[0]),
                         platform::PlatformMath::HalfToFloat(halves[1]),
                         platform::PlatformMath::HalfToFloat(halves[2]),
                         platform::PlatformMath::HalfToFloat(halves[3]));
        };
        const auto texel = [&](int32 x, int32 y) noexcept {
            const bool outX = x < 0 || x > last;
            const bool outY = y < 0 || y > last;
            if (!outX && !outY) {
                return read(face, x, y);
            }

            if (outX && outY) {
                valid = false;
                return Vec4d();
            }

            // 면 밖 texel 중심을 면 평면에서 방향으로 바꿔 이웃 면에 투영하면 그 면 경계 texel 안에
            // 떨어진다(경계를 따라 어긋남 < 반 texel).
            uint32 neighbor = 0;
            double nu = 0.0;
            double nv = 0.0;
            double nMajor = 0.0;
            double nSecond = 0.0;
            CubeFaceCoordinates(
                CubeFaceDirection(face, (x + 0.5) * 2.0 / s - 1.0, (y + 0.5) * 2.0 / s - 1.0),
                neighbor, nu, nv, nMajor, nSecond);
            const auto index1 = [&](double coordinate) noexcept {
                const int32 t =
                    static_cast<int32>(platform::PlatformMath::Floor((coordinate * 0.5 + 0.5) * s));
                return t < 0 ? 0 : (t > last ? last : t);
            };
            return read(neighbor, index1(nu), index1(nv));
        };
        const Vec4d top = texel(x0, y0) * (1.0 - fx) + texel(x0 + 1, y0) * fx;
        const Vec4d bottom = texel(x0, y0 + 1) * (1.0 - fx) + texel(x0 + 1, y0 + 1) * fx;
        values[index] = top * (1.0 - fy) + bottom * fy;
    }

    return values[0] * (1.0 - fraction) + values[1] * fraction;
}

// sky light cube(6면) 표본 rgb다.
Vec3d SampleSkyCube(Span<const uint8> bytes, uint32 size, const Vec3d& direction, double lod,
                    bool& valid) noexcept {
    const Vec4d value =
        SampleCubeArray(bytes, size, render::CubeFaceCount, 0, direction, lod, valid);
    return Vec3d(value.x, value.y, value.z);
}

// 성분별 곱이다.
Vec3d Multiply(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

// UE EnvBRDFApprox(Lazarov)·AOMultiBounce·GetOffSpecularPeakReflectionDir의 CPU 짝이다.
// EnvBRDFApprox의 F0 배율 a와 F90 배율 b다.
void SkyEnvBrdfApproxScaleBias(double roughness, double noV, double& a, double& b) noexcept {
    const double r[4] = {roughness * -1.0 + 1.0, roughness * -0.0275 + 0.0425,
                         roughness * -0.572 + 1.04, roughness * 0.022 - 0.04};
    const double exponent = platform::PlatformMath::Pow(2.0, -9.28 * noV);
    const double a004 = (r[0] * r[0] < exponent ? r[0] * r[0] : exponent) * r[0] + r[1];
    a = -1.04 * a004 + r[2];
    b = 1.04 * a004 + r[3];
}

Vec3d SkyEnvBrdfApprox(const Vec3d& f0, double roughness, double noV) noexcept {
    double a = 0.0;
    double b = 0.0;
    SkyEnvBrdfApproxScaleBias(roughness, noV, a, b);
    const double f90 = math::Clamp(SkyLightF90Scale * f0.y, 0.0, 1.0);
    return f0 * a + Vec3d(f90, f90, f90) * b;
}

Vec3d SkyAoMultiBounce(const Vec3d& color, double ao) noexcept {
    const auto channel = [ao](double c) noexcept {
        const double a = 2.0404 * c - 0.3324;
        const double b = -4.7951 * c + 0.6417;
        const double d = 2.7552 * c + 0.6903;
        const double value = ((ao * a + b) * ao + d) * ao;
        return value > ao ? value : ao;
    };
    return Vec3d(channel(color.x), channel(color.y), channel(color.z));
}

// PreintegratedGF(RG16Unorm·RG8Unorm 테이블 byte — 셰이더와 같은 Load bilinear clamp)의 F0 배율 a와
// F90 배율 b다.
void SkyEnvBrdfScaleBias(Span<const uint8> table, graphics::PixelFormat format, double roughness,
                         double noV, double& a, double& b) noexcept {
    const bool wide = format == graphics::PixelFormat::RG16Unorm;
    const double px = noV * render::PreintegratedGfWidth - 0.5;
    const double py = roughness * render::PreintegratedGfHeight - 0.5;
    const int32 x0 = static_cast<int32>(platform::PlatformMath::Floor(px));
    const int32 y0 = static_cast<int32>(platform::PlatformMath::Floor(py));
    const double fx = px - x0;
    const double fy = py - y0;
    const auto at = [&](int32 x, int32 y, uint32 channel) noexcept {
        const int32 cx = x < 0 ? 0
                               : (x >= static_cast<int32>(render::PreintegratedGfWidth)
                                      ? static_cast<int32>(render::PreintegratedGfWidth) - 1
                                      : x);
        const int32 cy = y < 0 ? 0
                               : (y >= static_cast<int32>(render::PreintegratedGfHeight)
                                      ? static_cast<int32>(render::PreintegratedGfHeight) - 1
                                      : y);
        const usize element =
            (usize{static_cast<uint32>(cy)} * render::PreintegratedGfWidth + cx) * 2 + channel;
        if (!wide) {
            return table[element] / 255.0;
        }

        uint16 value = 0;
        platform::MemoryCopy(&value, table.Data() + element * sizeof(value), sizeof(value));
        return value / 65535.0;
    };
    double ab[2];
    for (uint32 channel = 0; channel < 2; ++channel) {
        const double top = at(x0, y0, channel) * (1.0 - fx) + at(x0 + 1, y0, channel) * fx;
        const double bottom =
            at(x0, y0 + 1, channel) * (1.0 - fx) + at(x0 + 1, y0 + 1, channel) * fx;
        ab[channel] = top * (1.0 - fy) + bottom * fy;
    }

    a = ab[0];
    b = ab[1];
}

// PreintegratedGF의 EnvBRDF다(F90 = saturate(50 F0.g)).
Vec3d SkyEnvBrdf(Span<const uint8> table, graphics::PixelFormat format, const Vec3d& f0,
                 double roughness, double noV) noexcept {
    double a = 0.0;
    double b = 0.0;
    SkyEnvBrdfScaleBias(table, format, roughness, noV, a, b);
    const double f90 = math::Clamp(SkyLightF90Scale * f0.y, 0.0, 1.0);
    return f0 * a + Vec3d(f90, f90, f90) * b;
}

// sky light 프레임 대조(30.2절 RS7a2): 두 경로마다 lit 픽셀 = 둘째 프레임 색 + preExposure × CPU
// sky 항(Forward: SH·AOMultiBounce + EnvBRDFApprox 반사, Deferred: GBuffer 양자화 표면의 SH +
// off-specular 반사 × GetSpecularOcclusion × PreintegratedGF EnvBRDF — UE 두 경로 식). SH·cube는
// RendererGpu가 찍은 capture readback이다(한 단계 대조). 인스턴스 경계·cube 면 경계 픽셀은 뺀다.
// 반사 capture 대조(30.3절 RS7b2)다. capture 위치 = 장면 B 카메라라 cube texel 방향(UE
// GetCubemapVector)을 view 투영으로 옮긴 픽셀의 색과 같아야 한다(Unlit 체커 — fully-rough와 무관,
// sky light 없음 → α 1, 미리 곱하기 그대로). 체커 사분면 경계·평면 가장자리는 view 픽셀 3×3과
// capture texel 반경 4(mip 0 GGX 번짐) 이웃이 균일한 곳만 본다. −X face(카메라 뒤 — 평면 없음)는
// 검정·α 1이다.
void CheckReflectionCapture(const char* label, const SceneRun& run) noexcept {
    Check(run.captureJob, "scene B captures its reflection capture in the capture frame");
    if (run.captureFaces.IsEmpty() || run.captureViewColor.IsEmpty() || run.captureSize == 0) {
        Check(false, "the reflection capture cube array and scene B view read back");
        return;
    }

    const uint32 size = run.captureSize;
    const uint16* faces = reinterpret_cast<const uint16*>(run.captureFaces.Data());
    const uint16* viewColor = reinterpret_cast<const uint16*>(run.captureViewColor.Data());
    const auto texel = [&](uint32 face, uint32 x, uint32 y, uint32 channel) noexcept {
        return static_cast<double>(
            Float16{faces[((usize{face} * size + y) * size + x) * 4 + channel]}.ToFloat());
    };
    const auto pixel = [&](int32 x, int32 y, uint32 channel) noexcept {
        return static_cast<double>(Float16{
            viewColor[(static_cast<usize>(y) * SceneSize + static_cast<usize>(x)) * 4 + channel]}
                                       .ToFloat());
    };
    const double preExposure = run.captureView.preExposure;
    uint32 compared = 0;
    uint32 mismatches = 0;
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const Vec2d scaled(2.0 * (x + 0.5) / size - 1.0, 2.0 * (y + 0.5) / size - 1.0);
            const Vec3d direction = render::CubemapVector(scaled, 0);
            const Vector4<double> clip = run.captureView.translatedWorldToClip.TransformVector4(
                Vector4<double>(direction.x, direction.y, direction.z, 1.0));
            if (!(clip.w > 0.0)) {
                continue;
            }

            const double ndcX = clip.x / clip.w;
            const double ndcY = clip.y / clip.w;
            const int32 px = static_cast<int32>(math::Floor((ndcX + 1.0) * 0.5 * SceneSize));
            const int32 py = static_cast<int32>(math::Floor((1.0 - ndcY) * 0.5 * SceneSize));
            if (px < 1 || py < 1 || px > static_cast<int32>(SceneSize) - 2 ||
                py > static_cast<int32>(SceneSize) - 2) {
                continue;
            }

            bool uniform = true;
            for (int32 dy = -1; dy <= 1 && uniform; ++dy) {
                for (int32 dx = -1; dx <= 1 && uniform; ++dx) {
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        uniform = uniform && math::Abs(pixel(px + dx, py + dy, channel) -
                                                       pixel(px, py, channel)) <=
                                                 ReflectionCaptureUniformTolerance;
                    }
                }
            }

            // capture 쪽은 반경 ReflectionCaptureFilterRadius texel 이웃이 균일한 곳만이다(UE mip
            // 0도 roughness ≈ 0.056의 GGX 필터라 경계에서 몇 texel까지 아주 약하게 번진다).
            constexpr int32 Radius = ReflectionCaptureFilterRadius;
            for (int32 dy = -Radius; dy <= Radius && uniform; ++dy) {
                for (int32 dx = -Radius; dx <= Radius && uniform; ++dx) {
                    const int32 nx = static_cast<int32>(x) + dx;
                    const int32 ny = static_cast<int32>(y) + dy;
                    if (nx < 0 || ny < 0 || nx >= static_cast<int32>(size) ||
                        ny >= static_cast<int32>(size)) {
                        uniform = false;
                        break;
                    }

                    for (uint32 channel = 0; channel < 3; ++channel) {
                        uniform = uniform && math::Abs(texel(0, static_cast<uint32>(nx),
                                                             static_cast<uint32>(ny), channel) -
                                                       texel(0, x, y, channel)) <=
                                                 ReflectionCaptureUniformTolerance;
                    }
                }
            }

            if (!uniform) {
                continue;
            }

            ++compared;
            bool same = math::Abs(texel(0, x, y, 3) - 1.0) <= ReflectionCaptureAbsoluteTolerance;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double expected = pixel(px, py, channel);
                const double actual = preExposure * texel(0, x, y, channel);
                same = same && math::Abs(actual - expected) <=
                                   ReflectionCaptureAbsoluteTolerance +
                                       ReflectionCaptureRelativeTolerance * math::Abs(expected);
            }

            if (!same && mismatches++ < 4) {
                printf(
                    "    %s reflection capture +X texel (%u, %u) = (%.5f, %.5f, %.5f, %.5f), view "
                    "pixel (%d, %d) = (%.5f, %.5f, %.5f)\n",
                    label, x, y, texel(0, x, y, 0), texel(0, x, y, 1), texel(0, x, y, 2),
                    texel(0, x, y, 3), px, py, pixel(px, py, 0), pixel(px, py, 1),
                    pixel(px, py, 2));
            }
        }
    }

    Check(compared >= static_cast<uint32>(ReflectionCaptureMinimumComparedRatio * size * size),
          "the reflection capture +X face is compared over a large region");
    Check(mismatches == 0, "the reflection capture +X face matches the scene B view by direction");
    bool behind = true;
    for (uint32 y = 0; y < size && behind; ++y) {
        for (uint32 x = 0; x < size && behind; ++x) {
            behind = texel(1, x, y, 0) == 0.0 && texel(1, x, y, 1) == 0.0 &&
                     texel(1, x, y, 2) == 0.0 && texel(1, x, y, 3) == 1.0;
        }
    }

    Check(behind, "the reflection capture -X face (behind the camera) is black with alpha one");
    // 네 capture는 배열을 1 → 2 → 3 → 5 cube로 키운다(30.3절 개정 212). 다섯째 slot(찍을 capture
    // 없음 — 키운 여유)은 검고 투명하다(0). 지우지 않으면 셰이딩 pass가 만들어지지 않은 층을 읽어
    // 그래프가 실패한다.
    Check(run.captureCubes == ReflectionCaptureTestCubes,
          "the cube array grows to five cubes for four captures (slot 0 is copied — compared "
          "above)");
    bool slackCleared = run.captureCubes == ReflectionCaptureTestCubes;
    const uint32 slackSlot = ReflectionCaptureTestCubes - 1;
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount && slackCleared; ++face) {
        const uint32 layer = slackSlot * render::ReflectionCaptureFaceCount + face;
        for (uint32 y = 0; y < size && slackCleared; ++y) {
            for (uint32 x = 0; x < size && slackCleared; ++x) {
                for (uint32 channel = 0; channel < 4 && slackCleared; ++channel) {
                    slackCleared = texel(layer, x, y, channel) == 0.0;
                }
            }
        }
    }

    Check(slackCleared, "the grown cube array's spare slot is cleared to transparent black");
}

// 장면 capture sky cube mip 0의 위·아래 반구 texel을 센다(30.3절 RS7b5c2). 셰이딩이 읽는 convolved
// cube라 mip 0도 GGX 필터(작은 cube에서 roughness 약 0.18)가 거친 mip 표본을 섞어 반구 사이로 조금
// 샌다 — 정확한 0·단색 대신 비율로 본다. reference가 있으면 위 반구에서 그와 뚜렷이 다른 texel을
// 센다.
struct SkyHemisphereCounts {
    uint32 upper = 0;
    double upperBrightest = 0.0;
    uint32 upperChanged = 0;
    uint32 lower = 0;
    uint32 lowerMismatch = 0;
    // 첫 어긋난 아래 반구 texel의 face·방향·색이다(실패 진단).
    uint32 sampleFace = 0;
    Vec3d sampleDirection;
    Vec3d sampleColor;
    bool sampled = false;
};

Vec3d SkyCubeTexel(const uint8* texels, uint32 size, uint32 face, uint32 x, uint32 y) noexcept {
    uint16 halves[4];
    platform::MemoryCopy(halves, texels + ((usize{face} * size + y) * size + x) * sizeof(halves),
                         sizeof(halves));
    return Vec3d(platform::PlatformMath::HalfToFloat(halves[0]),
                 platform::PlatformMath::HalfToFloat(halves[1]),
                 platform::PlatformMath::HalfToFloat(halves[2]));
}

double LargestChannel(const Vec3d& value) noexcept {
    return math::Max(math::Abs(value.x), math::Max(math::Abs(value.y), math::Abs(value.z)));
}

SkyHemisphereCounts CountSkyHemispheres(const uint8* texels, const uint8* reference, uint32 size,
                                        const Vec3d& lowerColor) noexcept {
    SkyHemisphereCounts counts;
    for (uint32 face = 0; face < render::CubeFaceCount; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const Vec2d scaledUv((x + 0.5) / size * 2.0 - 1.0, (y + 0.5) / size * 2.0 - 1.0);
                const Vec3d direction =
                    render::CubemapVector(scaledUv, face).TryNormalize().Value();
                const Vec3d color = SkyCubeTexel(texels, size, face, x, y);
                if (direction.z > SkySceneCaptureUpperZ) {
                    ++counts.upper;
                    counts.upperBrightest = math::Max(counts.upperBrightest, LargestChannel(color));
                    if (reference != nullptr) {
                        const Vec3d before = SkyCubeTexel(reference, size, face, x, y);
                        counts.upperChanged +=
                            LargestChannel(color - before) > SkySceneCaptureMeshChange ? 1u : 0u;
                    }
                } else if (direction.z < -SkySceneCaptureLowerZ) {
                    ++counts.lower;
                    const bool mismatch =
                        LargestChannel(color - lowerColor) >
                        SkySceneCaptureLowerTolerance * LargestChannel(lowerColor);
                    counts.lowerMismatch += mismatch ? 1u : 0u;
                    if (mismatch && !counts.sampled) {
                        counts.sampled = true;
                        counts.sampleFace = face;
                        counts.sampleDirection = direction;
                        counts.sampleColor = color;
                    }
                }
            }
        }
    }

    return counts;
}

void PrintSkyHemispheres(const char* what, const SkyHemisphereCounts& counts) noexcept {
    printf("    %s: upper %u (brightest %.5f, changed %u), lower %u (mismatch %u)", what,
           counts.upper, counts.upperBrightest, counts.upperChanged, counts.lower,
           counts.lowerMismatch);
    if (counts.sampled) {
        printf(", first face %u dir (%.3f, %.3f, %.3f) color (%.5f, %.5f, %.5f)", counts.sampleFace,
               counts.sampleDirection.x, counts.sampleDirection.y, counts.sampleDirection.z,
               counts.sampleColor.x, counts.sampleColor.y, counts.sampleColor.z);
    }

    printf("\n");
}

void CheckSkySceneCapture(const SceneRun& run) noexcept {
    // 기본 문턱(1500 m)은 장면 메시가 모두 near 안이라 찍히지 않는다: 위 반구는 하늘(대기 없음 —
    // 0에 필터가 섞은 아래 반구 몫만), 아래 반구는 단색(비율 1)이다. 메시가 찍혔다면 위 반구에
    // 직접광 받은 면(0.1 이상)이 있다.
    const Vec3d lowerColor = SceneESkyLight().lowerHemisphereColor;
    const bool ready = !run.skyLightCube.IsEmpty() && run.skyLightCubeSize != 0;
    Check(ready, "the scene E sky light scene capture reads back");
    if (!ready) {
        return;
    }

    const SkyHemisphereCounts counts =
        CountSkyHemispheres(run.skyLightCube.Data(), nullptr, run.skyLightCubeSize, lowerColor);
    const bool upperDark =
        counts.upper > 0 &&
        counts.upperBrightest < SkySceneCaptureLeakRatio * LargestChannel(lowerColor);
    Check(upperDark, "the sky light scene capture leaves out meshes inside the distance threshold");
    const bool lowerCovered = counts.lower > 0 && counts.lowerMismatch == 0;
    Check(lowerCovered, "the sky light scene capture covers the lower hemisphere with its color");
    if (!upperDark || !lowerCovered) {
        PrintSkyHemispheres("default threshold sky cube", counts);
    }

    // 줄인 문턱(20 cm)은 벽(400 cm)이 찍힌다: 같은 필터를 거친 기본 cube와 위 반구가 뚜렷이 다르다.
    const bool nearReady = run.skyNearViews && !run.skyNearCube.IsEmpty() &&
                           run.skyNearCubeSize == run.skyLightCubeSize;
    Check(nearReady, "the sky light recaptures with a smaller distance threshold");
    if (!nearReady) {
        return;
    }

    const SkyHemisphereCounts near = CountSkyHemispheres(
        run.skyNearCube.Data(), run.skyLightCube.Data(), run.skyNearCubeSize, lowerColor);
    const bool meshes =
        near.upper > 0 && near.upperChanged >= near.upper * SkySceneCaptureMinimumMeshRatio;
    Check(meshes, "the sky light scene capture contains meshes beyond the distance threshold");
    Check(near.lowerMismatch == 0, "the lower hemisphere stays covered when meshes are captured");
    if (!meshes || near.lowerMismatch != 0) {
        PrintSkyHemispheres("near threshold sky cube", near);
    }
}

void CheckSkyLight(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(SceneSize) * SceneSize;
    const bool ready = run.skyLightViews && run.skyLightLit.Size() == pixelCount * 8 &&
                       run.skyLightDeferredLit.Size() == pixelCount * 8 &&
                       run.litColor.Size() == pixelCount * 8 &&
                       run.deferredLitColor.Size() == pixelCount * 8 &&
                       !run.skyLightCube.IsEmpty() && !run.skyLightIrradiance.IsEmpty();
    Check(ready, "the sky light frame and its capture read back");
    if (!ready) {
        return;
    }

    Vec4d packed[render::SkyIrradianceElementCount];
    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
        float values[4];
        platform::MemoryCopy(values, run.skyLightIrradiance.Data() + index * sizeof(values),
                             sizeof(values));
        packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    Array<uint8> gf(allocator);
    if (!gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                      graphics::GetPixelFormatInfo(run.preintegratedGfFormat).blockBytes) ||
        !render::BuildPreintegratedGf(run.preintegratedGfFormat, gf.View())) {
        Check(false, "the PreintegratedGF table builds");
        return;
    }

    const render::RenderSkyLightDesc sky = SceneESkyLight();
    const Vec3d skyColor = sky.color;
    const double cubeMaxMip =
        static_cast<double>(render::SkyLightCubeMipCount(run.skyLightCubeSize) - 1);
    const render::RenderView& view = run.litView;
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const double frontSign = FrontSign();
    const double preExposure = view.preExposure;
    const Vec3d baseColor(LitBaseColor[0], LitBaseColor[1], LitBaseColor[2]);
    uint32 compared[2] = {};
    uint32 changed[2] = {};
    uint32 mismatches[2] = {};
    uint32 specularVisible[2] = {};
    Array<uint32> ids(allocator);
    Array<Vec3d> normals(allocator);
    Array<Vec3d> views(allocator);
    Array<Vec3d> positions(allocator);
    // 반사 capture(30.3절 RS7b3 — 셰이딩 순서, translated world)와 capture가 sky만의 값을 바꾼 픽셀
    // 수다.
    const bool capturesReady = run.sceneECaptureCount == 2 && !run.sceneECaptureArray.IsEmpty() &&
                               run.sceneECaptureCubes >= 2;
    Check(capturesReady, "the scene E reflection captures are shaded and read back");
    // 픽셀 위치(아래 광선 교점)는 카메라 상대(translated world)라 capture도 카메라 상대다.
    render::ReflectionCaptureShading captureShading[2];
    for (uint32 index = 0; capturesReady && index < 2; ++index) {
        captureShading[index] = render::MakeReflectionCaptureShading(
            run.sceneECaptures[index], run.sceneECaptureSlots[index], view.cameraLocation);
    }

    const double captureMaxMip =
        capturesReady ? static_cast<double>(render::SkyLightCubeMipCount(run.sceneECaptureSize) - 1)
                      : 0.0;
    uint32 captureVisible[2] = {};
    if (!ids.TryResize(pixelCount) || !normals.TryResize(pixelCount) ||
        !views.TryResize(pixelCount) || !positions.TryResize(pixelCount)) {
        Check(false, "the sky light CPU reference allocates");
        return;
    }

    for (int32 y = 0; y < SceneSize; ++y) {
        for (int32 x = 0; x < SceneSize; ++x) {
            const usize pixel = static_cast<usize>(y) * SceneSize + x;
            ids[pixel] = NoHit;
            const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
            const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
            const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
            const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w,
                                 nearClip.z / nearClip.w);
            const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w,
                                midClip.z / midClip.w);
            const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
            const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
            double bestT = 1e300;
            for (uint32 index = 0; index < SceneECount; ++index) {
                const Mat4d world = SceneE[index].localToWorld * toCameraRelative;
                const Mat4d inverse = world.TryInverse().Value();
                double u = 0.0;
                double v = 0.0;
                Vec3d localNormal;
                if (IntersectMesh(SceneE[index].shape, inverse.TransformPoint(origin),
                                  inverse.TransformVector(direction), false, frontSign, bestT, u, v,
                                  &localNormal)) {
                    ids[pixel] = index;
                    normals[pixel] = SceneE[index]
                                         .localToWorld.TransformVector(localNormal)
                                         .TryNormalize()
                                         .Value();
                }
            }

            views[pixel] = (direction * -1.0).TryNormalize().Value();
            positions[pixel] = origin + direction * bestT;
        }
    }

    // 반사 capture 합성(UE CompositeReflectionCapturesAndSkylightTWS — CPU 참조)과 capture가 값을
    // 눈에 띄게 바꿨는가다. 표본은 cube array readback의 CPU trilinear RGBA(면 경계·동점이면 valid
    // 거짓)다.
    const auto compositeOf = [&](const Vec3d& position, const Vec3d& reflection, double roughness,
                                 double startAlpha, const Vec3d& skyReflection,
                                 bool& valid) noexcept {
        if (!capturesReady) {
            return skyReflection * startAlpha;
        }

        const double mip = render::ReflectionCaptureMipFromRoughness(roughness, captureMaxMip);
        return render::CompositeReflectionCaptures(
            Span<const render::ReflectionCaptureShading>(captureShading, 2), position, reflection,
            startAlpha, skyReflection,
            [&](const render::ReflectionCaptureSampleRequest& request) noexcept {
                return SampleCubeArray(run.sceneECaptureArray.View(), run.sceneECaptureSize,
                                       run.sceneECaptureCubes * render::CubeFaceCount,
                                       request.arraySlot * render::CubeFaceCount,
                                       request.direction.NormalizedOr(reflection), mip, valid);
            });
    };
    const auto significant = [&](const Vec3d& composite, const Vec3d& skyOnly) noexcept {
        const Vec3d delta = composite - skyOnly;
        const double largest =
            math::Max(math::Abs(delta.x), math::Max(math::Abs(delta.y), math::Abs(delta.z)));
        return largest > ReflectionCaptureVisibleDelta;
    };

    for (int32 y = 1; y + 1 < SceneSize; ++y) {
        for (int32 x = 1; x + 1 < SceneSize; ++x) {
            const usize pixel = static_cast<usize>(y) * SceneSize + x;
            if (ids[pixel] == NoHit) {
                continue;
            }

            bool interior = true;
            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && ids[pixel + dy * SceneSize + dx] == ids[pixel];
                }
            }

            if (!interior) {
                continue;
            }

            for (uint32 path = 0; path < 2; ++path) {
                Vec3d normal = normals[pixel];
                double metallic = LitMetallic;
                double specular = LitSpecular;
                double roughness = LitRoughness;
                Vec3d base = baseColor;
                double ao = 1.0;
                if (path == 1) {
                    render::GBufferSurface encoded;
                    encoded.normal =
                        Vec3(static_cast<float>(normal.x), static_cast<float>(normal.y),
                             static_cast<float>(normal.z));
                    encoded.baseColor = Vec3(static_cast<float>(base.x), static_cast<float>(base.y),
                                             static_cast<float>(base.z));
                    encoded.metallic = static_cast<float>(metallic);
                    encoded.specular = static_cast<float>(specular);
                    encoded.roughness = static_cast<float>(roughness);
                    const render::GBufferSurface stored = render::DecodeGBuffer(
                        render::EncodeGBuffer(encoded, {DefaultLitBottomNormal}),
                        {DefaultLitBottomNormal});
                    normal = Vec3d(stored.normal.x, stored.normal.y, stored.normal.z);
                    base = Vec3d(stored.baseColor.x, stored.baseColor.y, stored.baseColor.z);
                    metallic = stored.metallic;
                    specular = stored.specular;
                    roughness = stored.roughness;
                    ao = stored.ambientOcclusion;
                }

                const Vec3d diffuseColor = base * (1.0 - metallic);
                const double dielectric = SkyLightDielectricF0Scale * specular;
                const Vec3d f0 =
                    Vec3d(dielectric, dielectric, dielectric) * (1.0 - metallic) + base * metallic;
                const Vec3d v = views[pixel];
                const double noV = math::Clamp(Dot(normal, v), 0.0, 1.0);
                Vec3d reflection = normal * (2.0 * Dot(v, normal)) - v;
                const Vec3d sh = render::SkyShDiffuse(packed, normal);
                Vec3d term;
                Vec3d specularTerm;
                bool valid = true;
                if (path == 0) {
                    const Vec3d cube = SampleSkyCube(
                        run.skyLightCube.View(), run.skyLightCubeSize, reflection,
                        render::ReflectionCaptureMipFromRoughness(roughness, cubeMaxMip), valid);
                    const Vec3d skyOnly = Multiply(cube, skyColor);
                    const Vec3d composite =
                        compositeOf(positions[pixel], reflection, roughness, 1.0, skyOnly, valid);
                    captureVisible[path] += significant(composite, skyOnly) ? 1u : 0u;
                    specularTerm =
                        Multiply(Multiply(composite, SkyEnvBrdfApprox(f0, roughness, noV)),
                                 SkyAoMultiBounce(f0, ao));
                    term = Multiply(Multiply(Multiply(sh, skyColor), diffuseColor),
                                    SkyAoMultiBounce(base, ao)) +
                           specularTerm;
                } else {
                    const double a = roughness * roughness;
                    reflection =
                        normal + (reflection - normal) * ((1.0 - a) * (math::Sqrt(1.0 - a) + a));
                    const Vec3d cube = SampleSkyCube(
                        run.skyLightCube.View(), run.skyLightCubeSize, reflection,
                        render::ReflectionCaptureMipFromRoughness(roughness, cubeMaxMip), valid);
                    const double occlusion = math::Clamp(
                        platform::PlatformMath::Pow(noV + ao, roughness * roughness) - 1.0 + ao,
                        0.0, 1.0);
                    const Vec3d skyOnly = Multiply(cube, skyColor) * occlusion;
                    const Vec3d composite = compositeOf(positions[pixel], reflection, roughness,
                                                        occlusion, Multiply(cube, skyColor), valid);
                    captureVisible[path] += significant(composite, skyOnly) ? 1u : 0u;
                    specularTerm =
                        Multiply(composite, SkyEnvBrdf(gf.View(), run.preintegratedGfFormat, f0,
                                                       roughness, noV));
                    term = Multiply(Multiply(sh, skyColor), diffuseColor) * ao + specularTerm;
                }

                if (!valid) {
                    continue;
                }

                const Array<uint8>& before = path == 0 ? run.litColor : run.deferredLitColor;
                const Array<uint8>& after = path == 0 ? run.skyLightLit : run.skyLightDeferredLit;
                bool same = true;
                bool visible = false;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    uint16 halves[2];
                    platform::MemoryCopy(&halves[0], before.Data() + (pixel * 4 + channel) * 2, 2);
                    platform::MemoryCopy(&halves[1], after.Data() + (pixel * 4 + channel) * 2, 2);
                    const double baseline = platform::PlatformMath::HalfToFloat(halves[0]);
                    const double actual = platform::PlatformMath::HalfToFloat(halves[1]);
                    const double skyValue =
                        channel == 0 ? term.x : (channel == 1 ? term.y : term.z);
                    const double expected = baseline + preExposure * skyValue;
                    same = same && math::Abs(actual - expected) <=
                                       SkyLightAbsoluteTolerance +
                                           SkyLightRelativeTolerance * math::Abs(expected);
                    visible =
                        visible || preExposure * skyValue > SkyLightVisibleFraction * baseline;
                }

                ++compared[path];
                changed[path] += visible ? 1u : 0u;
                const double specularLargest =
                    preExposure *
                    (specularTerm.x > specularTerm.y
                         ? (specularTerm.x > specularTerm.z ? specularTerm.x : specularTerm.z)
                         : (specularTerm.y > specularTerm.z ? specularTerm.y : specularTerm.z));
                specularVisible[path] +=
                    specularLargest > 2.0 * SkyLightAbsoluteTolerance ? 1u : 0u;
                if (!same) {
                    if (mismatches[path] < 3) {
                        uint16 halves[2];
                        platform::MemoryCopy(&halves[0], before.Data() + pixel * 8, 2);
                        platform::MemoryCopy(&halves[1], after.Data() + pixel * 8, 2);
                        printf("    %s sky light path %u pixel (%d, %d) differs from the CPU sky "
                               "term: red before %.5f after %.5f, CPU sky term (%.5f, %.5f, %.5f), "
                               "specular (%.5f, %.5f, %.5f), position (%.1f, %.1f, %.1f)\n",
                               label, path, x, y, platform::PlatformMath::HalfToFloat(halves[0]),
                               platform::PlatformMath::HalfToFloat(halves[1]), term.x, term.y,
                               term.z, specularTerm.x, specularTerm.y, specularTerm.z,
                               positions[pixel].x, positions[pixel].y, positions[pixel].z);
                    }

                    ++mismatches[path];
                }
            }
        }
    }

    for (uint32 path = 0; path < 2; ++path) {
        if (mismatches[path] != 0) {
            printf("    %s sky light path %u: %u of %u pixels differ\n", label, path,
                   mismatches[path], compared[path]);
        }

        Check(compared[path] > 0 && mismatches[path] == 0,
              path == 0 ? "Forward+ adds the sky light like the CPU (SH, EnvBRDFApprox)"
                        : "Deferred adds the sky light like the CPU (SH, off-specular, EnvBRDF)");
        Check(changed[path] >= compared[path] * SkyLightMinimumChangedRatio,
              "the sky light visibly lights the scene");
        Check(specularVisible[path] >= compared[path] * SkyLightMinimumSpecularRatio,
              "the sky light specular term is large enough to be checked");
        Check(captureVisible[path] >= compared[path] * ReflectionCaptureMinimumVisibleRatio,
              "the reflection captures visibly change the reflected light on both paths");
    }
}

// 장면 G 간접광 단독 대조(32.3절 (g))의 값이다: ClearCoat 위층 F0(UE 0.04)과 remap 상수(셰이더
// SkyLighting.rsh와 같다), 큐브마다 대조 픽셀 하한, TwoSidedFoliage 뒷면 SH 항·ClearCoat 위층 반사
// 항이 허용의 두 배를 넘어야 하는 픽셀 수 하한(공허한 통과 방지)이다.
constexpr double IndirectClearCoatF0 = 0.04;
constexpr double IndirectClearCoatMetalSpecular = 0.9;
constexpr double IndirectClearCoatAbsorptionFalloff = 0.85;
constexpr double IndirectClearCoatAbsorptionSquareBlend = -0.78;
constexpr double IndirectClearCoatRefractionRoughnessScale = 1.25;
constexpr uint32 IndirectMinimumCubePixels = 100;
// 장면 M 굴절 큐브에서 굴절이 뒤 색을 옮긴 픽셀 하한이다(32.13.4절 RS9d3b).
constexpr uint32 WaterRefractionMinimumPixels = 256;
// 장면 M Deferred sky 프레임에서 합성 반사(32.13절 RS9d3c)가 허용 오차보다 큰 픽셀 하한이다.
constexpr uint32 WaterCompositeMinimumPixels = 256;
constexpr uint32 IndirectMinimumVisiblePixels = 20;

// 간접광 CPU 항이다(셰이더 ForwardSkyLighting·DeferredSkyLighting과 같은 식 — 반사 capture 없음:
// 합성 = 시작 알파 × sky 반사). back·top은 TwoSidedFoliage 뒷면 SH 항과 ClearCoat 위층 반사 항,
// diffuse는 total의 확산 몫(셰이더 LightingSplit diffuse — 산란 휘도의 sky 몫)이다.
struct IndirectTerms {
    Vec3d total;
    Vec3d diffuse;
    Vec3d back;
    Vec3d top;
    bool valid = true;
};

IndirectTerms ShadingModelIndirectTerm(const ShadingModelSceneReadback& run,
                                       const Vec4d (&packed)[render::SkyIrradianceElementCount],
                                       Span<const uint8> gf, const ReferenceSurface& surface,
                                       const Vec3d& normal, const Vec3d& v, double gbufferAo,
                                       bool deferred,
                                       const Vec4d& ssr = Vec4d(0.0, 0.0, 0.0, 0.0)) noexcept {
    IndirectTerms terms;
    // Hair(32.11절 RS9c — 셰이더 SkyLighting Hair 갈래): sky 확산 색은 EvaluateEnvHair, SH 조회
    // 방향은 그 가상 반사 방향이고 반사는 없다. Deferred 확산은 min(GBuffer AO, 화면 AO 1)이다.
    if (surface.shadingModel == ShadingModel::Hair) {
        Vec3d lookup;
        const Vec3d hairColor = ReferenceHairEnvDiffuseColor(surface, v, normal, lookup);
        const double hairScale = deferred ? math::Min(gbufferAo, 1.0) : 1.0;
        terms.diffuse =
            Multiply(Multiply(render::SkyShDiffuse(packed, lookup), run.skyColor), hairColor) *
            hairScale;
        terms.total = terms.diffuse;
        return terms;
    }

    const double cubeMaxMip =
        static_cast<double>(render::SkyLightCubeMipCount(run.skyCubeSize) - 1);
    const double metallic = math::Clamp(surface.metallic, 0.0, 1.0);
    const double specular = math::Clamp(surface.specular, 0.0, 1.0);
    const double roughness = math::Clamp(surface.roughness, 0.0, 1.0);
    const double noV = math::Clamp(Dot(normal, v), 0.0, 1.0);
    const bool clearCoat = surface.shadingModel == ShadingModel::ClearCoat;
    // 확산·반사 색(셰이더 SkyLightingSurfaceColors — ClearCoat는 UE
    // RemapClearCoatDiffuseAndSpecularColor).
    Vec3d diffuseColor = surface.baseColor * (1.0 - metallic);
    const double dielectric = SkyLightDielectricF0Scale * specular;
    Vec3d specularColor =
        Vec3d(dielectric, dielectric, dielectric) * (1.0 - metallic) + surface.baseColor * metallic;
    if (clearCoat) {
        const double coat = surface.customData0;
        const double refractionScale =
            ((noV * 0.5 + 0.5) * noV - 1.0) *
                math::Clamp(IndirectClearCoatRefractionRoughnessScale -
                                IndirectClearCoatRefractionRoughnessScale * roughness,
                            0.0, 1.0) +
            1.0;
        const Vec3d absorptionColor = surface.baseColor * (1.0 / IndirectClearCoatMetalSpecular);
        const auto absorb = [&](double c) noexcept {
            return c * ((noV - 1.0) * IndirectClearCoatAbsorptionFalloff *
                            (1.0 - (c + (c * c - c) * IndirectClearCoatAbsorptionSquareBlend)) +
                        1.0);
        };
        const Vec3d absorption(absorb(absorptionColor.x), absorb(absorptionColor.y),
                               absorb(absorptionColor.z));
        const double fresnelWeight = platform::PlatformMath::Pow(1.0 - noV, 5.0);
        const double fresnel = fresnelWeight + (1.0 - fresnelWeight) * IndirectClearCoatF0;
        const double attenuation = 1.0 + (1.0 - fresnel - 1.0) * coat;
        const Vec3d attenuated = surface.baseColor * attenuation;
        const Vec3d refracted = absorption * (IndirectClearCoatMetalSpecular * refractionScale);
        const Vec3d base = attenuated + (refracted - attenuated) * (metallic * coat);
        diffuseColor = base - base * metallic;
        const double remapped = specular + (refractionScale - specular) * coat;
        const double remappedF0 = SkyLightDielectricF0Scale * remapped;
        specularColor =
            Vec3d(remappedF0, remappedF0, remappedF0) * (1.0 - metallic) + base * metallic;
    }

    // 산란 켬 Deferred view의 profile 픽셀은 F0 뒤 base color 1이다(32.6.13절 RS9b2b — 호출자가
    // GBuffer 모델이 profile일 때만 켠다).
    if (surface.subsurfaceScatterAlbedo &&
        surface.shadingModel == ShadingModel::SubsurfaceProfile) {
        diffuseColor = Vec3d(1.0, 1.0, 1.0) * (1.0 - metallic);
    }

    // 모델별 확산 색 덧셈(셰이더 SkyLightingIndirectDiffuseColor)과 TwoSidedFoliage 뒷면 SH다.
    if (surface.shadingModel == ShadingModel::Subsurface) {
        diffuseColor = diffuseColor + surface.subsurfaceColor;
    } else if (surface.shadingModel == ShadingModel::Cloth) {
        diffuseColor = diffuseColor + surface.subsurfaceColor * surface.customData0;
    }

    if (surface.shadingModel == ShadingModel::TwoSidedFoliage) {
        terms.back = Multiply(Multiply(render::SkyShDiffuse(packed, normal * -1.0), run.skyColor),
                              surface.subsurfaceColor);
    }

    // ClearCoat 아래 법선(32.4절 RS9a2 — 설정이 켜진 ClearCoat)이 SH 확산 방향과 바닥층 반사 방향을
    // 정한다(셰이더 SkyLightingBottomNormal). 위층 반사·NoV·specular occlusion은 위 법선이다.
    const bool bottomNormal = clearCoat && surface.clearCoatBottomNormalEnabled;
    const Vec3d bottomDirection = bottomNormal ? surface.clearCoatBottomNormal : normal;
    const Vec3d sh = render::SkyShDiffuse(packed, bottomDirection);
    // 재질 AO는 1이다(AOMultiBounce(·, 1) = 1). Deferred 확산은 min(GBuffer AO, 화면 AO 1)이다.
    const double diffuseScale = deferred ? math::Min(gbufferAo, 1.0) : 1.0;
    const Vec3d diffuse =
        (Multiply(Multiply(sh, run.skyColor), diffuseColor) + terms.back) * diffuseScale;
    const Vec3d mirror = normal * (2.0 * Dot(v, normal)) - v;
    const Vec3d bottomMirror = bottomDirection * (2.0 * Dot(v, bottomDirection)) - v;
    const auto sample = [&](const Vec3d& direction, double sampleRoughness) noexcept {
        return Multiply(
            SampleSkyCube(run.skyCube.View(), run.skyCubeSize, direction,
                          render::ReflectionCaptureMipFromRoughness(sampleRoughness, cubeMaxMip),
                          terms.valid),
            run.skyColor);
    };
    // 바닥층 반사 방향이다: Forward+ 두 층은 아래 법선의 거울 방향(꺼졌으면 위 법선과 같다),
    // Deferred는 off-specular 방향이고 아래 법선이 켜지면 그 거울 방향(off-specular 없음)이다.
    Vec3d reflection = clearCoat ? bottomMirror : mirror;
    double occlusion = 1.0;
    if (deferred) {
        const double a = roughness * roughness;
        reflection = bottomNormal
                         ? bottomMirror
                         : normal + (mirror - normal) * ((1.0 - a) * (math::Sqrt(1.0 - a) + a));
        occlusion = math::Clamp(
            platform::PlatformMath::Pow(noV + gbufferAo, roughness * roughness) - 1.0 + gbufferAo,
            0.0, 1.0);
    }

    // screen-space 반사(34.2절 RS10b — Deferred만, ssr rgb는 preExposure 곱·a는 맞음 비율)가 위,
    // capture·sky가 (1 − a) 아래다. ClearCoat 바닥층은 SSR × (1 − coat), 시작 알파는 (1 − a)와 1을
    // coat로 섞는다(셰이더 DeferredSkyLightingSurface, UE CompositeReflections). Forward+
    // SSR(34.2절 RS10d — 셰이더 ForwardSkyLightingSurface)은 rgb가 이미 preExposure를 뺀 값이고
    // 바닥층에만 (1 − a) 위로 더한다(coat로 섞지 않는다, 윗층에는 없다).
    const Vec3d ssrColor = deferred ? Vec3d(ssr.x, ssr.y, ssr.z) * (1.0 / run.view.preExposure)
                                    : Vec3d(ssr.x, ssr.y, ssr.z);
    const double ssrHit = ssr.w;
    const double bottomCoat = clearCoat && deferred ? surface.customData0 : 0.0;
    const double bottomStart = ((1.0 - ssrHit) + ssrHit * bottomCoat) * occlusion;
    const Vec3d bottom =
        ssrColor * (1.0 - bottomCoat) + sample(reflection, roughness) * bottomStart;
    const auto scaleBias = [&](double sampleRoughness, double& a, double& b) noexcept {
        if (deferred) {
            SkyEnvBrdfScaleBias(gf, run.preintegratedGfFormat, sampleRoughness, noV, a, b);
        } else {
            SkyEnvBrdfApproxScaleBias(sampleRoughness, noV, a, b);
        }
    };
    double a = 0.0;
    double b = 0.0;
    scaleBias(roughness, a, b);
    const double f90 = math::Clamp(SkyLightF90Scale * specularColor.y, 0.0, 1.0);
    Vec3d specularTerm;
    if (clearCoat) {
        const double coat = surface.customData0;
        const double coatRoughness = surface.customData1;
        double coatA = 0.0;
        double coatB = 0.0;
        scaleBias(coatRoughness, coatA, coatB);
        const double coatF90 = math::Clamp(SkyLightF90Scale * IndirectClearCoatF0, 0.0, 1.0);
        const double fresnel = (IndirectClearCoatF0 * coatA + coatF90 * coatB) * coat;
        terms.top = deferred ? ssrColor * fresnel + sample(mirror, coatRoughness) *
                                                        (fresnel * (1.0 - ssrHit) * occlusion)
                             : sample(mirror, coatRoughness) * (fresnel * occlusion);
        const double bottomF90 = f90 * (1.0 - coat);
        specularTerm =
            Multiply(bottom, specularColor * a + Vec3d(bottomF90, bottomF90, bottomF90) * b) *
                (1.0 - fresnel) +
            terms.top;
    } else {
        specularTerm = Multiply(bottom, specularColor * a + Vec3d(f90, f90, f90) * b);
    }

    terms.diffuse = diffuse;
    terms.total = diffuse + specularTerm;
    return terms;
}

// 장면 G 간접광 단독 대조(32.3절 (g)): 광원 없이 sky light만 둔 프레임에서 두 경로 색이 CPU sky
// 항과 같다(모델별 확산 색, TwoSidedFoliage 뒷면 SH, ClearCoat 색 remap과 두 층). Forward+는
// 머티리얼 표면, Deferred는 읽은 GBuffer A·B·C·D를 해독한 표면이다. 반사 capture는 두지 않는다 —
// 합성은 모델과 무관한 같은 함수이고 30.3절 RS7b3 대조가 본다.
// 장면 M(32.13절 RS9d3a)의 물 픽셀 대조다: 직접광 프레임(sky 없음)과 sky 프레임(광원 없음)의 두
// view에서 물 pass 결과 = (확산 × coverage + 직접 반사 + 부피 조명) × preExposure(Forward+는 sky
// 반사도 — Deferred 반사는 합성 pass 몫, RS9d3c)이다. 뒤 장면은 배경만 그린 실행의 같은 픽셀(내부
// 픽셀이라 bilateral 무게 1)이다.
void CheckWaterScene(const char* label, const ShadingModelSceneReadback& backdrop,
                     const ShadingModelSceneReadback& run, Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready =
        run.present && backdrop.present && run.pixels.Size() == pixelCount &&
        backdrop.pixels.Size() == pixelCount && run.directForward.Size() == colorBytes &&
        run.directDeferred.Size() == colorBytes && backdrop.directForward.Size() == colorBytes &&
        backdrop.directDeferred.Size() == colorBytes && run.indirectForward.Size() == colorBytes &&
        run.indirectDeferred.Size() == colorBytes &&
        backdrop.indirectForward.Size() == colorBytes &&
        backdrop.indirectDeferred.Size() == colorBytes &&
        run.skyIrradiance.Size() == render::SkyIrradianceElementCount * 4 * sizeof(float);
    Check(ready, "scene M frames read back");
    if (!ready) {
        return;
    }

    Vec4d packed[render::SkyIrradianceElementCount];
    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
        float values[4];
        platform::MemoryCopy(values, run.skyIrradiance.Data() + index * sizeof(values),
                             sizeof(values));
        packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    Array<uint8> gf(allocator);
    if (!gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                      graphics::GetPixelFormatInfo(run.preintegratedGfFormat).blockBytes) ||
        !render::BuildPreintegratedGf(run.preintegratedGfFormat, gf.View())) {
        Check(false, "the PreintegratedGF table builds");
        return;
    }

    // 주 directional 광원(forward 목록 첫 directional)이다.
    const render::RenderLightDesc* sun = nullptr;
    for (uint32 light = 0; light < ShadingModelLightCount && sun == nullptr; ++light) {
        if (run.lights[light].kind == render::RenderLightKind::Directional) {
            sun = &run.lights[light];
        }
    }

    const double preExposure = run.view.preExposure;
    uint32 compared[2] = {};
    uint32 mismatches[2][2] = {};
    uint32 behindVisible = 0;
    uint32 refractionVisible = 0;
    uint32 compositeVisible = 0;
    const int32 width = run.size.x;
    const int32 height = run.size.y;
    const auto viewDepthOf = [&](const Vec3d& position) noexcept {
        return run.view.translatedWorldToView.TransformPoint(position - run.view.cameraLocation).z;
    };
    for (int32 y = 1; y + 1 < run.size.y; ++y) {
        for (int32 x = 1; x + 1 < run.size.x; ++x) {
            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const ShadingModelPixel& behindPixel = backdrop.pixels[index];
            bool interior =
                pixel.id != ShadingModelSceneMiss && behindPixel.id != ShadingModelSceneMiss;
            for (int32 dy = -1; dy <= 1 && interior; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    const usize neighbor = index + dy * run.size.x + dx;
                    interior = interior && run.pixels[neighbor].id == pixel.id &&
                               backdrop.pixels[neighbor].id == behindPixel.id;
                }
            }

            const uint32 cube = pixel.id / 8;
            if (!interior || cube < WaterCubeBackdropCount || cube >= WaterCubeCount) {
                continue;
            }

            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            const Vec3d translated = pixel.position - run.view.cameraLocation;
            WaterVolumeExpectedInputs water;
            water.normal = pixel.normal;
            water.toCamera = pixel.toCamera;
            water.waterZ = translated.z;
            water.waterDepth = viewDepthOf(pixel.position);
            const double pixelBehindDepth = viewDepthOf(behindPixel.position);
            // 뒤 표본(셰이더 WaterSampleBehind): 버퍼 UV의 bilinear 2×2, 굴절 큐브는 굴절 offset
            // 자리 (UE ComputeBufferUVDistortion·PostProcessUVDistortion — 배경이 멀어 깊이
            // 가중·두께 감쇠는 1, 2×2가 모두 배경이고 bilateral 무게도 1인 픽셀만 대조한다)다.
            double sampleX = static_cast<double>(x) + 0.5;
            double sampleY = static_cast<double>(y) + 0.5;
            if (cube == WaterCubeRefract) {
                const Vec3d viewNormal =
                    run.view.translatedWorldToView.TransformVector(pixel.normal)
                        .TryNormalize()
                        .Value();
                const double invTanHalfFov = run.view.viewToClip.At(0, 0);
                const double ratio = static_cast<double>(width) / height;
                const double fudge = 0.00023;
                const double scaleBias = 4.0;
                const double thickness =
                    math::Clamp((pixelBehindDepth - water.waterDepth) / 30.0, 0.0, 1.0);
                const double weight = math::Clamp(pixelBehindDepth - water.waterDepth, 0.0, 1.0) *
                                      scaleBias * thickness;
                const double offsetU = viewNormal.x * (WaterCubeRefractionIor - 1.0) * width *
                                       fudge * invTanHalfFov * weight;
                const double offsetV = viewNormal.y * (WaterCubeRefractionIor - 1.0) * height *
                                       -fudge * ratio * invTanHalfFov * weight;
                sampleX = math::Clamp(sampleX + offsetU * width, 0.55, width - 0.55);
                sampleY = math::Clamp(sampleY + offsetV * height, 0.55, height - 0.55);
            }

            const double positionX = sampleX - 0.5;
            const double positionY = sampleY - 0.5;
            const int32 baseX = static_cast<int32>(math::Floor(positionX));
            const int32 baseY = static_cast<int32>(math::Floor(positionY));
            const double fx = positionX - baseX;
            const double fy = positionY - baseY;
            const double bilinear[4] = {(1.0 - fx) * (1.0 - fy), fx * (1.0 - fy), (1.0 - fx) * fy,
                                        fx * fy};
            usize texels[4] = {};
            bool footprint = baseX >= 0 && baseY >= 0 && baseX + 1 < width && baseY + 1 < height;
            for (uint32 corner = 0; corner < 4 && footprint; ++corner) {
                texels[corner] =
                    static_cast<usize>(baseY + static_cast<int32>(corner / 2)) * width +
                    static_cast<usize>(baseX + static_cast<int32>(corner % 2));
                const uint32 behindId = backdrop.pixels[texels[corner]].id;
                footprint =
                    behindId != ShadingModelSceneMiss && behindId / 8 < WaterCubeBackdropCount;
            }

            if (!footprint) {
                continue;
            }

            water.behindDepth = 0.0;
            for (uint32 corner = 0; corner < 4; ++corner) {
                water.behindDepth +=
                    viewDepthOf(backdrop.pixels[texels[corner]].position) * bilinear[corner];
            }

            const auto behindColorOf = [&](const Array<uint8>& colors) noexcept {
                Vec3d color;
                for (uint32 corner = 0; corner < 4; ++corner) {
                    color = color + ShadingModelColorAt(colors, texels[corner]) * bilinear[corner];
                }

                return color;
            };
            water.preExposure = preExposure;
            const double f0 = 0.08 * surface.specular;
            const double noV = math::Max(0.0, Dot(pixel.normal, pixel.toCamera));
            water.envBrdf = SkyEnvBrdf(gf.View(), run.preintegratedGfFormat, Vec3d(f0, f0, f0),
                                       surface.roughness, noV);
            ++compared[cube - WaterCubeBackdropCount];
            for (uint32 frame = 0; frame < 2; ++frame) {
                Vec3d diffuse;
                Vec3d specular;
                Vec3d skySpecular;
                water.sunIlluminance = Vec3d();
                water.ambientIlluminance = Vec3d();
                if (frame == 0) {
                    ReferenceLightingInputs inputs;
                    for (uint32 light = 0; light < ShadingModelLightCount; ++light) {
                        const ReferenceLightSplit split = ReferenceLightContributionSplit(
                            surface, pixel.position, pixel.normal, pixel.toCamera,
                            run.lights[light], ReferenceLightShadow{}, inputs);
                        diffuse = diffuse + split.diffuse;
                        specular = specular + split.specular;
                    }

                    if (sun != nullptr) {
                        water.sunIlluminance = sun->color;
                        water.sunDirection = sun->direction;
                    }
                } else {
                    const IndirectTerms terms = ShadingModelIndirectTerm(
                        run, packed, gf.View(), surface, pixel.normal, pixel.toCamera, 1.0, false);
                    diffuse = terms.diffuse;
                    skySpecular = terms.total - terms.diffuse;
                    water.ambientIlluminance =
                        Multiply(render::SkyShDiffuse(packed, pixel.normal), run.skyColor) *
                        math::Pi<double>;
                }

                const Array<uint8>& forwardColor =
                    frame == 0 ? run.directForward : run.indirectForward;
                const Array<uint8>& deferredColor =
                    frame == 0 ? run.directDeferred : run.indirectDeferred;
                const Array<uint8>& forwardBehind =
                    frame == 0 ? backdrop.directForward : backdrop.indirectForward;
                const Array<uint8>& deferredBehind =
                    frame == 0 ? backdrop.directDeferred : backdrop.indirectDeferred;
                for (uint32 path = 0; path < 2; ++path) {
                    water.behindColor = behindColorOf(path == 0 ? forwardBehind : deferredBehind);
                    if (frame == 0 && path == 0 && LargestChannel(water.behindColor) > 0.05) {
                        ++behindVisible;
                    }

                    // 굴절이 뒤 색을 바꿨는가(픽셀 자리 색과 차이 — 굴절 큐브)다.
                    if (frame == 0 && path == 0 && cube == WaterCubeRefract) {
                        const Vec3d straight = ShadingModelColorAt(forwardBehind, index);
                        refractionVisible +=
                            LargestChannel(Vec3d(math::Abs(straight.x - water.behindColor.x),
                                                 math::Abs(straight.y - water.behindColor.y),
                                                 math::Abs(straight.z - water.behindColor.z))) >
                                    0.01
                                ? 1u
                                : 0u;
                    }

                    // Deferred sky 프레임은 합성 pass(32.13절 RS9d3c)가 반사 × EnvBRDF × 물가
                    // 페이드를 더한다: 해독 GBuffer 표면(있으면 — 양자화 값)의 Deferred 반사
                    // 몫이다.
                    Vec3d composite;
                    if (path == 1 && frame == 1) {
                        ReferenceSurface shaded = surface;
                        Vec3d shadedNormal = pixel.normal;
                        if (run.indirectGbufferA.Size() == pixelCount * 4) {
                            render::GBufferTexels texels;
                            platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + index * 4,
                                                 4);
                            platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + index * 4,
                                                 4);
                            platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + index * 4,
                                                 4);
                            const render::GBufferSurface stored = render::DecodeGBuffer(texels, {});
                            shadedNormal = Vec3d(stored.normal.x, stored.normal.y, stored.normal.z);
                            shaded.baseColor =
                                Vec3d(stored.baseColor.x, stored.baseColor.y, stored.baseColor.z);
                            shaded.metallic = stored.metallic;
                            shaded.specular = stored.specular;
                            shaded.roughness = stored.roughness;
                        }

                        const IndirectTerms reflectionTerms =
                            ShadingModelIndirectTerm(run, packed, gf.View(), shaded, shadedNormal,
                                                     pixel.toCamera, 1.0, true);
                        const double shore =
                            math::Clamp((pixelBehindDepth - water.waterDepth) * 0.02, 0.0, 1.0);
                        composite = (reflectionTerms.total - reflectionTerms.diffuse) * shore;
                        compositeVisible +=
                            LargestChannel(composite * preExposure) > SkyLightAbsoluteTolerance
                                ? 1u
                                : 0u;
                    }

                    const Vec3d lit = diffuse * WaterCubeCoverage + specular +
                                      ExpectedWaterVolume(water) +
                                      (path == 0 ? skySpecular : composite);
                    const Vec3d want = lit * preExposure;
                    const Vec3d actual =
                        ShadingModelColorAt(path == 0 ? forwardColor : deferredColor, index);
                    bool same = true;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        const double absolute =
                            frame == 0 ? 2.0 / 255.0 : SkyLightAbsoluteTolerance;
                        const double relative = frame == 0 ? 0.02 : SkyLightRelativeTolerance;
                        same = same && math::Abs(actual[channel] - want[channel]) <=
                                           absolute + relative * math::Abs(want[channel]);
                    }

                    if (!same && mismatches[frame][path]++ < 3) {
                        printf("    %s scene M %s %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU "
                               "(%.5f, %.5f, %.5f)\n",
                               label, frame == 0 ? "direct" : "sky",
                               path == 0 ? "Forward+" : "Deferred", x, y, cube, actual.x, actual.y,
                               actual.z, want.x, want.y, want.z);
                    }
                }
            }
        }
    }

    printf("    %s scene M: compared %u %u, background %u, refraction moved %u, composite %u, "
           "direct mismatches %u/%u, sky mismatches %u/%u\n",
           label, compared[0], compared[1], behindVisible, refractionVisible, compositeVisible,
           mismatches[0][0], mismatches[0][1], mismatches[1][0], mismatches[1][1]);
    Check(refractionVisible >= WaterRefractionMinimumPixels,
          "scene M refraction moves the background behind the refracting water cube");
    Check(compositeVisible >= WaterCompositeMinimumPixels,
          "scene M deferred water composite adds a visible reflection");
    Check(compared[0] >= IndirectMinimumCubePixels && compared[1] >= IndirectMinimumCubePixels &&
              behindVisible >= IndirectMinimumCubePixels,
          "scene M compares both water cubes over a lit background");
    Check(mismatches[0][0] == 0 && mismatches[0][1] == 0,
          "scene M water direct lighting matches the CPU water volume reference");
    Check(mismatches[1][0] == 0 && mismatches[1][1] == 0,
          "scene M water sky lighting matches the CPU water volume reference");
}

// 장면 L(32.12절 RS9d2)의 sky 프레임 대조다: ThinTranslucent 픽셀이 CPU Add(sky 확산·반사 따로 —
// forward 식) + Mul × 배경 sky 프레임 색과 같다(두 view 모두 투명은 forward 조명).
void CheckThinTranslucentIndirect(const char* label, const ShadingModelSceneReadback& backdrop,
                                  const ShadingModelSceneReadback& run,
                                  Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const bool ready =
        run.present && backdrop.present && run.pixels.Size() == pixelCount &&
        run.indirectForward.Size() == pixelCount * 8 &&
        run.indirectDeferred.Size() == pixelCount * 8 &&
        backdrop.indirectForward.Size() == pixelCount * 8 &&
        backdrop.indirectDeferred.Size() == pixelCount * 8 &&
        run.skyIrradiance.Size() == render::SkyIrradianceElementCount * 4 * sizeof(float);
    Check(ready, "scene L sky frames read back");
    if (!ready) {
        return;
    }

    Vec4d packed[render::SkyIrradianceElementCount];
    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
        float values[4];
        platform::MemoryCopy(values, run.skyIrradiance.Data() + index * sizeof(values),
                             sizeof(values));
        packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    Array<uint8> gf(allocator);
    if (!gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                      graphics::GetPixelFormatInfo(run.preintegratedGfFormat).blockBytes) ||
        !render::BuildPreintegratedGf(run.preintegratedGfFormat, gf.View())) {
        Check(false, "the PreintegratedGF table builds");
        return;
    }

    const double preExposure = run.view.preExposure;
    uint32 compared = 0;
    uint32 mismatches[2] = {};
    for (int32 y = 1; y + 1 < run.size.y; ++y) {
        for (int32 x = 1; x + 1 < run.size.x; ++x) {
            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            bool interior = pixel.id != ShadingModelSceneMiss;
            for (int32 dy = -1; dy <= 1 && interior; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && run.pixels[index + dy * run.size.x + dx].id == pixel.id;
                }
            }

            const uint32 cube = pixel.id / 8;
            if (!interior || cube < ThinCubeBackdropCount || cube >= ThinCubeCount) {
                continue;
            }

            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            const IndirectTerms terms = ShadingModelIndirectTerm(
                run, packed, gf.View(), surface, pixel.normal, pixel.toCamera, 1.0, false);
            if (!terms.valid) {
                continue;
            }

            ++compared;
            const ThinTranslucentExpected expected = ExpectedThinTranslucent(
                surface, pixel.normal, pixel.toCamera, terms.diffuse * preExposure,
                (terms.total - terms.diffuse) * preExposure);
            const Array<uint8>* results[2] = {&run.indirectForward, &run.indirectDeferred};
            const Array<uint8>* backgrounds[2] = {&backdrop.indirectForward,
                                                  &backdrop.indirectDeferred};
            for (uint32 path = 0; path < 2; ++path) {
                const Vec3d background = ShadingModelColorAt(*backgrounds[path], index);
                const Vec3d actual = ShadingModelColorAt(*results[path], index);
                const Vec3d want = ThinTranslucentResult(expected, background);
                bool same = true;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    same = same && math::Abs(actual[channel] - want[channel]) <=
                                       SkyLightAbsoluteTolerance +
                                           SkyLightRelativeTolerance * math::Abs(want[channel]);
                }

                if (!same && mismatches[path]++ < 3) {
                    printf(
                        "    %s scene L sky %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                        "%.5f, %.5f)\n",
                        label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual.x, actual.y,
                        actual.z, want.x, want.y, want.z);
                }
            }
        }
    }

    printf("    %s scene L sky: compared %u, mismatches %u/%u\n", label, compared, mismatches[0],
           mismatches[1]);
    Check(compared >= 2 * IndirectMinimumCubePixels,
          "scene L sky frame compares the ThinTranslucent "
          "cubes");
    Check(mismatches[0] == 0 && mismatches[1] == 0,
          "scene L ThinTranslucent sky lighting matches the CPU add and transmittance");
}

// 장면 R 반사 합성 대조(34.4절 RS10b2)에서 SSR이 합성 색을 허용 두 배보다 바꾼 픽셀 하한이다.
constexpr uint32 SsrCompositeMinimumPixels = 128;

// 장면 R 반사 합성 대조(34.4절 RS10b2)다: 간접광 프레임(광원 없음, sky light)의 Deferred 장면 색이
// 읽은 GBuffer 표면의 CPU sky 항(ShadingModelIndirectTerm)에 같은 프레임의 GPU SSR readback을
// 합성한 값(SSR 위 → sky (1 − a) 아래, specular occlusion은 아래에만)과 같다. 끈 판은 SSR 0이다.
// Unlit 큐브·벽은 반사 pass가 건너뛴다.
void CheckScreenSpaceReflectionComposite(const char* label, const ShadingModelSceneReadback& on,
                                         const ShadingModelSceneReadback& off,
                                         Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(on.size.x) * on.size.y;
    const auto runReady = [&](const ShadingModelSceneReadback& run) noexcept {
        return run.present && run.size == on.size && run.pixels.Size() == pixelCount &&
               run.indirectDeferred.Size() == pixelCount * 8 &&
               run.indirectGbufferA.Size() == pixelCount * 4 &&
               run.indirectGbufferB.Size() == pixelCount * 4 &&
               run.indirectGbufferC.Size() == pixelCount * 4 && !run.skyCube.IsEmpty() &&
               run.skyIrradiance.Size() == render::SkyIrradianceElementCount * 4 * sizeof(float);
    };
    // 반사 합성 입력은 시간 필터 판이면 필터 출력, 아니면 SSR이다(34.2절 RS10c).
    const Array<uint8>& ssrInput = on.ssrTemporalView ? on.ssrTemporal : on.ssr;
    const bool ready = runReady(on) && runReady(off) && ssrInput.Size() == pixelCount * 8;
    Check(ready, "scene R indirect frame, its GBuffer, SSR and the sky capture read back");
    if (!ready) {
        return;
    }

    Array<uint8> gf(allocator);
    if (!gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                      graphics::GetPixelFormatInfo(on.preintegratedGfFormat).blockBytes) ||
        !render::BuildPreintegratedGf(on.preintegratedGfFormat, gf.View())) {
        Check(false, "the PreintegratedGF table builds");
        return;
    }

    uint32 compared[2] = {};
    uint32 mismatches[2] = {};
    uint32 ssrVisible = 0;
    const ShadingModelSceneReadback* runs[2] = {&off, &on};
    for (uint32 which = 0; which < 2; ++which) {
        const ShadingModelSceneReadback& run = *runs[which];
        Vec4d packed[render::SkyIrradianceElementCount];
        for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
            float values[4];
            platform::MemoryCopy(values, run.skyIrradiance.Data() + index * sizeof(values),
                                 sizeof(values));
            packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
        }

        const double preExposure = run.view.preExposure;
        const int32 width = run.size.x;
        for (int32 y = 1; y + 1 < run.size.y; ++y) {
            for (int32 x = 1; x + 1 < width; ++x) {
                const usize index = static_cast<usize>(y) * width + x;
                const ShadingModelPixel& pixel = run.pixels[index];
                if (pixel.id == ShadingModelSceneMiss) {
                    continue;
                }

                bool interior = true;
                for (int32 dy = -1; dy <= 1; ++dy) {
                    for (int32 dx = -1; dx <= 1; ++dx) {
                        interior = interior && run.pixels[index + dy * width + dx].id == pixel.id;
                    }
                }

                const uint32 instance = pixel.id / 8;
                if (!interior || instance >= ScreenSpaceReflectionInstanceCount) {
                    continue;
                }

                const TestMaterial material = ScreenSpaceReflectionInstances[instance].material;
                if (material == TestMaterial::UnlitConstant) {
                    continue;
                }

                render::GBufferTexels texels;
                platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + index * 4, 4);
                platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + index * 4, 4);
                platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + index * 4, 4);
                if (!run.indirectGbufferD.IsEmpty()) {
                    platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + index * 4, 4);
                }

                const render::GBufferSurface stored =
                    render::DecodeGBuffer(texels, {run.clearCoatBottomNormal, run.irisNormal});
                ReferenceSurface surface;
                surface.shadingModel = static_cast<ShadingModel>(stored.shadingModel);
                surface.baseColor =
                    Vec3d(stored.baseColor.x, stored.baseColor.y, stored.baseColor.z);
                surface.metallic = stored.metallic;
                surface.specular = stored.specular;
                surface.roughness = stored.roughness;
                surface.customData0 = stored.customData0;
                surface.customData1 = stored.customData1;
                const Vec3d normal(stored.normal.x, stored.normal.y, stored.normal.z);
                Vec4d ssr(0.0, 0.0, 0.0, 0.0);
                if (which == 1) {
                    double channels[4] = {};
                    for (uint32 channel = 0; channel < 4; ++channel) {
                        uint16 half = 0;
                        platform::MemoryCopy(&half, ssrInput.Data() + (index * 4 + channel) * 2, 2);
                        channels[channel] = platform::PlatformMath::HalfToFloat(half);
                    }

                    ssr = Vec4d(channels[0], channels[1], channels[2], channels[3]);
                }

                const IndirectTerms terms =
                    ShadingModelIndirectTerm(run, packed, gf.View(), surface, normal,
                                             pixel.toCamera, stored.ambientOcclusion, true, ssr);
                if (!terms.valid) {
                    continue;
                }

                const float* emissive = ConstantEmissive[static_cast<uint32>(material)];
                const Vec3d expected =
                    (terms.total + Vec3d(emissive[0], emissive[1], emissive[2])) * preExposure;
                const Vec3d actual = ShadingModelColorAt(run.indirectDeferred, index);
                bool same = true;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    same = same && math::Abs(actual[channel] - expected[channel]) <=
                                       SkyLightAbsoluteTolerance +
                                           SkyLightRelativeTolerance * math::Abs(expected[channel]);
                }

                ++compared[which];
                if (which == 1) {
                    const IndirectTerms without =
                        ShadingModelIndirectTerm(run, packed, gf.View(), surface, normal,
                                                 pixel.toCamera, stored.ambientOcclusion, true);
                    const Vec3d delta = terms.total - without.total;
                    ssrVisible += without.valid && LargestChannel(Vec3d(math::Abs(delta.x),
                                                                        math::Abs(delta.y),
                                                                        math::Abs(delta.z))) *
                                                           preExposure >
                                                       2.0 * SkyLightAbsoluteTolerance
                                      ? 1u
                                      : 0u;
                }

                if (!same && mismatches[which]++ < 3) {
                    printf("    %s scene R composite %s (%d, %d) instance %u = (%.5f, %.5f, %.5f), "
                           "CPU (%.5f, %.5f, %.5f), SSR (%.5f, %.5f, %.5f, %.5f)\n",
                           label, which == 0 ? "off" : "on", x, y, instance, actual.x, actual.y,
                           actual.z, expected.x, expected.y, expected.z, ssr.x, ssr.y, ssr.z,
                           ssr.w);
                }
            }
        }
    }

    printf(
        "    %s scene R composite quality %u: compared %u/%u, mismatches %u/%u, SSR visible %u\n",
        label, on.ssrCvarQuality, compared[0], compared[1], mismatches[0], mismatches[1],
        ssrVisible);
    Check(compared[0] >= IndirectMinimumCubePixels && compared[1] >= IndirectMinimumCubePixels,
          "scene R composite compares the lit floors");
    Check(mismatches[0] == 0 && mismatches[1] == 0,
          "scene R reflection pass composites SSR over the sky like the CPU");
    Check(ssrVisible >= SsrCompositeMinimumPixels,
          "scene R SSR visibly changes the composited reflection");
}

// 장면 R GBuffer A.a per-object 비트(34.4절 RS10e1 — UE PerObjectGBufferData)다: contact shadow를
// 드리우는 인스턴스의 내부 픽셀은 RGB10A2 a(2 bit)가 1(1/3), 시전을 끈 인스턴스(거친 판)와 Unlit은
// 0이다.
constexpr uint32 GBufferAAlphaShift = 30;
constexpr uint32 ContactShadowObjectMinimumPixels = 256;

void CheckContactShadowObjectBits(const char* label,
                                  const ShadingModelSceneReadback& run) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const bool ready = run.pixels.Size() == pixelCount &&
                       run.indirectGbufferA.Size() == pixelCount * sizeof(uint32);
    Check(ready, "scene R GBuffer A reads back for the contact shadow object bit");
    if (!ready) {
        return;
    }

    uint32 casting = 0;
    uint32 notCasting = 0;
    uint32 mismatches = 0;
    for (int32 y = 1; y + 1 < run.size.y; ++y) {
        for (int32 x = 1; x + 1 < run.size.x; ++x) {
            const usize index = static_cast<usize>(y) * run.size.x + x;
            const uint32 id = run.pixels[index].id;
            bool interior = id != ShadingModelSceneMiss;
            for (int32 dy = -1; dy <= 1 && interior; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && run.pixels[index + dy * run.size.x + dx].id == id;
                }
            }

            if (!interior || id / 8 >= ScreenSpaceReflectionInstanceCount) {
                continue;
            }

            uint32 texel = 0;
            platform::MemoryCopy(&texel, run.indirectGbufferA.Data() + index * sizeof(uint32),
                                 sizeof(texel));
            const uint32 alpha = texel >> GBufferAAlphaShift;
            // Unlit은 GBuffer A가 0이다(UE SetGBufferForUnlit — B만 쓴다, caster가 아니다).
            const SceneInstance& instance = ScreenSpaceReflectionInstances[id / 8];
            const bool expectCast =
                !instance.noContactShadow && instance.material != TestMaterial::UnlitConstant;
            casting += expectCast ? 1u : 0u;
            notCasting += expectCast ? 0u : 1u;
            mismatches += alpha == (expectCast ? 1u : 0u) ? 0u : 1u;
        }
    }

    printf("    %s scene R contact shadow object bit: casting %u, not casting %u, mismatches %u\n",
           label, casting, notCasting, mismatches);
    Check(casting >= ContactShadowObjectMinimumPixels &&
              notCasting >= ContactShadowObjectMinimumPixels && mismatches == 0,
          "scene R GBuffer A alpha carries the contact shadow cast bit per instance");
}

// M_SsrMirror 원본의 고전 표면 값이다(34.2절 RS10b — DefaultLit, base 0.9, metallic 1, roughness
// 0.05).
constexpr double SsrMirrorBaseColor = 0.9;
constexpr double SsrMirrorMetallic = 1.0;
constexpr double SsrMirrorRoughness = 0.05;
// Forward+ SSR 판에서 SSR이 간접광 색을 허용 두 배보다 바꾼 픽셀 하한이다(34.4절 RS10d2).
constexpr uint32 ForwardSsrMinimumPixels = 128;

// 장면 R Forward+ SSR 판(34.4절 RS10d2)이다: 간접광 프레임의 Forward+ 장면 색이 CPU forward 간접광
// 항(머티리얼 표면 — ShadingModelIndirectTerm)에 CPU 추적 Forward+ SSR(Renderer
// ComputeForwardScreenSpaceReflectionReference — readback한 HZB·이전 TAA history·깊이로 다시 만든
// 위치)을 합성한 값과 같다(경계 픽셀·가장자리 제외). Unlit 큐브·벽은 SSR이 없다.
void CheckForwardScreenSpaceReflectionScene(const char* label, const ShadingModelSceneReadback& run,
                                            Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize historyCount = static_cast<usize>(run.ssrHistorySize.x) * run.ssrHistorySize.y;
    const bool ready =
        run.present && run.ssrPresent && run.ssrHistoryPresent && run.pixels.Size() == pixelCount &&
        run.indirectForward.Size() == pixelCount * 8 &&
        run.ssrDepth.Size() == pixelCount * sizeof(float) && historyCount > 0 &&
        run.ssrHistory.Size() == historyCount * 8 && !run.skyCube.IsEmpty() &&
        run.skyIrradiance.Size() == render::SkyIrradianceElementCount * 4 * sizeof(float);
    Check(ready, "scene R forward frames, the forward HZB, TAA history and sky capture read back");
    Check(run.forwardScreenSpaceReflections,
          "the scene R forward cook enables the forward screen space reflection setting");
    if (!ready) {
        return;
    }

    Vec4d packed[render::SkyIrradianceElementCount];
    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
        float values[4];
        platform::MemoryCopy(values, run.skyIrradiance.Data() + index * sizeof(values),
                             sizeof(values));
        packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    Array<uint8> gf(allocator);
    Array<float> depth(allocator);
    Array<render::ForwardScreenSpaceReflectionSurface> surfaces(allocator);
    Array<Vec3d> history(allocator);
    Array<Vec4> expected(allocator);
    Array<uint8> ambiguous(allocator);
    bool built = gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                              graphics::GetPixelFormatInfo(run.preintegratedGfFormat).blockBytes) &&
                 render::BuildPreintegratedGf(run.preintegratedGfFormat, gf.View()) &&
                 depth.TryResize(pixelCount) && surfaces.TryResize(pixelCount) &&
                 history.TryResize(historyCount) && expected.TryResize(pixelCount) &&
                 ambiguous.TryResize(pixelCount);
    if (built) {
        platform::MemoryCopy(depth.Data(), run.ssrDepth.Data(), pixelCount * sizeof(float));
        for (usize pixel = 0; pixel < historyCount; ++pixel) {
            double channels[3] = {};
            for (uint32 channel = 0; channel < 3; ++channel) {
                uint16 half = 0;
                platform::MemoryCopy(&half, run.ssrHistory.Data() + (pixel * 4 + channel) * 2, 2);
                channels[channel] = platform::PlatformMath::HalfToFloat(half);
            }

            history[pixel] = Vec3d(channels[0], channels[1], channels[2]);
        }
    }

    // 위치는 깊이와 jitter 든 view 행렬로 다시 만든다(GPU는 보간 위치 — 경계 판정이 차이를 흡수).
    const render::ViewConstants& constants = run.ssrConstants;
    const auto matrixOf = [](const shader::ShaderFloat4x4& matrix) noexcept {
        Mat4d out;
        for (int32 row = 0; row < 4; ++row) {
            for (int32 column = 0; column < 4; ++column) {
                out.At(row, column) = matrix.m[row][column];
            }
        }

        return out;
    };
    const Mat4d clipToTranslatedWorld = matrixOf(constants.clipToTranslatedWorld);
    const auto materialOf = [&](usize pixel) noexcept {
        const uint32 id = run.pixels[pixel].id;
        return id == ShadingModelSceneMiss || id / 8 >= ScreenSpaceReflectionInstanceCount
                   ? TestMaterial::UnlitConstant
                   : ScreenSpaceReflectionInstances[id / 8].material;
    };
    for (int32 y = 0; built && y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            const usize pixel = static_cast<usize>(y) * run.size.x + x;
            render::ForwardScreenSpaceReflectionSurface& surface = surfaces[pixel];
            const TestMaterial material = materialOf(pixel);
            const double deviceZ = depth[pixel];
            if (!(deviceZ > 0.0) || material == TestMaterial::UnlitConstant) {
                continue;
            }

            const double u = (x + 0.5) / run.size.x;
            const double v = (y + 0.5) / run.size.y;
            const Vec4d clip = clipToTranslatedWorld.TransformVector4(
                Vec4d(u * 2.0 - 1.0, 1.0 - v * 2.0, deviceZ, 1.0));
            surface.position = Vec3d(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
            surface.normal = run.pixels[pixel].normal;
            surface.cameraVector = (surface.position * -1.0).TryNormalize().Value();
            surface.roughness =
                material == TestMaterial::SsrMirror ? SsrMirrorRoughness : LitRoughness;
            surface.valid = true;
        }
    }

    render::ScreenSpaceReflectionHzbMip hzb[16];
    const uint32 hzbMips = render::HzbMipCountFor(run.ssrHzbSize);
    usize hzbOffset = 0;
    for (uint32 mip = 0; built && mip < hzbMips && mip < 16; ++mip) {
        const IntVec2 size(
            static_cast<int32>(graphics::MipExtent(static_cast<uint32>(run.ssrHzbSize.x), mip)),
            static_cast<int32>(graphics::MipExtent(static_cast<uint32>(run.ssrHzbSize.y), mip)));
        const usize texels = static_cast<usize>(size.x) * size.y;
        built = hzbOffset + texels <= run.ssrHzb.Size();
        hzb[mip] = {size, built ? Span<const float>(run.ssrHzb.Data() + hzbOffset, texels)
                                : Span<const float>()};
        hzbOffset += texels;
    }

    built = built && hzbMips > 0 && hzbMips <= 16 && hzbOffset == run.ssrHzb.Size();
    const render::ScreenSpaceReflectionQuality quality =
        render::SelectScreenSpaceReflectionQuality(run.ssrPost, run.ssrCvarQuality);
    // 추적 색은 TAA view면 TAA history, 아니면 장면 색 추출(RS10d3 — extent 안 사각형)이다.
    Check(run.ssrHistoryTemporalAA == run.ssrForwardTemporalAA,
          "scene R forward traces the TAA history or, without TAA, the extracted scene color");
    render::ForwardScreenSpaceReflectionSetupInputs setupInputs;
    setupInputs.intensity = render::ForwardScreenSpaceReflectionIntensityOf(
        quality, run.ssrPost, -1.0f, run.ssrForwardTemporalAA);
    setupInputs.post = &run.ssrPost;
    setupInputs.temporalAA = run.ssrForwardTemporalAA;
    setupInputs.frameIndex = run.ssrFrameIndex;
    setupInputs.clipToPrevClip = run.ssrClipToPrevClip;
    setupInputs.hzbViewSize = run.size;
    setupInputs.hzbSize = run.ssrHzbSize;
    setupInputs.historyExtent = run.ssrHistorySize;
    setupInputs.historyRectMin = run.ssrHistoryRectMin;
    setupInputs.historyRectSize = run.ssrHistoryRectSize;
    setupInputs.historyPreExposure = run.ssrHistoryPreExposure;
    const render::ForwardScreenSpaceReflectionSetup setup =
        render::ComputeForwardScreenSpaceReflectionSetup(setupInputs);
    render::ForwardScreenSpaceReflectionReferenceInputs inputs;
    inputs.bufferSize = run.size;
    inputs.surfaces = surfaces.View();
    inputs.hzb = Span<const render::ScreenSpaceReflectionHzbMip>(hzb, hzbMips);
    inputs.historySize = run.ssrHistorySize;
    inputs.history = history.View();
    inputs.translatedWorldToView = matrixOf(constants.translatedWorldToView);
    inputs.translatedWorldToClip = matrixOf(constants.translatedWorldToClip);
    inputs.viewToClip = matrixOf(constants.viewToClip);
    const bool computed = built && setup.intensity > 0.0f &&
                          render::ComputeForwardScreenSpaceReflectionReference(
                              setup, inputs, expected.View(), ambiguous.View());
    Check(computed, "scene R forward CPU reference runs");
    if (!computed) {
        return;
    }

    const double preExposure = run.view.preExposure;
    uint32 compared = 0;
    uint32 skipped = 0;
    uint32 mismatches = 0;
    uint32 visible = 0;
    for (int32 y = 1; y + 1 < run.size.y; ++y) {
        for (int32 x = 1; x + 1 < run.size.x; ++x) {
            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            bool interior = pixel.id != ShadingModelSceneMiss;
            for (int32 dy = -1; dy <= 1 && interior; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && run.pixels[index + dy * run.size.x + dx].id == pixel.id;
                }
            }

            const TestMaterial material = materialOf(index);
            if (!interior || !surfaces[index].valid) {
                continue;
            }

            if (ambiguous[index] != 0) {
                ++skipped;
                continue;
            }

            ReferenceSurface surface;
            if (material == TestMaterial::SsrMirror) {
                surface.baseColor =
                    Vec3d(SsrMirrorBaseColor, SsrMirrorBaseColor, SsrMirrorBaseColor);
                surface.metallic = SsrMirrorMetallic;
                surface.roughness = SsrMirrorRoughness;
            } else {
                surface.baseColor = Vec3d(LitBaseColor[0], LitBaseColor[1], LitBaseColor[2]);
                surface.metallic = LitMetallic;
                surface.roughness = LitRoughness;
            }

            surface.specular = LitSpecular;
            surface.shadingModel = ShadingModel::DefaultLit;
            const Vec4& ssr = expected[index];
            const Vec4d ssrValue(ssr.x, ssr.y, ssr.z, ssr.w);
            const IndirectTerms terms =
                ShadingModelIndirectTerm(run, packed, gf.View(), surface, pixel.normal,
                                         surfaces[index].cameraVector, 1.0, false, ssrValue);
            const IndirectTerms without =
                ShadingModelIndirectTerm(run, packed, gf.View(), surface, pixel.normal,
                                         surfaces[index].cameraVector, 1.0, false);
            if (!terms.valid || !without.valid) {
                continue;
            }

            const float* emissive = ConstantEmissive[static_cast<uint32>(material)];
            const Vec3d want =
                (terms.total + Vec3d(emissive[0], emissive[1], emissive[2])) * preExposure;
            const Vec3d actual = ShadingModelColorAt(run.indirectForward, index);
            bool same = true;
            for (uint32 channel = 0; channel < 3; ++channel) {
                same = same && math::Abs(actual[channel] - want[channel]) <=
                                   SkyLightAbsoluteTolerance +
                                       SkyLightRelativeTolerance * math::Abs(want[channel]);
            }

            ++compared;
            const Vec3d delta = terms.total - without.total;
            visible +=
                LargestChannel(Vec3d(math::Abs(delta.x), math::Abs(delta.y), math::Abs(delta.z))) *
                            preExposure >
                        2.0 * SkyLightAbsoluteTolerance
                    ? 1u
                    : 0u;
            if (!same && mismatches++ < 3) {
                printf("    %s scene R forward (%d, %d) = (%.5f, %.5f, %.5f), CPU (%.5f, %.5f, "
                       "%.5f), SSR (%.5f, %.5f, %.5f, %.5f)\n",
                       label, x, y, actual.x, actual.y, actual.z, want.x, want.y, want.z, ssr.x,
                       ssr.y, ssr.z, ssr.w);
            }
        }
    }

    printf("    %s scene R forward SSR (%s): compared %u, boundary %u, mismatches %u, SSR visible "
           "%u, intensity %.2f\n",
           label, run.ssrForwardTemporalAA ? "TAA history" : "scene color", compared, skipped,
           mismatches, visible, static_cast<double>(setup.intensity));
    Check(compared >= 2 * IndirectMinimumCubePixels, "scene R forward compares the lit floors");
    Check(mismatches == 0, "scene R forward SSR and its IBL composite match the CPU reference");
    Check(visible >= ForwardSsrMinimumPixels, "scene R forward SSR visibly reflects the scene");
}

void CheckShadingModelIndirect(const char* label, const ShadingModelSceneReadback& run,
                               Allocator& allocator) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const bool targets =
        !run.deferredCustomData || (run.indirectGbufferA.Size() == pixelCount * 4 &&
                                    run.indirectGbufferB.Size() == pixelCount * 4 &&
                                    run.indirectGbufferC.Size() == pixelCount * 4 &&
                                    run.indirectGbufferD.Size() == pixelCount * 4);
    // 장면 I 산란 켬 view 대조는 GBuffer D가 있는 장치만이다(없으면 profile 그리기가 빠져 재합성이
    // 없다 — 32.6.14절).
    const bool scatterScene =
        run.kind == ShadingModelSceneKind::SubsurfaceProfile && run.deferredCustomData;
    const bool scatterTargets =
        !scatterScene || (run.indirectScatterLit.Size() == pixelCount * 8 &&
                          run.indirectScatterFinal.Size() == pixelCount * 8);
    const bool ready =
        run.present && run.pixels.Size() == pixelCount &&
        run.indirectForward.Size() == pixelCount * 8 &&
        run.indirectDeferred.Size() == pixelCount * 8 && targets && scatterTargets &&
        !run.skyCube.IsEmpty() &&
        run.skyIrradiance.Size() == render::SkyIrradianceElementCount * 4 * sizeof(float);
    const char* sceneName = ShadingModelSceneName(run);
    const bool clearCoatNormal = run.kind == ShadingModelSceneKind::ClearCoatNormal;
    if (!ready) {
        printf("    %s %s indirect frame, its GBuffer or the sky capture did not read back\n",
               label, sceneName);
    }

    Check(ready, "the shading model scene indirect frame, its GBuffer and the sky capture read "
                 "back");
    if (!ready) {
        return;
    }

    Vec4d packed[render::SkyIrradianceElementCount];
    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
        float values[4];
        platform::MemoryCopy(values, run.skyIrradiance.Data() + index * sizeof(values),
                             sizeof(values));
        packed[index] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    Array<uint8> gf(allocator);
    if (!gf.TryResize(usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight *
                      graphics::GetPixelFormatInfo(run.preintegratedGfFormat).blockBytes) ||
        !render::BuildPreintegratedGf(run.preintegratedGfFormat, gf.View())) {
        Check(false, "the PreintegratedGF table builds");
        return;
    }

    const double preExposure = run.view.preExposure;
    uint32 compared[2][ShadingModelCubeCount] = {};
    uint32 mismatches[2] = {};
    uint32 backVisible[2] = {};
    uint32 topVisible[2] = {};
    uint32 bottomVisible[2] = {};
    uint32 scatterCompared = 0;
    uint32 scatterProfilePixels = 0;
    uint32 scatterUnlit = 0;
    uint32 scatterRecombineVisible = 0;
    uint32 scatterLitMismatches = 0;
    uint32 scatterFinalMismatches = 0;
    const int32 width = run.size.x;
    for (int32 y = 1; y + 1 < run.size.y; ++y) {
        for (int32 x = 1; x + 1 < width; ++x) {
            const usize index = static_cast<usize>(y) * width + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            if (pixel.id == ShadingModelSceneMiss) {
                continue;
            }

            bool interior = true;
            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && run.pixels[index + dy * width + dx].id == pixel.id;
                }
            }

            if (!interior) {
                continue;
            }

            const uint32 cube = pixel.id / 8;
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            const bool dModel = ShadingModelCubeUsesGBufferD(run, cube);
            // 반투명 큐브(장면 I RS9b2b3)는 Deferred view에서도 forward 조명이다(GBuffer 없음 —
            // 머티리얼 표면과 Forward+ sky 식).
            const bool translucent = ShadingModelCubeTranslucent(run, cube);
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData && dModel) {
                    continue;
                }

                const bool gbufferPath = path == 1 && !translucent;
                ReferenceSurface shaded = surface;
                // 장면 K(Hair)의 Forward+ 법선은 머티리얼 normal 입력(hair tangent)이다.
                Vec3d normal = ShadingModelPixelNormal(run, pixel);
                double gbufferAo = 1.0;
                uint32 storedModel = 0;
                if (gbufferPath) {
                    render::GBufferTexels texels;
                    platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + index * 4, 4);
                    platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + index * 4, 4);
                    platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + index * 4, 4);
                    if (!run.indirectGbufferD.IsEmpty()) {
                        platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + index * 4, 4);
                    }

                    const render::GBufferSurface stored =
                        render::DecodeGBuffer(texels, {run.clearCoatBottomNormal, run.irisNormal});
                    normal = Vec3d(stored.normal.x, stored.normal.y, stored.normal.z);
                    shaded.clearCoatBottomNormal =
                        Vec3d(stored.clearCoatBottomNormal.x, stored.clearCoatBottomNormal.y,
                              stored.clearCoatBottomNormal.z);
                    shaded.baseColor =
                        Vec3d(stored.baseColor.x, stored.baseColor.y, stored.baseColor.z);
                    shaded.metallic = stored.metallic;
                    shaded.specular = stored.specular;
                    shaded.roughness = stored.roughness;
                    shaded.subsurfaceColor =
                        Vec3d(stored.subsurfaceColor.x, stored.subsurfaceColor.y,
                              stored.subsurfaceColor.z);
                    shaded.opacity = stored.opacity;
                    shaded.customData0 = stored.customData0;
                    shaded.customData1 = stored.customData1;
                    gbufferAo = stored.ambientOcclusion;
                    storedModel = stored.shadingModel;
                    // Eye는 B r이 IrisDistance라 조명 metallic은 0이다(UE 해독 규칙 — 32.10절
                    // RS9b5a).
                    if (storedModel == static_cast<uint32>(ShadingModel::Eye)) {
                        shaded.metallic = 0.0;
                    }
                }

                // 장면 I 산란 켬 Deferred view(32.6.13절 RS9b2b): 같은 GBuffer 표면으로 profile
                // 픽셀은 base color 1 sky 조명·알파 = 확산 휘도 × preExposure, 재합성 뒤는 CPU
                // Bypass 재구성(저장 base color)·알파 0이다.
                if (gbufferPath && scatterScene) {
                    ReferenceSurface lit = shaded;
                    lit.subsurfaceScatterAlbedo =
                        storedModel == static_cast<uint32>(ShadingModel::SubsurfaceProfile);
                    const IndirectTerms litTerms = ShadingModelIndirectTerm(
                        run, packed, gf.View(), lit, normal, pixel.toCamera, gbufferAo, true);
                    if (litTerms.valid) {
                        const Vec3d litExpected = (litTerms.total + surface.emissive) * preExposure;
                        const double alphaExpected =
                            lit.subsurfaceScatterAlbedo
                                ? ReferenceLuminance(litTerms.diffuse) * preExposure
                                : 0.0;
                        const Vec3d finalExpected =
                            lit.subsurfaceScatterAlbedo
                                ? ReferenceSubsurfaceRecombine(litExpected, alphaExpected,
                                                               shaded.baseColor)
                                : litExpected;
                        double litColor[4] = {};
                        double finalColor[4] = {};
                        for (uint32 channel = 0; channel < 4; ++channel) {
                            uint16 half = 0;
                            platform::MemoryCopy(
                                &half, run.indirectScatterLit.Data() + (index * 4 + channel) * 2,
                                2);
                            litColor[channel] = platform::PlatformMath::HalfToFloat(half);
                            platform::MemoryCopy(
                                &half, run.indirectScatterFinal.Data() + (index * 4 + channel) * 2,
                                2);
                            finalColor[channel] = platform::PlatformMath::HalfToFloat(half);
                        }

                        const auto withinSky = [](double actual, double expected) noexcept {
                            return math::Abs(actual - expected) <=
                                   SkyLightAbsoluteTolerance +
                                       SkyLightRelativeTolerance * math::Abs(expected);
                        };
                        bool litSame = withinSky(litColor[3], alphaExpected);
                        bool finalSame = finalColor[3] == 0.0;
                        for (uint32 channel = 0; channel < 3; ++channel) {
                            litSame = litSame && withinSky(litColor[channel], litExpected[channel]);
                            finalSame =
                                finalSame && withinSky(finalColor[channel], finalExpected[channel]);
                        }

                        ++scatterCompared;
                        if (lit.subsurfaceScatterAlbedo) {
                            ++scatterProfilePixels;
                            scatterUnlit += litColor[3] > 0.0 ? 0u : 1u;
                            bool recombineVisible = false;
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                recombineVisible =
                                    recombineVisible ||
                                    !withinSky(finalExpected[channel], litExpected[channel]);
                            }

                            scatterRecombineVisible += recombineVisible ? 1u : 0u;
                        }

                        if (!litSame && scatterLitMismatches++ < 3) {
                            printf("    %s %s indirect scattering lit (%d, %d) cube %u = (%.5f, "
                                   "%.5f, %.5f, %.5f), CPU (%.5f, %.5f, %.5f, %.5f)\n",
                                   label, sceneName, x, y, cube, litColor[0], litColor[1],
                                   litColor[2], litColor[3], litExpected.x, litExpected.y,
                                   litExpected.z, alphaExpected);
                        }

                        if (!finalSame && scatterFinalMismatches++ < 3) {
                            printf("    %s %s indirect scattering recombined (%d, %d) cube %u = "
                                   "(%.5f, %.5f, %.5f, %.5f), CPU (%.5f, %.5f, %.5f, 0)\n",
                                   label, sceneName, x, y, cube, finalColor[0], finalColor[1],
                                   finalColor[2], finalColor[3], finalExpected.x, finalExpected.y,
                                   finalExpected.z);
                        }
                    }
                }

                const IndirectTerms terms = ShadingModelIndirectTerm(
                    run, packed, gf.View(), shaded, normal, pixel.toCamera, gbufferAo, gbufferPath);
                if (!terms.valid) {
                    continue;
                }

                const Array<uint8>& color = path == 0 ? run.indirectForward : run.indirectDeferred;
                bool same = true;
                double channels[3] = {};
                const Vec3d expected = (terms.total + surface.emissive) * preExposure;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    uint16 half = 0;
                    platform::MemoryCopy(&half, color.Data() + (index * 4 + channel) * 2, 2);
                    channels[channel] = platform::PlatformMath::HalfToFloat(half);
                    same = same && math::Abs(channels[channel] - expected[channel]) <=
                                       SkyLightAbsoluteTolerance +
                                           SkyLightRelativeTolerance * math::Abs(expected[channel]);
                }
                const Vec3d actual{channels[0], channels[1], channels[2]};

                ++compared[path][cube];
                backVisible[path] +=
                    LargestChannel(terms.back) * preExposure > 2.0 * SkyLightAbsoluteTolerance ? 1u
                                                                                               : 0u;
                topVisible[path] +=
                    LargestChannel(terms.top) * preExposure > 2.0 * SkyLightAbsoluteTolerance ? 1u
                                                                                              : 0u;
                // 장면 H 출력 큐브: 아래 법선을 끈 같은 표면과 간접광이 허용 두 배보다 다른가
                // (아래 법선이 SH 방향·바닥층 반사를 바꾸는가)다. 근거는 Forward+ 수다 — Deferred
                // 끔 표면은 바닥층 반사가 off-specular 방향이라 off-specular 제거 차이도 섞인다.
                if (clearCoatNormal && cube == ClearCoatNormalCubeOutput) {
                    ReferenceSurface off = shaded;
                    off.clearCoatBottomNormalEnabled = false;
                    const IndirectTerms offTerms = ShadingModelIndirectTerm(
                        run, packed, gf.View(), off, normal, pixel.toCamera, gbufferAo, path == 1);
                    bottomVisible[path] +=
                        offTerms.valid &&
                                LargestChannel(Vec3d(math::Abs(terms.total.x - offTerms.total.x),
                                                     math::Abs(terms.total.y - offTerms.total.y),
                                                     math::Abs(terms.total.z - offTerms.total.z))) *
                                        preExposure >
                                    2.0 * SkyLightAbsoluteTolerance
                            ? 1u
                            : 0u;
                }

                if (!same && mismatches[path]++ < 3) {
                    printf("    %s %s indirect %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU "
                           "(%.5f, %.5f, %.5f)\n",
                           label, sceneName, path == 0 ? "Forward+" : "Deferred", x, y, cube,
                           actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
                }
            }
        }
    }

    const uint32 cubeCount = ShadingModelSceneCubeCount(run);
    for (uint32 path = 0; path < 2; ++path) {
        const bool deferredDrawn = path == 0 || run.deferredCustomData;
        printf("    %s %s indirect %s: compared %u %u %u %u %u, back SH %u, coat top %u, bottom "
               "normal %u, mismatches %u\n",
               label, sceneName, path == 0 ? "Forward+" : "Deferred", compared[path][0],
               compared[path][1], compared[path][2], compared[path][3], compared[path][4],
               backVisible[path], topVisible[path], bottomVisible[path], mismatches[path]);
        bool covered = true;
        for (uint32 cube = 0; cube < cubeCount; ++cube) {
            if (!ShadingModelCubeUsesGBufferD(run, cube) || deferredDrawn) {
                covered = covered && compared[path][cube] >= IndirectMinimumCubePixels;
            }
        }

        if (run.kind == ShadingModelSceneKind::SubsurfaceProfile) {
            Check(covered, "scene I indirect frame compares every cube");
            Check(mismatches[path] == 0,
                  path == 0 ? "scene I Forward+ sky lighting matches the DefaultLit CPU reference"
                            : "scene I Deferred view without scattering matches the DefaultLit "
                              "sky CPU reference");
            continue;
        }

        if (run.kind == ShadingModelSceneKind::Hair) {
            Check(covered, "scene K indirect frame compares both Hair cubes");
            Check(mismatches[path] == 0,
                  path == 0 ? "scene K Forward+ sky lighting matches the CPU EvaluateEnvHair"
                            : "scene K Deferred sky lighting matches the CPU EvaluateEnvHair with "
                              "the decoded GBuffer");
            continue;
        }

        if (run.kind == ShadingModelSceneKind::Eye) {
            Check(covered, "scene J indirect frame compares both Eye cubes");
            Check(mismatches[path] == 0,
                  path == 0 ? "scene J Forward+ sky lighting matches the CPU Eye surface"
                            : "scene J Deferred sky lighting matches the CPU with the decoded Eye "
                              "surface (metallic 0)");
            continue;
        }

        if (clearCoatNormal) {
            Check(covered, "scene H indirect frame compares both cubes");
            Check(mismatches[path] == 0,
                  path == 0 ? "scene H Forward+ sky lighting matches the CPU with the bottom normal"
                            : "scene H Deferred sky lighting matches the CPU with the decoded "
                              "bottom normal");
            if (deferredDrawn) {
                Check(topVisible[path] >= IndirectMinimumVisiblePixels,
                      "scene H clear coat top-layer reflection is large enough to be checked");
                Check(bottomVisible[path] >= IndirectMinimumVisiblePixels,
                      "scene H bottom normal visibly changes the sky lighting");
            }

            continue;
        }

        Check(covered, "scene G indirect frame compares every cube");
        Check(mismatches[path] == 0,
              path == 0 ? "scene G Forward+ sky lighting matches the CPU per shading model"
                        : "scene G Deferred sky lighting matches the CPU per shading model");
        if (deferredDrawn) {
            Check(backVisible[path] >= IndirectMinimumVisiblePixels,
                  "scene G TwoSidedFoliage back-face sky SH is large enough to be checked");
            Check(topVisible[path] >= IndirectMinimumVisiblePixels,
                  "scene G clear coat top-layer reflection is large enough to be checked");
        }
    }

    // 장면 I 산란 켬 view(32.6.13절 RS9b2b)다. 공허한 통과 방지: profile 픽셀은 모두 알파 > 0(sky
    // 확산이 늘 있다)이고, 재합성이 결과를 허용보다 크게 바꾸는 픽셀이 있어야 한다.
    if (scatterScene) {
        printf("    %s %s indirect scattering: compared %u, profile %u, unlit %u, recombine "
               "visible %u, mismatches lit %u recombined %u\n",
               label, sceneName, scatterCompared, scatterProfilePixels, scatterUnlit,
               scatterRecombineVisible, scatterLitMismatches, scatterFinalMismatches);
        Check(scatterProfilePixels >= IndirectMinimumCubePixels,
              "scene I scattering view compares the profile pixels of the indirect frame");
        Check(scatterLitMismatches == 0,
              "scene I scattering view lighting pass matches the base color 1 sky CPU reference "
              "and its scatter luminance alpha");
        Check(scatterFinalMismatches == 0, "scene I scattering view recombined sky lighting "
                                           "matches the CPU Bypass reconstruction with alpha 0");
        Check(scatterUnlit == 0, "scene I profile pixels all carry scatter luminance under the "
                                 "sky light");
        Check(scatterRecombineVisible >= IndirectMinimumVisiblePixels,
              "scene I recombine visibly changes the sky lit profile pixels");
    }
}

void CheckScene(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Array<PixelReference> reference(allocator);
    Array<PixelReference> swapped(allocator);
    if (!reference.TryResize(pixels) || !swapped.TryResize(pixels)) {
        Check(false, "the CPU reference allocates");
        return;
    }

    const Span<const SceneInstance> instances(SceneD, SceneDCount);
    SampledLodRange lod;
    ReferenceScene(run.view, instances, CheckerQuadrants, reference, &lod);
    ReferenceScene(run.view, instances, CheckerAltQuadrants, swapped);
    // 공유 샘플러는 AnisotropicPoint(최근접 mip)다: 픽셀 LOD 범위로 고른 mip의 경계 여유를 쓰고
    // 모호한 픽셀은 뺀다(Renderer 33.4절).
    printf("  %s textured surfaces: LOD %.2f to %.2f, %u of %u sampled pixels ambiguous\n", label,
           lod.low, lod.high, lod.ambiguous, lod.sampled);
    Check(lod.sampled > 0 && lod.ambiguous < lod.sampled,
          "the textured surfaces keep pixels with an unambiguous nearest mip");
    Check(run.deviceMaxAnisotropy == run.expectedMaxAnisotropy,
          "the renderer gives render.max_anisotropy to the device before the scene passes");
    CheckColors(label, run, run.color.View(), reference.View());
    // 교체 뒤 프레임은 새 텍스처로 그린다(머티리얼 revision이 GPU 자원을 다시 만든다).
    String swappedLabel(allocator);
    (void)swappedLabel.TryAppend(StringView(label));
    (void)swappedLabel.TryAppend(StringView(" after the texture swap"));
    CheckColors(swappedLabel.CStr(), run, run.swappedColor.View(), swapped.View());
    CheckLitScene(label, run, allocator);
    CheckFog(label, run);
    CheckTranslucent(label, run, allocator);
    CheckDistortion(label, run, allocator);
    CheckSkyAtmosphere(label, run, allocator);
    CheckSkyLight(label, run, allocator);
    CheckSkySceneCapture(run);
    CheckReflectionCapture(label, run);
    char forwardLabel[64] = {};
    snprintf(forwardLabel, sizeof(forwardLabel), "%s Forward+", label);
    for (uint32 index = 0; index < AmbientOcclusionFrameCount; ++index) {
        const bool occluded = index == AmbientOcclusionOccludedFrame;
        // GTAO 둘째 프레임의 이력은 첫째 프레임 시간 필터 출력이다(30.4절 RS7c3b).
        const AmbientOcclusionFrameReadback* gtaoHistory =
            index == AmbientOcclusionGtaoHistoryFrame
                ? &run.ambientOcclusion[AmbientOcclusionGtaoFrame]
                : nullptr;
        CheckAmbientOcclusionFrame(label, run.ambientOcclusion[index],
                                   occluded ? run.ambientOcclusionOccludedBaseline
                                            : run.ambientOcclusionBaseline,
                                   occluded, nullptr, gtaoHistory, allocator, &Check);
        // Forward+(30.4절 RS7c2): 머티리얼 AO는 같은 카메라 Deferred 프레임의 GBuffer C에서 읽는다.
        CheckAmbientOcclusionFrame(forwardLabel, run.forwardAmbientOcclusion[index],
                                   occluded ? run.forwardAmbientOcclusionOccludedBaseline
                                            : run.forwardAmbientOcclusionBaseline,
                                   occluded, &run.ambientOcclusion[index].gbufferC, nullptr,
                                   allocator, &Check);
    }

    // 두 경로 대조(level 1 프레임 — 품질 50, 셰이더 품질 2)다.
    CheckAmbientOcclusionPaths(label, run.ambientOcclusion[1], run.forwardAmbientOcclusion[1],
                               allocator, &Check);
    // Deferred GBuffer decal(30.5절 RS7d2b)과 Forward+ DBuffer·Emissive decal(RS7d3b)이다.
    CheckDecalFrames(label, run.decalBaseline, run.decals, &Check);
    CheckForwardDecalFrames(label, run.forwardDecalBaseline, run.forwardDecals, run.decalBaseline,
                            run.decals, run.dbufferDecals, &Check);
    // Deferred AO decal(RS7d4)이다.
    CheckAmbientOcclusionDecalFrames(
        label, run.ambientOcclusionDecalBaseline, run.ambientOcclusionDecals,
        run.forwardAmbientOcclusionDecalBaseline, run.forwardAmbientOcclusionDecals, &Check);
    // capture face view decal(RS7d5)이다.
    CheckCaptureDecalFrames(label, run.captureDecalBaseline, run.captureDecals, run.dbufferDecals,
                            &Check);

    // 장면 D(Unlit 머티리얼 전부 — 마스크·양면·WPO·PDO 포함)는 Deferred로도 같은 색이다(GBuffer
    // pass가 emissive를 쓰고 조명 pass가 B = Unlit·깊이 0 픽셀을 건너뛴다 — 25.5절 RS2c).
    Check(run.color.Size() == run.deferredColor.Size() &&
              memcmp(run.color.Data(), run.deferredColor.Data(), run.color.Size()) == 0,
          "deferred scene D (unlit materials) matches Forward+ bit for bit");
    // 머티리얼마다 비교한 픽셀이 있다(단면 뒷면 인스턴스는 보이지 않아야 한다).
    uint32 perInstance[SceneDCount] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        if (reference[pixel].id != NoHit) {
            ++perInstance[reference[pixel].id / 4];
        }
    }

    for (uint32 index = 0; index < SceneDCount; ++index) {
        const bool hiddenBackFace = SceneD[index].material == TestMaterial::UnlitConstant &&
                                    SceneD[index].shape == Shape::Plane;
        Check(hiddenBackFace || SceneD[index].behindWall ? perInstance[index] == 0
                                                         : perInstance[index] > 0,
              "each test material instance is visible except the one-sided back face and the "
              "instances behind the wall");
    }

    // 엔진 기본 머티리얼 벽은 격자 두 색이 모두 보인다(월드 위치 공급 — 없으면 한 색, MD15).
    uint32 parities[2] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const uint32 id = reference[pixel].id;
        if (id != NoHit && SceneD[id / 4].material == TestMaterial::Count) {
            ++parities[id % 4];
        }
    }

    Check(parities[0] > 0 && parities[1] > 0,
          "the engine default material wall shows both grid colors");
    // 벽 뒤 인스턴스(27.8절): prepass 실행의 셋째 프레임은 occlusion을 하고 마스크 plane은
    // 가리며(마커 0 — 머티리얼 depth 간접 경로) WPO cube는 늘 보임(1)이다. prepass 없는 실행은 모두
    // 1차 보임이다.
    if (run.sceneDOcclusion) {
        Check(run.hiddenMaskedFlag == 0u && run.hiddenWpoFlag == 1u,
              "behind the wall the masked plane is culled and the WPO cube is always submitted");
    } else {
        Check(run.hiddenMaskedFlag == 1u && run.hiddenWpoFlag == 1u,
              "without occlusion the instances behind the wall are submitted");
    }

    if (!(run.hiddenMaskedFlag <= 2u && run.hiddenWpoFlag <= 2u)) {
        printf("    %s scene D culling flags: occlusion %d, masked %u, WPO %u\n", label,
               run.sceneDOcclusion ? 1 : 0, run.hiddenMaskedFlag, run.hiddenWpoFlag);
    }

    const float* depth = reinterpret_cast<const float*>(run.depth.Data());
    uint32 pdoPixels = 0;
    uint32 pdoMismatches = 0;
    // id 경계(이웃 8 픽셀에 다른 id — 래스터 덮임이 CPU 광선과 다를 수 있다)는 색 대조처럼 뺀다.
    const auto interior = [&](usize pixel) noexcept {
        const int32 x = static_cast<int32>(pixel % SceneSize);
        const int32 y = static_cast<int32>(pixel / SceneSize);
        if (x == 0 || y == 0 || x + 1 == SceneSize || y + 1 == SceneSize) {
            return false;
        }

        for (int32 dy = -1; dy <= 1; ++dy) {
            for (int32 dx = -1; dx <= 1; ++dx) {
                if (reference[static_cast<usize>(y + dy) * SceneSize + x + dx].id !=
                    reference[pixel].id) {
                    return false;
                }
            }
        }

        return true;
    };
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const PixelReference& expected = reference[pixel];
        if (expected.id == NoHit || SceneD[expected.id / 4].material != TestMaterial::Pdo ||
            !interior(pixel)) {
            continue;
        }

        ++pdoPixels;
        const double viewZ = ViewZOfDepth(run.view.viewToClip, depth[pixel]);
        // 원근 view는 오프셋에 광선과 시선 방향 사이 cos을 곱한다(UE PODM_CAMERAVECTOR —
        // MeshPassPixelDepthOffsetDepth): view z가 offset × (view z ÷ 카메라 거리)만큼 늘어난다.
        constexpr double PdoOffset = 10.0;
        constexpr double PdoTolerance = 0.2;
        const double cosine = expected.viewZ / expected.cameraDistance;
        pdoMismatches +=
            math::Abs(viewZ - (expected.viewZ + PdoOffset * cosine)) > PdoTolerance ? 1u : 0u;
    }

    Check(pdoPixels > 0 && pdoMismatches == 0,
          "pixel depth offset pushes the depth 10 cm away from the camera");
}

// 머티리얼 장면 콘텐츠다(32.4절 RS9a2b2): 시험 콘텐츠(TestContent — 텍스처, 장면 D–G)와 ClearCoat
// 아래 법선 콘텐츠(TestContentClearCoatNormal — 셰이더 설정이 달라 따로 쿠킹한다, 장면 H), Forward+
// screen-space 반사 콘텐츠(TestContentForwardSsr — 34.2절 RS10d, 장면 R Forward 판)다.
enum class SceneContent : uint8 {
    TestContent,
    ClearCoatNormal,
    ForwardSsr
};

// 시험 머티리얼이 그 콘텐츠 쿠킹의 것인가다(쿠킹 콘텐츠마다 자기 머티리얼만 읽는다).
constexpr bool ContentHasMaterial(SceneContent kind, uint32 index) noexcept {
    switch (kind) {
    case SceneContent::TestContent:
        return !IsClearCoatNormalMaterial(index);
    case SceneContent::ClearCoatNormal:
        return IsClearCoatNormalMaterial(index);
    case SceneContent::ForwardSsr:
        return index == static_cast<uint32>(TestMaterial::SsrMirror) ||
               index == static_cast<uint32>(TestMaterial::LitConstant) ||
               index == static_cast<uint32>(TestMaterial::UnlitConstant);
    }

    return false;
}

// 장면 G류 readback 한 판을 heap에 만든다. 구조체가 수십 KB라(그림자·투과·SSR·contact 칸) 판을
// 여럿 두는 RunContentChecks의 스택 프레임에 두면(debug 빌드는 블록 지역을 겹치지 않는다) 드라이버·
// validation layer가 쓸 주 스레드 스택이 모자라 넘친다(34.5절 RS10e2 — 0xC00000FD). 할당 실패는
// 시험 도구라 Fatal이다.
inline constexpr LogCategory LogSandboxMaterialScene{"Sandbox.MaterialScene"};

// 장면 CL·CS run이 함께 쓰는 장치·테이블·쿠킹 내용이다.
struct VolumetricCloudSceneTarget {
    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable& handles;
    render::ShaderSet& engineShaders;
    render::ShaderSet& projectShaders;
    const render::SharedConstantSlotTable& slots;
    LoadedContent& content;
    const MaterialMesh& cube;
    Array<render::RenderHandle>& removals;
};

// 모드마다 run 하나를 그려 같은 번호 readback에 담는다.
template <uint32 Count>
void RunVolumetricCloudSceneModes(const VolumetricCloudSceneTarget& target,
                                  const VolumetricCloudSceneMode (&modes)[Count],
                                  VolumetricCloudSceneReadback (&runs)[Count]) noexcept {
    for (uint32 index = 0; index < Count; ++index) {
        RunVolumetricCloudScene(target.device, target.allocator, target.handles,
                                target.engineShaders, target.projectShaders, target.slots,
                                target.content, target.cube, modes[index], target.removals,
                                runs[index]);
    }
}

// 장면 CL 고품질 공중 원근 run 둘(44.5f절 VC6h1)이다. 공중 원근 끔 run(off)과 견준다.
ROCKS_NOINLINE void
RunVolumetricCloudHighQualityScenes(const VolumetricCloudSceneTarget& target,
                                    const VolumetricCloudSceneReadback& off) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudHighQualityAerial,
                                              VolumetricCloudSceneMode::CloudHighQualityFog};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudHighQualitySceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudHighQualityScene(runs, off, target.allocator, &Check);
}

// 장면 CL 반투명 위 구름 run 둘(44.5f절 VC6h2)이다.
ROCKS_NOINLINE void
RunVolumetricCloudOnTranslucentScenes(const VolumetricCloudSceneTarget& target) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudOnTranslucent,
                                              VolumetricCloudSceneMode::CloudOnTranslucentSoft};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudOnTranslucentSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudOnTranslucentScene(runs, &Check);
}

// 장면 CL 물 위 구름 run 둘(44.5f절 VC6j)이다. cloudRuns는 구름 없음·구름 run이 든 기본 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudWaterScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudWater,
                                              VolumetricCloudSceneMode::NoCloudWater};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudWaterSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudWaterScene(runs, cloudRuns, &Check);
}

// 장면 CL PS 강제 run(44.5g절 VC8a)이다. cloudRuns는 구름 없음·구름 run이 든 기본 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudComputeScene(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudPixelShader};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudComputeSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudComputeScene(runs[0], cloudRuns, &Check);
}

// 장면 CL 빈 공간 건너뛰기 run 둘(44.5h절 VC7a)이다. cloudRuns는 구름 없음·구름 run이 든 기본
// 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudEmptySpaceScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudEmptySpaceFull,
                                              VolumetricCloudSceneMode::CloudEmptySpaceNone};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudEmptySpaceSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudEmptySpaceScene(runs, cloudRuns, &Check);
}

// 장면 CL local 광원 run 둘(44.5h절 VC7b)이다. cloudRuns는 구름 없음·구름 run이 든 기본 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudLocalLightScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudLocalLight,
                                              VolumetricCloudSceneMode::CloudLocalLightOff};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudLocalLightSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudLocalLightScene(runs, cloudRuns, &Check);
}

// 장면 CL 볼륨 렌더 타깃 Mode 3·2 run 둘(44.5g절 VC8e1)과 Mode 3 holdout run(VC8e2)이다.
// cloudRuns는 구름 없음·구름 run이 든 기본 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudRenderTargetScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudFullTrace,
                                              VolumetricCloudSceneMode::CloudTemporalFull,
                                              VolumetricCloudSceneMode::CloudFullTraceHoldout};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudRenderTargetSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudRenderTargetScene(runs, cloudRuns, &Check);
}

// 장면 CL 구름 holdout run 셋(44.5f절 VC6i)이다. cloudRuns는 구름 없음·구름 run이 든 기본 묶음이다.
ROCKS_NOINLINE void RunVolumetricCloudHoldoutScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudPropagate,
                                              VolumetricCloudSceneMode::CloudPropagateHoldout,
                                              VolumetricCloudSceneMode::CloudHoldoutNoPropagate};
    static_assert(sizeof(modes) / sizeof(modes[0]) == VolumetricCloudHoldoutSceneRunCount);
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudHoldoutScene(runs, cloudRuns, &Check);
}

// 장면 CL 늦은 안개의 반투명 위 구름 run(44.5f절 VC6h3)이다. late는 안개 늦게 run이다.
ROCKS_NOINLINE void
RunVolumetricCloudOnTranslucentFogScene(const VolumetricCloudSceneTarget& target,
                                        const VolumetricCloudSceneReadback& late) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudOnTranslucentFogLate};
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudOnTranslucentFogScene(runs[0], late, &Check);
}

// 아래 묶음 함수는 readback 배열(view·대기 값을 담아 크다)을 제 frame에만 둔다. debug 빌드는
// 블록 지역을 겹치지 않아 묶음을 한 함수에 두면 주 스레드 스택이 넘친다(0xC00000FD — 44.5f절
// VC6b에서 안개 run이 열셋이 되며 드러남). 그래서 묶음마다 ROCKS_NOINLINE 함수로 나눠 frame이
// 차례로 풀리게 한다.
ROCKS_NOINLINE void RunVolumetricCloudAerialScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CL 공중 원근(44.5f절 VC6a·VC6a2): 켬·끔·시작 거리 3 km·대기 없는 끔·분리·숨김이다.
    VolumetricCloudSceneReadback aerialRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode aerialModes[] = {VolumetricCloudSceneMode::CloudAerial,
                                                    VolumetricCloudSceneMode::CloudAerialOff,
                                                    VolumetricCloudSceneMode::CloudAerialStart,
                                                    VolumetricCloudSceneMode::CloudTiltedAerialOff,
                                                    VolumetricCloudSceneMode::CloudAerialSeparated,
                                                    VolumetricCloudSceneMode::CloudAerialHidden};
    static_assert(sizeof(aerialModes) / sizeof(aerialModes[0]) ==
                  VolumetricCloudAerialSceneRunCount);
    RunVolumetricCloudSceneModes(target, aerialModes, aerialRuns);

    CheckVolumetricCloudAerialScene(aerialRuns, cloudRuns[2], allocator, &Check);
    RunVolumetricCloudHighQualityScenes(target, aerialRuns[1]);
}

ROCKS_NOINLINE void RunVolumetricCloudFogScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CL 안개(44.5f절 VC6b): 기운 추적 안·모든 픽셀·시간 늦게·시간 추적 안·구름 없는 안개,
    // 볼륨 안개·지역 안개 볼륨 run(설명은 VolumetricCloudSceneMode)이다.
    VolumetricCloudSceneReadback fogRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode fogModes[] = {VolumetricCloudSceneMode::CloudFogTrace,
                                                 VolumetricCloudSceneMode::CloudFogAllPixel,
                                                 VolumetricCloudSceneMode::CloudFogLate,
                                                 VolumetricCloudSceneMode::CloudFogInTrace,
                                                 VolumetricCloudSceneMode::NoCloudFog,
                                                 VolumetricCloudSceneMode::CloudVolumetricFogTrace,
                                                 VolumetricCloudSceneMode::CloudLocalFogTrace,
                                                 VolumetricCloudSceneMode::CloudVolumetricFogLate,
                                                 VolumetricCloudSceneMode::CloudLocalFogInto,
                                                 VolumetricCloudSceneMode::CloudLocalFogNotInto,
                                                 VolumetricCloudSceneMode::NoCloudVolumetricFog,
                                                 VolumetricCloudSceneMode::NoCloudLocalFogInto,
                                                 VolumetricCloudSceneMode::NoCloudLocalFogNotInto};
    static_assert(sizeof(fogModes) / sizeof(fogModes[0]) == VolumetricCloudFogSceneRunCount);
    RunVolumetricCloudSceneModes(target, fogModes, fogRuns);

    CheckVolumetricCloudFogScene(fogRuns, cloudRuns[2], cloudRuns[3], &Check);
    RunVolumetricCloudOnTranslucentFogScene(target, fogRuns[2]);
}

ROCKS_NOINLINE void RunVolumetricCloudShadowScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS(구름 그림자 맵 — 44.5d절 VC4a): 기운 해·1/2 추적·반공간 경계·맵 없음
    // 둘(강도 0·CVar 끔), 적용·맵 없음(VC4b), 불투명 그림자 켬·끔(VC4b2).
    VolumetricCloudSceneReadback shadowRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode shadowModes[] = {
        VolumetricCloudSceneMode::CloudShadow,
        VolumetricCloudSceneMode::CloudShadowHalf,
        VolumetricCloudSceneMode::CloudShadowBoundary,
        VolumetricCloudSceneMode::CloudShadowNoStrength,
        VolumetricCloudSceneMode::CloudShadowDisabled,
        VolumetricCloudSceneMode::CloudShadowApplied,
        VolumetricCloudSceneMode::CloudShadowNone,
        VolumetricCloudSceneMode::CloudOpaqueShadow,
        VolumetricCloudSceneMode::CloudOpaqueShadowDisabled};
    static_assert(sizeof(shadowModes) / sizeof(shadowModes[0]) ==
                  VolumetricCloudShadowSceneRunCount);
    RunVolumetricCloudSceneModes(target, shadowModes, shadowRuns);

    CheckVolumetricCloudShadowScene(cloudRuns, shadowRuns, allocator, &Check);
}

ROCKS_NOINLINE void
RunVolumetricCloudSurfaceScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS 표면(44.5d절 VC4b3): Deferred 강도 1·0.5·0·해 끔, Forward+ 강도 1·0.
    VolumetricCloudSceneReadback surfaceRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode surfaceModes[] = {
        VolumetricCloudSceneMode::CloudSurface,
        VolumetricCloudSceneMode::CloudSurfaceHalf,
        VolumetricCloudSceneMode::CloudSurfaceNone,
        VolumetricCloudSceneMode::CloudSurfaceDark,
        VolumetricCloudSceneMode::CloudSurfaceForward,
        VolumetricCloudSceneMode::CloudSurfaceForwardNone};
    static_assert(sizeof(surfaceModes) / sizeof(surfaceModes[0]) ==
                  VolumetricCloudSurfaceSceneRunCount);
    RunVolumetricCloudSceneModes(target, surfaceModes, surfaceRuns);

    CheckVolumetricCloudSurfaceScene(surfaceRuns, allocator, &Check);
}

ROCKS_NOINLINE void
RunVolumetricCloudVertexScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS 정점(44.5d절 VC4b3b): 반투명·물 판마다 마커 켬·끔·켬 강도 0.
    VolumetricCloudSceneReadback vertexRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode vertexModes[] = {VolumetricCloudSceneMode::CloudTranslucent,
                                                    VolumetricCloudSceneMode::CloudTranslucentOff,
                                                    VolumetricCloudSceneMode::CloudTranslucentNone,
                                                    VolumetricCloudSceneMode::CloudWater,
                                                    VolumetricCloudSceneMode::CloudWaterOff,
                                                    VolumetricCloudSceneMode::CloudWaterNone};
    static_assert(sizeof(vertexModes) / sizeof(vertexModes[0]) ==
                  VolumetricCloudVertexSceneRunCount);
    RunVolumetricCloudSceneModes(target, vertexModes, vertexRuns);

    CheckVolumetricCloudVertexScene(vertexRuns, allocator, &Check);
}

ROCKS_NOINLINE void
RunVolumetricCloudTranslucentFogScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS 반투명 안개(44.5f절 VC6c1 리뷰 반영 — 개정 451): 안개 없음·있음·주 pass 숨김이다.
    VolumetricCloudSceneReadback fogRuns[] = {VolumetricCloudSceneReadback(allocator),
                                              VolumetricCloudSceneReadback(allocator),
                                              VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode fogModes[] = {
        VolumetricCloudSceneMode::CloudTranslucent, VolumetricCloudSceneMode::CloudTranslucentFog,
        VolumetricCloudSceneMode::CloudTranslucentFogHidden};
    static_assert(sizeof(fogModes) / sizeof(fogModes[0]) ==
                  VolumetricCloudTranslucentFogSceneRunCount);
    RunVolumetricCloudSceneModes(target, fogModes, fogRuns);

    CheckVolumetricCloudTranslucentFogScene(fogRuns, &Check);
}

ROCKS_NOINLINE void RunVolumetricCloudSkyScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS 대기(44.5d절 VC4b5): 대기 안 광원 0·광원 1, 대기 밖 광원 0.
    VolumetricCloudSceneReadback skyRuns[] = {VolumetricCloudSceneReadback(allocator),
                                              VolumetricCloudSceneReadback(allocator),
                                              VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode skyModes[] = {VolumetricCloudSceneMode::CloudSky,
                                                 VolumetricCloudSceneMode::CloudSkyLight1,
                                                 VolumetricCloudSceneMode::CloudSkySpace};
    static_assert(sizeof(skyModes) / sizeof(skyModes[0]) == VolumetricCloudSkySceneRunCount);
    RunVolumetricCloudSceneModes(target, skyModes, skyRuns);

    CheckVolumetricCloudSkyScene(skyRuns, allocator, &Check);
}

ROCKS_NOINLINE void
RunVolumetricCloudSkyAoScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CS sky AO(44.5e절 VC5b): 세기 1·세기 0·컴포넌트 끔·CVar 끔, 대기 밖 세기 1·컴포넌트
    // 끔이다.
    VolumetricCloudSceneReadback skyAoRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode skyAoModes[] = {
        VolumetricCloudSceneMode::CloudSkyAo,      VolumetricCloudSceneMode::CloudSkyAoNoStrength,
        VolumetricCloudSceneMode::CloudSkyAoOff,   VolumetricCloudSceneMode::CloudSkyAoDisabled,
        VolumetricCloudSceneMode::CloudSkyAoSpace, VolumetricCloudSceneMode::CloudSkyAoSpaceOff};
    static_assert(sizeof(skyAoModes) / sizeof(skyAoModes[0]) == VolumetricCloudSkyAoSceneRunCount);
    RunVolumetricCloudSceneModes(target, skyAoModes, skyAoRuns);

    CheckVolumetricCloudSkyAoScene(skyAoRuns, allocator, &Check);
}

ROCKS_NOINLINE void RunVolumetricCloudCaptureScenes(
    const VolumetricCloudSceneTarget& target,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount]) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CL capture(44.5f절 VC6c2): capture·구름 주 pass 끔·안개 주 pass 끔·맵 공간, 비실시간
    // sky light capture 구름 있음·없음이다.
    VolumetricCloudSceneReadback captureRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode captureModes[] = {
        VolumetricCloudSceneMode::CloudCapture,
        VolumetricCloudSceneMode::CloudCaptureHidden,
        VolumetricCloudSceneMode::CloudCaptureFogHidden,
        VolumetricCloudSceneMode::CloudCaptureShadowSpace,
        VolumetricCloudSceneMode::CloudSkyLightCapture,
        VolumetricCloudSceneMode::NoCloudSkyLightCapture};
    static_assert(sizeof(captureModes) / sizeof(captureModes[0]) ==
                  VolumetricCloudCaptureSceneRunCount);
    RunVolumetricCloudSceneModes(target, captureModes, captureRuns);

    CheckVolumetricCloudCaptureScene(captureRuns, cloudRuns[1], cloudRuns[0], &Check);
}

// 장면 CL 실시간 capture 대기(44.5f절 VC6d2 — 공중 원근 켬·끔)와 장면 CS 실시간 capture 불투명
// 그림자(VC6d3 — CVar 켬·끔)다(readback 배열은 이 함수 frame에만 있다).
ROCKS_NOINLINE void
RunVolumetricCloudRealTimeAerialScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    VolumetricCloudSceneReadback aerialRuns[] = {VolumetricCloudSceneReadback(allocator),
                                                 VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode aerialModes[] = {
        VolumetricCloudSceneMode::CloudSkyRealTimeAtmosphere,
        VolumetricCloudSceneMode::CloudSkyRealTimeAtmosphereAerialOff};
    RunVolumetricCloudSceneModes(target, aerialModes, aerialRuns);

    CheckVolumetricCloudRealTimeAerialScene(aerialRuns[0], aerialRuns[1], allocator, &Check);

    // 장면 CS 실시간 capture 불투명 그림자(44.5f절 VC6d3): CVar 켬·끔이다.
    VolumetricCloudSceneReadback opaqueRuns[] = {VolumetricCloudSceneReadback(allocator),
                                                 VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode opaqueModes[] = {
        VolumetricCloudSceneMode::CloudOpaqueShadowRealTime,
        VolumetricCloudSceneMode::CloudOpaqueShadowRealTimeOff};
    RunVolumetricCloudSceneModes(target, opaqueModes, opaqueRuns);

    CheckVolumetricCloudRealTimeOpaqueScene(opaqueRuns[0], opaqueRuns[1], &Check);
}

// 장면 CL 직교 run(44.5f절 VC6e)과 그 MSAA 판(VC6g)이다(readback 배열은 이 함수 frame에만 있다).
ROCKS_NOINLINE void
RunVolumetricCloudOrthoScenes(const VolumetricCloudSceneTarget& target) noexcept {
    VolumetricCloudSceneReadback orthoRuns[] = {VolumetricCloudSceneReadback(target.allocator),
                                                VolumetricCloudSceneReadback(target.allocator),
                                                VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode orthoModes[] = {VolumetricCloudSceneMode::CloudOrtho,
                                                   VolumetricCloudSceneMode::CloudOrthoMsaa,
                                                   VolumetricCloudSceneMode::CloudOrthoPixelShader};
    RunVolumetricCloudSceneModes(target, orthoModes, orthoRuns);

    CheckVolumetricCloudOrthoScene(orthoRuns[0], &Check);
    CheckVolumetricCloudMsaaScene(orthoRuns[1], orthoRuns[0], false, &Check);
    // 직접 배치 CS(44.5g절 VC8b)는 PS 강제 run과 rgb가 같다.
    CheckVolumetricCloudOrthoScene(orthoRuns[2], &Check);
    CheckVolumetricCloudOrthoComputeScene(orthoRuns[2], orthoRuns[0], &Check);
}

// 장면 CL MSAA run(44.5f절 VC6g)이다. 장면 CL 구름 run(cloud — 1표본)과 견준다.
ROCKS_NOINLINE void
RunVolumetricCloudMsaaScenes(const VolumetricCloudSceneTarget& target,
                             const VolumetricCloudSceneReadback& cloud) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudMsaa};
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudMsaaScene(runs[0], cloud, true, &Check);
}

// 장면 CL 지면 기여·표본마다 대기 투과율 run(44.5f절 VC6f)이다(readback 배열은 이 함수 frame에만
// 있다). 지면 run은 장면 CL 구름 run(cloud)과 견준다.
ROCKS_NOINLINE void
RunVolumetricCloudAtmosphereLightScenes(const VolumetricCloudSceneTarget& target,
                                        const VolumetricCloudSceneReadback& cloud) noexcept {
    VolumetricCloudSceneReadback runs[] = {VolumetricCloudSceneReadback(target.allocator),
                                           VolumetricCloudSceneReadback(target.allocator)};
    const VolumetricCloudSceneMode modes[] = {VolumetricCloudSceneMode::CloudGround,
                                              VolumetricCloudSceneMode::CloudPerSample};
    RunVolumetricCloudSceneModes(target, modes, runs);

    CheckVolumetricCloudGroundScene(runs[0], cloud, &Check);
    CheckVolumetricCloudPerSampleScene(runs[1], target.allocator, &Check);
}

ROCKS_NOINLINE void
RunVolumetricCloudRealTimeCaptureScenes(const VolumetricCloudSceneTarget& target) noexcept {
    Allocator& allocator = target.allocator;
    // 장면 CL 실시간 capture(44.5f절 VC6d1): 구름·표시 끔·구름 없음·아래 반구·시간 분할과 capture
    // 표면 강도 1·0이다.
    VolumetricCloudSceneReadback realTimeRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode realTimeModes[] = {
        VolumetricCloudSceneMode::CloudSkyRealTime,
        VolumetricCloudSceneMode::CloudSkyRealTimeHidden,
        VolumetricCloudSceneMode::NoCloudSkyRealTime,
        VolumetricCloudSceneMode::CloudSkyRealTimeLowerHemisphere,
        VolumetricCloudSceneMode::CloudSkyRealTimeSliced,
        VolumetricCloudSceneMode::CloudCaptureSurface,
        VolumetricCloudSceneMode::CloudCaptureSurfaceNone};
    static_assert(sizeof(realTimeModes) / sizeof(realTimeModes[0]) ==
                  VolumetricCloudRealTimeCaptureSceneRunCount);
    RunVolumetricCloudSceneModes(target, realTimeModes, realTimeRuns);

    CheckVolumetricCloudRealTimeCaptureScene(realTimeRuns, &Check);
}

// 장면 CL(볼륨 구름 — 44.5b절 VC2·44.5c절 VC3)과 장면 CS(구름 그림자 — 44.5d절 VC4)를 그려
// 대조한다: 구름 run 넷, 맵 run 아홉, 표면 run 여섯, 정점 run 여섯, 반투명 안개 run 셋, 대기 run
// 셋이다.
// readback(view·대기 값을 담아 크다) 배열은 이 함수 frame에만 있다(부르는 쪽 frame에 남지 않게
// ROCKS_NOINLINE).
ROCKS_NOINLINE void RunVolumetricCloudScenes(graphics::Device& device, Allocator& allocator,
                                             render::RenderHandleTable& handles,
                                             render::ShaderSet& engineShaders,
                                             render::ShaderSet& projectShaders,
                                             const render::SharedConstantSlotTable& slots,
                                             LoadedContent& content, const MaterialMesh& cube,
                                             Array<render::RenderHandle>& removals) noexcept {
    const VolumetricCloudSceneTarget target{
        device, allocator, handles, engineShaders, projectShaders, slots, content, cube, removals};
    VolumetricCloudSceneReadback cloudRuns[] = {
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator),
        VolumetricCloudSceneReadback(allocator), VolumetricCloudSceneReadback(allocator)};
    const VolumetricCloudSceneMode cloudModes[] = {
        VolumetricCloudSceneMode::NoCloud, VolumetricCloudSceneMode::Cloud,
        VolumetricCloudSceneMode::CloudTilted, VolumetricCloudSceneMode::CloudTemporal};
    static_assert(sizeof(cloudModes) / sizeof(cloudModes[0]) == VolumetricCloudSceneRunCount);
    RunVolumetricCloudSceneModes(target, cloudModes, cloudRuns);

    CheckVolumetricCloudScene(cloudRuns, &Check);
    RunVolumetricCloudAerialScenes(target, cloudRuns);
    RunVolumetricCloudFogScenes(target, cloudRuns);
    RunVolumetricCloudShadowScenes(target, cloudRuns);
    RunVolumetricCloudSurfaceScenes(target);
    RunVolumetricCloudVertexScenes(target);
    RunVolumetricCloudTranslucentFogScenes(target);
    RunVolumetricCloudSkyScenes(target);
    RunVolumetricCloudSkyAoScenes(target);
    RunVolumetricCloudCaptureScenes(target, cloudRuns);
    RunVolumetricCloudRealTimeCaptureScenes(target);
    RunVolumetricCloudRealTimeAerialScenes(target);
    RunVolumetricCloudOrthoScenes(target);
    RunVolumetricCloudAtmosphereLightScenes(target, cloudRuns[1]);
    RunVolumetricCloudMsaaScenes(target, cloudRuns[1]);
    RunVolumetricCloudOnTranslucentScenes(target);
    RunVolumetricCloudHoldoutScenes(target, cloudRuns);
    RunVolumetricCloudWaterScenes(target, cloudRuns);
    RunVolumetricCloudComputeScene(target, cloudRuns);
    RunVolumetricCloudRenderTargetScenes(target, cloudRuns);
    RunVolumetricCloudEmptySpaceScenes(target, cloudRuns);
    RunVolumetricCloudLocalLightScenes(target, cloudRuns);
}

// 장면 LF(지역 안개 볼륨 — 40.5e절 LFV1·40.5f절 LFV2·44.5f절 VC6c1): 볼륨 하나·겹침·우선순위·빈
// tile·height fog 위·볼륨 안개 주입·안개 숨김이다. readback 배열은 이 함수 frame에만 있다
// (RunContentChecks frame이 크다 — ROCKS_NOINLINE).
ROCKS_NOINLINE void RunLocalFogVolumeScenes(graphics::Device& device, Allocator& allocator,
                                            render::RenderHandleTable& handles,
                                            render::ShaderSet& engineShaders,
                                            render::ShaderSet& projectShaders,
                                            const render::SharedConstantSlotTable& slots,
                                            LoadedContent& content,
                                            Array<render::RenderHandle>& removals) noexcept {
    LocalFogVolumeSceneReadback fogVolumeRuns[] = {
        LocalFogVolumeSceneReadback(allocator), LocalFogVolumeSceneReadback(allocator),
        LocalFogVolumeSceneReadback(allocator), LocalFogVolumeSceneReadback(allocator),
        LocalFogVolumeSceneReadback(allocator), LocalFogVolumeSceneReadback(allocator),
        LocalFogVolumeSceneReadback(allocator), LocalFogVolumeSceneReadback(allocator),
        LocalFogVolumeSceneReadback(allocator), LocalFogVolumeSceneReadback(allocator),
        LocalFogVolumeSceneReadback(allocator)};
    const LocalFogVolumeSceneMode fogVolumeModes[] = {
        LocalFogVolumeSceneMode::Base,
        LocalFogVolumeSceneMode::Off,
        LocalFogVolumeSceneMode::PrioritySwap,
        LocalFogVolumeSceneMode::HeightFog,
        LocalFogVolumeSceneMode::VolumetricFog,
        LocalFogVolumeSceneMode::IntoVolumetricFog,
        LocalFogVolumeSceneMode::ZeroDensity,
        LocalFogVolumeSceneMode::NotIntoVolumetricFog,
        LocalFogVolumeSceneMode::HeightFogHidden,
        LocalFogVolumeSceneMode::VolumetricFogHidden,
        LocalFogVolumeSceneMode::IntoVolumetricFogHidden};
    static_assert(sizeof(fogVolumeModes) / sizeof(fogVolumeModes[0]) ==
                  LocalFogVolumeSceneRunCount);
    static_assert(sizeof(fogVolumeRuns) / sizeof(fogVolumeRuns[0]) == LocalFogVolumeSceneRunCount);
    for (uint32 index = 0; index < LocalFogVolumeSceneRunCount; ++index) {
        RunLocalFogVolumeScene(device, allocator, handles, engineShaders, projectShaders, slots,
                               content, fogVolumeModes[index], removals, fogVolumeRuns[index]);
    }

    CheckLocalFogVolumeScene(fogVolumeRuns, &Check);
}

// 장면 LS(광선 축 — 40.5g절 LS1b·40.5h절 LS1c·44.5f절 VC6c1): 가림·bloom·카메라 뒤·설정 끔·Unlit·
// TAA·지역 안개다. readback 배열은 이 함수 frame에만 있다(ROCKS_NOINLINE).
ROCKS_NOINLINE void RunLightShaftScenes(graphics::Device& device, Allocator& allocator,
                                        render::RenderHandleTable& handles,
                                        render::ShaderSet& engineShaders,
                                        render::ShaderSet& projectShaders,
                                        const render::SharedConstantSlotTable& slots,
                                        LoadedContent& content, const MaterialMesh& cube,
                                        Array<render::RenderHandle>& removals) noexcept {
    LightShaftSceneReadback shaftRuns[] = {
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator),
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator),
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator),
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator),
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator),
        LightShaftSceneReadback(allocator), LightShaftSceneReadback(allocator)};
    const LightShaftSceneMode shaftModes[] = {LightShaftSceneMode::Off,
                                              LightShaftSceneMode::Occlusion,
                                              LightShaftSceneMode::Bloom,
                                              LightShaftSceneMode::Behind,
                                              LightShaftSceneMode::QualityOff,
                                              LightShaftSceneMode::Unlit,
                                              LightShaftSceneMode::TemporalOn,
                                              LightShaftSceneMode::TemporalOcclusion,
                                              LightShaftSceneMode::TemporalOff,
                                              LightShaftSceneMode::TemporalCut,
                                              LightShaftSceneMode::LocalFogOcclusion,
                                              LightShaftSceneMode::LocalFog};
    static_assert(sizeof(shaftModes) / sizeof(shaftModes[0]) == LightShaftSceneRunCount);
    static_assert(sizeof(shaftRuns) / sizeof(shaftRuns[0]) == LightShaftSceneRunCount);
    for (uint32 index = 0; index < LightShaftSceneRunCount; ++index) {
        RunLightShaftScene(device, allocator, handles, engineShaders, projectShaders, slots,
                           content, cube, shaftModes[index], removals, shaftRuns[index]);
    }

    CheckLightShaftScene(shaftRuns, allocator, &Check);
}

UniquePtr<ShadingModelSceneReadback> NewSceneReadback(Allocator& allocator) noexcept {
    auto made = UniquePtr<ShadingModelSceneReadback>::TryMake(allocator, allocator);
    if (!made) {
        Log::Fatal(LogSandboxMaterialScene, "scene readback allocation failed");
    }

    return Move(made.Value());
}

// 장면 U(35.4절 RS11a)를 그려 대조한다: 간접광 세기 1·0.5·0 판과 GI 요청 판 셋(세기 1)이다.
// readback이 커서 heap에 둔다(RunContactShadowScenes와 같다).
ROCKS_NOINLINE void RunIndirectLightingScenes(const char* name, graphics::Device& device,
                                              Allocator& allocator,
                                              render::RenderHandleTable& handles,
                                              render::ShaderSet& engineShaders,
                                              render::ShaderSet& projectShaders,
                                              const render::SharedConstantSlotTable& slots,
                                              LoadedContent& content, const MaterialMesh& cube,
                                              Array<render::RenderHandle>& removals) noexcept {
    const auto run = [&](float intensity, render::DynamicGiMethod gi) noexcept {
        UniquePtr<ShadingModelSceneReadback> readback = NewSceneReadback(allocator);
        readback->kind = ShadingModelSceneKind::IndirectLighting;
        readback->indirectIntensity = intensity;
        readback->indirectGiRequest = gi;
        RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots,
                             content, cube,
                             Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount),
                             false, true, removals, *readback);
        return readback;
    };
    const UniquePtr<ShadingModelSceneReadback> one = run(1.0f, render::DynamicGiMethod::None);
    {
        const UniquePtr<ShadingModelSceneReadback> half = run(0.5f, render::DynamicGiMethod::None);
        const UniquePtr<ShadingModelSceneReadback> zero = run(0.0f, render::DynamicGiMethod::None);
        CheckIndirectLightingScene(name, *one, *half, *zero, &Check);
    }

    const render::DynamicGiMethod requests[] = {render::DynamicGiMethod::VoxelConeTracing,
                                                render::DynamicGiMethod::Radia,
                                                render::DynamicGiMethod::RayTraced};
    for (const render::DynamicGiMethod gi : requests) {
        const UniquePtr<ShadingModelSceneReadback> requested = run(1.0f, gi);
        CheckIndirectLightingRequest(name, *one, *requested, &Check);
    }
}

// 장면 V(voxel AO — 36.4a절 VC3b)를 그려 대조한다: 장면 T 불투명 배경(바닥 판 둘·선반·벽)에
// 두 view의 GI가 VoxelConeTracing이다. 설정은 voxel 10 cm·단계 셋·페이지 8³이고 한 프레임에 모든
// 점유 페이지를 만든다.
ROCKS_NOINLINE void
RunVoxelConeTracingScene(const char* name, graphics::Device& device, Allocator& allocator,
                         render::RenderHandleTable& handles, render::ShaderSet& engineShaders,
                         render::ShaderSet& projectShaders,
                         const render::SharedConstantSlotTable& slots, LoadedContent& content,
                         const MaterialMesh& cube, Array<render::RenderHandle>& removals) noexcept {
    UniquePtr<ShadingModelSceneReadback> run = NewSceneReadback(allocator);
    run->kind = ShadingModelSceneKind::VoxelConeTracing;
    run->voxelSettings.levels = 3;
    run->voxelSettings.pagesPerAxis = 8;
    run->voxelSettings.minVoxelSize = 10.0f;
    run->voxelSettings.brickPoolResolution = 128;
    run->voxelSettings.brickUpdatesPerFrame = 512;
    // 모드 1(확산 GI — 36.4b절 VC4c), bounce 2(전파 한 번 — 36.4c절 VC5)다.
    run->voxelSettings.integrationMode = 1;
    run->voxelSettings.bounces = 2;
    // 시간 필터(36.4e절 VC7b)는 따로 run이 본다(아래 run들은 한 프레임 참조와 대조한다).
    run->voxelSettings.temporalFilter = false;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *run);
    CheckVoxelConeTracingScene(name, *run, &Check);
    // 반사 1회 run(43.5a절 BW1 — 바뀐 단계만 재주입): 직접광 프레임은 직전 radiance를 이어 쓴다.
    UniquePtr<ShadingModelSceneReadback> single = NewSceneReadback(allocator);
    single->kind = ShadingModelSceneKind::VoxelConeTracing;
    single->voxelSettings = run->voxelSettings;
    single->voxelSettings.bounces = 1;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *single);
    CheckVoxelInjectionReuse(name, *single, &Check);
    // 합성 대조용 모드 0 run(같은 장면 — voxel AO만)이다.
    UniquePtr<ShadingModelSceneReadback> occlusionOnly = NewSceneReadback(allocator);
    occlusionOnly->kind = ShadingModelSceneKind::VoxelConeTracing;
    occlusionOnly->voxelSettings = run->voxelSettings;
    occlusionOnly->voxelSettings.integrationMode = 0;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *occlusionOnly);
    CheckVoxelIndirectComposite(name, *run, *occlusionOnly, &Check);
    // 모드 2(반사 cone — 36.4d절 VC6) run이다.
    UniquePtr<ShadingModelSceneReadback> reflections = NewSceneReadback(allocator);
    reflections->kind = ShadingModelSceneKind::VoxelConeTracing;
    reflections->voxelSettings = run->voxelSettings;
    reflections->voxelSettings.integrationMode = 2;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *reflections);
    CheckVoxelSpecularScene(name, *reflections, run.Get(), &Check);
    // 6방향 run(36.6d절 BW5d — 모드 2, directional 켬): 방향 atlas가 CPU 축소와, 화면
    // AO·irradiance· 반사가 방향 규칙 CPU 추적과 맞는다(전파는 무방향).
    UniquePtr<ShadingModelSceneReadback> directionalRun = NewSceneReadback(allocator);
    directionalRun->kind = ShadingModelSceneKind::VoxelConeTracing;
    directionalRun->voxelSettings = reflections->voxelSettings;
    directionalRun->voxelSettings.directional = true;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *directionalRun);
    CheckVoxelDirectionalAtlas(name, *directionalRun, &Check);
    CheckVoxelConeTracingScene(name, *directionalRun, &Check);
    CheckVoxelSpecularScene(name, *directionalRun, nullptr, &Check);
    // 태양 그림자 맵 run(36.6e절 BW5e — 모드 1, sun_shadow_map 켬): radiance가 readback 그림자
    // atlas로 만든 CPU 주입과, 두 방식 가시성이 같은 voxel은 voxel 광선 run과 맞는다.
    UniquePtr<ShadingModelSceneReadback> sunRun = NewSceneReadback(allocator);
    sunRun->kind = ShadingModelSceneKind::VoxelConeTracing;
    sunRun->voxelSettings = run->voxelSettings;
    sunRun->voxelSettings.sunShadowMap = true;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *sunRun);
    CheckVoxelSunShadowScene(name, *sunRun, *run, &Check);
    // 반투명 GI 볼륨(36.4e절 VC7a): 장면 T 반투명 판(카메라를 보는 Additive 세로 판)을 더한 모드 1
    // run을 볼륨 켬·끔으로 그린다.
    if (content.materials[static_cast<uint32>(TestMaterial::TranslucentContactOff)] == nullptr) {
        Check(false, "the test content has the scene V translucent slab material");
        return;
    }

    UniquePtr<ShadingModelSceneReadback> volumeOn = NewSceneReadback(allocator);
    volumeOn->kind = ShadingModelSceneKind::VoxelConeTracing;
    volumeOn->voxelSettings = run->voxelSettings;
    volumeOn->voxelSettings.translucencyVolume = true;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount + 1),
                         false, false, removals, *volumeOn);
    UniquePtr<ShadingModelSceneReadback> volumeOff = NewSceneReadback(allocator);
    volumeOff->kind = ShadingModelSceneKind::VoxelConeTracing;
    volumeOff->voxelSettings = run->voxelSettings;
    volumeOff->voxelSettings.translucencyVolume = false;
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount + 1),
                         false, false, removals, *volumeOff);
    CheckVoxelTranslucencyVolume(name, *volumeOn, *volumeOff, *run, &Check);
    // 시간 필터(36.4e절 VC7b): 모드 2·필터 켬, 직접광 프레임부터 카메라를 옆으로 옮긴다.
    UniquePtr<ShadingModelSceneReadback> temporal = NewSceneReadback(allocator);
    temporal->kind = ShadingModelSceneKind::VoxelConeTracing;
    temporal->voxelSettings = run->voxelSettings;
    temporal->voxelSettings.integrationMode = 2;
    temporal->voxelSettings.temporalFilter = true;
    temporal->voxelTemporalShift = Vec3d(0.0, VoxelSceneTemporalShift, 0.0);
    RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots, content,
                         cube,
                         Span<const SceneInstance>(ContactShadowTranslucentInstances,
                                                   ContactShadowTranslucentBackgroundCount),
                         false, false, removals, *temporal);
    CheckVoxelTemporalScene(name, *temporal, &Check);
}

// 장면 G holdout 판(46.5절 HO2)을 그려 대조한다: DefaultLit 큐브에 holdout 플래그를 달고 (a) 지원
// 켬·전파 끔, (b) 지원 켬·전파 켬, (c) 지원 끔·전파 켬을 그린다. readback 셋이 커서 heap에 두고
// RunContentChecks의 스택 프레임에 얹지 않는다(RunContactShadowScenes와 같다).
ROCKS_NOINLINE void RunAlphaHoldoutScenes(const char* name, graphics::Device& device,
                                          Allocator& allocator, render::RenderHandleTable& handles,
                                          render::ShaderSet& engineShaders,
                                          render::ShaderSet& projectShaders,
                                          const render::SharedConstantSlotTable& slots,
                                          LoadedContent& content, const MaterialMesh& cube,
                                          Array<render::RenderHandle>& removals) noexcept {
    SceneInstance cubes[ShadingModelCubeCount];
    for (uint32 index = 0; index < ShadingModelCubeCount; ++index) {
        cubes[index] = ShadingModelCubes[index];
    }

    cubes[ShadingModelCubeDefaultLit].holdout = true;
    const auto run = [&](bool support, bool propagate) noexcept {
        UniquePtr<ShadingModelSceneReadback> readback = NewSceneReadback(allocator);
        readback->alphaHoldoutSupport = support;
        readback->alphaHoldoutPropagate = propagate;
        RunShadingModelScene(device, allocator, handles, engineShaders, projectShaders, slots,
                             content, cube, Span<const SceneInstance>(cubes, ShadingModelCubeCount),
                             false, true, removals, *readback);
        return readback;
    };
    const UniquePtr<ShadingModelSceneReadback> propagateOff = run(true, false);
    const UniquePtr<ShadingModelSceneReadback> holdout = run(true, true);
    const UniquePtr<ShadingModelSceneReadback> supportOff = run(false, true);
    CheckAlphaHoldoutScene(name, *holdout, *propagateOff, *supportOff, &Check);
}

// 장면 EH(46.6절 HO3 — 환경 holdout)를 판 열로 그려 대조한다. readback 배열은 이 함수 frame에만
// 있다(RunContentChecks frame이 크다 — ROCKS_NOINLINE).
ROCKS_NOINLINE void RunEnvironmentHoldoutScenes(const char* name, graphics::Device& device,
                                                Allocator& allocator,
                                                render::RenderHandleTable& handles,
                                                render::ShaderSet& engineShaders,
                                                render::ShaderSet& projectShaders,
                                                const render::SharedConstantSlotTable& slots,
                                                LoadedContent& content, const MaterialMesh& cube,
                                                Array<render::RenderHandle>& removals) noexcept {
    EnvironmentHoldoutSceneReadback runs[] = {
        EnvironmentHoldoutSceneReadback(allocator), EnvironmentHoldoutSceneReadback(allocator),
        EnvironmentHoldoutSceneReadback(allocator), EnvironmentHoldoutSceneReadback(allocator),
        EnvironmentHoldoutSceneReadback(allocator), EnvironmentHoldoutSceneReadback(allocator),
        EnvironmentHoldoutSceneReadback(allocator), EnvironmentHoldoutSceneReadback(allocator),
        EnvironmentHoldoutSceneReadback(allocator), EnvironmentHoldoutSceneReadback(allocator)};
    static_assert(sizeof(runs) / sizeof(runs[0]) == EnvironmentHoldoutSceneRunCount);
    for (uint32 index = 0; index < EnvironmentHoldoutSceneRunCount; ++index) {
        RunEnvironmentHoldoutScene(device, allocator, handles, engineShaders, projectShaders, slots,
                                   content, cube, static_cast<EnvironmentHoldoutSceneMode>(index),
                                   removals, runs[index]);
    }

    CheckEnvironmentHoldoutScene(name, runs, &Check);
}

// 장면 TH(46.7절 HO4 — 반투명 holdout, 46.8절 HO5 — 소비자)를 판 열로 그려 대조한다. readback
// 배열은 이 함수 frame에만 있다(RunContentChecks frame이 크다 — ROCKS_NOINLINE).
ROCKS_NOINLINE void RunTranslucentHoldoutScenes(const char* name, graphics::Device& device,
                                                Allocator& allocator,
                                                render::RenderHandleTable& handles,
                                                render::ShaderSet& engineShaders,
                                                render::ShaderSet& projectShaders,
                                                const render::SharedConstantSlotTable& slots,
                                                LoadedContent& content, const MaterialMesh& cube,
                                                Array<render::RenderHandle>& removals) noexcept {
    TranslucentHoldoutSceneReadback runs[] = {
        TranslucentHoldoutSceneReadback(allocator), TranslucentHoldoutSceneReadback(allocator),
        TranslucentHoldoutSceneReadback(allocator), TranslucentHoldoutSceneReadback(allocator),
        TranslucentHoldoutSceneReadback(allocator), TranslucentHoldoutSceneReadback(allocator),
        TranslucentHoldoutSceneReadback(allocator), TranslucentHoldoutSceneReadback(allocator),
        TranslucentHoldoutSceneReadback(allocator)};
    static_assert(sizeof(runs) / sizeof(runs[0]) == TranslucentHoldoutSceneRunCount);
    for (uint32 index = 0; index < TranslucentHoldoutSceneRunCount; ++index) {
        RunTranslucentHoldoutScene(device, allocator, handles, engineShaders, projectShaders, slots,
                                   content, cube, static_cast<TranslucentHoldoutSceneMode>(index),
                                   removals, runs[index]);
    }

    CheckTranslucentHoldoutScene(name, runs, &Check);
}

// 장면 T(contact shadow — 34.2절 RS10e2)를 그려 대조한다: 광원 끈 판·contact 끈 판(길이 0)과 화면
// 길이·WS 길이 판이다(그림자 프레임 대조 — 판마다 세기가 다르다). readback 넷이 크므로
// RunContentChecks의 스택 프레임에 얹지 않게 따로 둔다(그 프레임이 이미 크다 — 드라이버·validation
// layer가 쓸 스택이 모자라 넘친 적이 있다).
ROCKS_NOINLINE void RunContactShadowScenes(const char* name, graphics::Device& device,
                                           Allocator& allocator, render::RenderHandleTable& handles,
                                           render::ShaderSet& engineShaders,
                                           render::ShaderSet& projectShaders,
                                           const render::SharedConstantSlotTable& slots,
                                           LoadedContent& content, const MaterialMesh& cube,
                                           Array<render::RenderHandle>& removals) noexcept {
    const auto runContact = [&](ShadingModelSceneReadback& run) noexcept {
        run.kind = ShadingModelSceneKind::ContactShadows;
        RunShadingModelScene(
            device, allocator, handles, engineShaders, projectShaders, slots, content, cube,
            Span<const SceneInstance>(ContactShadowInstances, ContactShadowInstanceCount), false,
            true, removals, run);
    };
    const UniquePtr<ShadingModelSceneReadback> contactLightOffOwned = NewSceneReadback(allocator);
    ShadingModelSceneReadback& contactLightOff = *contactLightOffOwned;
    contactLightOff.contactLightOff = true;
    runContact(contactLightOff);
    const UniquePtr<ShadingModelSceneReadback> contactOffOwned = NewSceneReadback(allocator);
    ShadingModelSceneReadback& contactOff = *contactOffOwned;
    runContact(contactOff);
    struct ContactSceneRun {
        float length;
        bool worldSpace;
        float casting;
        float nonCasting;
    };
    const ContactSceneRun contactRuns[] = {
        {ContactSceneScreenLength, false, ContactSceneScreenCasting, ContactSceneScreenNonCasting},
        {ContactSceneWorldLength, true, ContactSceneWorldCasting, ContactSceneWorldNonCasting}};
    for (const ContactSceneRun& variant : contactRuns) {
        const UniquePtr<ShadingModelSceneReadback> contactOnOwned = NewSceneReadback(allocator);
        ShadingModelSceneReadback& contactOn = *contactOnOwned;
        contactOn.contactLength = variant.length;
        contactOn.contactWorldSpace = variant.worldSpace;
        contactOn.contactCastingIntensity = variant.casting;
        contactOn.contactNonCastingIntensity = variant.nonCasting;
        runContact(contactOn);
        CheckContactShadowScene(name, contactOn, contactOff, contactLightOff, allocator, &Check);
    }

    // 반투명 판(34.4절 RS10f): 판 없는 배경·광원 끈 배경, 켬 머티리얼, 끈 머티리얼, 광원 끈 + 끈
    // 머티리얼이다(카메라 쪽 directional, 광원 contact 길이 0).
    if (content.materials[static_cast<uint32>(TestMaterial::TranslucentContact)] == nullptr ||
        content.materials[static_cast<uint32>(TestMaterial::TranslucentContactOff)] == nullptr) {
        Check(false, "the test content has the scene T translucent contact shadow materials");
        return;
    }

    SceneInstance translucentInstances[ContactShadowTranslucentBackgroundCount + 1];
    for (uint32 index = 0; index <= ContactShadowTranslucentBackgroundCount; ++index) {
        translucentInstances[index] = ContactShadowTranslucentInstances[index];
    }

    // material이 Count면 판 없는 배경이다.
    const auto runTranslucent = [&](ShadingModelSceneReadback& run,
                                    TestMaterial material) noexcept {
        const bool slab = material != TestMaterial::Count;
        translucentInstances[ContactShadowTranslucentBackgroundCount].material = material;
        run.kind = ShadingModelSceneKind::ContactShadows;
        run.contactTranslucentLight = true;
        run.contactCastingIntensity = ContactSceneTranslucentCasting;
        run.contactNonCastingIntensity = ContactSceneTranslucentNonCasting;
        RunShadingModelScene(
            device, allocator, handles, engineShaders, projectShaders, slots, content, cube,
            Span<const SceneInstance>(translucentInstances,
                                      ContactShadowTranslucentBackgroundCount + (slab ? 1u : 0u)),
            false, true, removals, run);
    };
    const UniquePtr<ShadingModelSceneReadback> backgroundOwned = NewSceneReadback(allocator);
    ShadingModelSceneReadback& background = *backgroundOwned;
    runTranslucent(background, TestMaterial::Count);
    const UniquePtr<ShadingModelSceneReadback> backgroundLightOffOwned =
        NewSceneReadback(allocator);
    ShadingModelSceneReadback& backgroundLightOff = *backgroundLightOffOwned;
    backgroundLightOff.contactLightOff = true;
    runTranslucent(backgroundLightOff, TestMaterial::Count);
    const UniquePtr<ShadingModelSceneReadback> translucentLightOffOwned =
        NewSceneReadback(allocator);
    ShadingModelSceneReadback& translucentLightOff = *translucentLightOffOwned;
    translucentLightOff.contactLightOff = true;
    runTranslucent(translucentLightOff, TestMaterial::TranslucentContactOff);
    const UniquePtr<ShadingModelSceneReadback> translucentOffOwned = NewSceneReadback(allocator);
    ShadingModelSceneReadback& translucentOff = *translucentOffOwned;
    runTranslucent(translucentOff, TestMaterial::TranslucentContactOff);
    const UniquePtr<ShadingModelSceneReadback> translucentOnOwned = NewSceneReadback(allocator);
    ShadingModelSceneReadback& translucentOn = *translucentOnOwned;
    runTranslucent(translucentOn, TestMaterial::TranslucentContact);
    CheckTranslucentContactShadowScene(name, translucentOn, translucentOff, translucentLightOff,
                                       background, backgroundLightOff,
                                       ContactShadowTranslucentBackgroundCount, allocator, &Check);
}

// 콘텐츠 하나의 쿠킹을 열어 그 장면들을 그리고 대조한다. 실패는 failures에 더하고 콘텐츠마다 결과
// 한 줄을 출력한다. 쿠킹이 없거나 backend 형식이 없으면 [NOT RUN]과 원인을 출력한다.
void RunContentChecks(const char* name, graphics::Device& device, Allocator& allocator,
                      ModuleLoader& modules, SceneContent kind) noexcept {
    const bool testContent = kind == SceneContent::TestContent;
    const bool forwardSsrContent = kind == SceneContent::ForwardSsr;
    const char* contentName = testContent         ? "material scene"
                              : forwardSsrContent ? "forward ssr scene"
                                                  : "clear coat normal scene";
    const uint32 failuresBefore = failures;
    CookedSelfTestShaders& cooked = testContent ? CookedSelfTestShaders::TestContent()
                                    : forwardSsrContent
                                        ? CookedSelfTestShaders::ForwardSsrContent()
                                        : CookedSelfTestShaders::ClearCoatNormalContent();
    if (!cooked.IsReady()) {
        printf("  [NOT RUN] %s %s: %s\n", name, contentName, cooked.Reason());
        return;
    }

    if (!cooked.Cooks(device.Info().backend)) {
        printf("  [NOT RUN] %s %s: the cook has no shader format for this backend\n", name,
               contentName);
        return;
    }

    // 시험 콘텐츠 프로필의 shaderFormats는 Replace라 출시 backend를 복사해 둔다(Renderer 31.10절
    // RS8c2) — 엔진 쿠킹의 Windows 프로필 테이블과 같아야 한다.
    if (CookedSelfTestShaders& engineCook = CookedSelfTestShaders::Get(); engineCook.IsReady()) {
        Check(cooked.SameShippingBackends(engineCook),
              "the test content cook ships the engine profile backends and formats");
    }

    String root(allocator);
    String assignment(allocator);
    const bool found = (testContent         ? FindTestContentCook(root)
                        : forwardSsrContent ? FindForwardSsrCook(root)
                                            : FindClearCoatNormalCook(root)) &&
                       assignment.TryAppend("--set=asset.cooked_root=").IsOk() &&
                       assignment.TryAppend(root.View()).IsOk();
    HostSettings host(allocator);
    HostSettingsOptions boot;
    boot.modules = &modules;
    boot.registerModuleTypes = &RegisterCollisionTypes;
    char engineDir[MaxPathBytes] = {};
    if (auto engine = FindEngineDirectory(Span<char>(engineDir)); engine) {
        boot.engineDir = StringView(engineDir, engine.Value());
    }

    const StringView arguments[] = {assignment.View()};
    const bool configured = found && host.Initialize(boot).IsOk() &&
                            host.ApplyCommandLine(Span<const StringView>(arguments)).IsOk() &&
                            host.CompleteStartup().IsOk();
    Check(configured, "the test content cooked root setting is accepted");
    if (!configured) {
        return;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> removals(allocator);
    {
        render::EngineRenderResources resources(allocator);
        const bool shadersOpened = resources.Open(device, cooked.Host()).IsOk() &&
                                   resources.Shaders() != nullptr &&
                                   resources.ProjectShaders() != nullptr;
        Check(shadersOpened, "the test content cook opens its engine and project shader sets");
        const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
        EngineConfig config;
        config.modules = &modules;
        config.maxFrames = 1;
        config.settings = &host.Context();
        config.subsystems = Span<const EngineSubsystemType>(subsystems);
        config.registerTypes = &RegisterSandboxTypes;
        Engine engine(allocator);
        const bool initialized = shadersOpened && engine.Initialize(config).IsOk();
        Check(!shadersOpened || initialized, "the engine starts with the test content cook");
        EngineAssetsSubsystem* assets =
            initialized ? engine.GetSubsystem<EngineAssetsSubsystem>() : nullptr;
        if (assets != nullptr) {
            AssetManager& manager = assets->Manager();
            LoadedContent content(allocator);
            content.builtins = &resources.Builtins();
            Array<AssetLease> leases(allocator);
            const auto load = [&](AssetId id, TypeId type) noexcept -> const AssetLease* {
                AssetRequest request;
                request.id = id;
                request.expectedType = type;
                auto lease = manager.LoadBlocking(request, "MaterialSceneSelfTest");
                if (!lease || !leases.TryPushBack(Move(lease.Value()))) {
                    return nullptr;
                }

                return &leases[leases.Size() - 1];
            };

            // 시험 텍스처 셋(고정 id — TestContent 임포트: 체커, 마스크, 교체 체커)을 올린다.
            // ClearCoat 아래 법선 콘텐츠는 텍스처가 없다.
            const AssetId textureIds[] = {
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0001").Value(),
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0002").Value(),
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0003").Value()};
            constexpr usize CheckerTextureIndex = 0;
            constexpr usize SwapTextureIndex = 2;
            bool loaded =
                leases.TryEnsureCapacity(TestMaterialCount + 4 + IesSceneProfileCount).IsOk();
            const usize textureCount = testContent ? sizeof(textureIds) / sizeof(textureIds[0]) : 0;
            for (usize textureIndex = 0; textureIndex < textureCount; ++textureIndex) {
                const AssetLease* lease =
                    load(textureIds[textureIndex], GeneratedType<Texture>::Id());
                loaded = loaded && lease != nullptr;
                if (lease == nullptr) {
                    continue;
                }

                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    const ObjectAccessContext access = registry.OwnerAccess();
                    auto texture = registry.Resolve<Texture>(access, object);
                    auto package = registry.Resolve<Package>(access, lease->Package());
                    auto textureValue = texture ? texture.Value().Get()
                                                : Result<Texture*>::Failure(texture.Error());
                    auto packageValue = package ? package.Value().Get()
                                                : Result<Package*>::Failure(package.Error());
                    if (!textureValue || !packageValue) {
                        loaded = false;
                        return;
                    }

                    uint32 mips = 0;
                    graphics::ChannelSwizzle swizzle;
                    auto uploaded = UploadTexture(device, handles, allocator, *textureValue.Value(),
                                                  *packageValue.Value(), mips, swizzle);
                    loaded = loaded && uploaded.IsOk();
                    if (uploaded) {
                        const Texture& value = *textureValue.Value();
                        (void)content.textures.TryPushBack(UploadedTexture{
                            object, uploaded.Value(),
                            material::MaterialTextureExtent{value.platformData.sizeX,
                                                            value.platformData.sizeY, 1},
                            mips, swizzle});
                    }
                });
            }

            // 장면 P IES profile 셋(고정 id — TestContent Sources/Ies/import_ies.sh)을 올리고 쿠킹
            // texel(R16F 256² 한 mip)을 CPU 참조로 둔다(32.14.6절 RS9e3).
            const AssetId iesIds[IesSceneProfileCount] = {
                AssetId::TryParse("5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b101").Value(),
                AssetId::TryParse("5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b102").Value(),
                AssetId::TryParse("5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b103").Value()};
            Array<float> iesValueStorage[IesSceneProfileCount] = {
                Array<float>(allocator), Array<float>(allocator), Array<float>(allocator)};
            for (uint32 profile = 0; testContent && profile < IesSceneProfileCount; ++profile) {
                const AssetLease* lease = load(iesIds[profile], GeneratedType<Texture>::Id());
                loaded = loaded && lease != nullptr;
                if (lease == nullptr) {
                    printf("    IES profile %u was not loaded from the cook\n", profile);
                    continue;
                }

                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    const ObjectAccessContext access = registry.OwnerAccess();
                    auto texture = registry.Resolve<Texture>(access, object);
                    auto package = registry.Resolve<Package>(access, lease->Package());
                    auto textureValue = texture ? texture.Value().Get()
                                                : Result<Texture*>::Failure(texture.Error());
                    auto packageValue = package ? package.Value().Get()
                                                : Result<Package*>::Failure(package.Error());
                    if (!textureValue || !packageValue) {
                        loaded = false;
                        return;
                    }

                    const Texture& value = *textureValue.Value();
                    uint32 mips = 0;
                    graphics::ChannelSwizzle swizzle;
                    auto uploaded = UploadTexture(device, handles, allocator, value,
                                                  *packageValue.Value(), mips, swizzle);
                    PlatformTextureSource converted(allocator);
                    const bool made = MakePlatformTextureSource(value.platformData, &ReadBulk,
                                                                packageValue.Value(), converted)
                                          .IsOk();
                    const usize texels = usize{IesSceneProfileSide} * IesSceneProfileSide;
                    const bool r16 = made &&
                                     converted.source.format == graphics::PixelFormat::R16Float &&
                                     converted.source.width == IesSceneProfileSide &&
                                     converted.source.height == IesSceneProfileSide &&
                                     !converted.source.mips.IsEmpty() &&
                                     converted.source.mips[0].byteSize == texels * sizeof(uint16);
                    Check(uploaded.IsOk() && r16,
                          "scene P IES profile cooks to one R16F 256 x 256 mip and uploads");
                    if (!uploaded || !r16) {
                        loaded = false;
                        return;
                    }

                    // mip 0은 bulk이거나 상주 꼬리 안이다.
                    const render::CookedTextureMip& mip = converted.source.mips[0];
                    const Span<const uint8> bytes =
                        mip.bulk.Size() == mip.byteSize
                            ? mip.bulk
                            : converted.source.tail.Slice(static_cast<usize>(mip.tailOffset),
                                                          static_cast<usize>(mip.byteSize));
                    Array<float>& values = iesValueStorage[profile];
                    if (!values.TryResize(texels)) {
                        loaded = false;
                        return;
                    }

                    for (usize index = 0; index < texels; ++index) {
                        uint16 bits = 0;
                        platform::MemoryCopy(&bits, bytes.Data() + index * sizeof(uint16),
                                             sizeof(bits));
                        values[index] = Float16::FromBits(bits).ToFloat();
                    }

                    content.iesTextures[profile] =
                        UploadedTexture{object, uploaded.Value(),
                                        material::MaterialTextureExtent{
                                            value.platformData.sizeX, value.platformData.sizeY, 1},
                                        mips, swizzle};
                    content.iesValues[profile] = &values;
                });
            }

            // 콘텐츠의 시험 머티리얼을 경로로 찾아 읽는다(TestMaterial 범위 — 다른 콘텐츠의
            // 머티리얼은 null로 남고 FillMaterialAdds가 건너뛴다).
            const CookedManifest& manifest = assets->Manifest();
            content.clearCoatBottomNormal =
                (manifest.shaderSettings & CookedManifestShaderSettingClearCoatBottomNormal) != 0;
            content.irisNormal =
                (manifest.shaderSettings & CookedManifestShaderSettingIrisNormal) != 0;
            content.forwardScreenSpaceReflections =
                (manifest.shaderSettings &
                 CookedManifestShaderSettingForwardScreenSpaceReflections) != 0;
            for (uint32 index = 0; index < TestMaterialCount; ++index) {
                if (!ContentHasMaterial(kind, index)) {
                    continue;
                }

                AssetId id{};
                for (const CookedManifestEntry& entry : manifest.entries) {
                    if (entry.pathHint.View() == StringView(MaterialPaths[index])) {
                        id = entry.asset;
                    }
                }

                const AssetLease* lease =
                    id.IsNull() ? nullptr : load(id, GeneratedType<Material>::Id());
                loaded = loaded && lease != nullptr;
                if (lease == nullptr) {
                    printf("    material %s was not loaded from the cook\n", MaterialPaths[index]);
                    continue;
                }

                bool profilesLoaded = false;
                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    const ObjectAccessContext access = registry.OwnerAccess();
                    auto resolved = registry.Resolve<Material>(access, object);
                    auto value = resolved ? resolved.Value().Get()
                                          : Result<Material*>::Failure(resolved.Error());
                    content.materials[index] = value ? value.Value() : nullptr;
                    profilesLoaded =
                        content.materials[index] != nullptr &&
                        LoadMaterialProfiles(registry, access, object, allocator, index, content);
                });
                loaded = loaded && profilesLoaded;
                const Material* material = content.materials[index];
                loaded = loaded && material != nullptr;
                // referencedTextures 순 텍스처 handle이다(올린 텍스처 객체로 찾는다).
                for (usize slot = 0;
                     material != nullptr && slot < material->referencedTextures.Size(); ++slot) {
                    render::RenderTextureRef ref;
                    for (const UploadedTexture& texture : content.textures) {
                        if (texture.object == material->referencedTextures[slot]) {
                            ref = render::RenderTextureRef{texture.handle.slot};
                        }
                    }

                    loaded = loaded && !ref.slot.IsNull() &&
                             content.textureRefs[index].TryPushBack(ref).IsOk();
                }
            }

            // profile 추가는 profiles를 다 채운 뒤 만든다(settings가 그 원소를 가리킨다).
            for (usize profile = 0; loaded && profile < content.profiles.Size(); ++profile) {
                render::RenderSubsurfaceProfileAdd add;
                add.id = ProfileIdAt(profile);
                add.desc.settings = &content.profiles[profile].settings;
                loaded = content.profileAdds.TryPushBack(add).IsOk();
            }

            if (testContent && content.profiles.Size() != TestContentProfileCount) {
                printf("    the test materials reference %zu subsurface profiles, expected %zu\n",
                       content.profiles.Size(), TestContentProfileCount);
                loaded = false;
            }

            if (testContent && content.textures.Size() != SwapTextureIndex + 1) {
                printf("    %zu test textures were uploaded, expected %zu\n",
                       content.textures.Size(), SwapTextureIndex + 1);
                loaded = false;
            }

            if (loaded && testContent) {
                content.swapTexture =
                    render::RenderTextureRef{content.textures[SwapTextureIndex].handle.slot};
                content.checkerTexture = content.textures[CheckerTextureIndex];
            }

            // 엔진 기본 머티리얼(고정 id)을 읽는다.
            if (const AssetLease* lease =
                    load(EngineDefaultSurfaceMaterialId, GeneratedType<Material>::Id());
                lease != nullptr) {
                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
                    auto value = resolved ? resolved.Value().Get()
                                          : Result<Material*>::Failure(resolved.Error());
                    content.engineDefault = value ? value.Value() : nullptr;
                });
            }

            loaded = loaded && content.engineDefault != nullptr &&
                     content.engineDefault->referencedTextures.IsEmpty();
            Check(loaded, "the test materials and textures load from the cook and upload");
            MaterialMesh cube;
            MaterialMesh plane;
            const bool meshes =
                loaded &&
                MakeMaterialMesh(device, handles, allocator, render::BuiltinMesh::Cube, cube)
                    .IsOk() &&
                MakeMaterialMesh(device, handles, allocator, render::BuiltinMesh::Plane, plane)
                    .IsOk();
            Check(!loaded || meshes, "the material scene meshes are created");
            if (meshes && testContent) {
                // 실행 셋(30.5절 개정 149): prepass 켬, prepass 끔 + DBuffer 켬(Forward+ view는
                // prepass 강제 — Deferred만 base pass가 깊이를 쓴다), prepass·DBuffer 끔(Forward+도
                // base pass가 깊이를 쓰고 DBuffer decal을 그리지 않는다)이다.
                struct RunCase {
                    const char* label;
                    bool depthPrepass;
                    bool dbufferDecals;
                };
                const RunCase cases[] = {{"depth prepass", true, true},
                                         {"forced Forward+ prepass", false, true},
                                         {"no depth prepass", false, false}};
                SceneRun withPrepass(allocator);
                SceneRun forcedPrepass(allocator);
                SceneRun withoutPrepass(allocator);
                SceneRun* runs[] = {&withPrepass, &forcedPrepass, &withoutPrepass};
                for (usize index = 0; index < sizeof(runs) / sizeof(runs[0]); ++index) {
                    RunScene(device, allocator, handles, *resources.Shaders(),
                             *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                             content, cube, plane, cases[index].depthPrepass,
                             cases[index].dbufferDecals, removals, *runs[index]);
                    if (runs[index]->ok) {
                        CheckScene(cases[index].label, *runs[index], allocator);
                    }
                }

                // 나머지 두 실행의 깊이·장면 색은 prepass 켬 실행과 bit 단위로 같다(실패하면 어느
                // 실행인지 출력한다).
                for (usize index = 1; index < sizeof(runs) / sizeof(runs[0]); ++index) {
                    const SceneRun& other = *runs[index];
                    if (!withPrepass.ok || !other.ok) {
                        continue;
                    }

                    const bool sameDepth = withPrepass.depth.Size() == other.depth.Size() &&
                                           memcmp(withPrepass.depth.Data(), other.depth.Data(),
                                                  withPrepass.depth.Size()) == 0;
                    const bool sameColor = withPrepass.color.Size() == other.color.Size() &&
                                           memcmp(withPrepass.color.Data(), other.color.Data(),
                                                  withPrepass.color.Size()) == 0;
                    if (!sameDepth || !sameColor) {
                        printf("    %s run differs from the depth prepass run (depth %s, color "
                               "%s)\n",
                               cases[index].label, sameDepth ? "same" : "differs",
                               sameColor ? "same" : "differs");
                    }

                    Check(sameDepth,
                          "the depth is bit identical with and without the depth prepass");
                    Check(sameColor,
                          "the scene color is identical with and without the depth prepass");
                }
            }

            // 장면 E를 렌더러 표본 수 1과 4로 그린 두 실행을 대조한다(31.9절 RS8b3).
            if (meshes && testContent) {
                MsaaSceneReadback msaaSingle(allocator);
                MsaaSceneReadback msaaRun(allocator);
                const uint32 msaaSamples[] = {1, MsaaSceneSampleCount};
                MsaaSceneReadback* msaaReads[] = {&msaaSingle, &msaaRun};
                for (usize index = 0; index < 2; ++index) {
                    RunMsaaScene(device, allocator, handles, *resources.Shaders(),
                                 *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                                 content, cube, plane, msaaSamples[index], removals,
                                 *msaaReads[index]);
                }

                CheckMsaaScene(name, msaaSingle, msaaRun, &Check);
            }

            // 장면 F(masked coverage)를 렌더러 표본 수 1·2·4로 그려 대조한다(31.10절 RS8c1).
            if (meshes && testContent) {
                CoverageSceneReadback coverageRuns[CoverageSceneRunCount] = {
                    CoverageSceneReadback(allocator), CoverageSceneReadback(allocator),
                    CoverageSceneReadback(allocator)};
                for (uint32 index = 0; index < CoverageSceneRunCount; ++index) {
                    RunCoverageScene(
                        device, allocator, handles, *resources.Shaders(),
                        *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(), content,
                        plane, CoverageSceneSampleCounts[index], removals, coverageRuns[index]);
                }

                CheckCoverageScene(name, coverageRuns, &Check);
            }

            // 장면 S(반투명 scene 공급)를 렌더러 표본 수 1과 4로 그려 대조한다(28.7절 RS5f1).
            if (meshes && testContent) {
                const uint32 supplySamples[] = {1, MsaaSceneSampleCount};
                for (const uint32 supplySampleCount : supplySamples) {
                    SceneSupplyReadback supplyRun(allocator);
                    RunSceneSupplyScene(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, cube, plane,
                                        supplySampleCount, removals, supplyRun);
                    CheckSceneSupplyScene(name, supplyRun, &Check);
                }
            }

            // 장면 W(skinned 메시 — 38.5a절 RS12a): 영향 4·8 메시를 GPU skinning(pose·bind)과 CPU
            // skinning 정적 메시로 그려 대조한다.
            if (meshes && testContent) {
                const uint32 skinnedInfluences[] = {4, 8};
                const char* const skinnedLabels[] = {"4 influences", "8 influences"};
                for (uint32 variant = 0; variant < 2; ++variant) {
                    SkinnedSceneReadback gpuRun(allocator);
                    SkinnedSceneReadback cpuRun(allocator);
                    SkinnedSceneReadback bindRun(allocator);
                    const struct {
                        SkinnedSceneMode mode;
                        SkinnedSceneReadback* readback;
                    } skinnedRuns[] = {{SkinnedSceneMode::GpuPosed, &gpuRun},
                                       {SkinnedSceneMode::CpuPosed, &cpuRun},
                                       {SkinnedSceneMode::GpuBind, &bindRun}};
                    for (const auto& skinnedRun : skinnedRuns) {
                        RunSkinnedScene(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, plane,
                                        skinnedInfluences[variant], skinnedRun.mode, removals,
                                        *skinnedRun.readback);
                    }

                    CheckSkinnedScene(skinnedLabels[variant], gpuRun, cpuRun, bindRun, &Check);
                    if (variant != 0) {
                        continue;
                    }

                    // velocity run 셋(38.5b절 RS12b — 영향 4개): pose 바뀜은 깊이·색도 결정 pose
                    // CPU run과 같아야 한다.
                    const struct {
                        SkinnedSceneMode mode;
                        const char* label;
                        bool moving;
                    } velocityRuns[] = {
                        {SkinnedSceneMode::GpuPoseChange, "4 influences pose change", true},
                        {SkinnedSceneMode::GpuPoseTeleport, "4 influences pose teleport", false},
                        {SkinnedSceneMode::GpuPoseHeld, "4 influences pose held", false}};
                    for (const auto& velocityRun : velocityRuns) {
                        SkinnedSceneReadback run(allocator);
                        RunSkinnedScene(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, plane,
                                        skinnedInfluences[variant], velocityRun.mode, removals,
                                        run);
                        if (velocityRun.moving) {
                            CheckSkinnedScene(velocityRun.label, run, cpuRun, bindRun, &Check);
                        }

                        CheckSkinnedVelocity(velocityRun.label, run, skinnedInfluences[variant],
                                             FrontSign(),
                                             Vec3d(SkinnedSceneColumnX, 0.0, SkinnedSceneFloorZ),
                                             velocityRun.moving, false, allocator, &Check);
                    }

                    // morph run(38.5c절 RS12c — 영향 4개): GPU morph·skin이 CPU morph·skin 정적
                    // 메시와 같고 morph 없는 결정 pose run과 다른 픽셀이 충분하다. 가중치·pose가
                    // 바뀐 run은 velocity도 본다.
                    SkinnedSceneReadback morphRun(allocator);
                    SkinnedSceneReadback cpuMorphRun(allocator);
                    SkinnedSceneReadback morphChangeRun(allocator);
                    const struct {
                        SkinnedSceneMode mode;
                        SkinnedSceneReadback* readback;
                    } morphRuns[] = {{SkinnedSceneMode::GpuMorph, &morphRun},
                                     {SkinnedSceneMode::CpuMorph, &cpuMorphRun},
                                     {SkinnedSceneMode::GpuMorphChange, &morphChangeRun}};
                    for (const auto& run : morphRuns) {
                        RunSkinnedScene(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, plane,
                                        skinnedInfluences[variant], run.mode, removals,
                                        *run.readback);
                    }

                    CheckSkinnedScene("4 influences morph", morphRun, cpuMorphRun, gpuRun, &Check);
                    CheckSkinnedScene("4 influences morph change", morphChangeRun, cpuMorphRun,
                                      gpuRun, &Check);
                    // 투명 run 쌍(38.5d절 RS12d3 — 영향 4개).
                    SkinnedSceneReadback translucentRun(allocator);
                    SkinnedSceneReadback cpuTranslucentRun(allocator);
                    RunSkinnedScene(device, allocator, handles, *resources.Shaders(),
                                    *resources.ProjectShaders(),
                                    cooked.Host().SharedConstantSlots(), content, plane,
                                    skinnedInfluences[variant], SkinnedSceneMode::GpuTranslucent,
                                    removals, translucentRun);
                    RunSkinnedScene(device, allocator, handles, *resources.Shaders(),
                                    *resources.ProjectShaders(),
                                    cooked.Host().SharedConstantSlots(), content, plane,
                                    skinnedInfluences[variant], SkinnedSceneMode::CpuTranslucent,
                                    removals, cpuTranslucentRun);
                    CheckSkinnedTranslucent("4 influences translucent", translucentRun,
                                            cpuTranslucentRun, gpuRun, &Check);
                    CheckSkinnedVelocity("4 influences morph change", morphChangeRun,
                                         skinnedInfluences[variant], FrontSign(),
                                         Vec3d(SkinnedSceneColumnX, 0.0, SkinnedSceneFloorZ), true,
                                         true, allocator, &Check);
                    // 천 run(38.5e절 세부 RS12e3 — 영향 4개).
                    RunSkinnedClothScenes(device, allocator, handles, *resources.Shaders(),
                                          *resources.ProjectShaders(),
                                          cooked.Host().SharedConstantSlots(), content, plane,
                                          gpuRun, removals);
                }
            }

            // 장면 X(단순 요소 일반 경로 — 39.5a절 RS13a): 가림·Foreground·두께·점 크기.
            if (meshes && testContent) {
                SimpleSceneReadback simpleRun(allocator);
                RunSimpleElementScene(device, allocator, handles, *resources.Shaders(),
                                      *resources.ProjectShaders(),
                                      cooked.Host().SharedConstantSlots(), content, cube,
                                      SimpleSceneMode::Normal, removals, simpleRun);
                CheckSimpleScene(simpleRun, &Check);
                // 합성 run(39.5b절 RS13b): PC9b 디버그(디버그 그리기 빌드), PC9a 편집(에디터 view),
                // 에디터가 아닌 view의 편집 수집(PC9a 없음).
                const SimpleSceneMode compositeModes[] = {SimpleSceneMode::Debug,
                                                          SimpleSceneMode::Editor,
                                                          SimpleSceneMode::EditorOnGameView};
                for (const SimpleSceneMode compositeMode : compositeModes) {
                    if (compositeMode == SimpleSceneMode::Debug && !ROCKS_DEBUG_DRAWING) {
                        continue;
                    }

                    SimpleSceneReadback compositeRun(allocator);
                    RunSimpleElementScene(device, allocator, handles, *resources.Shaders(),
                                          *resources.ProjectShaders(),
                                          cooked.Host().SharedConstantSlots(), content, cube,
                                          compositeMode, removals, compositeRun);
                    CheckSimpleSceneComposite(simpleRun, compositeRun, compositeMode, &Check);
                }
            }

            // 장면 Y(볼륨 안개 — 40.5b절 VF2): 그림자 밖 열·그림자 속 열·끈 run·투명 판·구름
            // 그림자.
            if (meshes && testContent) {
                VolumetricFogSceneReadback fogRuns[] = {
                    VolumetricFogSceneReadback(allocator), VolumetricFogSceneReadback(allocator),
                    VolumetricFogSceneReadback(allocator), VolumetricFogSceneReadback(allocator),
                    VolumetricFogSceneReadback(allocator), VolumetricFogSceneReadback(allocator),
                    VolumetricFogSceneReadback(allocator), VolumetricFogSceneReadback(allocator),
                    VolumetricFogSceneReadback(allocator), VolumetricFogSceneReadback(allocator),
                    VolumetricFogSceneReadback(allocator)};
                const VolumetricFogSceneMode fogModes[] = {
                    VolumetricFogSceneMode::On,
                    VolumetricFogSceneMode::Off,
                    VolumetricFogSceneMode::Cut,
                    VolumetricFogSceneMode::NoConservativeDepth,
                    VolumetricFogSceneMode::LightFunction,
                    VolumetricFogSceneMode::Bicubic,
                    VolumetricFogSceneMode::Tricubic,
                    VolumetricFogSceneMode::Sky,
                    VolumetricFogSceneMode::SkyOverride,
                    VolumetricFogSceneMode::CloudShadow,
                    VolumetricFogSceneMode::CloudShadowNoVolumetric};
                constexpr uint32 fogRunCount = sizeof(fogModes) / sizeof(fogModes[0]);
                static_assert(fogRunCount == sizeof(fogRuns) / sizeof(fogRuns[0]),
                              "every scene Y mode has a readback");
                for (uint32 index = 0; index < fogRunCount; ++index) {
                    RunVolumetricFogScene(device, allocator, handles, *resources.Shaders(),
                                          *resources.ProjectShaders(),
                                          cooked.Host().SharedConstantSlots(), content, cube, plane,
                                          fogModes[index], removals, fogRuns[index]);
                }

                CheckVolumetricFogScene(fogRuns[0], fogRuns[1], &Check);
                // 시간 재투영·보수 깊이(40.5c절 VF3).
                CheckVolumetricFogTemporal(fogRuns[0], fogRuns[2], fogRuns[3], &Check);
                // 광원 함수(40.5d절 VF4).
                CheckVolumetricFogLightFunction(fogRuns[0], fogRuns[4], &Check);
                // 적분 결과 필터(43.5g절 BW6a).
                CheckVolumetricFogFiltering(fogRuns[0], fogRuns[5], fogRuns[6], &Check);
                // sky 항·덮어쓰기 색(40.5b절 VF2r).
                CheckVolumetricFogSky(fogRuns[0], fogRuns[7], fogRuns[8], &Check);
                // 구름 그림자(44.5d절 VC4b4).
                CheckVolumetricFogCloudShadow(fogRuns[0], fogRuns[9], fogRuns[10], &Check);
            }

            // 장면 LF(지역 안개 볼륨 — 40.5e절 LFV1·40.5f절 LFV2): 볼륨 하나·겹침·우선순위·빈
            // tile·height fog 위·볼륨 안개 주입.
            if (testContent) {
                RunLocalFogVolumeScenes(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, removals);
            }

            // 장면 LS(광선 축 — 40.5g절 LS1b): 가림·bloom·카메라 뒤·설정 끔·Unlit.
            if (meshes && testContent) {
                RunLightShaftScenes(device, allocator, handles, *resources.Shaders(),
                                    *resources.ProjectShaders(),
                                    cooked.Host().SharedConstantSlots(), content, cube, removals);
            }

            // 장면 VV(볼륨 머티리얼 voxel화 — 40.5i절 VF5): 상자 없음·상자·숨긴 상자.
            if (meshes && testContent) {
                VolumeMaterialSceneReadback volumeRuns[] = {VolumeMaterialSceneReadback(allocator),
                                                            VolumeMaterialSceneReadback(allocator),
                                                            VolumeMaterialSceneReadback(allocator)};
                const VolumeMaterialSceneMode volumeModes[] = {VolumeMaterialSceneMode::NoBox,
                                                               VolumeMaterialSceneMode::Box,
                                                               VolumeMaterialSceneMode::HiddenBox};
                static_assert(sizeof(volumeModes) / sizeof(volumeModes[0]) ==
                              VolumeMaterialSceneRunCount);
                for (uint32 index = 0; index < VolumeMaterialSceneRunCount; ++index) {
                    RunVolumeMaterialScene(device, allocator, handles, *resources.Shaders(),
                                           *resources.ProjectShaders(),
                                           cooked.Host().SharedConstantSlots(), content, cube,
                                           volumeModes[index], removals, volumeRuns[index]);
                }

                CheckVolumeMaterialScene(volumeRuns, &Check);
            }

            // 장면 HV(이종 볼륨 — 47.5b–47.5f절): 없음·볼륨·show flag 끔·Forward+·숨김·캐시
            // 끔·투과율 캐시·축소 2·그림자 켬·끔(바닥 cube)·AVSM 둘·반투명 판 앞 합성 끔·켬·
            // AVSM 카메라 맵·겹친 볼륨·preshading 둘.
            if (meshes && testContent) {
                HeterogeneousVolumeSceneReadback heterogeneousRuns[] = {
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator),
                    HeterogeneousVolumeSceneReadback(allocator)};
                const HeterogeneousVolumeSceneMode heterogeneousModes[] = {
                    HeterogeneousVolumeSceneMode::NoVolume,
                    HeterogeneousVolumeSceneMode::Volume,
                    HeterogeneousVolumeSceneMode::ShowFlagOff,
                    HeterogeneousVolumeSceneMode::ForwardPlus,
                    HeterogeneousVolumeSceneMode::Hidden,
                    HeterogeneousVolumeSceneMode::LightingCacheOff,
                    HeterogeneousVolumeSceneMode::TransmittanceCache,
                    HeterogeneousVolumeSceneMode::Downsampled,
                    HeterogeneousVolumeSceneMode::Shadow,
                    HeterogeneousVolumeSceneMode::ShadowOff,
                    HeterogeneousVolumeSceneMode::ShadowAvsm,
                    HeterogeneousVolumeSceneMode::SelfShadowAvsm,
                    HeterogeneousVolumeSceneMode::TranslucentFront,
                    HeterogeneousVolumeSceneMode::TranslucentFrontComposite,
                    HeterogeneousVolumeSceneMode::TranslucentFrontAvsm,
                    HeterogeneousVolumeSceneMode::OverlappingVolumes,
                    HeterogeneousVolumeSceneMode::Preshading,
                    HeterogeneousVolumeSceneMode::PreshadingR16,
                    HeterogeneousVolumeSceneMode::VoxelGridShadow,
                    HeterogeneousVolumeSceneMode::VoxelGridCameraMap};
                static_assert(sizeof(heterogeneousModes) / sizeof(heterogeneousModes[0]) ==
                              HeterogeneousVolumeSceneRunCount);
                for (uint32 index = 0; index < HeterogeneousVolumeSceneRunCount; ++index) {
                    RunHeterogeneousVolumeScene(
                        device, allocator, handles, *resources.Shaders(),
                        *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(), content,
                        cube, heterogeneousModes[index], removals, heterogeneousRuns[index]);
                }

                CheckHeterogeneousVolumeScene(heterogeneousRuns, &Check);
            }

            // 장면 CL·CS(볼륨 구름 — 44.5b–44.5d절): readback 배열이 커서 따로 부른다(이 함수의
            // stack frame에 남으면 뒤 장면의 깊은 호출 — lavapipe shader JIT — 에서 stack이
            // 넘친다).
            if (meshes && testContent) {
                RunVolumetricCloudScenes(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube, removals);
            }

            // 장면 Z(view 출력 대상 — 41.6a절 RS14a): 전체·분할·지우기.
            if (meshes && testContent) {
                ViewportTargetReadback viewportRun(allocator);
                RunViewportTargetScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube, removals, viewportRun);
                CheckViewportTargetScene(viewportRun, &Check);
                // 장면 lane 경로(41.6c절 RS14c): LaneSceneRenderer → SceneLaneRenderer = 직접 경로.
                RunSceneLaneChecks(name, device, allocator, cooked.Host(), &Check);
            }

            // 장면 VM(편집 보기 모드 — 42.5a절 RN6a): Unlit = 확산 + 0.45·F0 + 발광, gamma만.
            if (meshes && testContent) {
                ViewModeSceneReadback viewModeRun(allocator);
                RunViewModeScene(device, allocator, handles, *resources.Shaders(),
                                 *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                                 content, cube, removals, viewModeRun);
                CheckViewModeScene(viewModeRun, &Check);
                // 장면 VO(보기 모드 재정의 — 42.5b절 RN6b): Detail Lighting·Lighting
                // Only·Reflections.
                ViewOverrideSceneReadback viewOverrideRun(allocator);
                RunViewOverrideScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube, removals, viewOverrideRun);
                CheckViewOverrideScene(viewOverrideRun, &Check);
                // 장면 VW(편집 Wireframe — 42.5c절 RN6c).
                WireframeSceneReadback wireframeRun(allocator);
                RunWireframeScene(device, allocator, handles, *resources.Shaders(),
                                  *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                                  content, cube, removals, wireframeRun);
                CheckWireframeScene(wireframeRun, &Check);
                // 장면 PR(Project 집합 교체 — MaterialSystem 11.6절 MDS-3 세부).
                RunProjectSwapScene(device, allocator, handles, *resources.Shaders(),
                                    *resources.ProjectShaders(), cooked.Host(),
                                    resources.FormatId(), content, cube, removals);
                // 장면 ES(엔진 집합 교체 — Renderer 23.10절 RS0b6).
                RunEngineSwapScene(device, allocator, handles, *resources.ProjectShaders(),
                                   cooked.Host(), resources.FormatId(), content, cube, removals);
            }

            // 장면 SC(whole-scene 그림자 캐시 — 43.5c절 BW3a): 캐시 켬·끔 run의 atlas·화면이 같다.
            if (meshes && testContent) {
                ShadowCacheSceneReadback cachedRun(allocator);
                ShadowCacheSceneReadback uncachedRun(allocator);
                ShadowCacheSceneReadback* const shadowRuns[] = {&cachedRun, &uncachedRun};
                for (ShadowCacheSceneReadback* shadowRun : shadowRuns) {
                    RunShadowCacheScene(device, allocator, handles, *resources.Shaders(),
                                        *resources.ProjectShaders(),
                                        cooked.Host().SharedConstantSlots(), content, cube, plane,
                                        shadowRun == &cachedRun, removals, *shadowRun);
                }

                CheckShadowCacheScene(cachedRun, uncachedRun, &Check);
            }

            // 장면 SK(실시간 sky light capture 시간 분할 — 43.5e절 BW4): 한 바퀴 뒤 시간 분할
            // cube가 한 프레임 capture와 같다.
            if (testContent) {
                SkyTimeSliceSceneReadback slicedRun(allocator);
                SkyTimeSliceSceneReadback wholeRun(allocator);
                SkyTimeSliceSceneReadback* const skyRuns[] = {&slicedRun, &wholeRun};
                for (SkyTimeSliceSceneReadback* skyRun : skyRuns) {
                    RunSkyTimeSliceScene(device, allocator, handles, *resources.Shaders(),
                                         *resources.ProjectShaders(),
                                         cooked.Host().SharedConstantSlots(), content,
                                         skyRun == &slicedRun, removals, *skyRun);
                }

                CheckSkyTimeSliceScene(slicedRun, wholeRun, &Check);
            }

            // 장면 VR(voxel 시간 분할 재조명 — 36.6b절 BW5b): 예산만큼 나눠 다시 주입하고, 대기가
            // 빈 프레임의 radiance가 CPU 주입 참조와 맞는다.
            if (meshes && testContent) {
                // 정적 run과 동적 run(옮기는 상자가 Movable — 36.6c절 BW5c)이다.
                const bool movableRuns[] = {false, true};
                for (const bool movableBox : movableRuns) {
                    VoxelRelightSceneReadback relightRun(allocator);
                    RunVoxelRelightScene(device, allocator, handles, *resources.Shaders(),
                                         *resources.ProjectShaders(),
                                         cooked.Host().SharedConstantSlots(), content, cube, plane,
                                         movableBox, removals, relightRun);
                    CheckVoxelRelightScene(name, relightRun, &Check);
                }
            }

            // noise LUT 장면을 그려 UE 식과 대조한다(MaterialSystem 6.13절 MS2f3).
            if (meshes && testContent) {
                NoiseSceneReadback noiseRun(allocator);
                RunNoiseScene(device, allocator, handles, *resources.Shaders(),
                              *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                              content, plane, removals, noiseRun);
                CheckNoiseScene(noiseRun, &Check);
            }

            // 장면 G(shading model — GBuffer D 모델 넷)를 그려 대조한다(32.3절 RS9a1).
            if (meshes && testContent) {
                CheckShadingModelReferenceGolden(&Check);
                CheckSubsurfaceShrunkPositionGolden(&Check);
                CheckPointCrossFaceGolden(&Check);
                const UniquePtr<ShadingModelSceneReadback> shadingRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& shadingRun = *shadingRunOwned;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), true, true,
                    removals, shadingRun);
                CheckShadingModelScene(name, shadingRun, allocator, &Check);
                CheckShadingModelIndirect(name, shadingRun, allocator);
                ShadingModelOverlapReadback overlapRun(allocator);
                RunShadingModelOverlap(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube, removals, overlapRun);
                CheckShadingModelOverlap(name, overlapRun, &Check);
                // 장면 G holdout 판(46.5절 HO2 — primitive alpha holdout)이다.
                RunAlphaHoldoutScenes(name, device, allocator, handles, *resources.Shaders(),
                                      *resources.ProjectShaders(),
                                      cooked.Host().SharedConstantSlots(), content, cube, removals);
                // 장면 EH(46.6절 HO3 — 하늘 대기·height fog holdout)다.
                RunEnvironmentHoldoutScenes(name, device, allocator, handles, *resources.Shaders(),
                                            *resources.ProjectShaders(),
                                            cooked.Host().SharedConstantSlots(), content, cube,
                                            removals);
                // 장면 TH(46.7절 HO4 — 반투명 holdout)다.
                RunTranslucentHoldoutScenes(name, device, allocator, handles, *resources.Shaders(),
                                            *resources.ProjectShaders(),
                                            cooked.Host().SharedConstantSlots(), content, cube,
                                            removals);
                // 장면 N(장면 G 큐브, point 광원이 캡슐 — 32.14절 RS9e1)이다. 그림자 프레임은
                // 대조하지 않는다.
                const UniquePtr<ShadingModelSceneReadback> capsuleRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& capsuleRun = *capsuleRunOwned;
                capsuleRun.kind = ShadingModelSceneKind::Capsule;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), false,
                    false, removals, capsuleRun);
                CheckAreaLightScene(name, shadingRun, capsuleRun, &Check);
                // 장면 O(point 자리에 rect light — 32.14절 RS9e2b, 그림자 프레임 포함)와 barn door
                // 판이다.
                const UniquePtr<ShadingModelSceneReadback> rectRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& rectRun = *rectRunOwned;
                rectRun.kind = ShadingModelSceneKind::Rect;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), false,
                    true, removals, rectRun);
                CheckAreaLightScene(name, shadingRun, rectRun, &Check);
                const UniquePtr<ShadingModelSceneReadback> barnRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& barnRun = *barnRunOwned;
                barnRun.kind = ShadingModelSceneKind::RectBarnDoor;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), false,
                    false, removals, barnRun);
                CheckAreaLightScene(name, rectRun, barnRun, &Check);
                // 장면 O 텍스처 판(rect source texture 체커 — 32.14.5절 RS9e2c)과 그 배율·offset
                // 판이다.
                const UniquePtr<ShadingModelSceneReadback> textureRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& textureRun = *textureRunOwned;
                textureRun.kind = ShadingModelSceneKind::RectTexture;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), false,
                    false, removals, textureRun);
                CheckAreaLightScene(name, rectRun, textureRun, &Check);
                const UniquePtr<ShadingModelSceneReadback> scaledRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& scaledRun = *scaledRunOwned;
                scaledRun.kind = ShadingModelSceneKind::RectTextureScaled;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount), false,
                    false, removals, scaledRun);
                CheckAreaLightScene(name, textureRun, scaledRun, &Check);
                // 장면 P(IES light profile — 32.14.6절 RS9e3): point·spot·rect에 서로 다른 profile,
                // spot은 IES 없는 비교 판이 있다.
                if (content.iesValues[0] != nullptr) {
                    const ShadingModelSceneKind iesKinds[] = {
                        ShadingModelSceneKind::IesPoint, ShadingModelSceneKind::Spot,
                        ShadingModelSceneKind::IesSpot, ShadingModelSceneKind::IesRect};
                    const UniquePtr<ShadingModelSceneReadback> spotRunOwned =
                        NewSceneReadback(allocator);
                    ShadingModelSceneReadback& spotRun = *spotRunOwned;
                    for (const ShadingModelSceneKind iesKind : iesKinds) {
                        const UniquePtr<ShadingModelSceneReadback> iesRunOwned =
                            NewSceneReadback(allocator);
                        ShadingModelSceneReadback& iesRun = *iesRunOwned;
                        ShadingModelSceneReadback& run =
                            iesKind == ShadingModelSceneKind::Spot ? spotRun : iesRun;
                        run.kind = iesKind;
                        RunShadingModelScene(
                            device, allocator, handles, *resources.Shaders(),
                            *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                            content, cube,
                            Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount),
                            false, false, removals, run);
                        const ShadingModelSceneReadback& comparison =
                            iesKind == ShadingModelSceneKind::IesSpot   ? spotRun
                            : iesKind == ShadingModelSceneKind::IesRect ? rectRun
                                                                        : shadingRun;
                        CheckAreaLightScene(name, comparison, run, &Check);
                    }

                    // 장면 Q(광원 함수 — 32.14.7절 RS9e4): point·spot·rect·fade 판과 비호환 판이다.
                    if (content
                            .materials[static_cast<uint32>(TestMaterial::LightFunctionPattern)] !=
                        nullptr) {
                        const UniquePtr<ShadingModelSceneReadback> functionSpotRunOwned =
                            NewSceneReadback(allocator);
                        ShadingModelSceneReadback& functionSpotRun = *functionSpotRunOwned;
                        const ShadingModelSceneKind functionKinds[] = {
                            ShadingModelSceneKind::LightFunctionPoint,
                            ShadingModelSceneKind::LightFunctionSpot,
                            ShadingModelSceneKind::LightFunctionRect,
                            ShadingModelSceneKind::LightFunctionFade,
                            ShadingModelSceneKind::LightFunctionIncompatible};
                        for (const ShadingModelSceneKind functionKind : functionKinds) {
                            const UniquePtr<ShadingModelSceneReadback> functionRunOwned =
                                NewSceneReadback(allocator);
                            ShadingModelSceneReadback& functionRun = *functionRunOwned;
                            ShadingModelSceneReadback& run =
                                functionKind == ShadingModelSceneKind::LightFunctionSpot
                                    ? functionSpotRun
                                    : functionRun;
                            run.kind = functionKind;
                            RunShadingModelScene(
                                device, allocator, handles, *resources.Shaders(),
                                *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                                content, cube,
                                Span<const SceneInstance>(ShadingModelCubes, ShadingModelCubeCount),
                                false, false, removals, run);
                            const ShadingModelSceneReadback& comparison =
                                functionKind == ShadingModelSceneKind::LightFunctionPoint
                                    ? shadingRun
                                : functionKind == ShadingModelSceneKind::LightFunctionRect ? rectRun
                                : functionKind == ShadingModelSceneKind::LightFunctionFade
                                    ? functionSpotRun
                                    : spotRun;
                            CheckAreaLightScene(name, comparison, run, &Check);
                        }
                    }

                    // 장면 R(screen-space 반사 — 34.2절 RS10b·RS10b2): 끈 비교 판과 (품질 상한,
                    // 후처리 품질) = (3, 50) Medium 거울(기본)·(1, 50) Low·(3, 60) High·(4, 80)
                    // Epic(여러 ray GGX)이다.
                    if (content.materials[static_cast<uint32>(TestMaterial::SsrMirror)] !=
                        nullptr) {
                        const UniquePtr<ShadingModelSceneReadback> ssrOffOwned =
                            NewSceneReadback(allocator);
                        ShadingModelSceneReadback& ssrOff = *ssrOffOwned;
                        ssrOff.kind = ShadingModelSceneKind::ScreenSpaceReflections;
                        ssrOff.ssrCvarQuality = 0;
                        RunShadingModelScene(
                            device, allocator, handles, *resources.Shaders(),
                            *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                            content, cube,
                            Span<const SceneInstance>(ScreenSpaceReflectionInstances,
                                                      ScreenSpaceReflectionInstanceCount),
                            false, false, removals, ssrOff);
                        CheckContactShadowObjectBits(name, ssrOff);
                        struct SsrSceneRun {
                            uint32 cvar;
                            float post;
                        };
                        constexpr float DefaultPost =
                            render::PostSettings::DefaultScreenSpaceReflectionQuality;
                        const SsrSceneRun runs[] = {
                            {render::DefaultScreenSpaceReflectionQuality, DefaultPost},
                            {1u, DefaultPost},
                            {3u, render::ScreenSpaceReflectionHighThreshold},
                            {render::MaxScreenSpaceReflectionQuality,
                             render::ScreenSpaceReflectionEpicThreshold}};
                        for (const SsrSceneRun& run : runs) {
                            const UniquePtr<ShadingModelSceneReadback> ssrOnOwned =
                                NewSceneReadback(allocator);
                            ShadingModelSceneReadback& ssrOn = *ssrOnOwned;
                            ssrOn.kind = ShadingModelSceneKind::ScreenSpaceReflections;
                            ssrOn.ssrCvarQuality = run.cvar;
                            ssrOn.ssrPostQuality = run.post;
                            RunShadingModelScene(
                                device, allocator, handles, *resources.Shaders(),
                                *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                                content, cube,
                                Span<const SceneInstance>(ScreenSpaceReflectionInstances,
                                                          ScreenSpaceReflectionInstanceCount),
                                false, false, removals, ssrOn);
                            CheckScreenSpaceReflectionScene(name, ssrOn, ssrOff, allocator, &Check);
                            CheckScreenSpaceReflectionComposite(name, ssrOn, ssrOff, allocator);
                        }

                        // 시간 필터 판(34.4절 RS10c): AA 없는 Deferred view, Medium이다. 추적
                        // 대조는 TAA 판들이 했다(이 판의 추적 색은 반사 합성 전 장면 색이라
                        // readback이 없다) — 필터 출력과 그것을 입력으로 한 합성을 대조한다.
                        const UniquePtr<ShadingModelSceneReadback> ssrTemporalRunOwned =
                            NewSceneReadback(allocator);
                        ShadingModelSceneReadback& ssrTemporalRun = *ssrTemporalRunOwned;
                        ssrTemporalRun.kind = ShadingModelSceneKind::ScreenSpaceReflections;
                        ssrTemporalRun.ssrCvarQuality = render::DefaultScreenSpaceReflectionQuality;
                        ssrTemporalRun.ssrTemporalView = true;
                        RunShadingModelScene(
                            device, allocator, handles, *resources.Shaders(),
                            *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(),
                            content, cube,
                            Span<const SceneInstance>(ScreenSpaceReflectionInstances,
                                                      ScreenSpaceReflectionInstanceCount),
                            false, false, removals, ssrTemporalRun);
                        CheckScreenSpaceReflectionTemporalScene(name, ssrTemporalRun, allocator,
                                                                &Check);
                        CheckScreenSpaceReflectionComposite(name, ssrTemporalRun, ssrOff,
                                                            allocator);
                    }

                    // 장면 T(contact shadow — 34.2절 RS10e2)다.
                    if (content.materials[static_cast<uint32>(TestMaterial::Subsurface)] !=
                        nullptr) {
                        RunContactShadowScenes(name, device, allocator, handles,
                                               *resources.Shaders(), *resources.ProjectShaders(),
                                               cooked.Host().SharedConstantSlots(), content, cube,
                                               removals);
                    }

                    // 장면 V(voxel AO — 36.4a절 VC3b)다.
                    RunVoxelConeTracingScene(name, device, allocator, handles, *resources.Shaders(),
                                             *resources.ProjectShaders(),
                                             cooked.Host().SharedConstantSlots(), content, cube,
                                             removals);

                    // 장면 U(간접광 배율·GI 요청 — 35.4절 RS11a)다.
                    RunIndirectLightingScenes(name, device, allocator, handles,
                                              *resources.Shaders(), *resources.ProjectShaders(),
                                              cooked.Host().SharedConstantSlots(), content, cube,
                                              removals);
                }
            }

            // 장면 I(subsurface profile — GBuffer D 행·문턱·atlas)를 그려 대조한다(32.6.12절
            // RS9b1b4b).
            if (meshes && testContent) {
                const UniquePtr<ShadingModelSceneReadback> profileRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& profileRun = *profileRunOwned;
                profileRun.kind = ShadingModelSceneKind::SubsurfaceProfile;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(SubsurfaceProfileCubes, SubsurfaceProfileCubeCount),
                    false, false, removals, profileRun);
                CheckSubsurfaceProfileScene(name, profileRun, &Check);
                CheckShadingModelIndirect(name, profileRun, allocator);
                CheckSubsurfaceTransmission(name, profileRun, &Check);
                CheckSubsurfaceTiles(name, profileRun, allocator, &Check);
                CheckSubsurfaceSeparable(name, profileRun, allocator, &Check);
                CheckSubsurfaceBurley(name, profileRun, allocator, &Check);
            }

            // 장면 J(Eye — TangentOutput 출력 큐브와 출력 없는 큐브, 그림자 프레임)를 그려 대조한다
            // (32.10절 RS9b5a).
            if (meshes && testContent) {
                const UniquePtr<ShadingModelSceneReadback> eyeRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& eyeRun = *eyeRunOwned;
                eyeRun.kind = ShadingModelSceneKind::Eye;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(EyeCubes, EyeCubeCount), false, true,
                                     removals, eyeRun);
                CheckEyeScene(name, eyeRun, &Check);
                CheckShadingModelIndirect(name, eyeRun, allocator);
                // 장면 K(Hair — 큐브 둘, 그림자 프레임, 32.11절 RS9c)다.
                const UniquePtr<ShadingModelSceneReadback> hairRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& hairRun = *hairRunOwned;
                hairRun.kind = ShadingModelSceneKind::Hair;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(HairCubes, HairCubeCount), false,
                                     true, removals, hairRun);
                CheckHairScene(name, hairRun, &Check);
                CheckShadingModelIndirect(name, hairRun, allocator);
                // 장면 L(ThinTranslucent — 배경만 한 번, 배경 + ThinTranslucent 큐브 한 번, 32.12절
                // RS9d2)이다.
                const UniquePtr<ShadingModelSceneReadback> thinBackdropOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& thinBackdrop = *thinBackdropOwned;
                thinBackdrop.kind = ShadingModelSceneKind::ThinTranslucent;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(ThinCubes, ThinCubeBackdropCount),
                                     false, false, removals, thinBackdrop);
                const UniquePtr<ShadingModelSceneReadback> thinRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& thinRun = *thinRunOwned;
                thinRun.kind = ShadingModelSceneKind::ThinTranslucent;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(ThinCubes, ThinCubeCount), false,
                                     false, removals, thinRun);
                CheckThinTranslucentScene(name, thinBackdrop, thinRun, &Check);
                CheckThinTranslucentIndirect(name, thinBackdrop, thinRun, allocator);
                // 장면 M(SingleLayerWater — 배경만 한 번, 배경 + 물 큐브 한 번, 32.13절
                // RS9d3a)이다.
                const UniquePtr<ShadingModelSceneReadback> waterBackdropOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& waterBackdrop = *waterBackdropOwned;
                waterBackdrop.kind = ShadingModelSceneKind::Water;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(WaterCubes, WaterCubeBackdropCount),
                                     false, false, removals, waterBackdrop);
                const UniquePtr<ShadingModelSceneReadback> waterRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& waterRun = *waterRunOwned;
                waterRun.kind = ShadingModelSceneKind::Water;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(WaterCubes, WaterCubeCount), false,
                                     false, removals, waterRun);
                CheckWaterScene(name, waterBackdrop, waterRun, allocator);
                if (waterRun.deferredCustomData) {
                    CheckWaterGBuffer(name, waterRun, &Check);
                }
            }

            // 장면 H(ClearCoat 아래 법선 — 출력 큐브와 출력 없는 큐브)를 그려 대조한다(32.4절
            // RS9a2b2).
            if (meshes && kind == SceneContent::ClearCoatNormal) {
                const UniquePtr<ShadingModelSceneReadback> normalRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& normalRun = *normalRunOwned;
                normalRun.kind = ShadingModelSceneKind::ClearCoatNormal;
                RunShadingModelScene(
                    device, allocator, handles, *resources.Shaders(), *resources.ProjectShaders(),
                    cooked.Host().SharedConstantSlots(), content, cube,
                    Span<const SceneInstance>(ClearCoatNormalCubes, ClearCoatNormalCubeCount),
                    false, false, removals, normalRun);
                CheckClearCoatNormalScene(name, normalRun, &Check);
                CheckShadingModelIndirect(name, normalRun, allocator);
                // 장면 J 켬 갈래(32.10.4절 RS9b5b — 같은 프로젝트가 Eye 홍채 법선도 켠다)다.
                const UniquePtr<ShadingModelSceneReadback> irisRunOwned =
                    NewSceneReadback(allocator);
                ShadingModelSceneReadback& irisRun = *irisRunOwned;
                irisRun.kind = ShadingModelSceneKind::Eye;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(EyeIrisNormalCubes, EyeCubeCount),
                                     false, true, removals, irisRun);
                Check(irisRun.irisNormal,
                      "the scene J settings cook enables the iris normal setting");
                CheckEyeScene(name, irisRun, &Check);
                CheckShadingModelIndirect(name, irisRun, allocator);
            }

            // 장면 R Forward+ SSR 판(34.4절 RS10d2·RS10d3 — Forward+ SSR 켬 콘텐츠): Forward+
            // view TAA(추적 색 TAA history)와 AA 없음(장면 색 추출 — 세기 ≤ 0.4, noise 0)이다.
            const bool forwardTemporalModes[] = {true, false};
            for (const bool forwardTemporal : forwardTemporalModes) {
                if (!meshes || !forwardSsrContent) {
                    break;
                }

                const UniquePtr<ShadingModelSceneReadback> forwardRunOwned =
                    NewSceneReadback(allocator);

                ShadingModelSceneReadback& forwardRun = *forwardRunOwned;
                forwardRun.kind = ShadingModelSceneKind::ScreenSpaceReflections;
                forwardRun.ssrCvarQuality = render::DefaultScreenSpaceReflectionQuality;
                forwardRun.ssrForwardView = true;
                forwardRun.ssrForwardTemporalAA = forwardTemporal;
                RunShadingModelScene(device, allocator, handles, *resources.Shaders(),
                                     *resources.ProjectShaders(),
                                     cooked.Host().SharedConstantSlots(), content, cube,
                                     Span<const SceneInstance>(ScreenSpaceReflectionInstances,
                                                               ScreenSpaceReflectionInstanceCount),
                                     false, false, removals, forwardRun);
                CheckForwardScreenSpaceReflectionScene(name, forwardRun, allocator);
            }

            const render::RenderHandle meshHandles[] = {cube.vertices,  cube.basis,  cube.indices,
                                                        plane.vertices, plane.basis, plane.indices};
            for (const render::RenderHandle handle : meshHandles) {
                RetireHandle(device, handles, handle, removals);
            }

            for (const UploadedTexture& texture : content.textures) {
                RetireHandle(device, handles, texture.handle, removals);
            }

            for (const UploadedTexture& texture : content.iesTextures) {
                RetireHandle(device, handles, texture.handle, removals);
            }

            leases.Clear();
        }

        resources.Retire(device);
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the material scene");
    for (const render::RenderHandle handle : removals) {
        Check(handles.Remove(handle).IsOk(), "retired handles are removed after the GPU finishes");
    }

    Check(device.ValidationErrorCount() == validationBefore,
          "no validation errors from the material scene");
    printf("  [%s] %s %s: cooked test materials draw and match the CPU reference\n",
           failures == failuresBefore ? "PASS" : "FAIL", name, contentName);
}

} // namespace

uint32 RunMaterialSceneChecks(const char* name, graphics::Device& device, Allocator& allocator,
                              ModuleLoader& modules) noexcept {
    failures = 0;
    backendName = name;
    RunContentChecks(name, device, allocator, modules, SceneContent::TestContent);
    RunContentChecks(name, device, allocator, modules, SceneContent::ClearCoatNormal);
    RunContentChecks(name, device, allocator, modules, SceneContent::ForwardSsr);
    return failures;
}

} // namespace sandbox
