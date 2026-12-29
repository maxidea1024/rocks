#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserCommands.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"
#include "AssetBrowserMenus.h"
#include "AssetBrowserTexts.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>

// Asset Browser 문맥 메뉴다(Docs/Design/RocksStrata 25장 STD82·25.5절 7): 메뉴 등록부의 항목·빈
// 자리·Add 메뉴(33.12절 4)를 이 본체를 문맥 객체로 채우고, 묶음마다 글·켜짐을 지금 고른 것과
// 기록에서 정한다.
namespace rocks::editor {

namespace {

constexpr TextLiteral RenameMenuText = ui::CommonText::Rename;
constexpr TextLiteral DuplicateMenuText = ui::CommonText::Duplicate;
constexpr TextLiteral DeleteMenuText = ui::CommonText::Delete;
constexpr TextLiteral ShowInFolderMenuText =
    Loc("AssetBrowser.Menu.ShowInFolder", "Show in Folder");
constexpr TextLiteral CopyReferenceMenuText =
    Loc("AssetBrowser.Menu.CopyReference", "Copy Reference");
constexpr TextLiteral CopyReferenceToolTipText =
    Loc("AssetBrowser.Menu.CopyReferenceToolTip",
        "Copies reference paths for the selected assets to the clipboard.");
constexpr TextLiteral ImportIntoMenuText = Loc("AssetBrowser.Menu.ImportInto", "Import...");
constexpr TextLiteral ReimportMenuText = Loc("AssetBrowser.Menu.Reimport", "Reimport");
// Add 단추·New Folder 문구다(33.12절 4 — UE SContentBrowser·NewAssetOrClassContextMenu).
constexpr TextLiteral AddText = Loc("AssetBrowser.Add", "Add");
constexpr TextLiteral AddToolTipText =
    Loc("AssetBrowser.AddToolTip", "Create new content in {Folder}...");
constexpr TextLiteral AddCannotWriteText =
    Loc("AssetBrowser.AddCannotWrite", "Cannot write to path {Folder}...");
constexpr TextLiteral ReimportWithNewFileMenuText =
    Loc("AssetBrowser.Menu.ReimportWithNewFile", "Reimport with New File...");

Delegate<bool()> AssetMenuEnabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

// 메뉴의 묶음 이름 차례가 expected와 같은지다(Outline — 목록을 못 얻으면 거짓).
bool AssetMenuSectionsAre(MenuRegistry& registry, Allocator& allocator, StringView menu,
                          const StringView* expected, usize count) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!registry.Outline(menu, outline)) {
        return false;
    }

