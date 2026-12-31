#include "FoliageBaseIndex.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

void FoliageBaseIndex::Clear() noexcept {
    cells_.Clear();
    spawnedTotal_ = 0;
}

Result<void> FoliageBaseIndex::Refresh(World& world) noexcept {
    auto refreshed = RefreshCells(world);
    if (!refreshed) {
        Clear();
    }

    return refreshed;
}

Result<EntityRef> FoliageBaseIndex::ReadRef(World& world, const FoliageBaseCell& cell,
                                            uint32 row) noexcept {
    using Out = Result<EntityRef>;
    EntityRef ref(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        cell.component, [&](const FoliageCellComponent& value) noexcept -> Result<void> {
            if (row >= value.Bases().Size()) {
                return Result<void>::Success();
            }

            auto made = value.Bases()[row].component.ToRef(FoliageAllocator());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            ref = Move(made.Value());
            return Result<void>::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    return Out::Success(Move(ref));
}

Result<ObjectHandle> FoliageBaseIndex::FindComponent(World& world, const FoliageBaseCell& cell,
                                                     uint32 row) noexcept {
    using Out = Result<ObjectHandle>;
    auto ref = ReadRef(world, cell, row);
    if (!ref) {
        return Out::Failure(ref.Error());
    }

    return Out::Success(ref.Value().entity == Guid{} ? ObjectHandle{}
                                                     : world.Resolve(ref.Value(), cell.level));
}

Result<ObjectHandle> FoliageBaseIndex::FindComponentIn(World& world, const FoliageBaseCell& cell,
                                                       uint32 row, ObjectHandle actor) noexcept {
    using Out = Result<ObjectHandle>;
    auto ref = ReadRef(world, cell, row);
    if (!ref) {
        return Out::Failure(ref.Error());
    }

    if (ref.Value().entity == Guid{}) {
        return Out::Success(ObjectHandle{});
    }

    // World 안 번호라 어느 Level에서 찾아도 같다.
    ref.Value().entity = world.GetEntityId(actor);
    return Out::Success(ref.Value().entity == Guid{} ? ObjectHandle{} : world.Resolve(ref.Value()));
}

Result<void> FoliageBaseIndex::RefreshCells(World& world) noexcept {
    using Out = Result<void>;
    Array<ObjectHandle> present(FoliageAllocator());
    if (const auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>()) {
        if (auto listed = foliage->AppendCells(present); !listed) {
            return listed;
        }
    }

    bool isSame = present.Size() == cells_.Size();
    for (usize index = 0; isSame && index < present.Size(); ++index) {
        isSame = present[index] == cells_[index].component;
    }

    if (!isSame) {
        HashMap<ObjectHandle, usize> known(FoliageAllocator());
        for (usize index = 0; index < cells_.Size(); ++index) {
            if (auto added = known.Insert(cells_[index].component, index); !added) {
                return Out::Failure(added.Error());
            }
        }

        Array<FoliageBaseCell> next(FoliageAllocator());
        if (auto reserved = next.TryReserve(present.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle component : present) {
            FoliageBaseCell cell;
            if (const usize* const at = known.Find(component)) {
                cell = Move(cells_[*at]);
            }

            cell.component = component;
            (void)next.TryPushBack(Move(cell));
        }

        cells_ = Move(next);
    }

    const bool hasNewActors = spawnedTotal_ != world.SpawnedActorTotal();
    spawnedTotal_ = world.SpawnedActorTotal();
    for (FoliageBaseCell& cell : cells_) {
        ObjectHandle owner;
        uint64 revision = 0;
        (void)world.With<FoliageCellComponent>(cell.component,
                                               [&](const FoliageCellComponent& value) noexcept {
                                                   owner = value.GetOwner();
                                                   revision = value.BasesRevision();
                                                   cell.place = value.WorldTransformOrComponents();
                                               });
        const bool isNew = cell.level.IsNull() || revision != cell.revision;
        if (isNew) {
            auto level = world.GetActorLevel(owner);
            cell.level = level ? level.Value() : ObjectHandle{};
            cell.revision = revision;
            if (auto read = ReadBases(world, cell); !read) {
                return read;
            }
        }

        for (FoliageBaseStart& base : cell.bases) {
            if (auto refreshed = RefreshBase(world, cell, base, isNew || hasNewActors);
                !refreshed) {
                return refreshed;
            }
        }
    }

    return Out::Success();
}

Result<void> FoliageBaseIndex::ReadBases(World& world, FoliageBaseCell& cell) noexcept {
    cell.bases.Clear();
    return world.With<FoliageCellComponent>(
        cell.component, [&](const FoliageCellComponent& value) noexcept -> Result<void> {
            if (auto reserved = cell.bases.TryReserve(value.Bases().Size()); !reserved) {
                return reserved;
            }

            for (usize row = 0; row < value.Bases().Size(); ++row) {
                if (!value.Bases()[row].component.IsNull()) {
                    FoliageBaseStart base;
                    base.row = static_cast<uint32>(row);
                    (void)cell.bases.TryPushBack(base);
                }
            }

            return Result<void>::Success();
        });
}

Result<void> FoliageBaseIndex::RefreshBase(World& world, const FoliageBaseCell& cell,
                                           FoliageBaseStart& base, bool hasNewActors) noexcept {
    const auto place = [&]() noexcept {
        return static_cast<bool>(world.With<SceneComponent>(
            base.component, [&base](const SceneComponent& value) noexcept {
                base.owner = value.GetOwner();
                base.place = value.WorldTransformOrComponents();
            }));
    };
    if (base.component.IsNull() ? !hasNewActors : place()) {
        return Result<void>::Success();
    }

    auto found = FindComponent(world, cell, base.row);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    base.component = found.Value();
    if (base.component.IsNull() || !place()) {
        base.component = {};
        base.owner = {};
    }

    ReadTerrain(world, base);
    return Result<void>::Success();
}

void FoliageBaseIndex::ReadTerrain(World& world, FoliageBaseStart& base) noexcept {
    base.terrain = {};
    if (base.component.IsNull() ||
        !world.With<TerrainCollisionComponent>(base.component,
                                               [](const TerrainCollisionComponent&) noexcept {})) {
        return;
    }

    (void)world.With<TerrainProxy>(base.owner, [&base](const TerrainProxy& proxy) noexcept {
        base.terrain = proxy.terrainGuid;
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
