#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UiMaterialShaders.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 묶음 판정 시험이다(Docs/Design/Renderer 23.3절 RS0b1): Project 라이브러리에 머티리얼
// 묶음 항목을 메모리로 만들어 base pass 타입은 늘, depth pass 타입은 traits가 요구할 때만 있어야
// 함을 본다. base pass는 라이브러리 렌더 경로(25.2절)의 타입만 요구한다.
using namespace rocks;
namespace material_bundle_tests_file {

using rocks::render::testing::RecordingDevice;

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

constexpr uint64 Bundle = 11;
constexpr uint8 Code[] = {1, 2, 3, 4};

// 라이브러리의 정적 조명 형식 사실과 base pass 정책 퍼뮤테이션이다(30.6.4절 RS7e1·30.6.10절
// RS7e4c).
enum class BundleLighting : uint8 {
    // 형식이 정적 조명을 쿠킹하지 않는다.
    None,
    // 형식은 정적 조명을 쿠킹하지만 정책 퍼뮤테이션이 모두 빠졌다.
    MissingPolicies,
    // 볼륨 퍼뮤테이션만 빠졌다.
    LightmapOnly,
    // 라이트맵 퍼뮤테이션만 빠졌다.
    VolumeOnly,
    All
};

// 피드백을 적는 퍼뮤테이션이 있는 PS와 그 번호다(VirtualTexture 7.8절).
struct FeedbackPixel {
    shader::ShaderTypeName type;
    uint32 permutation = 0;
};

constexpr uint32 PlainWrites =
    render::StaticLightingFeedbackPermutation(render::StaticLightingPolicy::None, true);
constexpr uint32 LightmapWrites =
    render::StaticLightingFeedbackPermutation(render::StaticLightingPolicy::Lightmap, true);
constexpr uint32 VolumeWrites =
    render::StaticLightingFeedbackPermutation(render::StaticLightingPolicy::Volume, true);
constexpr uint32 Writes = render::VirtualTextureFeedbackPermutation(true);
constexpr FeedbackPixel FeedbackPixels[] = {
    {render::ForwardOpaquePixelType, PlainWrites},
    {render::ForwardOpaquePixelType, LightmapWrites},
    {render::GBufferPixelType, PlainWrites},
    {render::GBufferPixelType, LightmapWrites},
    {render::LayeredGBufferPixelType, PlainWrites},
    {render::SingleLayerWaterForwardPixelType, PlainWrites},
    {render::SingleLayerWaterGBufferPixelType, PlainWrites},
    {render::TranslucentPixelType, PlainWrites},
    {render::PolyteRadiaCardPixelType, Writes},
    {render::DeferredDecalPixelType, Writes},
    {render::DBufferDecalPixelType, Writes},
    {render::DeferredDecalEmissivePixelType, Writes},
    {render::DeferredDecalAmbientOcclusionPixelType, Writes},
    {render::TranslucentVolumePixelType, PlainWrites},
    {render::ForwardOpaquePixelType, VolumeWrites},
    {render::GBufferPixelType, VolumeWrites},
    {render::LayeredGBufferPixelType, LightmapWrites},
    {render::LayeredGBufferPixelType, VolumeWrites},
    {render::SingleLayerWaterForwardPixelType, LightmapWrites},
    {render::SingleLayerWaterForwardPixelType, VolumeWrites},
    {render::SingleLayerWaterGBufferPixelType, LightmapWrites},
    {render::SingleLayerWaterGBufferPixelType, VolumeWrites},
    {render::TranslucentPixelType, LightmapWrites},
    {render::TranslucentPixelType, VolumeWrites},
    {render::TranslucentVolumePixelType, LightmapWrites},
    {render::TranslucentVolumePixelType, VolumeWrites}};
constexpr uint32 FeedbackPixelCount = sizeof(FeedbackPixels) / sizeof(FeedbackPixels[0]);
constexpr uint32 AllFeedbackPixels = (1u << FeedbackPixelCount) - 1u;

// 머티리얼 묶음 하나의 Project 라이브러리를 types 항목으로 만들어 연다(라이브러리 렌더 경로
// renderPaths, 형식의 MRT 수 renderTargets, 형식 기능 features, 정적 조명 lighting, 정점 입력
// vertexInput, 가상 텍스처의 페이지를 그리는 PS의 퍼뮤테이션 bit virtualTexturePixels, 피드백을
// 적는 퍼뮤테이션을 넣을 PS의 bit feedbackPixels — FeedbackPixels의 순서).
struct BundleSet {
    explicit BundleSet(
        Span<const shader::ShaderTypeName> types,
        uint32 renderPaths = shader::ShaderRenderPathForwardPlus, uint32 renderTargets = 0,
        uint32 features = 0,
        shader::VertexInputTypeId vertexInput = render::StaticMeshVertexInputName.hash,
        BundleLighting lighting = BundleLighting::None, uint32 sampledTextures = 0,
        uint32 virtualTexturePixels = 0, uint32 feedbackPixels = 0) noexcept
        : registry(Allocator_()), device(Allocator_()) {
        if (!registry.Freeze()) {
            return;
        }

        Array<Array<uint8>> layouts(Allocator_());
        Array<shader::ShaderLibraryValue> values(Allocator_());
        Array<shader::ShaderLibraryBuildEntry> entries(Allocator_());
        if (!layouts.TryReserve(types.Size()) || !values.TryReserve(types.Size() * 2) ||
            !entries.TryReserve(types.Size() * render::StaticLightingPolicyCount * 2 +
                                render::RuntimeVirtualTexturePassOutputCount)) {
            return;
        }

        for (const shader::ShaderTypeName& type : types) {
            const bool pixel = type.hash == render::ForwardOpaquePixelType.hash ||
                               type.hash == render::GBufferPixelType.hash ||
                               type.hash == render::LayeredGBufferPixelType.hash ||
                               type.hash == render::SingleLayerWaterForwardPixelType.hash ||
                               type.hash == render::SingleLayerWaterGBufferPixelType.hash ||
                               type.hash == render::TranslucentPixelType.hash ||
                               type.hash == render::TranslucentVolumePixelType.hash ||
                               type.hash == render::DeferredDecalPixelType.hash ||
                               type.hash == render::DBufferDecalPixelType.hash ||
                               type.hash == render::DeferredDecalEmissivePixelType.hash ||
                               type.hash == render::DeferredDecalAmbientOcclusionPixelType.hash ||
                               type.hash == render::PolyteMaterialRasterPixelType.hash ||
                               type.hash == render::PolyteShadowMaterialPixelType.hash ||
                               type.hash == render::PolyteViewDepthMaterialPixelType.hash ||
                               type.hash == render::PolyteHitProxyMaterialPixelType.hash ||
                               type.hash == render::PolyteEditorSelectionMaterialPixelType.hash ||
                               type.hash == render::PolyteRadiaCardPixelType.hash ||
                               type.hash == render::ShadowDepthPixelType.hash ||
                               type.hash == render::VelocityMaterialPixelType.hash ||
                               type.hash == render::DepthPassPixelType.hash ||
                               type.hash == render::RenderTargetQuadPixelType.hash ||
                               type.hash == render::UiMaterialPixelType.hash ||
                               type.hash == render::RuntimeVirtualTexturePixelType.hash;
            const bool compute = type.hash == render::PolyteMaterialRasterClusterComputeType.hash ||
                                 type.hash == render::PolyteMaterialRasterPatchComputeType.hash ||
                                 type.hash == render::PolyteShadowMaterialClusterComputeType.hash ||
                                 type.hash == render::PolyteShadowMaterialPatchComputeType.hash;
            const uint32 stage = compute ? shader::ShaderStageCompute
                                 : pixel ? shader::ShaderStagePixel
                                         : shader::ShaderStageVertex;
            shader::ShaderBindingLayout layout(Allocator_());
            layout.stage = stage;
            (void)layouts.TryPushBack(Array<uint8>(Allocator_()));
            if (!shader::EncodeShaderBindingLayout(layout, layouts[layouts.Size() - 1])) {
                return;
            }

            const usize first = values.Size();
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueCode, Span<const uint8>(Code, sizeof(Code))});
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueBindingLayout, layouts[layouts.Size() - 1].View()});
            shader::ShaderLibraryBuildEntry entry;
            // 영역 전용 타입(후처리)은 정점 입력 축이 없다.
            const bool meshPass = type.hash != render::PostMaterialPixelType.hash;
            entry.key = shader::ShaderLibraryKey{
                Bundle, type.hash, meshPass ? vertexInput : shader::NoVertexInputType, 0};
            entry.typeName = type.name;
            entry.stage = stage;
            entry.layoutSignature =
                shader::ShaderParameterLayoutSignature(Span<const shader::ShaderParameterLayout>());
            entry.values = Span<const shader::ShaderLibraryValue>(values.Data() + first, 2);
            if (type.hash == render::RuntimeVirtualTexturePixelType.hash) {
                for (uint32 output = 0; output < render::RuntimeVirtualTexturePassOutputCount;
                     ++output) {
                    if ((virtualTexturePixels & (1u << output)) != 0) {
                        entry.key.permutationId = output;
                        (void)entries.TryPushBack(entry);
                    }
                }

                continue;
            }

            (void)entries.TryPushBack(entry);
            const bool lightingPass = type.hash == render::ForwardOpaqueVertexType.hash ||
                                      type.hash == render::ForwardOpaquePixelType.hash ||
                                      type.hash == render::GBufferVertexType.hash ||
                                      type.hash == render::GBufferPixelType.hash ||
                                      type.hash == render::LayeredGBufferVertexType.hash ||
                                      type.hash == render::LayeredGBufferPixelType.hash ||
                                      type.hash == render::TranslucentVertexType.hash ||
                                      type.hash == render::TranslucentPixelType.hash ||
                                      type.hash == render::TranslucentVolumeVertexType.hash ||
                                      type.hash == render::TranslucentVolumePixelType.hash ||
                                      type.hash == render::SingleLayerWaterVertexType.hash ||
                                      type.hash == render::SingleLayerWaterForwardPixelType.hash ||
                                      type.hash == render::SingleLayerWaterGBufferPixelType.hash;
            if (lightingPass &&
                (lighting == BundleLighting::LightmapOnly || lighting == BundleLighting::All)) {
                entry.key.permutationId =
                    static_cast<uint32>(render::StaticLightingPolicy::Lightmap);
                (void)entries.TryPushBack(entry);
            }

            if (lightingPass &&
                (lighting == BundleLighting::VolumeOnly || lighting == BundleLighting::All)) {
                entry.key.permutationId = static_cast<uint32>(render::StaticLightingPolicy::Volume);
                (void)entries.TryPushBack(entry);
            }

            for (uint32 index = 0; index < FeedbackPixelCount; ++index) {
                if (FeedbackPixels[index].type.hash == type.hash &&
                    (feedbackPixels & (1u << index)) != 0) {
                    entry.key.permutationId = FeedbackPixels[index].permutation;
                    (void)entries.TryPushBack(entry);
                }
            }
        }

        shader::ShaderLibraryBuildDesc library;
        library.kind = shader::ShaderLibraryKind::Project;
        if (!shader::SetShaderFormatFactsId(library.facts, "D3D12_SM6")) {
            return;
        }

        library.facts.backend = shader::ShaderBackend::D3D12;
        library.facts.renderPaths = renderPaths;
        library.facts.limits.renderTargets = renderTargets;
        library.facts.limits.sampledTextures = sampledTextures;
        library.facts.features = features;
        library.facts.staticLighting = lighting != BundleLighting::None;
        library.typeSetHash = registry.TypeSetDigest();
        library.entries = entries.View();
        Array<uint8> bytes(Allocator_());
        if (!shader::BuildShaderLibrary(library, Allocator_(), bytes)) {
            return;
        }

        render::ShaderSetDesc desc;
        desc.allocator = &Allocator_();
        desc.device = &device;
        desc.registry = &registry;
        desc.library = shader::ShaderLibraryKind::Project;
        desc.formatId = "D3D12_SM6";
        auto made = UniquePtr<render::ShaderSet>::TryMake(Allocator_(), desc);
        if (!made) {
            return;
        }

        set = Move(made.Value());
        ready = set && set->OpenCooked(Move(bytes)).IsOk();
    }

    ~BundleSet() {
        if (set) {
            set->Retire();
        }
    }

    shader::ShaderTypeRegistry registry;
    RecordingDevice device;
    UniquePtr<render::ShaderSet> set;
    bool ready = false;
};

