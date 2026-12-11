#include "OutlinerMenus.h"

#include "OutlinerView.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <LevelEditor/LevelEditorIds.h>

namespace rocks::editor {

Result<MenuOwnerToken> RegisterOutlinerMenus(MenuRegistry& registry, ModuleLease lease) noexcept {
    auto owner = registry.CreateOwner(LevelEditorModuleName, Move(lease));
    if (!owner) {
        return owner;
    }

    auto registered = registry.RegisterMenu(owner.Value(), OutlinerContextMenuName);
    if (registered) {
        registered = registry.AddSection(owner.Value(), OutlinerContextMenuName,
                                         {.name = OutlinerActorEditSection});
    }

    const struct {
        StringView name;
        Guid command;
    } entries[] = {{OutlinerRenameEntry, GenericRenameCommand},
                   {OutlinerDeleteEntry, GenericDeleteCommand}};
    for (const auto& item : entries) {
        if (registered) {
            registered = registry.AddEntry(
                owner.Value(), OutlinerContextMenuName, OutlinerActorEditSection,
                {.kind = MenuEntryKind::Command, .name = item.name, .command = item.command});
        }
    }

    if (registered) {
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName, {.name = OutlinerHistorySection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [](ui::MenuBuilder& menu,
                    const MenuFillContext& context) noexcept -> Result<void> {
                     OutlinerView* view = context.Find<OutlinerView>();
                     if (view == nullptr) {
                         return Result<void>::Failure(ErrorCode::NotFound);
                     }

                     view->FillMenuSection(OutlinerMenuSection::History, menu);
                     return Result<void>::Success();
                 })});
    }

    if (!registered) {
        return Result<MenuOwnerToken>::Failure(registered.Error());
    }

    return owner;
}

} // namespace rocks::editor
