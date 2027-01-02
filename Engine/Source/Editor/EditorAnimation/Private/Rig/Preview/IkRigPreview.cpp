#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigPreview.h"

#include "../../Graph/AnimationGraphAssetMatch.h"
#include "../../Preview/AnimationPreview.h"
#include "../../Preview/AnimationPreviewAsset.h"
#include "../../Preview/AnimationPreviewKind.h"
#include "../../Preview/AnimationPreviewPositionText.h"
#include "../IkRigMesh.h"
#include "../IkRigState.h"
#include "IkRigGoalDrag.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace ik_rig_preview {

// World와 로그의 이름이다.
constexpr StringView PreviewName = "IkRigPreview";
// 테두리의 굵기와 색이다. 색은 UE의 것이다(FIKRigEditorToolkit::HandleViewportCreated).
constexpr float BorderWidth = 2.0f;
constexpr LinearColor ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
constexpr LinearColor IssueColor{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor StoppedColor{1.0f, 0.0f, 0.0f, 1.0f};

constexpr TextLiteral ReferencePoseText =
    Loc("IkRigEditor.Preview.ReferencePose",
        "The reference pose is shown. Double-click an animation in the Asset Browser to play it");

// IkRig에는 스켈레톤이 없다. 메시는 늘 에셋에 적힌 것이다.
Result<void> ReadPreviewMesh(EditorPackageSet& packages, ObjectHandle object,
                             AnimationPreviewAssetValue& out) noexcept {
    return ReadObject<IkRig>(packages.Registry(), packages.Access(), object,
                             [&out](const IkRig& rig) noexcept {
                                 out = {.mesh = rig.previewMesh.asset};
                                 return Result<void>::Success();
                             });
}

AnimationPreviewAsset PreviewAsset() noexcept {
    return {.type = ObjectTypeIdOf<IkRig>(),
            .anySkeleton = true,
            .meshField = detail::FindDeclaredFieldId(GeneratedType<IkRig>::Schema(), "previewMesh"),
            .read = &ReadPreviewMesh,
            .write = &animation_preview_asset::Write<IkRig>};
}

ui::StyleBrush BorderBrush(IkRigPreviewHealth health) noexcept {
    const LinearColor color = health == IkRigPreviewHealth::CannotSolve ? StoppedColor
                              : health == IkRigPreviewHealth::HasIssues ? IssueColor
                                                                        : ClearColor;
    return ui::StyleBrush::RoundedBox(ClearColor, 0.0f, color, BorderWidth);
}

} // namespace ik_rig_preview

IkRigPreview::IkRigPreview(Allocator& allocator) noexcept
    : allocator_(allocator), solver_(allocator), player_(allocator), layer_(allocator) {
}

IkRigPreview::~IkRigPreview() noexcept {
    Release();
}

