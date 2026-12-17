#include "ShellProgress.h"

#include "StatusBarProgressArea.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Progress/ProgressHub.h>
#include <UiFramework/Notifications/NotificationButtonInfo.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 실패 알림 닫기 단추와 진행 창 제목이다(28장 STD101·STD102).
constexpr TextLiteral ProgressDismissText = Loc("Shell.Progress.Dismiss", "Dismiss");
constexpr TextLiteral ProgressWindowTitleText = Loc("Shell.Progress.WindowTitle", "Working");

// 사유 없는 실패 알림의 보조 글(작업 결과 이름)이다. 원인은 Show Log가 여는 Output Log에 있다.
constexpr TextLiteral OutcomeSucceededText =
    Loc("Shell.Progress.Outcome.Succeeded", "Succeeded", {.note = "Result of a background task."});
constexpr TextLiteral OutcomeFailedText =
    Loc("Shell.Progress.Outcome.Failed", "Failed", {.note = "Result of a background task."});
constexpr TextLiteral OutcomeCancelledText =
    Loc("Shell.Progress.Outcome.Cancelled", "Cancelled", {.note = "Result of a background task."});
constexpr TextLiteral OutcomeAbandonedText =
    Loc("Shell.Progress.Outcome.Abandoned", "Abandoned",
        {.note = "Result of a background task whose owner went away before it finished."});
// enum 밖 값(도달하지 않음)이라 번역하지 않는다.
constexpr TextLiteral OutcomeUnknownText = Invariant("Unknown");

TextLiteral FailureOutcomeText(ProgressOutcome outcome) noexcept {
    switch (outcome) {
    case ProgressOutcome::Succeeded:
        return OutcomeSucceededText;
    case ProgressOutcome::Failed:
        return OutcomeFailedText;
    case ProgressOutcome::Cancelled:
        return OutcomeCancelledText;
    case ProgressOutcome::Abandoned:
        return OutcomeAbandonedText;
    }

    return OutcomeUnknownText;
}

// 두 요약이 같은 표시인지다(문구는 이력 비교 — 같은 작업의 같은 문구면 같다).
bool SameSummary(const StatusBarProgressSummary& a, const StatusBarProgressSummary& b) noexcept {
    return a.visible == b.visible && a.marquee == b.marquee && a.fraction == b.fraction &&
           a.moreCount == b.moreCount && a.message.IsIdentical(b.message);
}

} // namespace

ShellProgress::ShellProgress(Allocator& allocator, EditorNotifications& notifications,
                             StatusBarProgressArea* statusBar) noexcept
    : allocator_(allocator), notifications_(notifications), statusBar_(statusBar),
      added_(allocator), snapshot_(allocator), model_(allocator), kept_(allocator) {
}

ShellProgress::~ShellProgress() noexcept {
    if (statusBar_ != nullptr) {
        statusBar_->ClearTaskSource();
    }

    for (StatusBarProgressArea* area : added_) {
        area->ClearTaskSource();
    }
}

void ShellProgress::Initialize() noexcept {
    if (statusBar_ != nullptr) {
        AttachTaskSource(*statusBar_);
    }
}

