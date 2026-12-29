#include "AnimationPreviewEvents.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

AnimationPreviewEvents::AnimationPreviewEvents(Allocator& allocator) noexcept
    : allocator_(allocator), lines_(allocator) {
}

Result<void> AnimationPreviewEvents::Add(StringView name) noexcept {
    if (!lines_.IsEmpty() && lines_.Last().name.View() == name) {
        Line& line = lines_.Last();
        ++line.count;
        line.left = ShownSeconds;
        ++revision_;
        return Result<void>::Success();
    }

    Line line{.name = String(allocator_), .left = ShownSeconds};
    if (auto copied = line.name.TryAssign(name); !copied) {
        return copied;
    }

    if (lines_.Size() >= MaxLines) {
        // 지우는 것은 실패하지 않는다.
        (void)lines_.TryRemoveAt(0);
        ++revision_;
    }

    auto added = lines_.TryPushBack(Move(line));
    if (added) {
        ++revision_;
    }

    return added;
}

void AnimationPreviewEvents::Advance(double seconds) noexcept {
    for (usize index = lines_.Size(); index > 0; --index) {
        Line& line = lines_[index - 1];
        line.left -= seconds;
        if (line.left <= 0.0) {
            (void)lines_.TryRemoveAt(index - 1);
            ++revision_;
        }
    }
}

void AnimationPreviewEvents::Clear() noexcept {
    if (!lines_.IsEmpty()) {
        lines_.Clear();
        ++revision_;
    }
}

Result<void> AnimationPreviewEvents::Write(String& out) const noexcept {
    StringBuilder<> text(allocator_);
    for (usize index = 0; index < lines_.Size(); ++index) {
        const Line& line = lines_[index];
        Result<void> added = index != 0 ? text.TryAppend("\n") : Result<void>::Success();
        if (added) {
            added = text.TryAppend(line.name.View());
        }

        if (added && line.count > 1) {
            added = text.TryAppendFormat(" x{}", line.count);
        }

        if (!added) {
            return added;
        }
    }

    return out.TryAssign(text.View());
}

} // namespace rocks::editor
