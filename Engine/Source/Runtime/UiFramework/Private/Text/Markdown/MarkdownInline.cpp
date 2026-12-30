#include "MarkdownInline.h"

#include "RocksMd4c.h"

#include <Core/Text/Unicode.h>
#include <UiFramework/Text/Markdown/MarkdownDocument.h>

namespace rocks::ui::markdown {

namespace {

// 바꿀 수 없는 글의 대체 문자(U+FFFD)와 유니코드 상한·서로게이트 범위다.
constexpr uint32 MarkdownReplacementCharacter = 0xFFFD;
constexpr uint32 MarkdownLastCodePoint = 0x10FFFF;
constexpr uint32 MarkdownFirstSurrogate = 0xD800;
constexpr uint32 MarkdownLastSurrogate = 0xDFFF;
// 이름 엔티티 하나가 내는 code point 수 상한이다(entity.c ENTITY.codepoints).
constexpr usize MarkdownEntityCodePoints = 2;
// percent-encoding의 16진 숫자다.
constexpr char MarkdownHexDigits[] = "0123456789ABCDEF";
// ASCII 제어 문자 끝 다음과 DEL이다.
constexpr unsigned char MarkdownFirstPrintable = 0x20;
constexpr unsigned char MarkdownDelete = 0x7F;
constexpr unsigned char MarkdownFirstNonAscii = 0x80;
// UTF-8 이어지는 byte(10xxxxxx) 판정과 16진 자리·ASCII 소문자 비트다.
constexpr unsigned char MarkdownUtf8LeadMask = 0xC0;
constexpr unsigned char MarkdownUtf8Continuation = 0x80;
constexpr unsigned MarkdownNibbleBits = 4;
constexpr unsigned MarkdownNibbleMask = 0xF;
constexpr char MarkdownAsciiLowerBit = 0x20;
constexpr uint32 MarkdownHexLetterBase = 10;
constexpr uint64 MarkdownDecimalBase = 10;
constexpr uint64 MarkdownHexBase = 16;
constexpr usize MarkdownShortestNumericEntity = 4;

bool IsMarkdownHex(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

uint32 MarkdownHexValue(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return static_cast<uint32>(c - '0');
    }

    return static_cast<uint32>((c | MarkdownAsciiLowerBit) - 'a' + MarkdownHexLetterBase);
}

bool IsHrefReserved(unsigned char c) noexcept {
    switch (c) {
    case ' ':
    case '"':
    case '<':
    case '>':
    case '\\':
    case '^':
    case '`':
    case '{':
    case '|':
    case '}':
        return true;
    default:
        return c < MarkdownFirstPrintable || c == MarkdownDelete || c >= MarkdownFirstNonAscii;
    }
}

bool IsSlugDropped(GeneralCategory category) noexcept {
    switch (category) {
    case GeneralCategory::Pc:
    case GeneralCategory::Pd:
    case GeneralCategory::Ps:
    case GeneralCategory::Pe:
    case GeneralCategory::Pi:
    case GeneralCategory::Pf:
    case GeneralCategory::Po:
    case GeneralCategory::Sm:
    case GeneralCategory::Sc:
    case GeneralCategory::Sk:
    case GeneralCategory::So:
    case GeneralCategory::Cc:
    case GeneralCategory::Cf:
        return true;
    default:
        return false;
    }
}

} // namespace

Result<void> AppendEscaped(StringBuilderBase& out, StringView text) noexcept {
    usize copied = 0;
    for (usize i = 0; i < text.ByteCount(); ++i) {
        StringView replacement;
        switch (text.Data()[i]) {
        case '&':
            replacement = "&amp;";
            break;
        case '<':
            replacement = "&lt;";
            break;
        case '>':
            replacement = "&gt;";
            break;
        case '"':
            replacement = "&quot;";
            break;
        default:
            continue;
        }

        auto appended = out.TryAppend(text.SliceBytes(copied, i - copied));
        if (appended) {
            appended = out.TryAppend(replacement);
        }

        if (!appended) {
            return appended;
        }

        copied = i + 1;
    }

    return out.TryAppend(text.SliceBytes(copied, text.ByteCount() - copied));
}

Result<void> AppendEntity(StringBuilderBase& out, StringView entity) noexcept {
    const usize bytes = entity.ByteCount();
    // 숫자 엔티티: &#123; · &#x7B;(md4c는 10진 1–7자리·16진 1–6자리만 엔티티로 넘긴다).
    if (bytes >= MarkdownShortestNumericEntity && entity.Data()[0] == '&' &&
        entity.Data()[1] == '#' && entity.Data()[bytes - 1] == ';') {
        const bool hex = entity.Data()[2] == 'x' || entity.Data()[2] == 'X';
        uint64 value = 0;
        bool valid = true;
        for (usize i = hex ? 3 : 2; i + 1 < bytes; ++i) {
            const char c = entity.Data()[i];
            if (hex ? !IsMarkdownHex(c) : (c < '0' || c > '9')) {
                valid = false;
                break;
            }

            value = value * (hex ? MarkdownHexBase : MarkdownDecimalBase) + MarkdownHexValue(c);
        }

        if (valid) {
            const bool replace =
                value == 0 || value > MarkdownLastCodePoint ||
                (value >= MarkdownFirstSurrogate && value <= MarkdownLastSurrogate);
            return out.TryAppendCodePoint(replace ? MarkdownReplacementCharacter
                                                  : static_cast<uint32>(value));
        }

        return out.TryAppend(entity);
    }

    unsigned codePoints[MarkdownEntityCodePoints] = {};
    const int count = RocksMd4cLookupEntity(entity.Data(), bytes, codePoints);
    if (count == 0) {
        return out.TryAppend(entity);
    }

    for (int i = 0; i < count; ++i) {
        if (auto appended = out.TryAppendCodePoint(codePoints[i]); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendExpandingTabs(StringBuilderBase& out, StringView text, usize& column) noexcept {
    usize copied = 0;
    for (usize i = 0; i < text.ByteCount(); ++i) {
        const auto c = static_cast<unsigned char>(text.Data()[i]);
        if (c == '\n') {
            column = 0;
            continue;
        }

        if (c != '\t') {
            // UTF-8 이어지는 byte(10xxxxxx)는 칸을 세지 않는다.
            if ((c & MarkdownUtf8LeadMask) != MarkdownUtf8Continuation) {
                ++column;
            }

            continue;
        }

        const usize spaces =
            MarkdownDocument::MarkdownTabSize - column % MarkdownDocument::MarkdownTabSize;
        auto appended = out.TryAppend(text.SliceBytes(copied, i - copied));
        if (appended) {
            appended = out.TryAppendRepeated(' ', spaces);
        }

        if (!appended) {
            return appended;
        }

        column += spaces;
        copied = i + 1;
    }

    return out.TryAppend(text.SliceBytes(copied, text.ByteCount() - copied));
}

Result<void> AppendPercentEncoded(StringBuilderBase& out, StringView href) noexcept {
    const usize bytes = href.ByteCount();
    for (usize i = 0; i < bytes; ++i) {
        const auto c = static_cast<unsigned char>(href.Data()[i]);
        Result<void> appended = Result<void>::Success();
        const bool sequence = c == '%' && i + 2 < bytes && IsMarkdownHex(href.Data()[i + 1]) &&
                              IsMarkdownHex(href.Data()[i + 2]);
        if (c == '%' && !sequence) {
            appended = out.TryAppend("%25");
        } else if (IsHrefReserved(c)) {
            const char encoded[] = {'%', MarkdownHexDigits[c >> MarkdownNibbleBits],
                                    MarkdownHexDigits[c & MarkdownNibbleMask]};
            appended = out.TryAppend(StringView(encoded, sizeof(encoded)));
        } else {
            appended = out.TryAppendAscii(static_cast<char>(c));
        }

        if (!appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendSlug(StringBuilderBase& out, StringView plain) noexcept {
    auto points = plain.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    for (const char32_t point : points.Value()) {
        if (point == U' ') {
            if (auto appended = out.TryAppendAscii('-'); !appended) {
                return appended;
            }

            continue;
        }

        const char32_t lower = SimpleCaseFold(point);
        if (lower != U'-' && lower != U'_' && IsSlugDropped(GetGeneralCategory(lower))) {
            continue;
        }

        if (GetGeneralCategory(lower) == GeneralCategory::Zs) {
            if (auto appended = out.TryAppendAscii('-'); !appended) {
                return appended;
            }

            continue;
        }

        if (auto appended = out.TryAppendCodePoint(static_cast<uint32>(lower)); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

bool IsIconPath(StringView path) noexcept {
    if (path.IsEmpty() || path.Data()[0] == '/' || path.Data()[path.ByteCount() - 1] == '/' ||
        path.Contains("..", StringComparison::CaseSensitive)) {
        return false;
    }

    for (usize i = 0; i < path.ByteCount(); ++i) {
        const char c = path.Data()[i];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '_' || c == '/' || c == '.' || c == '-';
        if (!allowed) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::ui::markdown