    usize found = 0;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind != MenuOutlineKind::Section) {
            continue;
        }

        if (found == count || item.name != expected[found]) {
            return false;
        }

        ++found;
    }

    return found == count;
}

} // namespace

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeContextMenu() noexcept {
    if (menus_ == nullptr) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser context menu needs the shell menu registry");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    // 빈 자리면 빈 자리 메뉴, 항목이면 항목 메뉴다(25장 STD82). 고른 것이 모두 에셋이고 공통
    // 종류가 있으면 그 종류 메뉴다(33.11절 3 — 항목 메뉴를 부모로 물려받는다).
    // 폴더 트리에서 열었거나 고른 것이 모두 폴더 카드면 폴더 메뉴다(36장 STD182 — UE
    // FolderContextMenu). 끌어 놓기로 열었으면 끌어 놓기 메뉴다(STD189).
    String kindMenu(allocator_);
    const StringView name = dropMenu_ ? AssetBrowserDragDropContextMenuName
                            : menuFromTree_ || (menuKey_ != 0 && SelectionIsFolders())
                                ? AssetBrowserFolderContextMenuName
                            : menuKey_ == 0               ? AssetBrowserAreaContextMenuName
                            : SelectionKindMenu(kindMenu) ? kindMenu.View()
                                                          : AssetBrowserItemContextMenuName;
    return MakeRegisteredMenu(name, *contextMenu_);
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeAddMenu() noexcept {
    // Add 단추는 지금 폴더 대상이다(33.12절 4 — 빈 자리 메뉴와 같은 묶음).
    if (menus_ == nullptr || !add_) {
        Log::Warning(LogAssetBrowser, "The Asset Browser Add menu needs the shell menu registry");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    menuFromTree_ = false;
    menuKey_ = 0;
    menuUser_ = 0;
    return MakeRegisteredMenu(AssetBrowserAddNewContextMenuName, *add_);
}

Result<SharedPtr<ui::Element>>
AssetBrowserView::MakeRegisteredMenu(StringView name, ui::MenuAnchor& owner) noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, owner);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &owner);
    MenuFillContext fill;
    Result<void> filled = fill.Add(*this);
    menuSelection_ = {};
    menuAssets_.Clear();
    if (filled && menuKey_ != 0 && !menuFromTree_ && !dropMenu_) {
        filled = SelectedAssets(menuAssets_);
        if (filled && !menuAssets_.IsEmpty()) {
            menuSelection_.assets = menuAssets_.View();
            menuSelection_.anchor = contextMenu_;
            menuSelection_.browsing = browsing_;
            menuSelection_.owner = contextMenu_;
            filled = fill.Add(menuSelection_);
        }
    }

    if (filled) {
        filled = menus_->Fill(name, menu, fill);
    }

    if (!filled) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser menu '{Menu}' could not be filled ({Error})", name,
                     ErrorCodeName(filled.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void AssetBrowserView::FillMenuSection(AssetBrowserMenuSection section,
                                       ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    const uint32 user = menuUser_;
    const uint64 key = menuKey_;
    const bool idle = actions_ && !actions_->IsBusy();
    switch (section) {
    case AssetBrowserMenuSection::History: {
        // 빈 자리: 되돌리기 두 항목이다(대상 기록 이름 — 22.5절 ST8a5b 5).
        const AssetOperationHistory& history = session_.History();
        menu.AddEntry(
            AssetBrowserActions::HistoryLabel(allocator_, history.PeekUndo(), true),
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->UndoChange(); }),
             .canExecute = AssetMenuEnabled(idle && history.CanUndo())},
            ShortcutOf(GenericUndoCommand));
        menu.AddEntry(
            AssetBrowserActions::HistoryLabel(allocator_, history.PeekRedo(), false),
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RedoChange(); }),
             .canExecute = AssetMenuEnabled(idle && history.CanRedo())},
            ShortcutOf(GenericRedoCommand));
        break;
    }
    case AssetBrowserMenuSection::NewFolder: {
        // 지금 폴더 안이다(33.12절 4 — 쓸 수 없으면 꺼지고 툴팁이 이유).
        const bool enabled = CanCreateFolderAt(0);
        const StringView path = FolderPathAt(0);
        const Text folder = path.IsEmpty() ? Text(AssetBrowserAllText) : Text::FromValue(path);
        menu.AddEntry(AssetBrowserNewFolderText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->CreateFolderAt(0, false, user); }),
                       .canExecute = AssetMenuEnabled(enabled),
                       .toolTip = Text::Format(enabled ? AssetBrowserNewFolderToolTipText
                                                       : AssetBrowserNewFolderCannotText,
                                               {{"Folder", folder}})});
        break;
    }
    case AssetBrowserMenuSection::GetContent:
        menu.AddEntry(Text::Format(AssetBrowserImportToText,
                                   {{"Folder", Text::FromValue(ImportFolderPath())}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->OpenImportDialog(); }),
                       .canExecute = AssetMenuEnabled(CanImportHere())});
        break;
    case AssetBrowserMenuSection::NewBasicAsset:
        // 만들 수 있는 Basic 종류다(33.12절 5 — 셸 LevelAsset 등).
        FillNewAssetEntries(menu, true, 0);
        break;
    case AssetBrowserMenuSection::NewAdvancedAsset:
        // Basic 밖 범주 하위 메뉴다(없으면 비어 머리글도 보이지 않는다 — 빈 묶음 규칙).
        FillNewAssetEntries(menu, false, 0);
        break;
    case AssetBrowserMenuSection::FolderNew:
    case AssetBrowserMenuSection::FolderOptions:
    case AssetBrowserMenuSection::FolderBulk:
        // 폴더 메뉴다(36장 STD182 — AssetBrowserViewFolders.cpp).
        FillFolderMenuSection(section, menu);
        break;
    case AssetBrowserMenuSection::MoveCopy:
        // 끌어 놓기 메뉴다(36장 STD189 — AssetBrowserViewDrop.cpp).
        FillDropMenu(menu);
        break;
    case AssetBrowserMenuSection::Edit: {
        const AssetBrowserMenuState state = MenuState();
        menu.AddEntry(RenameMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->BeginRename(user); }),
                       .canExecute = AssetMenuEnabled(state.rename)},
                      ShortcutOf(GenericRenameCommand));
        menu.AddEntry(DuplicateMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->DuplicateSelection(user); }),
                       .canExecute = AssetMenuEnabled(state.duplicate)},
                      ShortcutOf(GenericDuplicateCommand));
        menu.AddEntry(DeleteMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DeleteSelection(); }),
                       .canExecute = AssetMenuEnabled(state.remove)},
                      ShortcutOf(GenericDeleteCommand));
        break;
    }
    case AssetBrowserMenuSection::Reimport: {
        const AssetBrowserMenuState state = MenuState();
        // 빈 에셋에 원본을 넣는 항목은 쓸 수 있을 때만 있다(23.5절 7).
        if (state.importInto) {
            menu.AddEntry(ImportIntoMenuText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->ImportIntoSelection(); }),
                           .canExecute = AssetMenuEnabled(idle)});
        }

        menu.AddEntry(ReimportMenuText, {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->ReimportSelection(); }),
                                         .canExecute = AssetMenuEnabled(state.reimport)});
        menu.AddEntry(ReimportWithNewFileMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ReimportSelectionWithNewFile(); }),
                       .canExecute = AssetMenuEnabled(state.reimportWithFile && idle)});
        break;
    }
    case AssetBrowserMenuSection::Explore:
        menu.AddEntry(ShowInFolderMenuText,
                      {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                           const uint64 keys[] = {key};
                           if (auto shown = self->ShowInFolder(keys); !shown) {
                               Log::Warning(LogAssetBrowser,
                                            "The Asset Browser could not show item {Key} in its "
                                            "folder ({Error})",
                                            key, ErrorCodeName(shown.Error()));
                           }
                       })});
        menu.AddEntry(AssetBrowserCopyPathText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, key]() noexcept { self->CopyPath(key); })});
        // 고른 에셋마다 참조 글 한 줄이다(33.11절 4 — 폴더만 고르면 꺼진다).
        {
            String references(allocator_);
            menu.AddEntry(CopyReferenceMenuText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->CopyReferences(); }),
                           .canExecute = AssetMenuEnabled(SelectionReferenceText(references)),
                           .toolTip = CopyReferenceToolTipText});
        }

        // 고른 에셋 전부를 뿌리로 연다(33.14절 4 — UE 에셋 메뉴 Reference Viewer...).
        menu.AddEntry(AssetBrowserReferenceViewerCommandText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ShowSelectionReferences(); }),
                       .canExecute = AssetMenuEnabled(CanShowSelectionReferences()),
                       .toolTip = AssetBrowserReferenceViewerToolTipText},
                      ShortcutOf(AssetBrowserReferenceViewerCommand));
        break;
    }
}

