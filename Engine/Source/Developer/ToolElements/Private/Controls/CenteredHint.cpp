#include <ToolElements/Controls/CenteredHint.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

// 패널 양옆의 여백이다(글이 테두리에 닿지 않게).
constexpr float HintMargin = 8;

} // namespace

Result<SharedPtr<TextLabel>> MakeCenteredHint(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper, const Text& text,
                                              ColorRef color) noexcept {
    auto label = MakePlainLabel(allocator, shaper, text, NormalFontSize);
    if (!label) {
        return label;
    }

    label.Value()->SetColor(color);
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
    return wrapped ? Move(label) : Result<SharedPtr<TextLabel>>::Failure(wrapped.Error());
}

Result<void> ArrangeCenteredHint(TextLabel& hint, const Geometry& geometry) noexcept {
    const float width = math::Max(0.0f, geometry.size.x - HintMargin * 2);
    const float height = hint.MeasureForWidth(width).y;
    return hint.ArrangeIfNeeded(geometry.MakeChild(
        {width, height}, {1, 0, 0, 1, HintMargin, (geometry.size.y - height) * 0.5f}, {}, {}));
}

} // namespace rocks::ui
