#include "TextPoFormat.h"

namespace rocks {

namespace {

constexpr StringView PoEmptyExtracted = "#.\n";
constexpr StringView PoLineEnd = "\n";
constexpr StringView PoQuote = "\"";
constexpr StringView PoSpace = " ";
constexpr StringView PoEscapePrefix = "\\";
constexpr char PoNewline = '\n';
constexpr char PoTab = '\t';

// 8진 이스케이프(`\ooo`)의 자릿수·비트다.
constexpr uint32 PoOctalBits = 3;
constexpr uint32 PoOctalDigits = 3;
constexpr uint8 PoOctalMask = 7;
constexpr uint8 PoFirstPrintable = 0x20;
constexpr uint8 PoDelete = 0x7F;

// byte 하나의 이름 있는 이스케이프다(이스케이프하지 않는 byte면 빈 값).
StringView PoNamedEscape(uint8 byte) noexcept {
    switch (byte) {
    case '\\':
        return "\\\\";
    case '"':
        return "\\\"";
    case '\n':
        return "\\n";
    case '\t':
        return "\\t";
    case '\r':
        return "\\r";
    default:
        return StringView();
    }
}

bool PoIsControl(uint8 byte) noexcept {
    return byte < PoFirstPrintable || byte == PoDelete;
}

void PoAppendOctal(StringBuilderBase& out, uint8 byte) noexcept {
    out.Append(PoEscapePrefix);
    for (uint32 digit = PoOctalDigits; digit > 0; --digit) {
        out.AppendFormat("{}", (byte >> ((digit - 1) * PoOctalBits)) & PoOctalMask);
    }
}

} // namespace

void AppendPoEscaped(StringBuilderBase& out, StringView value, bool comment) noexcept {
    usize plain = 0;
    for (usize index = 0; index < value.ByteCount(); ++index) {
        const uint8 byte = static_cast<uint8>(value.Data()[index]);
        const StringView named = comment ? StringView() : PoNamedEscape(byte);
        const bool octal =
            named.IsEmpty() && PoIsControl(byte) && !(comment && byte == static_cast<uint8>(PoTab));
        if (named.IsEmpty() && !octal) {
            continue;
        }

        out.Append(value.SliceBytes(plain, index - plain));
        plain = index + 1;
        if (octal) {
            PoAppendOctal(out, byte);
        } else {
            out.Append(named);
        }
    }

    out.Append(value.SliceBytes(plain, value.ByteCount() - plain));
}

void AppendPoField(StringBuilderBase& out, StringView prefix, StringView keyword,
                   StringView value) noexcept {
    usize newline = StringView::NotFound;
    for (usize index = 0; index + 1 < value.ByteCount(); ++index) {
        if (value.Data()[index] == PoNewline) {
            newline = index;
            break;
        }
    }

    out.Append(prefix).Append(keyword).Append(PoSpace).Append(PoQuote);
    if (newline == StringView::NotFound) {
        AppendPoEscaped(out, value, false);
        out.Append(PoQuote).Append(PoLineEnd);
        return;
    }

    out.Append(PoQuote).Append(PoLineEnd);
    usize start = 0;
    while (start < value.ByteCount()) {
        usize end = start;
        while (end < value.ByteCount() && value.Data()[end] != PoNewline) {
            ++end;
        }

        end = end < value.ByteCount() ? end + 1 : end;
        out.Append(prefix).Append(PoQuote);
        AppendPoEscaped(out, value.SliceBytes(start, end - start), false);
        out.Append(PoQuote).Append(PoLineEnd);
        start = end;
    }
}

void AppendPoComment(StringBuilderBase& out, StringView label, StringView value) noexcept {
    usize start = 0;
    for (;;) {
        usize end = start;
        while (end < value.ByteCount() && value.Data()[end] != PoNewline) {
            ++end;
        }

        const StringView line = value.SliceBytes(start, end - start);
        if (label.IsEmpty() && line.IsEmpty()) {
            out.Append(PoEmptyExtracted);
        } else {
            out.Append(TextPoExtracted).Append(label);
            AppendPoEscaped(out, line, true);
            out.Append(PoLineEnd);
        }

        if (end >= value.ByteCount()) {
            return;
        }

        start = end + 1;
    }
}

} // namespace rocks
