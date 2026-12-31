#include <FoliageTools/Stroke/FoliageBlockChange.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"

#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 식생을 따라 옮길 Actor다.
struct FoliageActorMove {
    Guid actor{};
    Transform place;
};

// wanted의 줄을 적고 other에만 있는 줄을 뺀다. 둘 다 식생 번호 순이다.
Result<void> ApplyFoliageActorRows(FoliageCellComponent& cell, uint32 block,
                                   Span<const FoliageInstanceActor> wanted,
                                   Span<const FoliageInstanceActor> other) noexcept {
    Array<FoliageInstanceActor> rows(FoliageAllocator());
    if (auto reserved = rows.TryReserve(wanted.Size() + other.Size()); !reserved) {
        return reserved;
    }

    usize next = 0;
    for (const FoliageInstanceActor& row : other) {
        while (next < wanted.Size() && wanted[next].id < row.id) {
            (void)rows.TryPushBack(wanted[next++]);
        }

        if (next == wanted.Size() || wanted[next].id != row.id) {
            (void)rows.TryPushBack(FoliageInstanceActor{row.id, Guid{}});
        }
    }

    while (next < wanted.Size()) {
        (void)rows.TryPushBack(wanted[next++]);
    }

    return cell.SetActors(block, rows.View());
}

} // namespace

Result<void> ApplyFoliageChange(World& world, const FoliageBlockChange& change,
                                bool toBefore) noexcept {
    const Array<FoliageInstance>& wanted = toBefore ? change.before : change.after;
    const Array<FoliageInstance>& other = toBefore ? change.after : change.before;
    const auto& wantedActors = toBefore ? change.actorsBefore : change.actorsAfter;
    const auto& otherActors = toBefore ? change.actorsAfter : change.actorsBefore;
    Array<FoliageActorMove> moves(FoliageAllocator());
    auto applied = world.With<FoliageCellComponent>(
        change.cell, [&](FoliageCellComponent& cell) noexcept -> Result<void> {
            using Out = Result<void>;
            if (change.block >= cell.Blocks().Size()) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& block = cell.Blocks()[change.block];
            Array<uint32> removed(FoliageAllocator());
            Array<FoliageInstance> moved(FoliageAllocator());
            Array<FoliageInstance> restored(FoliageAllocator());
            usize next = 0;
            for (const FoliageInstance& instance : other) {
                while (next < wanted.Size() && wanted[next].id < instance.id) {
                    ++next;
                }

                const bool isKept = next < wanted.Size() && wanted[next].id == instance.id;
                if (isKept || block.Find(instance.id) == block.instances.Size()) {
                    continue;
                }

                if (auto pushed = removed.TryPushBack(instance.id); !pushed) {
                    return pushed;
                }
            }

            for (const FoliageInstance& instance : wanted) {
                const usize at = block.Find(instance.id);
                const bool isMissing = at == block.instances.Size();
                if (!isMissing && block.instances[at] == instance) {
                    continue;
                }

                if (auto pushed = (isMissing ? restored : moved).TryPushBack(instance); !pushed) {
                    return pushed;
                }
            }

            if (auto set = cell.SetInstances(change.block, moved.View()); !set) {
                return set;
            }

            if (auto back = cell.RestoreInstances(change.block, restored.View()); !back) {
                return back;
            }

            if (auto gone = cell.RemoveInstances(change.block, removed.View()); !gone) {
                return gone;
            }

            if (auto rows = ApplyFoliageActorRows(cell, change.block, wantedActors.View(),
                                                  otherActors.View());
                !rows) {
                return rows;
            }

            if (cell.Actors().IsEmpty()) {
                return Out::Success();
            }

            // 앞에서 실패해 다시 부른 것일 수 있으므로 이번에 바뀐 것만이 아니라 모두 맞춘다.
            const Transform place = cell.WorldTransformOrComponents();
            for (const FoliageInstance& instance : wanted) {
                const Guid actor = cell.FindActor(change.block, instance.id);
                if (actor == Guid{}) {
                    continue;
                }

                FoliageActorMove move;
                move.actor = actor;
                move.place = FoliageActorTransform(place, instance);
                if (auto pushed = moves.TryPushBack(move); !pushed) {
                    return pushed;
                }
            }

            return Out::Success();
        });
    if (!applied) {
        return applied;
    }

    Optional<ErrorCode> failed;
    for (const FoliageActorMove& move : moves) {
        const ObjectHandle actor = ResolveFoliageActor(world, change.cell, move.actor);
        auto placed =
            actor.IsNull() ? Result<void>::Success() : MoveFoliageActor(world, actor, move.place);
        if (!placed && !failed) {
            failed = placed.Error();
        }
    }

    return failed ? Result<void>::Failure(*failed) : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
