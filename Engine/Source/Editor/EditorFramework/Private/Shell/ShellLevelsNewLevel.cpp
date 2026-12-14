#include "ShellLevels.h"
#include "ShellTryout.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>

// 셸 레벨 재료의 New Level 몫이다(Docs/Design/RocksStrata 38장 STD206·세부 4 — UE
// FLevelEditorActionCallbacks::NewLevel·FEditorFileUtils::SaveLevelAs의 경로 고르기).
namespace rocks::editor {

namespace {

// New Level 대화상자 제목이다(UE "New Level").
constexpr TextLiteral NewLevelTitleText = Loc("Levels.Dialog.NewLevelTitle", "New Level");
// 고른 경로가 그 사이 찼다(대화상자는 색인만 본다 — 별칭·디스크 점유).
constexpr TextLiteral NewLevelTakenText =
    Loc("Levels.Error.PathTaken", "The path ''{Path}'' is already in use.");
// 열린 레벨이 없을 때 기본 폴더와 기본 이름이다(UE 맵 저장 기본 /Game/Maps, Asset Browser 새 레벨
// 이름 NewLevel — 38.6절 8).
constexpr StringView NewLevelDefaultFolder = "/Game/Maps";
constexpr StringView NewLevelDefaultName = "NewLevel";

} // namespace

bool ShellLevels::IsTryoutRunning() const noexcept {
    return tryout_ != nullptr && tryout_->NeedsFrames();
}

bool ShellLevels::IsChoosingNewLevel() const noexcept {
    return browsing_ != nullptr && browsing_->IsPathDialogOpen();
}

bool ShellLevels::CanNewLevel() const noexcept {
    return anchor_ && browsing_ != nullptr && browsing_->CanOpenPathDialog() && !IsTryoutRunning();
}

Result<void> ShellLevels::NewLevelDefaults(String& folder, String& name) noexcept {
    // 열린 레벨이 있으면 그 폴더다(UE는 마지막 레벨 폴더).
    String opened(allocator_);
    Result<void> chosen = folder.TryAssign(NewLevelDefaultFolder);
    if (chosen && session_.LevelPath(opened)) {
        if (auto parsed = ParseLogicalPath(allocator_, opened.View())) {
            chosen = folder.TryAssign(parsed.Value().Directory());
        }
    }

    String candidate(allocator_);
    if (chosen) {
        chosen = candidate.TryAssign(folder.View());
    }

    if (chosen) {
        chosen = candidate.TryAppend("/");
    }

    if (chosen) {
        chosen = candidate.TryAppend(NewLevelDefaultName);
    }

    // 비운 이름이다(NewLevel, NewLevel1… — 색인·별칭·디스크).
    String free(allocator_);
    AssetOperationReport report(allocator_);
    if (chosen) {
        chosen = assets_.Session().FindFreePath(candidate.View(), {}, free, report);
    }

    if (chosen) {
        auto parsed = ParseLogicalPath(allocator_, free.View());
        chosen =
            parsed ? name.TryAssign(parsed.Value().Name()) : Result<void>::Failure(parsed.Error());
    }

    return chosen;
}

Result<void> ShellLevels::NewLevelDialog() noexcept {
    if (browsing_ != nullptr && browsing_->IsPathDialogOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!CanNewLevel()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String folder(allocator_);
    String name(allocator_);
    if (auto defaults = NewLevelDefaults(folder, name); !defaults) {
        return defaults;
    }

    ShellLevels* self = this;
    return browsing_->OpenPathDialog(
        *anchor_,
        {.title = Text(NewLevelTitleText),
         .mode = PathPickerMode::AssetName,
         .defaultFolder = folder.View(),
         .defaultName = name.View()},
        PathDialogCallback::CreateLambda([self](StringView path) noexcept {
            if (auto kept = self->newLevelPath_.TryAssign(path); !kept) {
                Log::Error(LogEditorFramework, "The new level path could not be kept ({Error})",
                           ErrorCodeName(kept.Error()));
                return;
            }

            // 열린 레벨이 dirty면 물음 뒤에 만든다(UE와 같은 순서 — Cancel이면 만들지 않는다).
            self->ConfirmDiscard(
                Continuation::CreateLambda([self]() noexcept { self->CreateNewLevel(); }));
        }));
}

void ShellLevels::CreateNewLevel() noexcept {
    String path = Move(newLevelPath_);
    newLevelPath_ = String(allocator_);
    // 대화상자는 색인만 보았다 — 별칭·디스크·그 사이 생긴 에셋을 같은 판정으로 다시 본다(조용히
    // 다른 이름으로 만들지 않는다).
    String free(allocator_);
    AssetOperationReport report(allocator_);
    auto checked = assets_.Session().FindFreePath(path.View(), {}, free, report);
    auto requested = ParseLogicalPath(allocator_, path.View());
    auto found = checked ? ParseLogicalPath(allocator_, free.View())
                         : Result<LogicalPath>::Failure(checked.Error());
    if (!requested || !found) {
        const ErrorCode error = !requested ? requested.Error() : found.Error();
        Log::Error(LogEditorFramework,
                   "The new level path '{Path}' could not be checked ({Error}, {Diagnostic})",
                   path.View(), ErrorCodeName(error), AssetDiagnosticName(report.diagnostic.code));
        ShowError(Text::Format(NewLevelTakenText, {{"Path", Text::FromValue(path.View())}}));
        return;
    }

    if (found.Value().Key() != requested.Value().Key()) {
        Log::Warning(LogEditorFramework, "The new level path '{Path}' is already in use",
                     path.View());
        ShowError(Text::Format(NewLevelTakenText, {{"Path", Text::FromValue(path.View())}}));
        return;
    }

    if (session_.IsOpen()) {
        // 물음에서 저장했거나 버리기를 골랐다 — 버리고 닫는다.
        if (auto closed = session_.Close(true); !closed) {
            Log::Warning(LogEditorFramework, "The open level could not be closed ({Error})",
                         ErrorCodeName(closed.Error()));
            return;
        }
    }

    // 실패는 CreateLevel이 오류 대화상자로 알린다.
    auto created = CreateLevel({.path = path.View()});
    if (!created) {
        return;
    }

    // 열린 레벨이 없으므로 물음 없이 연다(실패는 OpenLevel이 오류 대화상자로 알린다 — 사용자가
    // 고른 동작이다).
    if (!OpenLevel(created.Value())) {
        return;
    }

    Log::Info(LogEditorFramework, "Created and opened the new level '{Path}'", path.View());
}

} // namespace rocks::editor
