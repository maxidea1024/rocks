#include <EditorFramework/Progress/ItemProgress.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Progress/ProgressHub.h>

namespace rocks::editor {

namespace item_progress_file {

namespace {

// 이 수 이상이면 Cancel을 받는다(UE — 여러 파일 임포트는 늘 취소 가능).
constexpr usize CancellableItemCount = 2;

void WarnOnce(bool& warned, StringView action, ErrorCode error) noexcept {
    if (!warned) {
        warned = true;
        Log::Warning(LogEditorFramework,
                     "The progress window could not {Action} ({Error}); the work runs without it",
                     action, ErrorCodeName(error));
    }
}

void Finish(ProgressTaskHandle& task, ProgressOutcome outcome) noexcept {
    if (auto finished = task.Finish(outcome); !finished) {
        Log::Warning(LogEditorFramework, "The progress window could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }
}

} // namespace

} // namespace item_progress_file

using namespace item_progress_file;

ItemProgress::ItemProgress(const Text& title, usize total, usize done, bool& warned) noexcept {
    if (done >= total) {
        return;
    }

    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Blocking;
    desc.cancel = total >= CancellableItemCount ? ProgressCancel::UserCancellable
                                                : ProgressCancel::NotCancellable;
    auto begun = ProgressHub::Get().Begin(desc);
    if (!begun) {
        // hub를 켜지 않은 호스트는 정상 구성이다(23.9절 4).
        if (begun.Error() == ErrorCode::NotReady) {
            Log::Debug(LogEditorFramework, "The progress hub is off; the work runs without a "
                                           "progress window");
        } else {
            WarnOnce(warned, "open", begun.Error());
        }

        return;
    }

    task_ = Move(begun.Value());
    auto counter = ProgressCounter::ForTask(task_, total);
    if (!counter) {
        // 보고가 없으면 UI 펌프가 돌지 않아 창도 Cancel도 없으니 작업을 바로 끝낸다(23.9절 4).
        WarnOnce(warned, "count the items", counter.Error());
        Finish(task_, ProgressOutcome::Succeeded);
        task_ = ProgressTaskHandle();
        return;
    }

    counter_ = Move(counter.Value());
    if (done > 0) {
        counter_.Add(done);
    }
}

ItemProgress::~ItemProgress() noexcept {
    if (task_.IsValid()) {
        // 계수는 작업보다 먼저 놓는다(끝난 작업의 계수가 남지 않게).
        counter_ = ProgressCounter();
        Finish(task_, cancelled_ ? ProgressOutcome::Cancelled : ProgressOutcome::Succeeded);
    }
}

void ItemProgress::EnterItem(const Text& message) noexcept {
    if (!task_.IsValid()) {
        return;
    }

    entered_ = true;
    if (auto set = task_.SetMessage(message); !set) {
        Log::Warning(LogEditorFramework, "The progress message could not change ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void ItemProgress::FinishItem() noexcept {
    if (entered_) {
        entered_ = false;
        counter_.Add();
    }
}

bool ItemProgress::IsCancellationRequested() const noexcept {
    return task_.IsValid() && task_.Token().IsCancellationRequested();
}

} // namespace rocks::editor
