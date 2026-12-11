#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserGamePath.h"
#include "../AssetBrowserLog.h"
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
constexpr TextLiteral CopyPathMenuText = Loc("AssetBrowser.Menu.CopyPath", "Copy Path");
constexpr TextLiteral CopyReferenceMenuText =
    Loc("AssetBrowser.Menu.CopyReference", "Copy Reference");
constexpr TextLiteral CopyReferenceToolTipText =
    Loc("AssetBrowser.Menu.CopyReferenceToolTip",
        "Copies reference paths for the selected assets to the clipboard.");
constexpr TextLiteral ImportToMenuText =
    Loc("AssetBrowser.Menu.ImportTo", "Import to ''{Folder}''...");
constexpr TextLiteral ReimportMenuText = Loc("AssetBrowser.Menu.Reimport", "Reimport");
constexpr TextLiteral NewLevelMenuText = Loc("AssetBrowser.Menu.NewLevel", "New Level");
// Add 단추·New Folder 문구다(33.12절 4 — UE SContentBrowser·NewAssetOrClassContextMenu).
constexpr TextLiteral AddText = Loc("AssetBrowser.Add", "Add");
constexpr TextLiteral AddToolTipText =
    Loc("AssetBrowser.AddToolTip", "Create new content in {Folder}...");
constexpr TextLiteral AddCannotWriteText =
    Loc("AssetBrowser.AddCannotWrite", "Cannot write to path {Folder}...");
constexpr TextLiteral NewFolderMenuText = Loc("AssetBrowser.Menu.NewFolder", "New Folder");
constexpr TextLiteral NewFolderToolTipText =
    Loc("AssetBrowser.Menu.NewFolderToolTip", "Create a new folder in {Folder}.");
constexpr TextLiteral NewFolderCannotText =
    Loc("AssetBrowser.Menu.NewFolderCannot", "Cannot create new folders in {Folder}.");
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
    String kindMenu(allocator_);
    const StringView name = menuKey_ == 0                 ? AssetBrowserAreaContextMenuName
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
        menu.AddEntry(NewFolderMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->CreateFolderAt(0, user); }),
                       .canExecute = AssetMenuEnabled(enabled),
                       .toolTip = Text::Format(enabled ? NewFolderToolTipText : NewFolderCannotText,
                                               {{"Folder", folder}})});
        break;
    }
    case AssetBrowserMenuSection::GetContent:
        menu.AddEntry(
            Text::Format(ImportToMenuText, {{"Folder", Text::FromValue(ImportFolderPath())}}),
            {.execute =
                 Delegate<void()>::CreateLambda([self]() noexcept { self->OpenImportDialog(); }),
             .canExecute = AssetMenuEnabled(CanImportHere())});
        break;
    case AssetBrowserMenuSection::NewBasicAsset:
        // ST8d4c에서 종류 등록부의 만들 수 있는 Basic 종류로 바뀐다(33.12절 5).
        menu.AddEntry(NewLevelMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->CreateLevelAt(0, user); }),
                       .canExecute = AssetMenuEnabled(CanCreateLevelAt(0))});
        break;
    case AssetBrowserMenuSection::NewAdvancedAsset:
        // ST8d4c까지 비어 있다(머리글도 보이지 않는다 — 빈 묶음 규칙).
        break;
    case AssetBrowserMenuSection::Folder: {
        // 폴더 카드면 그 폴더 안에 새 폴더·새 레벨을 만든다(33.12절 4, 24장 STD68).
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (entry.IsValid() && entry.folder) {
            menu.AddEntry(NewFolderMenuText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self, key, user]() noexcept { self->CreateFolderAt(key, user); }),
                           .canExecute = AssetMenuEnabled(CanCreateFolderAt(key))});
            menu.AddEntry(NewLevelMenuText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self, key, user]() noexcept { self->CreateLevelAt(key, user); }),
                           .canExecute = AssetMenuEnabled(CanCreateLevelAt(key))});
        }
        break;
    }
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
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, key]() noexcept { self->ShowInFolder(key); })});
        menu.AddEntry(CopyPathMenuText, {.execute = Delegate<void()>::CreateLambda(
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

    const StringView itemSections[] = {AssetBrowserFolderSection, AssetBrowserEditSection,
                                       AssetBrowserReimportSection, AssetBrowserExploreSection};
    const StringView addSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                      AssetBrowserNewBasicAssetSection,
                                      AssetBrowserNewAdvancedAssetSection};
    const StringView areaSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                       AssetBrowserNewBasicAssetSection,
                                       AssetBrowserNewAdvancedAssetSection,
                                       AssetBrowserHistorySection};
    expect(AssetMenuSectionsAre(*menus_, allocator_, AssetBrowserItemContextMenuName, itemSections,
                                sizeof(itemSections) / sizeof(itemSections[0])),
           "the asset context menu has the folder, edit, reimport and explore sections");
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

    // 쓸 수 있는 곳은 `/Game` 아래다(UE GetAddNewToolTipText — 동작 중인지는 보지 않는다).
    const StringView path = FolderPathAt(0);
    const Text folder = path.IsEmpty() ? Text(AssetBrowserAllText) : Text::FromValue(path);
    const bool writable = IsAssetBrowserGamePath(path) && session_.CanImport();
    const Text tip =
        Text::Format(writable ? AddToolTipText : AddCannotWriteText, {{"Folder", folder}});
    if (auto set = ui::SetTextToolTip(*add_, allocator_, shaper_, tip); !set) {
        Log::Warning(LogAssetBrowser, "The Asset Browser Add tooltip could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::editor
