#include <UiFramework/Text/RichText/RichTextRunStyle.h>

namespace rocks::ui {

RichTextRunStyle RichTextRunStyle::Overlaid(const RichTextRunStyle& inner) const noexcept {
    RichTextRunStyle result = *this;
    const auto overlay = [](auto& target, const auto& source) noexcept {
        if (source) {
            target = source;
        }
    };
    overlay(result.typeface, inner.typeface);
    overlay(result.italic, inner.italic);
    overlay(result.size, inner.size);
    overlay(result.letterSpacing, inner.letterSpacing);
    overlay(result.skew, inner.skew);
    overlay(result.color, inner.color);
    overlay(result.underline, inner.underline);
    overlay(result.strikeThrough, inner.strikeThrough);
    overlay(result.highlight, inner.highlight);
    overlay(result.highlightRadius, inner.highlightRadius);
    overlay(result.font, inner.font);
    return result;
}

Optional<Typeface> ItalicTypeface(Typeface typeface) noexcept {
    switch (typeface) {
    case Typeface::Regular:
    case Typeface::Italic:
        return Typeface::Italic;
    case Typeface::Bold:
    case Typeface::BoldItalic:
        return Typeface::BoldItalic;
    case Typeface::Black:
    case Typeface::BlackItalic:
        return Typeface::BlackItalic;
    case Typeface::BoldCondensed:
    case Typeface::BoldCondensedItalic:
        return Typeface::BoldCondensedItalic;
    case Typeface::Medium:
    case Typeface::Light:
    case Typeface::VeryLight:
    case Typeface::Mono:
    case Typeface::First:
        return {};
    }

    // FindOrAddTypeface가 번호를 준 이름은 짝을 모른다.
    return {};
}

} // namespace rocks::ui