material::MaterialShaderTraitsFixed UnlitTraits() noexcept {
    material::MaterialShaderTraitsFixed traits;
    traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    return traits;
}

render::MaterialBundleState
Judge(const BundleSet& bundle, const material::MaterialShaderTraitsFixed& traits,
      shader::VertexInputTypeId vertexInput = render::StaticMeshVertexInputName.hash) noexcept {
    return render::MaterialBundlePasses(*bundle.set, Bundle, vertexInput, traits);
}

// base pass 둘이면 마스크·WPO 없는 머티리얼은 완결이고, 마스크 머티리얼은 depth pass 둘이 빠져
// 불완전이다. 다른 묶음 id는 늘 불완전이다.
TEST(RendererShaders_MaterialBundleCompleteness) {
    const shader::ShaderTypeName basePass[] = {render::ForwardOpaqueVertexType,
                                               render::ForwardOpaquePixelType};
    BundleSet base(basePass);
    REQUIRE(base.ready);
    material::MaterialShaderTraitsFixed traits = UnlitTraits();
    CHECK(Judge(base, traits) == render::MaterialBundleState::Complete);
    material::MaterialShaderTraitsFixed masked = UnlitTraits();
    masked.blendMode = BlendMode::Masked;
    masked.usesOpacityMask = true;
    CHECK(Judge(base, masked) == render::MaterialBundleState::Incomplete);
    CHECK(render::MaterialBundlePasses(*base.set, Bundle + 1,
                                       render::StaticMeshVertexInputName.hash,
                                       traits) == render::MaterialBundleState::Incomplete);

    // 마스크·WPO·PDO는 머티리얼 velocity 둘(53.5절 FU5)과 그림자 depth 둘도 요구한다(26.5절 RS3b).
    // 마스크·양면·WPO·PDO는 hit proxy 머티리얼 셋도 요구한다(49장 SP-RN2 — HitProxyMaterialNeeded).
    const shader::ShaderTypeName allPasses[] = {render::DepthPassVertexType,
                                                render::DepthPassPixelType,
                                                render::ForwardOpaqueVertexType,
                                                render::ForwardOpaquePixelType,
                                                render::ShadowDepthVertexType,
                                                render::ShadowDepthPixelType,
                                                render::VelocityMaterialVertexType,
                                                render::VelocityMaterialPixelType,
                                                render::HitProxyMaterialVertexType,
                                                render::HitProxyMaterialPixelType,
                                                render::EditorSelectionMaterialPixelType};
    BundleSet full(allPasses);
    REQUIRE(full.ready);
    CHECK(Judge(full, masked) == render::MaterialBundleState::Complete);
    CHECK(Judge(full, traits) == render::MaterialBundleState::Complete);
    // decal 영역은 메시 pass 타입으로는 불완전이다(decal PS가 있어야 한다 — 30.5절 개정 136).
    material::MaterialShaderTraitsFixed decal = UnlitTraits();
    decal.domain = MaterialDomain::DeferredDecal;
    decal.decalWrites = material::MaterialDecalWriteBaseColor;
    CHECK(Judge(full, decal) == render::MaterialBundleState::Incomplete);
    BundleSet noShadow(Span<const shader::ShaderTypeName>(allPasses, 4));
    REQUIRE(noShadow.ready);
    CHECK(Judge(noShadow, masked) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(noShadow, traits) == render::MaterialBundleState::Complete);
    // depth·base·그림자가 있어도 velocity 둘이 없으면 엔진 기본 머티리얼은 불완전이다(위 표의 앞
    // 여섯은 velocity 앞까지다).
    BundleSet noVelocity(Span<const shader::ShaderTypeName>(allPasses, 6));
    REQUIRE(noVelocity.ready);
    material::MaterialShaderTraitsFixed engineOnly = UnlitTraits();
    engineOnly.engineDefaultMaterial = true;
    CHECK(Judge(noVelocity, engineOnly) == render::MaterialBundleState::Incomplete);

    // WPO만 쓰면 DepthPassVertex와 Wireframe 머티리얼 둘(42.5c절 RN6c)·hit proxy 머티리얼 셋만
    // 있으면 되고, PDO는 depth 둘을 요구한다. 엔진 기본 머티리얼은 depth 넷을 모두 요구한다.
    material::MaterialShaderTraitsFixed wpo = UnlitTraits();
    wpo.usesWpo = true;
    material::MaterialShaderTraitsFixed pdo = UnlitTraits();
    pdo.usesPdo = true;
    material::MaterialShaderTraitsFixed engineDefault = UnlitTraits();
    engineDefault.engineDefaultMaterial = true;
    const shader::ShaderTypeName vertexDepth[] = {
        render::DepthPassVertexType,        render::ForwardOpaqueVertexType,
        render::ForwardOpaquePixelType,     render::ShadowDepthVertexType,
        render::ShadowDepthPixelType,       render::VelocityMaterialVertexType,
        render::VelocityMaterialPixelType,  render::WireframeMaterialVertexType,
        render::WireframeMaterialPixelType, render::HitProxyMaterialVertexType,
        render::HitProxyMaterialPixelType,  render::EditorSelectionMaterialPixelType};
    BundleSet vertexOnly(vertexDepth);
    REQUIRE(vertexOnly.ready);
    CHECK(Judge(vertexOnly, wpo) == render::MaterialBundleState::Complete);
    CHECK(Judge(vertexOnly, pdo) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(vertexOnly, engineDefault) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(full, pdo) == render::MaterialBundleState::Complete);
    CHECK(Judge(full, engineDefault) == render::MaterialBundleState::Complete);
    CHECK(Judge(base, engineDefault) == render::MaterialBundleState::Incomplete);
    // 다른 정점 입력 id의 조합은 보지 않는다.
    CHECK(render::MaterialBundlePasses(*full.set, Bundle,
                                       render::StaticMeshVertexInputName.hash + 1,
                                       traits) == render::MaterialBundleState::Incomplete);

    // base pass PS가 빠지면 어떤 머티리얼도 불완전이다.
    const shader::ShaderTypeName noPixel[] = {render::ForwardOpaqueVertexType};
    BundleSet broken(noPixel);
    REQUIRE(broken.ready);
    CHECK(Judge(broken, traits) == render::MaterialBundleState::Incomplete);
}

