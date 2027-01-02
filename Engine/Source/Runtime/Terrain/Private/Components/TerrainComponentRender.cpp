// 지형 component의 렌더 송신(Docs/Design/Terrain 3.10.2절 — UE FLandscapeComponentSceneProxy 생성자
// L/Private/LandscapeRender.cpp:1385–1595, ULandscapeComponent::CalcBounds
// L/Private/Landscape.cpp:2308–2320).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/Render/TerrainLodSettings.h>
#include <Terrain/Render/TerrainRenderBounds.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainComponentMaterials.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/TerrainHeightBlocks.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

namespace rocks {

namespace {

// component와 렌더 데이터의 가상 그림자 캐시 방식은 같은 순서다(VirtualShadows 13.3절).
static_assert(static_cast<uint32>(ShadowCacheBehavior::Static) ==
                  static_cast<uint32>(render::RenderShadowCacheBehavior::Static),
              "ShadowCacheBehavior must match RenderShadowCacheBehavior");

// component와 렌더 데이터의 stencil 쓰는 방식은 같은 순서다(Renderer 51.9.5절).
static_assert(static_cast<uint32>(RendererStencilMask::Default) ==
                      static_cast<uint32>(render::RenderStencilMask::Default) &&
                  static_cast<uint32>(RendererStencilMask::Mask128) ==
                      static_cast<uint32>(render::RenderStencilMask::Mask128),
              "RendererStencilMask and RenderStencilMask must have the same order");

// LOD 그룹 키가 없는 지형의 렌더 그룹 키는 지형 GUID에서 만든다. 최상위 bit로 사용자 키(32 bit)와
// 겹치지 않게 가른다.
constexpr uint64 TerrainRenderGuidKeyBit = uint64{1} << 63;

// component 하나를 보낼 값이다. desc.lodToMaterial은 combinations를 가리킨다.
struct TerrainComponentRenderValues {
    explicit TerrainComponentRenderValues(Allocator& allocator) noexcept
        : combinations(allocator), sceneMaterials(allocator), weightmaps(allocator) {
    }

