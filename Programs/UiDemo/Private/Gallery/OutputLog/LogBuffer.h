#pragma once

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>

namespace rocks::ui::gallery {

// 로그 스레드와 UI 스레드 사이에 최근 출력만 보관한다.
class LogBuffer final {
public:
    explicit LogBuffer(Allocator& allocator) noexcept;
    Result<void> Append(StringView text) noexcept;
    Result<bool> Read(String& text, uint64& revision) noexcept;
    void Clear() noexcept;
    Allocator& GetAllocator() const noexcept;

private:
    Allocator& allocator_;
    platform::Mutex mutex_;
    Array<String> lines_;
    uint64 revision_ = 0;
};

class GalleryLogSink final : public RuntimeLogSink {
public:
    explicit GalleryLogSink(SharedPtr<LogBuffer> buffer) noexcept;
    Result<void> Write(const LogEvent& event) noexcept override;

private:
    SharedPtr<LogBuffer> buffer_;
};

} // namespace rocks::ui::gallery