bool AssetBrowserView::CheckContextMenus() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };
    if (menus_ == nullptr) {
        expect(false, "the Asset Browser has the shell menu registry");
        return passed;
    }

    const StringView itemSections[] = {AssetBrowserEditSection, AssetBrowserReimportSection,
                                       AssetBrowserExploreSection};
    const StringView folderSections[] = {AssetBrowserFolderNewSection,
                                         AssetBrowserFolderOptionsSection,
                                         AssetBrowserFolderBulkSection};
    expect(AssetMenuSectionsAre(*menus_, allocator_, AssetBrowserFolderContextMenuName,
                                folderSections, sizeof(folderSections) / sizeof(folderSections[0])),
           "the folder context menu has the new folder, folder options and bulk sections");
    const StringView addSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                      AssetBrowserNewBasicAssetSection,
                                      AssetBrowserNewAdvancedAssetSection};
    const StringView areaSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                       AssetBrowserNewBasicAssetSection,
                                       AssetBrowserNewAdvancedAssetSection,
                                       AssetBrowserHistorySection};
    expect(AssetMenuSectionsAre(*menus_, allocator_, AssetBrowserItemContextMenuName, itemSections,
                                sizeof(itemSections) / sizeof(itemSections[0])),
           "the asset context menu has the edit, reimport and explore sections");
    expect(AssetMenuSectionsAre(*menus_, allocator_, AssetBrowserAreaContextMenuName, areaSections,
                                sizeof(areaSections) / sizeof(areaSections[0])),
           "the empty-space context menu inherits the Add menu and ends with history");
    expect(AssetMenuSectionsAre(*menus_, allocator_, AssetBrowserAddNewContextMenuName, addSections,
                                sizeof(addSections) / sizeof(addSections[0])),
           "the Add menu has the folder, get content, basic and advanced sections");
    return passed;
}

Result<SharedPtr<ui::ActionButton>> AssetBrowserView::MakeAddButton() noexcept {
    // "+ Add" 단추다(UE ContentBrowserMenus SPositiveActionButton — 늘 켜짐, 메뉴 안 항목이
    // 꺼진다).
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return button;
    }

    auto ready = button.Value()->Initialize(
        {.kind = ui::ActionButtonKind::Positive,
         .text = AddText,
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(this, &AssetBrowserView::MakeAddMenu)});
    return ready ? Move(button) : Result<SharedPtr<ui::ActionButton>>::Failure(ready.Error());
}

void AssetBrowserView::UpdateAddToolTip() noexcept {
    if (!add_) {
        return;
    }

    // 쓸 수 있는 콘텐츠 아래인지만 본다(UE GetAddNewToolTipText — 동작 중인지는 보지 않는다).
    const StringView path = FolderPathAt(0);
    const Text folder = path.IsEmpty() ? Text(AssetBrowserAllText) : Text::FromValue(path);
    const bool writable =
        IsAssetBrowserWritablePath(session_.Layout(), path) && session_.CanImport();
    const Text tip =
        Text::Format(writable ? AddToolTipText : AddCannotWriteText, {{"Folder", folder}});
    if (auto set = ui::SetTextToolTip(*add_, allocator_, shaper_, tip); !set) {
        Log::Warning(LogAssetBrowser, "The Asset Browser Add tooltip could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::editor
