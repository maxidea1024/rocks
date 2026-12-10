#include "ProgressDisplayModel.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

// 펼침 목록 줄 문구다. DisplayMessage가 제목으로 대체됐으면 비운다(줄이 제목을 이미 보인다).
Text RowMessage(const ProgressTaskView& task) noexcept {
    const Text& message = task.DisplayMessage();
    return &message == &task.title ? Text{} : message.Clone();
}

// 셸이 보이는 최상위 작업이다(Hidden은 받는 쪽이 보이지 않는다 — ProgressReporting 5.1절).
bool IsShownTopLevel(ProgressTaskId parent, ProgressPresentation presentation) noexcept {
    return parent == NoProgressTask && presentation != ProgressPresentation::Hidden;
}

bool IsFailureOutcome(ProgressOutcome outcome) noexcept {
    return outcome == ProgressOutcome::Failed || outcome == ProgressOutcome::Abandoned;
}

} // namespace

ProgressDisplayModel::ProgressDisplayModel(Allocator& allocator) noexcept
    : tracked_(allocator), failures_(allocator), backgroundTasks_(allocator) {
}

Result<void> ProgressDisplayModel::Update(const ProgressSnapshot& snapshot) noexcept {
    failures_.Clear();
    if (snapshot.lostEvents != 0) {
        Log::Warning(LogEditorFramework,
                     "{Count} progress events were lost; a failed task may not be shown",
                     snapshot.lostEvents);
    }

    Result<void> result = Result<void>::Success();
    for (const ProgressEvent& event : snapshot.events) {
        if (auto applied = ApplyEvent(event); !applied && result) {
            result = Move(applied);
        }
    }

    if (auto synced = SyncTracked(snapshot); !synced && result) {
        result = Move(synced);
    }

    SummarizeStatusBar(snapshot);
    return result;
}

usize ProgressDisplayModel::FindTracked(ProgressTaskId id) const noexcept {
    for (usize index = 0; index < tracked_.Size(); ++index) {
        if (tracked_[index].id == id) {
            return index;
        }
    }

    return tracked_.Size();
}

Result<void> ProgressDisplayModel::Track(ProgressTaskId id, const Text& title) noexcept {
    if (FindTracked(id) != tracked_.Size()) {
        return Result<void>::Success();
    }

    auto pushed = tracked_.TryPushBack(TrackedTask{.id = id, .title = title.Clone()});
    if (!pushed) {
        Log::Warning(LogEditorFramework,
                     "Progress task {Task} could not be tracked ({Error}); its failure will not be "
                     "shown",
                     id, ErrorCodeName(pushed.Error()));
    }

    return pushed;
}

Result<void> ProgressDisplayModel::ApplyEvent(const ProgressEvent& event) noexcept {
    if (event.kind == ProgressEventKind::Begin) {
        if (!IsShownTopLevel(event.parent, event.presentation)) {
            return Result<void>::Success();
        }

        return Track(event.id, event.title);
    }

    const usize index = FindTracked(event.id);
    if (index == tracked_.Size()) {
        return Result<void>::Success();
    }

    Result<void> result = Result<void>::Success();
    if (IsFailureOutcome(event.outcome)) {
        result = failures_.TryPushBack(
            ProgressFailureNotice{.title = Move(tracked_[index].title),
                                  .detail = event.detail.IsValid() ? event.detail.Clone() : Text{},
                                  .outcome = event.outcome});
        if (!result) {
            Log::Warning(LogEditorFramework,
                         "The failure of progress task {Task} could not be kept ({Error})",
                         event.id, ErrorCodeName(result.Error()));
        }
    }

    (void)tracked_.TryRemoveAtSwap(index);
    return result;
}

Result<void> ProgressDisplayModel::SyncTracked(const ProgressSnapshot& snapshot) noexcept {
    Result<void> result = Result<void>::Success();
    for (const ProgressTaskView& task : snapshot.tasks) {
        if (IsShownTopLevel(task.parent, task.presentation)) {
            if (auto tracked = Track(task.id, task.title); !tracked && result) {
                result = Move(tracked);
            }
        }
    }

    // 끝 사건 없이 사라진 작업(사건 유실)은 잊는다 — 유실 Warning은 Update가 남겼다.
    for (usize index = tracked_.Size(); index != 0; --index) {
        const ProgressTaskId id = tracked_[index - 1].id;
        bool live = false;
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.id == id) {
                live = true;
                break;
            }
        }

        if (!live) {
            (void)tracked_.TryRemoveAtSwap(index - 1);
        }
    }

    return result;
}

void ProgressDisplayModel::SummarizeStatusBar(const ProgressSnapshot& snapshot) noexcept {
    statusBar_ = StatusBarProgressSummary{};
    backgroundTasks_.Clear();
    hasLiveTasks_ = false;
    bool rowWarned = false;
    const ProgressTaskView* latest = nullptr;
    uint32 incomplete = 0;
    uint32 determinate = 0;
    double fractionSum = 0.0;
    bool delayPassed = false;
    for (const ProgressTaskView& task : snapshot.tasks) {
        if (!IsShownTopLevel(task.parent, task.presentation)) {
            continue;
        }

        hasLiveTasks_ = true;
        if (task.presentation != ProgressPresentation::Background) {
            continue;
        }

        // 펼침 목록 줄이다. 넣지 못하면 그 줄만 빠진다(처음 한 번 Warning).
        auto row = backgroundTasks_.TryPushBack(
            BackgroundTaskRow{.id = task.id,
                              .title = task.title.Clone(),
                              .message = RowMessage(task),
                              .marquee = task.shape == ProgressShape::Indeterminate,
                              .fraction = static_cast<float>(task.fraction),
                              .cancellable = task.cancellable,
                              .cancelRequested = task.cancelRequested});
        if (!row && !rowWarned) {
            rowWarned = true;
            Log::Warning(LogEditorFramework, "A background task row could not be listed ({Error})",
                         ErrorCodeName(row.Error()));
        }

        // 스냅샷은 시작 순이라 마지막이 가장 나중에 시작한 작업이다(UE LastIncompleteTask).
        latest = &task;
        ++incomplete;
        if (task.shape != ProgressShape::Indeterminate) {
            ++determinate;
            fractionSum += task.fraction;
        }

        if (snapshot.takenNanoseconds >= task.startNanoseconds &&
            snapshot.takenNanoseconds - task.startNanoseconds >=
                StatusBarProgressDelayNanoseconds) {
            delayPassed = true;
        }
    }

    if (latest == nullptr || !delayPassed) {
        return;
    }

    statusBar_.visible = true;
    statusBar_.marquee = determinate == 0;
    statusBar_.fraction = determinate == 0
                              ? 0.0f
                              : static_cast<float>(fractionSum / static_cast<double>(determinate));
    statusBar_.message = latest->DisplayMessage().Clone();
    statusBar_.moreCount = incomplete - 1;
}

} // namespace rocks::editor