// Polyte 판은 집합의 Deferred 경로마다 base pass 둘과 Radia 카드 둘이 모두 있어야 있는 것으로 본다
// (Polyte 6.2.3절과 5.8.4절).
TEST(RendererShaders_MaterialBundlePolytePasses) {
    const shader::ShaderTypeName both[] = {render::GBufferVertexType, render::GBufferPixelType,
                                           render::PolyteRadiaCardVertexType,
                                           render::PolyteRadiaCardPixelType};
    const shader::VertexInputTypeId polyte = render::PolyteVertexInputName.hash;
    const uint32 deferred = shader::ShaderRenderPathDeferred;
    BundleSet full(both, deferred, 5, 0, polyte);
    BundleSet pixelMissing(Span<const shader::ShaderTypeName>(both, 1), deferred, 5, 0, polyte);
    BundleSet cardMissing(Span<const shader::ShaderTypeName>(both, 3), deferred, 5, 0, polyte);
    BundleSet meshOnly(both, deferred, 5);
    BundleSet forward(both, shader::ShaderRenderPathForwardPlus, 5, 0, polyte);
    BundleSet layeredMissing(
        both, deferred | shader::ShaderRenderPathDeferredLayered, 5,
        shader::ShaderFeatureAdaptiveSurface | shader::ShaderFeaturePixelStorage, polyte);
    REQUIRE(full.ready && pixelMissing.ready && cardMissing.ready && meshOnly.ready &&
            forward.ready && layeredMissing.ready);
    const material::MaterialShaderTraitsFixed opaque = UnlitTraits();
    CHECK(render::MaterialHasPolytePasses(*full.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*full.set, Bundle + 1, opaque));
    CHECK(!render::MaterialHasPolytePasses(*pixelMissing.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*cardMissing.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*meshOnly.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*forward.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*layeredMissing.set, Bundle, opaque));

    material::MaterialShaderTraitsFixed translucent = UnlitTraits();
    translucent.blendMode = BlendMode::Translucent;
    CHECK(!render::MaterialHasPolytePasses(*full.set, Bundle, translucent));

    // 깊이를 정하는 머티리얼은 머티리얼 래스터 둘과 custom depth·집기·선택 넷도, 그림자까지 정하면
    // 그림자 둘도, velocity를 바꾸는 머티리얼은 velocity 둘도 있어야 한다(Polyte 5.7절, 5.8절,
    // 6.1.2절).
    const shader::ShaderTypeName withRaster[] = {render::GBufferVertexType,
                                                 render::GBufferPixelType,
                                                 render::PolyteRadiaCardVertexType,
                                                 render::PolyteRadiaCardPixelType,
                                                 render::PolyteMaterialRasterVertexType,
                                                 render::PolyteMaterialRasterPixelType,
                                                 render::PolyteViewDepthMaterialVertexType,
                                                 render::PolyteViewDepthMaterialPixelType,
                                                 render::PolyteHitProxyMaterialPixelType,
                                                 render::PolyteEditorSelectionMaterialPixelType,
                                                 render::PolyteShadowMaterialVertexType,
                                                 render::PolyteShadowMaterialPixelType};
    const shader::ShaderTypeName withVelocity[] = {render::GBufferVertexType,
                                                   render::GBufferPixelType,
                                                   render::PolyteRadiaCardVertexType,
                                                   render::PolyteRadiaCardPixelType,
                                                   render::VelocityMaterialVertexType,
                                                   render::VelocityMaterialPixelType,
                                                   render::PolyteMaterialRasterVertexType,
                                                   render::PolyteMaterialRasterPixelType,
                                                   render::PolyteViewDepthMaterialVertexType,
                                                   render::PolyteViewDepthMaterialPixelType,
                                                   render::PolyteHitProxyMaterialPixelType,
                                                   render::PolyteEditorSelectionMaterialPixelType,
                                                   render::PolyteShadowMaterialVertexType,
                                                   render::PolyteShadowMaterialPixelType};
    BundleSet raster(withRaster, deferred, 5, shader::ShaderFeaturePixelStorage, polyte);
    BundleSet shadowMissing(Span<const shader::ShaderTypeName>(withRaster, 11), deferred, 5,
                            shader::ShaderFeaturePixelStorage, polyte);
    // pixel depth offset뿐이면 그림자는 없어도 되지만 선택의 PS는 있어야 한다.
    BundleSet selectionMissing(Span<const shader::ShaderTypeName>(withRaster, 9), deferred, 5,
                               shader::ShaderFeaturePixelStorage, polyte);
    BundleSet velocity(withVelocity, deferred, 5, shader::ShaderFeaturePixelStorage, polyte);
    REQUIRE(raster.ready && velocity.ready && shadowMissing.ready && selectionMissing.ready);
    material::MaterialShaderTraitsFixed masked = UnlitTraits();
    masked.usesOpacityMask = true;
    material::MaterialShaderTraitsFixed offset = UnlitTraits();
    offset.usesWpo = true;
    material::MaterialShaderTraitsFixed responsive = UnlitTraits();
    responsive.usesTemporalResponsiveness = true;
    CHECK(render::MaterialHasPolytePasses(*raster.set, Bundle, masked));
    CHECK(render::MaterialHasPolytePasses(*raster.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*full.set, Bundle, masked));
    CHECK(!render::MaterialHasPolytePasses(*shadowMissing.set, Bundle, masked));
    CHECK(render::MaterialHasPolytePasses(*shadowMissing.set, Bundle, opaque));
    CHECK(!render::MaterialHasPolytePasses(*selectionMissing.set, Bundle, masked));
    CHECK(render::MaterialHasPolytePasses(*selectionMissing.set, Bundle, opaque));
    CHECK(render::MaterialHasPolytePasses(*velocity.set, Bundle, offset));
    CHECK(render::MaterialHasPolytePasses(*velocity.set, Bundle, responsive));
    CHECK(!render::MaterialHasPolytePasses(*raster.set, Bundle, offset));
    CHECK(!render::MaterialHasPolytePasses(*full.set, Bundle, responsive));

    // 표면을 미는 머티리얼은 wave 32를 고정하는 형식에서만 compute 넷도 있어야 한다: 화면의 둘과
    // 가상 그림자의 둘이다(13.4절).
    Array<shader::ShaderTypeName> withCompute(Allocator_());
    for (const shader::ShaderTypeName& type : withVelocity) {
        REQUIRE(withCompute.TryPushBack(type));
    }

    REQUIRE(withCompute.TryPushBack(render::PolyteMaterialRasterClusterComputeType));
    REQUIRE(withCompute.TryPushBack(render::PolyteMaterialRasterPatchComputeType));
    const usize screenCount = withCompute.Size();
    REQUIRE(withCompute.TryPushBack(render::PolyteShadowMaterialClusterComputeType));
    REQUIRE(withCompute.TryPushBack(render::PolyteShadowMaterialPatchComputeType));
    const uint32 waves = shader::ShaderFeaturePixelStorage | shader::ShaderFeatureCompute |
                         shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32;
    BundleSet compute(withCompute.View(), deferred, 5, waves, polyte);
    BundleSet patchesMissing(withCompute.View().Slice(0, screenCount - 1), deferred, 5, waves,
                             polyte);
    BundleSet shadowPatchesMissing(withCompute.View().Slice(0, withCompute.Size() - 1), deferred, 5,
                                   waves, polyte);
    REQUIRE(compute.ready && patchesMissing.ready && shadowPatchesMissing.ready);
    material::MaterialShaderTraitsFixed displaced = UnlitTraits();
    displaced.usesDisplacement = true;
    CHECK(render::MaterialHasPolytePasses(*compute.set, Bundle, displaced));
    CHECK(!render::MaterialHasPolytePasses(*patchesMissing.set, Bundle, displaced));
    CHECK(!render::MaterialHasPolytePasses(*shadowPatchesMissing.set, Bundle, displaced));
    CHECK(render::MaterialHasPolytePasses(*patchesMissing.set, Bundle, offset));
    CHECK(render::MaterialHasPolytePasses(*velocity.set, Bundle, displaced));
}