Result<void> ShellProgress::AddStatusBar(StatusBarProgressArea& area) noexcept {
    if (&area == statusBar_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (const StatusBarProgressArea* added : added_) {
        if (added == &area) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto pushed = added_.TryPushBack(&area); !pushed) {
        return pushed;
    }

    // 새 창도 지금 상태를 바로 보인다(다음 요약 변화를 기다리지 않는다).
    AttachTaskSource(area);
    area.Apply(applied_);
    area.UpdateList(model_.BackgroundTasks());
    return Result<void>::Success();
}

void ShellProgress::RemoveStatusBar(StatusBarProgressArea& area) noexcept {
    for (usize at = 0; at < added_.Size(); ++at) {
        if (added_[at] == &area) {
            area.ClearTaskSource();
            (void)added_.TryRemoveAt(at);
            return;
        }
    }

    Log::Warning(LogEditorFramework,
                 "A status bar progress area that was not added cannot be removed; it is ignored");
}

void ShellProgress::AttachTaskSource(StatusBarProgressArea& area) noexcept {
    area.SetTaskSource(StatusBarProgressArea::TaskSource::CreateLambda(
                           [this]() noexcept { return model_.BackgroundTasks(); }),
                       StatusBarProgressList::CancelAction::CreateLambda(
                           [this](ProgressTaskId id) noexcept { CancelTask(id); }));
}

bool ShellProgress::Pull() noexcept {
    PruneKept();
    auto taken = ProgressHub::Get().Snapshot(snapshot_, cursor_);
    if (!taken) {
        if (!hubWarned_) {
            hubWarned_ = true;
            Log::Warning(LogEditorFramework,
                         "Task progress cannot be read ({Error}); progress is not shown",
                         ErrorCodeName(taken.Error()));
        }

        return false;
    }

    // 실패는 모델이 Warning으로 남겼다 — 요약과 남은 알림은 그대로 쓴다.
    (void)model_.Update(snapshot_);
    // 요약이 바뀐 때만 옮긴다(프레임마다 글을 다시 묶지 않는다 — self-test가 직접 준 요약도 모델이
    // 바뀔 때까지 남는다).
    const StatusBarProgressSummary& summary = model_.StatusBar();
    if (!SameSummary(summary, applied_)) {
        ApplyStatusBar(summary);
        applied_.visible = summary.visible;
        applied_.marquee = summary.marquee;
        applied_.fraction = summary.fraction;
        applied_.message = summary.message.IsValid() ? summary.message.Clone() : Text{};
        applied_.moreCount = summary.moreCount;
    }

    // 펼친 목록은 프레임마다 맞춘다(막대·문구가 움직인다 — 닫혀 있으면 아무 일 없다).
    if (statusBar_ != nullptr) {
        statusBar_->UpdateList(model_.BackgroundTasks());
    }

    for (StatusBarProgressArea* area : added_) {
        area->UpdateList(model_.BackgroundTasks());
    }

    for (const ProgressFailureNotice& failure : model_.Failures()) {
        Notify(failure);
    }

    return model_.HasLiveTasks();
}

void ShellProgress::ApplyStatusBar(const StatusBarProgressSummary& summary) noexcept {
    if (statusBar_ != nullptr) {
        statusBar_->Apply(summary);
    }

    for (StatusBarProgressArea* area : added_) {
        area->Apply(summary);
    }
}

void ShellProgress::DismissAll() noexcept {
    while (!kept_.IsEmpty()) {
        Dismiss(kept_.Last().key);
    }
}

void ShellProgress::Notify(const ProgressFailureNotice& failure) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = failure.title.Clone();
    info.subText = failure.detail.IsValid() ? failure.detail.Clone()
                                            : Text(FailureOutcomeText(failure.outcome));
    info.defaultState = ui::NotificationCompletionState::Fail;
    // 사람이 닫을 때까지 남는다(UE bKeepOpenOnFailure — 28장 STD101).
    info.fireAndForget = false;
    const uint64 key = nextKey_++;
    auto dismiss = info.buttons.TryPushBack(ui::NotificationButtonInfo{
        .text = ProgressDismissText,
        .toolTip = {},
        .onClicked = Delegate<void()>::CreateLambda([this, key]() noexcept { Dismiss(key); }),
        .visibleIn = ui::NotificationCompletionState::Fail,
        .isVisible = {},
        .isEnabled = {}});
    if (!dismiss) {
        // 닫을 단추가 없으면 남는 알림이 쌓이므로 기본 시간 뒤 사라지게 한다.
        Log::Warning(LogEditorFramework,
                     "The dismiss button of a task failure notification could not be made "
                     "({Error}); the notification expires instead",
                     ErrorCodeName(dismiss.Error()));
        info.fireAndForget = true;
    }

    // 진단 목록이 있는 실패는 Message Log를, 그 밖은 Output Log를 연다(링크는 하나 — d3-D3).
    const StringView messageLog =
        messageLogFinder_.IsBound() ? messageLogFinder_.Execute(failure.task) : StringView();
    if (messageLog.IsEmpty() || !notifications_.AddShowMessageLogLink(info, messageLog)) {
        (void)notifications_.AddShowLogLink(info);
    }
    auto added = notifications_.Add(Move(info));
    if (!added) {
        // 원인은 Add가 Warning으로 남겼다(STD93).
        return;
    }

    if (!dismiss) {
        return;
    }

    if (auto kept = kept_.TryPushBack(
            KeptFailure{.key = key, .item = WeakPtr<ui::NotificationItem>(added.Value())});
        !kept) {
        // 기억하지 못하면 Dismiss가 닿지 않으므로 사라지게 한다.
        Log::Warning(LogEditorFramework,
                     "A task failure notification could not be kept ({Error}); it expires instead",
                     ErrorCodeName(kept.Error()));
        added.Value()->ExpireAndFadeout();
    }
}

void ShellProgress::Dismiss(uint64 key) noexcept {
    for (usize index = 0; index < kept_.Size(); ++index) {
        if (kept_[index].key != key) {
            continue;
        }

        if (SharedPtr<ui::NotificationItem> item = kept_[index].item.Lock()) {
            item->Fadeout();
        }

        (void)kept_.TryRemoveAtSwap(index);
        return;
    }
}

void ShellProgress::AttachWindows(ui::UiWindowSet& windows, SharedPtr<ui::TextShaper> shaper,
                                  const ProgressWindowStyle& style) noexcept {
    windows_ = &windows;
    windowShaper_ = Move(shaper);
    windowStyle_ = style;
    if (auto pumped = ProgressHub::Get().SetUiPump({.pump = &PumpFromHub, .context = this});
        !pumped) {
        Log::Warning(LogEditorFramework,
                     "The progress UI pump could not be set ({Error}); blocking tasks on the UI "
                     "thread show no progress window",
                     ErrorCodeName(pumped.Error()));
        return;
    }

    uiPumpAttached_ = true;
}

