#include <EditorFramework/Import/ImportProgress.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Progress/ProgressHub.h>

namespace rocks::editor {

namespace {

// 진행 창 제목과 항목 문구다(23.9절 2 — UE AssetTools "Importing"·"Importing \"{0}\"...",
// FReimportManager "Reimporting...").
constexpr TextLiteral ImportProgressTitleText = Loc("Import.Progress.ImportTitle", "Importing");
constexpr TextLiteral ReimportProgressTitleText =
    Loc("Import.Progress.ReimportTitle", "Reimporting...");
constexpr TextLiteral ImportProgressFileText =
    Loc("Import.Progress.ImportFile", "Importing \"{File}\"...");
constexpr TextLiteral ReimportProgressFileText =
    Loc("Import.Progress.ReimportFile", "Reimporting \"{Name}\"...");
// 이 수 이상이면 Cancel을 받는다(UE — 여러 파일 임포트는 늘 취소 가능).
constexpr usize ImportProgressCancellableCount = 2;

} // namespace

ImportProgress::Task::~Task() noexcept {
    if (!handle.IsValid()) {
        return;
    }

    if (auto finished =
            handle.Finish(cancelled ? ProgressOutcome::Cancelled : ProgressOutcome::Succeeded);
        !finished) {
        Log::Warning(LogEditorFramework, "The import progress could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }
}

Optional<ProgressBinding> ImportProgress::Open(Task& task, ImportProgressKind kind, usize total,
                                               usize done, bool& warned,
                                               bool itemCancellable) noexcept {
    if (done >= total) {
        return {};
    }

    const Text title(kind == ImportProgressKind::Reimport ? ReimportProgressTitleText
                                                          : ImportProgressTitleText);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Blocking;
    desc.cancel = total >= ImportProgressCancellableCount || itemCancellable
                      ? ProgressCancel::UserCancellable
                      : ProgressCancel::NotCancellable;
    auto begun = ProgressHub::Get().Begin(desc);
    if (!begun) {
        // hub를 켜지 않은 호스트는 정상 구성이다(23.9절 4).
        if (begun.Error() == ErrorCode::NotReady) {
            Log::Debug(LogEditorFramework,
                       "The progress hub is off; the import runs without progress");
        } else if (!warned) {
            warned = true;
            Log::Warning(LogEditorFramework,
                         "The import progress could not start ({Error}); the import runs without "
                         "progress",
                         ErrorCodeName(begun.Error()));
        }

        return {};
    }

    auto bound = ProgressBinding::Bind(begun.Value().Id(), ProgressBindingRole::Primary);
    task.handle = Move(begun.Value());
    if (bound) {
        return Optional<ProgressBinding>(Move(bound.Value()));
    }

    // 보고가 없으면 UI 펌프가 돌지 않아 창도 Cancel도 없으니 작업을 바로 끝낸다(23.9절 4).
    if (!warned) {
        warned = true;
        Log::Warning(LogEditorFramework,
                     "The import progress could not be reported ({Error}); the import runs without "
                     "progress",
                     ErrorCodeName(bound.Error()));
    }

    if (auto finished = task.handle.Finish(ProgressOutcome::Succeeded); !finished) {
        Log::Warning(LogEditorFramework, "The import progress could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }

    task.handle = ProgressTaskHandle();
    return {};
}

ImportProgress::ImportProgress(ImportProgressKind kind, usize total, usize done, bool& warned,
                               bool itemCancellable) noexcept
    : binding_(Open(task_, kind, total, done, warned, itemCancellable)),
      scope_(static_cast<double>(total)), kind_(kind), remaining_(done < total ? total - done : 0) {
    // 이미 지난 항목들을 한 구간으로 지난다(첫 EnterItem이 끝낸다).
    if (done != 0 && done < total) {
        scope_.EnterStep(static_cast<double>(done));
    }
}

ImportProgress::~ImportProgress() noexcept = default;

void ImportProgress::EnterItem(StringView name) noexcept {
    if (!task_.handle.IsValid()) {
        return;
    }

    const bool reimport = kind_ == ImportProgressKind::Reimport;
    const Text message =
        reimport ? Text::Format(ReimportProgressFileText, {{"Name", Text::FromValue(name)}})
                 : Text::Format(ImportProgressFileText, {{"File", Text::FromValue(name)}});
    scope_.EnterStep(remaining_ != 0 ? 1.0 : 0.0, message);
    remaining_ -= remaining_ != 0 ? 1 : 0;
}

bool ImportProgress::IsCancellationRequested() const noexcept {
    return task_.handle.IsValid() && task_.handle.Token().IsCancellationRequested();
}

} // namespace rocks::editor
