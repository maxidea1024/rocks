#pragma once

#include "../Clothing/Paint/ClothValueTool.h"
#include "BoneDrawSize.h"
#include "SkeletalMeshOverlay.h"
#include "SkeletonBonePose.h"
#include "SkeletonCommands.h"
#include "SkeletonEditing.h"
#include "SkeletonGizmo.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorPreviewViewportTool.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonPoseSource.h>
#include <SkeletonView/SkeletonViewControl.h>
#include <SkeletonView/SkeletonViewPainter.h>
#include <SkeletonView/SkeletonViewPicker.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::ui {

class Element;
class Overlay;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class MeshEditorExtensions;
class MeshPreviewState;
class SkeletonState;
class SkeletonViewOptions;
struct EditorPreviewPick;
struct SkeletonViewSettings;

// 스킨 메시 viewport의 도구다(Docs/Design/MeshEditor 17.5절 — UE FAnimationViewportClient,
// FSkeletonSelectionEditMode): 본과 소켓을 그리고, 클릭과 사각형으로 고르고, 고른 것에 카메라를
// 맞추고, 이름을 쓰고, 고른 소켓과 본을 gizmo로 옮긴다(17.8절 4, 17.13절 5). 천 칠하기 도구를 안에
// 품는다. 칠하는 동안에는 그리기와 입력이 모두 칠하기 도구의 것이다. 칠하지 않을 때는 창에 붙은
// 확장의 도구가 입력을 본보다 먼저 받는다(Docs/Design/MeshModeling 4.1절). 스킨 메시 창이 하나를
// 갖는다. UI 스레드 전용이다.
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
class SkeletalMeshViewTool final : public EditorPreviewViewportTool, public SkeletonViewControl {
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
        // 선택 — 창에 붙은 확장들이다.
        const MeshEditorExtensions* extensions = nullptr;
    };

    explicit SkeletalMeshViewTool(Allocator& allocator) noexcept;
    ~SkeletalMeshViewTool() noexcept override;

    // viewport의 도구가 되고 화면 글을 얹는다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 할당·듣기의 실패(아무것도 걸리지 않는다).
    Result<void> Start(StartArgs&& args) noexcept;
    // viewport에서 빠지고 빌린 것을 모두 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // viewport 위에 놓을 확장의 화면이다. 본 이름과 gizmo 안내 위에 있고 입력을 받는다. null이면
    // 뺀다. 하나만 놓고, 앞의 것은 빠진다. 오류: Start 전 NotReady, 할당 실패(앞의 것도 빠진다).
    Result<void> SetExtensionOverlay(const SharedPtr<ui::Element>& overlay) noexcept;

    // --- SkeletonViewControl --- (Start 전과 Release 뒤에는 Options가 처음 값이다)

    bool AreSocketsShown() const noexcept override {
        return socketsShown_;
    }
    void SetSocketsShown(bool shown) noexcept override;

    bool AreBoneNamesShown() const noexcept override {
        return boneNamesShown_;
    }
    void SetBoneNamesShown(bool shown) noexcept override;

    SkeletonViewSettings Options() const noexcept override;
    bool CanEditOptions() const noexcept override;
    void SetBoneDrawMode(BoneDrawMode mode) noexcept override;
    void SetLocalAxesMode(LocalAxesMode mode) noexcept override;
    void ToggleMultiColorBones() noexcept override;

    BoneDrawSize& BoneSize() noexcept override {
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

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override {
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
    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnWheel(const EditorViewportPointer& pointer, float notches) noexcept override;
    Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept override;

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
    bool IsPainting() const noexcept {
        return args_.paint != nullptr && args_.paint->BlocksPicking();
    }

    // 지금 입력을 받을 확장의 도구다(없거나 칠하는 중이면 null).
    EditorPreviewViewportTool* Extension() const noexcept;
    // 확장의 도구가 켜져 있어 본을 고르거나 옮기지 않는지다.
    bool ExtensionBlocks() const noexcept;

    // 이름과 gizmo의 안내를 viewport에 겹쳐 놓는다.
    Result<void> MountOverlay() noexcept;
    void Redraw() noexcept;
    void OnModelChanged() noexcept;
    void OnSelectionChanged() noexcept;
    // 지금 자세를 읽는다. 읽지 못하면 비우고 Warning을 한 번 남긴다.
    void ReadPose() noexcept;
    // 아무것도 그리지 않는 프레임이다. 이름과 gizmo를 거둔다.
    void ClearView() noexcept;
    // 지금 자세로 그릴 뼈대다. options는 돌려준 값보다 오래 산다.
    SkeletonViewFrame FrameOf(const SkeletonViewSettings& options) const noexcept;
    // 복제해 옮기는 동안 원래 소켓을 제자리에 그린다.
    Result<void> DrawDuplicated(SceneViewElements& out) noexcept;
    // 화면에 쓸 이름을 다시 모으고, 너무 많아 쓰지 않은 것을 돌려준다.
    uint32 UpdateNames(const SkeletonViewFrame& frame,
                       const EditorViewportProjection& projection) noexcept;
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
    // 화면 글과 확장의 화면을 겹친 것이다.
    SharedPtr<ui::Overlay> layers_;
    SharedPtr<ui::Element> extensionOverlay_;
    // 지금 누름을 gizmo가 받았다. 끌기가 먼저 끝나도 뗄 때까지 gizmo의 것이다.
    bool gizmoHoldsLeft_ = false;
    // 지금 누름을 받은 확장의 도구다. 그동안 확장이 빠졌을 수 있어 Extension()과 같을 때만 부른다.
    const EditorPreviewViewportTool* pressed_ = nullptr;
    bool socketsShown_ = false;
    bool boneNamesShown_ = false;

    SkeletonPose pose_;
    bool readFailed_ = false;
    SkeletonViewPainter painter_;
    SkeletonViewPicker picker_;
};

} // namespace rocks::editor
