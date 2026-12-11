#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserAssetRow.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/ListView.h>

// Asset Browser 본체의 열기·만들기 부분이다(Docs/Design/RocksStrata 24.5절 세부 9 — ST9a2b): 에셋
// 두 번 누르기를 셸 종류 등록부(33장 STD146)로 넘기고, 문맥 메뉴 "New Level"로 빈 레벨을, "New
// Folder"로 빈 폴더를 만든다(33.12절 4).
namespace rocks::editor {

namespace {

// Add 메뉴 캡처 파일 이름이다(33.12절 6).
constexpr StringView AddMenuCaptureFileName = "AssetBrowserAdd.ppm";
// self-test가 새 폴더에 붙이는 이름이다(이름 편집 확정 검사).
constexpr StringView SelfTestFolderName = "SelfTestFolder";

} // namespace

void AssetBrowserView::OpenAsset(uint32 item) noexcept {
    if (item >= model_.ItemCount()) {
        return;
    }

    const AssetBrowserItem& entry = model_.ItemAt(item);
    const AssetBrowserType& type = model_.Type(entry.type);
    if (kinds_ == nullptr || !kinds_->CanOpen(type.id)) {
        Log::Info(LogAssetBrowser, "No editor is registered for '{Type}': {Path}", type.name.View(),
                  entry.path.View());
        return;
    }

    auto parsed = ParseLogicalPath(allocator_, entry.path.View());
    auto found = parsed ? session_.Service().Index().FindByPath(parsed.Value())
                        : Result<const AssetIndexEntry*>::Failure(parsed.Error());
    if (!found) {
        // 모델은 색인에서 만든다 — 다음 revision 전에 사라진 항목이다.
        Log::Warning(LogAssetBrowser, "The asset '{Path}' is no longer in the index ({Error})",
                     entry.path.View(), ErrorCodeName(found.Error()));
        return;
    }

    if (auto opened = kinds_->Open(type.id, found.Value()->id); !opened) {
        // 실패 대화상자는 여는 쪽이 띄운다.
        Log::Info(LogAssetBrowser, "The asset '{Path}' was not opened ({Error})", entry.path.View(),
                  ErrorCodeName(opened.Error()));
    }
}

bool AssetBrowserView::CanCreateLevelAt(uint64 key) const noexcept {
    if (key == 0) {
        return CanImportInto(ImportFolderPath());
    }

    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    return entry.IsValid() && entry.folder &&
           CanImportInto(model_.Folder(entry.index)->path.View());
}

void AssetBrowserView::CreateLevelAt(uint64 key, uint32 user) noexcept {
    RebuildIfStale();
    if (!CanCreateLevelAt(key)) {
        return;
    }

    // 모델 경로는 다음 Rebuild까지만 유효하다 — 동작이 복사한다.
    StringView folder = ImportFolderPath();
    if (key != 0) {
        folder = model_.Folder(model_.FindEntryByViewKey(key).index)->path.View();
    }

    actionUser_ = user;
    auto started = actions_->CreateLevel(folder, AssetBrowserActions::DoneCallback::CreateRaw(
                                                     this, &AssetBrowserView::OnActionDone));
    if (!started) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not start to create a level ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

StringView AssetBrowserView::FolderPathAt(uint64 key) const noexcept {
    if (key == 0) {
        const uint32 folder = CurrentFolder();
        return folder == AssetBrowserNoFolder ? StringView() : model_.Folder(folder)->path.View();
    }

    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    return entry.IsValid() && entry.folder ? model_.Folder(entry.index)->path.View() : StringView();
}

bool AssetBrowserView::CanCreateFolderAt(uint64 key) const noexcept {
    const StringView path = FolderPathAt(key);
    return !path.IsEmpty() && CanImportInto(path);
}

void AssetBrowserView::CreateFolderAt(uint64 key, uint32 user) noexcept {
    RebuildIfStale();
    if (!CanCreateFolderAt(key)) {
        return;
    }

    // 모델 경로는 다음 Rebuild까지만 유효하다 — 동작이 복사한다.
    actionUser_ = user;
    auto started = actions_->CreateFolder(
        FolderPathAt(key),
        AssetBrowserActions::DoneCallback::CreateRaw(this, &AssetBrowserView::OnActionDone));
    if (!started) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not start to create a folder ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

bool AssetBrowserView::CheckNewFolder(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    const uint32 game = model_.FindFolderByPath(GameMount);
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    if (!expect(game != AssetBrowserNoFolder && engine != AssetBrowserNoFolder && actions_ && add_,
                "the /Game and /Engine folders and the Add button are there for New Folder")) {
        return passed;
    }

    // 켜짐은 임포트와 같다(/Game에서만, All은 꺼짐).
    Navigate(AssetBrowserNoFolder, true);
    expect(!CanCreateFolderAt(0), "New Folder is disabled in All");
    Navigate(engine, true);
    expect(!CanCreateFolderAt(0), "New Folder is disabled in /Engine");
    Navigate(game, true);
    expect(CanCreateFolderAt(0), "New Folder is enabled in /Game");

    // Add 단추 메뉴가 열린다(캡처 — Folder·Get Content·Create Basic Asset 묶음).
    expect(add_->Open().IsOk() && add_->MenuContent() != nullptr, "the Add menu opens");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(AddMenuCaptureFileName), "the Asset Browser Add menu is "
                                                                "captured");
    }

    add_->Close();

    // 만들기: /Game/NewFolder, 다음은 NewFolder1 — 만든 카드를 고르고 이름 편집을 기다린다.
    String first(allocator_);
    String second(allocator_);
    String renamed(allocator_);
    const bool built = first.TryAppend(GameMount).IsOk() && first.TryAppend("/").IsOk() &&
                       first.TryAppend(AssetBrowserNewFolderName).IsOk() &&
                       second.TryAssign(first.View()).IsOk() && second.TryAppend("1").IsOk() &&
                       renamed.TryAppend(GameMount).IsOk() && renamed.TryAppend("/").IsOk() &&
                       renamed.TryAppend(SelfTestFolderName).IsOk();
    if (!expect(built, "the New Folder paths are built")) {
        return passed;
    }

    CreateFolderAt(0, 0);
    const uint64 firstKey = model_.FindViewKeyByPath(first.View());
    expect(firstKey != 0 && AssetView()->IsSelected(firstKey) && pendingKey_ == firstKey &&
               pendingRename_,
           "New Folder makes /Game/NewFolder, selects it and starts renaming");
    CreateFolderAt(0, 0);
    const uint64 secondKey = model_.FindViewKeyByPath(second.View());
    expect(secondKey != 0 && pendingKey_ == secondKey &&
               model_.FindViewKeyByPath(first.View()) != 0,
           "a second New Folder makes /Game/NewFolder1");

    // 배치하면 이름 편집이 열리고, 확정하면 그 폴더 이름이 바뀐다(빈 폴더 이동).
    ArrangePendingForSelfTest();
    AssetBrowserAssetRow* row = AssetRowFor(secondKey);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(),
               "the new folder card is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(secondKey, SelfTestFolderName, ui::TextCommitReason::Enter);
    }

