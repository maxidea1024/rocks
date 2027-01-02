#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewSkeleton.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationPreview.h"
#include "AnimationPreviewLayer.h"
#include "AnimationSkeletonPreferences.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Shapes.h>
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
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewOverlay.h>
#include <SkeletonView/SkeletonViewPick.h>
#include <SkeletonView/SkinnedBoneNames.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace animation_preview_skeleton {

using PickHandler = EditorPreviewViewport::PickHandler;
using FocusHandler = EditorPreviewViewport::FocusHandler;

// Skeleton Tree 탭이 쓰는 설정이 같은지다.
bool AreSameItems(const SkeletonViewSettings& left, const SkeletonViewSettings& right) noexcept {
    return left.flattenWhenFiltering == right.flattenWhenFiltering &&
           left.hideParentsWhenFiltering == right.hideParentsWhenFiltering &&
           left.showBoneIndex == right.showBoneIndex;
}

// viewport가 그리는 데 쓰는 설정이 같은지다.
bool AreSameDrawing(const SkeletonViewSettings& left, const SkeletonViewSettings& right) noexcept {
    return left.boneDrawMode == right.boneDrawMode && left.localAxesMode == right.localAxesMode &&
           left.multiColorBones == right.multiColorBones;
}

} // namespace animation_preview_skeleton

AnimationPreviewSkeleton::AnimationPreviewSkeleton(Allocator& allocator) noexcept
    : allocator_(allocator), selection_(allocator), modelChanged_(allocator), sources_(allocator),
      model_(allocator), requiredBones_(allocator), weightedBones_(allocator), pose_(allocator),
      painter_(allocator) {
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

    selectionChanged_ = heard.Value();
    args_ = Move(args);
    overlay_ = Move(overlay.Value());
    if (auto placed = MountOverlay(); !placed) {
        (void)selection_.OnChanged().Remove(selectionChanged_);
        args_ = {};
        overlay_.Reset();
        return placed;
    }

    boneSize_.Start(
        {.packages = &args_.assets->Packages(),
         .history = args_.history,
         .onChanged = Delegate<void()>::CreateRaw(this, &AnimationPreviewSkeleton::Redraw)});
    shownOptions_ = Options();
    EditorPreviewViewport& viewport = *args_.preview->Viewport();
    viewport.SetTool(this);
    viewport.SetOnPick(animation_preview_skeleton::PickHandler::CreateRaw(
        this, &AnimationPreviewSkeleton::HandlePick));
    viewport.SetOnFocus(animation_preview_skeleton::FocusHandler::CreateRaw(
        this, &AnimationPreviewSkeleton::FocusSelected));
    return Result<void>::Success();
}

Result<void> AnimationPreviewSkeleton::MountOverlay() noexcept {
    auto stack = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    stack.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> added = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(overlay_), 0);
    added = added ? args_.preview->Viewport()->SetOverlay(SharedPtr<ui::Element>(stack.Value()))
                  : Move(added);
    if (added) {
        overlays_ = Move(stack.Value());
    }

    return added;
}

Result<void> AnimationPreviewSkeleton::SetLayer(AnimationPreviewLayer* layer) noexcept {
    if (args_.preview == nullptr) {
        return layer == nullptr ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::NotReady);
    }

    layer_ = nullptr;
    if (layerOverlay_) {
        (void)overlays_->RemoveChild(*layerOverlay_);
        layerOverlay_.Reset();
    }

    // 앞 층이 기다리던 답이다.
    picker_.Forget();
    Redraw();
    const SharedPtr<ui::Element> element =
        layer != nullptr ? layer->Overlay() : SharedPtr<ui::Element>();
    if (element) {
        if (auto added = overlays_->TryAddSlot(element, 1); !added) {
            return added;
        }
    }

    layerOverlay_ = element;
    layer_ = layer;
    return Result<void>::Success();
}

void AnimationPreviewSkeleton::Release() noexcept {
    if (args_.preview == nullptr) {
        return;
    }

    (void)SetLayer(nullptr);

    EditorPreviewViewport& viewport = *args_.preview->Viewport();
    viewport.SetOnPick({});
    viewport.SetOnFocus({});
    viewport.SetTool(nullptr);
    (void)viewport.SetOverlay({});
    overlays_.Reset();
    overlay_->ClearAll();
    extra_ = {};
    boneSize_.Release();
    (void)selection_.OnChanged().Remove(selectionChanged_);
    selection_.Clear();
    picker_.Forget();
    model_ = SkeletonModel(allocator_);
    ++itemsRevision_;
    lod_ = {};
    hasLodBones_ = false;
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
            // 자세를 고쳐 보이는 캐릭터는 메시를 로드하는 동안 비어 있다.
            args_.preview->IsEditingPose() ? args_.preview->Character()
                                           : args_.preview->ShownCharacter(),
            [&shown](SkeletalMeshComponent& mesh) noexcept {
                shown = mesh.GetSkinnedAsset().asset;
            });
    }

    return shown;
}

