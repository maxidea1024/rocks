#include "AnimationTimelineRowGroup.h"

#include "../EditorAnimationLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

AnimationTimelineRowGroup::AnimationTimelineRowGroup(Allocator& allocator) noexcept
    : rows_(allocator), filter_(allocator) {
}

bool AnimationTimelineRowGroup::Update(uint32 count, const RowFilter& passes) noexcept {
    if (!needsRows_) {
        return false;
    }

    const auto built = Build(count, passes);
    needsRows_ = !built;
    if (!built) {
        rows_.Clear();
        Log::Warning(LogEditorAnimation, "The timeline rows could not be built: {Error}",
                     ErrorCodeName(built.Error()));
    }

    return true;
}

Result<void> AnimationTimelineRowGroup::Build(uint32 count, const RowFilter& passes) noexcept {
    rows_.Clear();
    auto done = rows_.TryPushBack(Header);
    const bool isFiltering = !filter_.IsEmpty();
    const uint32 shown = isCollapsed_ && !isFiltering ? 0u : count;
    for (uint32 row = 0; done && row < shown; ++row) {
        if (!isFiltering || passes.Execute(row)) {
            done = rows_.TryPushBack(row);
        }
    }

    // 맞는 줄이 있으면 그 머리 줄은 남는다.
    if (done && isFiltering && rows_.Size() == 1 && !passes.Execute(Header)) {
        rows_.Clear();
    }

    return done;
}

Optional<uint32> AnimationTimelineRowGroup::RowAt(usize lane) const noexcept {
    return lane < rows_.Size() && rows_[lane] != Header ? Optional<uint32>(rows_[lane])
                                                        : Optional<uint32>();
}

Optional<usize> AnimationTimelineRowGroup::LaneOf(uint32 row) const noexcept {
    for (usize lane = 0; row != Header && lane < rows_.Size(); ++lane) {
        if (rows_[lane] == row) {
            return Optional<usize>(lane);
        }
    }

    return {};
}

Optional<usize> AnimationTimelineRowGroup::HeaderLane() const noexcept {
    return !rows_.IsEmpty() ? Optional<usize>(usize{0}) : Optional<usize>();
}

void AnimationTimelineRowGroup::SetCollapsed(usize lane, bool collapsed) noexcept {
    if (IsHeader(lane) && filter_.IsEmpty() && isCollapsed_ != collapsed) {
        isCollapsed_ = collapsed;
        needsRows_ = true;
    }
}

void AnimationTimelineRowGroup::ShowAll() noexcept {
    needsRows_ = needsRows_ || isCollapsed_ || !filter_.IsEmpty();
    filter_.Clear();
    isCollapsed_ = false;
}

Result<void> AnimationTimelineRowGroup::SetFilter(StringView text) noexcept {
    if (text == filter_.View()) {
        return Result<void>::Success();
    }

    auto assigned = filter_.TryAssign(text);
    needsRows_ = needsRows_ || assigned.IsOk();
    return assigned;
}

} // namespace rocks::editor
