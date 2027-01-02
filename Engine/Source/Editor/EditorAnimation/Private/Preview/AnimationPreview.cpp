#include "AnimationPreview.h"

#include "../EditorAnimationLog.h"

#include <Animation/RootMotionMode.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks::editor {

namespace animation_preview {

constexpr TextLiteral SceneFailedText =
    Loc("AnimationPreview.SceneFailed", "The preview could not be created; see the log");

Box<double> BoxOf(const ComponentBounds& bounds) noexcept {
    return Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
}

bool IsSameValue(float left, float right) noexcept {
    return left == right;
}

bool IsSameValue(const Transform3f& left, const Transform3f& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

template <class T>
bool IsSame(const Array<T>& left, Span<const T> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!IsSameValue(left[index], right[index])) {
            return false;
        }
    }

    return true;
}

template <class T>
bool Copy(Span<const T> from, Array<T>& to) noexcept {
    to.Clear();
    return to.TryAppend(from).IsOk();
}

} // namespace animation_preview

AnimationPreview::AnimationPreview(Allocator& allocator) noexcept
    : allocator_(allocator), mesh_(allocator), follower_(allocator), local_(allocator),
      edited_(allocator), drawn_(allocator) {
}

AnimationPreview::~AnimationPreview() noexcept {
    Release();
}

Result<void> AnimationPreview::Build(const AssetEditorArgs& editor, StringView name,
                                     EditorViewportModuleApi* viewports,
                                     RootMotionMode moving) noexcept {
    if (viewport_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    name_ = name;
    moving_ = moving;
    auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                  .commands = editor.preview.commands,
                                  .menus = editor.preview.menus,
                                  .profiles = viewports});
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    if (auto ready = viewport.Value()->Initialize(); !ready) {
        return ready;
    }

    viewport_ = Move(viewport.Value());
    if (editor.preview.worlds == nullptr || !editor.preview.worlds->IsReady()) {
        // 셸이 이미 까닭을 남겼다. viewport가 안내 글을 보인다.
        return Result<void>::Success();
    }

    if (auto built = BuildScene(editor); !built) {
        Log::Error(LogEditorAnimation, "The scene of {Name} could not be built ({Error})", name_,
                   ErrorCodeName(built.Error()));
        ReleaseScene();
        viewport_->SetProblem(Text(animation_preview::SceneFailedText));
        return Result<void>::Success();
    }

    AnimationPreview* const self = this;
    viewport_->SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([self]() noexcept {
        const Optional<Box<double>> target = self->TargetBounds();
        // 빈 경계도 한 번 맞춘다. 경계가 생기면 FollowMesh가 다시 맞춘다.
        self->isFramedEmpty_ = target.HasValue() && self->Mesh().bounds.sphereRadius <= 0.0;
        return target;
    }));
    viewport_->SetStageBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
        [self]() noexcept { return self->RestBounds(); }));
    viewport_->SetScene(scene_.Get());
    return Result<void>::Success();
}

Result<void> AnimationPreview::BuildScene(const AssetEditorArgs& editor) noexcept {
    auto scene = EditorPreviewScene::Create(allocator_, *editor.preview.worlds, name_,
                                            AssetPreviewProfile(allocator_));
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    if (editor.preview.settings != nullptr) {
        if (auto followed = scene_->FollowSettings(*editor.preview.settings); !followed) {
            return followed;
        }
    }

    World& world = scene_->GetWorld();
    if (auto shown = mesh_.Show(world, EditorPreviewMeshKind::Skeletal, AssetId{}); !shown) {
        return shown;
    }

    auto prepared = world.With<SkeletalMeshComponent>(
        mesh_.Component(), [this](SkeletalMeshComponent& mesh) noexcept {
            // 렌더러가 메시를 보았는지와 상관없이 자세를 진행한다(UE Persona와 같다).
            mesh.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
            ApplyRootMotion(mesh);
        });
    if (!prepared) {
        return prepared;
    }

    // 장면이 등록한 뒤라 장면의 갱신이 먼저 온다. 렌더 장면은 프레임 번호가 달라야 새 자세를
    // 받는다.
    if (auto added = editor.preview.worlds->AddFrameClient(*this); !added) {
        return added;
    }

    worlds_ = editor.preview.worlds;
    return Result<void>::Success();
}

void AnimationPreview::Release() noexcept {
    ReleaseScene();
    drive_ = {};
    after_ = {};
}

void AnimationPreview::ReleaseScene() noexcept {
    if (worlds_ != nullptr) {
        worlds_->RemoveFrameClient(*this);
        worlds_ = nullptr;
    }

    if (viewport_) {
        // viewport가 World를 보는 것을 World보다 먼저 놓는다.
        viewport_->SetScene(nullptr);
        viewport_->SetTargetBounds({});
        viewport_->SetStageBounds({});
    }

    mesh_.Forget();
    follower_.Forget();
    edit_ = {};
    isFollowing_ = false;
    scene_.Reset();
}