AssetId AnimationPreviewSkeleton::NextMesh() const noexcept {
    const AssetId shown = ShownMesh();
    return shown.IsNull() && args_.preview->IsFollowing() ? mesh_ : shown;
}

AnimationSkeletonStatus AnimationPreviewSkeleton::Status() const noexcept {
    if (mesh_.IsNull()) {
        return AnimationSkeletonStatus::NoMesh;
    }

    return unreadRevision_ ? AnimationSkeletonStatus::Unreadable : AnimationSkeletonStatus::Ready;
}

bool AnimationPreviewSkeleton::NeedsUpdate() const noexcept {
    using namespace animation_preview_skeleton;
    if (args_.preview == nullptr) {
        return false;
    }

    const SkeletonViewSettings options = Options();
    return NeedsRead() || NeedsLodBones() || boneSize_.IsLocked() != args_.preview->IsFollowing() ||
           !AreSameDrawing(shownOptions_, options) || !AreSameItems(shownOptions_, options);
}

bool AnimationPreviewSkeleton::NeedsRead() const noexcept {
    return isReadPending_ || !(NextMesh() == mesh_) ||
           (hasSources_ && sources_.HaveChanged(args_.assets->Packages())) ||
           (unreadRevision_ && *unreadRevision_ != args_.assets->Revision());
}

void AnimationPreviewSkeleton::Update() noexcept {
    if (args_.preview == nullptr) {
        return;
    }

    using namespace animation_preview_skeleton;
    boneSize_.SetLocked(args_.preview->IsFollowing());
    const SkeletonViewSettings options = Options();
    const bool isDrawingChanged = !AreSameDrawing(shownOptions_, options);
    const bool areItemsChanged = !AreSameItems(shownOptions_, options);
    shownOptions_ = options;
    if (isDrawingChanged) {
        Redraw();
    }

    if (NeedsRead()) {
        ReadModel(NextMesh());
    }

    if (NeedsLodBones()) {
        ReadLodBones();
    }

    // 다른 창이나 Editor Preferences가 바꾼 것이다.
    if (areItemsChanged) {
        NotifyItems();
    }
}

void AnimationPreviewSkeleton::NotifyItems() noexcept {
    ++itemsRevision_;
    modelChanged_.Broadcast();
}

void AnimationPreviewSkeleton::ReadModel(AssetId mesh) noexcept {
    Reading next(allocator_);
    const Result<void> read = mesh.IsNull() ? Result<void>::Success() : ReadAssets(mesh, next);
    isReadPending_ = !read && read.Error() == ErrorCode::Busy;
    if (isReadPending_) {
        return;
    }

    const AnimationSkeletonStatus before = Status();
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
    if (isNew) {
        lod_ = {};
        hasLodBones_ = false;
    }

    if (!read) {
        next.model = SkeletonModel(allocator_);
    } else if (hasLodBones_) {
        next.model.SetLodBones(requiredBones_.View(), weightedBones_.View());
    }

    const bool isChanged = isNew || !next.model.IsSame(model_);
    if (isChanged) {
        if (isNew || !next.model.HasSameItems(model_)) {
            ++itemsRevision_;
        }

        // 그린 소켓의 번호가 다른 것을 가리킬 수 있다.
        picker_.Forget();
        model_ = Move(next.model);
    }

    // 대상을 바꾸는 동안에는 메시가 잠시 없다. 읽은 모델이 없으면 고른 것을 그대로 둔다.
    if (read && !mesh.IsNull()) {
        selection_.KeepIn(model_);
    }

    if (isChanged || Status() != before) {
        modelChanged_.Broadcast();
    }

    // 본 크기만 바뀌었을 수도 있다.
    Redraw();
}

Optional<SkeletonPoseKey> AnimationPreviewSkeleton::ShownLod() const noexcept {
    Optional<SkeletonPoseKey> shown;
    if (args_.preview->HasScene()) {
        (void)args_.preview->Scene()->GetWorld().With<SkeletalMeshComponent>(
            args_.preview->ShownCharacter(), [&shown](SkeletalMeshComponent& mesh) noexcept {
                const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
                const int32 lod = mesh.RenderLod();
                if (shared != nullptr && lod >= 0 &&
                    static_cast<usize>(lod) < shared->lods.Size()) {
                    shown = SkeletonPoseKey{.generation = shared->generation,
                                            .lod = static_cast<uint32>(lod)};
                }
            });
    }

    return shown;
}

