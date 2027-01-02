#include <Core/Math/MathUtility.h>
#include <Core/Text/Unicode.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedTextLayout.h>

// Docs/Design/Font 16.3·18.4절.
namespace rocks {

namespace {

namespace prebaked_text_layout_file {

constexpr StringView BreakTag = "<br>";

// 줄을 나누거나 띄우는 문자인지다(UE FChar::IsWhitespace).
bool IsSpace(char32_t codePoint) noexcept {
    if (codePoint >= 0x09 && codePoint <= 0x0D) {
        return true;
    }

    const GeneralCategory category = GetGeneralCategory(codePoint);
    return category == GeneralCategory::Zs || category == GeneralCategory::Zl ||
           category == GeneralCategory::Zp;
}

// text의 offset에서 시작하는 줄바꿈의 byte 수다(아니면 0).
usize BreakBytes(StringView text, usize offset, PrebakedLineBreaks breaks) noexcept {
    const char* const bytes = text.Data();
    const usize left = text.ByteCount() - offset;
    if (bytes[offset] == '\n') {
        return 1;
    }

    if (bytes[offset] == '\r') {
        return left > 1 && bytes[offset + 1] == '\n' ? 2 : 1;
    }

    return breaks == PrebakedLineBreaks::NewLinesAndBreakTag && left >= BreakTag.ByteCount() &&
                   text.SliceBytes(offset, BreakTag.ByteCount()) == BreakTag
               ? BreakTag.ByteCount()
               : 0;
}

class Layouter {
public:
    Layouter(const PrebakedFontMetrics& font, const PrebakedTextOptions& options,
             PrebakedTextLayout& out) noexcept
        : font_(font), options_(options), out_(out),
          spacing_(static_cast<float>(font.Kerning()) + options.horizontalSpacing) {
        out_.lineHeight =
            math::Max(font.Height() + options.verticalSpacing, 0.0f) * options.scale.y;
    }

    Result<void> Run(StringView text) noexcept {
        if (!math::IsFinite(out_.lineHeight)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (options_.lineBreaks == PrebakedLineBreaks::None) {
            return AddLine(text);
        }

        // 줄바꿈은 모두 ASCII라 byte로 나눠도 문자가 잘리지 않는다.
        usize start = 0;
        for (usize offset = 0; offset < text.ByteCount();) {
            const usize skipped = BreakBytes(text, offset, options_.lineBreaks);
            if (skipped == 0) {
                ++offset;
                continue;
            }

            if (auto added = AddLine(text.SliceBytes(start, offset - start)); !added) {
                return added;
            }

            offset += skipped;
            start = offset;
        }

        return start < text.ByteCount() ? AddLine(text.SliceBytes(start, text.ByteCount() - start))
                                        : Result<void>::Success();
    }

private:
    Result<void> AddLine(StringView line) noexcept {
        const auto points = line.TryCodePoints();
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        const usize firstQuad = out_.quads.Size();
        const float top = static_cast<float>(out_.lineCount) * out_.lineHeight;
        float pen = 0.0f;
        float width = 0.0f;
        bool isFirst = true;
        for (const char32_t point : points.Value()) {
            const FontCharacter* const character = font_.Find(point);
            if (character == nullptr) {
                continue;
            }

            pen += isFirst || IsSpace(point) ? 0.0f : spacing_;
            isFirst = false;
            if (auto added = AddQuad(*character, pen, top); !added) {
                return added;
            }

            // 잘못된 값은 검사가 알린다. 여기서는 뒤의 글자까지 사라지지 않게 건너뛴다.
            pen += math::IsFinite(character->advance) ? character->advance : 0.0f;
            width = math::Max(width, pen);
        }

        width *= options_.scale.x;
        const float shift = options_.alignment == PrebakedTextAlignment::Left     ? 0.0f
                            : options_.alignment == PrebakedTextAlignment::Center ? width * -0.5f
                                                                                  : -width;
        for (usize index = firstQuad; index < out_.quads.Size(); ++index) {
            PrebakedTextQuad& quad = out_.quads[index];
            quad.position.x += shift;
            if (!math::IsFinite(quad.position.x + quad.size.x) ||
                !math::IsFinite(quad.position.y + quad.size.y)) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }
        }

        ++out_.lineCount;
        out_.size = {math::Max(out_.size.x, width),
                     static_cast<float>(out_.lineCount) * out_.lineHeight};
        return math::IsFinite(out_.size.x) && math::IsFinite(out_.size.y)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::Overflow);
    }

    Result<void> AddQuad(const FontCharacter& character, float pen, float top) noexcept {
        const FontPageInfo* const page = font_.PageOf(character);
        if (page == nullptr) {
            return Result<void>::Success();
        }

        const Vec2 texel(1.0f / static_cast<float>(page->width),
                         1.0f / static_cast<float>(page->height));
        const Vec2 start(static_cast<float>(character.startU),
                         static_cast<float>(character.startV));
        const Vec2 size(static_cast<float>(character.sizeU), static_cast<float>(character.sizeV));
        const Vec2 scale = options_.scale;
        return out_.quads.TryPushBack(
            {.page = character.pageIndex,
             .position = {(pen + static_cast<float>(character.horizontalOffset)) * scale.x,
                          top + static_cast<float>(character.verticalOffset) * scale.y},
             .size = {size.x * scale.x, size.y * scale.y},
             .uv = {{start.x * texel.x, start.y * texel.y},
                    {(start.x + size.x) * texel.x, (start.y + size.y) * texel.y}}});
    }

    const PrebakedFontMetrics& font_;
    const PrebakedTextOptions& options_;
    PrebakedTextLayout& out_;
    // 글자 사이에 더하는 간격이다(배율을 곱하기 전의 화소).
    float spacing_;
};

void Reset(PrebakedTextLayout& layout) noexcept {
    layout.quads.Clear();
    layout.size = {};
    layout.lineHeight = 0.0f;
    layout.lineCount = 0;
}

bool IsPositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace prebaked_text_layout_file

} // namespace

using namespace prebaked_text_layout_file;

Result<void> LayPrebakedText(const PrebakedFontMetrics& font, StringView text,
                             const PrebakedTextOptions& options, PrebakedTextLayout& out) noexcept {
    Reset(out);
    if (!IsPositive(options.scale.x) || !IsPositive(options.scale.y) ||
        !math::IsFinite(options.horizontalSpacing) || !math::IsFinite(options.verticalSpacing)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto laid = Layouter(font, options, out).Run(text);
    // 높이가 없는 글꼴에는 그릴 글자가 없다.
    if (!laid || !(font.Height() > 0.0f)) {
        Reset(out);
    }

    return laid;
}

} // namespace rocks
