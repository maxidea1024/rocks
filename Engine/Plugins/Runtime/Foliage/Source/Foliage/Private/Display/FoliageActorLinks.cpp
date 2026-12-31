#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageActorLinks.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 이미 지운 Actor면 아무 일도 하지 않는다.
void ListFoliageActor(World& world, ObjectHandle actor, bool listed) noexcept {
    (void)world.With<Actor>(actor,
                            [listed](Actor& value) noexcept { value.SetListedInOutliner(listed); });
}

} // namespace

Result<void> FoliageActorLinks::Hold(ObjectHandle actor) noexcept {
    if (bool* known = held_.Find(actor)) {
        *known = false;
        return Result<void>::Success();
    }

    auto added = held_.Insert(actor, false);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void FoliageActorLinks::Release(ObjectHandle actor) noexcept {
    if (bool* known = held_.Find(actor)) {
        *known = true;
        isStale_ = true;
    }
}

Result<void> FoliageActorLinks::ReadRows(World& world, const FoliageDisplayCell& cell) noexcept {
    rows_.Clear();
    return world.With<FoliageCellComponent>(
        cell.component, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (auto reserved = rows_.TryReserve(component.Actors().Size()); !reserved) {
                return reserved;
            }

            for (const FoliageActorRef& ref : component.Actors()) {
                Row row;
                row.place = Place{cell.component, ref.block, ref.id};
                row.actor = ref.actor.entity;
                (void)rows_.TryPushBack(row);
            }

            return Result<void>::Success();
        });
}

void FoliageActorLinks::Sync(World& world,
                             Span<const UniquePtr<FoliageDisplayCell>> cells) noexcept {
    // 판 번호는 모든 칸에서 늘기만 하므로 가장 큰 것만 견주면 된다.
    uint64 revision = 0;
    for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
        revision = math::Max(revision, cell->actorsRevision);
    }

    const bool hasActors = revision != 0 || !places_.IsEmpty();
    const uint64 actors = world.SpawnedActorTotal();
    if (!isStale_ && revision == seenRevision_ && (!hasActors || actors == seenActors_)) {
        return;
    }

    HashMap<ObjectHandle, Place> places(FoliageAllocator());
    EntityRef ref(FoliageAllocator());
    for (const UniquePtr<FoliageDisplayCell>& cell : cells) {
        if (cell->actorsRevision == 0) {
            continue;
        }

        auto owner = world.With<FoliageCellComponent>(
            cell->component,
            [](const FoliageCellComponent& component) noexcept { return component.GetOwner(); });
        auto level = owner ? world.GetActorLevel(owner.Value())
                           : Result<ObjectHandle>::Failure(owner.Error());
        if (!level) {
            // 곧 등록을 풀 칸이다.
            continue;
        }

        if (!ReadRows(world, *cell)) {
            return;
        }

        for (const Row& row : rows_) {
            ref.entity = row.actor;
            const ObjectHandle actor = world.Resolve(ref, level.Value());
            if (!actor.IsNull() && !places.Insert(actor, row.place)) {
                return;
            }
        }
    }

    for (const auto& entry : places) {
        ListFoliageActor(world, entry.key, false);
    }

    for (const auto& entry : places_) {
        if (places.Find(entry.key) == nullptr && held_.Find(entry.key) == nullptr) {
            // 식생에서 뺀 Actor다.
            ListFoliageActor(world, entry.key, true);
        }
    }

    places_ = Move(places);
    (void)held_.EraseIf([&](const ObjectHandle& actor, const bool& isReleased) noexcept {
        if (isReleased && places_.Find(actor) == nullptr) {
            ListFoliageActor(world, actor, true);
        }

        return isReleased;
    });
    seenActors_ = actors;
    seenRevision_ = revision;
    isStale_ = false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
