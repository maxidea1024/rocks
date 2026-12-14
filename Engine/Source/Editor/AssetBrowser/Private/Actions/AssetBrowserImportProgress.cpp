#include "AssetBrowserImportProgress.h"

#include "../AssetBrowserLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Progress/ProgressHub.h>

namespace rocks::editor {

namespace {

// 진행 창 제목과 항목 문구다(23.9절 2 — UE AssetTools "Importing"·"Importing \"{0}\"...",
// FReimportManager "Reimporting...").
constexpr TextLiteral ImportProgressTitleText =
    Loc("AssetBrowser.Import.ProgressTitle", "Importing");
constexpr TextLiteral ReimportProgressTitleText =
    Loc("AssetBrowser.Reimport.ProgressTitle", "Reimporting...");
constexpr TextLiteral ImportProgressFileText =
    Loc("AssetBrowser.Import.ProgressFile", "Importing \"{File}\"...");
constexpr TextLiteral ReimportProgressFileText =
    Loc("AssetBrowser.Reimport.ProgressFile", "Reimporting \"{Name}\"...");
// 이 수 이상이면 Cancel을 받는다(UE — 여러 파일 임포트는 늘 취소 가능).
constexpr usize ImportProgressCancellableCount = 2;

} // namespace

AssetBrowserImportProgress::AssetBrowserImportProgress(AssetBrowserActionKind action, usize total,
                                                       usize done, bool& warned) noexcept
    : action_(action) {
    if (done >= total) {
        return;
    }

    if (action != AssetBrowserActionKind::Import && action != AssetBrowserActionKind::Reimport) {
        Log::Error(LogAssetBrowser, "An import progress was asked for a non-import action");
        return;
    }

    const Text title(action == AssetBrowserActionKind::Reimport ? ReimportProgressTitleText
                                                                : ImportProgressTitleText);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Blocking;
    desc.cancel = total >= ImportProgressCancellableCount ? ProgressCancel::UserCancellable
                                                          : ProgressCancel::NotCancellable;
    auto begun = ProgressHub::Get().Begin(desc);
    if (!begun) {
        // hub를 켜지 않은 호스트는 정상 구성이다(23.9절 4).
        if (begun.Error() == ErrorCode::NotReady) {
            Log::Debug(LogAssetBrowser,
                       "The progress hub is off; the import runs without progress");
        } else if (!warned) {
            warned = true;
            Log::Warning(LogAssetBrowser,
                         "The import progress could not start ({Error}); the import runs without "
                         "progress",
                         ErrorCodeName(begun.Error()));
        }

        return;
    }

    task_ = Move(begun.Value());
    auto counter = ProgressCounter::ForTask(task_, total);
    if (!counter) {
        // 보고가 없으면 UI 펌프가 돌지 않아 창도 Cancel도 없으니 작업을 바로 끝낸다(23.9절 4).
        if (!warned) {
            warned = true;
            Log::Warning(LogAssetBrowser,
                         "The import progress counter could not start ({Error}); the import runs "
                         "without progress",
                         ErrorCodeName(counter.Error()));
        }

        if (auto finished = task_.Finish(ProgressOutcome::Succeeded); !finished) {
            Log::Warning(LogAssetBrowser, "The import progress could not finish ({Error})",
                         ErrorCodeName(finished.Error()));
        }

        task_ = ProgressTaskHandle();
        return;
    }

    counter_ = Move(counter.Value());
    if (done > 0) {
        counter_.Add(done);
    }
}

AssetBrowserImportProgress::~AssetBrowserImportProgress() noexcept {
    if (!task_.IsValid()) {
        return;
    }

    // 계수는 작업보다 먼저 놓는다(끝난 작업의 계수가 남지 않게).
    counter_ = ProgressCounter();
    if (auto finished =
            task_.Finish(cancelled_ ? ProgressOutcome::Cancelled : ProgressOutcome::Succeeded);
        !finished) {
        Log::Warning(LogAssetBrowser, "The import progress could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }
}

void AssetBrowserImportProgress::EnterItem(StringView name) noexcept {
    if (!task_.IsValid()) {
        return;
    }

    entered_ = true;
    const bool reimport = action_ == AssetBrowserActionKind::Reimport;
    const Text message =
        reimport ? Text::Format(ReimportProgressFileText, {{"Name", Text::FromValue(name)}})
                 : Text::Format(ImportProgressFileText, {{"File", Text::FromValue(name)}});
    if (auto set = task_.SetMessage(message); !set) {
        Log::Warning(LogAssetBrowser, "The import progress message could not change ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void AssetBrowserImportProgress::FinishItem() noexcept {
    if (!entered_) {
        return;
    }

    entered_ = false;
    counter_.Add();
}

bool AssetBrowserImportProgress::IsCancellationRequested() const noexcept {
    return task_.IsValid() && task_.Token().IsCancellationRequested();
}

} // namespace rocks::editor
