#include "FoliageCommit.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"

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

} // namespace

Result<void> AddFoliageActors(World& world, const FoliageBlockChange& change, TypeId type,
                              FoliageCommit& out) noexcept {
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

    for (FoliageActorSpawn& spawn : out.spawns) {
        spawn.params.level = spawn.cell == owner ? level.Value() : spawn.params.level;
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

        if (next < change.before.Size() && change.before[next].id == row.id) {
            if (auto moved = MoveFoliageActor(world, actor,
                                              FoliageActorTransform(place, change.before[next]));
                !moved) {
                return moved;
            }
        }

        if (auto pushed = out.destroyed.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CommitFoliage(World& world, FoliageChangeSink& sink, FoliageCommit&& commit) noexcept {
    Array<ObjectHandle> made(FoliageAllocator());
    if (auto reserved = made.TryReserve(commit.spawns.Size()); !reserved) {
        return reserved;
    }

    if (auto prepared = sink.Prepare(world, Move(commit.changes)); !prepared) {
        return prepared;
    }

    auto done = commit.spawns.IsEmpty() ? Result<void>::Success()
                                        : sink.SpawnActors(world, commit.spawns.View());
    if (done && !commit.destroyed.IsEmpty()) {
        done = sink.DestroyActors(world, commit.destroyed.View());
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
