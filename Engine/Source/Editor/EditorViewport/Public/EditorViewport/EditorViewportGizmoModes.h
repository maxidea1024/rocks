#pragma once

#include <EditorViewport/EditorViewportGizmo.h>

namespace rocks::editor {

// gizmo의 모드를 쥔 쪽이다(Docs/Design/MeshEditor 16.7절 6 — UE FEditorViewportClient의
// SetWidgetMode·CanSetWidgetMode·IsWidgetModeActive·CycleWidgetMode). 미리보기 viewport의 모드
// 명령(Q·W·E·R·Space)과 툴바 단추가 부른다.
//
// 사용 예(gizmo가 있는 도구):
//   class SocketTool final : public EditorPreviewViewportTool {
//       EditorViewportGizmoModes* GizmoModes() noexcept override { return &gizmo_; }
//   };
//
// 셸 UI 스레드 전용이다.
class EditorViewportGizmoModes {
public:
    // mode의 단추가 눌린 모양인지다. 옮길 것이 없으면 모두 거짓이다.
    virtual bool IsModeActive(EditorViewportGizmoMode mode) const noexcept = 0;
    // 지금 mode로 바꿀 수 있는지다(옮길 것이 없거나 끄는 중이면 거짓). 명령이 꺼진 모양이 된다.
    virtual bool CanSetMode(EditorViewportGizmoMode mode) const noexcept = 0;
    // 모드를 바꾼다. CanSetMode가 거짓이면 아무것도 하지 않는다.
    virtual void SetMode(EditorViewportGizmoMode mode) noexcept = 0;
    virtual bool CanCycleMode() const noexcept = 0;
    // Translate → Rotate → Scale → Translate다. 쓸 수 없는 모드는 건너뛰고, Select면 그대로다.
    virtual void CycleMode() noexcept = 0;

protected:
    ~EditorViewportGizmoModes() = default;
};

} // namespace rocks::editor