// 가상 텍스처에 그리는 머티리얼은 VS와, 내는 출력을 적는 PS마다 있어야 한다(VirtualTexture 6.3절).
// 노드가 없는 머티리얼, 저장 이미지가 없는 형식, 그리지 않는 정점 입력은 요구하지 않는다.
TEST(RendererShaders_MaterialBundleVirtualTexturePages) {
    const shader::ShaderTypeName types[] = {
        render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType,
        render::RuntimeVirtualTexturePixelType, render::RuntimeVirtualTextureVertexType};
    const Span<const shader::ShaderTypeName> noVertex(types, 3);
    const Span<const shader::ShaderTypeName> baseOnly(types, 2);
    const uint32 forward = shader::ShaderRenderPathForwardPlus;
    const uint32 storage = shader::ShaderFeaturePixelStorage;
    const shader::VertexInputTypeId mesh = render::StaticMeshVertexInputName.hash;
    const shader::VertexInputTypeId skinned = render::SkinnedMeshVertexInputName.hash;
    // 색은 세 PS가 적는다: BaseColor, BaseColorNormalRoughness, BaseColorNormalSpecular.
    const uint32 colorPixels = 7u;
    const BundleLighting unlit = BundleLighting::None;
    BundleSet full(types, forward, 0, storage, mesh, unlit, 0, colorPixels);
    BundleSet pixelMissing(types, forward, 0, storage, mesh, unlit, 0, 3u);
    BundleSet vertexMissing(noVertex, forward, 0, storage, mesh, unlit, 0, colorPixels);
    BundleSet none(baseOnly, forward, 0, storage);
    BundleSet noStorage(baseOnly, forward, 0, 0);
    BundleSet onSkinned(baseOnly, forward, 0, storage, skinned);
    REQUIRE(full.ready && pixelMissing.ready && vertexMissing.ready && none.ready &&
            noStorage.ready && onSkinned.ready);

    material::MaterialShaderTraitsFixed color = UnlitTraits();
    color.virtualTextureOutputs =
        material::VirtualTextureOutputBit(material::MaterialVirtualTextureOutput::BaseColor);
    material::MaterialShaderTraitsFixed height = UnlitTraits();
    height.virtualTextureOutputs =
        material::VirtualTextureOutputBit(material::MaterialVirtualTextureOutput::WorldHeight);
    CHECK(Judge(full, color) == render::MaterialBundleState::Complete);
    CHECK(Judge(pixelMissing, color) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(vertexMissing, color) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(none, color) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(full, height) == render::MaterialBundleState::Incomplete);
    CHECK(Judge(none, UnlitTraits()) == render::MaterialBundleState::Complete);
    CHECK(Judge(noStorage, color) == render::MaterialBundleState::Complete);
    CHECK(render::MaterialBundlePasses(*onSkinned.set, Bundle, skinned, color) ==
          render::MaterialBundleState::Complete);
}

