#include "AssetBrowserPanel.h"

#include "../AssetBrowserLog.h"
#include "AssetBrowserRow.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>

namespace rocks::editor {

namespace {

// 폴더 트리 몫이다(나머지는 에셋 목록 — 견본 Content Browser의 원본 패널 비율).
constexpr float FolderTreeShare = 0.25f;
constexpr float AssetListShare = 1.0f - FolderTreeShare;

} // namespace

AssetBrowserPanel::AssetBrowserPanel(Allocator& allocator, EditorAssetSession& session,
                                     ShellAssetEvents& events,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), session_(session), events_(events),
      shaper_(Move(shaper)), model_(allocator), folderSource_(model_, shaper_),
      listSource_(model_, shaper_) {
}

AssetBrowserPanel::~AssetBrowserPanel() noexcept {
    if (subscription_ != 0) {
        events_.Unsubscribe(subscription_);
    }
}

Result<void> AssetBrowserPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Allocator& allocator = allocator_;
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator, allocator);
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator, allocator, folderSource_);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator, allocator, listSource_);
    if (!splitter || !tree || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    splitter.Value()->SetOrientation(ui::StackDirection::Horizontal);
    Result<void> ready = tree.Value()->SetRowHeight(AssetBrowserRowHeight);
    if (ready) {
        ready = list.Value()->SetRowHeight(AssetBrowserRowHeight);
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(tree.Value(), {.value = FolderTreeShare});
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(list.Value(), {.value = AssetListShare});
    }

    if (ready) {
        ready = TryAddChild(splitter.Value());
    }

    if (!ready) {
        return ready;
    }

    splitter_ = splitter.Value();
    tree_ = tree.Value();
    list_ = list.Value();
    AssetBrowserPanel* panel = this;
    tree_->SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([panel]() noexcept { panel->OnFolderSelectionChanged(); }));
    auto subscribed = events_.Subscribe(
        ShellAssetEvents::Listener::CreateLambda([panel](uint64) noexcept { panel->Rebuild(); }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    subscription_ = subscribed.Value();
    initialized_ = true;
    Rebuild();
    return Result<void>::Success();
}

void AssetBrowserPanel::Rebuild() noexcept {
    if (auto rebuilt = model_.Rebuild(session_); !rebuilt) {
        Log::Error(LogAssetBrowser, "The Asset Browser could not list the assets ({Error})",
                   ErrorCodeName(rebuilt.Error()));
    }

    tree_->Refresh();
    // 뿌리는 펼쳐 둔다(UE Content Browser처럼 마운트 바로 아래 폴더가 보인다).
    for (usize at = 0; at < model_.RootCount(); ++at) {
        Expand(model_.RootAt(at));
    }

    SyncSelection();
}

void AssetBrowserPanel::Expand(uint32 folder) noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return;
    }

    if (auto expanded = tree_->SetExpanded(found->viewKey, true); !expanded) {
        Log::Warning(LogAssetBrowser,
                     "Asset Browser folder '{Folder}' could not be expanded ({Error})",
                     found->path.View(), ErrorCodeName(expanded.Error()));
    }
}

void AssetBrowserPanel::SyncSelection() noexcept {
    const uint32 selected = model_.SelectedFolder();
    // 고른 폴더까지 펼친다.
    for (const AssetBrowserFolder* folder = model_.Folder(selected);
         folder != nullptr && folder->parent != AssetBrowserNoFolder;
         folder = model_.Folder(folder->parent)) {
        Expand(folder->parent);
    }

    syncing_ = true;
    tree_->ClearSelection();
    if (const AssetBrowserFolder* folder = model_.Folder(selected)) {
        if (auto marked = tree_->SetItemSelection(folder->viewKey, true); !marked) {
            Log::Warning(LogAssetBrowser,
                         "Asset Browser folder '{Folder}' could not be selected in the tree "
                         "({Error})",
                         folder->path.View(), ErrorCodeName(marked.Error()));
        }
    }

    syncing_ = false;
    list_->ClearSelection();
    list_->Refresh();
}

