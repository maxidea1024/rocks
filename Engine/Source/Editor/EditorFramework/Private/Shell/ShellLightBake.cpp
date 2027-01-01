#include "ShellLightBake.h"

#include "ShellLightingPreferences.h"
#include "ShellLightingResults.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <RenderData/ViewDesc.h>
#include <StaticLightingTypes/StaticLightingSettings.generated.h>
#include <StaticLightingTypes/StaticLightingSettings.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace ShellLightBake_cpp {

namespace {

constexpr TextLiteral BusyText =
    Loc("Shell.Lighting.Busy", "Lighting is being built. Cancel the build to continue.");
constexpr TextLiteral LockWaitText =
    Loc("Shell.Lighting.LockWait",
        "The built lighting is saved when the other process finishes using the project.");
constexpr TextLiteral CompletedText = Loc("Shell.Lighting.Completed", "Lighting build completed");
constexpr TextLiteral FailedText = Loc("Shell.Lighting.Failed", "Lighting build failed");
constexpr TextLiteral CancelledText = Loc("Shell.Lighting.Cancelled", "Lighting build cancelled");
constexpr TextLiteral EditBlockedText =
    Loc("Shell.Lighting.EditBlocked", "The edited level cannot be built");
constexpr TextLiteral EditBlockedDetailText =
    Loc("Shell.Lighting.EditBlockedDetail",
        "The lighting is not saved until the problems are fixed or the edit is undone.");
constexpr TextLiteral TimeText = Loc("Shell.Lighting.Time", "Build time: {Time, duration}");

constexpr float NoticeSeconds = 5.0f;
constexpr uint64 NanosecondsPerMillisecond = 1000000;
constexpr uint64 NanosecondsPerTick = 100;

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / static_cast<double>(NanosecondsPerMillisecond);
}

bool SupportsLowQualityLightmaps(config::ConfigContext* settings) noexcept {
    const void* found = settings == nullptr
                            ? nullptr
                            : settings->FindSettings(GeneratedType<StaticLightingSettings>::Id());
    return found == nullptr ||
           static_cast<const StaticLightingSettings*>(found)->supportLowQualityLightmaps;
}

// 걸린 시간이다(언어별 "1:02:03").
Text FormatTime(uint64 nanoseconds) noexcept {
    const TimeSpan span = TimeSpan::FromTicks(static_cast<int64>(nanoseconds / NanosecondsPerTick));
    return Text::Format(TimeText, {{"Time", span}});
}

} // namespace

} // namespace ShellLightBake_cpp

ShellLightBake::ShellLightBake(Allocator& allocator, const ShellLightBakeDesc& desc) noexcept
    : allocator_(allocator), desc_(desc), priority_(allocator), edits_(*desc.levels, *desc.tryout) {
}

ShellLightBake::~ShellLightBake() = default;

LightBakeOffReason ShellLightBake::OffReason() const noexcept {
    if (session_.IsRunning()) {
        return LightBakeOffReason::Building;
    }

    if (!desc_.levels->IsOpen()) {
        return LightBakeOffReason::NoLevel;
    }

    if (desc_.tryout->IsTryoutInProgress()) {
        return LightBakeOffReason::Tryout;
    }

    return desc_.levels->IsReadOnly() ? LightBakeOffReason::ReadOnlyLevel
                                      : LightBakeOffReason::None;
}

void ShellLightBake::Build() noexcept {
    if (OffReason() != LightBakeOffReason::None) {
        return;
    }

    failedTask_ = NoProgressTask;
    isLockWaitShown_ = false;
    nextLockAttempt_ = 0;
    desc_.results->Start();
    auto started = StartSession();
    if (session_.IsRunning()) {
        return;
    }

    // 세션이 시작했으면 오류도 세션의 보고에 있다.
    if (session_.State() == LightBakeState::Finished) {
        Finish(session_.Outcome());
        return;
    }

    LightBakeOutcome refused;
    refused.result = LightBakeResult::Blocked;
    refused.error = started.Error();
    Finish(refused);
}

