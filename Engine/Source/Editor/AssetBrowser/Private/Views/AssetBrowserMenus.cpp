#include "AssetBrowserMenus.h"

#include "AssetBrowserTexts.h"
#include "AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <EditorFramework/Shell/AssetKindMenuNames.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// Add 메뉴 묶음 머리글이다(33.12절 4 — UE NewAssetOrClassContextMenu·NewAssetContextMenu).
constexpr TextLiteral AddFolderHeadingText = Loc("AssetBrowser.Menu.FolderHeading", "Folder");
// 폴더 메뉴 묶음 머리글이다(36장 STD182 — UE PathContextMenu).
constexpr TextLiteral FolderOptionsHeadingText =
    Loc("AssetBrowser.Menu.FolderOptionsHeading", "Folder Options");
// 항목 메뉴 묶음 머리글이다(UE AssetContextMenu 565·614·749행, AssetFileContextMenu 133행).
constexpr TextLiteral ImportedAssetHeadingText =
    Loc("AssetBrowser.Menu.ImportedAssetHeading", "Imported Asset");
constexpr TextLiteral CommonHeadingText = Loc("AssetBrowser.Menu.CommonHeading", "Common");
constexpr TextLiteral ExploreHeadingText = Loc("AssetBrowser.Menu.ExploreHeading", "Explore");
constexpr TextLiteral ReferencesHeadingText =
    Loc("AssetBrowser.Menu.ReferencesHeading", "References");
constexpr TextLiteral FolderBulkHeadingText =
    Loc("AssetBrowser.Menu.BulkOperationsHeading", "Bulk Operations");

} // namespace

// 항목 메뉴는 형식별 종류 메뉴 사슬의 끝이다(33.11절 2 — 종류 메뉴가 이것을 부모로 물려받는다).
static_assert(AssetBrowserItemContextMenuName == AssetContextMenuBase,
              "the item context menu is the base of the asset kind menus");

Result<MenuOwnerToken> RegisterAssetBrowserMenus(MenuRegistry& registry,
                                                 ModuleLease lease) noexcept {
    auto owner = registry.CreateOwner(AssetBrowserModuleName, Move(lease));
    if (!owner) {
        return owner;
    }

    auto registered = registry.RegisterMenu(owner.Value(), AssetBrowserItemContextMenuName);
    if (registered) {
        registered = registry.RegisterMenu(owner.Value(), AssetBrowserAddNewContextMenuName);
    }

    // 빈 자리 메뉴는 Add 메뉴와 같다(UE SContentBrowser 5281–5284행).
    if (registered) {
        registered = registry.RegisterMenu(owner.Value(), AssetBrowserAreaContextMenuName,
                                           {.parent = AssetBrowserAddNewContextMenuName});
    }

    if (registered) {
        registered = registry.RegisterMenu(owner.Value(), AssetBrowserFolderContextMenuName);
    }

    if (registered) {
        registered = registry.RegisterMenu(owner.Value(), AssetBrowserDragDropContextMenuName);
    }

    // 묶음 순서가 메뉴 순서다(25.5절 7 — 묶음 사이 구분선은 BeginSection이 넣는다).
    const struct {
        StringView menu;
        StringView name;
        AssetBrowserMenuSection section;
        Text heading{};
    } sections[] = {
        {AssetBrowserItemContextMenuName, AssetBrowserReimportSection,
         AssetBrowserMenuSection::Reimport, ImportedAssetHeadingText},
        {AssetBrowserItemContextMenuName, AssetBrowserEditSection, AssetBrowserMenuSection::Edit,
         CommonHeadingText},
        {AssetBrowserItemContextMenuName, AssetBrowserExploreSection,
         AssetBrowserMenuSection::Explore, ExploreHeadingText},
        {AssetBrowserItemContextMenuName, AssetBrowserReferencesSection,
         AssetBrowserMenuSection::References, ReferencesHeadingText},
        {AssetBrowserAddNewContextMenuName, AssetBrowserNewFolderSection,
         AssetBrowserMenuSection::NewFolder, AddFolderHeadingText},
        {AssetBrowserAddNewContextMenuName, AssetBrowserGetContentSection,
         AssetBrowserMenuSection::GetContent},
        {AssetBrowserAddNewContextMenuName, AssetBrowserNewBasicAssetSection,
         AssetBrowserMenuSection::NewBasicAsset, AssetBrowserCreateBasicHeadingText},
        {AssetBrowserAddNewContextMenuName, AssetBrowserNewAdvancedAssetSection,
         AssetBrowserMenuSection::NewAdvancedAsset, AssetBrowserCreateAdvancedHeadingText},
        {AssetBrowserFolderContextMenuName, AssetBrowserFolderNewSection,
         AssetBrowserMenuSection::FolderNew},
        {AssetBrowserFolderContextMenuName, AssetBrowserFolderOptionsSection,
         AssetBrowserMenuSection::FolderOptions, FolderOptionsHeadingText},
        {AssetBrowserFolderContextMenuName, AssetBrowserFolderBulkSection,
         AssetBrowserMenuSection::FolderBulk, FolderBulkHeadingText},
        // 머리는 대상 폴더 이름이 들어가 채울 때 단다(UE가 열 때마다 묶음 이름을 바꾼다).
        {AssetBrowserDragDropContextMenuName, AssetBrowserMoveCopySection,
         AssetBrowserMenuSection::MoveCopy},
    };
    for (const auto& item : sections) {
        if (!registered) {
            break;
        }

        const AssetBrowserMenuSection section = item.section;
        registered = registry.AddDynamicSection(
            owner.Value(), item.menu, {.name = item.name, .heading = item.heading.Clone()},
            {.menu = MenuDynamicFill::CreateLambda(
                 [section](ui::MenuBuilder& menu,
                           const MenuFillContext& context) noexcept -> Result<void> {
                     AssetBrowserView* view = context.Find<AssetBrowserView>();
                     if (view == nullptr) {
                         return Result<void>::Failure(ErrorCode::NotFound);
                     }

                     view->FillMenuSection(section, menu);
                     return Result<void>::Success();
                 })});
    }

    if (!registered) {
        return Result<MenuOwnerToken>::Failure(registered.Error());
    }

    return owner;
}

} // namespace rocks::editor
