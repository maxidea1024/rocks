#pragma once

#include <Core/Optional.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>

namespace rocks::editor {

// 고른 Actor 대신 변환 gizmo로 움직일 대상이다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// 51.5절 — UE FEdMode::UsesTransformWidget·GetWidgetLocation·InputDelta). 편집 모드가 spline 점,
// 복사 영역, 새 지형의 자리처럼 Actor가 아닌 것을 움직일 때 쓴다(EditorMode::GizmoTarget). gizmo의
// 모드(이동·회전·크기), 좌표계, 가이드 그림은 레벨 viewport의 것을 그대로 쓴다.
//
// 사용 예:
//   class RegionGizmo final : public EditorViewportGizmoTarget {
//       Optional<EditorViewportGizmoFrame> Frame(EditorViewportGizmoSpace space) noexcept override;
//       bool Begin(EditorViewportGizmoPart part,
//                  const EditorViewportModifiers& modifiers) noexcept override;
//       bool Apply(const EditorViewportGizmoDelta& delta) noexcept override;
//       void End() noexcept override;
//       void Cancel() noexcept override;
//   };
//
// 셸 UI 스레드에서만 불린다.
class EditorViewportGizmoTarget {
public:
    // 지금 gizmo의 자리와 축이다. 움직일 것이 없으면 빈 값이고 gizmo가 보이지 않는다. 그리는
    // 프레임마다 불린다.
    virtual Optional<EditorViewportGizmoFrame> Frame(EditorViewportGizmoSpace space) noexcept = 0;

    // viewport가 mode일 때 이 대상에 보일 gizmo의 모드다. 한 가지로만 움직이는 대상이 덮어쓴다:
    // 사용자가 회전을 골라 두었어도 이동 gizmo를 보인다. viewport의 모드는 바뀌지 않는다.
    //
    // 사용 예:
    //   EditorViewportGizmoMode ModeFor(EditorViewportGizmoMode mode) const noexcept override {
    //       return mode == EditorViewportGizmoMode::Select ? mode
    //                                                      : EditorViewportGizmoMode::Translate;
    //   }
    virtual EditorViewportGizmoMode ModeFor(EditorViewportGizmoMode mode) const noexcept {
        return mode;
    }

    // 이 부위를 쓰는가다. 거짓이면 그리지도 맞히지도 않는다(예: 높이를 바꾸지 않는 도구의 Z축).
    virtual bool AllowsPart(EditorViewportGizmoPart part) const noexcept {
        (void)part;
        return true;
    }

    // part 끌기를 시작한다. 필요하면 Transaction을 연다. 거짓이면 끌기가 시작되지 않고 누름은
    // 카메라로 간다. modifiers는 누른 때의 수정키다(예: Alt 복제).
    virtual bool Begin(EditorViewportGizmoPart part,
                       const EditorViewportModifiers& modifiers) noexcept = 0;
    // 시작 대비 변화를 적용한다(걸음마다 — 누적값이 아니다). 거짓이면 남은 걸음을 버리고 놓을 때
    // Cancel을 부른다.
    virtual bool Apply(const EditorViewportGizmoDelta& delta) noexcept = 0;
    // 끌기를 확정한다.
    virtual void End() noexcept = 0;
    // 끌기를 되돌린다(움직이지 않았거나 Apply가 실패했다).
    virtual void Cancel() noexcept = 0;

protected:
    ~EditorViewportGizmoTarget() = default;
};

} // namespace rocks::editor
