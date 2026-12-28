#include "OpenedPackages.h"

#include "ClipRetargetLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::clip_retarget {

namespace {

usize PlaceOf(Span<const AssetId> sorted, AssetId id) noexcept {
    return algo::LowerBound(sorted, id, [](const AssetId& left, const AssetId& key) noexcept {
        return GuidLess(left.value, key.value);
    });
}

} // namespace

OpenedPackages::OpenedPackages(EditorPackageSet& set, Allocator& allocator) noexcept
    : set_(&set), before_(allocator) {
}

OpenedPackages::~OpenedPackages() {
    if (!begun_) {
        return;
    }

    if (keepsEvery_) {
        Log::Error(LogClipRetarget, "The packages opened for retargeting stay open: {}",
                   ErrorCodeName(ErrorCode::OutOfMemory));
        return;
    }

    if (auto closed = set_->CloseTemporary(before_.View()); !closed) {
        Log::Error(LogClipRetarget, "Cannot close the packages opened for retargeting: {}",
                   ErrorCodeName(closed.Error()));
    }
}

Result<void> OpenedPackages::Begin() noexcept {
    auto collected = set_->CollectOpen(before_);
    begun_ = collected.IsOk();
    return collected;
}

bool OpenedPackages::WasOpen(AssetId id) const noexcept {
    const usize at = PlaceOf(before_.View(), id);
    return at < before_.Size() && before_[at] == id;
}

void OpenedPackages::KeepReferencesOf(AssetId id) noexcept {
    if (WasOpen(id) && !KeepAll(id)) {
        keepsEvery_ = true;
    }
}

Result<void> OpenedPackages::KeepAll(AssetId from) noexcept {
    // 앞에서 열려 있던 것이 가리키는 것은 이미 before_에 있으므로, 새로 더한 것만 따라간다.
    Array<AssetId> reached(before_.GetAllocator());
    Array<AssetId> direct(before_.GetAllocator());
    if (auto added = reached.TryPushBack(from); !added) {
        return added;
    }

    for (usize next = 0; next < reached.Size(); ++next) {
        if (auto listed = set_->References(reached[next], direct); !listed) {
            return listed;
        }

        for (const AssetId id : direct) {
            if (WasOpen(id)) {
                continue;
            }

            auto step = before_.TryInsert(id, PlaceOf(before_.View(), id));
            if (step) {
                step = reached.TryPushBack(id);
            }

            if (!step) {
                return step;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::clip_retarget
