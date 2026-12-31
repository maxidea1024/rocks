#pragma once

#include <Animation/Skeleton.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportGizmoModes.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class SceneViewElements;
class SkeletonBonePose;
class SkeletonPose;
class SkeletonEditing;
class SkeletonState;
struct SkeletonItem;

// 스킨 메시 viewport에서 고른 소켓이나 본을 옮기고 돌리고 키우는 gizmo다(Docs/Design/MeshEditor
// 17.8절 4, 17.13절 5 — UE FSkeletonSelectionEditMode). 마지막에 고른 것이 소켓이나 본이면 그
// 자리에 있다. 소켓은 에셋을 고치고, 본은 창의 자세(SkeletonBonePose)만 바꾼다. 끄는 동안에는 미리
// 보기만 바꾸고 놓을 때 한 번 쓴다. SkeletalMeshViewTool이 하나를 갖고 입력과 그리기를 넘긴다. UI
// 스레드 전용이다.
//
// 사용 예:
//   gizmo.Start({.editing = editing, .state = state, .bones = bones, .pose = &pose,
//                .viewport = viewport, .guide = guide});
//   (void)gizmo.Append(projection, out);   // 프레임마다
//   if (gizmo.OnPress(pointer)) { ... } // 부위를 잡았다
//   gizmo.Release();
class SkeletonGizmo final : public EditorViewportGizmoModes {
public:
    // 포인터는 Release까지 산다. pose는 마지막으로 그린 자세다.
    struct StartArgs {
        SkeletonEditing* editing = nullptr;
        SkeletonState* state = nullptr;
        // 본에 더한 자세다. 없으면 본에는 gizmo가 없다.
        SkeletonBonePose* bones = nullptr;
        const SkeletonPose* pose = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        EditorViewportGizmoGuideView* guide = nullptr;
    };

    SkeletonGizmo() noexcept = default;
    ~SkeletonGizmo() noexcept;

    SkeletonGizmo(const SkeletonGizmo&) = delete;
    SkeletonGizmo& operator=(const SkeletonGizmo&) = delete;

    void Start(const StartArgs& args) noexcept;
    // 끄는 중이면 지금 값으로 끝내고 빌린 것을 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // gizmo를 out에 더한다. 고른 소켓이나 본이 없거나 화면에 없으면 아무것도 더하지 않는다. 오류:
    // AppendEditorViewportGizmo의 오류.
    Result<void> Append(const EditorViewportProjection& projection,
                        SceneViewElements& out) noexcept;
    // 그리는 메시가 없거나 칠하는 중이다. 다음 Append까지 잡히지 않는다.
    void Hide() noexcept;

    // 고른 것이 바뀌었다. 다음 움직임이 가리킨 부위를 다시 정한다.
    void OnTargetChanged() noexcept;
    // 에셋을 다시 읽었다. 끄는 중이면 쓰지 않고 끝낸다.
    void OnAssetsRead() noexcept;

    bool IsDragging() const noexcept {
        return drag_.IsActive();
    }

    EditorViewportGizmoMode Mode() const noexcept {
        return mode_;
    }

    // 커서가 올라간 부위다(시험).
    EditorViewportGizmoPart Hovered() const noexcept {
        return hovered_;
    }

    // 지금 소켓이나 본의 틀이다(없으면 빈 값).
    Optional<EditorViewportGizmoFrame> Frame() const noexcept;

    // --- 입력 --- (EditorViewportInteraction과 같은 뜻이다)
    bool OnPress(const EditorViewportPointer& pointer) noexcept;
    void OnDrag(const EditorViewportPointer& pointer) noexcept;
    void OnRelease(const EditorViewportPointer& pointer) noexcept;
    void OnPressLost() noexcept;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept;

    // --- EditorViewportGizmoModes ---
    bool IsModeActive(EditorViewportGizmoMode mode) const noexcept override;
    bool CanSetMode(EditorViewportGizmoMode mode) const noexcept override;
    void SetMode(EditorViewportGizmoMode mode) noexcept override;
    bool CanCycleMode() const noexcept override;
    void CycleMode() noexcept override;

private:
    // 마지막에 고른 소켓이나 본의 항목 번호다(없으면 NoSkeletonItem).
    uint32 Target() const noexcept;
    // 본 ref의 관절 번호다. 자세를 바꿀 수 없으면 NoSkeletonJoint다.
    uint32 JointOf(const SkeletonItemRef& ref) const noexcept;
    bool CanGrab() const noexcept;
    // 대상의 지금 값을 끌기의 시작으로 잡는다. 읽지 못하면 거짓이다.
    bool TakeStart(const SkeletonItem& item) noexcept;
    // 끄는 것이 다른 쪽(실행 취소, Reset, 에셋 다시 읽기)에서 바뀌어 끌기를 이을 수 없는지다.
    bool IsInterrupted() const noexcept;
    // 시작에서 delta만큼 움직인 값을 미리 본다. 보일 수 없으면 거짓이다.
    bool Preview(const EditorViewportGizmoDelta& delta) noexcept;
    Optional<EditorViewportProjection> Projection() const noexcept;
    EditorViewportGizmoState StateOf(const EditorViewportGizmoFrame& frame,
                                     float dpiScale) const noexcept;
    void Step(const Vec2d& pixel) noexcept;
    // 끌기를 끝낸다. keep이 거짓이면 미리 보기를 버린다.
    void FinishDrag(bool keep) noexcept;
    void UpdateHover(const EditorViewportPointer& pointer) noexcept;
    void SetHovered(EditorViewportGizmoPart part) noexcept;
    void UpdateGuide() noexcept;
    void Redraw() noexcept;

    StartArgs args_{};
    // 메시가 그려져 gizmo도 보일 수 있다.
    bool visible_ = false;
    // UE Persona viewport의 처음 모드다.
    EditorViewportGizmoMode mode_ = EditorViewportGizmoMode::Rotate;
    EditorViewportGizmoPart hovered_ = EditorViewportGizmoPart::None;

    EditorViewportGizmoDrag drag_;
    // 끄는 소켓이나 본이다.
    SkeletonItemRef target_{};
    // 끌기를 시작할 때의 소켓 값이다.
    BoneSocket start_{};
    // 끌기를 시작할 때 본에 더한 자세다.
    Transform offset_{};
    // 이 끌기가 마지막으로 본 자세의 Revision이다. 끄는 것이 본일 때만 쓴다.
    uint64 poseRevision_ = 0;
    // 값이 상대인 자리다: 소켓은 부모 관절, 본은 자세를 더하지 않은 그 본(시작할 때의 것).
    Transform joint_{};
    bool duplicates_ = false;
    bool moved_ = false;
};

} // namespace rocks::editor
