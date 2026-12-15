#include "SourceLiteralText.h"

#include <Core/Text/Unicode.h>
#include <Localization/TextPattern.h>

namespace rocks {

namespace {

// 서식 자리를 바꿔 넣는 글자와 단어 안에서 이어 붙이는 따옴표다.
constexpr char32_t LiteralFormatGap = U' ';
constexpr char32_t LiteralApostrophe = U'\'';
constexpr char32_t LiteralRightQuote = U'’';

// 공백 글자 가운데 ASCII 밖의 것이다.
constexpr char32_t LiteralNoBreakSpace = 0x00A0;
constexpr char32_t LiteralNarrowNoBreakSpace = 0x202F;
constexpr char32_t LiteralIdeographicSpace = 0x3000;

// 서식 파서 검사 모드의 처리기다: 인자 모음(파서가 요구한다)에 글자 구간 hook을 더한다.
struct LiteralPieceCollector : detail::TextPatternArgumentSet {
    struct Piece {
        StringView bytes;
        usize offset = 0;
    };

    explicit LiteralPieceCollector(Array<Piece>& target) noexcept : pieces(target) {
    }

    bool OnCheckedLiteral(StringView bytes, usize offset) noexcept {
        auto pushed = pieces.TryPushBack(Piece{bytes, offset});
        if (!pushed) {
            error = pushed.Error();
            return false;
        }

        return true;
    }

    Array<Piece>& pieces;
    ErrorCode error = ErrorCode::None;
};

// 두 글자 구간 사이(between)가 인용 따옴표뿐인지다(그러면 한 글자열이다).
bool LiteralOnlyQuotes(StringView between) noexcept {
    for (usize index = 0; index < between.ByteCount(); ++index) {
        if (between.Data()[index] != '\'') {
            return false;
        }
    }

    return true;
}

bool LiteralIsLetterOrDigit(char32_t point) noexcept {
    switch (GetGeneralCategory(point)) {
    case GeneralCategory::Lu:
    case GeneralCategory::Ll:
    case GeneralCategory::Lt:
    case GeneralCategory::Lm:
    case GeneralCategory::Lo:
    case GeneralCategory::Nd:
    case GeneralCategory::Nl:
    case GeneralCategory::No:
        return true;
    default:
        return false;
    }
}

bool LiteralIsWordPart(char32_t point) noexcept {
    switch (GetGeneralCategory(point)) {
    case GeneralCategory::Mn:
    case GeneralCategory::Mc:
    case GeneralCategory::Me:
        return true;
    default:
        return LiteralIsLetterOrDigit(point);
    }
}

} // namespace

Result<void> CollectSourceLiterals(StringView source, RichTextMarkup& markup,
                                   Array<char32_t>& out) noexcept {
    out.Clear();
    if (!source.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto parsed = markup.Parse(source); !parsed) {
        return parsed;
    }

    const StringView plain = markup.Plain();
    Array<LiteralPieceCollector::Piece> pieces(out.GetAllocator());
    LiteralPieceCollector collector(pieces);
    detail::TextPatternParser<LiteralPieceCollector> parser(plain, collector, false, false);
    usize chars = 0;
    const TextPatternFailure failure = parser.Run(chars);
    if (collector.error != ErrorCode::None) {
        return Result<void>::Failure(collector.error);
    }

    if (failure.Failed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize end = 0;
    for (const LiteralPieceCollector::Piece& piece : pieces) {
        const StringView between = plain.SliceBytes(end, piece.offset - end);
        if (!LiteralOnlyQuotes(between)) {
            if (auto pushed = out.TryPushBack(LiteralFormatGap); !pushed) {
                return pushed;
            }
        }

        // 조각은 검사한 UTF-8의 코드포인트 경계에서 나뉜다(문법 문자는 ASCII다).
        for (const char32_t point : piece.bytes.TryCodePoints().Value()) {
            if (auto pushed = out.TryPushBack(point); !pushed) {
                return pushed;
            }
        }

        end = piece.offset + piece.bytes.ByteCount();
    }

    return Result<void>::Success();
}

Result<void> CollectPlainLiterals(StringView text, RichTextMarkup& markup,
                                  Array<char32_t>& out) noexcept {
    out.Clear();
    if (!text.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto parsed = markup.Parse(text); !parsed) {
        return parsed;
    }

    for (const char32_t point : markup.Plain().TryCodePoints().Value()) {
        if (auto pushed = out.TryPushBack(point); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool HasLetterOrDigit(Span<const char32_t> literals) noexcept {
    for (const char32_t point : literals) {
        if (LiteralIsLetterOrDigit(point)) {
            return true;
        }
    }

    return false;
}

usize CountSourceWords(Span<const char32_t> literals) noexcept {
    usize words = 0;
    bool inWord = false;
    for (usize index = 0; index < literals.Size(); ++index) {
        const char32_t point = literals[index];
        if (LiteralIsWordPart(point)) {
            words += inWord ? 0 : 1;
            inWord = true;
            continue;
        }

        // `don't`·`it’s`의 따옴표는 양쪽이 단어 글자면 단어 안이다.
        const bool joins = (point == LiteralApostrophe || point == LiteralRightQuote) && inWord &&
                           index + 1 < literals.Size() && LiteralIsWordPart(literals[index + 1]);
        inWord = joins;
    }

    return words;
}

bool IsSourceSpace(char32_t point) noexcept {
    return point == U' ' || point == U'\t' || point == U'\r' || point == U'\n' ||
           point == LiteralNoBreakSpace || point == LiteralNarrowNoBreakSpace ||
           point == LiteralIdeographicSpace;
}

} // namespace rocks
