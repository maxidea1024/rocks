#include <EditorViewport/Modes/EditorMode.h>

#include <UiCore/Element.h>
#include <UiFramework/Application/Commands.h>

// 편집 모드의 기본 동작이다: 아무것도 받지 않고, 선택과 gizmo는 그대로 둔다.
namespace rocks::editor {

bool EditorMode::OnKey(EditorViewportView& view, const EditorViewportKey& key) noexcept {
    (void)view;
    (void)key;
    return false;
}

bool EditorMode::OnLeftDown(EditorViewportView& view,
                            const EditorViewportPointer& pointer) noexcept {
    (void)view;
    (void)pointer;
    return false;
}

void EditorMode::OnLeftDrag(EditorViewportView& view,
                            const EditorViewportPointer& pointer) noexcept {
    (void)view;
    (void)pointer;
}

void EditorMode::OnLeftUp(EditorViewportView& view, const EditorViewportPointer& pointer) noexcept {
    (void)view;
    (void)pointer;
}

void EditorMode::OnLeftLost(EditorViewportView& view) noexcept {
    (void)view;
}

void EditorMode::OnHover(EditorViewportView& view,
                         const Optional<EditorViewportPointer>& pointer) noexcept {
    (void)view;
    (void)pointer;
}

bool EditorMode::OnClick(EditorViewportView& view, const EditorViewportClick& click) noexcept {
    (void)view;
    (void)click;
    return false;
}

bool EditorMode::OnMarquee(EditorViewportView& view,
                           const EditorViewportMarquee& marquee) noexcept {
    (void)view;
    (void)marquee;
    return false;
}

bool EditorMode::NeedsTick() const noexcept {
    return false;
}

void EditorMode::Tick(EditorViewportView& view, double seconds) noexcept {
    (void)view;
    (void)seconds;
}

bool EditorMode::UsesTransformGizmo() const noexcept {
    return true;
}

bool EditorMode::AllowsSelection(ObjectHandle actor) const noexcept {
    (void)actor;
    return true;
}

EditorModeEditState EditorMode::EditCommandState(EditorModeEdit edit) const noexcept {
    (void)edit;
    return EditorModeEditState::Skip;
}

void EditorMode::RunEditCommand(EditorModeEdit edit) noexcept {
    (void)edit;
}

Result<void> EditorMode::AppendElements(const EditorViewportView& view,
                                        SceneViewElements& elements) noexcept {
    (void)view;
    (void)elements;
    return Result<void>::Success();
}

SharedPtr<const ui::CommandList> EditorMode::Commands() const noexcept {
    return {};
}

bool EditorMode::HasPanel() const noexcept {
    return false;
}

Result<SharedPtr<ui::Element>> EditorMode::MakePanel(const PanelContext& context) noexcept {
    (void)context;
    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
