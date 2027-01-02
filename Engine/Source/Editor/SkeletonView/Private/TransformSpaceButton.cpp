#include <SkeletonView/TransformSpaceButton.h>

#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace transform_space_button_file {

// ui::TransformRow의 차례다(UE SAdvancedTransformInputBox의 도움말).
constexpr TextLiteral ToolTips[ui::TransformRowCount] = {
    Loc("SkeletonView.TransformSpace.Location",
        "Cycles the Transform Location coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
    Loc("SkeletonView.TransformSpace.Rotation",
        "Cycles the Transform Rotation coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
    Loc("SkeletonView.TransformSpace.Scale",
        "Cycles the Transform Scale coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
};
constexpr TextLiteral NameText = Loc("SkeletonView.TransformSpace.Name", "Coordinate System");

constexpr ui::VectorImageKey LocalIcon = ui::VectorImageKey::FromPath("Viewport/Local");
constexpr ui::VectorImageKey WorldIcon = ui::VectorImageKey::FromPath("Viewport/World");
constexpr Vec2 IconSize{16.0f, 16.0f};

} // namespace transform_space_button_file

Result<void> ShowTransformSpace(ui::Frame& icon, bool isWorld) noexcept {
    using namespace transform_space_button_file;
    return icon.SetStyleBrush(
        ui::StyleBrush::Svg(isWorld ? WorldIcon : LocalIcon, IconSize, ui::ThemeSlot::Foreground));
}

Result<TransformSpaceButton> MakeTransformSpaceButton(Allocator& allocator,
                                                      const SharedPtr<ui::TextShaper>& shaper,
                                                      ui::TransformRow row, bool isWorld,
                                                      Delegate<void()>&& onClicked) noexcept {
    using namespace transform_space_button_file;
    using Made = Result<TransformSpaceButton>;
    const usize slot = static_cast<usize>(row);
    if (!shaper || slot >= ui::TransformRowCount) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!button || !icon) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(IconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = ShowTransformSpace(*icon.Value(), isWorld);
    if (ready) {
        ready = button.Value()->Construct({.content = icon.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    }

    if (ready) {
        ready = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (ready) {
        ready = button.Value()->SetAccessibility(Text(NameText), {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator, shaper, Text(ToolTips[slot]));
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    return Made::Success({.button = Move(button.Value()), .icon = Move(icon.Value())});
}

bool IsWholeTransformClick(const ui::Button& button) noexcept {
    const ui::Application* const application = ui::Application::Find(button);
    const uint32 user = button.ActivatingUser();
    return application != nullptr &&
           (application->IsShiftDown(user) || application->IsControlDown(user) ||
            application->IsAltDown(user));
}

} // namespace rocks::editor