// 가상 텍스처를 읽는 머티리얼은 그 pass의 PS마다 피드백을 적는 퍼뮤테이션도 있어야
// 한다(VirtualTexture 7.8절). 읽지 않는 머티리얼과 픽셀 단계의 저장 이미지가 없는 형식은 요구하지
// 않는다.
TEST(RendererShaders_MaterialBundleVirtualTextureFeedback) {
    const shader::ShaderTypeName types[] = {render::ForwardOpaqueVertexType,
                                            render::ForwardOpaquePixelType,
                                            render::GBufferVertexType,
                                            render::GBufferPixelType,
                                            render::LayeredGBufferPixelType,
                                            render::SingleLayerWaterVertexType,
                                            render::SingleLayerWaterForwardPixelType,
                                            render::SingleLayerWaterGBufferPixelType,
                                            render::TranslucentVertexType,
                                            render::TranslucentPixelType,
                                            render::TranslucentVolumeVertexType,
                                            render::TranslucentVolumePixelType,
                                            render::PolyteRadiaCardVertexType,
                                            render::PolyteRadiaCardPixelType,
                                            render::LayeredGBufferVertexType};
    const uint32 paths = shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred |
                         shader::ShaderRenderPathDeferredLayered;
    const uint32 storage = shader::ShaderFeaturePixelStorage | shader::ShaderFeatureAdaptiveSurface;
    const auto judge = [&](const material::MaterialShaderTraitsFixed& traits, uint32 pixels,
                           BundleLighting lighting = BundleLighting::None) noexcept {
        BundleSet bundle(types, paths, 6, storage, render::StaticMeshVertexInputName.hash, lighting,
                         128, 0, pixels);
        return bundle.ready && Judge(bundle, traits) == render::MaterialBundleState::Complete;
    };
    const auto lacks = [](uint32 index) noexcept { return AllFeedbackPixels & ~(1u << index); };

    // 읽지 않는 머티리얼에는 필요 없다.
    CHECK(judge(UnlitTraits(), 0));

    material::MaterialShaderTraitsFixed opaque = UnlitTraits();
    opaque.usesVirtualTexture = true;
    CHECK(judge(opaque, AllFeedbackPixels));
    CHECK(!judge(opaque, 0));
    for (uint32 index : {0u, 2u, 4u}) {
        CHECK(!judge(opaque, lacks(index)));
    }

    // 빛을 받지 않는 머티리얼에는 라이트맵 쪽이 없고, 다른 pass의 것도 보지 않는다.
    CHECK(judge(opaque, (1u << 0) | (1u << 2) | (1u << 4)));

    material::MaterialShaderTraitsFixed lit = opaque;
    lit.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    // 정적 조명 정책마다 적는 쪽이 있어야 한다.
    CHECK(judge(lit, AllFeedbackPixels, BundleLighting::All));
    for (uint32 index : {0u, 1u, 2u, 3u, 4u, 14u, 15u, 16u, 17u}) {
        CHECK(!judge(lit, lacks(index), BundleLighting::All));
    }

    CHECK(judge(lit, (1u << 0) | (1u << 2) | (1u << 4)));

    material::MaterialShaderTraitsFixed water = opaque;
    water.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    CHECK(judge(water, (1u << 5) | (1u << 6)));
    CHECK(!judge(water, lacks(5)));
    CHECK(!judge(water, lacks(6)));
    CHECK(judge(water, AllFeedbackPixels, BundleLighting::All));
    for (uint32 index : {5u, 6u, 18u, 19u, 20u, 21u}) {
        CHECK(!judge(water, lacks(index), BundleLighting::All));
    }

    material::MaterialShaderTraitsFixed translucent = lit;
    translucent.blendMode = BlendMode::Translucent;
    CHECK(judge(translucent, 1u << 7));
    CHECK(!judge(translucent, lacks(7)));
    CHECK(judge(translucent, AllFeedbackPixels, BundleLighting::All));
    CHECK(!judge(translucent, lacks(22), BundleLighting::All));
    CHECK(!judge(translucent, lacks(23), BundleLighting::All));
    CHECK(judge(translucent, lacks(24) & lacks(25), BundleLighting::All));
    // 볼륨으로 조명하는 것은 Deferred view가 다른 PS로 그린다.
    translucent.translucencyLightingMode =
        material::TranslucencyLightingMode::VolumetricDirectional;
    CHECK(judge(translucent, (1u << 7) | (1u << 13)));
    CHECK(!judge(translucent, lacks(7)));
    CHECK(!judge(translucent, lacks(13)));
    CHECK(judge(translucent, AllFeedbackPixels, BundleLighting::All));
    CHECK(!judge(translucent, lacks(24), BundleLighting::All));
    CHECK(!judge(translucent, lacks(25), BundleLighting::All));

    BundleSet noStorage(
        types, shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred, 5, 0);
    REQUIRE(noStorage.ready);
    CHECK(Judge(noStorage, opaque) == render::MaterialBundleState::Complete);

    // Polyte 판은 화면의 것과 Radia 카드의 것을 본다.
    const auto polyte = [&](uint32 pixels, bool baked = false) noexcept {
        BundleSet bundle(types, paths, 6, storage, render::PolyteVertexInputName.hash,
                         baked ? BundleLighting::All : BundleLighting::None, 128, 0, pixels);
        return bundle.ready &&
               render::MaterialHasPolytePasses(*bundle.set, Bundle, baked ? lit : opaque);
    };
    CHECK(polyte((1u << 2) | (1u << 4) | (1u << 8)));
    CHECK(!polyte(lacks(2)));
    CHECK(!polyte(lacks(4)));
    CHECK(!polyte(lacks(8)));
    CHECK(polyte(AllFeedbackPixels, true));
    for (uint32 index : {2u, 3u, 4u, 8u, 15u, 16u, 17u}) {
        CHECK(!polyte(lacks(index), true));
    }
}