bool AnimationPreviewSkeleton::NeedsLodBones() const noexcept {
    const Optional<SkeletonPoseKey> shown = ShownLod();
    return shown.HasValue() && shown != lod_;
}

void AnimationPreviewSkeleton::ReadLodBones() noexcept {
    // 읽지 못해도 다음 메시나 LOD까지 다시 읽지 않는다.
    lod_ = ShownLod();
    Array<Name> required(allocator_);
    Array<Name> weighted(allocator_);
    NamePool* const names = args_.assets->Packages().Registry().Names();
    Result<void> read = Result<void>::Failure(ErrorCode::NotReady);
    if (names != nullptr) {
        read = args_.preview->Scene()->GetWorld().With<SkeletalMeshComponent>(
            args_.preview->ShownCharacter(), [&](SkeletalMeshComponent& mesh) noexcept {
                return ReadSkeletonLodBones(*mesh.LoadedSkinnedMesh(), lod_.Value().lod, *names,
                                            required, weighted);
            });
    }

    if (!read) {
        Log::Warning(LogEditorAnimation,
                     "The bones of LOD {Lod} of the preview mesh could not be read ({Error})",
                     lod_.Value().lod, ErrorCodeName(read.Error()));
        return;
    }

    requiredBones_ = Move(required);
    weightedBones_ = Move(weighted);
    hasLodBones_ = true;
    model_.SetLodBones(requiredBones_.View(), weightedBones_.View());
    NotifyItems();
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
        ToggleOption(SkeletonViewFlag::MultiColorBones);
    }
}

void AnimationPreviewSkeleton::ToggleOption(SkeletonViewFlag flag) noexcept {
    if (args_.preferences != nullptr) {
        WarnOption(args_.preferences->SetFlag(flag, !IsSkeletonViewFlagSet(Options(), flag)));
    }
}

void AnimationPreviewSkeleton::SetSocketFilter(SkeletonSocketFilter filter) noexcept {
    if (socketFilter_ != filter && args_.preview != nullptr) {
        socketFilter_ = filter;
        NotifyItems();
        Redraw();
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
        HideAll();
        return Result<void>::Success();
    }

    const SkeletonViewSettings options = Options();
    SkeletonViewFrame frame = FrameOf(options);
    if (layer_ != nullptr) {
        frame.accents = layer_->Accents(pose_);
    }

    const auto skipped = Draw(frame, projection.Value(), out);
    if (!skipped) {
        HideAll();
        return Result<void>::Failure(skipped.Error());
    }

    overlay_->SetSkipped(skipped.Value() | ShowNames(frame, projection.Value()));
    return Result<void>::Success();
}

void AnimationPreviewSkeleton::HideAll() noexcept {
    overlay_->ClearAll();
    if (layer_ != nullptr) {
        layer_->Hide();
    }
}

SkeletonViewFrame
AnimationPreviewSkeleton::FrameOf(const SkeletonViewSettings& options) const noexcept {
    return {.pose = pose_,
            .model = model_,
            .selection = selection_,
            .options = options,
            .filter = socketFilter_,
            .boneSize = boneSize_.Value(),
            .areSocketsShown = areSocketsShown_,
            .areNamesShown = areNamesShown_};
}

Result<uint32> AnimationPreviewSkeleton::Draw(const SkeletonViewFrame& frame,
                                              const EditorViewportProjection& projection,
                                              SceneViewElements& out) noexcept {
    auto skipped = painter_.Draw(frame, out);
    Result<void> drawn = Result<void>::Success();
    if (skipped && extra_.IsBound()) {
        drawn = extra_.Execute(pose_, painter_.LinesLeft(), out);
    }

    if (skipped && drawn && layer_ != nullptr) {
        drawn = layer_->Draw(pose_, projection, painter_.LinesLeft(), out);
    }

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

// --- 고르기 ---

void AnimationPreviewSkeleton::OnClick(const EditorViewportClick& click) noexcept {
    picker_.Remember(pose_);
    if (layer_ != nullptr) {
        layer_->OnClick(click);
    }
}

void AnimationPreviewSkeleton::HandlePick(const EditorPreviewPick& pick) noexcept {
    const SkeletonViewPick answer = picker_.Answer(pick, pose_, model_);
    if (layer_ != nullptr) {
        layer_->OnPicked(pick, answer);
        return;
    }

    if (auto picked = SkeletonViewPicker::Apply(answer, selection_); !picked) {
        WarnPick(picked.Error());
    }
}

void AnimationPreviewSkeleton::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    const EditorViewportView& view = args_.preview->Viewport()->View();
    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    if (!projection.HasValue()) {
        return;
    }

    const SkeletonViewSettings options = Options();
    auto picked =
        SkeletonViewPicker::JointsIn(allocator_, marquee, FrameOf(options), projection.Value());
    if (!picked) {
        WarnPick(picked.Error());
    } else if (picked.Value().IsEmpty()) {
        return;
    } else if (layer_ != nullptr) {
        layer_->OnJointsPicked(picked.Value().View(), marquee.modifiers);
    } else {
        selection_.Select(Move(picked.Value()));
    }
}

