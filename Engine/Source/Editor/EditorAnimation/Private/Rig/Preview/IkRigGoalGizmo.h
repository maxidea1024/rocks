#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportGizmoModes.h>
#include <EditorViewport/EditorViewportInteraction.h>

namespace rocks::editor {

class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class IkRigGoalDrag;
class IkRigPreviewSolver;
class IkRigState;
class SceneViewElements;

// 고른 목표를 함께 옮기고 돌리는 gizmo다(Docs/Design/IkRig 6.9절 — UE FIKRigEditMode). 자리는
// 마지막에 고른 목표, 축은 처음 고른 목표의 회전이다. 끄는 동안에는 미리 보기의 값만 바꾸고 놓을 때
// 에셋에 한 번 쓴다. 입력은 EditorViewportInteraction과 같은 뜻이다. IkRigViewLayer가 하나를
// 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   gizmo.Start({.state = &state, .goals = &goalDrag, .solver = &solver, .viewport = viewport,
//                .guide = guide});
//   gizmo.Update();                                   // 프레임마다, goalDrag.Update() 뒤
//   (void)gizmo.Append(component, projection, out);   // 그릴 때마다
//   gizmo.Release();                                  // state를 놓기 전에
class IkRigGoalGizmo final : public EditorViewportGizmoModes {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        // 창이 함께 쓰는 끌기다.
        IkRigGoalDrag* goals = nullptr;
        IkRigPreviewSolver* solver = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        EditorViewportGizmoGuideView* guide = nullptr;
    };

    explicit IkRigGoalGizmo(Allocator& allocator) noexcept;
    ~IkRigGoalGizmo() noexcept;

    IkRigGoalGizmo(const IkRigGoalGizmo&) = delete;
    IkRigGoalGizmo& operator=(const IkRigGoalGizmo&) = delete;

    void Start(const StartArgs& args) noexcept;
    // 끄는 중이면 지금 값으로 끝내고 빌린 것을 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 끄는 동안 rig나 고른 것이 다른 쪽(실행 취소 등)에서 바뀌었으면 쓰지 않고 끝낸다.
    void Update() noexcept;

    // gizmo를 out에 더한다. component는 캐릭터의 World 변환이다. 보이는 목표를 고르지 않았으면
    // 더하지 않는다. 오류: AppendEditorViewportGizmo의 오류.
    Result<void> Append(const Transform& component, const EditorViewportProjection& projection,
                        SceneViewElements& out) noexcept;
    // 보이는 캐릭터가 없다. 다음 Append까지 잡히지 않는다.
    void Hide() noexcept;

    bool IsDragging() const noexcept {
        return drag_.IsActive();
    }

    // 끌던 것을 버리고 시작할 때로 되돌린다. 끌고 있지 않았으면 거짓이다.
    bool Cancel() noexcept;

    EditorViewportGizmoMode Mode() const noexcept {
        return mode_;
    }

    // 커서가 올라간 부위다.
    EditorViewportGizmoPart Hovered() const noexcept {
        return hovered_;
    }

    // 지금의 틀이다(World). 보이는 목표를 고르지 않았으면 빈 값이다.
    Optional<EditorViewportGizmoFrame> Frame() const noexcept;

    // --- 입력 ---
    bool OnPress(const EditorViewportPointer& pointer) noexcept;
    void OnDrag(const EditorViewportPointer& pointer) noexcept;
    void OnRelease(const EditorViewportPointer& pointer) noexcept;
    void OnPressLost() noexcept;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept;

    // --- EditorViewportGizmoModes --- (크기 모드는 없다)
    bool IsModeActive(EditorViewportGizmoMode mode) const noexcept override;
    bool CanSetMode(EditorViewportGizmoMode mode) const noexcept override;
    void SetMode(EditorViewportGizmoMode mode) noexcept override;
    bool CanCycleMode() const noexcept override;
    void CycleMode() noexcept override;

private:
    bool CanGrab() const noexcept;
    // 고른 목표의 지금 값을 끌기의 시작으로 잡는다. 하나도 없거나 할당에 실패하면 거짓이다.
    bool TakeStart() noexcept;
    // 시작에서 delta만큼 움직인 값을 미리 본다.
    Result<void> Preview(const EditorViewportGizmoDelta& delta) noexcept;
    void Step(const Vec2d& pixel) noexcept;
    // 끌기를 끝낸다. keep이 거짓이면 끌던 값을 버린다.
    void FinishDrag(bool keep) noexcept;
    Optional<EditorViewportProjection> Projection() const noexcept;
    EditorViewportGizmoState StateOf(const EditorViewportGizmoFrame& frame,
                                     float dpiScale) const noexcept;
    void UpdateHover(const EditorViewportPointer& pointer) noexcept;
    void SetHovered(EditorViewportGizmoPart part) noexcept;
    void UpdateGuide() noexcept;
    void Redraw() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 캐릭터가 그려져 gizmo도 보일 수 있다.
    bool isShown_ = false;
    // UE Persona viewport의 처음 모드다.
    EditorViewportGizmoMode mode_ = EditorViewportGizmoMode::Rotate;
    EditorViewportGizmoPart hovered_ = EditorViewportGizmoPart::None;
    // 마지막으로 그린 캐릭터의 자리다.
    Transform component_{};

    EditorViewportGizmoDrag drag_;
    // 끌기를 시작할 때 캐릭터의 자리다.
    Transform startComponent_{};
    bool hasMoved_ = false;
};

} // namespace rocks::editor
