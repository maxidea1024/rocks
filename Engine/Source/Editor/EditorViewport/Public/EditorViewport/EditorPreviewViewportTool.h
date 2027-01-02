#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportInteraction.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::ui {

struct KeyEvent;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportGizmoModes;
class SceneViewElements;

// 미리보기 viewport에 얹는 도구 하나다(Docs/Design/MeshEditor 14.7절 1 — UE FEdMode 자리). 에셋
// 편집기의 칠하기나 섹션 고르기가 구현한다. 왼쪽 누름은 K·L 조명 끌기, 도구, 카메라 차례로 받는다.
//
// 사용 예:
//   class PaintTool final : public EditorPreviewViewportTool { ... };
//   viewport->SetTool(&tool);     // 도구가 부서지기 전에 SetTool(nullptr)로 푼다
//
// 셸 UI 스레드 전용이다. 도구의 함수 안에서 SetTool을 부르지 않는다.
class EditorPreviewViewportTool : public EditorViewportInteraction {
public:
    // 이 viewport의 view에 그릴 것을 out에 더한다. 장면을 그릴 때마다 불린다. 오류를 주면 그
    // 프레임의 편집 요소가 모두 빠진다(셸이 Warning을 한 번 남긴다).
    virtual Result<void> DrawElements(const render::ViewDesc& view,
                                      SceneViewElements& out) noexcept = 0;

    // 참인 동안 viewport의 클릭은 장면을 고르지 않는다(SetOnPick — UE에서 모드가 선택 모드를 끈
    // 것과 같다). 클릭할 때와 답이 올 때 묻는다. 기본은 거짓이다.
    virtual bool BlocksPicking() const noexcept {
        return false;
    }

    // F가 카메라를 맞출 범위다. 없으면 창이 고른 것이나 장면 전체에 맞춘다. 기본은 없음이다.
    virtual Optional<Box<double>> FocusBounds() const noexcept {
        return {};
    }

    // 카메라 조작이 쓰지 않은 키다(카메라보다 먼저 받으려면 OnKey). 누름과 뗌, 되풀이가 모두 온다.
    // 처리했으면 참이고, 그러면 viewport 명령은 그 키를 모른다. 기본은 아무 일도 없다.
    virtual bool OnKeyEvent(const ui::KeyEvent& key) noexcept {
        (void)key;
        return false;
    }

    // 도구의 gizmo 모드다. viewport의 모드 명령(Q·W·E·R·Space)이 여기로 간다. null이면 그 명령은
    // 꺼진다. 도구가 걸려 있는 동안 산다.
    virtual EditorViewportGizmoModes* GizmoModes() noexcept {
        return nullptr;
    }
};

} // namespace rocks::editor
