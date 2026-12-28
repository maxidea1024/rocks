// 지형 패널의 목록에 있는 그림만 있는 단추(Docs/Design/Terrain 8.10.5절).
#include "TerrainLayerIconButton.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr Vec2 LayerButtonIcon{16.0f, 16.0f};
constexpr Vec4 LayerButtonPadding{2.0f, 2.0f, 2.0f, 2.0f};

} // namespace

Result<SharedPtr<ui::Button>> MakeTerrainLayerIconButton(Allocator& allocator,
                                                         const SharedPtr<ui::TextShaper>& shaper,
                                                         ui::VectorImageKey icon,
                                                         const Text& toolTip) noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!image || !button) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(LayerButtonIcon);
    auto made = image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, LayerButtonIcon));
    if (made) {
        made = button.Value()->Construct({.content = image.Value(),
                                          .style = ui::SimpleButtonStyle(),
                                          .contentPadding = LayerButtonPadding,
                                          .horizontalAlignment = ui::StackAlignment::Center,
                                          .verticalAlignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    return made ? Move(button) : Made::Failure(made.Error());
}

Result<void> SetTerrainLayerButtonIcon(ui::Button& button, ui::VectorImageKey icon,
                                       float opacity) noexcept {
    ui::Frame* image =
        button.ChildCount() == 1 ? ui::ElementCast<ui::Frame>(button.ChildAt(0)) : nullptr;
    if (image == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(icon, LayerButtonIcon);
    brush.opacity = opacity;
    return image->SetStyleBrush(brush);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
