#include <UiFramework/Text/PlainLabel.h>

#include <Localization/Loc.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

Result<void> BindPlainLabel(TextLabel& label, const SharedPtr<TextShaper>& shaper, const Text& text,
                            float fontSize) noexcept {
    return label.BindText(text, shaper, FontStyle{.size = fontSize});
}

Text BlankIfEmpty(const Text& text) noexcept {
    return text.IsEmpty() ? Text::FromValue(StringView()) : text.Clone();
}

Result<SharedPtr<TextLabel>> MakePlainLabel(Allocator& allocator,
                                            const SharedPtr<TextShaper>& shaper, const Text& text,
                                            float fontSize) noexcept {
    return MakeStyledLabel(allocator, shaper, text, FontStyle{.size = fontSize});
}

Result<SharedPtr<TextLabel>> MakeStyledLabel(Allocator& allocator,
                                             const SharedPtr<TextShaper>& shaper, const Text& text,
                                             const FontStyle& style) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    auto bound = label.Value()->BindText(text, shaper, style);
    if (!bound) {
        return Result<SharedPtr<TextLabel>>::Failure(bound.Error());
    }

    return label;
}

Result<SharedPtr<TextLabel>> MakeEllipsisMarker(Allocator& allocator,
                                                const SharedPtr<TextShaper>& shaper,
                                                const FontStyle& font) noexcept {
    // 외곽선은 표지를 쓰는 레이블의 것으로 그린다.
    FontStyle plain = font;
    plain.outline = {};
    auto marker = MakeStyledLabel(allocator, shaper, Invariant("…"), plain);
    // 글꼴을 기다리는 표지는 아직 재어 볼 것이 없다.
    if (!marker || marker.Value()->IsTextPending()) {
        return marker;
    }

    const TextLabel& shaped = *marker.Value();
    if (shaped.GetText() != "…" || shaped.Layout().Lines().Size() != 1 ||
        shaped.Layout().Lines()[0].width <= 0) {
        return Result<SharedPtr<TextLabel>>::Failure(ErrorCode::InvalidArgument);
    }

    return marker;
}

Result<SharedPtr<TextLabel>> MakeEllipsisMarker(Allocator& allocator,
                                                const SharedPtr<TextShaper>& shaper,
                                                float fontSize) noexcept {
    return MakeEllipsisMarker(allocator, shaper, FontStyle{.size = fontSize});
}

Result<void> EnableEllipsis(TextLabel& label, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, float fontSize,
                            TextOverflow overflow) noexcept {
    return EnableEllipsis(label, allocator, shaper, FontStyle{.size = fontSize}, overflow);
}

Result<void> EnableEllipsis(TextLabel& label, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, const FontStyle& font,
                            TextOverflow overflow) noexcept {
    auto marker = MakeEllipsisMarker(allocator, shaper, font);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    label.SetEllipsisMarker(marker.Value());
    label.SetOverflow(overflow);
    label.SetClipToBounds(true);
    return label.SetFullTextToolTip(true);
}

} // namespace rocks::ui
