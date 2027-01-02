#include "ShellFolderSaving.h"

#include "ShellExitPrompts.h"
#include "ShellSaveContent.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <UiFramework/Application/Commands.h>

// 셸 폴더 저장이다(Docs/Design/RocksStrata 36장 36.3절 13).
namespace rocks::editor {

namespace {

// path(논리 경로)가 folders 가운데 하나의 아래(자신은 아님)인지다. 대소문자는 가리지 않는다.
bool IsPathInSavedFolders(Span<const StringView> folders, StringView path) noexcept {
    for (const StringView folder : folders) {
        if (path.ByteCount() > folder.ByteCount() + 1 &&
            path.StartsWith(folder, StringComparison::IgnoreAsciiCase) &&
            path.Data()[folder.ByteCount()] == '/') {
            return true;
        }
    }

    return false;
}

} // namespace

ShellFolderSaving::ShellFolderSaving(Allocator& allocator, ShellSaveContent* content,
                                     const EditorLevelSession& level,
                                     SaveLevelCallback&& saveLevel) noexcept
    : allocator_(allocator), content_(content), level_(level), saveLevel_(Move(saveLevel)) {
}

ShellFolderSaving::~ShellFolderSaving() noexcept {
    if (commands_ != nullptr) {
        (void)commands_->Unmap(MainFrameSaveAllCommand);
        (void)commands_->Unmap(MainFrameChooseFilesToSaveCommand);
    }
}

Result<void> ShellFolderSaving::BindCommands(ui::CommandList& commands) noexcept {
    if (commands_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ShellFolderSaving* self = this;
    auto mapped = commands.Map(
        MainFrameSaveAllCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { (void)self->SaveAll(); })});
    if (!mapped) {
        return mapped;
    }

    mapped = commands.Map(MainFrameChooseFilesToSaveCommand,
                          {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                               // 물음이 저장까지 한다. 이어서 할 일은 없다.
                               self->ConfirmSaveDirty(Continuation::CreateLambda([]() noexcept {}));
                           })});
    if (!mapped) {
        (void)commands.Unmap(MainFrameSaveAllCommand);
        return mapped;
    }

    commands_ = &commands;
    return mapped;
}

bool ShellFolderSaving::SaveAll() noexcept {
    // 빈 폴더 이름은 모든 논리 경로의 위다("/Game/...", 플러그인 마운트).
    const StringView everywhere[] = {StringView()};
    return SaveUnder(everywhere);
}

void ShellFolderSaving::ConfirmSaveDirty(Continuation&& next) noexcept {
    if (prompts_ == nullptr) {
        Log::Error(LogEditorFramework,
                   "The save prompt has no shell prompt chain; the request is canceled");
        return;
    }

    prompts_->ConfirmSave(Move(next));
}

Result<void> ShellFolderSaving::Collect(Span<const StringView> folders, Array<AssetId>& assets,
                                        bool& level, bool& readOnlyLevel) const noexcept {
    level = false;
    readOnlyLevel = false;
    if (content_ != nullptr) {
        Array<SaveContentRow> rows(allocator_);
        if (auto collected = content_->CollectRows(rows); !collected) {
            return collected;
        }

        for (const SaveContentRow& row : rows) {
            if (IsPathInSavedFolders(folders, row.path.View())) {
                if (auto pushed = assets.TryPushBack(row.id); !pushed) {
                    return pushed;
                }
            }
        }
    }

    if (level_.IsOpen() && level_.IsDirty()) {
        String path(allocator_);
        if (!level_.LevelPath(path)) {
            // 색인·패키지 집합 어디에도 경로가 없다(경로 복사의 할당 실패도 같은 거짓이다).
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (IsPathInSavedFolders(folders, path.View())) {
            // 읽기 전용은 저장 대상이 아니다(ShellLevels::CanSave와 같다).
            readOnlyLevel = level_.IsReadOnly();
            level = !readOnlyLevel;
        }
    }

    return Result<void>::Success();
}

bool ShellFolderSaving::HasDirtyUnder(Span<const StringView> folders) const noexcept {
    Array<AssetId> assets(allocator_);
    bool level = false;
    bool readOnlyLevel = false;
    if (auto collected = Collect(folders, assets, level, readOnlyLevel); !collected) {
        Log::Warning(LogEditorFramework,
                     "The dirty content under the folders could not be listed ({Error}); Save All "
                     "stays enabled",
                     ErrorCodeName(collected.Error()));
        return true;
    }

    return level || !assets.IsEmpty();
}

bool ShellFolderSaving::SaveUnder(Span<const StringView> folders) noexcept {
    Array<AssetId> assets(allocator_);
    bool level = false;
    bool readOnlyLevel = false;
    if (auto collected = Collect(folders, assets, level, readOnlyLevel); !collected) {
        Log::Error(LogEditorFramework,
                   "The dirty content under the folders could not be listed ({Error}); nothing was "
                   "saved",
                   ErrorCodeName(collected.Error()));
        return false;
    }

    SaveContentFailure failure;
    Array<AssetId> refused(allocator_);
    if (!assets.IsEmpty()) {
        if (auto saved = content_->SaveSelected(assets.View(), &failure, &refused); !saved) {
            content_->ShowFailure(failure);
            return false;
        }
    }

    if (readOnlyLevel) {
        Log::Warning(LogEditorFramework,
                     "The dirty level under the folders is read-only; it was not saved");
    }

    if (level && !SaveLevel()) {
        // 레벨의 오류 창이 떠 있어 물음을 겹치지 않는다. 다시 저장하면 묻는다.
        if (!refused.IsEmpty()) {
            Log::Warning(LogEditorFramework,
                         "{Count} assets under the folders have missing references and were not "
                         "saved; save again to choose what to do with them",
                         static_cast<uint64>(refused.Size()));
        }

        return false;
    }

    if (refused.IsEmpty()) {
        return true;
    }

    // 이어질 일이 없어 답을 기다리지 않는다.
    content_->AskMissing(refused.View(), failure, {});
    return false;
}

bool ShellFolderSaving::SaveAssets(Span<const AssetId> assets) noexcept {
    if (content_ == nullptr) {
        return true;
    }

    Array<SaveContentRow> rows(allocator_);
    Array<AssetId> dirty(allocator_);
    Result<void> listed = content_->CollectRows(rows);
    for (usize index = 0; listed && index < rows.Size(); ++index) {
        bool isChosen = false;
        for (const AssetId& asset : assets) {
            isChosen |= asset == rows[index].id;
        }

        if (isChosen) {
            listed = dirty.TryPushBack(rows[index].id);
        }
    }

    if (!listed) {
        Log::Error(LogEditorFramework,
                   "The changed assets could not be listed ({Error}); nothing was saved",
                   ErrorCodeName(listed.Error()));
        return false;
    }

    if (dirty.IsEmpty()) {
        return true;
    }

    SaveContentFailure failure;
    Array<AssetId> refused(allocator_);
    if (auto saved = content_->SaveSelected(dirty.View(), &failure, &refused); !saved) {
        content_->ShowFailure(failure);
        return false;
    }

    if (!refused.IsEmpty()) {
        // 이어질 일이 없어 답을 기다리지 않는다.
        content_->AskMissing(refused.View(), failure, {});
        return false;
    }

    return true;
}

bool ShellFolderSaving::SaveLevel() noexcept {
    if (!saveLevel_.IsBound()) {
        Log::Error(LogEditorFramework, "The dirty level under the folders has no save path; it was "
                                       "not saved");
        return false;
    }

    return saveLevel_.Execute();
}

} // namespace rocks::editor
