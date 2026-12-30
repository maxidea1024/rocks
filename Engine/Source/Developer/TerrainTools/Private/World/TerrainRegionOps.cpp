// 지형을 나누는 region 격자 바꾸기(Docs/Design/Terrain 9.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainComponentPlacer.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainNewComponent.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView GridSizeField("gridSizeInComponents");

// 바꾸기 전에 모으는 것이다. 여기까지는 World를 바꾸지 않는다.
struct GridMove {
    // 다시 만들 component와 그 사본이다.
    Array<TerrainNewComponent> components{TerrainAllocator()};
    // 지울 component와 충돌 짝이다.
    Array<ObjectHandle> doomed{TerrainAllocator()};
    // 선택돼 있던 component의 칸이다.
    Array<IntVec2> selected{TerrainAllocator()};
    usize bytes = 0;
};

Result<bool> GridRefuse(const Guid& terrain, StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "Terrain {Terrain} cannot change its region grid: {Reason}",
                 terrain, reason);
    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

Result<bool> GridFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} region grid could not be changed: failed to {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<bool>::Failure(error);
}

// 칸 key의 component를 가진 proxy가 새 격자에 맞는지다.
Result<bool> GridIsInPlace(World& world, const TerrainInfo& info, const TerrainRegionGrid& grid,
                           IntVec2 key) noexcept {
    const ObjectHandle proxy = info.ComponentProxy(key);
    if (!grid.HasRegions()) {
        return Result<bool>::Success(proxy == info.Owner());
    }

    if (proxy == info.Owner()) {
        return Result<bool>::Success(false);
    }

    const IntVec2 base = grid.SectionBaseOf(grid.CellOf(key), info.ComponentSizeQuads());
    return world.With<TerrainProxy>(
        proxy, [&](TerrainProxy& value) noexcept { return value.sectionBase == base; });
}

// 칸 key의 component와 충돌 짝을 복사해 out에 담는다.
Result<void> GridCopyComponent(World& world, const TerrainInfo& info, ObjectHandle component,
                               IntVec2 key, GridMove& out) noexcept {
    auto data = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept -> Result<TerrainComponentEditData> {
            if (value.EditData() == nullptr) {
                return Result<TerrainComponentEditData>::Failure(ErrorCode::InvalidArgument);
            }

            return value.EditData()->TryClone();
        });
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    TerrainNewComponent copy{.key = key, .editData = Move(data.Value())};
    copy.previousProxy = info.ComponentProxy(key);
    if (auto captured =
            copy.fields.Capture(world, component, TerrainObjectFieldValues::Fields::Edited);
        !captured) {
        return captured;
    }

    if (auto added = out.doomed.TryPushBack(component); !added) {
        return added;
    }

    if (const ObjectHandle pair = info.FindCollisionComponent(key); !pair.IsNull()) {
        if (auto captured =
                copy.collisionFields.Capture(world, pair, TerrainObjectFieldValues::Fields::Edited);
            !captured) {
            return captured;
        }

        if (auto added = out.doomed.TryPushBack(pair); !added) {
            return added;
        }
    }

    out.bytes += TerrainLayerOpsDataBytes(copy.editData);
    return out.components.TryPushBack(Move(copy));
}

// 자리가 맞지 않는 component를 모두 복사한다. 격자의 크기를 바꾸면(isResized) 주인이 그대로 갖는
// 것만 빼고 모두다. 옛 region은 옛 칸의 이름을 가져서 다시 쓰지 않는다.
Result<void> GridCollect(World& world, const TerrainInfo& info, const TerrainSelection* selection,
                         const TerrainRegionGrid& grid, bool isResized, GridMove& out) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        const IntVec2 key = *info.ComponentKey(component);
        auto inPlace = isResized && grid.HasRegions() ? Result<bool>::Success(false)
                                                      : GridIsInPlace(world, info, grid, key);
        if (!inPlace) {
            return Result<void>::Failure(inPlace.Error());
        }

        if (inPlace.Value()) {
            continue;
        }

        if (selection != nullptr && selection->IsComponentSelected(component)) {
            if (auto added = out.selected.TryPushBack(key); !added) {
                return added;
            }
        }

        if (auto copied = GridCopyComponent(world, info, component, key, out); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

struct GridWrite {
    World* world = nullptr;
    int32 size = 0;
};

EditWrite GridWriteField(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& change = *static_cast<const GridWrite*>(user);
    EditWrite result;
    auto written = change.world->With<Terrain>(
        object, [&](Terrain& owner) noexcept { owner.gridSizeInComponents = change.size; });
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 주인의 격자 값을 편집으로 바꾼다(Transaction이 열려 있으면 저절로 기록된다).
Result<void> GridSetSize(World& world, ObjectHandle owner, int32 size) noexcept {
    PathStep step;
    for (const FieldSchema& schema : GeneratedType<Terrain>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == GridSizeField) {
            step.fieldId = schema.id;
        }
    }

    GridWrite write{.world = &world, .size = size};
    const EditItem item{PropertyPath{Span<const PathStep>(&step, 1)}, EditChangeKind::Committed};
    const EditRequest request{.objects = Span<const ObjectHandle>(&owner, 1),
                              .items = Span<const EditItem>(&item, 1),
                              .origin = EditOrigin::Tool};
    auto edited = EditObjects(world.Objects(), world.Access(), request, &GridWriteField, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    return edited.Value().failed == 0 && edited.Value().partial == 0
               ? Result<void>::Success()
               : Result<void>::Failure(edited.Value().firstError);
}

Result<void> GridDestroyEmpty(World& world, const TerrainInfo& info,
                              TerrainChangeSink& sink) noexcept {
    Array<ObjectHandle> regions(TerrainAllocator());
    for (usize index = 0; index < info.RegionCount(); ++index) {
        if (auto added = regions.TryPushBack(info.RegionAt(index)); !added) {
            return added;
        }
    }

    return TerrainDestroyEmptyRegions(world, info, regions.View(), sink);
}

// 구멍을 앞 proxy의 것이 아닌 구멍 머티리얼로 그리게 된 component가 있으면 알린다. "구멍 머티리얼
// 없음"을 뜻하는 덮어쓰기가 없어 지킬 수 없다.
void GridNoteHoles(const Guid& terrain, Span<const TerrainNewComponent> components) noexcept {
    usize count = 0;
    for (const TerrainNewComponent& component : components) {
        count += component.holesTakeNewMaterial ? 1 : 0;
    }

    if (count != 0) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain}: the holes of {Count} components are now drawn with the "
                     "hole material of the actor they moved to; their old actor had none",
                     terrain, count);
    }
}

