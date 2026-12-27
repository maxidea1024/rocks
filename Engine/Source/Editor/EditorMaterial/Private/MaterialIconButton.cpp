#include "MaterialIconButton.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

constexpr Vec2 RowIconSize{14.0f, 14.0f};

} // namespace

Result<SharedPtr<ui::Button>> MakeMaterialIconButton(Allocator& allocator,
                                                     const SharedPtr<ui::TextShaper>& shaper,
                                                     ui::VectorImageKey icon, const Text& toolTip,
                                                     Delegate<void()>&& onClicked) noexcept {
    using ButtonResult = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return ButtonResult::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(RowIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> made = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, RowIconSize, ui::ThemeSlot::Foreground));
    if (made) {
        made = button.Value()->Construct({.content = image.Value(),
                                          .horizontalAlignment = ui::StackAlignment::Center,
                                          .verticalAlignment = ui::StackAlignment::Center,
                                          .onClicked = Move(onClicked)});
    }

    if (made) {
        made = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (made) {
        made = button.Value()->SetAccessibility(toolTip, {}, ui::AccessibleBehavior::Custom,
                                                ui::AccessibleBehavior::Auto, false);
    }

    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    return made ? Move(button) : ButtonResult::Failure(made.Error());
}

} // namespace rocks::editor
