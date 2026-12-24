#include "ViewportSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Input/InputTypes.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace viewport_self_check_file {

namespace {

constexpr StringView LodComboText = "LOD Auto";
// 클릭의 답이 와야 하는 프레임 수다. 답은 readback 몇 프레임 뒤에 온다.
constexpr uint32 AnswerFrames = 60;

bool ShowsText(const ui::Element& root, StringView text) noexcept {
    const auto* label = ui::ElementCast<ui::TextLabel>(&root);
    if (label != nullptr && label->GetText() == text) {
        return true;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const ui::Element* child = root.ChildAt(index);
            child != nullptr && ShowsText(*child, text)) {
            return true;
        }
    }

    return false;
}

// 툴바의 차례로 LOD 콤보 바로 앞의 콤보, 곧 Show 단추를 찾는다. previous는 마지막에 지나간
// 콤보다. LOD 콤보에 닿으면 참이다.
bool FindShowCombo(ui::Element& root, ui::ToolBarComboButton*& previous) noexcept {
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root); combo != nullptr) {
        if (ShowsText(*combo, LodComboText)) {
            return true;
        }

        previous = combo;
        return false;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ui::Element* child = root.ChildAt(index);
            child != nullptr && FindShowCombo(*child, previous)) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace viewport_self_check_file

using namespace viewport_self_check_file;

bool DrawViewportScene(const PanelSelfCheckContext& context) noexcept {
    return context.drawFrames.Execute() && context.drawFrames.Execute();
}

Optional<EditorViewportProjection>
ViewportProjectionOf(const EditorPreviewViewport& viewport) noexcept {
    return EditorViewportProjection::Make(viewport.View().Navigation().Camera(),
                                          viewport.View().PixelSize());
}

bool SendViewportPointer(const EditorPreviewViewport& viewport, ui::PointerEventType type,
                         const Vec2d& pixel) noexcept {
    const EditorViewportView& view = viewport.View();
    ui::Application* const app = ui::Application::Find(view);
    const auto bounds = view.GetGeometry().WindowBounds();
    if (app == nullptr || !bounds) {
        return false;
    }

    const Vec2 size = bounds.Value().max - bounds.Value().min;
    const Vec2 at =
        bounds.Value().min + Vec2(static_cast<float>(pixel.x / view.PixelSize().x) * size.x,
                                  static_cast<float>(pixel.y / view.PixelSize().y) * size.y);
    return app->RoutePointer({.type = type, .position = at, .button = input::MouseButton::Left})
        .IsOk();
}

bool ClickViewportAt(const EditorPreviewViewport& viewport, const Vec3d& point,
                     const PanelSelfCheckContext& context) noexcept {
    const Optional<EditorViewportProjection> projection = ViewportProjectionOf(viewport);
    const Optional<Vec2d> pixel =
        projection.HasValue() ? projection.Value().WorldToPixel(point) : Optional<Vec2d>();
    if (!pixel.HasValue() ||
        !SendViewportPointer(viewport, ui::PointerEventType::Down, pixel.Value()) ||
        !SendViewportPointer(viewport, ui::PointerEventType::Up, pixel.Value())) {
        return false;
    }

    for (uint32 frame = 0; frame < AnswerFrames && viewport.IsPickPending(); ++frame) {
        if (!context.drawFrames.Execute()) {
            break;
        }
    }

    return !viewport.IsPickPending();
}

ui::ToolBarComboButton* FindViewportShowCombo(ui::Element& viewport) noexcept {
    ui::ToolBarComboButton* show = nullptr;
    return FindShowCombo(viewport, show) ? show : nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
