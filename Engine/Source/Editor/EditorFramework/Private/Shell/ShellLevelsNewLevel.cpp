#include "ShellLevels.h"
#include "ShellTryout.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>

// 셸 레벨 재료의 New Level 몫이다(Docs/Design/RocksStrata 38장 STD206·세부 4 — UE
// FLevelEditorActionCallbacks::NewLevel·FEditorFileUtils::SaveLevelAs의 경로 고르기).
namespace rocks::editor {

namespace {

// New Level 대화상자 제목이다(UE "New Level").
constexpr TextLiteral NewLevelTitleText = Loc("Levels.Dialog.NewLevelTitle", "New Level");
// 고른 경로가 차 있다(대화상자는 색인만 본다 — 별칭·디스크 점유).
constexpr TextLiteral NewLevelTakenText =
    Loc("Levels.Error.PathTaken", "The path ''{Path}'' is already in use.");
// 고른 경로를 확인하지 못했다(색인·별칭·디스크 조회 오류).
constexpr TextLiteral NewLevelCheckFailedText = Loc(
    "Levels.Error.PathCheck", "The path ''{Path}'' could not be checked ({Error}, {Diagnostic}).");
// 열린 레벨을 닫지 못했다.
constexpr TextLiteral NewLevelCloseFailedText =
    Loc("Levels.Error.Close", "The open level could not be closed ({Error}).");
// 열린 레벨이 없을 때 기본 폴더(색인에 있으면 — UE 맵 저장 기본 /Game/Maps)와 그 대신(/Game),
// 기본 이름(Asset Browser 새 레벨 이름 NewLevel — 38.6절 8)이다.
constexpr StringView NewLevelDefaultFolder = "/Game/Maps";
constexpr StringView NewLevelRootFolder = "/Game";
constexpr StringView NewLevelDefaultName = "NewLevel";

// folder가 색인에 있는 폴더인지다.
bool IsIndexedNewLevelFolder(const AssetIndex& index, const LogicalPath& folder) noexcept {
    for (usize at = 0; at < index.FolderCount(); ++at) {
        if (index.FolderAt(at).key.View() == folder.Key()) {
            return true;
        }
    }

    return false;
}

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
    // 열린 레벨이 쓸 수 있는 콘텐츠(/Game·프로젝트 플러그인)면 그 폴더다(UE는 마지막 레벨 폴더 —
    // 엔진 콘텐츠는 쓸 수 없다).
    String opened(allocator_);
    Result<void> chosen = folder.TryAssign(NewLevelRootFolder);
    bool besideOpened = false;
    if (chosen && session_.LevelPath(opened)) {
        const ProjectLayout& layout = assets_.Session().Layout();
        auto parsed = ParseLogicalPath(allocator_, opened.View());
        if (!parsed) {
            Log::Warning(LogEditorFramework,
                         "The open level path '{Path}' could not be read for the new level folder "
                         "({Error})",
                         opened.View(), ErrorCodeName(parsed.Error()));
        } else if (IsEditableContentMount(layout, layout.MountOf(parsed.Value()))) {
            chosen = folder.TryAssign(parsed.Value().Directory());
            besideOpened = true;
        }
    }

    // 아니면 /Game/Maps가 색인에 있을 때 그것, 없으면 /Game이다(세부 4 — 선택기의 조상 대체와
    // 이름 기준 폴더를 맞춘다).
    if (chosen && !besideOpened) {
        auto maps = ParseLogicalPath(allocator_, NewLevelDefaultFolder);
        if (!maps) {
            chosen = Result<void>::Failure(maps.Error());
        } else if (IsIndexedNewLevelFolder(assets_.Session().Service().Index(), maps.Value())) {
            chosen = folder.TryAssign(NewLevelDefaultFolder);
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

    if (IsCloseBlocked()) {
        return Result<void>::Failure(ErrorCode::Busy);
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
            // 물음 전에 점유를 본다(UE SDlgPickAssetPath OK의 DoesPackageExist — 저장 물음을 거친
            // 뒤 거부하지 않는다).
            if (!self->CheckNewLevelPath(path)) {
                return;
            }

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

bool ShellLevels::CheckNewLevelPath(StringView path) noexcept {
    // 대화상자는 색인만 보았다 — 별칭·디스크·그 사이 생긴 에셋을 경로 그대로 다시 본다(조용히
    // 다른 이름으로 만들지 않는다).
    AssetOperationReport report(allocator_);
    auto free = assets_.Session().IsPathAvailable(path, report);
    if (!free) {
        Log::Error(LogEditorFramework,
                   "The new level path '{Path}' could not be checked ({Error}, {Diagnostic})", path,
                   ErrorCodeName(free.Error()), AssetDiagnosticName(report.diagnostic.code));
        ShowError(Text::Format(
            NewLevelCheckFailedText,
            {{"Path", Text::FromValue(path)},
             {"Error", Text::FromValue(ErrorCodeName(free.Error()))},
             {"Diagnostic", Text::FromValue(AssetDiagnosticName(report.diagnostic.code))}}));
        return false;
    }

    if (!free.Value()) {
        Log::Warning(LogEditorFramework, "The new level path '{Path}' is already in use", path);
        ShowError(Text::Format(NewLevelTakenText, {{"Path", Text::FromValue(path)}}));
        return false;
    }

    return true;
}

void ShellLevels::CreateNewLevel() noexcept {
    String path = Move(newLevelPath_);
    newLevelPath_ = String(allocator_);
    // 물음 사이에 생긴 점유를 다시 본다.
    if (!CheckNewLevelPath(path.View())) {
        return;
    }

    if (session_.IsOpen()) {
        // 물음에서 저장했거나 버리기를 골랐다 — 버리고 닫는다.
        if (auto closed = session_.Close(true); !closed) {
            Log::Error(LogEditorFramework, "The open level could not be closed ({Error})",
                       ErrorCodeName(closed.Error()));
            ShowError(Text::Format(NewLevelCloseFailedText,
                                   {{"Error", Text::FromValue(ErrorCodeName(closed.Error()))}}));
            return;
        }
    }

    // 실패는 CreateLevel이 오류 대화상자로 알린다.
    auto created = CreateLevel({.path = path.View(), .choice = AssetNameChoice::Exact});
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
