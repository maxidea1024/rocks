#include "ShellPanelButton.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

// 그림과 그 둘레 여백이다(단순 버튼 여백에 더한다 — Inspector 잠금 단추와 같은 크기).
constexpr Vec2 PanelButtonIconSize{16.0f, 16.0f};
constexpr Vec4 PanelButtonContentPadding{2.0f, 1.0f, 2.0f, 1.0f};
constexpr TextLiteral ToolTipLinesText = Invariant("{Text}\n{Line}");

} // namespace

Result<SharedPtr<ui::Button>> MakeShellPanelButton(Allocator& allocator,
                                                   const SharedPtr<ui::TextShaper>& shaper,
                                                   ui::VectorImageKey icon, const Text& name,
                                                   const Text& description,
                                                   Delegate<void()>&& onClicked) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!image || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(!image ? image.Error() : button.Error());
    }

    image.Value()->SetDesiredSize(PanelButtonIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, PanelButtonIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .contentPadding = PanelButtonContentPadding,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked),
                                           .focusable = false});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built =
            ui::SetTextToolTip(*button.Value(), allocator, shaper,
                               ToolTipLinesText.Format({{"Text", name}, {"Line", description}}));
    }

    return built ? Move(button) : Result<SharedPtr<ui::Button>>::Failure(built.Error());
}

} // namespace rocks::editor
