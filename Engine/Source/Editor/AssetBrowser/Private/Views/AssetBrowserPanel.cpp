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
        (void)tree_->SetExpanded(FolderKey(model_.RootAt(at)), true);
    }

    SyncSelection();
}

void AssetBrowserPanel::SyncSelection() noexcept {
    const uint32 selected = model_.SelectedFolder();
    // 고른 폴더까지 펼친다.
    for (const AssetBrowserFolder* folder = model_.Folder(selected);
         folder != nullptr && folder->parent != AssetBrowserNoFolder;
         folder = model_.Folder(folder->parent)) {
        (void)tree_->SetExpanded(FolderKey(folder->parent), true);
    }

    syncing_ = true;
    tree_->ClearSelection();
    if (selected != AssetBrowserNoFolder) {
        (void)tree_->SetItemSelection(FolderKey(selected), true);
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
    if (!key || FolderFromKey(key.Value()) == model_.SelectedFolder()) {
        return;
    }

    if (auto selected = model_.SelectFolder(session_, FolderFromKey(key.Value())); !selected) {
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
    expect(engine != AssetBrowserNoFolder && tree_->FindIndex(FolderKey(engine)).IsOk(),
           "the folder tree shows the /Engine folder");

    const uint32 original = model_.SelectedFolder();
    AssetIndex& index = session_.Service().Index();
    Array<const AssetIndexEntry*> entries(allocator_);
    usize shown = 0;
    bool listed = true;
    for (usize folder = 0; folder < model_.FolderCount(); ++folder) {
        entries.Clear();
        const auto at = static_cast<uint32>(folder);
        if (!model_.SelectFolder(session_, at) ||
            !index.ListUnder(model_.Folder(at)->path.View(), false, entries) ||
            model_.ItemCount() != entries.Size()) {
            Log::Error(LogAssetBrowser,
                       "Shell self-test check failed: folder '{Folder}' shows {Shown} asset(s), "
                       "the index lists {Listed}",
                       model_.Folder(at)->path.View(), model_.ItemCount(), entries.Size());
            listed = false;
        }

        shown += model_.ItemCount();
    }

    expect(listed, "every folder shows the assets the index lists directly under it");
    entries.Clear();
    expect(index.ListUnder(StringView(), true, entries).IsOk() && shown == entries.Size(),
           "every indexed asset is shown in one folder");
    expect(shown != 0, "the engine content has at least one asset");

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
