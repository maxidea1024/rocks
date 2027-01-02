#pragma once

#include "../AssetSources.h"
#include "AnimationBoneDrawSize.h"
#include "AnimationSkeletonStatus.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorViewport/EditorPreviewViewportTool.h>
#include <Object/AssetId.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonTreeSource.h>
#include <SkeletonView/SkeletonViewControl.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewPainter.h>
#include <SkeletonView/SkeletonViewPicker.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks {

class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::ui {

class Overlay;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreview;
class AnimationPreviewLayer;
class AnimationSkeletonPreferences;
class EditorAssetSession;
class EditorViewportProjection;
class SkeletonViewOverlay;
class TransactionHistory;
struct EditorPreviewPick;

// 애니메이션 미리 보기의 뼈대, 소켓, 이름이다(Docs/Design/AnimationGraph 23.8.1–23.8.2절).
// viewport의 도구지만 누름과 키는 얹은 층(SetLayer)에만 넘긴다. 클릭과 사각형으로 본과 소켓을
// 고르고, Skeleton Tree 탭도 이것을 읽는다. 그릴 때마다 화면에 보이는 캐릭터의 자세를 읽으므로 다른
// 캐릭터를 따라 하는 동안에는 그 캐릭터의 뼈대다. 소켓과 본 크기는 저장하지 않은 편집도 보이게 연
// 에셋에서 읽는다. AnimationPreviewPanel이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예(패널):
//   (void)skeleton_.Start({.preview = preview_.Get(), .assets = assets_,
//                          .history = &document_->History(), .preferences = preferences,
//                          .shaper = shaper});
//   if (skeleton_.NeedsUpdate()) { skeleton_.Update(); }   // 프레임마다, 장면을 그리기 전에
//   skeleton_.Release();                                   // 미리 보기를 놓기 전에
class AnimationPreviewSkeleton final : public EditorPreviewViewportTool,
                                       public SkeletonViewControl,
                                       public SkeletonTreeSource {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        AnimationPreview* preview = nullptr;
        EditorAssetSession* assets = nullptr;
        // 본 크기를 고친 기록이 가는 곳이다.
        TransactionHistory* history = nullptr;
        // 없으면 처음 값만 보이고 고칠 수 없다.
        AnimationSkeletonPreferences* preferences = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    // 뼈대와 소켓 다음에 더 그리는 함수다. pose는 World 자리의 지금 자세고, lines까지 선을 더할 수
    // 있다. 오류를 주면 그 프레임의 뼈대도 빠진다.
    using Extra =
        Delegate<Result<void>(const SkeletonPose& pose, usize lines, SceneViewElements& out)>;

    explicit AnimationPreviewSkeleton(Allocator& allocator) noexcept;
    ~AnimationPreviewSkeleton() noexcept override;

    // viewport의 도구가 되고 이름을 얹는다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 할당 실패. 실패하면 아무것도 걸리지 않는다.
    Result<void> Start(StartArgs&& args) noexcept;
    // viewport에서 빠지고 빌린 것을 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 보이는 메시, 그 메시와 스켈레톤의 편집, 다른 창이 바꾼 설정을 따라간다. 놓은 뒤면 무동작이다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 비우면 더 그리지 않는다. 부르는 대상이 부서지기 전에 비운다. 놓으면 함께 비운다.
    void SetExtra(Extra&& extra) noexcept;

    // 창이 얹는 도구다. null이면 뗀다. 층이 부서지기 전에 떼고, 놓으면 함께 뗀다. 더 그리는 함수는
    // 쓴 선의 수를 알리지 않으므로 SetExtra와 함께 쓰지 않는다. 오류: Start 전 NotReady, 할당
    // 실패(아무 층도 걸리지 않는다).
    Result<void> SetLayer(AnimationPreviewLayer* layer) noexcept;

    // 화면에 보이는 캐릭터의 메시다. 없거나 놓은 뒤면 빈 id다.
    AssetId ShownMesh() const noexcept;

    // 보일 뼈대가 있는지다. 바뀌면 OnModelChanged로 알린다.
    AnimationSkeletonStatus Status() const noexcept;

    // 고른 본과 소켓에 카메라를 맞춘다. 고른 것이 없거나 지금 자세에 없으면 캐릭터를 맞춘다. 놓은
    // 뒤면 무동작이다.
    void FrameSelected() noexcept;

    // --- SkeletonTreeSource ---
    // 메시를 읽지 못했으면 비어 있다.
    const SkeletonModel& Model() const noexcept override {
        return model_;
    }

    SkeletonSelection& Selection() noexcept override {
        return selection_;
    }

    SkeletonSocketFilter SocketFilter() const noexcept override {
        return socketFilter_;
    }
    void SetSocketFilter(SkeletonSocketFilter filter) noexcept override;
    void ToggleOption(SkeletonViewFlag flag) noexcept override;

    uint64 ItemsRevision() const noexcept override {
        return itemsRevision_;
    }

    MulticastDelegate<void()>& OnModelChanged() noexcept override {
        return modelChanged_;
    }

    // --- SkeletonViewControl ---
    bool AreSocketsShown() const noexcept override {
        return areSocketsShown_;
    }
    void SetSocketsShown(bool shown) noexcept override;

    bool AreBoneNamesShown() const noexcept override {
        return areNamesShown_;
    }
    void SetBoneNamesShown(bool shown) noexcept override;

    SkeletonViewSettings Options() const noexcept override;

    bool CanEditOptions() const noexcept override {
        return args_.preferences != nullptr;
    }
    void SetBoneDrawMode(BoneDrawMode mode) noexcept override;
    void SetLocalAxesMode(LocalAxesMode mode) noexcept override;
    void ToggleMultiColorBones() noexcept override;

    AnimationBoneDrawSize& BoneSize() noexcept override {
        return boneSize_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override {
        return args_.shaper;
    }

    // --- 시험 ---

    // 마지막으로 그린 자세다. 자리는 World다.
    const SkeletonPose& Pose() const noexcept {
        return pose_;
    }

    // 화면의 이름이다. Start 전에는 null이다.
    const SharedPtr<SkeletonViewOverlay>& Overlay() const noexcept {
        return overlay_;
    }

    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;

    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    EditorViewportGizmoModes* GizmoModes() noexcept override;

    // --- EditorViewportInteraction --- (층이 없으면 누름과 끌기는 카메라의 것이다)
    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnOtherButtonDown(EditorViewportButton button) noexcept override;
    bool OnWheel(const EditorViewportPointer& pointer, float notches) noexcept override;
    Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept override;
    Optional<EditorViewportGizmoMode> GizmoMode() const noexcept override;
    void OnViewFocusLost() noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;

private:
    // 에셋에서 한 번에 읽은 것이다.
    struct Reading {
        explicit Reading(Allocator& allocator) noexcept : sources(allocator), model(allocator) {
        }

        AssetSources sources;
        SkeletonModel model;
        // 본 크기를 가진 메시다.
        ObjectHandle mesh{};
        double boneSize = BoneDrawSizeDefault;
        bool hasSources = false;
    };

    // 이름을 viewport에 얹는다. 층의 요소는 그 위에 온다.
    Result<void> MountOverlay() noexcept;
    // 다음에 보일 메시다. 다른 캐릭터를 따라가기 시작했거나 Viewport 탭이 가려진 동안에는 새 메시를
    // 아직 모르므로 앞의 것이다.
    AssetId NextMesh() const noexcept;
    // 화면에 보이는 메시와 LOD다. 로드하기 전이면 빈 값이다.
    Optional<SkeletonPoseKey> ShownLod() const noexcept;
    bool NeedsLodBones() const noexcept;
    // 그 LOD가 자세를 구하는 본과 가중치가 있는 본을 모델에 넣는다.
    void ReadLodBones() noexcept;
    void NotifyItems() noexcept;
    // 메시나 에셋이 바뀌어 다시 읽을 때인지다.
    bool NeedsRead() const noexcept;
    // 그 메시와 스켈레톤을 읽는다. 읽지 못하면 모델을 비우고 Warning을 남긴다. 고른 것은 다음에
    // 읽은 모델에 맞춘다. 에셋이 바쁘면 아무것도 바꾸지 않고 다음 프레임에 다시 읽는다.
    void ReadModel(AssetId mesh) noexcept;
    Result<void> ReadAssets(AssetId mesh, Reading& out) const noexcept;
    // 지금 자세를 World 자리로 읽는다. 보이는 캐릭터가 없으면 비운다.
    void ReadPose() noexcept;
    Result<void> ReadPoseOf(const SkeletalMeshComponent& mesh) noexcept;
    // 지금 자세로 그릴 뼈대다. options는 돌려준 값보다 오래 산다.
    SkeletonViewFrame FrameOf(const SkeletonViewSettings& options) const noexcept;
    // 그릴 뼈대가 없는 프레임이다.
    void HideAll() noexcept;
    // 그리고, 너무 많아 그리지 않은 것을 돌려준다.
    Result<uint32> Draw(const SkeletonViewFrame& frame, const EditorViewportProjection& projection,
                        SceneViewElements& out) noexcept;
    uint32 ShowNames(const SkeletonViewFrame& frame,
                     const EditorViewportProjection& projection) noexcept;
    void Redraw() noexcept;
    void HandlePick(const EditorPreviewPick& pick) noexcept;
    // 고른 것에 카메라를 맞춘다. 맞출 것이 없으면 거짓이다.
    bool FocusSelected() noexcept;
    void WarnPick(ErrorCode error) const noexcept;
    void WarnOption(const Result<void>& saved) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    Extra extra_;
    AnimationPreviewLayer* layer_ = nullptr;
    SharedPtr<ui::Element> layerOverlay_;
    SharedPtr<ui::Overlay> overlays_;
    SharedPtr<SkeletonViewOverlay> overlay_;
    AnimationBoneDrawSize boneSize_;
    SkeletonSelection selection_;
    DelegateHandle selectionChanged_{};

    SkeletonViewPicker picker_;
    MulticastDelegate<void()> modelChanged_;
    uint64 itemsRevision_ = 0;
    SkeletonSocketFilter socketFilter_ = SkeletonSocketFilter::Active;

    // 읽은 메시와 그때의 표지다.
    AssetId mesh_{};
    AssetSources sources_;
    SkeletonModel model_;
    bool hasSources_ = false;
    // 에셋이 바빠 읽지 못했다.
    bool isReadPending_ = false;
    // 읽지 못했을 때의 색인 번호다. 바뀌면 다시 읽어 본다.
    Optional<uint64> unreadRevision_;
    // 본을 읽은 LOD와 그 본들이다. 에셋을 다시 읽으면 새 모델에도 넣는다.
    Optional<SkeletonPoseKey> lod_;
    Array<Name> requiredBones_;
    Array<Name> weightedBones_;
    bool hasLodBones_ = false;

    SkeletonPose pose_;
    SkeletonViewPainter painter_;
    // 다른 창이 바꾼 설정을 알아보는 데 쓴다.
    SkeletonViewSettings shownOptions_{};
    bool areSocketsShown_ = false;
    bool areNamesShown_ = false;
    bool isPoseFailed_ = false;
};

} // namespace rocks::editor
