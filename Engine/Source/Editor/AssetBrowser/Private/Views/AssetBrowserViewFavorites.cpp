#include "../AssetBrowserLog.h"
#include "AssetBrowserFavoriteSource.h"
#include "AssetBrowserFolderRow.h"
#include "AssetBrowserSourceArea.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 소스 패널의 Favorites 영역이다(Docs/Design/RocksStrata 22.5.2절).
namespace rocks::editor {

namespace {

constexpr TextLiteral FavoritesText = Loc("AssetBrowser.Favorites", "Favorites");
constexpr TextLiteral FavoritesEmptyText =
    Loc("AssetBrowser.Favorites.Empty", "Right click a folder to add it to your favorites.");
constexpr TextLiteral ShowFavoritesToolTipText =
    Loc("AssetBrowser.Settings.Favorites.ToolTip", "Show the favorite folders in the view?");
constexpr TextLiteral AddFavoriteText = Loc("AssetBrowser.Menu.AddFavorite", "Add To Favorites");
constexpr TextLiteral AddFavoriteToolTipText =
    Loc("AssetBrowser.Menu.AddFavorite.ToolTip",
        "Adds this folder to the favorites section for easy access.");
constexpr TextLiteral RemoveFavoriteText =
    Loc("AssetBrowser.Menu.RemoveFavorite", "Remove From Favorites");
constexpr TextLiteral RemoveFavoriteToolTipText = Loc(
    "AssetBrowser.Menu.RemoveFavorite.ToolTip", "Removes this folder from the favorites section.");

void WarnFavoritesFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

Result<SharedPtr<AssetBrowserSourceArea>> AssetBrowserView::MakeFavoritesArea() noexcept {
    using Made = Result<SharedPtr<AssetBrowserSourceArea>>;
    auto source = SharedPtr<AssetBrowserFavoriteSource>::TryMake(allocator_, *this);
    auto area = SharedPtr<AssetBrowserSourceArea>::TryMake(allocator_, allocator_, shaper_);
    if (!source || !area) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    favoriteSource_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *favoriteSource_);
    if (!tree) {
        return Made::Failure(tree.Error());
    }

    tree.Value()->SetClearsSelectionOnEmptyPress(false);
    tree.Value()->SetHighlightsSelectionAncestors(true);
    AssetBrowserView* self = this;
    auto ready = tree.Value()->SetRowHeight(AssetBrowserFolderRowHeight);
    if (ready) {
        ready = area.Value()->Initialize(
            {.title = FavoritesText,
             .body = tree.Value(),
             .emptyText = FavoritesEmptyText,
             .expanded = preferences_.Values().expandFavorites,
             .onSearch = Delegate<void(StringView)>::CreateLambda(
                 [self](StringView text) noexcept { self->SetFavoriteSearch(text); }),
             .onExpansionChanged = Delegate<void(bool)>::CreateLambda([self](bool open) noexcept {
                 self->ApplyAreaSizing();
                 // 저장하지 못한 까닭은 쓰기가 로그에 남긴다.
                 (void)self->preferences_.SetExpandFavorites(open);
             })});
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    tree.Value()->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            if (self->syncingFolders_) {
                return;
            }

            const Optional<uint64> key = self->favoriteTree_->SelectedKey();
            const uint32 folder =
                key ? self->model_.FindFolderByViewKey(*key) : AssetBrowserNoFolder;
            if (folder != AssetBrowserNoFolder && folder != self->CurrentFolder()) {
                self->Navigate(folder, true);
            }
        }));
    favoriteTree_ = tree.Value();
    favoritesArea_ = area.Value();
    return area;
}

Span<const uint64> AssetBrowserView::ShownFavorites() const noexcept {
    return shownFavorites_.View();
}

void AssetBrowserView::RefreshFavorites() noexcept {
    Array<uint64> keys(allocator_);
    bool anyFavorite = false;
    for (const String& path : favorites_.Folders()) {
        // 지금 없거나 숨긴 폴더는 목록에만 남는다.
        const uint32 folder = model_.FindFolderByPath(path.View());
        if (folder == AssetBrowserNoFolder || !IsFolderVisible(folder)) {
            continue;
        }

        anyFavorite = true;
        if (!favoriteQuery_.IsEmpty() &&
            !FolderLabel(folder).Contains(favoriteQuery_.View(),
                                          StringComparison::IgnoreAsciiCase)) {
            continue;
        }

        WarnFavoritesFailure(keys.TryPushBack(model_.Folder(folder)->viewKey),
                             "list a favorite folder");
    }

    shownFavorites_ = Move(keys);
    favoritesArea_->SetEmpty(!anyFavorite);
    ApplyAreaSizing();

    // 지금 폴더가 즐겨찾기면 그 행을 고른다.
    const uint32 current = CurrentFolder();
    const uint64 key = current != AssetBrowserNoFolder ? model_.Folder(current)->viewKey : 0;
    bool listed = false;
    for (const uint64 shown : shownFavorites_) {
        listed = listed || shown == key;
    }

    syncingFolders_ = true;
    favoriteTree_->Refresh();
    favoriteTree_->ClearSelection();
    if (listed) {
        WarnFavoritesFailure(favoriteTree_->SetItemSelection(key, true),
                             "select the favorite folder");
    }

    syncingFolders_ = false;
}

