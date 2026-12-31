#include <IgnisCore/Preview/BakePriority.h>

#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ignis {

Result<String> FormatBakePriority(Span<const uint32> allocations, Allocator& allocator) noexcept {
    constexpr usize InlineBytes = 256;
    StringBuilder<InlineBytes> text(allocator);
    for (const uint32 allocation : allocations) {
        if (auto added = text.TryAppendFormat("{}{}", text.View().IsEmpty() ? "" : " ", allocation);
            !added) {
            return Result<String>::Failure(added.Error());
        }
    }

    return text.TryToString(allocator);
}

Result<void> ParseBakePriority(StringView text, Array<uint32>& out) noexcept {
    Array<uint32> found(out.GetAllocator());
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] >= '0' && text.Data()[end] <= '9') {
            ++end;
        }

        // 번호 뒤에는 끝이거나, 다른 번호가 따르는 빈칸 하나가 있다.
        const bool isLast = end == text.ByteCount();
        if (!isLast && (text.Data()[end] != ' ' || end + 1 == text.ByteCount())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto allocation = TryParseUInt32(text.SliceBytes(start, end - start));
        if (!allocation) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = found.TryPushBack(uint32{allocation.Value()}); !added) {
            return added;
        }

        start = end + 1;
    }

    out = static_cast<Array<uint32>&&>(found);
    return Result<void>::Success();
}

} // namespace rocks::ignis
