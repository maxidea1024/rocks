#include "ShellNavigationBuild.h"

#include "ShellNavigationPreferences.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Localization/Loc.h>
#include <Progress/ProgressHub.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

namespace rocks::editor {

namespace ShellNavigationBuild_cpp {

namespace {

constexpr TextLiteral TitleText = Loc("Shell.Navigation.Title", "Building Navigation");
constexpr TextLiteral RemainingText =
    Loc("Shell.Navigation.Remaining", "Building Navigation ({N, number})");
constexpr TextLiteral CompletedText =
    Loc("Shell.Navigation.Completed", "Navigation building completed.");
constexpr TextLiteral FailedText = Loc("Shell.Navigation.Failed", "Navigation building failed.");
constexpr TextLiteral FailedDetail =
    Loc("Shell.Navigation.FailedDetail",
        "A navmesh could not be built. The output log has the details.");
constexpr TextLiteral CancelledText =
    Loc("Shell.Navigation.Cancelled", "Navigation building cancelled.");

constexpr float NoticeSeconds = 5.0f;

} // namespace

} // namespace ShellNavigationBuild_cpp

ShellNavigationBuild::ShellNavigationBuild(Allocator& allocator,
                                           const ShellNavigationBuildDesc& desc) noexcept
    : allocator_(allocator), desc_(desc), changed_(allocator),
      generation_(desc.levels->Generation()) {
}

ShellNavigationBuild::~ShellNavigationBuild() {
    EndProgress(Outcome::Cancelled);
}

NavigationSystem* ShellNavigationBuild::Navigation() const noexcept {
    World* world = desc_.levels->GetWorld();
    return world == nullptr ? nullptr : world->GetNavigationSystem();
}

NavigationBuildStatus ShellNavigationBuild::Status() const noexcept {
    const NavigationSystem* navigation = Navigation();
    return navigation == nullptr ? NavigationBuildStatus{} : navigation->BuildStatus();
}

NavigationBuildOffReason ShellNavigationBuild::OffReason() const noexcept {
    if (!desc_.levels->IsOpen()) {
        return NavigationBuildOffReason::NoLevel;
    }

    if (isRequested_) {
        return NavigationBuildOffReason::Building;
    }

    if (desc_.tryout->IsTryoutInProgress()) {
        return NavigationBuildOffReason::Tryout;
    }

    if (desc_.levels->IsReadOnly()) {
        return NavigationBuildOffReason::ReadOnlyLevel;
    }

    const NavigationSystem* navigation = Navigation();
    return navigation == nullptr || !navigation->HasNavigation()
               ? NavigationBuildOffReason::Disabled
               : NavigationBuildOffReason::None;
}

void ShellNavigationBuild::Build() noexcept {
    using namespace ShellNavigationBuild_cpp;
    FollowLevel();
    if (OffReason() != NavigationBuildOffReason::None) {
        return;
    }

    // 자동 갱신의 진행 작업은 취소할 수 없으므로 새로 연다.
    EndProgress(Outcome::Completed);
    isAutomaticRunning_ = false;
    if (auto requested = Navigation()->RequestBuild(); !requested) {
        Log::Error(LogEditorFramework, "The navmesh build could not start ({Error})",
                   ErrorCodeName(requested.Error()));
        Notify(FailedText, Outcome::Failed);
        return;
    }

    isRequested_ = true;
    unsavedSince_ = desc_.levels->NavigationCurrentSaves();
    BeginProgress(true);
}

void ShellNavigationBuild::Cancel() noexcept {
    if (!isRequested_) {
        return;
    }

    if (NavigationSystem* navigation = Navigation()) {
        navigation->CancelBuild();
    }

    FinishRequest(Outcome::Cancelled);
}

void ShellNavigationBuild::FollowLevel() noexcept {
    if (generation_ == desc_.levels->Generation()) {
        return;
    }

    // 레벨을 닫으면 짓던 것도 World와 함께 없어진다. 막지 않고 알리지도 않는다.
    generation_ = desc_.levels->Generation();
    isRequested_ = false;
    isAutomaticRunning_ = false;
    isMarkPending_ = false;
    EndProgress(Outcome::Cancelled);
}

void ShellNavigationBuild::PrepareWorldFrame() noexcept {
    if (NavigationSystem* navigation = Navigation()) {
        navigation->SetAutoUpdate(desc_.preferences->UpdatesAutomatically());
        // 시작 요청만 걸렸으면 아직 짓는다. Tryout이 시작하면서 남은 것을 마저 짓고 받아 간다.
        navigation->SetBuildPaused(desc_.tryout->IsTryoutRunning());
    }
}

void ShellNavigationBuild::Tick(double seconds) noexcept {
    FollowLevel();
    NavigationBuildStatus status = Status();
    // 취소를 누른 프레임에 짓기가 끝났으면 끝난 것이다.
    if (isRequested_ && status.building && task_.IsValid() &&
        task_.Token().IsCancellationRequested()) {
        Cancel();
        status = Status();
    }

    if (isRequested_ && !status.building) {
        const NavigationSystem* navigation = Navigation();
        // 짓는 동안 맵의 navigation을 껐으면 지을 것이 없어졌다.
        const bool isDropped = navigation == nullptr || !navigation->HasNavigation();
        FinishRequest(isDropped           ? Outcome::Cancelled
                      : status.incomplete ? Outcome::Failed
                                          : Outcome::Completed);
    }

    if (isRequested_) {
        ShowRemaining(status.remainingTiles);
    } else {
        UpdateAutomaticProgress(status, seconds);
    }

    if (!isMarkPending_ && HasOutgrownSave(status)) {
        isMarkPending_ = true;
        unsavedSince_ = desc_.levels->NavigationCurrentSaves();
    }

    // 짓기를 시작한 뒤의 저장이 남은 것을 마저 지어 담았다. 저장본이 화면과 같다.
    isMarkPending_ = isMarkPending_ && unsavedSince_ == desc_.levels->NavigationCurrentSaves();
    if (isMarkPending_ && !desc_.tryout->IsTryoutInProgress()) {
        isMarkPending_ = !desc_.levels->NoteNavigationRebuilt();
    }

    const bool shows = ShouldShowRebuild(status);
    if (shows != isRebuildShown_) {
        isRebuildShown_ = shows;
        changed_.Broadcast();
    }
}

bool ShellNavigationBuild::HasPendingWork() const noexcept {
    // 요청한 짓기와 자동 갱신이 도는 동안에는 편집 World가 스스로 프레임을 부탁한다. 진행 작업은 그
    // 뒤에도 끝내야 한다.
    if (generation_ != desc_.levels->Generation() || isRequested_ || isMarkPending_ ||
        task_.IsValid()) {
        return true;
    }

    const NavigationBuildStatus status = Status();
    return ShouldShowRebuild(status) != isRebuildShown_ || HasOutgrownSave(status);
}

bool ShellNavigationBuild::ShouldShowRebuild(const NavigationBuildStatus& status) const noexcept {
    if (isRequested_ || !desc_.preferences->ShowsUnbuiltMessage() ||
        desc_.tryout->IsTryoutInProgress()) {
        return false;
    }

    // 자동 갱신은 바뀐 자리만 짓는다. 형상이 오는 중이면 온 뒤에야 바뀐 자리가 생긴다.
    return status.NeedsFullBuild() ||
           (status.pending && !desc_.preferences->UpdatesAutomatically());
}

bool ShellNavigationBuild::HasOutgrownSave(const NavigationBuildStatus& status) const noexcept {
    return desc_.levels->IsNavigationSavedOutdated() && !status.building && !status.IsOutdated();
}

void ShellNavigationBuild::FinishRequest(Outcome outcome) noexcept {
    using namespace ShellNavigationBuild_cpp;
    isRequested_ = false;
    // 실패로 끝난 진행 작업의 알림은 진행 표시가 낸다.
    const bool isNotified = outcome == Outcome::Failed && task_.IsValid();
    EndProgress(outcome);
    // 실패해도 다른 agent의 navmesh는 바뀌었다.
    isMarkPending_ = isMarkPending_ || outcome != Outcome::Cancelled;
    if (!isNotified) {
        Notify(outcome == Outcome::Completed ? CompletedText
               : outcome == Outcome::Failed  ? FailedText
                                             : CancelledText,
               outcome);
    }
}

void ShellNavigationBuild::UpdateAutomaticProgress(const NavigationBuildStatus& status,
                                                   double seconds) noexcept {
    const bool isRunning = status.pending && status.remainingTiles != 0 &&
                           desc_.preferences->UpdatesAutomatically() &&
                           !desc_.tryout->IsTryoutRunning();
    if (!isRunning) {
        isAutomaticRunning_ = false;
        if (task_.IsValid() && seconds - automaticEnd_ >= AutomaticProgressLinger) {
            EndProgress(Outcome::Completed);
        } else {
            ShowRemaining(0);
        }

        return;
    }

    automaticEnd_ = seconds;
    if (!isAutomaticRunning_) {
        isAutomaticRunning_ = true;
        isAutomaticShown_ = task_.IsValid();
        automaticStart_ = seconds;
    }

    if (!isAutomaticShown_ && seconds - automaticStart_ >= AutomaticProgressDelay) {
        isAutomaticShown_ = true;
        BeginProgress(false);
    }

    ShowRemaining(status.remainingTiles);
}

void ShellNavigationBuild::BeginProgress(bool cancellable) noexcept {
    using namespace ShellNavigationBuild_cpp;
    const Text title(TitleText);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Background;
    desc.cancel = cancellable ? ProgressCancel::UserCancellable : ProgressCancel::NotCancellable;
    shownTiles_ = 0;
    auto begun = ProgressHub::Get().Begin(desc);
    if (begun) {
        task_ = Move(begun.Value());
        return;
    }

    // 진행 중계를 켜지 않은 호스트(시험·도구)는 정상 구성이다.
    if (begun.Error() != ErrorCode::NotReady && !isProgressWarned_) {
        isProgressWarned_ = true;
        Log::Warning(LogEditorFramework,
                     "The navigation build progress could not start ({Error}); builds run without "
                     "progress",
                     ErrorCodeName(begun.Error()));
    }
}

void ShellNavigationBuild::ShowRemaining(uint32 tiles) noexcept {
    using namespace ShellNavigationBuild_cpp;
    if (!task_.IsValid() || tiles == shownTiles_) {
        return;
    }

    shownTiles_ = tiles;
    // 아직 세지 못했거나 다 지었으면 수를 보이지 않는다.
    const Text message = tiles == 0
                             ? Text(TitleText)
                             : Text::Format(RemainingText, {{"N", static_cast<int64>(tiles)}});
    if (auto set = task_.SetMessage(message); !set && !isProgressWarned_) {
        isProgressWarned_ = true;
        Log::Warning(LogEditorFramework,
                     "The navigation build progress message could not change ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void ShellNavigationBuild::EndProgress(Outcome outcome) noexcept {
    using namespace ShellNavigationBuild_cpp;
    if (!task_.IsValid()) {
        return;
    }

    Result<void> finished = Result<void>::Success();
    switch (outcome) {
    case Outcome::Completed:
        finished = task_.Finish(ProgressOutcome::Succeeded);
        break;
    case Outcome::Failed:
        finished = task_.Finish(ProgressOutcome::Failed, Text(FailedDetail));
        break;
    case Outcome::Cancelled:
        finished = task_.Finish(ProgressOutcome::Cancelled);
        break;
    }

    if (!finished && finished.Error() != ErrorCode::ShuttingDown) {
        Log::Warning(LogEditorFramework, "The navigation build progress could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }

    task_ = ProgressTaskHandle();
}

void ShellNavigationBuild::Notify(const TextLiteral& text, Outcome outcome) noexcept {
    using namespace ShellNavigationBuild_cpp;
    ui::NotificationInfo info(allocator_);
    info.text = Text(text);
    info.expireDuration = NoticeSeconds;
    if (outcome == Outcome::Completed) {
        info.defaultState = ui::NotificationCompletionState::Success;
    } else if (outcome == Outcome::Failed) {
        info.subText = Text(FailedDetail);
        info.defaultState = ui::NotificationCompletionState::Fail;
    }

    (void)desc_.notifications->Add(Move(info));
}

} // namespace rocks::editor
