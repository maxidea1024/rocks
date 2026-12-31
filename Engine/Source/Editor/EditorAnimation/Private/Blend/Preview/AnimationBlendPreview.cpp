#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendPreview.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreview.h"
#include "../../Preview/AnimationPreviewAsset.h"
#include "../../Preview/AnimationPreviewKind.h"
#include "../AnimationBlendEdits.h"
#include "../AnimationBlendStatus.h"

#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>
#include <Object/SoftObjectRef.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/PreviewBaseClipState.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace animation_blend_preview {

// World와 로그의 이름이다.
constexpr StringView PreviewName = "AnimationBlendPreview";
// 미리 보기 에셋의 id를 만드는 이름이다.
constexpr StringView PreviewDomain = "AnimationBlendEditor.Preview";

constexpr TextLiteral PositionFormat =
    Loc("AnimationPreview.Position.Seconds", "{Position} / {Length} s",
        {.note = "The current time and the length of the preview animation, in seconds."});
constexpr TextLiteral SingleFrameText =
    Loc("AnimationBlendEditor.Preview.SingleFrame", "Single frame");
constexpr TextLiteral SingleFrameToolTip =
    Loc("AnimationBlendEditor.Preview.SingleFrameToolTip",
        "Every sample blended at this point is a single frame, so there is no time to move to.");

Text SecondsText(double seconds, Allocator& allocator) noexcept {
    constexpr uint8 Digits = 2;
    TextNumber number = TextNumber::Real(seconds);
    number.minFractionDigits = Digits;
    number.maxFractionDigits = Digits;
    String shown(allocator);
    CultureRules::Root().FormatNumber(number, true, shown);
    return Text::FromValue(shown.View());
}

// 축마다 범위의 가운데다. UE도 미리 보기 점을 여기서 시작한다.
Optional<Vec2d> CenterOf(Span<const AnimationBlendAxis> axes) noexcept {
    const auto center = [axes](usize axis) noexcept {
        return axis < axes.Size() ? 0.5 * (static_cast<double>(axes[axis].min) +
                                           static_cast<double>(axes[axis].max))
                                  : 0.0;
    };
    return axes.IsEmpty() ? Optional<Vec2d>() : Optional<Vec2d>(Vec2d{center(0), center(1)});
}

} // namespace animation_blend_preview

