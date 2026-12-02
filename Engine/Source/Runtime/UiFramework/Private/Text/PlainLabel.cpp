#include <UiFramework/Text/PlainLabel.h>

#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

Result<void> ShapePlainLabel(Allocator& allocator, TextShaper& shaper, TextLabel& label,
                             StringView text, float fontSize) noexcept {
    if (!text.IsEmpty() && label.GetText() == text) {
        return Result<void>::Success();
    }

    auto value = Text::Invariant(allocator, text);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return shaper.Shape(label, value.Value(), fontSize);
}

Result<SharedPtr<TextLabel>> MakePlainLabel(Allocator& allocator, TextShaper& shaper,
                                            StringView text, float fontSize) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    auto shaped = ShapePlainLabel(allocator, shaper, *label.Value(), text, fontSize);
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    return label;
}

} // namespace rocks::ui
