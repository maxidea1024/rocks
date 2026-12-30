#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveBlends.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<bool>
AnimationGraphLiveBlends::Read(Span<const SharedPtr<const AnimationBlendData>> blends) noexcept {
    Result<bool> read = Fill(blends);
    if (!read) {
        Clear();
    }

    return read;
}

Result<bool>
AnimationGraphLiveBlends::Fill(Span<const SharedPtr<const AnimationBlendData>> blends) noexcept {
    bool hasChanged = entries_.Size() != blends.Size();
    if (auto sized = entries_.TryResize(blends.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    for (usize index = 0; index < blends.Size(); ++index) {
        Entry& entry = entries_[index];
        const SharedPtr<const AnimationBlendData>& data = blends[index];
        // 사라진 자료의 주소를 다시 쓴 것이면 Lock이 null이다.
        if (entry.source.Lock() == data &&
            static_cast<bool>(entry.shown) == static_cast<bool>(data)) {
            continue;
        }

        hasChanged = true;
        entry = {};
        if (!data) {
            continue;
        }

        auto made = SharedPtr<AnimationGraphLiveBlend>::TryMake(allocator_, allocator_);
        const Result<void> copied =
            made ? made.Value()->Read(*data) : Result<void>::Failure(made.Error());
        if (!copied) {
            return Result<bool>::Failure(copied.Error());
        }

        entry.source = WeakPtr<const AnimationBlendData>(data);
        entry.shown = Move(made.Value());
    }

    return Result<bool>::Success(bool(hasChanged));
}

void AnimationGraphLiveBlends::Clear() noexcept {
    entries_.Clear();
}

SharedPtr<AnimationGraphLiveBlend> AnimationGraphLiveBlends::Find(uint32 index) const noexcept {
    return index < entries_.Size() ? entries_[index].shown : SharedPtr<AnimationGraphLiveBlend>();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
