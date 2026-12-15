// 지형 component의 등록 규칙과 편집 원천 소유(Docs/Design/Terrain 2.2절 TN2b 세부·2.3절 — UE
// ULandscapeComponent::OnRegister, L/Private/Landscape.cpp:1360–1395).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

namespace {

// 등록 검사에 쓰는 주인 값이다(World::With 범위 밖으로 옮긴다).
struct TerrainComponentOwnerValues {
    IntVec2 sectionBase{};
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
    TerrainSharedRenderSettings renderSettings;
};

bool TerrainComponentSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

TerrainComponent::TerrainComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), weightmapLayerAllocations(allocator),
      mipToMipMaxDeltas(allocator) {
}

TerrainComponent::~TerrainComponent() noexcept = default;

Vec3d TerrainComponent::ExpectedRelativeLocation(IntVec2 sectionBase,
                                                 IntVec2 proxySectionBase) noexcept {
    return Vec3d(static_cast<double>(sectionBase.x - proxySectionBase.x),
                 static_cast<double>(sectionBase.y - proxySectionBase.y), 0.0);
}

Result<void> TerrainComponent::OnRegister() noexcept {
    World& world = GetWorld();
    auto owner = world.With<TerrainProxy>(GetOwner(), [](TerrainProxy& proxy) noexcept {
        TerrainComponentOwnerValues values;
        values.sectionBase = proxy.sectionBase;
        values.componentSizeQuads = proxy.componentSizeQuads;
        values.subsectionSizeQuads = proxy.subsectionSizeQuads;
        values.numSubsections = proxy.numSubsections;
        values.renderSettings = proxy.SharedRenderSettings();
        return values;
    });
    if (!owner) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: its owner actor is not a "
                   "terrain proxy",
                   sectionBase.x, sectionBase.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainComponentOwnerValues& values = owner.Value();
    const bool validSize = TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) &&
                           TerrainSizing::IsValidNumSubsections(numSubsections) &&
                           componentSizeQuads == subsectionSizeQuads * numSubsections;
    const bool sameSize = componentSizeQuads == values.componentSizeQuads &&
                          subsectionSizeQuads == values.subsectionSizeQuads &&
                          numSubsections == values.numSubsections;
    if (!validSize || !sameSize) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: size {Component}/"
                   "{Subsection}/{Count} is invalid or differs from its terrain proxy "
                   "({OwnerComponent}/{OwnerSubsection}/{OwnerCount})",
                   sectionBase.x, sectionBase.y, componentSizeQuads, subsectionSizeQuads,
                   numSubsections, values.componentSizeQuads, values.subsectionSizeQuads,
                   values.numSubsections);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto base = PrimitiveComponent::OnRegister(); !base) {
        return base;
    }

    // UE는 위치에서 SectionBase를 거꾸로 고치는 검사도 하지만(Landscape.cpp:1369–1380) Rocks는
    // sectionBase를 원본으로 하는 한 방향만 둔다(:1383–1395).
    const Transform expected(
        Quatd::Identity(), ExpectedRelativeLocation(sectionBase, values.sectionBase), Vec3d::One());
    const Transform current = RelativeTransform();
    if (!TerrainComponentSameTransform(current, expected)) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain component at section ({X}, {Y}) had relative location ({OldX}, "
                     "{OldY}, {OldZ}) that disagrees with its section base; moved to ({NewX}, "
                     "{NewY}, 0)",
                     sectionBase.x, sectionBase.y, current.translation.x, current.translation.y,
                     current.translation.z, expected.translation.x, expected.translation.y);
        if (auto moved = SetRelativeTransform(expected); !moved) {
            PrimitiveComponent::OnUnregister();
            return moved;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto applied = values.renderSettings.ApplyTo(*this); !applied) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: the render settings of its "
                   "terrain proxy are invalid",
                   sectionBase.x, sectionBase.y);
        PrimitiveComponent::OnUnregister();
        return applied;
    }
#endif

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainComponent::SetEditData(TerrainComponentEditData&& data) noexcept {
    if (data.componentSizeQuads != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<TerrainComponentEditData>::TryMake(TerrainAllocator(), Move(data));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    editData_ = Move(made.Value());
    return Result<void>::Success();
}
#endif

} // namespace rocks