    expect(model_.FindViewKeyByPath(renamed.View()) != 0 &&
               model_.FindViewKeyByPath(second.View()) == 0,
           "committing the name renames the new folder");
    return passed;
}

bool AssetBrowserView::CheckNewLevel() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    const uint32 game = model_.FindFolderByPath(GameMount);
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    if (game == AssetBrowserNoFolder || engine == AssetBrowserNoFolder || !actions_) {
        expect(false, "the /Game and /Engine folders are listed for New Level");
        return false;
    }

    // 켜짐은 임포트와 같다(/Game에서만).
    Navigate(engine, true);
    expect(!CanCreateLevelAt(0), "New Level is disabled in /Engine");
    Navigate(game, true);
    expect(CanCreateLevelAt(0), "New Level is enabled in /Game");

    // 흐름: 만들고(고르기·이름 편집 표지), 레벨 형식에 여는 쪽이 있고(두 번 누르기 연결), undo는
    // 지운다. 물음이 없어 끝남 콜백은 동기다.
    uint32 finished = 0;
    bool renameFirst = false;
    String created(allocator_);
    const bool started =
        actions_
            ->CreateLevel(GameMount, AssetBrowserActions::DoneCallback::CreateLambda(
                                         [&finished, &renameFirst, &created](
                                             const AssetBrowserActionResult& result) noexcept {
                                             ++finished;
                                             renameFirst = result.renameFirst;
                                             if (result.select.Size() == 1) {
                                                 (void)created.TryAssign(result.select[0].View());
                                             }
                                         }))
            .IsOk();
    expect(started && finished == 1 && renameFirst && !created.IsEmpty() && !actions_->IsBusy(),
           "New Level creates a level and starts renaming it");
    RebuildIfStale();
    const AssetBrowserViewEntry entry =
        model_.FindEntryByViewKey(model_.FindViewKeyByPath(created.View()));
    const bool listed = entry.IsValid() && !entry.folder;
    expect(listed, "the new level is listed");
    if (listed) {
        const TypeId type = model_.Type(model_.ItemAt(entry.index).type).id;
        expect(kinds_ != nullptr && kinds_->CanOpen(type), "the level kind opens on double-click");
    }

    expect(
        actions_->Undo(AssetBrowserActions::DoneCallback::CreateLambda(
                           [&finished](const AssetBrowserActionResult&) noexcept { ++finished; }))
                .IsOk() &&
            finished == 2 && !actions_->IsBusy(),
        "Undo removes the new level");
    RebuildIfStale();
    expect(model_.FindViewKeyByPath(created.View()) == 0, "the undone level is no longer listed");
    return passed;
}

} // namespace rocks::editor