Result<void> IkRigPreview::Build(IkRigPreviewArgs&& args) noexcept {
    using namespace ik_rig_preview;
    if (args.editor == nullptr || args.state == nullptr || args.goals == nullptr ||
        args.actions == nullptr || args.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (panel_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetEditorArgs& editor = *args.editor;
    args_ = Move(args);
    args_.editor = nullptr;
    shaper_ = editor.details.shaper;
    auto panel = SharedPtr<AnimationPreviewPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    if (auto built = panel.Value()->Build({.editor = &editor,
                                           .name = PreviewName,
                                           .viewports = args_.viewports,
                                           .skeletons = args_.skeletons,
                                           .asset = PreviewAsset(),
                                           .id = args_.asset,
                                           .notify = Delegate<void(Text&&, Text&&)>::CreateLambda(
                                               [this](Text&& text, Text&& detail) noexcept {
                                                   args_.notify.ExecuteIfBound(Move(text),
                                                                               Move(detail));
                                               })});
        !built) {
        return built;
    }

    // 여기부터 panel_에는 늘 viewport가 있다.
    panel_ = Move(panel.Value());
    // 캐릭터가 아직 원점에 있어 옮길 것이 없다.
    (void)Preview()->SetRootMotion(AnimationPreviewRootMotion::LoopAndReset);
    Preview()->SetDrive(AnimationPreview::Drive::CreateRaw(this, &IkRigPreview::Advance));
    Result<void> ready =
        Preview()->SetPoseEdit(AnimationPreview::PoseEdit::CreateRaw(this, &IkRigPreview::Solve));
    args_.goals->SetPreview(&solver_, Preview()->Viewport().Get());
    return ready ? layer_.Start({.state = args_.state,
                                 .goals = args_.goals,
                                 .actions = args_.actions,
                                 .solver = &solver_,
                                 .skeleton = panel_->Skeleton(),
                                 .viewport = Preview()->Viewport().Get(),
                                 .shaper = shaper_})
                 : Move(ready);
}

Result<void> IkRigPreview::Connect(const SharedPtr<ui::CommandList>& commands) noexcept {
    if (Preview() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto scrub = UniquePtr<AnimationPreviewScrubBar>::TryMake(allocator_, allocator_);
    auto transport = UniquePtr<AnimationPreviewTransport>::TryMake(allocator_, allocator_);
    if (!scrub || !transport) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    scrub_ = Move(scrub.Value());
    transport_ = Move(transport.Value());
    const WeakPtr<AnimationPreviewControl> control{
        SharedPtr<AnimationPreviewControl>(SharedFromThis())};
    Result<void> built = scrub_->Build(shaper_, control);
    if (built) {
        built = transport_->Build({.shaper = shaper_,
                                   .commands = commands,
                                   .domain = IkRigEditorCommandDomain,
                                   .kind = AnimationPreviewKind::Timeline,
                                   .control = control});
    }

    built = built ? BuildContent() : Move(built);
    if (built) {
        panel_->SetShowMenu(commands, IkRigEditorCommandDomain, AnimationPreviewKind::Timeline);
    }

    return built;
}

Result<void> IkRigPreview::BuildContent() noexcept {
    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto shown = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto border = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!content || !shown || !border || !bar) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    border_ = Move(border.Value());
    border_->SetVisibility(ui::Visibility::HitTestInvisible);
    ui::StackSlot scrub = ui::Fill(1.0f);
    scrub.alignment = ui::StackAlignment::Center;
    Result<void> added = border_->SetStyleBrush(ik_rig_preview::BorderBrush(health_));
    added = added ? shown.Value()->TryAddChild(SharedPtr<ui::Element>(Preview()->Viewport()))
                  : Move(added);
    added = added ? shown.Value()->TryAddChild(SharedPtr<ui::Element>(border_)) : Move(added);
    added = added ? bar.Value()->TryAddSlot(scrub_->Element(), scrub) : Move(added);
    added = added ? bar.Value()->TryAddSlot(transport_->Element(),
                                            {.alignment = ui::StackAlignment::Center})
                  : Move(added);
    added = added
                ? content.Value()->TryAddSlot(SharedPtr<ui::Element>(shown.Value()), ui::Fill(1.0f))
                : Move(added);
    added = added ? content.Value()->TryAddSlot(SharedPtr<ui::Element>(bar.Value()), ui::Auto)
                  : Move(added);
    if (added) {
        content_ = Move(content.Value());
    }

    return added;
}

void IkRigPreview::Release() noexcept {
    if (scrub_) {
        scrub_->Release();
    }

    if (transport_) {
        transport_->Release();
    }

    // 끄는 중이면 지금 값으로 끝난다.
    layer_.Release();
    if (args_.goals != nullptr) {
        args_.goals->SetPreview(nullptr, nullptr);
    }

    if (panel_) {
        panel_->Release();
    }

    solver_.Clear();
    args_ = {};
}

SharedPtr<ui::Element> IkRigPreview::Content() const noexcept {
    return SharedPtr<ui::Element>(content_);
}

// --- 캐릭터의 진행 ---

Result<void> IkRigPreview::Advance(SkeletalMeshComponent& mesh, double seconds) noexcept {
    mesh.SetPostProcessEnabled(isPostProcessShown_);
    const auto prepared = player_.Prepare(mesh);
    Result<void> played =
        prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    AnimationBlendPlayStep step;
    if (PlayedAsset().IsNull()) {
        step.seconds = state_.AdvanceSeconds(seconds);
    } else {
        const IkRigPreviewPlayback& seen = player_.Seen();
        step = state_.Take(seconds, Preview()->Viewport()->View().IsRealtime(), seen.position,
                           seen.length);
        Result<void> followed = player_.Follow(mesh, step);
        played = played ? Move(followed) : Move(played);
    }

    // 자리만으로는 캐릭터가 지나온 길을 알 수 없다.
    if ((prepared && prepared.Value()) || step.position) {
        solver_.Forget();
        Result<void> reset = Preview()->ResetCharacter(mesh);
        played = played ? Move(reset) : Move(played);
    }

    // 바꾸지 못했어도 앞의 자세는 이어진다.
    Result<void> advanced = panel_->Advance(mesh, {.seconds = step.seconds,
                                                   .shownSeconds = step.isPlaying ? seconds : 0.0,
                                                   .showsEvents = step.isPlaying});
    const IkRigPreviewPlayback& seen = player_.See(mesh, step);
    if (seen.hasEnded) {
        state_.Pause();
    }

    if (seen.hasLooped && Preview()->RootMotion() == AnimationPreviewRootMotion::LoopAndReset) {
        Result<void> reset = Preview()->ResetCharacter(mesh);
        played = played ? Move(reset) : Move(played);
    }

    return played ? Move(advanced) : Move(played);
}

Result<void> IkRigPreview::Solve(const SkeletalMeshComponent& mesh,
                                 Span<Transform3f> local) noexcept {
    NamePool* const names = args_.state->Args().packages->Registry().Names();
    auto followed = solver_.Follow(args_.state->Template(), *mesh.LoadedSkinnedMesh(), *names);
    return followed ? solver_.Solve(local) : Move(followed);
}

Optional<Transform> IkRigPreview::ReadBone(Name bone) const noexcept {
    const IkHierarchy* const bones = solver_.Hierarchy();
    const int32 index = bones != nullptr ? bones->FindBone(bone) : -1;
    if (index < 0 || Preview() == nullptr || !Preview()->HasScene()) {
        return {};
    }

    Optional<Transform> place;
    (void)Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
        Preview()->ShownCharacter(), [&](SkeletalMeshComponent& mesh) noexcept {
            const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
            if (static_cast<usize>(index) < pose.Size()) {
                place = pose[static_cast<usize>(index)].ToTransform();
            }

            return Result<void>::Success();
        });
    return place;
}

// --- 화면 ---

void IkRigPreview::Update() noexcept {
    if (Preview() == nullptr) {
        return;
    }

    if (panel_->NeedsUpdate()) {
        panel_->Update();
    }

    args_.goals->Update();
    layer_.Update();
    // 메시를 읽지 못한 동안에는 맞는지 모른다.
    if (const AssetId skeleton = Skeleton();
        !PlayedAsset().IsNull() && !skeleton.IsNull() &&
        !UsesAnimationSkeleton(*args_.state->Args().packages, PlayedAsset(), skeleton)) {
        ShowReferencePose();
    }

    ShowStatus();
    if (content_) {
        scrub_->Update();
        transport_->Update();
    }
}

AssetId IkRigPreview::Skeleton() const noexcept {
    return args_.state != nullptr && args_.state->Mesh() ? args_.state->Mesh()->SkeletonAsset()
                                                         : AssetId{};
}

IkRigPreviewStatus IkRigPreview::Status() const noexcept {
    const IkRigState& rig = *args_.state;
    return {.mesh = panel_->Meshes().State(),
            .isMeshFailed = panel_->IsMeshFailed(),
            .hasSolvers = !rig.Snapshot().solvers.IsEmpty(),
            .isBound = solver_.Hierarchy() != nullptr,
            .hasRunningSolver = solver_.HasSolvers(),
            .hasIssues = !rig.Issues().IsEmpty() || !rig.BindIssues().IsEmpty(),
            .isPlayFailed = player_.Seen().hasFailed};
}

void IkRigPreview::ShowStatus() noexcept {
    // 장면이 없으면 viewport가 그 까닭을 보인다.
    if (!panel_->HasScene()) {
        return;
    }

    const IkRigPreviewStatus status = Status();
    if (const IkRigPreviewMessage message = ChooseIkRigPreviewMessage(status);
        message != message_) {
        message_ = message;
        panel_->ShowMessage(IkRigPreviewMessageText(message), IsCenterMessage(message));
    }

    if (const IkRigPreviewHealth health = FindIkRigPreviewHealth(status);
        border_ && health != health_) {
        health_ = health;
        // 색만 바뀌므로 실패할 것이 없다.
        (void)border_->SetStyleBrush(ik_rig_preview::BorderBrush(health));
    }
}

// --- 재생할 것 ---

bool IkRigPreview::PlayAsset(AssetId asset) noexcept {
    const AssetId skeleton = Skeleton();
    if (!CanPlay() || skeleton.IsNull()) {
        return false;
    }

    EditorPackageSet& packages = *args_.state->Args().packages;
    const AssetIndex* const index = packages.Index();
    const auto entry = index != nullptr
                           ? index->FindById(asset)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotReady);
    if (!entry || !UsesAnimationSkeleton(packages, asset, skeleton)) {
        return false;
    }

    const TypeId type = entry.Value()->type;
    const bool isComposition = type == ObjectTypeIdOf<AnimationComposition>();
    if (!isComposition && type != ObjectTypeIdOf<AnimationClip>() &&
        type != ObjectTypeIdOf<AnimationBlend>()) {
        return false;
    }

    player_.Choose(asset, isComposition);
    // 앞 에셋에서 기다리던 자리를 버리고 처음부터 간다.
    state_.Seek(0.0);
    state_.Play(AnimationPreviewDirection::Forward, 0.0);
    panel_->RequestRedraw();
    return true;
}

