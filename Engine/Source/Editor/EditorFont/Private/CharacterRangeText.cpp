#include "CharacterRangeText.h"

#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>

namespace rocks::editor {

Result<void> WriteCodePointCharacter(uint32 codePoint, String& out) noexcept {
    if (codePoint > MaxFontCodePoint) {
        return out.TryAssign({});
    }

    switch (GetGeneralCategory(static_cast<char32_t>(codePoint))) {
    case GeneralCategory::Cc:
    case GeneralCategory::Cs:
    case GeneralCategory::Cn:
        return out.TryAssign({});
    default:
        break;
    }

    StringBuilder<8> text(out.GetAllocator());
    if (auto written = text.TryAppendCodePoint(codePoint); !written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<void> WriteCodePointHex(uint32 codePoint, String& out) noexcept {
    StringBuilder<16> text(out.GetAllocator());
    if (auto written = text.TryAppendFormat("0x{:04x}", codePoint); !written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Optional<uint32> ReadCodePointCharacter(StringView text) noexcept {
    const auto points = text.TryCodePoints();
    if (!points) {
        return {};
    }

    Optional<uint32> read;
    for (const char32_t point : points.Value()) {
        if (read) {
            return {};
        }

        read = static_cast<uint32>(point);
    }

    return read;
}

Optional<uint32> ReadCodePointHex(StringView text) noexcept {
    StringView digits = text.TrimAscii();
    if (digits.StartsWith("0x") || digits.StartsWith("0X") || digits.StartsWith("U+") ||
        digits.StartsWith("u+")) {
        digits = digits.SliceBytes(2, digits.ByteCount() - 2);
    }

    // 접두사 뒤의 "+1"은 수로 읽히지만 code point 표기가 아니다.
    if (digits.StartsWith("+")) {
        return {};
    }

    const auto number = TryParseUInt32(digits, 16);
    return number && number.Value() <= MaxFontCodePoint ? Optional<uint32>(number.Value())
                                                        : Optional<uint32>{};
}

} // namespace rocks::editor
