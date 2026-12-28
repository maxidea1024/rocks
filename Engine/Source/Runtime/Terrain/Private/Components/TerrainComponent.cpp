// 지형 component의 등록 규칙과 편집 소스 소유(Docs/Design/Terrain 2.2절 TN2b 세부·2.3절 — UE
// ULandscapeComponent 생성자 L/Private/Landscape.cpp:302–347, 위치 검사 PostLoad :1353–1395).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <Terrain/Render/TerrainPendingRenderData.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainPartPlacement.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/NativeEditData.h>
#include <World/World.h>

namespace rocks {

namespace {

// UE ULandscapeComponent 생성자의 TranslucencySortPriority다.
constexpr int32 TerrainComponentTranslucencySortPriority = -1;

// 등록 검사에 쓰는 주인 값이다(World::With 범위 밖으로 옮긴다).
struct TerrainComponentOwnerValues {
    ObjectHandle root;
    IntVec2 sectionBase{};
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
    TerrainSharedRenderSettings renderSettings;
    // 주인이 들고 있던 이 component의 렌더 자료다(Tryout 복제 — 없으면 heightmap이 null).
    TerrainPendingRenderData renderData;
};

// 글로 온 layer 이름을 names의 이름으로 바꿔 weightmap 묶음을 만든다(없으면 null). 오류: 이름을
// 만들지 못함, TerrainWeightmaps::Create의 오류.
Result<SharedPtr<const TerrainWeightmaps>>
TerrainComponentPendingWeightmaps(NamePool& names, TerrainPendingRenderData& data) noexcept {
    using Out = Result<SharedPtr<const TerrainWeightmaps>>;
    if (!data.hasWeightmaps) {
        return Out::Success(nullptr);
    }

    for (usize index = 0; index < data.allocations.Size(); ++index) {
        if (data.layerNames[index].IsEmpty()) {
            continue;
        }

        auto name = names.TryIntern(data.layerNames[index].View());
        if (!name) {
            return Out::Failure(name.Error());
        }

        data.allocations[index].layerName = name.Value();
    }

    return TerrainWeightmaps::Create(data.allocations.View(), Move(data.weightmapTextures));
}

} // namespace

TerrainComponent::TerrainComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), weightmapLayerAllocations(allocator),
      mipToMipMaxDeltas(allocator), grassTypes(allocator), overrideMaterial(allocator),
      overrideHoleMaterial(allocator), perLodOverrideMaterials(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      layerAllowList(allocator)
#endif
{
    // UE 생성자와 같다(충돌 profile NoCollision — DefaultCollisionProfileName, 충돌은 짝
    // TerrainCollisionComponent가 맡는다).
    SetMobility(ComponentMobility::Static);
    useAsOccluder_ = true;
    allowCullDistanceVolume_ = false;
    translucencySortPriority_ = TerrainComponentTranslucencySortPriority;
    generateOverlapEvents_ = false;
}

TerrainComponent::~TerrainComponent() noexcept = default;

Vec3d TerrainComponent::ExpectedRelativeLocation(IntVec2 sectionBase,
                                                 IntVec2 proxySectionBase) noexcept {
    return terrain::ExpectedPartLocation(sectionBase, proxySectionBase);
}

Result<void> TerrainComponent::OnRegister() noexcept {
    World& world = GetWorld();
    auto owner = world.With<TerrainProxy>(GetOwner(), [this](TerrainProxy& proxy) noexcept {
        TerrainComponentOwnerValues values;
        values.root = proxy.SceneRootHandle();
        values.sectionBase = proxy.sectionBase;
        values.componentSizeQuads = proxy.componentSizeQuads;
        values.subsectionSizeQuads = proxy.subsectionSizeQuads;
        values.numSubsections = proxy.numSubsections;
        values.renderSettings = proxy.SharedRenderSettings();
        (void)proxy.TakePendingRenderData(sectionBase, values.renderData);
        return values;
    });
    if (!owner) {
        if (owner.Error() == ErrorCode::TypeMismatch) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) rejected: its owner actor is not a "
                       "terrain proxy",
                       sectionBase.x, sectionBase.y);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) rejected: its owner actor could not "
                   "be read: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    TerrainComponentOwnerValues& values = owner.Value();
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

    if (auto placed = terrain::PlaceTerrainPart(*this, "Terrain component", values.root,
                                                sectionBase, values.sectionBase);
        !placed) {
        return placed;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 렌더 값 하나가 거부돼도 등록은 막지 않는다(UE는 대입이라 실패가 없다 — 나머지 값은 들어간다).
    if (auto applied = values.renderSettings.ApplyTo(*this); !applied) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) kept some previous render values: "
                   "the render settings of its terrain proxy were rejected: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(applied.Error()));
    }
