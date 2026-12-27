#include <ToolElements/Controls/IconButton.h>

#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr Vec2 InlineIconSize{14.0f, 14.0f};

} // namespace

Result<SharedPtr<Button>> MakeIconButton(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                         VectorImageKey icon, const Text& toolTip,
                                         Delegate<void()>&& onClicked) noexcept {
    using ButtonResult = Result<SharedPtr<Button>>;
    if (!shaper || toolTip.IsEmpty()) {
        return ButtonResult::Failure(ErrorCode::InvalidArgument);
    }

    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return ButtonResult::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(InlineIconSize);
    image.Value()->SetVisibility(Visibility::HitTestInvisible);
    Result<void> made =
        image.Value()->SetStyleBrush(StyleBrush::Svg(icon, InlineIconSize, ThemeSlot::Foreground));
    if (made) {
        made = button.Value()->Construct({.content = image.Value(),
                                          .horizontalAlignment = StackAlignment::Center,
                                          .verticalAlignment = StackAlignment::Center,
                                          .onClicked = Move(onClicked)});
    }

    if (made) {
        made = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (made) {
        made = button.Value()->SetAccessibility(toolTip, {}, AccessibleBehavior::Custom,
                                                AccessibleBehavior::Auto, false);
    }

    if (made) {
        made = SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    return made ? Move(button) : ButtonResult::Failure(made.Error());
}

} // namespace rocks::ui