void ShellProgress::DetachWindows() noexcept {
    if (uiPumpAttached_) {
        ProgressHub::Get().ClearUiPump();
        uiPumpAttached_ = false;
    }

    CloseWindow();
    windows_ = nullptr;
    windowShaper_.Reset();
}

void ShellProgress::PumpFromHub(void* context) noexcept {
    static_cast<ShellProgress*>(context)->PumpUi();
}

void ShellProgress::PumpUi() noexcept {
    if (windows_ == nullptr) {
        return;
    }

    (void)Pull();
    if (auto pumped = windows_->PumpModalFrame(); !pumped && !pumpWarned_) {
        pumpWarned_ = true;
        Log::Warning(LogEditorFramework,
                     "The progress window could not be drawn during a blocking task ({Error})",
                     ErrorCodeName(pumped.Error()));
    }
}

void ShellProgress::SyncWindow() noexcept {
    if (windows_ == nullptr) {
        return;
    }

    const Span<const ProgressWindowItem> items = model_.WindowItems();
    if (items.IsEmpty()) {
        CloseWindow();
        windowDeferred_ = false;
        return;
    }

    if (window_) {
        window_->Update(items);
        return;
    }

    ui::UiWindow* primary = windows_->Primary();
    if (primary == nullptr) {
        return;
    }

    // 끌기 중에는 모달이 입력을 빼앗아 끌기가 어정쩡하게 남는다 — 끝난 뒤 연다(UE는 열지 않는다).
    ui::Application& app = primary->App();
    if (app.IsDragging(0) || app.IsExternalDragging()) {
        if (!windowDeferred_) {
            windowDeferred_ = true;
            Log::Debug(LogEditorFramework, "The progress window waits for the drag to end");
        }

        return;
    }

    windowDeferred_ = false;
    // 열린 메뉴·콤보는 모달 뒤에 남지 않게 닫는다(시스템 모달과 같다 — UE DismissAllMenus).
    app.DismissPopups();
    if (auto opened = OpenWindow(items); !opened) {
        if (opened.Error() != windowError_) {
            windowError_ = opened.Error();
            Log::Warning(LogEditorFramework,
                         "The progress window could not be opened ({Error}); blocking tasks show "
                         "no progress",
                         ErrorCodeName(opened.Error()));
        }

        return;
    }

    windowError_ = ErrorCode::None;
}

Result<void> ShellProgress::OpenWindow(Span<const ProgressWindowItem> items) noexcept {
    auto view = SharedPtr<ProgressWindowView>::TryMake(
        allocator_, allocator_, windowShaper_, windowStyle_, ProgressCancelText,
        ProgressWindowView::CancelAction::CreateLambda(
            [this](ProgressTaskId id) noexcept { CancelTask(id); }));
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    auto root = view.Value()->Build();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    view.Value()->Update(items);
    auto opened = windows_->AddModalWindow(
        ui::ModalWindowRequest{.title = ProgressWindowTitleText,
                               .size = {},
                               .minSize = {},
                               .maxSize = {},
                               .resizable = false,
                               .onCloseRequested = Delegate<void()>::CreateLambda(
                                   [this]() noexcept { RequestWindowClose(); }),
                               // 창 집합 정리 등으로 CloseModal 없이 빠졌다 — 잊는다(다음 프레임에
                               // 작업이 남아 있으면 다시 연다).
                               .onRemoved = Delegate<void()>::CreateLambda([this]() noexcept {
                                   windowId_ = 0;
                                   window_.Reset();
                               })},
        root.Value(), *windows_->Primary());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    window_ = view.Value();
    windowId_ = opened.Value();
    return Result<void>::Success();
}

void ShellProgress::CloseWindow() noexcept {
    if (windowId_ == 0 || windows_ == nullptr) {
        return;
    }

    if (auto closed = windows_->CloseModalWindow(windowId_); !closed) {
        Log::Warning(LogEditorFramework, "The progress window could not be closed ({Error})",
                     ErrorCodeName(closed.Error()));
    }

    windowId_ = 0;
    window_.Reset();
}

void ShellProgress::RequestWindowClose() noexcept {
    for (const ProgressWindowItem& item : model_.WindowItems()) {
        if (item.cancellable && !item.cancelRequested) {
            CancelTask(item.id);
        }
    }
}

void ShellProgress::CancelTask(ProgressTaskId id) noexcept {
    if (auto requested = ProgressHub::Get().RequestCancel(id); !requested) {
        Log::Warning(LogEditorFramework, "A task could not be cancelled ({Error})",
                     ErrorCodeName(requested.Error()));
    }
}

void ShellProgress::PruneKept() noexcept {
    for (usize index = kept_.Size(); index != 0; --index) {
        if (!kept_[index - 1].item.Lock()) {
            (void)kept_.TryRemoveAtSwap(index - 1);
        }
    }
}

} // namespace rocks::editor
