#include "ScreenCanvasImages.h"

#include <Core/Move.h>

namespace rocks {

void ScreenCanvasImages::Begin(ui::UiAssetResolver* resolver) noexcept {
    if (resolver != resolver_) {
        Clear();
        resolver_ = resolver;
    }

    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        // 죽은 해석기의 주소를 새 해석기가 다시 쓸 수 있다.
        if (++entry.idle > IdleFrames || !entry.lease.IsResolverAlive()) {
            continue;
        }

        if (kept != index) {
            entries_[kept] = Move(entry);
        }

        ++kept;
    }

    // 범위가 목록 안이라 실패하지 않는다.
    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
}

Result<ui::UiAssetState> ScreenCanvasImages::Use(ui::UiAssetKey key) noexcept {
    using Found = Result<ui::UiAssetState>;
    for (Entry& entry : entries_) {
        if (entry.lease.Key() == key) {
            entry.idle = 0;
            return Found::Success(entry.lease.Find());
        }
    }

    if (resolver_ == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    auto lease = resolver_->Acquire(key);
    if (!lease) {
        return Found::Failure(lease.Error());
    }

    const ui::UiAssetState state = lease.Value().Find();
    if (auto added = entries_.TryPushBack(Entry{Move(lease.Value()), 0}); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(state);
}

void ScreenCanvasImages::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks
