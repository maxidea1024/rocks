#include "FoliageSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

bool FoliageKeyLess(const FoliageInstanceKey& left, const FoliageInstanceKey& right) noexcept {
    if (left.cell != right.cell) {
        return ObjectHandleLess(left.cell, right.cell);
    }

    return left.block != right.block ? left.block < right.block : left.id < right.id;
}

// 차례로 놓인 keys 가운데 지금 world에 있는 것마다 visit(key)을 부른다. visit이 거짓이면 멈춘다.
template <class Visit>
void VisitPresent(World& world, Span<const FoliageInstanceKey> keys, Visit&& visit) noexcept {
    bool isStopped = false;
    for (usize first = 0; !isStopped && first < keys.Size();) {
        usize last = first;
        while (last < keys.Size() && keys[last].cell == keys[first].cell) {
            ++last;
        }

        // 지워진 칸이면 읽지 못한다. 그 칸의 식생은 지금 없는 것이다.
        (void)world.With<FoliageCellComponent>(
            keys[first].cell, [&](const FoliageCellComponent& cell) noexcept {
                for (usize index = first; !isStopped && index < last; ++index) {
                    const FoliageInstanceKey& key = keys[index];
                    if (key.block < cell.Blocks().Size() &&
                        cell.Blocks()[key.block].Find(key.id) <
                            cell.Blocks()[key.block].instances.Size()) {
                        isStopped = !visit(key);
                    }
                }
            });
        first = last;
    }
}

} // namespace

Result<FoliageSelection> FoliageSelection::MakeSorted(Array<FoliageInstanceKey>&& keys) noexcept {
    FoliageSelection made;
    if (keys.IsEmpty()) {
        return Result<FoliageSelection>::Success(Move(made));
    }

    auto list = SharedPtr<List>::TryMake(FoliageAllocator());
    if (!list) {
        return Result<FoliageSelection>::Failure(list.Error());
    }

    made.list_ = Move(list.Value());
    made.list_->keys = Move(keys);
    return Result<FoliageSelection>::Success(Move(made));
}

Result<FoliageSelection> FoliageSelection::Make(Span<const FoliageInstanceKey> keys) noexcept {
    Array<FoliageInstanceKey> sorted(FoliageAllocator());
    if (auto copied = sorted.TryAppend(keys); !copied) {
        return Result<FoliageSelection>::Failure(copied.Error());
    }

    algo::Sort(sorted.View(), &FoliageKeyLess);
    usize kept = 0;
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (kept == 0 || !(sorted[kept - 1] == sorted[index])) {
            sorted[kept++] = sorted[index];
        }
    }

    (void)sorted.TryResize(kept);
    return MakeSorted(Move(sorted));
}

bool FoliageSelection::Contains(const FoliageInstanceKey& key) const noexcept {
    const Span<const FoliageInstanceKey> keys = Keys();
    usize first = 0;
    usize last = keys.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (FoliageKeyLess(keys[middle], key)) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < keys.Size() && keys[first] == key;
}

Result<FoliageSelection> FoliageSelection::Combine(Span<const FoliageInstanceKey> keys,
                                                   FoliageSelectionChange change) const noexcept {
    auto other = Make(keys);
    if (!other || change == FoliageSelectionChange::Replace) {
        return other;
    }

    const Span<const FoliageInstanceKey> old = Keys();
    const Span<const FoliageInstanceKey> added = other.Value().Keys();
    Array<FoliageInstanceKey> merged(FoliageAllocator());
    if (auto reserved = merged.TryReserve(old.Size() + added.Size()); !reserved) {
        return Result<FoliageSelection>::Failure(reserved.Error());
    }

    const bool keepsNew = change != FoliageSelectionChange::Remove;
    const bool keepsBoth = change == FoliageSelectionChange::Add;
    usize left = 0;
    usize right = 0;
    while (left < old.Size() || right < added.Size()) {
        if (right == added.Size() ||
            (left < old.Size() && FoliageKeyLess(old[left], added[right]))) {
            (void)merged.TryPushBack(old[left++]);
            continue;
        }

        const bool isOld = left < old.Size() && old[left] == added[right];
        if (isOld ? keepsBoth : keepsNew) {
            (void)merged.TryPushBack(added[right]);
        }

        left += isOld ? 1 : 0;
        ++right;
    }

    return MakeSorted(Move(merged));
}

Result<FoliageSelection>
FoliageSelection::Renamed(Span<const FoliageKeyChange> changes) const noexcept {
    HashMap<FoliageInstanceKey, FoliageInstanceKey> renamed(FoliageAllocator());
    if (auto reserved = renamed.Reserve(changes.Size()); !reserved) {
        return Result<FoliageSelection>::Failure(reserved.Error());
    }

    for (const FoliageKeyChange& change : changes) {
        (void)renamed.Insert(change.before, change.after);
    }

    Array<FoliageInstanceKey> keys(FoliageAllocator());
    if (auto reserved = keys.TryReserve(Count()); !reserved) {
        return Result<FoliageSelection>::Failure(reserved.Error());
    }

    for (const FoliageInstanceKey& key : Keys()) {
        const FoliageInstanceKey* after = renamed.Find(key);
        (void)keys.TryPushBack(after != nullptr ? *after : key);
    }

    return Make(keys.View());
}

Result<void> FoliageSelection::AppendPresent(World& world,
                                             Array<FoliageInstanceKey>& out) const noexcept {
    const Span<const FoliageInstanceKey> keys = Keys();
    if (auto reserved = out.TryReserve(out.Size() + keys.Size()); !reserved) {
        return reserved;
    }

    VisitPresent(world, keys, [&out](const FoliageInstanceKey& key) noexcept {
        (void)out.TryPushBack(key);
        return true;
    });
    return Result<void>::Success();
}

bool FoliageSelection::HasPresent(World& world) const noexcept {
    bool isFound = false;
    VisitPresent(world, Keys(), [&isFound](const FoliageInstanceKey&) noexcept {
        isFound = true;
        return false;
    });
    return isFound;
}

bool FoliageSelection::operator==(const FoliageSelection& other) const noexcept {
    const Span<const FoliageInstanceKey> left = Keys();
    const Span<const FoliageInstanceKey> right = other.Keys();
    if (left.Size() != right.Size() || left.Data() == right.Data()) {
        return left.Size() == right.Size();
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
