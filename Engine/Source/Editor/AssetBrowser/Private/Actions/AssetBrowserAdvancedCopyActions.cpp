#include "AssetBrowserActions.h"

#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

// Asset Browser Advanced Copy 흐름이다(Docs/Design/RocksStrata 36장 36.3절 23): 계획 → 보고
// 대화상자 → 대상 풀기 → 세션 AdvancedCopy 한 번.
namespace rocks::editor {

Result<void> AssetBrowserActions::AdvancedCopy(Span<const StringView> paths,
                                               StringView targetFolder,
                                               DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::AdvancedCopy, rocks::Move(onDone)); !begun) {
        return begun;
    }

    advancedPaths_.Clear();
    advancedTarget_.Clear();
    if (paths.IsEmpty() || !IsAssetBrowserWritablePath(session_.Layout(), targetFolder)) {
        Fail(ErrorCode::InvalidArgument, paths.IsEmpty() ? targetFolder : paths[0]);
        return Result<void>::Success();
    }

    // 입력은 동작이 쥔다(대화상자가 Generate Dependencies를 바꾸면 다시 만든다).
    Result<void> kept = CopyPaths(paths);
    if (kept) {
        kept = advancedTarget_.TryAssign(targetFolder);
    }

    if (kept) {
        kept = advancedPaths_.TryReserve(paths_.Size());
    }

    if (!kept) {
        Fail(kept.Error(), paths[0]);
        return Result<void>::Success();
    }

    for (const String& path : paths_) {
        (void)advancedPaths_.TryPushBack(path.View());
    }

    const AssetIndex& index = session_.Service().Index();
    if (auto built =
            advancedPlan_.Build(index, advancedPaths_.View(), advancedTarget_.View(), true);
        !built) {
        Fail(built.Error(), paths[0]);
        return Result<void>::Success();
    }

    prompter_.ReviewAdvancedCopy(
        {.plan = &advancedPlan_,
         .index = &index,
         .paths = advancedPaths_.View(),
         .targetFolder = advancedTarget_.View()},
        AssetBrowserPrompter::AdvancedCopyCallback::CreateWeakLambda(
            token_, [this](bool ok, StringView find, StringView replace) noexcept {
                AnswerAdvancedCopy(ok, find, replace);
            }));
    return Result<void>::Success();
}

void AssetBrowserActions::AnswerAdvancedCopy(bool ok, StringView find,
                                             StringView replace) noexcept {
    if (!ok) {
        Finish();
        return;
    }

    // 대화상자가 켠 행이 없으면 OK를 끈다(36.6절 39) — 그래도 오면 계약 위반이다.
    if (!advancedPlan_.HasChecked()) {
        Log::Error(LogAssetBrowser,
                   "The Advanced Copy report was accepted with no asset checked; nothing is "
                   "copied");
        Finish();
        return;
    }

    Array<String> sources(allocator_);
    Array<String> targets(allocator_);
    Array<AssetCopyRequest> requests(allocator_);
    if (auto resolved = advancedPlan_.ResolveRequests(session_, find, replace, sources, targets,
                                                      requests, report_);
        !resolved) {
        Fail(resolved.Error(), advancedTarget_.View());
        return;
    }

    if (auto copied = session_.AdvancedCopy(requests.View(), report_); !copied) {
        Fail(copied.Error(), sources.IsEmpty() ? advancedTarget_.View() : sources[0].View());
        return;
    }

    result_.changed = true;
    for (const AssetCopyResult& copy : report_.copied) {
        Log::Info(LogAssetBrowser, "Advanced Copy wrote '{Path}'", copy.path.View());
        if (!AddSelect(copy.path.View())) {
            Log::Warning(LogAssetBrowser, "The copy '{Path}' could not be selected",
                         copy.path.View());
        }
    }

    Finish();
}

} // namespace rocks::editor
