#include "LogBuffer.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

LogBuffer::LogBuffer(Allocator& allocator) noexcept : allocator_(allocator), lines_(allocator) {
}

Result<void> LogBuffer::Append(StringView text) noexcept {
    String line(allocator_);
    if (auto copied = line.TryAssign(text); !copied) {
        return copied;
    }

    platform::LockGuard lock(mutex_);
    if (lines_.Size() < OutputLogLineCapacity) {
        if (auto added = lines_.TryPushBack(Move(line)); !added) {
            return added;
        }
    } else {
        // 가득 찼으면 가장 오래된 줄을 덮는다(앞을 지우며 당기지 않는다).
        lines_[first_] = Move(line);
        first_ = (first_ + 1) % OutputLogLineCapacity;
    }

    ++revision_;
    return Result<void>::Success();
}

Result<bool> LogBuffer::Read(String& text, uint64& revision) noexcept {
    platform::LockGuard lock(mutex_);
    if (revision == revision_) {
        return Result<bool>::Success(false);
    }

    StringBuilder<> all(allocator_);
    for (usize i = 0; i < lines_.Size(); ++i) {
        const String& line = lines_[(first_ + i) % lines_.Size()];
        auto added = all.TryAppend(line.View());
        if (added) {
            added = all.TryAppend("\n");
        }

        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (auto copied = text.TryAssign(all.View()); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    revision = revision_;
    return Result<bool>::Success(true);
}

void LogBuffer::Clear() noexcept {
    platform::LockGuard lock(mutex_);
    lines_.Clear();
    first_ = 0;
    ++revision_;
}

Allocator& LogBuffer::GetAllocator() const noexcept {
    return allocator_;
}

} // namespace rocks::ui::gallery
