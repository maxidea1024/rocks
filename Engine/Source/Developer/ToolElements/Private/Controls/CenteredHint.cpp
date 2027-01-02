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

// 맨 위 안내 글의 여백과 글자 크기다(UE SDetailNameArea (2, 24, 2, 2), HintText Italic 8).
constexpr float TopHintMargin = 2;
constexpr float TopHintTop = 24;
constexpr float TopHintFontSize = 8;

Result<SharedPtr<TextLabel>> MakeHint(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                      const Text& text, const FontStyle& style,
                                      ColorRef color) noexcept {
    auto label = MakeStyledLabel(allocator, shaper, text, style);
    if (!label) {
        return label;
    }

    label.Value()->SetColor(color);
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
    return wrapped ? Move(label) : Result<SharedPtr<TextLabel>>::Failure(wrapped.Error());
}

} // namespace

Result<SharedPtr<TextLabel>> MakeCenteredHint(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper, const Text& text,
                                              ColorRef color) noexcept {
    return MakeHint(allocator, shaper, text, {.size = NormalFontSize}, color);
}

Result<SharedPtr<TextLabel>> MakeTopHint(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                         const Text& text) noexcept {
    return MakeHint(allocator, shaper, text,
                    {.typeface = Typeface::Italic, .size = TopHintFontSize},
                    ColorRef{ColorSource::SubduedForeground});
}

Result<void> ArrangeTopHint(TextLabel& hint, const Geometry& geometry) noexcept {
    const float width = math::Max(0.0f, geometry.size.x - TopHintMargin * 2);
    const float height = hint.MeasureForWidth(width).y;
    return hint.ArrangeIfNeeded(
        geometry.MakeChild({width, height}, {1, 0, 0, 1, TopHintMargin, TopHintTop}, {}, {}));
}

Result<void> ArrangeCenteredHint(TextLabel& hint, const Geometry& geometry) noexcept {
    const float width = math::Max(0.0f, geometry.size.x - HintMargin * 2);
    const float height = hint.MeasureForWidth(width).y;
    return hint.ArrangeIfNeeded(geometry.MakeChild(
        {width, height}, {1, 0, 0, 1, HintMargin, (geometry.size.y - height) * 0.5f}, {}, {}));
}

} // namespace rocks::ui