AnimationBlendPreview::AnimationBlendPreview(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationBlendPreview::~AnimationBlendPreview() noexcept {
    Release();
}

Result<void> AnimationBlendPreview::Build(AnimationBlendPreviewArgs&& args) noexcept {
    using namespace animation_blend_preview;
    if (args.editor == nullptr || args.edits == nullptr || args.asset.IsNull()) {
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
                                           .asset = AnimationPreviewAssetOf<AnimationBlend>(),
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
    PlaceInput();
    // 캐릭터가 아직 원점에 있어 옮길 것이 없다.
    (void)Preview()->SetRootMotion(AnimationPreviewRootMotion::LoopAndReset);
    Preview()->SetDrive(AnimationPreview::Drive::CreateRaw(this, &AnimationBlendPreview::Advance));
    return applied_.Start(
        {.edits = editor.appliedEdits, .asset = args_.asset, .previewDomain = PreviewDomain},
        EditState());
}

Result<void> AnimationBlendPreview::Connect(const SharedPtr<ui::CommandList>& commands) noexcept {
    if (Preview() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (bar_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto scrub = UniquePtr<AnimationPreviewScrubBar>::TryMake(allocator_, allocator_);
    auto transport = UniquePtr<AnimationPreviewTransport>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!scrub || !transport || !bar) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    scrub_ = Move(scrub.Value());
    transport_ = Move(transport.Value());
    bar_ = Move(bar.Value());
    const WeakPtr<AnimationPreviewControl> control{
        SharedPtr<AnimationPreviewControl>(SharedFromThis())};
    Result<void> built = scrub_->Build(shaper_, control);
    if (built) {
        built = transport_->Build({.shaper = shaper_,
                                   .commands = commands,
                                   .domain = AnimationBlendEditorCommandDomain,
                                   .kind = AnimationPreviewKind::Timeline,
                                   .control = control});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1.0f);
        slot.alignment = ui::StackAlignment::Center;
        built = bar_->TryAddSlot(scrub_->Element(), slot);
    }

    if (built) {
        built = bar_->TryAddSlot(transport_->Element(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        panel_->SetShowMenu(commands, AnimationBlendEditorCommandDomain,
                            AnimationPreviewKind::Timeline);
    }

    return built;
}

void AnimationBlendPreview::Release() noexcept {
    if (scrub_) {
        scrub_->Release();
    }

    if (transport_) {
        transport_->Release();
    }

    if (panel_) {
        panel_->Release();
    }

    // 재생하던 컴포넌트가 없어진 뒤다.
    applied_.Stop();
    seen_ = {};
    args_ = {};
}

SharedPtr<ui::Element> AnimationBlendPreview::Viewport() const noexcept {
    const AnimationPreview* const preview = Preview();
    return preview != nullptr ? SharedPtr<ui::Element>(preview->Viewport())
                              : SharedPtr<ui::Element>();
}

SharedPtr<ui::Element> AnimationBlendPreview::PlaybackBar() const noexcept {
    return SharedPtr<ui::Element>(bar_);
}

// --- 캐릭터의 진행 ---

Result<void> AnimationBlendPreview::Advance(SkeletalMeshComponent& mesh, double seconds) noexcept {
    Result<void> played = Prepare(mesh);
    AnimationBlendPlayStep step;
    if (put_.IsNull()) {
        // 단일 재생이 아닌 컴포넌트에는 줄 것이 없다. 후처리 그래프는 돈다.
        step.seconds = state_.AdvanceSeconds(seconds);
    } else {
        step = state_.Take(seconds, Preview()->Viewport()->View().IsRealtime(), seen_.position,
                           seen_.length);
        Result<void> followed = Follow(mesh, step);
        played = played ? Move(followed) : Move(played);
    }

    // 바꾸지 못했어도 앞의 블렌드는 이어진다.
    Result<void> advanced = panel_->Advance(mesh, {.seconds = step.seconds,
                                                   .shownSeconds = step.isPlaying ? seconds : 0.0,
                                                   .showsEvents = step.isPlaying});
    Result<void> seen = See(mesh, step);
    if (!played) {
        return played;
    }

    return advanced ? Move(seen) : Move(advanced);
}

Result<void> AnimationBlendPreview::Prepare(SkeletalMeshComponent& mesh) noexcept {
    const AssetId blend = applied_.ShownAsset();
    Result<void> put = Result<void>::Success();
    if (!blend.IsNull() && !(blend == put_ && mesh.GetSkinnedAsset().asset == putMesh_)) {
        put = Put(mesh, blend);
    }

    GiveBase(mesh);
    mesh.SetPostProcessEnabled(isPostProcessShown_);
    return put;
}

Result<void> AnimationBlendPreview::Put(SkeletalMeshComponent& mesh, AssetId blend) noexcept {
    SoftObjectRef<AnimationAsset> played(allocator_);
    if (auto assigned = played.TryAssign(blend, {}); !assigned) {
        return assigned;
    }

    if (auto started = mesh.PlayAnimation(played, state_.IsLooping()); !started) {
        return started;
    }

    put_ = blend;
    putMesh_ = mesh.GetSkinnedAsset().asset;
    loops_ = 0;
    // 새로 시작한 재생은 처음에 있다. 로드하기 전이면 붙을 때 이 자리로 간다.
    return mesh.SetPosition(static_cast<float>(seen_.position), false);
}

void AnimationBlendPreview::GiveBase(SkeletalMeshComponent& mesh) noexcept {
    if (givenBase_ ? *givenBase_ == base_ : base_.IsNull()) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    givenBase_ = base_;
    SoftObjectRef<AnimationClip> clip(allocator_);
    Result<void> given = clip.TryAssign(base_, {});
    if (given) {
        given = mesh.SetPreviewBaseClip(clip);
    }

    if (!given) {
        Log::Warning(LogEditorAnimation,
                     "The preview base clip {Clip} of the animation blend {Asset} could not be "
                     "used ({Error})",
                     base_, args_.asset, ErrorCodeName(given.Error()));
    }
}

Result<void> AnimationBlendPreview::Follow(SkeletalMeshComponent& mesh,
                                           const AnimationBlendPlayStep& step) noexcept {
    Result<void> given = Result<void>::Success();
    if (input_) {
        given = mesh.SetAnimationBlendInput(
            Vec2(static_cast<float>(input_->x), static_cast<float>(input_->y)));
    }

    if (given && step.position) {
        given = mesh.SetPosition(static_cast<float>(*step.position), false);
        // 자리만으로는 캐릭터가 지나온 길을 알 수 없다.
        given = given ? Preview()->ResetCharacter(mesh) : Move(given);
    }

    if (given) {
        given = mesh.SetPlayRate(step.rate);
    }

    // 멈춘 동안 바꾼 반복도 컴포넌트에 가게 늘 부른다. Stop은 반복을 바꾸지 않는다.
    mesh.Play(step.isLooping);
    if (!step.isPlaying) {
        mesh.Stop();
    }

    return given;
}

Result<void> AnimationBlendPreview::See(SkeletalMeshComponent& mesh,
                                        const AnimationBlendPlayStep& step) noexcept {
    const AnimationBlendShared* const blend = mesh.LoadedAnimationBlend();
    Seen now;
    now.position = seen_.position;
    now.hasRootMotion = seen_.hasRootMotion;
    // 메시와 스켈레톤이 다르면 로드했어도 자세가 없다.
    now.isShown = blend != nullptr && mesh.HasClipBinding();
    bool resets = false;
    if (!put_.IsNull()) {
        now.position = static_cast<double>(mesh.Position());
        now.isPlayFailed =
            mesh.LoadedSkinnedMesh() != nullptr && !mesh.IsClipLoadPending() && !now.isShown;
        const int64 loops = mesh.AnimationBlendLoops();
        resets =
            loops != loops_ && Preview()->RootMotion() == AnimationPreviewRootMotion::LoopAndReset;
        loops_ = loops;
    }

    if (now.isShown) {
        const Vec2 smoothed = mesh.SmoothedAnimationBlendInput();
        now.smoothed = Vec2d{static_cast<double>(smoothed.x), static_cast<double>(smoothed.y)};
        now.length = mesh.AnimationBlendLength();
        now.isBaseFailed = blend->additiveType != AdditiveType::None &&
                           mesh.PreviewBaseState() == PreviewBaseClipState::Failed;
        now.hasRootMotion = blend->hasRootMotion;
        resets = resets || (seen_.hasRootMotion && !now.hasRootMotion);
        // 반복하지 않는 재생은 끝에서 컴포넌트가 스스로 멈춘다.
        if (step.isPlaying && !step.isLooping && !mesh.IsPlaying()) {
            state_.Pause();
        }
    }

    seen_ = now;
    return resets ? Preview()->ResetCharacter(mesh) : Result<void>::Success();
}

// --- 화면 ---

AnimationEditState AnimationBlendPreview::EditState() const noexcept {
    AnimationBlendEdits& edits = *args_.edits;
    // 먼저 불러야 나머지가 새 값이다.
    const uint64 revision = edits.Revision();
    return {.revision = revision,
            .isPlayable = SummarizeAnimationBlend(edits.Issues(), edits.Samples().Size()).state ==
                          AnimationBlendState::Ready,
            .isChanging = edits.IsEditing()};
}

void AnimationBlendPreview::Update() noexcept {
    if (Preview() == nullptr) {
        return;
    }

    applied_.Update(EditState());
    PlaceInput();
    ReadBase();
    if (panel_->NeedsUpdate()) {
        panel_->Update();
    }

    ShowMessage();
    if (bar_) {
        scrub_->Update();
        transport_->Update();
    }
}

void AnimationBlendPreview::PlaceInput() noexcept {
    if (!input_) {
        input_ = animation_blend_preview::CenterOf(args_.edits->Axes());
    }
}

void AnimationBlendPreview::ReadBase() noexcept {
    const AnimationEditState state = EditState();
    if (readBase_ && *readBase_ == state.revision) {
        return;
    }

    AssetId own{};
    if (!args_.edits->ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
            [&own](const AnimationBlend& blend) noexcept { own = blend.previewBaseClip.asset; }))) {
        return;
    }

    readBase_ = state.revision;
    if (!own.IsNull()) {
        base_ = own;
    } else if (state.isPlayable) {
        // 문제가 있는 동안에는 앞의 판이 돈다. 표본을 모두 지웠다고 그 바탕까지 바꾸지 않는다.
        base_ = args_.edits->FindBaseClip();
    }
}

void AnimationBlendPreview::ShowMessage() noexcept {
    // 장면이 없으면 viewport가 그 까닭을 보인다.
    if (!panel_->HasScene()) {
        return;
    }

    const AnimationBlendEdits& edits = *args_.edits;
    const AnimationBlendPreviewMessage message = ChooseAnimationBlendPreviewMessage(
        {.mesh = panel_->Meshes().State(),
         .isMeshFailed = panel_->IsMeshFailed(),
         .blend = SummarizeAnimationBlend(edits.Issues(), edits.Samples().Size()).state,
         .isShown = seen_.isShown,
         .isPlayFailed = seen_.isPlayFailed,
         .isBaseFailed = seen_.isBaseFailed,
         .unshown = applied_.WhyNoPreview(),
         .isUpdateFailed = applied_.HasFailed()});
    if (message == message_) {
        return;
    }

    message_ = message;
    panel_->ShowMessage(AnimationBlendPreviewMessageText(message), IsCenterMessage(message));
}

void AnimationBlendPreview::SetInput(Vec2d input) noexcept {
    if (math::IsFinite(input.x) && math::IsFinite(input.y)) {
        input_ = input;
    }
}

// --- 재생 ---

bool AnimationBlendPreview::CanPlay() const noexcept {
    return panel_ && panel_->HasScene();
}

void AnimationBlendPreview::SetPlaying(bool isPlaying) noexcept {
    if (isPlaying) {
        Play(state_.Direction());
    } else {
        state_.Pause();
    }
}

void AnimationBlendPreview::Play(AnimationPreviewDirection direction) noexcept {
    state_.Play(direction, Position());
}

void AnimationBlendPreview::StepForward() noexcept {
    if (CanSeek()) {
        state_.Step(1);
    }
}

void AnimationBlendPreview::StepBackward() noexcept {
    if (CanSeek()) {
        state_.Step(-1);
    }
}

void AnimationBlendPreview::Restart() noexcept {
    const bool wasPlaying = IsPlaying();
    Seek(state_.Direction() == AnimationPreviewDirection::Forward ? 0.0 : 1.0);
    SetPlaying(wasPlaying);
}

void AnimationBlendPreview::ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept {
    speed_.Choose(choice);
    // 고를 수 있는 빠르기는 모두 0보다 크다.
    (void)state_.SetSpeed(speed_.Value());
}

Result<void> AnimationBlendPreview::SetCustomSpeed(double speed) noexcept {
    auto chosen = speed_.SetCustom(speed);
    return chosen ? state_.SetSpeed(speed_.Value()) : Move(chosen);
}

void AnimationBlendPreview::ShowPostProcess(bool isShown) noexcept {
    isPostProcessShown_ = isShown;
}

bool AnimationBlendPreview::CanSeek() const noexcept {
    return CanPlay() && seen_.isShown && seen_.length > 0.0;
}

double AnimationBlendPreview::Position() const noexcept {
    return state_.Position(seen_.position, seen_.length);
}

void AnimationBlendPreview::Seek(double position) noexcept {
    if (CanSeek()) {
        state_.Seek(position);
    }
}

void AnimationBlendPreview::SetLooping(bool isLooping) noexcept {
    state_.SetLooping(isLooping);
}

Text AnimationBlendPreview::PositionText() const noexcept {
    using namespace animation_blend_preview;
    if (!seen_.isShown) {
        return Text();
    }

    if (!(seen_.length > 0.0)) {
        return Text(SingleFrameText);
    }

    return PositionFormat.Format({{"Position", SecondsText(Position() * seen_.length, allocator_)},
                                  {"Length", SecondsText(seen_.length, allocator_)}});
}

Text AnimationBlendPreview::PositionToolTip() const noexcept {
    return seen_.isShown && !(seen_.length > 0.0)
               ? Text(animation_blend_preview::SingleFrameToolTip)
               : Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
