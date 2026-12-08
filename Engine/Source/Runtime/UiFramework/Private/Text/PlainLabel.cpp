#include <UiFramework/Text/PlainLabel.h>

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

} // namespace rocks::ui