void AssetBrowserPanel::OnFolderSelectionChanged() noexcept {
    if (syncing_) {
        return;
    }

    const Optional<uint64> key = tree_->SelectedKey();
    const uint32 folder = key ? model_.FindFolderByViewKey(key.Value()) : AssetBrowserNoFolder;
    if (folder == AssetBrowserNoFolder || folder == model_.SelectedFolder()) {
        return;
    }

    if (auto selected = model_.SelectFolder(session_, folder); !selected) {
        Log::Error(LogAssetBrowser, "The Asset Browser could not list the folder ({Error})",
                   ErrorCodeName(selected.Error()));
    }

    list_->ClearSelection();
    list_->Refresh();
}

bool AssetBrowserPanel::SelfCheck() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    const uint32 engine = model_.FindFolderByPath(EngineMount);
    const AssetBrowserFolder* engineFolder = model_.Folder(engine);
    expect(engineFolder != nullptr && engineFolder->parent == AssetBrowserNoFolder,
           "the /Engine folder is a tree root");
    expect(engineFolder != nullptr && tree_->FindIndex(engineFolder->viewKey).IsOk(),
           "the folder tree shows the /Engine folder");

    // 모든 폴더를 펼친 트리에 폴더마다 행이 있다(행 원본·자식 키를 화면 쪽에서 본다).
    const uint32 original = model_.SelectedFolder();
    if (auto expanded = tree_->ExpandAll(); !expanded) {
        expect(false, "the folder tree expands every folder");
    }

    bool rows = true;
    for (usize folder = 0; folder < model_.FolderCount(); ++folder) {
        rows = rows && tree_->FindIndex(model_.Folder(static_cast<uint32>(folder))->viewKey).IsOk();
    }

    expect(rows, "the expanded folder tree has a row for every folder");

    // 폴더마다 트리에서 고르면(사용자 선택과 같은 길) 목록 부품이 그 폴더의 에셋을 순서대로
    // 보인다.
    usize shown = 0;
    bool listed = true;
    for (usize folder = 0; folder < model_.FolderCount(); ++folder) {
        const auto at = static_cast<uint32>(folder);
        tree_->ClearSelection();
        const bool selected = tree_->SetItemSelection(model_.Folder(at)->viewKey, true).IsOk() &&
                              model_.SelectedFolder() == at;
        bool rowsMatch = selected;
        for (usize item = 0; rowsMatch && item < model_.ItemCount(); ++item) {
            auto row = list_->FindIndex(uint64{item} + 1);
            rowsMatch = row && row.Value() == item;
        }

        rowsMatch = rowsMatch && !list_->FindIndex(uint64{model_.ItemCount()} + 1).IsOk();
        if (!rowsMatch) {
            Log::Error(LogAssetBrowser,
                       "Shell self-test check failed: selecting folder '{Folder}' in the tree "
                       "lists its {Count} asset(s) in order",
                       model_.Folder(at)->path.View(), model_.ItemCount());
            listed = false;
        }

        shown += model_.ItemCount();
    }

    expect(listed, "selecting each folder lists its assets");

    // 색인에서 따로 본다: 모든 항목의 디렉터리가 폴더로 있고, 폴더별 수의 합이 전체다.
    AssetIndex& index = session_.Service().Index();
    Array<const AssetIndexEntry*> entries(allocator_);
    bool directories = index.ListUnder(StringView(), true, entries).IsOk();
    for (const AssetIndexEntry* entry : entries) {
        auto path = ParseLogicalPath(allocator_, entry->path.View());
        directories = directories && path &&
                      model_.FindFolderByPath(path.Value().Directory()) != AssetBrowserNoFolder;
    }

    expect(directories, "every indexed asset's directory is a folder in the tree");
    expect(shown == entries.Size(), "every indexed asset is shown in one folder");
    expect(shown != 0, "the engine content has at least one asset");

    // 처음 상태로 돌린다(접고 뿌리만 펼친다).
    tree_->CollapseAll();
    for (usize at = 0; at < model_.RootCount(); ++at) {
        Expand(model_.RootAt(at));
    }

    if (original != AssetBrowserNoFolder) {
        (void)model_.SelectFolder(session_, original);
    }

    SyncSelection();
    return passed;
}

Vec2 AssetBrowserPanel::ComputeDesiredSize(float scale) const noexcept {
    return splitter_ ? splitter_->ComputeDesiredSize(scale) : Vec2{};
}

Result<void> AssetBrowserPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!splitter_) {
        return Result<void>::Success();
    }

    return splitter_->ArrangeIfNeeded(
        GetGeometry().MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