Result<void> ShellLightBake::StartSession() noexcept {
    using namespace ShellLightBake_cpp;
    auto inputs = UniquePtr<ShellLightBakeInputs>::TryMake(allocator_, allocator_);
    if (!inputs) {
        return Result<void>::Failure(inputs.Error());
    }

    inputs_ = Move(inputs.Value());
    EditorAssetSession& assets = *desc_.assets;
    if (auto opened = inputs_->Open(*desc_.hostProfile); !opened) {
        return opened;
    }

    LightBakeRequest request;
    inputs_->Fill(request);
    request.assets = &assets.Service();
    request.intermediateDirectory = assets.Layout().IntermediateDirectory();
    request.supportLowQualityLightmaps = SupportsLowQualityLightmaps(desc_.settings);
    request.overrides.quality = desc_.preferences->Quality();
    request.preview = desc_.preferences->ShowsPreview();
    request.showsPreviewBars = desc_.preferences->ShowsProgressBars();
    request.followEdits = FollowsEdits();
    request.editDelayMilliseconds = desc_.editDelayMilliseconds;
    request.extraWorkerArguments = desc_.extraWorkerArguments;
    priority_.Reset();
    prioritySent_ = 0;
    editStatus_ = {};
    auto started = session_.Start(*desc_.levels->GetWorld(), request);
    // Start가 끝낸 미룬 편집은 이미 장면에 있다.
    edits_.Start();
    return started;
}

bool ShellLightBake::FollowsEdits() const noexcept {
    return desc_.preferences->ShowsPreview() && desc_.preferences->FollowsEdits();
}

void ShellLightBake::Cancel() noexcept {
    session_.Cancel();
}

bool ShellLightBake::WarnIfBuilding() noexcept {
    if (!session_.IsRunning()) {
        return false;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(ShellLightBake_cpp::BusyText);
    info.expireDuration = ShellLightBake_cpp::NoticeSeconds;
    (void)desc_.notifications->Add(Move(info));
    return true;
}

void ShellLightBake::Tick() noexcept {
    if (!session_.IsRunning()) {
        return;
    }

    // 취소는 Tryout 중에도 끝나고, 취소하는 굽기는 잠금을 받지 않는다. 상태 표시줄에서 누른 취소도
    // 본다.
    if (!session_.IsCancelRequested()) {
        if (desc_.tryout->IsTryoutInProgress()) {
            // 저장하던 것은 Tryout이 끝나면 잇는다.
            if (scope_.IsActive()) {
                return;
            }
        } else if (session_.NeedsLock()) {
            AcquireLock();
        }
    }

    NoteEdits();
    // 실패는 보고에 있다.
    (void)session_.Update(desc_.levels->GetWorld());
    if (!session_.IsRunning()) {
        Finish(session_.Outcome());
        return;
    }

    ShowEditStatus();
    UpdatePreview();
}

void ShellLightBake::NoteEdits() noexcept {
    session_.SetFollowingEdits(FollowsEdits());
    if (edits_.TakeEdited()) {
        session_.NoteEdited();
    }

    session_.SetEditing(edits_.IsEditing());
}

void ShellLightBake::ShowEditStatus() noexcept {
    const LightBakeEditStatus status = session_.EditStatus();
    if (status.restarts != editStatus_.restarts) {
        // 물체의 목록이 바뀌었다.
        priority_.Reset();
    }

    const bool wasBlocked = editStatus_.state == LightBakeEditState::Blocked;
    if (status.state == LightBakeEditState::Blocked) {
        if (!wasBlocked || status.blocks != editStatus_.blocks) {
            desc_.results->ShowBlocked(session_.EditDiagnostics(), status.error);
        }

        // 고쳐도 여전히 구울 수 없는 동안에는 다시 알리지 않는다.
        if (!wasBlocked) {
            NotifyBlocked();
        }
    } else if (wasBlocked) {
        desc_.results->Start();
    }

    editStatus_ = status;
}

void ShellLightBake::NotifyBlocked() noexcept {
    using namespace ShellLightBake_cpp;
    ui::NotificationInfo info(allocator_);
    info.text = Text(EditBlockedText);
    info.subText = Text(EditBlockedDetailText);
    info.expireDuration = NoticeSeconds;
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)desc_.notifications->AddShowMessageLogLink(info, LightingResultsLogId);
    (void)desc_.notifications->Add(Move(info));
}

