#include "AssetBrowserMenus.h"

#include "AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>

namespace rocks::editor {

Result<MenuOwnerToken> RegisterAssetBrowserMenus(MenuRegistry& registry,
                                                 ModuleLease lease) noexcept {
    auto owner = registry.CreateOwner(AssetBrowserModuleName, Move(lease));
    if (!owner) {
        return owner;
    }

    auto registered = registry.RegisterMenu(owner.Value(), AssetBrowserItemContextMenuName);
    if (registered) {
        registered = registry.RegisterMenu(owner.Value(), AssetBrowserAreaContextMenuName);
    }

    // 묶음 순서가 메뉴 순서다(25.5절 7 — 묶음 사이 구분선은 BeginSection이 넣는다).
    const struct {
        StringView menu;
        StringView name;
        AssetBrowserMenuSection section;
    } sections[] = {
        {AssetBrowserItemContextMenuName, AssetBrowserFolderSection,
         AssetBrowserMenuSection::Folder},
        {AssetBrowserItemContextMenuName, AssetBrowserEditSection, AssetBrowserMenuSection::Edit},
        {AssetBrowserItemContextMenuName, AssetBrowserReimportSection,
         AssetBrowserMenuSection::Reimport},
        {AssetBrowserItemContextMenuName, AssetBrowserExploreSection,
         AssetBrowserMenuSection::Explore},
        {AssetBrowserAreaContextMenuName, AssetBrowserHistorySection,
         AssetBrowserMenuSection::History},
        {AssetBrowserAreaContextMenuName, AssetBrowserCreateSection,
         AssetBrowserMenuSection::Create},
    };
    for (const auto& item : sections) {
        if (!registered) {
            break;
        }

        const AssetBrowserMenuSection section = item.section;
        registered = registry.AddDynamicSection(
            owner.Value(), item.menu, {.name = item.name},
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
