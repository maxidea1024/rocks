#include "MeshSectionSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../MeshEditorWindow.h"
#include "MeshPreview.h"
#include "MeshPreviewState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportView.h>
#include <Input/InputEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuRow.h>

namespace rocks::editor {

namespace {

constexpr StringView SectionHighlightCaptureName = "SkeletalMeshSectionHighlight.ppm";
constexpr StringView SectionFocusCaptureName = "SkeletalMeshSectionFocus.ppm";
constexpr StringView SectionIsolateCaptureName = "SkeletalMeshSectionIsolate.ppm";
constexpr StringView SectionMenuCaptureName = "SkeletalMeshSectionMenu.ppm";
constexpr StringView SectionMenuCreateLabel = "Create Clothing Data from Section";
// 클릭의 답이 와야 하는 프레임 수다. 답은 readback 몇 프레임 뒤에 온다.
constexpr uint32 SectionAnswerFrames = 60;

bool SectionExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Section picking self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// element 가운데를 button으로 눌렀다 뗀다.
bool ClickMiddle(const ui::Element& element, input::MouseButton button) noexcept {
    ui::Application* app = ui::Application::Find(element);
    auto bounds = element.GetGeometry().WindowBounds();
    if (app == nullptr || !bounds) {
        return false;
    }

    const Vec2 point{(bounds.Value().min.x + bounds.Value().max.x) * 0.5f,
                     (bounds.Value().min.y + bounds.Value().max.y) * 0.5f};
    auto down = app->RoutePointer(
        {.type = ui::PointerEventType::Down, .position = point, .button = button});
    auto up =
        app->RoutePointer({.type = ui::PointerEventType::Up, .position = point, .button = button});
    return down && up;
}

// 클릭의 답이 올 때까지 프레임을 돌린다.
bool WaitForPick(const EditorPreviewViewport& viewport,
                 const PanelSelfCheckContext& context) noexcept {
    for (uint32 frame = 0; frame < SectionAnswerFrames && viewport.IsPickPending(); ++frame) {
        if (!context.drawFrames.Execute()) {
            break;
        }
    }

    return !viewport.IsPickPending();
}

// root 아래에서 글이 text인 메뉴 줄이다(없으면 null).
ui::MenuRow* FindSectionMenuRow(ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == text) {
        return row;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::MenuRow* found = FindSectionMenuRow(root->ChildAt(index), text); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 가운데를 오른쪽 클릭해 섹션 메뉴를 열고, 천 만들기 판까지 펼친 화면을 캡처한다.
bool CheckSectionMenu(EditorPreviewViewport& viewport,
                      const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    if (!SectionExpect(ClickMiddle(viewport.View(), input::MouseButton::Right) &&
                           WaitForPick(viewport, context) && viewport.ContextMenu() != nullptr,
                       "a right click opens the section menu", passed)) {
        return false;
    }

    ui::MenuRow* create = FindSectionMenuRow(viewport.ContextMenu(), SectionMenuCreateLabel);
    if (SectionExpect(create != nullptr && create->IsEnabled(),
                      "the section menu offers to create clothing", passed)) {
        create->Invoke();
        SectionExpect(create->IsOpen(), "the clothing creation panel opens", passed);
    }

    SectionExpect(context.drawFrames.Execute() && context.capture.Execute(SectionMenuCaptureName),
                  "the section menu capture is written", passed);
    viewport.CloseContextMenu();
    return passed;
}

} // namespace

bool CheckSectionPicking(MeshEditorWindow& window, const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound() ||
        window.Preview() == nullptr || !window.Preview()->HasScene()) {
        return true;
    }

    bool passed = true;
    EditorPreviewViewport& viewport = *window.Preview()->Viewport();
    MeshPreviewState& state = window.PreviewState();
    if (!SectionExpect(ClickMiddle(viewport.View(), input::MouseButton::Left) &&
                           viewport.IsPickPending(),
                       "a click on the preview asks for the section", passed)) {
        return false;
    }

    const bool answered = WaitForPick(viewport, context);
    // 뒤 검사가 상태를 바꾸므로 복사해 둔다.
    const Optional<MeshSectionRef> picked = state.HighlightedSection();
    if (!SectionExpect(answered && picked.HasValue(), "the clicked section is highlighted",
                       passed)) {
        return false;
    }

    SectionExpect(context.drawFrames.Execute() && context.drawFrames.Execute() &&
                      context.capture.Execute(SectionHighlightCaptureName),
                  "the highlighted section capture is written", passed);
    const uint64 camera = viewport.View().Navigation().Revision();
    SectionExpect(viewport.Commands() != nullptr &&
                      viewport.Commands()->Execute(EditorViewportFrameSelectedCommand) &&
                      viewport.View().Navigation().Revision() != camera &&
                      !viewport.IsFramePending(),
                  "the focus command frames the section", passed);
    SectionExpect(context.drawFrames.Execute() && context.drawFrames.Execute() &&
                      context.capture.Execute(SectionFocusCaptureName),
                  "the framed section capture is written", passed);
    state.ClearHighlight();
    state.IsolateSection(picked.Value());
    viewport.RequestFrame();
    SectionExpect(context.drawFrames.Execute() && context.drawFrames.Execute() &&
                      context.capture.Execute(SectionIsolateCaptureName),
                  "the isolated section capture is written", passed);
    state.ClearMarks();
    SectionExpect(context.drawFrames.Execute(), "the whole mesh is shown again", passed);
    passed = CheckSectionMenu(viewport, context) && passed;
    state.ClearMarks();
    SectionExpect(context.drawFrames.Execute(), "the menu leaves nothing highlighted", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
