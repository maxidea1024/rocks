#pragma once

#include "../Clothing/Paint/ClothValueTool.h"
#include "../Viewport/ViewportNameLabels.h"
#include "BoneDrawSize.h"
#include "SkeletalMeshOverlay.h"
#include "SkeletonBonePose.h"
#include "SkeletonCommands.h"
#include "SkeletonEditing.h"
#include "SkeletonGizmo.h"
#include "SkeletonItemRef.h"
#include "SkeletonPose.h"
#include "SkeletonPoseSource.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorMesh/BoneDrawMode.h>
#include <EditorMesh/LocalAxesMode.h>
#include <EditorViewport/EditorPreviewViewportTool.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class MeshPreviewState;
class SkeletonState;
class SkeletonViewOptions;
struct EditorPreviewPick;
struct SkeletonViewSettings;

// 한 프레임에 그리는 본과 소켓의 선 상한이다. 렌더러가 view마다 받는 단순 요소의 정점 수(1 << 20)
// 안이다.
inline constexpr usize SkeletalMeshMaxLines = 400'000;
// 한 화면에 쓰는 본 이름의 상한이다.
inline constexpr usize SkeletalMeshMaxBoneNames = 2'000;

// 스킨 메시 viewport의 도구다(Docs/Design/MeshEditor 17.5절 — UE FAnimationViewportClient,
// FSkeletonSelectionEditMode): 본과 소켓을 그리고, 클릭과 사각형으로 고르고, 고른 것에 카메라를
// 맞추고, 이름을 쓰고, 고른 소켓과 본을 gizmo로 옮긴다(17.8절 4, 17.13절 5). 천 칠하기 도구를 안에
// 품는다. 칠하는 동안에는 그리기와 입력이 모두 칠하기 도구의 것이다. 스킨 메시 창이 하나를 갖는다.
// UI 스레드 전용이다.
//
// 사용 예(스킨 메시 창):
//   viewTool_->Start({.document = document, .commands = commands, .mesh = mesh,
//                     .viewport = preview_->Viewport().Get(), .shaper = shaper,
//                     .state = skeleton_->State(), .editing = skeleton_->Editing(),
//                     .options = skeleton_->Options(),
//                     .source = Move(reader), .preview = &previewState_,
//                     .paint = paintTool_.Get()});
//   preview_->SetElementPick(...viewTool_->OnPick(pick)...);
//   ...칠하기 도구를 Release한 뒤, 부수기 전에...
//   viewTool_->Release();
class SkeletalMeshViewTool final : public EditorPreviewViewportTool {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        // 선택 — 없으면 본 크기를 고칠 수 없다.
        EditorPackageSet* packages = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonEditing> editing{};
        SharedPtr<SkeletonViewOptions> options{};
        // 선택 — 본에 더한 자세다. 없으면 본에는 gizmo가 없다.
        SharedPtr<SkeletonBonePose> bones{};
        UniquePtr<SkeletonPoseSource> source{};
        MeshPreviewState* preview = nullptr;
        // 선택 — 안에 품는 칠하기 도구다. BlocksPicking이 참인 동안이 칠하는 동안이다.
        ClothValueTool* paint = nullptr;
        // 선택 — 칠하지 않는 동안 키를 받는 소켓 명령이다.
        SharedPtr<SkeletonCommands> socketCommands{};
    };

    explicit SkeletalMeshViewTool(Allocator& allocator) noexcept;
    ~SkeletalMeshViewTool() noexcept override;

    // viewport의 도구가 되고 화면 글을 얹는다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 할당·듣기의 실패(아무것도 걸리지 않는다).
    Result<void> Start(StartArgs&& args) noexcept;
    // viewport에서 빠지고 빌린 것을 모두 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // --- 보기 값 ---
    // 소켓과 본 이름은 창의 것이고 나머지는 사용자 설정이다(MXD40).

    bool AreSocketsShown() const noexcept {
        return socketsShown_;
    }
    void SetSocketsShown(bool shown) noexcept;

    bool AreBoneNamesShown() const noexcept {
        return boneNamesShown_;
    }
    void SetBoneNamesShown(bool shown) noexcept;

    // Start 전과 Release 뒤에는 처음 값이다.
    SkeletonViewSettings Options() const noexcept;
    // 사용자 설정에 쓸 수 있는지다.
    bool CanEditOptions() const noexcept;
    // 쓰지 못한 까닭은 SkeletonViewOptions가 알린다.
    void SetBoneDrawMode(BoneDrawMode mode) noexcept;
    void SetLocalAxesMode(LocalAxesMode mode) noexcept;
    void ToggleMultiColorBones() noexcept;

    BoneDrawSize& BoneSize() noexcept {
        return boneSize_;
    }

    // --- 미리보기가 묻는 것 ---

    // 클릭의 답을 섹션보다 먼저 받는다(MeshPreview::ElementPick). 섹션을 고르지 말아야 하면 참이다.
    bool OnPick(const EditorPreviewPick& pick) noexcept;
    // 고른 본과 소켓에 카메라를 맞춘다(MeshPreview::ElementFocus). 맞출 것이 없거나 칠하는 중이면
    // 거짓이다.
    bool Focus() noexcept;

    // --- 시험·self-test ---

    // 마지막으로 그린 자세다.
    const SkeletonPose& Pose() const noexcept {
        return pose_;
    }

    // 화면 글이다(Start 전에는 null).
    const SharedPtr<SkeletalMeshOverlay>& Overlay() const noexcept {
        return overlay_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const SkeletonGizmo& Gizmo() const noexcept {
        return gizmo_;
    }

    // gizmo의 안내 글이다(Start 전에는 null).
    const SharedPtr<EditorViewportGizmoGuideView>& Guide() const noexcept {
        return guide_;
    }

    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    bool BlocksPicking() const noexcept override;
    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    // 칠하는 동안에는 없다.
    EditorViewportGizmoModes* GizmoModes() noexcept override;

    // --- EditorViewportInteraction --- (왼쪽 누름은 칠하기 도구나 gizmo가 받는다)
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnOtherButtonDown(EditorViewportButton button) noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;
    void OnViewFocusLost() noexcept override;

private:
    // 클릭한 순간에 그려 둔 메시와 LOD다. 답은 몇 프레임 뒤에 온다.
    struct PendingClick {
        Optional<SkeletonPoseKey> mesh{};
    };

    bool IsPainting() const noexcept {
        return args_.paint != nullptr && args_.paint->BlocksPicking();
    }

    // 이름과 gizmo의 안내를 viewport에 겹쳐 놓는다.
    Result<void> MountOverlay() noexcept;
    void Redraw() noexcept;
    void OnModelChanged() noexcept;
    void OnSelectionChanged() noexcept;
    // 지금 자세를 읽는다. 읽지 못하면 비우고 Warning을 한 번 남긴다.
    void ReadPose() noexcept;
    // 아무것도 그리지 않는 프레임이다. 이름과 gizmo를 거둔다.
    void ClearView() noexcept;
    // 본과 소켓을 그리고 그리지 못한 것들(1 << SkeletalMeshLayer)을 skipped에 적는다.
    Result<void> DrawSkeleton(const SkeletonViewSettings& options, uint32& skipped,
                              SceneViewElements& out) noexcept;
    Result<void> DrawSockets(const SkeletonViewSettings& options, SceneViewElements& out) noexcept;
    // 화면에 쓸 이름을 다시 모은다.
    void UpdateNames(const EditorViewportProjection& projection, uint32& skipped) noexcept;
    Result<void> CollectNames(const EditorViewportProjection& projection, uint32& skipped) noexcept;
    // 그린 요소 id가 가리키는 본이나 소켓이다. 이름을 모르는 본이거나 없는 번호면 빈 값이다.
    Optional<SkeletonItemRef> ItemOf(uint32 element) const noexcept;
    // 화면에 있을 수 있는 본이나 소켓의 자리(World)다.
    Optional<Vec3d> PlaceOf(const SkeletonItemRef& ref) const noexcept;
    void WarnPick(ErrorCode error) const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    NamePool* names_ = nullptr;
    DelegateHandle modelChanged_{};
    DelegateHandle assetsRead_{};
    DelegateHandle selectionChanged_{};
    DelegateHandle previewChanged_{};
    DelegateHandle bonesChanged_{};
    BoneDrawSize boneSize_;
    SharedPtr<SkeletalMeshOverlay> overlay_;
    SkeletonGizmo gizmo_;
    SharedPtr<EditorViewportGizmoGuideView> guide_;
    // 지금 누름을 gizmo가 받았다. 끌기가 먼저 끝나도 뗄 때까지 gizmo의 것이다.
    bool gizmoHoldsLeft_ = false;
    bool socketsShown_ = false;
    bool boneNamesShown_ = false;

    SkeletonPose pose_;
    bool readFailed_ = false;
    // pose_의 관절마다 고른 것과 그리는 것이다.
    Array<bool> selected_;
    Array<bool> drawn_;
    Array<ViewportNameLabel> labels_;
    Optional<PendingClick> click_{};
};

} // namespace rocks::editor
