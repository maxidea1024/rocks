#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigWindow.h"

#include "../AssetObject.h"
#include "../Graph/AnimationGraphAssetMatch.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "IkRigActions.h"
#include "IkRigDetails.h"
#include "IkRigTransformRows.h"
#include "Preview/IkRigPreview.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// IK Rig 창의 미리 보기 연결이다(Docs/Design/IkRig 6.8·6.10절): Viewport, Asset Browser, Preview
// Scene Settings 탭.
namespace rocks::editor {

namespace ik_rig_window_preview {

// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float FailureSeconds = 5.0f;

} // namespace ik_rig_window_preview

Result<void> IkRigWindow::BuildPreview(const IkRigWindowArgs& args) noexcept {
    auto made = SharedPtr<IkRigPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetDetailsArgs& details = args.editor->details;
    const auto asset = AssetOfObject(details.assets->Packages(), details.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    preview_ = Move(made.Value());
    details_->Transforms()->SetReadBone(IkRigTransformRows::ReadBone::CreateLambda(
        [weak = WeakPtr<IkRigPreview>(preview_)](Name bone) noexcept {
            const SharedPtr<IkRigPreview> preview = weak.Lock();
            return preview ? preview->ReadBone(bone) : Optional<Transform>();
        }));
    return preview_->Build({.editor = args.editor,
                            .viewports = args.viewports,
                            .skeletons = args.skeletons,
                            .state = &state_,
                            .goals = &goalDrag_,
                            .actions = actions_.Get(),
                            .asset = asset.Value(),
                            .notify = Delegate<void(Text&&, Text&&)>::CreateLambda(
                                [this](Text&& text, Text&& detail) noexcept {
                                    if (window_ == nullptr) {
                                        return;
                                    }

                                    ui::NotificationInfo info(allocator_);
                                    info.text = Move(text);
                                    info.subText = Move(detail);
                                    info.expireDuration = ik_rig_window_preview::FailureSeconds;
                                    info.defaultState = ui::NotificationCompletionState::Fail;
                                    window_->Notify(Move(info), false);
                                })});
}

Result<void> IkRigWindow::BuildAnimations(const IkRigWindowArgs& args) noexcept {
    ShellAssetBrowsing* const browsing = args.editor->details.browsing;
    if (browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TypeId types[] = {ObjectTypeIdOf<AnimationClip>(), ObjectTypeIdOf<AnimationBlend>(),
                            ObjectTypeIdOf<AnimationComposition>()};
    listedIndex_ = assets_->Revision();
    listedSkeleton_ = preview_->Skeleton();
    // 탭의 내용은 창보다 오래 남을 수 있다.
    const SharedPtr<IkRigWindow> self = SharedFromThis();
    auto made = browsing->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateWeakLambda(
             self, [this](AssetId asset) noexcept { return ShowsAnimation(asset); }),
         .view = AssetPickerViewMode::List,
         .focusSearch = false,
         .allowDragging = true,
         .refresh = &refreshAnimations_,
         .onConfirmed = AssetPickerCallback::CreateWeakLambda(
             self, [this](Span<const AssetId> chosen) noexcept {
                 if (!isReleased_ && !chosen.IsEmpty()) {
                     (void)preview_->PlayAsset(chosen[0]);
                 }
             })});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    animations_ = Move(made.Value());
    return Result<void>::Success();
}

bool IkRigWindow::ShowsAnimation(AssetId animation) const noexcept {
    // 메시가 없으면 재생할 것도 없다(UE SIKRigAssetBrowser::OnShouldFilterAsset).
    return !isReleased_ && !listedSkeleton_.IsNull() &&
           UsesAnimationSkeleton(assets_->Packages(), animation, listedSkeleton_);
}

Result<void> IkRigWindow::BuildPreviewScene(const IkRigWindowArgs& args,
                                            ui::DockManager& area) noexcept {
    auto scene = AddAnimationPreviewSceneTab(allocator_, area, IkRigPreviewSceneTab, *args.editor,
                                             args.viewports, preview_->Panel());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    return previewScene_ ? area.Dock(IkRigPreviewSceneTab, IkRigDetailsTab, ui::DockSide::Center)
                         : Result<void>::Success();
}

void IkRigWindow::ConnectPreviewScene() noexcept {
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Preview()->Viewport(), docks_, IkRigPreviewSceneTab);
    }
}

void IkRigWindow::UpdatePreview() noexcept {
    preview_->Update();
    const AssetId skeleton = preview_->Skeleton();
    // 가려진 목록은 보일 때 거른다.
    if (docks_->IsActiveInGroup(IkRigAssetBrowserTab) &&
        (assets_->Revision() != listedIndex_ || skeleton != listedSkeleton_)) {
        listedIndex_ = assets_->Revision();
        listedSkeleton_ = skeleton;
        refreshAnimations_.ExecuteIfBound();
    }
}

void IkRigWindow::ReleasePreview() noexcept {
    refreshAnimations_.Unbind();
    animations_.Reset();
    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