void IkRigPreview::ShowReferencePose() noexcept {
    if (PlayedAsset().IsNull()) {
        return;
    }

    player_.Choose({}, false);
    if (panel_) {
        panel_->RequestRedraw();
    }
}

// --- 재생 ---

bool IkRigPreview::CanPlay() const noexcept {
    return panel_ && panel_->HasScene();
}

void IkRigPreview::SetPlaying(bool isPlaying) noexcept {
    if (isPlaying) {
        Play(state_.Direction());
    } else {
        state_.Pause();
    }
}

void IkRigPreview::Play(AnimationPreviewDirection direction) noexcept {
    if (!PlayedAsset().IsNull()) {
        state_.Play(direction, Position());
    }
}

void IkRigPreview::StepForward() noexcept {
    if (CanSeek()) {
        state_.Step(1);
    }
}

void IkRigPreview::StepBackward() noexcept {
    if (CanSeek()) {
        state_.Step(-1);
    }
}

void IkRigPreview::Restart() noexcept {
    const bool wasPlaying = IsPlaying();
    Seek(state_.Direction() == AnimationPreviewDirection::Forward ? 0.0 : 1.0);
    SetPlaying(wasPlaying);
}

void IkRigPreview::ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept {
    speed_.Choose(choice);
    // 고를 수 있는 빠르기는 모두 0보다 크다.
    (void)state_.SetSpeed(speed_.Value());
}

