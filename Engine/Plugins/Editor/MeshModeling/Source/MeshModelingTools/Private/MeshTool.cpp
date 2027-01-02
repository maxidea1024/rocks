#include <MeshModelingTools/MeshTool.h>

// 도구가 덮어쓰지 않은 함수의 기본이다.
namespace rocks::editor {

Result<void> MeshTool::DrawElements(const render::ViewDesc& view, SceneViewElements& out) noexcept {
    (void)view;
    (void)out;
    return Result<void>::Success();
}

bool MeshTool::OnPress(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
    return false;
}

void MeshTool::OnDrag(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
}

void MeshTool::OnRelease(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
}

void MeshTool::OnPressLost() noexcept {
}

void MeshTool::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    (void)pointer;
}

} // namespace rocks::editor
