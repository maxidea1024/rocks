#include <ToolElements/Filtering/TextFilterCompare.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NumberText.h>
#include <ToolElements/ToolElementsLog.h>

namespace rocks::ui {

namespace {

// UE FString::IsNumeric와 같은 수 모양이다: 앞 부호 하나, 숫자, 소수점 하나(지수 없음).
bool IsTextFilterNumber(StringView text) noexcept {
    usize at = 0;
    if (at < text.ByteCount() && (text.Data()[at] == '+' || text.Data()[at] == '-')) {
        ++at;
    }

    bool digits = false;
    bool point = false;
    for (; at < text.ByteCount(); ++at) {
        const char c = text.Data()[at];
        if (c >= '0' && c <= '9') {
            digits = true;
        } else if (c == '.' && !point) {
            point = true;
        } else {
            return false;
        }
    }

    return digits;
}

} // namespace

bool TextFilterCompareText(StringView field, StringView value, TextFilterTextMode mode) noexcept {
    switch (mode) {
    case TextFilterTextMode::Exact:
        return EqualsIgnoringAsciiCase(field, value);
    case TextFilterTextMode::Partial:
        return field.Contains(value);
    case TextFilterTextMode::StartsWith:
        return field.StartsWith(value);
    case TextFilterTextMode::EndsWith:
        return field.EndsWith(value);
    }

    Log::Fatal(LogToolElements, "Unknown text filter comparison mode {Mode}",
               static_cast<uint32>(mode));
}

bool TextFilterCompareValue(StringView field, StringView value, TextFilterComparison comparison,
                            TextFilterTextMode mode) noexcept {
    if (IsTextFilterNumber(field) && IsTextFilterNumber(value)) {
        auto left = TryParseDouble(field);
        auto right = TryParseDouble(value);
        if (left && right) {
            const double a = left.Value();
            const double b = right.Value();
            switch (comparison) {
            case TextFilterComparison::Equal:
                return a == b;
            case TextFilterComparison::NotEqual:
                return a != b;
            case TextFilterComparison::Less:
                return a < b;
            case TextFilterComparison::LessOrEqual:
                return a <= b;
            case TextFilterComparison::Greater:
                return a > b;
            case TextFilterComparison::GreaterOrEqual:
                return a >= b;
            }
        }

        // 수 모양인데 읽지 못하면(범위 밖 등) 글자 비교로 간다 — 그 사실을 남긴다.
        Log::Debug(LogToolElements, "A filter number could not be read: {Field} / {Value}", field,
                   value);
    }

    if (comparison == TextFilterComparison::Equal || comparison == TextFilterComparison::NotEqual) {
        const bool match = TextFilterCompareText(field, value, mode);
        return comparison == TextFilterComparison::Equal ? match : !match;
    }

    return false;
}

} // namespace rocks::ui