    render::TerrainRenderDesc desc;
    TerrainCombinations combinations;
    // 그리는 LOD가 쓰는 원본의 수다(combinations의 앞부분).
    usize materialCount = 0;
    // 그 원본 순으로 렌더 장면에 보내는 값이다. instance를 정한 뒤 채운다.
    Array<SceneMaterialRef> sceneMaterials;
    // desc.virtualTexture.textures가 가리킨다.
    VirtualTextureIds virtualTextures;
    // desc.weightmaps가 가리킨다. 텍스처를 잡은 뒤 채운다.
    Array<render::RenderTextureRef> weightmaps;
    // proxy의 LOD 그룹 키(0이면 그룹 없음)와 그 그룹에 들어갈 배치다.
    uint32 lodGroupKey = 0;
    TerrainLodGroupPlacement placement;
    // proxy가 머티리얼에 주는 값과 그 번호다. 이 보내기 동안만 빌린다(proxy 값은 게임 스레드의
    // TerrainProxy 함수만 바꾼다).
    Span<const TerrainMaterialParameterValue> materialParameters;
    uint64 materialParameterRevision = 0;
};

render::RenderLocalBounds
TerrainRenderLocalBoundsOf(const BoxSphereBounds<double>& bounds) noexcept {
    render::RenderLocalBounds local;
    local.center = bounds.origin;
    local.extent = bounds.boxExtent;
    local.sphereRadius = bounds.sphereRadius;
    return local;
}

// proxy의 가상 텍스처 값이다. 손으로 고친 파일의 값은 범위를 벗어났을 수 있어 자른다. 자르지 않으면
// 렌더러가 component를 통째로 거부한다.
void FillVirtualTextureValues(const TerrainProxy& proxy,
                              TerrainComponentRenderValues& out) noexcept {
    out.virtualTextures = CollectVirtualTextures(proxy.virtualTextures.View());
    render::TerrainRenderDesc& desc = out.desc;
    desc.virtualTexture.textures = out.virtualTextures.View();
    constexpr int32 maxLods = render::TerrainMaxVirtualTextureLods;
    desc.virtualTexture.lodBias =
        static_cast<int8>(math::Clamp(proxy.virtualTextureLodBias, 0, maxLods));
    desc.virtualTexture.mainPass =
        static_cast<render::RenderVirtualTextureMainPass>(proxy.virtualTextureMainPass);
    desc.virtualTextureNumLods =
        static_cast<uint8>(math::Clamp(proxy.virtualTextureNumLods, 0, maxLods));
    if (proxy.virtualTextureRenderWithQuad) {
        desc.virtualTextureHeight = proxy.virtualTextureQuadHighQuality
                                        ? render::RenderTerrainVirtualTextureHeight::PixelTriangle
                                        : render::RenderTerrainVirtualTextureHeight::PixelBilinear;
    }
}

// proxy의 스트리밍 거리 배율이다. 손으로 고친 파일의 값이 필요한 크기를 셀 수 없게 만들지 않도록
// 맞춘다(UE LandscapeRender.cpp:4294 — 음수는 0이다).
float StreamingMultiplierOf(const TerrainProxy& proxy) noexcept {
    const float multiplier = proxy.streamingDistanceMultiplier;
    return math::IsFinite(multiplier) ? math::Max(multiplier, 0.0f) : 1.0f;
}

// 잡아 둔 weightmap들과 그 가운데 구멍이 있는 자리다.
Result<void> FillWeightmapTextures(const TerrainWeightmaps& weightmaps,
                                   TerrainComponentRenderValues& out) noexcept {
    if (auto reserved = out.weightmaps.TryReserve(weightmaps.textures.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<TerrainRenderTexture>& texture : weightmaps.textures) {
        (void)out.weightmaps.TryPushBack(render::RenderTextureRef{texture->RenderTexture()});
    }

    out.desc.weightmaps = out.weightmaps.View();
    for (const TerrainWeightmapAllocation& allocation : weightmaps.allocations) {
        // TerrainWeightmaps::Create가 번호를 검사했다.
        if (allocation.layerInfo.asset == EngineTerrainHoleLayerId) {
            out.desc.holeWeightmap = out.weightmaps[static_cast<usize>(allocation.textureIndex)];
            out.desc.holeChannel = static_cast<uint32>(allocation.channel);
        }
    }

    return Result<void>::Success();
}

// component·주인 proxy의 지금 값으로 out을 채운다(gridCoord는 부르는 쪽이 정한다). 오류: 주인을
// 빌리지 못함, world transform이 TRS가 아님(shear·0 scale), 할당 실패.
Result<void> BuildTerrainComponentRenderValues(const TerrainComponent& component,
                                               TerrainComponentRenderValues& out) noexcept {
    auto transform = component.TryWorldTransform();
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }

    const TerrainHeightmapSlot& slot = component.HeightmapSlot();
    render::TerrainRenderDesc& desc = out.desc;
    const TerrainLodConsoleValues console = TerrainLodConsoleValues::Current();
    TerrainRenderBounds bounds;
    auto read = component.GetWorld().With<TerrainProxy>(
        component.GetOwner(), [&](TerrainProxy& proxy) noexcept -> Result<void> {
            TerrainLodInput input = proxy.LodInput(console.quality);
            input.forcedLod = component.forcedLod;
            const TerrainLodSettings lod = TerrainLodSettings::Compute(input, console);
            desc.lod0ScreenSizeSquared = lod.lod0ScreenSizeSquared;
            desc.lod1ScreenSizeSquared = lod.lod1ScreenSizeSquared;
            desc.lodOnePlusDistributionScalarSquared = lod.lodOnePlusDistributionScalarSquared;
            desc.lastLodScreenSizeSquared = lod.lastLodScreenSizeSquared;
            desc.lastLodIndex = lod.lastLodIndex;
            desc.forcedLod = lod.forcedLod;
            desc.lodBlendRange = lod.lodBlendRange;

            bounds = TerrainRenderBounds::Compute(
                slot.localBox, transform.Value(),
                static_cast<double>(component.negativeZBoundsExtension) +
                    proxy.negativeZBoundsExtension,
                static_cast<double>(component.positiveZBoundsExtension) +
                    proxy.positiveZBoundsExtension);
            desc.actorWorldPosition = proxy.ActorLocation();
            FillVirtualTextureValues(proxy, out);
            desc.streamingDistanceMultiplier = StreamingMultiplierOf(proxy);
            out.lodGroupKey = proxy.lodGroupKey;
            out.materialParameters = proxy.MaterialParameterValues();
            out.materialParameterRevision = proxy.MaterialParameterRevision();
            desc.lodGroupKey = proxy.lodGroupKey != 0
                                   ? uint64{proxy.lodGroupKey}
                                   : Hash<Guid>{}(proxy.terrainGuid) | TerrainRenderGuidKeyBit;

            // 필드의 배치가 아니라 올린 텍스처의 배치를 쓴다(TerrainWeightmaps.h).
            TerrainCombinationSource source = TerrainCombinationSource::Of(component, proxy);
            const TerrainWeightmaps* weightmaps = component.Weightmaps().Get();
            source.allocations = weightmaps != nullptr ? weightmaps->allocations.View()
                                                       : Span<const TerrainWeightmapAllocation>();
            return out.combinations.Build(source, component.subsectionSizeQuads,
                                          *component.GetWorld().Objects().Names());
        });
    if (!read) {
        return read;
    }

    // 조합은 subsection 크기가 허락하는 LOD를 모두 고른다. 여기서는 그리는 LOD까지만 쓴다. 번호는
    // 줄지 않으므로 마지막 LOD의 번호가 쓰는 원본의 끝이다.
    desc.lodToMaterial = out.combinations.sources.lodToMaterial.View().Left(
        static_cast<usize>(desc.lastLodIndex) + 1);
    out.materialCount = usize{desc.lodToMaterial[desc.lodToMaterial.Size() - 1]} + 1;
    desc.sectionBase = component.sectionBase;
    desc.componentSizeQuads = static_cast<uint32>(component.componentSizeQuads);
    desc.subsectionSizeQuads = static_cast<uint32>(component.subsectionSizeQuads);
    desc.numSubsections = static_cast<uint32>(component.numSubsections);
    desc.localToWorld = component.WorldMatrix();
    desc.localBounds = TerrainRenderLocalBoundsOf(bounds.local);
    desc.bounds = bounds.world;
    desc.heightmapScaleBias = slot.scaleBias;
    // weightmap 한 장은 component 하나의 영역이다(UE LandscapeEdit.cpp:3420).
    const float weightTexels =
        static_cast<float>(component.numSubsections * (component.subsectionSizeQuads + 1));
    desc.weightmapScaleBias =
        Vec4(1.0f / weightTexels, 1.0f / weightTexels, 0.5f / weightTexels, 0.5f / weightTexels);
    const float subsectionOffset =
        static_cast<float>(component.subsectionSizeQuads + 1) / weightTexels;
    desc.weightmapSubsectionOffset = Vec2(subsectionOffset, subsectionOffset);
    desc.mipToMipMaxDeltas = slot.mipToMipMaxDeltas.View();
    desc.heightBlocks = slot.heightBlocks.View();
    // component의 lodBias 필드는 보내지 않는다: desc.lodBias는 스트리밍으로 빠진 mip 수이고 mip
    // 전체가 늘 있다.
    desc.lodBias = 0;
    desc.castShadow = component.CastsShadow() && component.CastsDynamicShadow();
    desc.castShadowTwoSided = component.CastsShadowAsTwoSided();
    desc.shadowCacheBehavior =
        static_cast<render::RenderShadowCacheBehavior>(component.ShadowCacheBehavior());
    desc.castContactShadow = component.CastsContactShadow();
    desc.receivesDecals = component.ReceivesDecals();
    desc.affectDistanceFieldLighting = component.AffectsDistanceFieldLighting();
    desc.affectDynamicIndirectLighting = component.AffectsDynamicIndirectLighting();
    desc.holdout = component.IsHoldout();
    desc.castVolumetricTranslucentShadow =
        desc.castShadow && component.CastsVolumetricTranslucentShadow();
    desc.translucencySortPriority = component.TranslucencySortPriority();
    desc.renderCustomDepth = component.RendersCustomDepth();
    desc.customDepthStencilValue = static_cast<uint8>(component.CustomDepthStencilValue());
    desc.customDepthStencilMask =
        static_cast<render::RenderStencilMask>(component.CustomDepthStencilWriteMask());
    desc.virtualTexture.castHiddenShadow = component.CastsHiddenShadow();
    desc.visibleInMainPass = component.IsVisible();
    desc.visibleInRayTracing = component.IsVisibleInRayTracing();
    desc.maxDrawDistance = static_cast<double>(component.EffectiveMaxDrawDistance());
    desc.customPrimitiveData = component.CustomPrimitiveData();

    // UE GetSectionCenterAndVectors: component 중심(높이 0)과 한 변의 world 벡터다.
    const double size = static_cast<double>(component.componentSizeQuads);
    out.placement.center = desc.localToWorld.TransformPoint(Vec3d(size * 0.5, size * 0.5, 0.0));
    out.placement.axisX = desc.localToWorld.TransformVector(Vec3d(size, 0.0, 0.0));
    out.placement.axisY = desc.localToWorld.TransformVector(Vec3d(0.0, size, 0.0));
    out.placement.resolution = component.componentSizeQuads + 1;
    return Result<void>::Success();
}

bool TerrainRenderSameBox(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min == right.min && left.max == right.max;
}

bool TerrainRenderSameDeltas(Span<const float> left, Span<const float> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool TerrainRenderSameBlocks(Span<const Vec2> left, Span<const Vec2> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].x != right[index].x || left[index].y != right[index].y) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void>
TerrainComponent::ValidateHeightmapSlot(const TerrainHeightmapSlot& slot) const noexcept {
    if (!slot.heightmap) {
        return Result<void>::Success();
    }

    // 등록 전에도 불리므로 크기 셋을 먼저 본다.
    if (!TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(numSubsections)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // mip 수는 가장 거친 LOD(subsection 한 변 정점 2)보다 하나 많다(2.4절 렌더 데이터 규칙 2).
    const int32 mips = TerrainLodSettings::MaxLodIndex(subsectionSizeQuads) + 2;
    const int32 texels = numSubsections * (subsectionSizeQuads + 1);
    const IntVec2 size = slot.heightmap->Size();
    // LOD 오차는 관련 mip R = mips − 1개의 짝 수다(규칙 8).
    const usize deltas = static_cast<usize>((mips - 1) * (mips - 2) / 2);
    const usize blocks =
        render::TerrainHeightBlockCount(static_cast<uint32>(numSubsections * subsectionSizeQuads));
    if (slot.heightmap->MipCount() != mips || slot.texelOffset.x < 0 || slot.texelOffset.y < 0 ||
        slot.texelOffset.x % texels != 0 || slot.texelOffset.y % texels != 0 || texels > size.x ||
        texels > size.y || slot.texelOffset.x > size.x - texels ||
        slot.texelOffset.y > size.y - texels || slot.mipToMipMaxDeltas.Size() != deltas ||
        slot.heightBlocks.Size() != blocks) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> TerrainComponent::SetHeightmapSlot(TerrainHeightmapSlot&& slot) noexcept {
    if (auto valid = ValidateHeightmapSlot(slot); !valid) {
        return valid;
    }

    heightmapSlot_ = Move(slot);
    ResendRenderValues();
    return Result<void>::Success();
}

Result<void>
TerrainComponent::ValidateWeightmaps(const TerrainWeightmaps* weightmaps) const noexcept {
    if (weightmaps == nullptr) {
        return Result<void>::Success();
    }

    if (!TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(numSubsections)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 배치는 TerrainWeightmaps::Create가 검사했다.
    const int32 mips = TerrainLodSettings::MaxLodIndex(subsectionSizeQuads) + 2;
    const int32 texels = numSubsections * (subsectionSizeQuads + 1);
    for (const SharedPtr<TerrainRenderTexture>& texture : weightmaps->textures) {
        if (texture->Size() != IntVec2(texels, texels) || texture->MipCount() != mips) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void>
TerrainComponent::SetWeightmaps(SharedPtr<const TerrainWeightmaps> weightmaps) noexcept {
    if (auto valid = ValidateWeightmaps(weightmaps.Get()); !valid) {
        return valid;
    }

    weightmaps_ = Move(weightmaps);
    ResendRenderValues();
    return Result<void>::Success();
}

Result<void>
TerrainComponent::SetRenderData(TerrainHeightmapSlot&& slot,
                                SharedPtr<const TerrainWeightmaps> weightmaps) noexcept {
    if (auto valid = ValidateHeightmapSlot(slot); !valid) {
        return valid;
    }

    if (auto valid = ValidateWeightmaps(weightmaps.Get()); !valid) {
        return valid;
    }

    heightmapSlot_ = Move(slot);
    weightmaps_ = Move(weightmaps);
    ResendRenderValues();
    return Result<void>::Success();
}

Result<void> TerrainComponent::UpdateHeightmap(Span<const uint8> mips, const Box<double>& localBox,
                                               Span<const float> mipToMipMaxDeltas,
                                               Span<const Vec2> heightBlocks) noexcept {
    TerrainHeightmapSlot& slot = heightmapSlot_;
    if (!slot.heightmap) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 자리의 영역은 넣을 때 검사했으므로 여기서는 넘어온 값의 크기만 본다.
    const int32 texels = numSubsections * (subsectionSizeQuads + 1);
    if (mipToMipMaxDeltas.Size() != slot.mipToMipMaxDeltas.Size() ||
        heightBlocks.Size() != slot.heightBlocks.Size() ||
        mips.Size() != TerrainRenderTexture::MipChainByteSize(IntVec2(texels, texels),
                                                              slot.heightmap->MipCount())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool sameValues =
        TerrainRenderSameBox(slot.localBox, localBox) &&
        TerrainRenderSameDeltas(slot.mipToMipMaxDeltas.View(), mipToMipMaxDeltas) &&
        TerrainRenderSameBlocks(slot.heightBlocks.View(), heightBlocks);
    RenderTerrainScene* scene = HasWorld() ? GetWorld().GetRenderTerrainScene() : nullptr;
    auto uploaded = slot.heightmap->UpdateRegion(scene, slot.texelOffset, texels, mips);
    slot.localBox = localBox;
    for (usize index = 0; index < mipToMipMaxDeltas.Size(); ++index) {
        slot.mipToMipMaxDeltas[index] = mipToMipMaxDeltas[index];
    }

    for (usize index = 0; index < heightBlocks.Size(); ++index) {
        slot.heightBlocks[index] = heightBlocks[index];
    }

    // 텍스처 내용만 바뀌었으면 보낸 값은 그대로다(접점이 내용 revision을 올린다). 앞서 보내기에
    // 실패한 component는 자료 갱신이 다시 보낸다.
    if (!sameValues || !IsRenderSent()) {
        ResendRenderValues();
    }

    return uploaded;
}

void TerrainComponent::ResendRenderValues() noexcept {
    sendError_ = ErrorCode::None;
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->ComponentRenderValuesChanged(*this);
        }
    }

    RequestRenderResend();
}

void TerrainComponent::RequestRenderResend() noexcept {
    InvalidateBounds();
    if (!HasSystemState(SystemStateKind::Render)) {
        return;
    }

    if (renderState_.IsSent()) {
        SendRenderValues();
        return;
    }

    MarkRenderStateDirtyIfPresent();
}

RuntimeMaterialId TerrainComponent::RuntimeMaterial(int32 index) const noexcept {
    if (index < 0 || static_cast<usize>(index) >= renderState_.materials.Size() || !HasWorld()) {
        return RuntimeMaterialId{};
    }

    // 주인을 빌리지 못하면(파괴 중) null이다.
    auto dynamic = GetWorld().With<TerrainProxy>(
        GetOwner(), [](TerrainProxy& proxy) noexcept { return proxy.useDynamicMaterialInstance; });
    return dynamic && dynamic.Value() ? renderState_.materials[static_cast<usize>(index)].material
                                      : RuntimeMaterialId{};
}

void TerrainComponent::ApplyMaterialParameter(const TerrainMaterialParameterValue& value,
                                              uint64 previousRevision, uint64 revision) noexcept {
    RenderMaterialScene* scene = GetWorld().GetRenderMaterialScene();
    bool applied = scene != nullptr && renderState_.IsSent() &&
                   renderState_.materialParameterRevision == previousRevision;
    for (usize index = 0; applied && index < renderState_.materials.Size(); ++index) {
        const RuntimeMaterialId material = renderState_.materials[index].material;
        applied = material.IsNull() || terrain::SetMaterialParameter(*scene, material, value);
    }

    if (applied) {
        renderState_.materialParameterRevision = revision;
        return;
    }

    SyncMaterialParameters(revision);
}

void TerrainComponent::SyncMaterialParameters(uint64 revision) noexcept {
    if (renderState_.IsSent()) {
        // 번호가 어긋나 있으면 instance를 새로 만든다.
        if (renderState_.materialParameterRevision != revision) {
            RequestRenderResend();
        }

        return;
    }

    // 보내지 않은 component는 보낼 때 모든 값을 넣는다. 보내야 하는데 앞서 실패했으면 다시 보낸다.
    const RenderTerrainScene* scene = GetWorld().GetRenderTerrainScene();
    if (WantsRenderValues(scene != nullptr ? scene->ConnectionSerial() : 0)) {
        RequestRenderResend();
    }
}

ComponentBounds TerrainComponent::CalcBounds(const Transform& world) const noexcept {
    double negativeZ = negativeZBoundsExtension;
    double positiveZ = positiveZBoundsExtension;
    if (HasWorld()) {
        // 주인을 빌리지 못하면(파괴 중) component 값만 쓴다.
        (void)GetWorld().With<TerrainProxy>(GetOwner(), [&](TerrainProxy& proxy) noexcept {
            negativeZ += proxy.negativeZBoundsExtension;
            positiveZ += proxy.positiveZBoundsExtension;
        });
    }

    const Box<double>& box = heightmapSlot_.heightmap ? heightmapSlot_.localBox : cachedLocalBox;
    return TerrainRenderBounds::Compute(box, world, negativeZ, positiveZ).world;
}

bool TerrainComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> TerrainComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    NoteRenderStateChanged();
    SendRenderValues();
    return Result<void>::Success();
}

void TerrainComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    // 그림자 같은 값의 setter는 다시 만들기를 표시한다. 보낸 값을 남겨 두면 이어지는
    // CreateSystemState가 UpdateComponent로 고친다: 지형이 빠지는 프레임이 없고 머티리얼
    // instance도 다시 쓴다(3.10.2절 "다시 보내기").
    if (IsRecreatingSystemState(kind)) {
        return;
    }

    NoteRenderStateChanged();
    sendError_ = ErrorCode::None;
    RemoveRenderValues();
}

void TerrainComponent::NoteRenderStateChanged() noexcept {
    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ComponentRenderStateChanged(*this);
    }
}

void TerrainComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    ResendRenderValues();
}

bool TerrainComponent::WantsRenderValues(uint64 connectionSerial) const noexcept {
    // 숨은 component는 숨은 그림자 caster(castHiddenShadow)일 때만 보낸다(MeshComponent와 같다).
    const bool hiddenCaster = CastsHiddenShadow() && CastsShadow() && CastsDynamicShadow();
    return connectionSerial != 0 && heightmapSlot_.heightmap && (IsVisible() || hiddenCaster);
}

SlotHandle TerrainComponent::RenderSceneComponent() const noexcept {
    const RenderTerrainScene* scene = HasWorld() ? GetWorld().GetRenderTerrainScene() : nullptr;
    const bool isCurrent = scene != nullptr && renderState_.IsSent() &&
                           renderState_.connectionSerial == scene->ConnectionSerial();
    return isCurrent ? renderState_.component : SlotHandle{};
}

SceneRowRef TerrainComponent::SceneRow() const noexcept {
    const SlotHandle sent = RenderSceneComponent();
    const bool isComing = heightmapSlot_.heightmap &&
                          (sendError_ == ErrorCode::None || sendError_ == ErrorCode::NotReady);
    return !sent.IsNull() || isComing ? SceneRowRef{SceneRowKind::Terrain, sent} : SceneRowRef{};
}

void TerrainComponent::SendRenderValues() noexcept {
    RenderTerrainScene* scene = GetWorld().GetRenderTerrainScene();
    const uint64 serial = scene != nullptr ? scene->ConnectionSerial() : 0;
    if (!WantsRenderValues(serial)) {
        sendError_ = ErrorCode::None;
        RemoveRenderValues();
        return;
    }

    // 연결이 바뀌었으면 옛 handle은 이미 사라졌다.
    if (renderState_.IsSent() && renderState_.connectionSerial != serial) {
        RemoveRenderValues();
    }

    const Result<void> sent = TrySendRenderValues(*scene, serial);
    const ErrorCode reported = sendErrorSerial_ == serial ? sendError_ : ErrorCode::None;
    sendError_ = sent ? ErrorCode::None : sent.Error();
    sendErrorSerial_ = serial;
    if (sent) {
        return;
    }

    RemoveRenderValues();
    // 머티리얼 값을 프레임마다 주면 실패도 프레임마다 되풀이된다. 같은 오류는 한 번만 알린다.
    if (sendError_ != reported) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) is not drawn: its render values could "
                   "not be sent: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(sendError_));
    }
}

