#include "OutlinerMenus.h"

#include "OutlinerView.h"

#include <LevelEditor/LevelEditorIds.h>

namespace rocks::editor {

Result<MenuOwnerToken> RegisterOutlinerMenus(MenuRegistry& registry, ModuleLease lease) noexcept {
    auto owner = registry.CreateOwner(LevelEditorModuleName, Move(lease));
    if (!owner) {
        return owner;
    }

    auto registered = registry.RegisterMenu(owner.Value(), OutlinerContextMenuName);
    const struct {
        StringView name;
        OutlinerMenuSection section;
    } sections[] = {{OutlinerActorEditSection, OutlinerMenuSection::ActorEdit},
                    {OutlinerHistorySection, OutlinerMenuSection::History}};
    for (const auto& item : sections) {
        if (!registered) {
            break;
        }

        const OutlinerMenuSection section = item.section;
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName, {.name = item.name},
            {.menu = MenuDynamicFill::CreateLambda(
                 [section](ui::MenuBuilder& menu,
                           const MenuFillContext& context) noexcept -> Result<void> {
                     OutlinerView* view = context.Find<OutlinerView>();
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