Result<void> IkRigPreview::SetCustomSpeed(double speed) noexcept {
    auto chosen = speed_.SetCustom(speed);
    return chosen ? state_.SetSpeed(speed_.Value()) : Move(chosen);
}

void IkRigPreview::ShowPostProcess(bool isShown) noexcept {
    isPostProcessShown_ = isShown;
}

bool IkRigPreview::CanSeek() const noexcept {
    return CanPlay() && player_.Seen().isShown && player_.Seen().length > 0.0;
}

Text IkRigPreview::WhyStill() const noexcept {
    return PlayedAsset().IsNull() ? Text(ik_rig_preview::ReferencePoseText) : Text();
}

double IkRigPreview::Position() const noexcept {
    return state_.Position(player_.Seen().position, player_.Seen().length);
}

void IkRigPreview::Seek(double position) noexcept {
    if (CanSeek()) {
        state_.Seek(position);
    }
}

void IkRigPreview::SetLooping(bool isLooping) noexcept {
    state_.SetLooping(isLooping);
}

Text IkRigPreview::PositionText() const noexcept {
    const IkRigPreviewPlayback& seen = player_.Seen();
    return CanSeek()
               ? AnimationPreviewPositionText(Position() * seen.length, seen.length, allocator_)
               : Text();
}

Text IkRigPreview::PositionToolTip() const noexcept {
    return WhyStill();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