void AssetBrowserView::SetFavoriteSearch(StringView text) noexcept {
    if (favoriteQuery_.View() == text) {
        return;
    }

    WarnFavoritesFailure(favoriteQuery_.TryAssign(text), "store the favorites search");
    RefreshFavorites();
}

bool AssetBrowserView::ShowsFavorites() const noexcept {
    return favoritesArea_ && favoritesArea_->GetVisibility() != ui::Visibility::Collapsed;
}

void AssetBrowserView::ShowFavoritesArea(bool show) noexcept {
    favoritesArea_->SetVisibility(show ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    ApplyAreaSizing();
}

void AssetBrowserView::ChooseShowFavorites(bool show) noexcept {
    (void)preferences_.SetShowFavorites(show);
    ShowFavoritesArea(show);
}

void AssetBrowserView::SetFavoriteFolders(Span<const uint32> folders, bool isFavorite) noexcept {
    for (const uint32 folder : folders) {
        if (const AssetBrowserFolder* found = model_.Folder(folder)) {
            // 바꾸지 못한 까닭은 로그에 남는다.
            (void)favorites_.Set(found->path.View(), isFavorite);
        }
    }

    // 감춘 채 더하면 보인다(UE SaveAndShowNewFolderFavorites).
    if (isFavorite && !ShowsFavorites()) {
        ChooseShowFavorites(true);
    }

    RefreshFavorites();
}

void AssetBrowserView::AddFavoriteMenu(ui::MenuBuilder& menu, Span<const uint32> folders) noexcept {
    if (folders.IsEmpty()) {
        return;
    }

    // 여럿이면 첫 폴더가 더할지 뺄지를 정한다(UE PathContextMenu).
    AssetBrowserView* self = this;
    const bool listed = favorites_.Contains(model_.Folder(folders[0])->path.View());
    menu.AddEntry(listed ? RemoveFavoriteText : AddFavoriteText,
                  {.execute = Delegate<void()>::CreateLambda([self, listed]() noexcept {
                       self->RebuildIfStale();
                       Array<uint32> targets(self->allocator_);
                       if (self->MenuFolders(targets)) {
                           self->SetFavoriteFolders(targets.View(), !listed);
                       }
                   }),
                   .icon = listed ? ui::icons::StarOutline : ui::icons::Star,
                   .toolTip = Text(listed ? RemoveFavoriteToolTipText : AddFavoriteToolTipText)});
}

void AssetBrowserView::AddShowFavoritesEntry(ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    menu.AddEntry(FavoritesText, {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                      self->ChooseShowFavorites(!self->ShowsFavorites());
                                  }),
                                  .isChecked = Delegate<bool()>::CreateLambda(
                                      [self]() noexcept { return self->ShowsFavorites(); }),
                                  .check = ui::MenuCheckKind::Check,
                                  .toolTip = Text(ShowFavoritesToolTipText)});
}

bool AssetBrowserView::CheckFavorites() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    const uint32 engine = model_.FindFolderByPath(EngineMount);
    if (engine == AssetBrowserNoFolder || !IsFolderVisible(engine)) {
        return passed;
    }

    // 더하면 보이고 빼면 사라진다. 끝에 처음 목록과 보이기로 되돌린다.
    const bool shown = ShowsFavorites();
    const bool listed = favorites_.Contains(EngineMount);
    const uint32 folders[] = {engine};
    const uint64 key = model_.Folder(engine)->viewKey;
    const auto isShown = [this, key]() noexcept {
        for (const uint64 favorite : shownFavorites_) {
            if (favorite == key) {
                return true;
            }
        }

        return false;
    };
    SetFavoriteFolders(folders, true);
    expect(isShown() && ShowsFavorites() && !favoritesArea_->IsEmpty(),
           "a folder can be added to the favorites");
    SetFavoriteSearch("\x7f\x7f no such folder \x7f\x7f");
    expect(!isShown() && !favoritesArea_->IsEmpty(), "the favorites can be searched");
    SetFavoriteSearch(StringView());
    SetFavoriteFolders(folders, false);
    expect(!isShown(), "a folder can be removed from the favorites");
    SetFavoriteFolders(folders, listed);
    ChooseShowFavorites(shown);
    return passed;
}

} // namespace rocks::editor
