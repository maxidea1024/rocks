// 지형 component의 렌더 송신(Docs/Design/Terrain 3.10.2절 — UE FLandscapeComponentSceneProxy 생성자
// L/Private/LandscapeRender.cpp:1385–1595, ULandscapeComponent::CalcBounds
// L/Private/Landscape.cpp:2308–2320).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/Render/TerrainLodMaterials.h>
#include <Terrain/Render/TerrainLodSettings.h>
#include <Terrain/Render/TerrainRenderBounds.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/TerrainHeightBlocks.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks {

namespace {

// LOD 그룹 키가 없는 지형의 렌더 그룹 키는 지형 GUID에서 만든다. 최상위 bit로 사용자 키(32 bit)와
// 겹치지 않게 가른다.
constexpr uint64 TerrainRenderGuidKeyBit = uint64{1} << 63;

// component 하나를 보낼 값이다. desc.lodToMaterial은 materials를 가리킨다.
struct TerrainComponentRenderValues {
    explicit TerrainComponentRenderValues(Allocator& allocator) noexcept
        : materials(allocator), sceneMaterials(allocator) {
    }

    render::TerrainRenderDesc desc;
    TerrainLodMaterials materials;
    // materials 순으로 렌더 장면에 보내는 값이다.
    Array<SceneMaterialRef> sceneMaterials;
    // proxy의 LOD 그룹 키(0이면 그룹 없음)와 그 그룹에 들어갈 배치다.
    uint32 lodGroupKey = 0;
    TerrainLodGroupPlacement placement;
};

render::RenderLocalBounds
TerrainRenderLocalBoundsOf(const BoxSphereBounds<double>& bounds) noexcept {
    render::RenderLocalBounds local;
    local.center = bounds.origin;
    local.extent = bounds.boxExtent;
    local.sphereRadius = bounds.sphereRadius;
    return local;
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
            out.lodGroupKey = proxy.lodGroupKey;
            desc.lodGroupKey = proxy.lodGroupKey != 0
                                   ? uint64{proxy.lodGroupKey}
                                   : Hash<Guid>{}(proxy.terrainGuid) | TerrainRenderGuidKeyBit;

            const TerrainLodMaterialSource componentSource{
                component.overrideMaterial.asset, component.perLodOverrideMaterials.View()};
            const TerrainLodMaterialSource proxySource{proxy.terrainMaterial.asset,
                                                       proxy.perLodOverrideMaterials.View()};
            return out.materials.Build(componentSource, proxySource, lod.lastLodIndex + 1);
        });
    if (!read) {
        return read;
    }

    if (auto reserved = out.sceneMaterials.TryEnsureCapacity(out.materials.materials.Size());
        !reserved) {
        return reserved;
    }

    for (const AssetId material : out.materials.materials) {
        (void)out.sceneMaterials.TryPushBack(material);
    }

    desc.sectionBase = component.sectionBase;
    desc.componentSizeQuads = static_cast<uint32>(component.componentSizeQuads);
    desc.subsectionSizeQuads = static_cast<uint32>(component.subsectionSizeQuads);
    desc.numSubsections = static_cast<uint32>(component.numSubsections);
    desc.localToWorld = component.WorldMatrix();
    desc.localBounds = TerrainRenderLocalBoundsOf(bounds.local);
    desc.bounds = bounds.world;
    desc.heightmapScaleBias = slot.scaleBias;
    desc.lodToMaterial = out.materials.lodToMaterial.View();
    desc.mipToMipMaxDeltas = slot.mipToMipMaxDeltas.View();
    desc.heightBlocks = slot.heightBlocks.View();
    // component의 lodBias 필드는 보내지 않는다: desc.lodBias는 스트리밍으로 빠진 mip 수이고 mip
    // 전체가 늘 있다.
    desc.lodBias = 0;
    desc.castShadow = component.CastsShadow() && component.CastsDynamicShadow();
    desc.castContactShadow = component.CastsContactShadow();
    desc.receivesDecals = component.ReceivesDecals();
    desc.holdout = component.IsHoldout();
    desc.castVolumetricTranslucentShadow =
        desc.castShadow && component.CastsVolumetricTranslucentShadow();
    desc.translucencySortPriority = component.TranslucencySortPriority();
    desc.renderCustomDepth = component.RendersCustomDepth();
    desc.customDepthStencilValue = static_cast<uint8>(component.CustomDepthStencilValue());
    desc.visibleInMainPass = component.IsVisible();
    desc.maxDrawDistance = static_cast<double>(component.EffectiveMaxDrawDistance());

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
        mips.Size() != TerrainHeightmap::MipChainByteSize(IntVec2(texels, texels),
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

    SendRenderValues();
    return Result<void>::Success();
}

void TerrainComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    RemoveRenderValues();
}

void TerrainComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    ResendRenderValues();
}

void TerrainComponent::SendRenderValues() noexcept {
    RenderTerrainScene* scene = GetWorld().GetRenderTerrainScene();
    const uint64 serial = scene != nullptr ? scene->ConnectionSerial() : 0;
    // 숨은 component는 숨은 그림자 caster(castHiddenShadow)일 때만 보낸다(MeshComponent와 같다).
    const bool hiddenCaster = CastsHiddenShadow() && CastsShadow() && CastsDynamicShadow();
    if (serial == 0 || !heightmapSlot_.heightmap || !(IsVisible() || hiddenCaster)) {
        RemoveRenderValues();
        return;
    }

    // 연결이 바뀌었으면 옛 handle은 이미 사라졌다.
    if (renderState_.IsSent() && renderState_.connectionSerial != serial) {
        RemoveRenderValues();
    }

    if (auto sent = TrySendRenderValues(*scene, serial); !sent) {
        RemoveRenderValues();
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) is not drawn: its render values could "
                   "not be sent: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(sent.Error()));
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
    const bool entersGroup = !sent || renderState_.lodGroupKey != values.lodGroupKey;
    auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>();

    TerrainRenderState next;
    next.heightmap = heightmapSlot_.heightmap;
    next.component = renderState_.component;
    next.connectionSerial = serial;
    next.lodGroupKey = values.lodGroupKey;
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

    const auto leaveNewGroup = [&]() noexcept {
        if (entersGroup && values.lodGroupKey != 0) {
            subsystem->lodGroups_.Leave(values.lodGroupKey);
        }
    };
    if (takesHeightmap) {
        if (auto acquired = next.heightmap->Acquire(scene); !acquired) {
            leaveNewGroup();
            return acquired;
        }
    }

    values.desc.gridCoord = next.gridCoord;
    values.desc.heightmap = render::RenderTextureRef{next.heightmap->RenderTexture()};
    // 구멍 머티리얼은 TN5가 보낸다(3.10절).
    const SceneMaterialRef holeMaterial;
    Result<void> written = Result<void>::Success();
    if (sent) {
        written = scene.UpdateComponent(next.component, values.desc, values.sceneMaterials.View(),
                                        holeMaterial);
    } else {
        auto added = scene.AddComponent(values.desc, values.sceneMaterials.View(), holeMaterial);
        if (!added) {
            written = Result<void>::Failure(added.Error());
        } else if (added.Value().IsNull()) {
            written = Result<void>::Failure(ErrorCode::NotReady);
        } else {
            next.component = added.Value();
        }
    }

    if (!written) {
        if (takesHeightmap) {
            next.heightmap->Release(&scene, serial);
        }

        leaveNewGroup();
        return written;
    }

    // 렌더 장면이 새 값을 받은 뒤 옛 heightmap과 옛 그룹을 놓는다.
    TerrainRenderState previous = Move(renderState_);
    renderState_ = Move(next);
    if (sent && takesHeightmap) {
        previous.heightmap->Release(&scene, previous.connectionSerial);
    }

    if (sent && entersGroup && previous.lodGroupKey != 0 && subsystem != nullptr) {
        subsystem->lodGroups_.Leave(previous.lodGroupKey);
    }

    return Result<void>::Success();
}

void TerrainComponent::RemoveRenderValues() noexcept {
    if (!renderState_.IsSent()) {
        return;
    }

    const TerrainRenderState previous = Move(renderState_);
    renderState_ = TerrainRenderState{};
    World& world = GetWorld();
    // World가 내려가며 접점이 먼저 떼어졌으면 기억만 지운다.
    RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (scene != nullptr && scene->ConnectionSerial() == previous.connectionSerial) {
        scene->RemoveComponent(previous.component);
    }

    previous.heightmap->Release(scene, previous.connectionSerial);
    if (previous.lodGroupKey != 0) {
        if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->lodGroups_.Leave(previous.lodGroupKey);
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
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
