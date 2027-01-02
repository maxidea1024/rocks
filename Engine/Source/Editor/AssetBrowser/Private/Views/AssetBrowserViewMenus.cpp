#include "AssetBrowserView.h"

#include "../AssetBrowserCommands.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserMenus.h"
#include "AssetBrowserTexts.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// Asset Browser 문맥 메뉴다(Docs/Design/RocksStrata 25장 STD82·25.5절 7): 메뉴 등록부의 항목·빈
// 자리·Add 메뉴(33.12절 4)를 이 본체를 문맥 객체로 채우고, 묶음마다 글·켜짐을 지금 고른 것과
// 기록에서 정한다.
namespace rocks::editor {

namespace {

// Add 단추·New Folder 문구다(33.12절 4 — UE SContentBrowser·NewAssetOrClassContextMenu).
constexpr TextLiteral AddText = Loc("AssetBrowser.Add", "Add");
constexpr TextLiteral AddToolTipText =
    Loc("AssetBrowser.AddToolTip",
        "Create new content in {Folder}...\nShortcut: Ctrl + RMB anywhere in the asset view");
constexpr TextLiteral AddCannotWriteText =
    Loc("AssetBrowser.AddCannotWrite", "Cannot write to path {Folder}...");

Delegate<bool()> AssetMenuEnabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

// expected의 묶음이 모두 그 차례로 있는지다(Outline — 목록을 못 얻으면 거짓). 다른 모듈이 더한
// 묶음이 사이에 있어도 된다.
bool AssetMenuHasSections(MenuRegistry& registry, Allocator& allocator, StringView menu,
                          const StringView* expected, usize count) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!registry.Outline(menu, outline)) {
        return false;
    }

    usize found = 0;
    for (const MenuOutlineItem& item : outline) {
        if (found < count && item.kind == MenuOutlineKind::Section &&
            item.name == expected[found]) {
            ++found;
        }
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
    switch (section) {
    case AssetBrowserMenuSection::NewFolder: {
        // 지금 폴더 안이다(33.12절 4 — 쓸 수 없으면 꺼지고 툴팁이 이유).
        const bool enabled = CanCreateFolderAt(0);
        const StringView path = FolderPathAt(0);
        const Text folder = path.IsEmpty() ? Text(AssetBrowserAllText) : Text::FromValue(path);
        menu.AddEntry(AssetBrowserNewFolderText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->CreateFolderAt(0, false, user); }),
                       .canExecute = AssetMenuEnabled(enabled),
                       .icon = AssetNewFolderIcon,
                       .toolTip = Text::Format(enabled ? AssetBrowserNewFolderToolTipText
                                                       : AssetBrowserNewFolderCannotText,
                                               {{"Folder", folder}})},
                      ShortcutOf(AssetBrowserNewFolderCommand));
        break;
    }
    case AssetBrowserMenuSection::GetContent:
        menu.AddEntry(Text::Format(AssetBrowserImportToText,
                                   {{"Folder", Text::FromValue(ImportFolderPath())}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->OpenImportDialog(); }),
                       .canExecute = AssetMenuEnabled(CanImportHere()),
                       .icon = AssetImportIcon});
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
    case AssetBrowserMenuSection::Edit:
    case AssetBrowserMenuSection::Reimport:
    case AssetBrowserMenuSection::Explore:
    case AssetBrowserMenuSection::References:
        // 항목 메뉴다(AssetBrowserViewItems.cpp).
        FillItemMenuSection(section, menu);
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

    const StringView itemSections[] = {AssetBrowserReimportSection, AssetBrowserEditSection,
                                       AssetBrowserExploreSection, AssetBrowserReferencesSection};
    const StringView folderSections[] = {AssetBrowserFolderNewSection,
                                         AssetBrowserFolderOptionsSection,
                                         AssetBrowserFolderBulkSection};
    expect(AssetMenuHasSections(*menus_, allocator_, AssetBrowserFolderContextMenuName,
                                folderSections, sizeof(folderSections) / sizeof(folderSections[0])),
           "the folder context menu has the new folder, folder options and bulk sections");
    const StringView addSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                      AssetBrowserNewBasicAssetSection,
                                      AssetBrowserNewAdvancedAssetSection};
    const StringView areaSections[] = {AssetBrowserNewFolderSection, AssetBrowserGetContentSection,
                                       AssetBrowserNewBasicAssetSection,
                                       AssetBrowserNewAdvancedAssetSection};
    expect(AssetMenuHasSections(*menus_, allocator_, AssetBrowserItemContextMenuName, itemSections,
                                sizeof(itemSections) / sizeof(itemSections[0])),
           "the asset context menu has the imported, common, explore and references sections");
    expect(AssetMenuHasSections(*menus_, allocator_, AssetBrowserAreaContextMenuName, areaSections,
                                sizeof(areaSections) / sizeof(areaSections[0])),
           "the empty-space context menu is the Add menu");
    expect(AssetMenuHasSections(*menus_, allocator_, AssetBrowserAddNewContextMenuName, addSections,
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
