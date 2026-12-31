#include <SkeletonView/SkeletonSelection.h>

#include <Core/Move.h>
#include <SkeletonView/SkeletonModel.h>

namespace rocks::editor {

namespace skeleton_selection_file {

namespace {

bool SameItems(Span<const SkeletonItemRef> a, Span<const SkeletonItemRef> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace skeleton_selection_file

using namespace skeleton_selection_file;

bool SkeletonSelection::IsSelected(const SkeletonItemRef& item) const noexcept {
    for (const SkeletonItemRef& picked : items_) {
        if (picked == item) {
            return true;
        }
    }

    return false;
}

bool SkeletonSelection::HasSocket() const noexcept {
    for (const SkeletonItemRef& picked : items_) {
        if (picked.IsSocket()) {
            return true;
        }
    }

    return false;
}

void SkeletonSelection::Select(Array<SkeletonItemRef>&& items) noexcept {
    const Array<SkeletonItemRef>& next = items;
    if (!SameItems(items_.View(), next.View())) {
        items_ = Move(items);
        changed_.Broadcast();
    }

    picked_.Broadcast();
}

Result<void> SkeletonSelection::SelectOne(const SkeletonItemRef& item) noexcept {
    Array<SkeletonItemRef> items(items_.GetAllocator());
    if (auto added = items.TryPushBack(item); !added) {
        return added;
    }

    Select(Move(items));
    return Result<void>::Success();
}

Result<void> SkeletonSelection::Toggle(const SkeletonItemRef& item) noexcept {
    for (usize index = 0; index < items_.Size(); ++index) {
        if (items_[index] == item) {
            (void)items_.TryRemoveAt(index);
            changed_.Broadcast();
            picked_.Broadcast();
            return Result<void>::Success();
        }
    }

    if (auto added = items_.TryPushBack(item); !added) {
        return added;
    }

    changed_.Broadcast();
    picked_.Broadcast();
    return Result<void>::Success();
}

void SkeletonSelection::Clear() noexcept {
    if (!items_.IsEmpty()) {
        items_.Clear();
        changed_.Broadcast();
        picked_.Broadcast();
    }
}

void SkeletonSelection::KeepIn(const SkeletonModel& model) noexcept {
    usize kept = 0;
    for (const SkeletonItemRef& item : items_) {
        if (const uint32 found = model.Find(item); found != NoSkeletonItem) {
            items_[kept++] = model.Items()[found].ref;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)items_.TryResize(kept);
}

} // namespace rocks::editor
