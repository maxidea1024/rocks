#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshIconButton.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

// Inspector 값 칸 아이콘과 같은 크기다.
constexpr Vec2 MeshIconSize{12.0f, 12.0f};

} // namespace

Result<SharedPtr<ui::Button>> MakeMeshIconButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 ui::VectorImageKey icon, const Text& name,
                                                 const Text& toolTip,
                                                 Delegate<void()>&& onClicked) noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return Result<SharedPtr<ui::Button>>::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(MeshIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, MeshIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    if (!built) {
        return Result<SharedPtr<ui::Button>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Button>>::Success(button.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