// 데칼은 정점 입력이 없는 PS마다 피드백을 적는 퍼뮤테이션도 있어야 한다.
TEST(RendererShaders_MaterialBundleDecalVirtualTextureFeedback) {
    const shader::ShaderTypeName types[] = {
        render::DeferredDecalPixelType, render::DBufferDecalPixelType,
        render::DeferredDecalEmissivePixelType, render::DeferredDecalAmbientOcclusionPixelType};
    const uint32 paths = shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred;
    material::MaterialShaderTraitsFixed traits = UnlitTraits();
    traits.domain = MaterialDomain::DeferredDecal;
    traits.blendMode = BlendMode::Translucent;
    traits.decalWrites = material::MaterialDecalWriteBaseColor;
    const auto judge = [&](uint32 pixels) noexcept {
        BundleSet bundle(types, paths, 5, shader::ShaderFeaturePixelStorage,
                         shader::NoVertexInputType, BundleLighting::None, 0, 0, pixels);
        return bundle.ready &&
               render::MaterialBundlePasses(*bundle.set, Bundle, shader::NoVertexInputType,
                                            traits) == render::MaterialBundleState::Complete;
    };
    CHECK(judge(0));
    traits.usesVirtualTexture = true;
    CHECK(!judge(0));
    CHECK(judge(AllFeedbackPixels));
    CHECK(!judge(AllFeedbackPixels & ~(1u << 9)));
    CHECK(!judge(AllFeedbackPixels & ~(1u << 10)));
    CHECK(judge((1u << 9) | (1u << 10)));

    traits.decalWrites |= material::MaterialDecalWriteEmissive;
    CHECK(judge(AllFeedbackPixels));
    CHECK(!judge(AllFeedbackPixels & ~(1u << 11)));
    traits.decalWrites |= material::MaterialDecalWriteAmbientOcclusion;
    CHECK(judge(AllFeedbackPixels));
    CHECK(!judge(AllFeedbackPixels & ~(1u << 12)));
}

// render target에 그리는 셰이더(RenderTargetTexture 7.3절)는 Surface면 그 정점 입력의 둘,
// UserInterface면 UI pass의 둘이 있어야 한다. 메시 pass가 없어도 되고, 있어도 대신하지 않는다.
TEST(RendererShaders_MaterialBundleRenderTargetDraw) {
    const shader::ShaderTypeName quadPasses[] = {render::RenderTargetQuadVertexType,
                                                 render::RenderTargetQuadPixelType};
    const shader::ShaderTypeName uiPasses[] = {render::UiMaterialVertexType,
                                               render::UiMaterialPixelType};
    const shader::ShaderTypeName meshPasses[] = {render::ForwardOpaqueVertexType,
                                                 render::ForwardOpaquePixelType};
    const uint32 forward = shader::ShaderRenderPathForwardPlus;
    const shader::VertexInputTypeId input = render::RenderTargetQuadVertexInputName.hash;
    BundleSet quad(quadPasses, forward, 0, 0, input);
    BundleSet quadVertex(Span<const shader::ShaderTypeName>(quadPasses, 1), forward, 0, 0, input);
    BundleSet quadOnMesh(quadPasses);
    BundleSet mesh(meshPasses);
    BundleSet ui(uiPasses, forward, 0, 0, shader::NoVertexInputType);
    BundleSet uiVertex(Span<const shader::ShaderTypeName>(uiPasses, 1), forward, 0, 0,
                       shader::NoVertexInputType);
    REQUIRE(quad.ready && quadVertex.ready && quadOnMesh.ready && mesh.ready && ui.ready &&
            uiVertex.ready);
    for (const BlendMode blend :
         {BlendMode::Opaque, BlendMode::Masked, BlendMode::Translucent, BlendMode::AlphaHoldout}) {
        material::MaterialShaderTraitsFixed traits = UnlitTraits();
        traits.blendMode = blend;
        CHECK(render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle + 1, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*quadVertex.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*quadOnMesh.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*mesh.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*ui.set, Bundle, traits));
        CHECK(Judge(quad, traits) == render::MaterialBundleState::Incomplete);
        traits.domain = MaterialDomain::UserInterface;
        CHECK(render::MaterialHasRenderTargetDrawPasses(*ui.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*uiVertex.set, Bundle, traits));
        CHECK(!render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle, traits));
    }

    // 엔진 기본 머티리얼과 다른 영역은 셰이더가 있어도 그리지 않는다. UI에는 색 투과가 없다.
    material::MaterialShaderTraitsFixed engineDefault = UnlitTraits();
    engineDefault.engineDefaultMaterial = true;
    CHECK(!render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle, engineDefault));
    material::MaterialShaderTraitsFixed postProcess = UnlitTraits();
    postProcess.domain = MaterialDomain::PostProcess;
    CHECK(!render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle, postProcess));
    material::MaterialShaderTraitsFixed colored = UnlitTraits();
    colored.blendMode = BlendMode::TranslucentColoredTransmittance;
    CHECK(render::MaterialHasRenderTargetDrawPasses(*quad.set, Bundle, colored));
    colored.domain = MaterialDomain::UserInterface;
    CHECK(!render::MaterialHasRenderTargetDrawPasses(*ui.set, Bundle, colored));
}

// 정적 조명을 쿠킹하는 형식에서 lit 머티리얼의 Polyte 판은 base pass의 라이트맵·볼륨 정책이 모두
// 있어야 한다(Renderer 30.7.13절·30.8.3절).
TEST(RendererShaders_MaterialBundlePolyteStaticLighting) {
    const shader::ShaderTypeName gbuffer[] = {render::GBufferVertexType, render::GBufferPixelType,
                                              render::PolyteRadiaCardVertexType,
                                              render::PolyteRadiaCardPixelType};
    const shader::ShaderTypeName layered[] = {
        render::LayeredGBufferVertexType, render::LayeredGBufferPixelType,
        render::PolyteRadiaCardVertexType, render::PolyteRadiaCardPixelType};
    material::MaterialShaderTraitsFixed lit;
    lit.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    const material::MaterialShaderTraitsFixed unlit = UnlitTraits();
    const struct {
        Span<const shader::ShaderTypeName> types;
        uint32 renderPaths;
        uint32 features;
    } storages[] = {
        {Span<const shader::ShaderTypeName>(gbuffer, 4), shader::ShaderRenderPathDeferred, 0},
        {Span<const shader::ShaderTypeName>(layered, 4), shader::ShaderRenderPathDeferredLayered,
         shader::ShaderFeatureAdaptiveSurface | shader::ShaderFeaturePixelStorage}};
    for (const auto& storage : storages) {
        const auto drawsPolyte = [&](BundleLighting lighting,
                                     const material::MaterialShaderTraitsFixed& traits) noexcept {
            BundleSet bundle(storage.types, storage.renderPaths, 6, storage.features,
                             render::PolyteVertexInputName.hash, lighting, 128);
            CHECK(bundle.ready);
            return bundle.ready && render::MaterialHasPolytePasses(*bundle.set, Bundle, traits);
        };
        CHECK(drawsPolyte(BundleLighting::None, lit));
        CHECK(drawsPolyte(BundleLighting::All, lit));
        CHECK(!drawsPolyte(BundleLighting::MissingPolicies, lit));
        CHECK(!drawsPolyte(BundleLighting::VolumeOnly, lit));
        CHECK(!drawsPolyte(BundleLighting::LightmapOnly, lit));
        CHECK(drawsPolyte(BundleLighting::LightmapOnly, unlit));
    }
}

// 후처리 영역은 전체 화면 PS 하나가 있어야 한다(51.9.6절 PP6c). 메시 pass 타입으로는 불완전이다.
TEST(RendererShaders_MaterialBundlePostProcess) {
    material::MaterialShaderTraitsFixed traits = UnlitTraits();
    traits.domain = MaterialDomain::PostProcess;
    const auto judge = [&](const BundleSet& bundle) noexcept {
        return render::MaterialBundlePasses(*bundle.set, Bundle, shader::NoVertexInputType, traits);
    };
    const shader::ShaderTypeName meshPasses[] = {render::ForwardOpaqueVertexType,
                                                 render::ForwardOpaquePixelType};
    BundleSet mesh(meshPasses);
    REQUIRE(mesh.ready);
    CHECK(judge(mesh) == render::MaterialBundleState::Incomplete);
    const shader::ShaderTypeName postPass[] = {render::PostMaterialPixelType};
    BundleSet post(postPass);
    REQUIRE(post.ready);
    CHECK(judge(post) == render::MaterialBundleState::Complete);
    material::MaterialShaderTraitsFixed surface = UnlitTraits();
    CHECK(Judge(post, surface) == render::MaterialBundleState::Incomplete);
}

