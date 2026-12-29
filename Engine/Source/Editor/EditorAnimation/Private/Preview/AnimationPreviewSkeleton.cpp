#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewSkeleton.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationPreview.h"
#include "AnimationSkeletonPreferences.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <SkeletonView/SkeletonPoseReading.h>
#include <SkeletonView/SkeletonViewOverlay.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace animation_preview_skeleton {

// viewport가 그리는 데 쓰는 설정이 같은지다.
bool AreSameDrawing(const SkeletonViewSettings& left, const SkeletonViewSettings& right) noexcept {
    return left.boneDrawMode == right.boneDrawMode && left.localAxesMode == right.localAxesMode &&
           left.multiColorBones == right.multiColorBones;
}

} // namespace animation_preview_skeleton

AnimationPreviewSkeleton::AnimationPreviewSkeleton(Allocator& allocator) noexcept
    : allocator_(allocator), selection_(allocator), sources_(allocator), model_(allocator),
      pose_(allocator), painter_(allocator) {
}

AnimationPreviewSkeleton::~AnimationPreviewSkeleton() noexcept {
    Release();
}

Result<void> AnimationPreviewSkeleton::Start(StartArgs&& args) noexcept {
    if (args_.preview != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.preview == nullptr || !args.preview->Viewport() || args.assets == nullptr ||
        args.history == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto overlay = SharedPtr<SkeletonViewOverlay>::TryMake(allocator_, allocator_, args.shaper);
    if (!overlay) {
        return Result<void>::Failure(overlay.Error());
    }

    overlay.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    if (auto made = overlay.Value()->Initialize(); !made) {
        return made;
    }

    auto heard = selection_.OnChanged().TryAddRaw(this, &AnimationPreviewSkeleton::Redraw);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    if (auto placed = args.preview->Viewport()->SetOverlay(SharedPtr<ui::Element>(overlay.Value()));
        !placed) {
        (void)selection_.OnChanged().Remove(heard.Value());
        return placed;
    }

    selectionChanged_ = heard.Value();
    args_ = Move(args);
    overlay_ = Move(overlay.Value());
    boneSize_.Start(
        {.packages = &args_.assets->Packages(),
         .history = args_.history,
         .onChanged = Delegate<void()>::CreateRaw(this, &AnimationPreviewSkeleton::Redraw)});
    args_.preview->Viewport()->SetTool(this);
    return Result<void>::Success();
}

void AnimationPreviewSkeleton::Release() noexcept {
    if (args_.preview == nullptr) {
        return;
    }

    args_.preview->Viewport()->SetTool(nullptr);
    (void)args_.preview->Viewport()->SetOverlay({});
    overlay_->ClearAll();
    extra_ = {};
    boneSize_.Release();
    (void)selection_.OnChanged().Remove(selectionChanged_);
    selection_.Clear();
    model_ = SkeletonModel(allocator_);
    sources_.Clear();
    hasSources_ = false;
    isReadPending_ = false;
    unreadRevision_ = {};
    mesh_ = {};
    pose_.Clear();
    painter_.Clear();
    args_ = {};
}

void AnimationPreviewSkeleton::Redraw() noexcept {
    args_.preview->Viewport()->View().RequestRedraw();
}

void AnimationPreviewSkeleton::SetExtra(Extra&& extra) noexcept {
    extra_ = Move(extra);
    if (args_.preview != nullptr) {
        Redraw();
    }
}

// --- 에셋 ---

AssetId AnimationPreviewSkeleton::ShownMesh() const noexcept {
    AssetId shown;
    if (args_.preview != nullptr && args_.preview->HasScene()) {
        (void)args_.preview->Scene()->GetWorld().With<SkeletalMeshComponent>(
            args_.preview->ShownCharacter(), [&shown](SkeletalMeshComponent& mesh) noexcept {
                shown = mesh.GetSkinnedAsset().asset;
            });
    }

    return shown;
}

bool AnimationPreviewSkeleton::NeedsUpdate() const noexcept {
    if (args_.preview == nullptr) {
        return false;
    }

    return NeedsRead() || boneSize_.IsLocked() != args_.preview->IsFollowing() ||
           !animation_preview_skeleton::AreSameDrawing(shownOptions_, Options());
}

bool AnimationPreviewSkeleton::NeedsRead() const noexcept {
    return isReadPending_ || !(ShownMesh() == mesh_) ||
           (hasSources_ && sources_.HaveChanged(args_.assets->Packages())) ||
           (unreadRevision_ && *unreadRevision_ != args_.assets->Revision());
}

void AnimationPreviewSkeleton::Update() noexcept {
    if (args_.preview == nullptr) {
        return;
    }

    boneSize_.SetLocked(args_.preview->IsFollowing());
    if (const SkeletonViewSettings options = Options();
        !animation_preview_skeleton::AreSameDrawing(shownOptions_, options)) {
        shownOptions_ = options;
        Redraw();
    }

    if (NeedsRead()) {
        ReadModel(ShownMesh());
    }
}

void AnimationPreviewSkeleton::ReadModel(AssetId mesh) noexcept {
    Reading next(allocator_);
    const Result<void> read = mesh.IsNull() ? Result<void>::Success() : ReadAssets(mesh, next);
    isReadPending_ = !read && read.Error() == ErrorCode::Busy;
    if (isReadPending_) {
        return;
    }

    const bool isNew = !(mesh == mesh_);
    // 여러 번 읽어 보아도 한 번만 남긴다.
    if (!read && (isNew || !unreadRevision_)) {
        Log::Warning(LogEditorAnimation,
                     "The sockets of the preview mesh {Mesh} could not be read ({Error})", mesh,
                     ErrorCodeName(read.Error()));
    }

    mesh_ = mesh;
    sources_ = Move(next.sources);
    hasSources_ = next.hasSources;
    unreadRevision_ = read ? Optional<uint64>() : Optional<uint64>(args_.assets->Revision());
    boneSize_.Follow(next.mesh, next.boneSize);
    if (!read) {
        next.model = SkeletonModel(allocator_);
    }

    if (isNew || !next.model.IsSame(model_)) {
        model_ = Move(next.model);
    }

    // 대상을 바꾸는 동안에는 메시가 잠시 없다. 읽은 모델이 없으면 고른 것을 그대로 둔다.
    if (read && !mesh.IsNull()) {
        selection_.KeepIn(model_);
    }

    // 본 크기만 바뀌었을 수도 있다.
    Redraw();
}

Result<void> AnimationPreviewSkeleton::ReadAssets(AssetId mesh, Reading& out) const noexcept {
    EditorPackageSet& packages = args_.assets->Packages();
    const auto object = OpenAssetObject(packages, mesh);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    if (auto added = out.sources.Add(packages, object.Value()); !added) {
        return added;
    }

    out.hasSources = true;
    ObjectRegistry& registry = packages.Registry();
    return ReadObject<SkeletalMesh>(
        registry, packages.Access(), object.Value(),
        [&packages, &registry, &out,
         object = object.Value()](const SkeletalMesh& value) noexcept -> Result<void> {
            out.mesh = object;
            out.boneSize = static_cast<double>(value.boneDrawSize);
            SkeletonModel::Input input{.meshBones = &value.bones,
                                       .meshSockets = value.sockets.View(),
                                       .names = registry.Names()};
            const ObjectHandle skeleton = value.skeleton.Handle();
            if (skeleton.IsNull()) {
                return out.model.Build(input);
            }

            if (auto added = out.sources.Add(packages, skeleton); !added) {
                return added;
            }

            return ReadObject<Skeleton>(registry, packages.Access(), skeleton,
                                        [&input, &out](const Skeleton& bones) noexcept {
                                            input.skeleton = &bones;
                                            return out.model.Build(input);
                                        });
        });
}

// --- 보기 값 ---

void AnimationPreviewSkeleton::SetSocketsShown(bool shown) noexcept {
    if (areSocketsShown_ != shown && args_.preview != nullptr) {
        areSocketsShown_ = shown;
        Redraw();
    }
}

void AnimationPreviewSkeleton::SetBoneNamesShown(bool shown) noexcept {
    if (areNamesShown_ != shown && args_.preview != nullptr) {
        areNamesShown_ = shown;
        Redraw();
    }
}

SkeletonViewSettings AnimationPreviewSkeleton::Options() const noexcept {
    return args_.preferences != nullptr ? args_.preferences->Options() : SkeletonViewSettings{};
}

void AnimationPreviewSkeleton::SetBoneDrawMode(BoneDrawMode mode) noexcept {
    if (args_.preferences != nullptr) {
        WarnOption(args_.preferences->SetBoneDrawMode(mode));
    }
}

void AnimationPreviewSkeleton::SetLocalAxesMode(LocalAxesMode mode) noexcept {
    if (args_.preferences != nullptr) {
        WarnOption(args_.preferences->SetLocalAxesMode(mode));
    }
}

void AnimationPreviewSkeleton::ToggleMultiColorBones() noexcept {
    if (args_.preferences != nullptr) {
        WarnOption(args_.preferences->SetMultiColorBones(!Options().multiColorBones));
    }
}

void AnimationPreviewSkeleton::WarnOption(const Result<void>& saved) noexcept {
    // 바뀐 값은 다음 Update가 보고 다시 그린다.
    if (!saved) {
        Log::Warning(LogEditorAnimation, "The skeleton view option could not be saved ({Error})",
                     ErrorCodeName(saved.Error()));
    }
}

// --- 그리기 ---

void AnimationPreviewSkeleton::ReadPose() noexcept {
    Result<void> read = Result<void>::Failure(ErrorCode::NotReady);
    if (args_.preview->HasScene()) {
        read = args_.preview->Scene()->GetWorld().With<SkeletalMeshComponent>(
            args_.preview->ShownCharacter(),
            [this](SkeletalMeshComponent& mesh) noexcept { return ReadPoseOf(mesh); });
    }

    if (read) {
        isPoseFailed_ = false;
        return;
    }

    pose_.Clear();
    // 로드하기 전이거나 감춘 캐릭터다.
    if (read.Error() == ErrorCode::NotReady) {
        return;
    }

    if (!isPoseFailed_) {
        Log::Warning(LogEditorAnimation,
                     "The bones of the previewed character could not be read ({Error})",
                     ErrorCodeName(read.Error()));
    }

    isPoseFailed_ = true;
}

Result<void> AnimationPreviewSkeleton::ReadPoseOf(const SkeletalMeshComponent& mesh) noexcept {
    NamePool* const names = args_.assets->Packages().Registry().Names();
    if (mesh.LoadedSkinnedMesh() == nullptr || !mesh.IsVisible() || names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = ReadSkeletonPose(mesh, *names, pose_);
    if (read) {
        pose_.Place(mesh.WorldTransformOrComponents());
    }

    return read;
}

Result<void> AnimationPreviewSkeleton::DrawElements(const render::ViewDesc& view,
                                                    SceneViewElements& out) noexcept {
    (void)view;
    if (args_.preview == nullptr) {
        return Result<void>::Success();
    }

    ReadPose();
    const EditorViewportView& shown = args_.preview->Viewport()->View();
    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(shown.Navigation().Camera(), shown.PixelSize());
    if (!pose_.Key().HasValue() || !projection.HasValue()) {
        overlay_->ClearAll();
        return Result<void>::Success();
    }

    const SkeletonViewSettings options = Options();
    const SkeletonViewFrame frame{.pose = pose_,
                                  .model = model_,
                                  .selection = selection_,
                                  .options = options,
                                  .boneSize = boneSize_.Value(),
                                  .areSocketsShown = areSocketsShown_,
                                  .areNamesShown = areNamesShown_};
    const auto skipped = Draw(frame, out);
    if (!skipped) {
        overlay_->ClearAll();
        return Result<void>::Failure(skipped.Error());
    }

    overlay_->SetSkipped(skipped.Value() | ShowNames(frame, projection.Value()));
    return Result<void>::Success();
}

Result<uint32> AnimationPreviewSkeleton::Draw(const SkeletonViewFrame& frame,
                                              SceneViewElements& out) noexcept {
    auto skipped = painter_.Draw(frame, out);
    if (!skipped || !extra_.IsBound()) {
        return skipped;
    }

    const Result<void> drawn = extra_.Execute(pose_, painter_.LinesLeft(), out);
    return drawn ? Move(skipped) : Result<uint32>::Failure(drawn.Error());
}

uint32 AnimationPreviewSkeleton::ShowNames(const SkeletonViewFrame& frame,
                                           const EditorViewportProjection& projection) noexcept {
    NamePool* const names = args_.assets->Packages().Registry().Names();
    if (names == nullptr) {
        return 0;
    }

    const auto skipped = painter_.CollectNames(frame, projection);
    if (!skipped) {
        Log::Warning(LogEditorAnimation, "The names in the preview could not be shown ({Error})",
                     ErrorCodeName(skipped.Error()));
    }

    overlay_->SetNames(painter_.Names(), *names, args_.preview->Viewport()->View().DpiScale());
    return skipped ? skipped.Value() : 0;
}

// --- 입력 ---

bool AnimationPreviewSkeleton::OnPress(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
    return false;
}

void AnimationPreviewSkeleton::OnDrag(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
}

void AnimationPreviewSkeleton::OnRelease(const EditorViewportPointer& pointer) noexcept {
    (void)pointer;
}

void AnimationPreviewSkeleton::OnPressLost() noexcept {
}

void AnimationPreviewSkeleton::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    (void)pointer;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
