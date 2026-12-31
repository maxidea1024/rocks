#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ActorLabelText.h"

namespace rocks::editor::detail {

namespace {

// 끝 숫자로 읽는 최대 자릿수다(UE int32). 더 길면 숫자가 없는 것으로 본다.
constexpr usize MaxLabelIndexDigits = 9;

} // namespace

ActorLabelParts SplitActorLabel(StringView label) noexcept {
    usize digits = 0;
    const char* data = label.Data();
    while (digits < label.ByteCount()) {
        const char ch = data[label.ByteCount() - 1 - digits];
        if (ch < '0' || ch > '9') {
            break;
        }

        ++digits;
    }

    ActorLabelParts parts{.prefix = label};
    if (digits == 0 || digits > MaxLabelIndexDigits) {
        return parts;
    }

    parts.prefix = StringView(data, label.ByteCount() - digits);
    parts.index = 0;
    for (usize at = label.ByteCount() - digits; at < label.ByteCount(); ++at) {
        parts.index = parts.index * 10 + static_cast<uint64>(data[at] - '0');
    }

    return parts;
}

Result<void> FormatActorLabel(StringView prefix, uint64 index, String& out) noexcept {
    // uint64 10진 최대 자릿수다.
    constexpr usize MaxUint64Digits = 20;
    char digits[MaxUint64Digits];
    usize count = 0;
    do {
        digits[MaxUint64Digits - 1 - count] = static_cast<char>('0' + index % 10);
        index /= 10;
        ++count;
    } while (index != 0);

    if (auto assigned = out.TryAssign(prefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(StringView(digits + MaxUint64Digits - count, count));
}

StringView CutActorLabel(StringView text, usize limit) noexcept {
    if (text.ByteCount() <= limit) {
        return text;
    }

    // 이어지는 byte(10xxxxxx)에서 자르면 그 글자를 통째로 뺀다.
    usize end = limit;
    while (end > 0 && (static_cast<uint8>(text.Data()[end]) & 0xC0u) == 0x80u) {
        --end;
    }

    return StringView(text.Data(), end);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