Result<void> TerrainComponent::TrySendRenderValues(RenderTerrainScene& scene,
                                                   uint64 serial) noexcept {
    TerrainComponentRenderValues values(TerrainAllocator());
    if (auto built = BuildTerrainComponentRenderValues(*this, values); !built) {
        return built;
    }

    const bool sent = renderState_.IsSent();
    const bool takesHeightmap = !sent || !(renderState_.heightmap == heightmapSlot_.heightmap);
    const bool takesWeightmaps = !sent || !(renderState_.weightmaps == weightmaps_);
    const bool entersGroup = !sent || renderState_.lodGroupKey != values.lodGroupKey;
    const TerrainCombinations& combinations = values.combinations;
    // 같은 조합이면 앞 instance를 그대로 쓴다. 얻지 못한 조합이 있으면 다시 해 보되 같은 실패를 또
    // 알리지는 않는다.
    const bool sameCombinations =
        sent && combinations.layers.View() == renderState_.combination.View() &&
        terrain::HasSameSources(combinations, values.materialCount, renderState_.materials.View());
    bool missing = false;
    for (const TerrainMaterialInstance& instance : renderState_.materials) {
        missing = missing || instance.IsMissing();
    }

    const bool reuses = sameCombinations && !takesHeightmap && !takesWeightmaps && !missing &&
                        renderState_.materialParameterRevision == values.materialParameterRevision;
    auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>();

    TerrainRenderState next;
    next.heightmap = heightmapSlot_.heightmap;
    next.weightmaps = weightmaps_;
    next.component = renderState_.component;
    next.connectionSerial = serial;
    next.lodGroupKey = values.lodGroupKey;
    next.materialParameterRevision = values.materialParameterRevision;
    // 그룹 격자 좌표는 들어갈 때 정하고 transform만 바뀌면 그대로 둔다(3.10.2절 — UE도 만들 때만
    // 정한다).
    next.gridCoord = renderState_.gridCoord;
    if (values.lodGroupKey == 0) {
        next.gridCoord =
            IntVec2(sectionBase.x / componentSizeQuads, sectionBase.y / componentSizeQuads);
    } else if (entersGroup) {
        if (subsystem == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto joined = subsystem->lodGroups_.Join(values.lodGroupKey, values.placement);
        if (!joined) {
            return Result<void>::Failure(joined.Error());
        }

        next.gridCoord = joined.Value();
    }

    // 새로 잡은 것만 되돌린다.
    bool heightmapTaken = false;
    bool weightmapsTaken = false;
    const auto undo = [&]() noexcept {
        terrain::ReleaseMaterialInstances(GetWorld(), next.materials);
        if (weightmapsTaken) {
            terrain::ReleaseWeightmaps(&scene, serial, *next.weightmaps);
        }

        if (heightmapTaken) {
            next.heightmap->Release(&scene, serial);
        }

        if (entersGroup && values.lodGroupKey != 0) {
            subsystem->lodGroups_.Leave(values.lodGroupKey);
        }
    };
    if (takesHeightmap) {
        if (auto acquired = next.heightmap->Acquire(scene); !acquired) {
            undo();
            return acquired;
        }

        heightmapTaken = true;
    }

    if (takesWeightmaps && next.weightmaps) {
        if (auto acquired = terrain::AcquireWeightmaps(scene, serial, *next.weightmaps);
            !acquired) {
            undo();
            return acquired;
        }

        weightmapsTaken = true;
    }

    if (!reuses) {
        const terrain::TerrainMaterialValues inputs{
            .combinations = combinations,
            .count = values.materialCount,
            .inputs = {.weightmaps = next.weightmaps.Get(),
                       .heightmap = next.heightmap->RenderTexture(),
                       .parameters = values.materialParameters},
            .sectionBase = sectionBase,
            .reportMissing = !(sameCombinations && missing),
        };
        auto made = terrain::CreateMaterialInstances(GetWorld(), inputs, next.materials);
        if (!made) {
            undo();
            return made;
        }
    }

    const Span<const TerrainMaterialInstance> instances =
        reuses ? renderState_.materials.View() : next.materials.View();
    if (auto reserved = values.sceneMaterials.TryReserve(instances.Size()); !reserved) {
        undo();
        return reserved;
    }

    for (const TerrainMaterialInstance& instance : instances) {
        (void)values.sceneMaterials.TryPushBack(SceneMaterialRef(instance.material));
    }

    if (next.weightmaps) {
        if (auto filled = FillWeightmapTextures(*next.weightmaps, values); !filled) {
            undo();
            return filled;
        }
    }

    values.desc.gridCoord = next.gridCoord;
    values.desc.heightmap = render::RenderTextureRef{next.heightmap->RenderTexture()};
    Result<void> written = Result<void>::Success();
    if (sent) {
        written = scene.UpdateComponent(next.component, values.desc, values.sceneMaterials.View());
    } else {
        auto added = scene.AddComponent(Handle(), values.desc, values.sceneMaterials.View());
        if (!added) {
            written = Result<void>::Failure(added.Error());
        } else if (added.Value().IsNull()) {
            written = Result<void>::Failure(ErrorCode::NotReady);
        } else {
            next.component = added.Value();
        }
    }

    if (!written) {
        undo();
        return written;
    }

    // 렌더 장면이 새 값을 받은 뒤 옛 머티리얼, 옛 텍스처, 옛 그룹을 놓는다. 아직 그려지는 옛
    // 머티리얼은 렌더 연결이 잡고 있다(RenderTerrainScene::AddComponent).
    next.combination = Move(values.combinations.layers);
    if (reuses) {
        next.materials = Move(renderState_.materials);
    }

    TerrainRenderState previous = Move(renderState_);
    renderState_ = Move(next);
    if (!reuses) {
        terrain::ReleaseMaterialInstances(GetWorld(), previous.materials);
    }

    if (sent && takesWeightmaps && previous.weightmaps) {
        terrain::ReleaseWeightmaps(&scene, previous.connectionSerial, *previous.weightmaps);
    }

    if (sent && takesHeightmap) {
        previous.heightmap->Release(&scene, previous.connectionSerial);
    }

    if (sent && entersGroup && previous.lodGroupKey != 0 && subsystem != nullptr) {
        subsystem->lodGroups_.Leave(previous.lodGroupKey);
    }

    // 값 바꾸기는 메시와 편집 표시를 남긴다(RenderTerrainScene::SetPolyteMesh, SetEditorDisplay).
    if (!sent) {
        ResendPolyteMesh(scene);
#if ROCKS_WITH_EDITOR_DATA
        ResendEditorDisplay(scene);
#endif
    }

    return Result<void>::Success();
}

void TerrainComponent::RemoveRenderValues() noexcept {
    if (!renderState_.IsSent()) {
        return;
    }

    TerrainRenderState previous = Move(renderState_);
    renderState_ = TerrainRenderState{};
    World& world = GetWorld();
    // World가 내려가며 접점이 먼저 떼어졌으면 기억만 지운다.
    RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (scene != nullptr && scene->ConnectionSerial() == previous.connectionSerial) {
        scene->RemoveComponent(previous.component);
    }

    terrain::ReleaseMaterialInstances(world, previous.materials);
    if (previous.weightmaps) {
        terrain::ReleaseWeightmaps(scene, previous.connectionSerial, *previous.weightmaps);
    }

    previous.heightmap->Release(scene, previous.connectionSerial);
    if (previous.lodGroupKey != 0) {
        if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->lodGroups_.Leave(previous.lodGroupKey);
        }
    }
}