Result<void> GridReselect(const TerrainInfo& info, Span<const IntVec2> keys,
                          TerrainSelection& selection) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    for (const IntVec2& key : keys) {
        if (auto added = components.TryPushBack(info.FindComponent(key)); !added) {
            return added;
        }
    }

    return selection.AddComponents(components.View());
}

} // namespace

Result<bool> ChangeTerrainGridSize(World& world, const Guid& terrainGuid,
                                   int32 gridSizeInComponents, TerrainChangeSink& sink) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem != nullptr) {
        (void)subsystem->PruneGone(terrainGuid);
    }

    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr || info->Owner().IsNull()) {
        return GridRefuse(terrainGuid, "the world has no loaded owner of this terrain");
    }

    if (!TerrainRegionGrid::IsValidSize(gridSizeInComponents)) {
        return GridRefuse(terrainGuid, "the size must be 0 to 256 components");
    }

    const ObjectHandle owner = info->Owner();
    auto current = TerrainReadGridSize(world, *info);
    if (!current) {
        return GridFailed(terrainGuid, "read the current grid", current.Error());
    }

    TerrainSelection* selection = subsystem->FindSelection(terrainGuid);
    const bool isResized = current.Value() != gridSizeInComponents;
    GridMove move;
    if (auto collected = GridCollect(world, *info, selection,
                                     TerrainRegionGrid{gridSizeInComponents}, isResized, move);
        !collected) {
        return GridFailed(terrainGuid, "copy the components", collected.Error());
    }

    if (!isResized && move.components.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    if (isResized) {
        if (auto set = GridSetSize(world, owner, gridSizeInComponents); !set) {
            return GridFailed(terrainGuid, "store the new grid", set.Error());
        }
    }

    if (!move.components.IsEmpty()) {
        // 같은 칸을 두 component가 가질 수 없어, 모두 지운 뒤에 만든다. 주인이 남아 색인도 남는다.
        if (auto destroyed = sink.DestroyComponents(world, move.doomed.View()); !destroyed) {
            return GridFailed(terrainGuid, "remove the components from their actors",
                              destroyed.Error());
        }

        TerrainComponentPlacer placer(world, *subsystem, terrainGuid, sink);
        const auto regions = isResized ? TerrainComponentPlacer::Regions::AlwaysNew
                                       : TerrainComponentPlacer::Regions::Reuse;
        if (auto placed = placer.Place(gridSizeInComponents, move.components.View(), regions);
            !placed) {
            return GridFailed(terrainGuid, placer.Step(), placed.Error());
        }

        GridNoteHoles(terrainGuid, move.components.View());
    }

    // 비어 있던 region도 옛 격자의 것이므로 함께 없앤다.
    if (auto emptied = GridDestroyEmpty(world, *info, sink); !emptied) {
        return GridFailed(terrainGuid, "destroy the empty regions", emptied.Error());
    }

    if (move.components.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    if (move.bytes > sink.SnapshotBudgetBytes()) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain}: the {Count} components moved to the new region grid hold "
                     "{Bytes} bytes of edit data, more than the undo history keeps ({Budget} "
                     "bytes); the change cannot be undone",
                     terrainGuid, move.components.Size(), move.bytes, sink.SnapshotBudgetBytes());
    }

    if (selection != nullptr && !move.selected.IsEmpty()) {
        if (auto kept = GridReselect(*info, move.selected.View(), *selection); !kept) {
            return GridFailed(terrainGuid, "select the components again", kept.Error());
        }
    }

    if (auto requested = subsystem->RequestFullMerge(terrainGuid, TerrainMergeKind::Heightmap |
                                                                      TerrainMergeKind::Weightmap);
        !requested) {
        return GridFailed(terrainGuid, "request the merge", requested.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