#endif

    // Render 상태를 만들기 전에 넣어 첫 상태가 바로 보낸다(3.10.3절 "Tryout").
    if (values.renderData.slot.heightmap) {
        auto weightmaps =
            TerrainComponentPendingWeightmaps(*world.Objects().Names(), values.renderData);
        auto valid = weightmaps ? ValidateHeightmapSlot(values.renderData.slot)
                                : Result<void>::Failure(weightmaps.Error());
        if (valid) {
            valid = ValidateWeightmaps(weightmaps.Value().Get());
        }

        if (valid) {
            heightmapSlot_ = Move(values.renderData.slot);
            weightmaps_ = Move(weightmaps.Value());
        } else {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) is not drawn: the copied render "
                       "data does not fit it: {Error}",
                       sectionBase.x, sectionBase.y, ErrorCodeName(valid.Error()));
        }
    }

    // 저장한 이름 목록이 어긋나면 grass만 없다.
    if (auto table = MakeGrassTypeTable(grassTypes.View()); table) {
        grassTypes_ = Move(table.Value());
    } else {
        grassTypes_ = SharedPtr<const TerrainGrassTypeTable>{};
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) has no grass: its saved grass types "
                   "are not valid: {Error}",
                   sectionBase.x, sectionBase.y, ErrorCodeName(table.Error()));
    }

    auto registered = PrimitiveComponent::OnRegister();
    if (!registered) {
        return registered;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RegisterComponent(*this);
    }

    return registered;
}

void TerrainComponent::OnUnregister() noexcept {
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->UnregisterComponent(*this);
        }
    }

    polyteMesh_ = ObjectHandle{};
    PrimitiveComponent::OnUnregister();
}

Result<void> TerrainComponent::SetGrassMap(SharedPtr<const TerrainGrassMap> map) noexcept {
    if (map && map->ComponentSizeQuads() != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    grassMap_ = Move(map);
    NotifyGrassChanged();
    return Result<void>::Success();
}

Result<SharedPtr<const TerrainGrassTypeTable>>
TerrainComponent::MakeGrassTypeTable(Span<const TerrainNamedGrassType> types) noexcept {
    using Made = Result<SharedPtr<const TerrainGrassTypeTable>>;
    if (types.IsEmpty() || !HasWorld()) {
        return Made::Success(SharedPtr<const TerrainGrassTypeTable>{});
    }

    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    return TerrainGrassTypeTable::FromNames(types, *names);
}

Result<void> TerrainComponent::SetGrassTypes(Array<TerrainNamedGrassType>&& types) noexcept {
    auto table = MakeGrassTypeTable(types.View());
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    grassTypes = Move(types);
    grassTypes_ = Move(table.Value());
    NotifyGrassChanged();
    return Result<void>::Success();
}

void TerrainComponent::NotifyGrassChanged() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ComponentGrassChanged(*this);
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainComponent::StoreGrassMap(TerrainStoredGrassMap&& stored,
                                             Array<TerrainNamedGrassType>&& types) noexcept {
    if (!editData_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (stored.map && stored.map->ComponentSizeQuads() != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (stored.collision &&
        (!stored.map || stored.collision->ComponentSizeQuads() != componentSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto table = MakeGrassTypeTable(types.View());
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    editData_->grass = Move(stored);
    grassTypes = Move(types);
    grassTypes_ = Move(table.Value());
    NotifyGrassChanged();
    return Result<void>::Success();
}

Result<void> TerrainComponent::SetEditData(TerrainComponentEditData&& data) noexcept {
    if (data.componentSizeQuads != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<TerrainComponentEditData>::TryMake(TerrainAllocator(), Move(data));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    editData_ = Move(made.Value());
    NotifyEditDataReplaced();
    return Result<void>::Success();
}

void TerrainComponent::ResetEditData() noexcept {
    editData_.Reset();
    NotifyEditDataReplaced();
}

Result<void> TerrainComponent::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    if (!editData_) {
        return Result<void>::Success();
    }

    TerrainMergeKind pending = TerrainMergeKind::None;
    TerrainEditDataOwner owner;
    owner.sectionBase = sectionBase;
    if (HasWorld()) {
        if (const auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            pending = subsystem->PendingMergeOf(*this);
        }

        // World에 등록하지 못한 지형도 자기 값은 안다.
        (void)GetWorld().With<TerrainProxy>(GetOwner(), [&](TerrainProxy& proxy) noexcept {
            owner.terrainGuid = proxy.terrainGuid;
        });
    }

    Array<uint8> bytes(TerrainAllocator());
    if (auto written = TerrainEditDataFormat::TryWrite(*editData_, bytes, pending, owner);
        !written) {
        return written;
    }

    return out.Write(bytes.View());
}

Result<void> TerrainComponent::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    const Span<const uint8> bytes = in.Bytes();
    if (bytes.Size() == 0) {
        ResetEditData();
        return Result<void>::Success();
    }

    auto read = TerrainEditDataFormat::TryRead(bytes);
    if (!read) {
        ResetEditData();
        return Result<void>::Failure(read.Error());
    }

    if (auto set = SetEditData(Move(read.Value())); !set) {
        ResetEditData();
        return set;
    }

    return Result<void>::Success();
}

void TerrainComponent::NotifyEditDataReplaced() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ComponentEditDataReplaced(*this);
    }
}
#endif

} // namespace rocks
