#pragma once

#include "../../Preview/AnimationPreviewLayer.h"
#include "IkRigBoneAccents.h"
#include "IkRigGoalGizmo.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigPreviewSettings.h>
#include <SkeletonView/MeshWire.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewSkeleton;
class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class IkRigActions;
class IkRigGoalDrag;
class IkRigPreviewSolver;
class IkRigState;
struct IkRigItem;

// 그린 목표의 편집 hit proxy 번호다. 본과 소켓의 번호보다 크고, 목표의 차례를 더한다.
inline constexpr uint32 FirstIkRigGoalElement = 1u << 19;

// IK Rig 창의 viewport 도구다(Docs/Design/IkRig 6.9절 — UE FIKRigEditMode): 목표의 상자를 그리고,
// 고른 솔버나 사슬의 본을 칠하고, 클릭과 사각형으로 목표와 본을 고르고, 고른 목표를 gizmo로 옮긴다.
// 고른 것은 창의 IkRigSelection이고, 그리는 쪽이 읽는 SkeletonSelection에는 본만 옮겨 적는다.
// IkRigPreview가 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)layer.Start({.state = &state, .goals = &goalDrag, .actions = &actions, .solver = &solver,
//                      .skeleton = panel->Skeleton(), .viewport = viewport, .shaper = shaper});
//   layer.Update();    // 프레임마다, state.Update() 뒤
//   layer.Release();   // skeleton을 놓기 전에
class IkRigViewLayer final : public AnimationPreviewLayer {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigGoalDrag* goals = nullptr;
        IkRigActions* actions = nullptr;
        IkRigPreviewSolver* solver = nullptr;
        AnimationPreviewSkeleton* skeleton = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    explicit IkRigViewLayer(Allocator& allocator) noexcept;
    ~IkRigViewLayer() noexcept override;

    IkRigViewLayer(const IkRigViewLayer&) = delete;
    IkRigViewLayer& operator=(const IkRigViewLayer&) = delete;

    // skeleton에 걸린다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 끄는 중이면 지금 값으로 끝내고 빠진다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 고른 것과 에셋의 그리기 설정을 따라간다. 놓은 뒤면 무동작이다.
    void Update() noexcept;

    IkRigGoalGizmo& Gizmo() noexcept {
        return gizmo_;
    }

    const SharedPtr<EditorViewportGizmoGuideView>& Guide() const noexcept {
        return guide_;
    }

    // --- AnimationPreviewLayer ---
    Span<const uint32> Accents(const SkeletonPose& pose) noexcept override;
    Result<void> Draw(const SkeletonPose& pose, const EditorViewportProjection& projection,
                      usize lines, SceneViewElements& out) noexcept override;
    void Hide() noexcept override;
    void OnPicked(const EditorPreviewPick& pick, const SkeletonViewPick& bone) noexcept override;
    void OnJointsPicked(Span<const SkeletonItemRef> joints,
                        const EditorViewportModifiers& modifiers) noexcept override;
    Optional<Box<double>> FocusBounds(const SkeletonPose& pose) const noexcept override;
    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    EditorViewportGizmoModes* GizmoModes() noexcept override;
    SharedPtr<ui::Element> Overlay() const noexcept override;

    // --- EditorViewportInteraction ---
    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    Optional<EditorViewportGizmoMode> GizmoMode() const noexcept override;

private:
    Result<void> DrawGoals(const Transform& component, usize lines,
                           SceneViewElements& out) noexcept;
    // item을 고른다. toggles면 고른 것에 더하거나 뺀다.
    void Pick(const IkRigItem& item, bool toggles) noexcept;
    void ReadSettings() noexcept;
    void ShowBones() noexcept;
    static void Warn(const Result<void>& done) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    SharedPtr<EditorViewportGizmoGuideView> guide_;
    IkRigGoalGizmo gizmo_;
    IkRigBoneAccents accents_;
    IkRigPreviewSettings settings_{};
    Array<MeshWireLine> wire_;
    // 마지막으로 그린 목표와, 클릭한 순간에 그려 둔 목표다. 클릭의 답은 몇 프레임 뒤에 온다.
    Array<Name> drawn_;
    Array<Name> clicked_;
    // 마지막으로 본 번호다.
    uint64 rigRevision_ = 0;
    uint64 selectionRevision_ = 0;
    uint64 itemsRevision_ = 0;
    bool isLimited_ = false;
};

} // namespace rocks::editor