// 라이브러리 렌더 경로마다 그 경로의 base pass 둘을 요구한다(25.2절): Deferred만이면 GBuffer 둘로
// 완결이고 ForwardOpaque는 보지 않는다. 두 경로면 넷 모두다. 엔진 기본 머티리얼은 경로 안 타입
// 전부다.
TEST(RendererShaders_MaterialBundleRenderPaths) {
    const material::MaterialShaderTraitsFixed traits = UnlitTraits();
    material::MaterialShaderTraitsFixed engineDefault = UnlitTraits();
    engineDefault.engineDefaultMaterial = true;

    const shader::ShaderTypeName gbuffer[] = {render::GBufferVertexType, render::GBufferPixelType};
    BundleSet deferred(gbuffer, shader::ShaderRenderPathDeferred);
    REQUIRE(deferred.ready);
    CHECK(Judge(deferred, traits) == render::MaterialBundleState::Complete);
    // ForwardPlus 라이브러리에서 GBuffer 둘만으로는 불완전이다.
    BundleSet forwardOnly(gbuffer, shader::ShaderRenderPathForwardPlus);
    REQUIRE(forwardOnly.ready);
    CHECK(Judge(forwardOnly, traits) == render::MaterialBundleState::Incomplete);
    // 두 경로 라이브러리는 넷이 다 있어야 한다.
    BundleSet bothMissing(gbuffer, shader::AllShaderRenderPaths);
    REQUIRE(bothMissing.ready);
    CHECK(Judge(bothMissing, traits) == render::MaterialBundleState::Incomplete);
    const shader::ShaderTypeName basePasses[] = {
        render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType, render::GBufferVertexType,
        render::GBufferPixelType};
    BundleSet both(basePasses, shader::AllShaderRenderPaths);
    REQUIRE(both.ready);
    CHECK(Judge(both, traits) == render::MaterialBundleState::Complete);
    CHECK(Judge(both, engineDefault) == render::MaterialBundleState::Incomplete);
    // GBuffer PS가 빠지면 Deferred 라이브러리에서 불완전이다.
    const shader::ShaderTypeName noGBufferPixel[] = {render::GBufferVertexType};
    BundleSet broken(noGBufferPixel, shader::ShaderRenderPathDeferred);
    REQUIRE(broken.ready);
    CHECK(Judge(broken, traits) == render::MaterialBundleState::Incomplete);

    const shader::ShaderTypeName deferredAll[] = {
        render::DepthPassVertexType,        render::DepthPassPixelType,
        render::GBufferVertexType,          render::GBufferPixelType,
        render::ShadowDepthVertexType,      render::ShadowDepthPixelType,
        render::VelocityMaterialVertexType, render::VelocityMaterialPixelType};
    BundleSet deferredDefault(deferredAll, shader::ShaderRenderPathDeferred);
    REQUIRE(deferredDefault.ready);
    CHECK(Judge(deferredDefault, engineDefault) == render::MaterialBundleState::Complete);
}

// 정적 조명을 쿠킹한 라이브러리는 조명을 받는 머티리얼의 라이트맵·볼륨 퍼뮤테이션을 모두
// 요구한다(30.6.4절 RS7e1·30.6.10절 RS7e4c). Unlit과 정적 조명을 끈 라이브러리는 요구하지 않는다.
TEST(RendererShaders_MaterialBundleStaticLighting) {
    material::MaterialShaderTraitsFixed lit = UnlitTraits();
    lit.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    const shader::ShaderTypeName basePasses[] = {
        render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType, render::GBufferVertexType,
        render::GBufferPixelType};
    BundleSet disallowed(basePasses, shader::AllShaderRenderPaths);
    REQUIRE(disallowed.ready);
    CHECK(Judge(disallowed, lit) == render::MaterialBundleState::Complete);
    for (const BundleLighting lighting :
         {BundleLighting::MissingPolicies, BundleLighting::LightmapOnly,
          BundleLighting::VolumeOnly}) {
        BundleSet missing(basePasses, shader::AllShaderRenderPaths, 0, 0,
                          render::StaticMeshVertexInputName.hash, lighting);
        REQUIRE(missing.ready);
        CHECK(Judge(missing, lit) == render::MaterialBundleState::Incomplete);
        CHECK(Judge(missing, UnlitTraits()) == render::MaterialBundleState::Complete);
    }

    BundleSet complete(basePasses, shader::AllShaderRenderPaths, 0, 0,
                       render::StaticMeshVertexInputName.hash, BundleLighting::All);
    REQUIRE(complete.ready);
    CHECK(Judge(complete, lit) == render::MaterialBundleState::Complete);
}

// 지형은 볼륨 퍼뮤테이션만 요구한다(30.7.7절 RS7e5d). 텍스처가 16장인 형식의 Forward+는 그것도
// 요구하지 않는다(RL18).
TEST(RendererShaders_MaterialBundleTerrainStaticLighting) {
    constexpr uint32 LimitedTextures = 16;
    constexpr uint32 ManyTextures = 128;
    const uint64 terrain = render::TerrainVertexInputName.hash;
    material::MaterialShaderTraitsFixed lit = UnlitTraits();
    lit.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    const shader::ShaderTypeName basePasses[] = {
        render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType, render::GBufferVertexType,
        render::GBufferPixelType};
    const Span<const shader::ShaderTypeName> forward(basePasses, 2);
    for (const BundleLighting lighting :
         {BundleLighting::None, BundleLighting::MissingPolicies, BundleLighting::LightmapOnly,
          BundleLighting::VolumeOnly, BundleLighting::All}) {
        const bool complete = lighting == BundleLighting::None ||
                              lighting == BundleLighting::VolumeOnly ||
                              lighting == BundleLighting::All;
        BundleSet many(basePasses, shader::AllShaderRenderPaths, 0, 0, terrain, lighting,
                       ManyTextures);
        REQUIRE(many.ready);
        CHECK((Judge(many, lit, terrain) == render::MaterialBundleState::Complete) == complete);
        CHECK(Judge(many, UnlitTraits(), terrain) == render::MaterialBundleState::Complete);
        BundleSet limited(basePasses, shader::AllShaderRenderPaths, 0, 0, terrain, lighting,
                          LimitedTextures);
        REQUIRE(limited.ready);
        CHECK((Judge(limited, lit, terrain) == render::MaterialBundleState::Complete) == complete);
        BundleSet limitedForward(forward, shader::ShaderRenderPathForwardPlus, 0, 0, terrain,
                                 lighting, LimitedTextures);
        REQUIRE(limitedForward.ready);
        CHECK(Judge(limitedForward, lit, terrain) == render::MaterialBundleState::Complete);
    }
}