void ShellLightBake::UpdatePreview() noexcept {
    session_.SetPreviewHidden(!desc_.preferences->ShowsPreview());
    session_.SetPreviewBars(desc_.preferences->ShowsProgressBars());
    // Tryout 중에는 앞에 보낸 목록을 둔다. 편집 viewport를 보고 있지 않을 수 있다.
    render::ViewDesc camera;
    if (session_.State() != LightBakeState::Baking || desc_.tryout->IsTryoutInProgress() ||
        desc_.extensions == nullptr || !desc_.extensions->ReadActiveViewportCamera(camera)) {
        return;
    }

    if (!priority_.Update(session_.PreviewObjects(), camera)) {
        return;
    }

    if (session_.SetPreviewPriority(priority_.Keys())) {
        ++prioritySent_;
    } else {
        // 메모리가 모자랐다. 순서일 뿐이므로 다음 프레임에 다시 한다.
        priority_.Reset();
    }
}

void ShellLightBake::AcquireLock() noexcept {
    using namespace ShellLightBake_cpp;
    const uint64 now = platform::MonotonicNanoseconds();
    if (now < nextLockAttempt_) {
        return;
    }

    auto begun = desc_.assets->BeginWrite();
    if (begun) {
        scope_ = Move(begun.Value());
        if (const auto given = session_.SetLock(scope_.Lock()); !given) {
            // 에셋 세션이 다시 열려 다른 프로젝트의 잠금이 되었다.
            FailToSave(given.Error());
        }

        return;
    }

    if (begun.Error() != ErrorCode::Busy) {
        FailToSave(begun.Error());
        return;
    }

    nextLockAttempt_ = now + desc_.lockRetryMilliseconds * NanosecondsPerMillisecond;
    if (!isLockWaitShown_) {
        isLockWaitShown_ = true;
        Log::Info(LogEditorFramework, "The built lighting waits for the project write lock");
        ui::NotificationInfo info(allocator_);
        info.text = Text(LockWaitText);
        info.expireDuration = NoticeSeconds;
        (void)desc_.notifications->Add(Move(info));
    }
}

void ShellLightBake::FailToSave(ErrorCode error) noexcept {
    Log::Error(LogEditorFramework, "The built lighting cannot be saved ({Error})",
               ErrorCodeName(error));
    session_.Fail(error);
}

void ShellLightBake::Finish(const LightBakeOutcome& outcome) noexcept {
    using namespace ShellLightBake_cpp;
    scope_.End();
    inputs_.Reset();
    failedTask_ = outcome.failedTask;
    if (outcome.longestJob.nanoseconds != 0) {
        Log::Info(LogEditorFramework,
                  "The lighting build restarted {Restarts} times for edits. The longest job on the "
                  "main thread was {Job}: {Ms:.1f} ms, of which {OpenMs:.1f} ms opened assets",
                  outcome.restarts, outcome.longestJob.name,
                  Milliseconds(outcome.longestJob.nanoseconds),
                  Milliseconds(outcome.longestJob.openNanoseconds));
    }

    desc_.results->Finish(outcome);
    ++finished_;
    // 진행 작업이 실패로 끝났으면 진행 표시가 닫을 때까지 남는 알림을 낸다.
    if (failedTask_ == NoProgressTask) {
        NotifyResult(outcome);
    }
}

void ShellLightBake::NotifyResult(const LightBakeOutcome& outcome) noexcept {
    using namespace ShellLightBake_cpp;
    const uint64 time =
        outcome.extractNanoseconds + outcome.bakeNanoseconds + outcome.publishNanoseconds;
    ui::NotificationInfo info(allocator_);
    info.expireDuration = NoticeSeconds;
    switch (outcome.result) {
    case LightBakeResult::Succeeded:
    case LightBakeResult::UpToDate:
        info.text = Text(CompletedText);
        info.subText = FormatTime(time);
        info.defaultState = ui::NotificationCompletionState::Success;
        break;
    case LightBakeResult::Cancelled:
        info.text = Text(CancelledText);
        break;
    case LightBakeResult::Blocked:
    case LightBakeResult::ComputeFailed:
    case LightBakeResult::PublishFailed:
        info.text = Text(FailedText);
        info.defaultState = ui::NotificationCompletionState::Fail;
        break;
    }

    if (desc_.results->ProblemCount() != 0) {
        (void)desc_.notifications->AddShowMessageLogLink(info, LightingResultsLogId);
    }

    (void)desc_.notifications->Add(Move(info));
}

} // namespace rocks::editor