Result<void> AnimationPreview::ShowMesh(AssetId mesh) noexcept {
    return scene_ ? mesh_.Show(scene_->GetWorld(), EditorPreviewMeshKind::Skeletal, mesh)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

int32 AnimationPreview::LodCount() const noexcept {
    int32 count = 0;
    if (scene_) {
        (void)scene_->GetWorld().With<SkeletalMeshComponent>(
            ShownMesh().Component(), [&count](SkeletalMeshComponent& mesh) noexcept {
                const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
                count = shared != nullptr ? static_cast<int32>(shared->lods.Size()) : 0;
            });
    }

    return count;
}

Result<void> AnimationPreview::SetFollowing(bool isFollowing) noexcept {
    if (isFollowing_ == isFollowing || !scene_) {
        return Result<void>::Success();
    }

    if (edit_.IsBound()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    isFollowing_ = isFollowing;
    // 앞의 캐릭터를 그린 것과 견주지 않는다.
    drawn_.isKnown = false;
    Result<void> shown = ShowPlayed(!isFollowing);
    if (!isFollowing) {
        follower_.Stop();
        return shown;
    }

    auto started = follower_.Start(scene_->GetWorld());
    return started ? Move(shown) : Move(started);
}

Result<void> AnimationPreview::SetPoseEdit(PoseEdit&& edit) noexcept {
    if (isFollowing_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!scene_) {
        return Result<void>::Success();
    }

    // 앞의 캐릭터를 그린 것과 견주지 않는다.
    drawn_.isKnown = false;
    hasJumped_ = true;
    if (edit.IsBound()) {
        if (auto started = follower_.Start(scene_->GetWorld()); !started) {
            return started;
        }
    } else {
        follower_.Stop();
    }

    edit_ = Move(edit);
    return ShowPlayed(!edit_.IsBound());
}

Result<void> AnimationPreview::ShowPlayed(bool isShown) noexcept {
    return scene_->GetWorld().With<SkeletalMeshComponent>(
        mesh_.Component(),
        [isShown](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(isShown); });
}

EditorPreviewMeshState AnimationPreview::Mesh() const noexcept {
    const EditorPreviewMeshState shown = ShownMesh().Read();
    // 고친 자세를 보이는 캐릭터는 재생하는 캐릭터의 메시가 로드된 뒤에야 메시를 받는다.
    return edit_.IsBound() && !shown.isLoaded && !shown.isPending ? mesh_.Read() : shown;
}

Result<void> AnimationPreview::Follow(const SkeletalMeshComponent& from) noexcept {
    return isFollowing_ && viewport_->IsOnScreen() ? follower_.Take(from) : Result<void>::Success();
}

void AnimationPreview::SetDrive(Drive&& drive) noexcept {
    drive_ = Move(drive);
}

void AnimationPreview::SetAfterDrive(AfterDrive&& after) noexcept {
    after_ = Move(after);
}

Result<void> AnimationPreview::SetLod(int32 lod) noexcept {
    if (lod < AutoLod) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    lod_ = lod;
    return Result<void>::Success();
}

Result<void> AnimationPreview::SetRootMotion(AnimationPreviewRootMotion motion) noexcept {
    if (rootMotion_ == motion) {
        return Result<void>::Success();
    }

    rootMotion_ = motion;
    placed_.Forget();
    if (!scene_) {
        return Result<void>::Success();
    }

    auto applied = scene_->GetWorld().With<SkeletalMeshComponent>(
        mesh_.Component(), [this](SkeletalMeshComponent& mesh) noexcept { ApplyRootMotion(mesh); });
    return applied && motion == AnimationPreviewRootMotion::Ignore ? ResetCharacter()
                                                                   : Move(applied);
}

Result<void> AnimationPreview::ResetCharacter() noexcept {
    if (!scene_) {
        return Result<void>::Success();
    }

    return scene_->GetWorld().With<SkeletalMeshComponent>(
        mesh_.Component(),
        [this](SkeletalMeshComponent& mesh) noexcept { return ResetCharacter(mesh); });
}

Result<void> AnimationPreview::ResetCharacter(SkeletalMeshComponent& mesh) noexcept {
    return PlaceCharacter(mesh, Transform::Identity(), false);
}

Result<void> AnimationPreview::PlaceCharacter(SkeletalMeshComponent& mesh, const Transform& place,
                                              bool isContinuous) noexcept {
    const Vec3d location = place.translation;
    const Vec2d at =
        placed_.Follow(Vec2d(location.x, location.y), scene_->FloorRadius(), isContinuous);
    if (placed_.HasJumped()) {
        mesh.ResetSceneVelocity();
        hasJumped_ = true;
    }

    return mesh.SetWorldLocationAndRotation(Vec3d(at.x, at.y, location.z), place.rotation);
}

void AnimationPreview::UpdateFrame(double seconds) noexcept {
    const bool isWatched = isWatched_;
    isWatched_ = false;
    // 화면에 없던 시간은 버린다.
    const bool isOnScreen = viewport_ && viewport_->IsOnScreen();
    if (!scene_ || (!isOnScreen && !isWatched)) {
        return;
    }

    if (!isOnScreen) {
        // 돌아오면 다시 그린다.
        drawn_.isKnown = false;
    }

    Result<void> updated = Result<void>::Success();
    if (!isFollowing_ || isWatched) {
        updated = UpdatePlayed(seconds, isOnScreen && !isFollowing_ && !edit_.IsBound());
    }

    if ((isFollowing_ || edit_.IsBound()) && isOnScreen) {
        Result<void> followed = UpdateFollower();
        updated = updated ? Move(followed) : Move(updated);
    }

    ReportFailure(updated ? ErrorCode::None : updated.Error());
}

Result<void> AnimationPreview::UpdatePlayed(double seconds, bool isShown) noexcept {
    return scene_->GetWorld().With<SkeletalMeshComponent>(
        mesh_.Component(), [&](SkeletalMeshComponent& mesh) noexcept {
            if (isShown) {
                FollowMesh(mesh);
            }

            Result<void> advanced = Advance(mesh, seconds);
            if (after_.IsBound()) {
                after_.Execute(mesh);
            }

            if (isShown) {
                DrawChange(mesh);
            }

            if (edit_.IsBound()) {
                // 진행하지 못했어도 앞의 자세를 고쳐 보인다.
                const Result<void> edited = EditPose(mesh);
                return advanced && !edited ? Result<void>::Failure(edited.Error()) : Move(advanced);
            }

            return advanced;
        });
}

Result<void> AnimationPreview::EditPose(const SkeletalMeshComponent& mesh) noexcept {
    const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
    const Span<const Transform3f> played = mesh.ComponentSpaceTransforms();
    if (shared == nullptr || played.Size() != shared->bones.BoneCount()) {
        return follower_.Take(mesh);
    }

    const PoseSkeleton& bones = shared->bones;
    if (auto sized = local_.TryResize(played.Size()); !sized) {
        return sized;
    }

    if (auto sized = edited_.TryResize(played.Size()); !sized) {
        return sized;
    }

    for (usize bone = 0; bone < played.Size(); ++bone) {
        const int32 parent = bones.ParentIndex(static_cast<uint32>(bone));
        local_[bone] =
            parent < 0 ? played[bone]
                       : played[bone].RelativeToDiscardShear(played[static_cast<usize>(parent)]);
    }

    const Result<void> solved = edit_.Execute(mesh, local_.View());
    for (usize bone = 0; solved && bone < played.Size(); ++bone) {
        // 부모의 번호가 늘 작다.
        const int32 parent = bones.ParentIndex(static_cast<uint32>(bone));
        edited_[bone] = parent < 0 ? local_[bone]
                                   : Transform3f::MultiplyDiscardShear(
                                         local_[bone], edited_[static_cast<usize>(parent)]);
    }

    Result<void> taken =
        follower_.Take(mesh, solved ? Span<const Transform3f>(edited_.View()) : played);
    const Transform place(mesh.WorldQuaternion(), mesh.WorldLocation(), Vec3d::One());
    Result<void> placed = follower_.Place(place, !hasJumped_);
    hasJumped_ = false;
    if (!solved) {
        return Result<void>::Failure(solved.Error());
    }

    return taken ? Move(placed) : Move(taken);
}

Result<void> AnimationPreview::UpdateFollower() noexcept {
    Result<void> shown =
        follower_.Show(lod_ == AutoLod ? Optional<int32>() : Optional<int32>(lod_));
    const Result<void> drawn = scene_->GetWorld().With<SkeletalMeshComponent>(
        follower_.Mesh().Component(), [this](SkeletalMeshComponent& mesh) noexcept {
            FollowMesh(mesh);
            DrawChange(mesh);
        });
    return shown && !drawn ? Result<void>::Failure(drawn.Error()) : Move(shown);
}

void AnimationPreview::DrawChange(const SkeletalMeshComponent& mesh) noexcept {
    if (viewport_->View().IsRealtime()) {
        drawn_.isKnown = false;
    } else if (TakeChange(mesh)) {
        viewport_->View().RequestRedraw();
    }
}

Result<void> AnimationPreview::Advance(SkeletalMeshComponent& mesh, double seconds) noexcept {
    // 0은 자동, n + 1은 LOD n이다. AutoLod가 -1이라 하나를 더하면 된다.
    static_assert(AutoLod == -1, "AutoLod must map to forced LOD model 0");
    // 고칠 자세에는 고른 LOD와 상관없이 모든 본이 있어야 한다.
    if (auto forced = mesh.SetForcedLodModel(edit_.IsBound() ? 1 : lod_ + 1); !forced) {
        return forced;
    }

    // 진행하지 않아도 부른다. LOD를 고르고 자세를 그리게 하는 것이 여기 있다.
    if (auto driven = drive_.IsBound() ? drive_.Execute(mesh, seconds) : mesh.AdvanceInEditor(0.0);
        !driven) {
        return driven;
    }

    return rootMotion_ == AnimationPreviewRootMotion::Ignore ? Result<void>::Success()
                                                             : KeepOnFloor(mesh);
}

Result<void> AnimationPreview::KeepOnFloor(SkeletalMeshComponent& mesh) noexcept {
    const Vec3d location = mesh.WorldLocation();
    const Vec2d at(location.x, location.y);
    const Vec2d wrapped = WrapOntoPreviewFloor(at, scene_->FloorRadius());
    if (wrapped.x == at.x && wrapped.y == at.y) {
        return Result<void>::Success();
    }

    placed_.Forget();
    mesh.ResetSceneVelocity();
    hasJumped_ = true;
    return mesh.SetWorldLocationAndRotation(Vec3d(wrapped.x, wrapped.y, location.z),
                                            mesh.WorldQuaternion());
}

void AnimationPreview::ApplyRootMotion(SkeletalMeshComponent& mesh) const noexcept {
    mesh.SetRootMotionMode(
        rootMotion_ == AnimationPreviewRootMotion::Ignore ? RootMotionMode::Discard : moving_);
}

void AnimationPreview::FollowMesh(const SkeletalMeshComponent& mesh) noexcept {
    const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
    if (shared == nullptr || shared->generation == stagedGeneration_) {
        return;
    }

    stagedGeneration_ = shared->generation;
    if (auto fitted = scene_->FitToTarget(animation_preview::BoxOf(shared->bounds)); !fitted) {
        Log::Warning(LogEditorAnimation, "{Name} could not fit its floor to the mesh ({Error})",
                     name_, ErrorCodeName(fitted.Error()));
    }

    if (isFramedEmpty_ && shared->bounds.sphereRadius > 0.0) {
        viewport_->RequestFrame();
    }
}

bool AnimationPreview::TakeChange(const SkeletalMeshComponent& mesh) noexcept {
    using namespace animation_preview;
    const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
    const uint64 generation = shared != nullptr ? shared->generation : 0;
    const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
    const Span<const float> morphs = mesh.MorphWeights();
    const Vec3d location = mesh.WorldLocation();
    const Quatd rotation = mesh.WorldQuaternion();
    if (drawn_.isKnown && drawn_.generation == generation && drawn_.lod == mesh.RenderLod() &&
        drawn_.isVisible == mesh.IsVisible() && drawn_.location == location &&
        drawn_.rotation == rotation && IsSame(drawn_.pose, pose) && IsSame(drawn_.morphs, morphs)) {
        return false;
    }

    drawn_.generation = generation;
    drawn_.lod = mesh.RenderLod();
    drawn_.isVisible = mesh.IsVisible();
    drawn_.location = location;
    drawn_.rotation = rotation;
    drawn_.isKnown = Copy(pose, drawn_.pose) && Copy(morphs, drawn_.morphs);
    return true;
}

void AnimationPreview::ReportFailure(ErrorCode error) noexcept {
    if (error != ErrorCode::None && error != failure_) {
        Log::Error(LogEditorAnimation, "{Name} could not be updated ({Error})", name_,
                   ErrorCodeName(error));
    }

    failure_ = error;
}

Optional<Box<double>> AnimationPreview::TargetBounds() const noexcept {
    const EditorPreviewMeshState mesh = Mesh();
    return mesh.isLoaded ? Optional<Box<double>>(animation_preview::BoxOf(mesh.bounds))
                         : Optional<Box<double>>();
}

Optional<Box<double>> AnimationPreview::RestBounds() const noexcept {
    // 메시는 원점에서 시작하고 배율이 없으므로 메시 공간이 곧 World다.
    Optional<Box<double>> rest;
    const auto read = scene_->GetWorld().With<SkeletalMeshComponent>(
        ShownMesh().Component(), [&rest](SkeletalMeshComponent& mesh) noexcept {
            if (const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh()) {
                rest = animation_preview::BoxOf(shared->bounds);
            }
        });
    return read ? rest : Optional<Box<double>>();
}

} // namespace rocks::editor
