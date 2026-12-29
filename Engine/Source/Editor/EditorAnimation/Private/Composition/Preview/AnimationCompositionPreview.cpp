#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPreview.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreview.h"
#include "../../Preview/AnimationPreviewAsset.h"
#include "../../Preview/AnimationPreviewKind.h"
#include "../AnimationCompositionEdits.h"
#include "../AnimationCompositionStatus.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace animation_composition_preview {

// World와 로그의 이름이다.
constexpr StringView PreviewName = "AnimationCompositionPreview";
// 미리 보기 에셋의 id를 만드는 이름이다.
constexpr StringView PreviewDomain = "AnimationCompositionEditor.Preview";

constexpr TextLiteral ZeroRateText =
    Loc("AnimationCompositionEditor.Preview.ZeroRate",
        "The Rate Scale of this composition is 0, so its time does not move");

} // namespace animation_composition_preview

AnimationCompositionPreview::AnimationCompositionPreview(Allocator& allocator) noexcept
    : allocator_(allocator), state_(allocator), versions_(allocator),
      player_(allocator, state_, versions_), track_(AnimationCompositionDraft::NoId) {
}

AnimationCompositionPreview::~AnimationCompositionPreview() noexcept {
    Release();
}

Result<void> AnimationCompositionPreview::Build(AnimationCompositionPreviewArgs&& args) noexcept {
    using namespace animation_composition_preview;
    if (args.editor == nullptr || args.edits == nullptr || args.asset.IsNull() ||
        args.editor->details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (panel_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetEditorArgs& editor = *args.editor;
    args_ = Move(args);
    args_.editor = nullptr;
    shaper_ = editor.details.shaper;
    assets_ = editor.details.assets;
    auto panel = SharedPtr<AnimationPreviewPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    // 보이는 줄이 첫 줄이 아니어도 움직임은 첫 줄에서 나온다.
    if (auto built = panel.Value()->Build({.editor = &editor,
                                           .name = PreviewName,
                                           .viewports = args_.viewports,
                                           .skeletons = args_.skeletons,
                                           .moving = RootMotionMode::AnimationCompositionsOnly,
                                           .asset = AnimationPreviewAssetOf<AnimationComposition>(),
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
    Preview()->SetDrive(
        AnimationPreview::Drive::CreateRaw(this, &AnimationCompositionPreview::Advance));
    auto started = applied_.Start(
        {.edits = editor.appliedEdits, .asset = args_.asset, .previewDomain = PreviewDomain},
        EditState());
    if (started) {
        FollowWritten();
    }

    return started;
}

Result<void>
AnimationCompositionPreview::Connect(const SharedPtr<ui::CommandList>& commands) noexcept {
    if (Preview() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (transport_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto transport = UniquePtr<AnimationPreviewTransport>::TryMake(allocator_, allocator_);
    if (!transport) {
        return Result<void>::Failure(transport.Error());
    }

    transport_ = Move(transport.Value());
    auto built = transport_->Build({.shaper = shaper_,
                                    .commands = commands,
                                    .domain = AnimationCompositionEditorCommandDomain,
                                    .kind = AnimationPreviewKind::Timeline,
                                    .control = WeakPtr<AnimationPreviewControl>(
                                        SharedPtr<AnimationPreviewControl>(SharedFromThis()))});
    if (built) {
        panel_->SetShowMenu(commands, AnimationCompositionEditorCommandDomain,
                            AnimationPreviewKind::Timeline);
    }

    return built;
}

void AnimationCompositionPreview::Release() noexcept {
    if (transport_) {
        transport_->Release();
    }

    if (panel_) {
        panel_->Release();
    }

    // 재생하던 컴포넌트가 없어진 뒤다.
    applied_.Stop();
    versions_.Clear();
    args_ = {};
    assets_ = nullptr;
}

SharedPtr<ui::Element> AnimationCompositionPreview::Viewport() const noexcept {
    const AnimationPreview* const preview = Preview();
    return preview != nullptr ? SharedPtr<ui::Element>(preview->Viewport())
                              : SharedPtr<ui::Element>();
}

SharedPtr<ui::Element> AnimationCompositionPreview::PlaybackBar() const noexcept {
    return transport_ ? transport_->Element() : SharedPtr<ui::Element>();
}

// --- 캐릭터의 진행 ---

Result<void> AnimationCompositionPreview::Advance(SkeletalMeshComponent& mesh,
                                                  double seconds) noexcept {
    const bool isRealtime = Preview()->Viewport()->View().IsRealtime();
    const Optional<uint64> written = applied_.WrittenRevision();
    Result<void> done = player_.Prepare(mesh, panel_->NamesOf(mesh),
                                        {.asset = applied_.ShownAsset(),
                                         .written = written,
                                         .database = assets_->Revision(),
                                         .isWritten = written && *written == revision_,
                                         .track = track_,
                                         .isRealtime = isRealtime});
    mesh.SetPostProcessEnabled(isPostProcessShown_);
    const bool hasStarted = player_.HasStarted();
    const AnimationPreviewRootMotion motion = Preview()->RootMotion();
    if (hasStarted && motion != AnimationPreviewRootMotion::Ignore) {
        Result<void> placed = Place(mesh, state_.Place(), false);
        done = done ? Move(placed) : Move(done);
    }

    // 재생하지 못했어도 앞의 재생과 후처리 그래프는 이어진다.
    const bool isPlaying = state_.IsPlaying() && isRealtime;
    Result<void> advanced = panel_->Advance(mesh, {.seconds = state_.AdvanceSeconds(seconds),
                                                   .shownSeconds = isPlaying ? seconds : 0.0,
                                                   .showsEvents = isPlaying});
    done = done ? Move(advanced) : Move(done);
    const Optional<AnimationCompositionPlace> place = player_.Read(mesh);
    if (!place) {
        return done;
    }

    const bool isContinuous = state_.See(*place);
    if (motion == AnimationPreviewRootMotion::LoopAndReset) {
        Result<void> placed = Place(mesh, *place, isContinuous && !hasStarted);
        done = done ? Move(placed) : Move(done);
    }

    return done;
}

Result<void> AnimationCompositionPreview::Place(SkeletalMeshComponent& mesh,
                                                const AnimationCompositionPlace& place,
                                                bool isContinuous) noexcept {
    const auto moved = player_.MovedTo(mesh, place);
    return moved ? Preview()->PlaceCharacter(mesh, moved.Value(), isContinuous)
                 : Result<void>::Failure(moved.Error());
}

// --- 화면 ---

AnimationEditState AnimationCompositionPreview::EditState() noexcept {
    AnimationCompositionEdits& edits = *args_.edits;
    // 먼저 불러야 나머지가 새 값이다.
    revision_ = edits.Revision();
    const AnimationCompositionState state = SummarizeAnimationComposition(edits).state;
    return {.revision = revision_,
            .isPlayable = state == AnimationCompositionState::Ready ||
                          state == AnimationCompositionState::Notice,
            .isChanging = edits.IsEditing()};
}

void AnimationCompositionPreview::Update() noexcept {
    if (Preview() == nullptr) {
        return;
    }

    applied_.Update(EditState());
    FollowWritten();
    if (panel_->NeedsUpdate()) {
        panel_->Update();
    }

    ShowMessage();
    if (transport_) {
        transport_->Update();
    }
}

void AnimationCompositionPreview::FollowWritten() noexcept {
    const Optional<uint64> written = applied_.WrittenRevision();
    if (!written || written == recorded_) {
        return;
    }

    // 원래 에셋을 재생하면 끄는 동안에도 번호가 바뀐다. 놓은 뒤에 한 번 적는다.
    if (args_.edits->IsEditing()) {
        return;
    }

    recorded_ = written;
    if (auto added = versions_.Add(*args_.edits); !added) {
        // 재생은 된다. 고친 뒤에 보던 섹션을 이름이 아니라 시간으로 찾을 뿐이다.
        Log::Warning(LogEditorAnimation,
                     "The sections of {Asset} could not be recorded for its preview ({Error})",
                     args_.asset, ErrorCodeName(added.Error()));
    }
}

void AnimationCompositionPreview::ShowMessage() noexcept {
    // 장면이 없으면 viewport가 그 까닭을 보인다.
    if (!panel_->HasScene()) {
        return;
    }

    const AnimationCompositionPreviewMessage message = ChooseAnimationCompositionPreviewMessage(
        {.mesh = panel_->Meshes().State(),
         .isMeshFailed = panel_->IsMeshFailed(),
         .composition = SummarizeAnimationComposition(*args_.edits).state,
         .isShown = player_.IsShown(),
         .isPlayFailed = player_.HasFailed(),
         .unshown = applied_.WhyNoPreview(),
         .isUpdateFailed = applied_.HasFailed()});
    if (message == message_) {
        return;
    }

    message_ = message;
    panel_->ShowMessage(AnimationCompositionPreviewMessageText(message), IsCenterMessage(message));
}

uint32 AnimationCompositionPreview::ShownTrack() const noexcept {
    if (args_.edits == nullptr || args_.edits->Draft().TrackCount() == 0) {
        return AnimationCompositionDraft::NoId;
    }

    return args_.edits->FindTrack(track_) ? track_ : args_.edits->TrackNumber(0);
}

// --- 재생 ---

bool AnimationCompositionPreview::CanPlay() const noexcept {
    return panel_ && panel_->HasScene();
}

bool AnimationCompositionPreview::CanSeek() const noexcept {
    return CanPlay() && player_.IsShown() && state_.HasContent();
}

Text AnimationCompositionPreview::WhyStill() const noexcept {
    return state_.HasContent() && !state_.CanMove()
               ? Text(animation_composition_preview::ZeroRateText)
               : Text();
}

void AnimationCompositionPreview::SetPlaying(bool isPlaying) noexcept {
    if (isPlaying) {
        state_.Play(state_.Direction());
    } else {
        state_.Pause();
    }
}

void AnimationCompositionPreview::StepForward() noexcept {
    if (CanSeek()) {
        state_.Step(1);
    }
}

void AnimationCompositionPreview::StepBackward() noexcept {
    if (CanSeek()) {
        state_.Step(-1);
    }
}

void AnimationCompositionPreview::ToStart() noexcept {
    if (CanSeek()) {
        state_.ToStart();
    }
}

void AnimationCompositionPreview::ToEnd() noexcept {
    if (CanSeek()) {
        state_.ToEnd();
    }
}

void AnimationCompositionPreview::Restart() noexcept {
    const bool wasPlaying = IsPlaying();
    if (state_.MovesForward()) {
        ToStart();
    } else {
        ToEnd();
    }

    SetPlaying(wasPlaying);
}

void AnimationCompositionPreview::ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept {
    speed_.Choose(choice);
    // 고를 수 있는 빠르기는 모두 0보다 크다.
    (void)state_.SetSpeed(speed_.Value());
}

Result<void> AnimationCompositionPreview::SetCustomSpeed(double speed) noexcept {
    auto chosen = speed_.SetCustom(speed);
    return chosen ? state_.SetSpeed(speed_.Value()) : Move(chosen);
}

Optional<double> AnimationCompositionPreview::Time() const noexcept {
    return CanSeek() ? Optional<double>(static_cast<double>(state_.ShownTime()))
                     : Optional<double>();
}

void AnimationCompositionPreview::SeekTime(double seconds) noexcept {
    // 문서의 길이까지만 간다. 도는 판보다 길면 새 판을 기다린다.
    if (CanPlay()) {
        state_.Seek(math::Min(seconds, args_.edits->Stored().Length()));
    }
}

double AnimationCompositionPreview::Position() const noexcept {
    const double length = static_cast<double>(state_.Length());
    return length > 0.0 ? static_cast<double>(state_.Place().time) / length : 0.0;
}

void AnimationCompositionPreview::Seek(double position) noexcept {
    if (CanSeek()) {
        state_.Seek(position * static_cast<double>(state_.Length()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
