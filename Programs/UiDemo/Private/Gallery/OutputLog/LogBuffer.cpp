#include "LogBuffer.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

namespace {

constexpr usize MaxLogLines = 1000;
}

LogBuffer::LogBuffer(Allocator& allocator) noexcept : allocator_(allocator), lines_(allocator) {
}

Result<void> LogBuffer::Append(StringView text) noexcept {
    String line(allocator_);
    auto copied = line.TryAssign(text);
    if (!copied) {
        return copied;
    }

    platform::LockGuard lock(mutex_);
    auto added = lines_.TryPushBack(Move(line));
    if (!added) {
        return added;
    }

    if (lines_.Size() > MaxLogLines) {
        (void)lines_.TryRemoveAt(0);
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
    for (const String& line : lines_) {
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
    ++revision_;
}

Allocator& LogBuffer::GetAllocator() const noexcept {
    return allocator_;
}

GalleryLogSink::GalleryLogSink(SharedPtr<LogBuffer> buffer) noexcept : buffer_(Move(buffer)) {
}

Result<void> GalleryLogSink::Write(const LogEvent& event) noexcept {
    StringBuilder<> line(buffer_->GetAllocator());
    const LogLayout layout = LogLayout::DefaultConsole();
    layout.Render(event, {static_cast<StringBuilderBase*>(&line),
                          [](void* context, StringView text) noexcept {
                              static_cast<StringBuilderBase*>(context)->Append(text);
                          }});
    if (auto formatted = line.Status(); !formatted) {
        return formatted;
    }

    return buffer_->Append(line.View().TrimAscii());
}

} // namespace rocks::ui::gallery
