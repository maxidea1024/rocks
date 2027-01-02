#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <MeshModelingTools/MeshToolEnd.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::ui {

struct KeyEvent;

} // namespace rocks::ui

namespace rocks::editor {

class MeshToolContext;
class SceneViewElements;

// 메시를 고치는 도구 하나다(Docs/Design/MeshModeling 2.1절 — UE UInteractiveTool). 시작할 때마다
// 새로 만들고 끝나면 부순다. 입력은 viewport 물리 픽셀로 온다. 필요한 함수만 덮어쓴다.
//
// 사용 예:
//   class SmoothTool final : public MeshTool {
//       Result<void> Start(MeshToolContext& context) noexcept override;
//       Result<void> Finish(MeshToolEnd end) noexcept override {
//           return end == MeshToolEnd::Accept
//                      ? context_->Commit(Move(result_), "Smooth Mesh")
//                      : Result<void>::Success();
//       }
//       bool CanAccept() const noexcept override { return hasResult_; }
//       ...
//   };
//
// 셸 UI 스레드 전용이다. 이 함수들 안에서 세션의 Start와 End를 부르면 그 함수가 끝난 뒤에 한다.
class ROCKS_MESHMODELINGTOOLS_API MeshTool : public EditorViewportInteraction {
public:
    // 도구를 켠다. context는 도구가 부서질 때까지 산다. 실패하면 도구는 바로 부서지고 Finish는
    // 불리지 않는다. 여기서는 기록하지 않는다(MeshToolContext::Record가 NotReady).
    virtual Result<void> Start(MeshToolContext& context) noexcept = 0;
    // 도구를 끝낸다. Accept면 결과를 MeshToolContext::Commit으로 넘긴다. Accept와 Complete가
    // 실패하면 도구는 켜진 채 남는다. Cancel의 실패는 Error로 남기고 끝낸다.
    virtual Result<void> Finish(MeshToolEnd end) noexcept = 0;

    // 수락과 취소로 끝나는 도구인가다. 거짓이면 고치는 대로 결과이고 Complete로 끝난다.
    virtual bool HasAccept() const noexcept {
        return true;
    }
    // 지금 수락할 수 있는가다. 바뀐 것이 없거나 계산이 끝나지 않았으면 거짓이다.
    virtual bool CanAccept() const noexcept {
        return true;
    }

    // 장면 위에 그릴 것을 더한다(EditorPreviewViewportTool::DrawElements와 같다).
    virtual Result<void> DrawElements(const render::ViewDesc& view,
                                      SceneViewElements& out) noexcept;

    // 참인 동안 viewport의 누름은 이 도구의 것이다. 거짓이면 창이 본을 고르고 기즈모로 움직이며,
    // 도구는 누름을 받지 않는다.
    virtual bool BlocksPicking() const noexcept {
        return true;
    }
    // F가 카메라를 맞출 범위다. 없으면 창이 고른 것에 맞춘다.
    virtual Optional<Box<double>> FocusBounds() const noexcept {
        return {};
    }

    // 참인 동안 프레임마다 Tick이 불린다.
    virtual bool NeedsTick() const noexcept {
        return false;
    }
    // seconds는 앞 프레임부터 지난 시간이다.
    virtual void Tick(double seconds) noexcept {
        (void)seconds;
    }

    // 카메라가 쓰지 않은 키다. 처리했으면 참이다. 받지 않은 Enter와 Esc는 세션이 쓴다.
    virtual bool OnKeyEvent(const ui::KeyEvent& key) noexcept {
        (void)key;
        return false;
    }
    // 사용자가 설정을 고쳤거나, 고친 것을 되돌리거나 다시 했다. 값을 끄는 동안에도 온다.
    virtual void OnSettingsChanged() noexcept {
    }
    // 세션이 열린 제스처를 곧 닫는다(초점을 잃음, 저장, 도구를 끝냄). 남길 변경이 있으면 여기서
    // 기록한다. 도구가 스스로 닫을 때는 불리지 않는다.
    virtual void OnGestureLost() noexcept {
    }
    // 지금 본(MeshToolContext::CurrentBone)이 바뀌었다. 이 안에서 고르기를 바꾸지 않는다.
    virtual void OnCurrentBoneChanged() noexcept {
    }

    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
};

} // namespace rocks::editor