Result<void> TerrainComponent::SetPolyteMesh(ObjectHandle mesh) noexcept {
    if (polyteMesh_ == mesh) {
        return Result<void>::Success();
    }

    const SlotHandle sent = RenderSceneComponent();
    if (!sent.IsNull()) {
        if (auto linked = GetWorld().GetRenderTerrainScene()->SetPolyteMesh(sent, mesh); !linked) {
            return linked;
        }
    }

    polyteMesh_ = mesh;
    return Result<void>::Success();
}

void TerrainComponent::OnCustomPrimitiveDataChanged() noexcept {
    // 아직 보내지 않았으면 보낼 때 지금 값을 싣는다.
    const SlotHandle sent = RenderSceneComponent();
    if (!sent.IsNull()) {
        auto set =
            GetWorld().GetRenderTerrainScene()->SetCustomPrimitiveData(sent, CustomPrimitiveData());
        if (!set) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) kept its earlier custom primitive "
                       "data: {Error}",
                       sectionBase.x, sectionBase.y, ErrorCodeName(set.Error()));
        }
    }

    if (!polyteMesh_.IsNull() && HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->ComponentCustomPrimitiveDataChanged(*this);
        }
    }
}

void TerrainComponent::ResendPolyteMesh(RenderTerrainScene& scene) noexcept {
    if (polyteMesh_.IsNull()) {
        return;
    }

    if (auto linked = scene.SetPolyteMesh(renderState_.component, polyteMesh_); !linked) {
        // heightmap으로 그리면 되므로 메시를 잊는다. 다음에 다시 잇는다.
        polyteMesh_ = ObjectHandle{};
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) is drawn without its Polyte mesh: "
                   "{Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(linked.Error()));
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainComponent::SetEditorDisplay(Span<const SceneMaterialRef> baseMaterials,
                                                Span<const SceneTerrainOverlay> overlays) noexcept {
    bool valid = true;
    for (const SceneMaterialRef& material : baseMaterials) {
        valid = valid && !material.IsNull();
    }

    for (const SceneTerrainOverlay& overlay : overlays) {
        valid = valid && !overlay.material.IsNull();
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainEditorDisplayState next;
    if (auto copied = next.baseMaterials.TryAppend(baseMaterials); !copied) {
        return copied;
    }

    if (auto copied = next.overlays.TryAppend(overlays); !copied) {
        return copied;
    }

    // 그리고 있지 않거나 연결이 바뀌었으면 새로 넣을 때 보낸다.
    RenderTerrainScene* scene = HasWorld() ? GetWorld().GetRenderTerrainScene() : nullptr;
    if (scene != nullptr && renderState_.IsSent() &&
        renderState_.connectionSerial == scene->ConnectionSerial()) {
        if (auto shown = scene->SetEditorDisplay(renderState_.component, baseMaterials, overlays);
            !shown) {
            return shown;
        }
    }

    editorDisplay_ = Move(next);
    return Result<void>::Success();
}

void TerrainComponent::ResendEditorDisplay(RenderTerrainScene& scene) noexcept {
    if (editorDisplay_.IsEmpty()) {
        return;
    }

    if (auto shown =
            scene.SetEditorDisplay(renderState_.component, editorDisplay_.baseMaterials.View(),
                                   editorDisplay_.overlays.View());
        !shown) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) is drawn without its editor display: "
                   "{Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(shown.Error()));
    }
}

void TerrainComponent::AfterEdit(const EditChange& change) noexcept {
    // 쓰기가 모두 끝난 뒤라 객체마다 한 번만 보낸다(TerrainProxy::AfterEdit와 같다).
    if (change.pathIndex != 0 || !HasWorld()) {
        return;
    }

    ResendRenderValues();
}

void TerrainComponent::AfterUndo(const UndoEvent& event) noexcept {
    (void)event;
    if (HasWorld()) {
        ResendRenderValues();
    }
}
#endif

} // namespace rocks
