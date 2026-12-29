#include <UiFramework/Text/TextShaper.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 기본 단어 경계의 문자 부류다.
enum class WordClass : uint8 {
    Space,
    Punctuation,
    Other
};

// 공백 code point다(ASCII 공백·제어, NBSP, 전각 공백).
constexpr char32_t NoBreakSpace = 0x00A0;
constexpr char32_t IdeographicSpace = 0x3000;
// 문장부호 구간이다: ASCII 기호, 일반 문장부호(U+2000–U+206F), CJK 기호·문장부호
// (U+3001–U+303F), 전각 ASCII 기호(U+FF01–U+FF0F 등).
constexpr char32_t GeneralPunctuationFirst = 0x2000;
constexpr char32_t GeneralPunctuationLast = 0x206F;
constexpr char32_t CjkPunctuationFirst = 0x3001;
constexpr char32_t CjkPunctuationLast = 0x303F;
constexpr char32_t FullwidthPunctuationFirst = 0xFF01;
constexpr char32_t FullwidthPunctuationLast = 0xFF0F;

WordClass ClassOf(char32_t point) noexcept {
    if (point <= U' ' || point == NoBreakSpace || point == IdeographicSpace) {
        return WordClass::Space;
    }

    const bool ascii = point < 0x80;
    const bool alnum = (point >= U'0' && point <= U'9') || (point >= U'A' && point <= U'Z') ||
                       (point >= U'a' && point <= U'z') || point == U'_';
    if ((ascii && !alnum) ||
        (point >= GeneralPunctuationFirst && point <= GeneralPunctuationLast) ||
        (point >= CjkPunctuationFirst && point <= CjkPunctuationLast) ||
        (point >= FullwidthPunctuationFirst && point <= FullwidthPunctuationLast)) {
        return WordClass::Punctuation;
    }

    return WordClass::Other;
}

} // namespace

Result<void> TextShaper::ShapeRuns(Allocator&, TextLabel& label, StringView plain,
                                   Span<const TextShapeRun> runs,
                                   const ParagraphShapeOptions& options) noexcept {
    if (runs.IsEmpty() || runs[runs.Size() - 1].byteEnd != plain.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (runs.Size() != 1) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const TextShapeRun& run = runs[0];
    // 유한하지 않은 기울임은 지원 여부보다 먼저 잘못된 인자다(FontText·BindText와 같다).
    if (!math::IsFinite(run.font.skew)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (run.object || run.font.typeface != Typeface::Regular || run.font.letterSpacing != 0 ||
        run.font.skew != 0 || !run.font.font.IsNull() ||
        options.defaultFont.typeface != Typeface::Regular || !options.defaultFont.font.IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Text text = Text::FromValue(plain);

    return Shape(label, text, run.font.size);
}

Result<void> TextShaper::ShapeStyled(TextLabel& label, StringView resolved,
                                     const FontStyle& style) noexcept {
    if (!math::IsFinite(style.skew)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (style.typeface != Typeface::Regular || style.letterSpacing != 0 || style.skew != 0 ||
        !style.font.IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Shape(label, Text::FromValue(resolved), style.size);
}

Result<Optional<float>> TextShaper::MeasureLineHeight(Allocator& allocator,
                                                      const FontStyle& font) noexcept {
    using Measured = Result<Optional<float>>;
    auto probe = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!probe) {
        return Measured::Failure(probe.Error());
    }

    if (auto shaped = ShapeStyled(*probe.Value(), " ", font); !shaped) {
        return Measured::Failure(shaped.Error());
    }

    if (probe.Value()->IsTextPending()) {
        return Measured::Success({});
    }

    const float height = probe.Value()->LineHeight();
    if (!math::IsFinite(height) || height <= 0) {
        return Measured::Failure(ErrorCode::InvalidArgument);
    }

    return Measured::Success(height);
}

Result<void> TextShaper::FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept {
    out.Clear();
    auto points = utf8.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    const char* const start = utf8.Data();
    bool first = true;
    WordClass previous = WordClass::Other;
    for (auto it = points.Value().begin(); it != points.Value().end(); ++it) {
        const WordClass current = ClassOf(*it);
        const usize offset = static_cast<usize>(it.Position() - start);
        // 부류가 바뀌거나 문장부호가 이어지면(문장부호는 하나씩) 그 앞이 경계다.
        if (!first && (current != previous || current == WordClass::Punctuation)) {
            if (!out.TryPushBack(offset)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        previous = current;
        first = false;
    }

    if (!utf8.IsEmpty() && !out.TryPushBack(utf8.ByteCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