// 투명·물 머티리얼도 정책 퍼뮤테이션을 모두 요구한다(30.7절 RS7e5b). 텍스처가 16장인 형식은
// TranslucentPass의 정책만 요구하지 않는다(RL18).
TEST(RendererShaders_MaterialBundleTranslucentAndWaterStaticLighting) {
    constexpr uint32 LimitedTextures = 16;
    constexpr uint32 ManyTextures = 128;
    material::MaterialShaderTraitsFixed surface = UnlitTraits();
    surface.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    surface.blendMode = BlendMode::Translucent;
    surface.translucencyLightingMode = material::TranslucencyLightingMode::SurfacePerPixelLighting;
    material::MaterialShaderTraitsFixed volumetric = surface;
    volumetric.translucencyLightingMode = material::TranslucencyLightingMode::VolumetricDirectional;
    material::MaterialShaderTraitsFixed water = UnlitTraits();
    water.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    const shader::ShaderTypeName types[] = {
        render::TranslucentVertexType,           render::TranslucentPixelType,
        render::TranslucentVolumeVertexType,     render::TranslucentVolumePixelType,
        render::SingleLayerWaterVertexType,      render::SingleLayerWaterForwardPixelType,
        render::SingleLayerWaterGBufferPixelType};
    BundleSet disallowed(types, shader::AllShaderRenderPaths, 0, 0,
                         render::StaticMeshVertexInputName.hash, BundleLighting::None,
                         ManyTextures);
    REQUIRE(disallowed.ready);
    BundleSet complete(types, shader::AllShaderRenderPaths, 0, 0,
                       render::StaticMeshVertexInputName.hash, BundleLighting::All, ManyTextures);
    REQUIRE(complete.ready);
    for (const material::MaterialShaderTraitsFixed& traits : {surface, volumetric, water}) {
        CHECK(Judge(disallowed, traits) == render::MaterialBundleState::Complete);
        CHECK(Judge(complete, traits) == render::MaterialBundleState::Complete);
    }

    for (const BundleLighting lighting :
         {BundleLighting::MissingPolicies, BundleLighting::LightmapOnly,
          BundleLighting::VolumeOnly}) {
        BundleSet missing(types, shader::AllShaderRenderPaths, 0, 0,
                          render::StaticMeshVertexInputName.hash, lighting, ManyTextures);
        REQUIRE(missing.ready);
        BundleSet limited(types, shader::AllShaderRenderPaths, 0, 0,
                          render::StaticMeshVertexInputName.hash, lighting, LimitedTextures);
        REQUIRE(limited.ready);
        for (const material::MaterialShaderTraitsFixed& traits : {surface, volumetric, water}) {
            CHECK(Judge(missing, traits) == render::MaterialBundleState::Incomplete);
        }

        CHECK(Judge(limited, surface) == render::MaterialBundleState::Complete);
        CHECK(Judge(limited, volumetric) == render::MaterialBundleState::Incomplete);
        CHECK(Judge(limited, water) == render::MaterialBundleState::Incomplete);
    }
}

// 다층 표면 라이브러리는 GBuffer 대신 다층 표면 base pass 둘을 요구한다(LayeredSurface 8.4절).
TEST(RendererShaders_MaterialBundleLayeredRenderPath) {
    constexpr uint32 EightTargets = 8;
    constexpr uint32 Features =
        shader::ShaderFeatureAdaptiveSurface | shader::ShaderFeaturePixelStorage;
    material::MaterialShaderTraitsFixed subsurface = UnlitTraits();
    subsurface.shadingModels = 1u << static_cast<uint32>(ShadingModel::Subsurface);

    const shader::ShaderTypeName layered[] = {render::LayeredGBufferVertexType,
                                              render::LayeredGBufferPixelType};
    BundleSet complete(layered, shader::ShaderRenderPathDeferredLayered, EightTargets, Features);
    REQUIRE(complete.ready);
    CHECK(Judge(complete, UnlitTraits()) == render::MaterialBundleState::Complete);
    CHECK(Judge(complete, subsurface) == render::MaterialBundleState::Complete);
    const shader::ShaderTypeName vertexOnly[] = {render::LayeredGBufferVertexType};
    BundleSet broken(vertexOnly, shader::ShaderRenderPathDeferredLayered, EightTargets, Features);
    REQUIRE(broken.ready);
    CHECK(Judge(broken, UnlitTraits()) == render::MaterialBundleState::Incomplete);

    // 정적 조명을 쿠킹하면 이 pass의 두 정책 퍼뮤테이션도 있어야 한다(Renderer 30.7.6절).
    for (const BundleLighting lighting :
         {BundleLighting::MissingPolicies, BundleLighting::LightmapOnly, BundleLighting::VolumeOnly,
          BundleLighting::All}) {
        BundleSet baked(layered, shader::ShaderRenderPathDeferredLayered, EightTargets, Features,
                        render::StaticMeshVertexInputName.hash, lighting);
        REQUIRE(baked.ready);
        CHECK(Judge(baked, subsurface) == (lighting == BundleLighting::All
                                               ? render::MaterialBundleState::Complete
                                               : render::MaterialBundleState::Incomplete));
        CHECK(Judge(baked, UnlitTraits()) == render::MaterialBundleState::Complete);
    }

    // 두 저장 방식을 함께 쿠킹하면 넷 모두다.
    BundleSet both(layered, shader::DeferredShaderRenderPaths, EightTargets, Features);
    REQUIRE(both.ready);
    CHECK(Judge(both, UnlitTraits()) == render::MaterialBundleState::Incomplete);
}

// GBuffer D 모델 머티리얼은 MRT 4 형식(GLES)에 GBuffer pass가 없으므로 두 경로 라이브러리에서도
// Forward+ base pass 둘로 완결이다(거르기와 같은 조건 — 32.3절 RS9a1 결정 RN4). D 모델이 아니거나
// MRT 5 이상이면 GBuffer 둘을 그대로 요구한다.
TEST(RendererShaders_MaterialBundleGBufferCustomDataFormat) {
    constexpr uint32 FourTargets = 4;
    constexpr uint32 EightTargets = 8;
    material::MaterialShaderTraitsFixed subsurface = UnlitTraits();
    subsurface.shadingModels = 1u << static_cast<uint32>(ShadingModel::Subsurface);
    material::MaterialShaderTraitsFixed defaultLit = UnlitTraits();
    defaultLit.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);

    const shader::ShaderTypeName forward[] = {render::ForwardOpaqueVertexType,
                                              render::ForwardOpaquePixelType};
    BundleSet gles(forward, shader::AllShaderRenderPaths, FourTargets);
    REQUIRE(gles.ready);
    CHECK(Judge(gles, subsurface) == render::MaterialBundleState::Complete);
    CHECK(Judge(gles, defaultLit) == render::MaterialBundleState::Incomplete);
    BundleSet wide(forward, shader::AllShaderRenderPaths, EightTargets);
    REQUIRE(wide.ready);
    CHECK(Judge(wide, subsurface) == render::MaterialBundleState::Incomplete);

    const shader::ShaderTypeName basePasses[] = {
        render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType, render::GBufferVertexType,
        render::GBufferPixelType};
    BundleSet wideBoth(basePasses, shader::AllShaderRenderPaths, EightTargets);
    REQUIRE(wideBoth.ready);
    CHECK(Judge(wideBoth, subsurface) == render::MaterialBundleState::Complete);
}

} // namespace material_bundle_tests_file
