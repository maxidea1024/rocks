#include "FileDialogArgsChecks.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::desktop_dialogs {

namespace {

// 필터 레이블을 만들어 볼 builder의 inline 크기다.
constexpr usize FilterCheckInline = 256;

} // namespace

Result<void> CheckFileDialogFilters(Allocator& allocator,
                                    Span<const FileDialogFilter> filters) noexcept {
    for (const FileDialogFilter& filter : filters) {
        StringBuilder<FilterCheckInline> label(allocator);
        if (auto made = AppendFileDialogLabel(filter, label); !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

Result<void> CheckFileDialogFileName(StringView name) noexcept {
    for (const char byte : name) {
        if (byte == '/' || byte == '\\') {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::desktop_dialogs
