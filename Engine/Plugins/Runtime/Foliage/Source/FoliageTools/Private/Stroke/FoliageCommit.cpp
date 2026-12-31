#include "FoliageCommit.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"

#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/World.h>

namespace rocks {

namespace {

// 식생 번호 순인 rows에서 id의 Actor다. 없으면 0이다.
Guid FindFoliageActorRow(Span<const FoliageInstanceActor> rows, uint32 id) noexcept {
    usize first = 0;
    usize last = rows.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (rows[middle].id < id) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < rows.Size() && rows[first].id == id ? rows[first].actor : Guid{};
}

// 한 묶음에서 다른 묶음으로 옮긴 식생의 Actor는 만들 것과 지울 것에 함께 있다. 둘 다에서 뺀다. 같은
// 번호로 지웠다 다시 만들면 Actor의 handle이 바뀐다. 옮기기 전에 이미 지워진 Actor는 만들 것에만
// 있고 클래스가 없다. 옮기는 일이 지운 Actor를 되살리지는 않으므로 그것도 뺀다.
Result<void> DropMovedFoliageActors(FoliageCommit& commit) noexcept {
    if (commit.spawns.IsEmpty()) {
        return Result<void>::Success();
    }

    HashSet<Guid> spawned(FoliageAllocator());
    if (auto reserved = spawned.Reserve(commit.spawns.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageActorSpawn& spawn : commit.spawns) {
        (void)spawned.Add(spawn.params.entityGuid);
    }

    HashSet<Guid> moved(FoliageAllocator());
    if (auto reserved = moved.Reserve(commit.destroyed.Size()); !reserved) {
        return reserved;
    }

    usize kept = 0;
    for (const FoliageActorRemoval& removal : commit.destroyed) {
        if (spawned.Contains(removal.entity)) {
            (void)moved.Add(removal.entity);
        } else {
            commit.destroyed[kept++] = removal;
        }
    }

    (void)commit.destroyed.TryRemoveAt(kept, commit.destroyed.Size() - kept);
    kept = 0;
    for (const FoliageActorSpawn& spawn : commit.spawns) {
        if (!moved.Contains(spawn.params.entityGuid) && !(spawn.type == TypeId{})) {
            commit.spawns[kept++] = spawn;
        }
    }

    (void)commit.spawns.TryRemoveAt(kept, commit.spawns.Size() - kept);
    return Result<void>::Success();
}

} // namespace

Result<void> AddFoliageActors(World& world, const FoliageBlockChange& change, TypeId type,
                              FoliageCommit& out) noexcept {
    // 앞의 묶음이 더한 것은 다시 보지 않는다.
    const usize firstSpawn = out.spawns.Size();
    ObjectHandle owner;
    Transform place;
    auto read = world.With<FoliageCellComponent>(
        change.cell, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            owner = cell.GetOwner();
            place = cell.WorldTransformOrComponents();
            if (change.block >= cell.Blocks().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& block = cell.Blocks()[change.block];
            for (const FoliageInstanceActor& row : change.actorsAfter) {
                const usize at = block.Find(row.id);
                if (at == block.instances.Size() ||
                    FindFoliageActorRow(change.actorsBefore.View(), row.id) == row.actor) {
                    continue;
                }

                FoliageActorSpawn spawn;
                spawn.type = type;
                spawn.params = SpawnParams::At(FoliageActorTransform(place, block.instances[at]));
                spawn.params.replacesRootTransform = true;
                spawn.params.entityGuid = row.actor;
                spawn.cell = owner;
                if (auto pushed = out.spawns.TryPushBack(spawn); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!read) {
        return read;
    }

    auto level = world.GetActorLevel(owner);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    for (usize index = firstSpawn; index < out.spawns.Size(); ++index) {
        out.spawns[index].params.level = level.Value();
    }

    usize next = 0;
    for (const FoliageInstanceActor& row : change.actorsBefore) {
        if (FindFoliageActorRow(change.actorsAfter.View(), row.id) == row.actor) {
            continue;
        }

        // 다른 것이 먼저 지웠을 수 있다.
        const ObjectHandle actor = ResolveFoliageActor(world, change.cell, row.actor);
        if (actor.IsNull()) {
            continue;
        }

        while (next < change.before.Size() && change.before[next].id < row.id) {
            ++next;
        }

        FoliageActorRemoval removal;
        removal.entity = row.actor;
        removal.actor = actor;
        if (next < change.before.Size() && change.before[next].id == row.id) {
            removal.place = FoliageActorTransform(place, change.before[next]);
        }

        if (auto pushed = out.destroyed.TryPushBack(removal); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CommitFoliage(World& world, FoliageChangeSink& sink, FoliageCommit&& commit) noexcept {
    if (auto dropped = DropMovedFoliageActors(commit); !dropped) {
        return dropped;
    }

    Array<ObjectHandle> made(FoliageAllocator());
    if (auto reserved = made.TryReserve(commit.spawns.Size()); !reserved) {
        return reserved;
    }

    Array<ObjectHandle> destroyed(FoliageAllocator());
    if (auto reserved = destroyed.TryReserve(commit.destroyed.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageActorRemoval& removal : commit.destroyed) {
        auto returned = removal.place ? MoveFoliageActor(world, removal.actor, *removal.place)
                                      : Result<void>::Success();
        if (!returned) {
            return returned;
        }

        (void)destroyed.TryPushBack(removal.actor);
    }

    if (auto prepared = sink.Prepare(world, Move(commit.changes), Move(commit.bases)); !prepared) {
        return prepared;
    }

    auto done = commit.spawns.IsEmpty() ? Result<void>::Success()
                                        : sink.SpawnActors(world, commit.spawns.View());
    if (done && !destroyed.IsEmpty()) {
        done = sink.DestroyActors(world, destroyed.View());
        for (usize index = 0; !done && index < commit.spawns.Size(); ++index) {
            EntityRef entity(FoliageAllocator());
            entity.entity = commit.spawns[index].params.entityGuid;
            const ObjectHandle actor = world.Resolve(entity, commit.spawns[index].params.level);
            if (!actor.IsNull()) {
                (void)made.TryPushBack(actor);
            }
        }
    }

    if (!done) {
        sink.Discard(world, made.View());
        return done;
    }

    sink.Record(world);
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
