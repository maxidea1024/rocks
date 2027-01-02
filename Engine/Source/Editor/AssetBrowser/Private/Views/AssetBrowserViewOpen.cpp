#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "../AssetEditorMissing.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserMenuRows.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>

// Asset Browser 본체의 열기·만들기 부분이다(Docs/Design/RocksStrata 24.5절 세부 9 — ST9a2b): 에셋
// 두 번 누르기를 셸 종류 등록부(33장 STD146)로 넘기고, Add 메뉴·자산 보기 New Folder를 검사한다
// (33.12절 4 — 새 에셋은 AssetBrowserViewCreate.cpp, 임시 새 폴더·폴더 메뉴는
// AssetBrowserViewFolders.cpp).
namespace rocks::editor {

namespace {

// Add 메뉴 캡처 파일 이름이다(33.12절 6).
constexpr StringView AddMenuCaptureFileName = "AssetBrowserAdd.ppm";
// Add 메뉴에서 소리 묶음을 펼친 캡처다(만들 수 있는 종류가 많아 묶음 구분선까지 본다).
constexpr StringView AddAudioCaptureFileName = "AssetBrowserAddAudio.ppm";
constexpr StringView AddAudioRowText = "Audio";
// self-test가 새 폴더에 붙이는 이름이다(이름 편집 확정 검사).
constexpr StringView SelfTestFolderName = "SelfTestFolder";

} // namespace

void AssetBrowserView::OpenAsset(uint32 item) noexcept {
    if (item >= model_.ItemCount()) {
        return;
    }

    const AssetBrowserItem& entry = model_.ItemAt(item);
    // 이름 짓는 중인 새 에셋 임시 항목은 아직 없다.
    if (entry.pending) {
        return;
    }

    const AssetBrowserType& type = model_.Type(entry.type);
    if (kinds_ == nullptr || !kinds_->CanOpen(type.id)) {
        NotifyAssetEditorMissing(
            allocator_, notifications_,
            AssetEditorMissingText(session_, kinds_, type.id, entry.path.View()),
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

StringView AssetBrowserView::FolderPathAt(uint64 key) const noexcept {
    if (key == 0) {
        const uint32 folder = CurrentFolder();
        return folder == AssetBrowserNoFolder ? StringView() : model_.Folder(folder)->path.View();
    }

    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    return entry.IsValid() && entry.folder ? model_.Folder(entry.index)->path.View() : StringView();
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
        ui::MenuRow* audio = add_->MenuContent() != nullptr
                                 ? FindAssetBrowserMenuRow(*add_->MenuContent(), AddAudioRowText)
                                 : nullptr;
        expect(audio != nullptr && audio->OpenSubMenuFocused(0) &&
                   context.capture.Execute(AddAudioCaptureFileName),
               "the Audio group of the Add menu is captured");
    }

    add_->Close();

    // 자산 보기 New Folder(36장 STD183): 디스크를 건드리지 않는 임시 카드가 골라지고 이름 편집을
    // 연다. 기본 이름으로 확정하면 /Game/NewFolder, 다음 임시 카드는 NewFolder1이다.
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

    const AssetOperationHistory& history = session_.History();
    const usize undoCount = history.UndoCount();
    CreateFolderAt(0, false, 0);
    const uint64 firstKey = folderCreateKey_;
    const uint32 firstFolder = model_.FindFolderByPath(first.View());
    expect(firstKey != 0 && !folderCreateInTree_ && firstFolder != AssetBrowserNoFolder &&
               model_.Folder(firstFolder)->pending && AssetView()->IsSelected(firstKey) &&
               pendingKey_ == firstKey && pendingRename_ && !CanCreateFolderAt(0),
           "New Folder adds a selected temporary /Game/NewFolder card and starts naming it");
    ArrangePendingForSelfTest();
    AssetBrowserAssetRow* row = AssetRowFor(firstKey);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(),
               "the temporary folder card is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(firstKey, AssetBrowserNewFolderName, ui::TextCommitReason::Enter);
    }

    const uint64 madeKey = model_.FindViewKeyByPath(first.View());
    const uint32 madeFolder = model_.FindFolderByPath(first.View());
    expect(folderCreateKey_ == 0 && madeKey != 0 && madeFolder != AssetBrowserNoFolder &&
               !model_.Folder(madeFolder)->pending && AssetView()->IsSelected(madeKey) &&
               CurrentFolder() == game && history.UndoCount() == undoCount,
           "Enter creates /Game/NewFolder, selects it and records no undo step");

    // 다음 임시 카드는 NewFolder1이고, 다른 이름으로 확정하면 그 이름으로 만든다.
    CreateFolderAt(0, false, 0);
    const uint64 secondKey = folderCreateKey_;
    expect(secondKey != 0 && secondKey == model_.FindViewKeyByPath(second.View()),
           "a second New Folder is named NewFolder1");
    ArrangePendingForSelfTest();
    row = AssetRowFor(secondKey);
    editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(),
               "the second temporary folder card is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(secondKey, SelfTestFolderName, ui::TextCommitReason::Enter);
    }

    expect(model_.FindViewKeyByPath(renamed.View()) != 0 &&
               model_.FindViewKeyByPath(second.View()) == 0,
           "committing a typed name creates the folder with that name");
    return passed;
}

} // namespace rocks::editor