void AnimationPreviewSkeleton::WarnPick(ErrorCode error) const noexcept {
    Log::Warning(LogEditorAnimation, "The bones could not be selected ({Error})",
                 ErrorCodeName(error));
}

bool AnimationPreviewSkeleton::FocusSelected() noexcept {
    if (args_.preview == nullptr || (layer_ == nullptr && selection_.Items().IsEmpty())) {
        return false;
    }

    // 숨은 탭에서는 마지막에 그린 자세가 오래되었을 수 있다.
    ReadPose();
    const SkeletonViewSettings options = Options();
    const Optional<Box<double>> bounds =
        layer_ != nullptr ? layer_->FocusBounds(pose_) : SelectedSkeletonBounds(FrameOf(options));
    if (!bounds.HasValue()) {
        return false;
    }

    if (auto framed = args_.preview->Viewport()->View().FrameBox(bounds.Value().Center(),
                                                                 bounds.Value().HalfExtents());
        !framed) {
        Log::Warning(LogEditorAnimation, "The preview could not frame the selection ({Error})",
                     ErrorCodeName(framed.Error()));
    }

    return true;
}

void AnimationPreviewSkeleton::FrameSelected() noexcept {
    if (args_.preview != nullptr && !FocusSelected()) {
        args_.preview->Viewport()->RequestFrame();
    }
}

// --- 입력 ---

bool AnimationPreviewSkeleton::OnPress(const EditorViewportPointer& pointer) noexcept {
    return layer_ != nullptr && layer_->OnPress(pointer);
}

void AnimationPreviewSkeleton::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (layer_ != nullptr) {
        layer_->OnDrag(pointer);
    }
}

void AnimationPreviewSkeleton::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (layer_ != nullptr) {
        layer_->OnRelease(pointer);
    }
}

void AnimationPreviewSkeleton::OnPressLost() noexcept {
    if (layer_ != nullptr) {
        layer_->OnPressLost();
    }
}

void AnimationPreviewSkeleton::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (layer_ != nullptr) {
        layer_->OnHover(pointer);
    }
}

bool AnimationPreviewSkeleton::OnKey(const EditorViewportKey& key) noexcept {
    return layer_ != nullptr && layer_->OnKey(key);
}

bool AnimationPreviewSkeleton::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    return layer_ != nullptr && layer_->OnKeyEvent(key);
}

EditorViewportGizmoModes* AnimationPreviewSkeleton::GizmoModes() noexcept {
    return layer_ != nullptr ? layer_->GizmoModes() : nullptr;
}

void AnimationPreviewSkeleton::OnOtherButtonDown(EditorViewportButton button) noexcept {
    if (layer_ != nullptr) {
        layer_->OnOtherButtonDown(button);
    }
}

bool AnimationPreviewSkeleton::OnWheel(const EditorViewportPointer& pointer,
                                       float notches) noexcept {
    return layer_ != nullptr && layer_->OnWheel(pointer, notches);
}

Optional<input::MouseCursor>
AnimationPreviewSkeleton::Cursor(const EditorViewportPointer& pointer) const noexcept {
    return layer_ != nullptr ? layer_->Cursor(pointer) : Optional<input::MouseCursor>();
}

Optional<EditorViewportGizmoMode> AnimationPreviewSkeleton::GizmoMode() const noexcept {
    return layer_ != nullptr ? layer_->GizmoMode() : Optional<EditorViewportGizmoMode>();
}

void AnimationPreviewSkeleton::OnViewFocusLost() noexcept {
    if (layer_ != nullptr) {
        layer_->OnViewFocusLost();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
