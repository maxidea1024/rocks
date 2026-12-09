#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetOpenRegistry.h>

// Asset Browser 본체의 열기·만들기 부분이다(Docs/Design/RocksStrata 24.5절 세부 9 — ST9a2b): 에셋
// 두 번 누르기를 셸 여는 쪽 등록부로 넘기고, 문맥 메뉴 "New Level"로 빈 레벨을 만든다.
namespace rocks::editor {

void AssetBrowserView::OpenAsset(uint32 item) noexcept {
    if (item >= model_.ItemCount()) {
        return;
    }

    const AssetBrowserItem& entry = model_.ItemAt(item);
    const AssetBrowserType& type = model_.Type(entry.type);
    if (openers_ == nullptr || !openers_->CanOpen(type.id)) {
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

    if (auto opened = openers_->Open(type.id, found.Value()->id); !opened) {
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
        expect(openers_ != nullptr && openers_->CanOpen(type),
               "the level type has an opener for double-click");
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
