#include "FoliageCellTable.h"

#include "FoliageCellAccess.h"

#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/World.h>

namespace rocks {

FoliageCellTable::FoliageCellTable(World& world) noexcept : world_(&world) {
}

Result<ObjectHandle> FoliageCellTable::Find(const FoliageCellKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    const ObjectHandle level = key.level.IsNull() ? FoliageDefaultLevel(*world_) : key.level;
    if (auto read = ReadLevel(level); !read) {
        return Out::Failure(read.Error());
    }

    const Array<ObjectHandle>* const actors = cells_.Find(Place{level, key.cell});
    return Out::Success(actors != nullptr ? PickFoliageCell(*world_, key, actors->View())
                                          : ObjectHandle{});
}

Result<void> FoliageCellTable::Add(const FoliageCellKey& key, ObjectHandle actor) noexcept {
    const ObjectHandle level = key.level.IsNull() ? FoliageDefaultLevel(*world_) : key.level;
    // 아직 읽지 않은 Level이면 읽을 때 함께 든다.
    for (const ObjectHandle known : levels_) {
        if (known == level) {
            return Put(Place{level, key.cell}, actor);
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageCellTable::ReadLevel(ObjectHandle level) noexcept {
    for (const ObjectHandle known : levels_) {
        if (known == level) {
            return Result<void>::Success();
        }
    }

    if (auto reserved = levels_.TryReserve(levels_.Size() + 1); !reserved) {
        return reserved;
    }

    Array<ObjectHandle> actors(FoliageAllocator());
    auto listed = world_->With<Level>(level, [&actors](Level& value) noexcept -> Result<void> {
        return actors.TryAppend(value.Actors());
    });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle actor : actors) {
        // 다른 형의 Actor와 파괴 중인 Actor는 With가 실패한다.
        auto number = world_->With<FoliageCellActor>(
            actor, [](const FoliageCellActor& cell) noexcept { return cell.cell; });
        if (!number) {
            continue;
        }

        if (auto put = Put(Place{level, number.Value()}, actor); !put) {
            // 덜 읽은 표로 답하지 않는다.
            cells_.Clear();
            levels_.Clear();
            return put;
        }
    }

    (void)levels_.TryPushBack(level);
    return Result<void>::Success();
}

Result<void> FoliageCellTable::Put(const Place& place, ObjectHandle actor) noexcept {
    Array<ObjectHandle>* actors = cells_.Find(place);
    if (actors == nullptr) {
        if (auto added = cells_.Insert(place, Array<ObjectHandle>(FoliageAllocator())); !added) {
            return Result<void>::Failure(added.Error());
        }

        actors = cells_.Find(place);
    }

    return actors->TryPushBack(actor);
}

} // namespace rocks
