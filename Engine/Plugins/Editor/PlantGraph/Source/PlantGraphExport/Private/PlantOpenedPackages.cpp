#include "PlantOpenedPackages.h"

namespace rocks::plant {

Result<void> PlantOpenedPackages::BeginStep() noexcept {
    before_.Clear();
    auto listed = packages_.CollectOpen(before_);
    isInStep_ = static_cast<bool>(listed);
    return listed;
}

Result<void> PlantOpenedPackages::EndStep() noexcept {
    auto tracked = Track();
    isInStep_ = false;
    return tracked;
}

Result<void> PlantOpenedPackages::Track() noexcept {
    if (!isInStep_) {
        return Result<void>::Success();
    }

    Array<AssetId> now(opened_.GetAllocator());
    if (auto listed = packages_.CollectOpen(now); !listed) {
        return listed;
    }

    for (const AssetId id : now) {
        if (before_.Contains(id) || opened_.Contains(id)) {
            continue;
        }

        if (auto added = opened_.TryPushBack(id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<usize> PlantOpenedPackages::Mark() noexcept {
    auto tracked = Track();
    return tracked ? Result<usize>::Success(opened_.Size())
                   : Result<usize>::Failure(tracked.Error());
}

Result<void> PlantOpenedPackages::CloseFrom(usize mark) noexcept {
    if (auto tracked = Track(); !tracked) {
        return tracked;
    }

    Array<AssetId> kept(opened_.GetAllocator());
    Array<AssetId> now(opened_.GetAllocator());
    if (auto listed = packages_.CollectOpen(now); !listed) {
        return listed;
    }

    for (const AssetId id : now) {
        bool isClosed = false;
        for (usize index = mark; index < opened_.Size(); ++index) {
            isClosed = isClosed || opened_[index] == id;
        }

        if (!isClosed) {
            if (auto added = kept.TryPushBack(id); !added) {
                return added;
            }
        }
    }

    auto closed = packages_.DiscardOpened(kept.View());
    while (opened_.Size() > mark) {
        (void)opened_.TryPopBack();
    }

    return closed;
}

} // namespace rocks::plant
