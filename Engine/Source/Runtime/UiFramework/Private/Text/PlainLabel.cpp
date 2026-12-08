#include <UiFramework/Text/PlainLabel.h>

#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

Result<void> BindPlainLabel(TextLabel& label, const SharedPtr<TextShaper>& shaper, const Text& text,
                            float fontSize) noexcept {
    return label.BindText(text, shaper, FontStyle{.size = fontSize});
}

Result<SharedPtr<TextLabel>> MakePlainLabel(Allocator& allocator,
                                            const SharedPtr<TextShaper>& shaper, const Text& text,
                                            float fontSize) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    auto bound = BindPlainLabel(*label.Value(), shaper, text, fontSize);
    if (!bound) {
        return Result<SharedPtr<TextLabel>>::Failure(bound.Error());
    }

    return label;
}

} // namespace rocks::ui
