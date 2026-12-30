#include "CopyRichTextStyles.h"
#include <Core/Math/MathUtility.h>
#include <UiWidget/Text/RichTextStyleSheetData.h>

namespace rocks::ui {

Result<void> CopyRichTextStyles(Span<const RichTextStyle> styles, Allocator& allocator,
                                Array<RichTextStyle>& out) noexcept {
    for (const RichTextStyle& style : styles) {
        const bool badSize =
            style.overrideFontSize && (!math::IsFinite(style.fontSize) || style.fontSize <= 0);
        const bool badFont = style.overrideFont && (!math::IsFinite(style.font.skew) ||
                                                    !style.font.typeface.View().ValidateUtf8());
        const bool badTint = style.overrideTint && !style.tint.IsFinite();
        if (style.name.View().IsEmpty() || badTint || badSize || badFont) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const RichTextStyle& previous : out) {
            if (previous.name.View() == style.name.View()) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        auto added = out.TryEmplaceBack(allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        RichTextStyle& entry = *added.Value();
        if (auto named = entry.name.TryAssign(style.name.View()); !named) {
            return named;
        }

        if (auto copied = entry.font.TryAssign(style.font); !copied) {
            return copied;
        }

        entry.overrideFont = style.overrideFont;
        entry.overrideTypeface = style.overrideTypeface;
        entry.typeface = style.typeface;
        entry.overrideItalic = style.overrideItalic;
        entry.italic = style.italic;
        entry.overrideFontSize = style.overrideFontSize;
        entry.fontSize = style.fontSize;
        entry.underline = style.underline;
        entry.strikeThrough = style.strikeThrough;
        entry.overrideTint = style.overrideTint;
        entry.tint = style.tint;
    }

    return Result<void>::Success();
}

Result<SharedPtr<const RichTextStyleSheetData>>
RichTextStyleSheetData::TryCreate(Span<const RichTextStyle> styles, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const RichTextStyleSheetData>>;
    auto data = SharedPtr<RichTextStyleSheetData>::TryMake(allocator, allocator);
    if (!data) {
        return Made::Failure(data.Error());
    }

    if (auto copied = CopyRichTextStyles(styles, allocator, data.Value()->styles_); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(SharedPtr<const RichTextStyleSheetData>(data.Value()));
}

const RichTextStyle* RichTextStyleSheetData::DefaultStyle() const noexcept {
    for (const RichTextStyle& style : styles_) {
        if (style.name.View() == DefaultStyleName) {
            return &style;
        }
    }

    return nullptr;
}

} // namespace rocks::ui
