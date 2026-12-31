#include "OutlinerMenus.h"

#include "OutlinerView.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <LevelEditor/LevelEditorIds.h>

namespace rocks::editor {

namespace {

// 문맥 객체 OutlinerView의 section 묶음을 채우는 동적 묶음이다.
MenuSectionFill OutlinerViewSection(OutlinerMenuSection section) noexcept {
    return {.menu = MenuDynamicFill::CreateLambda(
                [section](ui::MenuBuilder& menu,
                          const MenuFillContext& context) noexcept -> Result<void> {
                    OutlinerView* view = context.Find<OutlinerView>();
                    if (view == nullptr) {
                        return Result<void>::Failure(ErrorCode::NotFound);
                    }

                    view->FillMenuSection(section, menu);
                    return Result<void>::Success();
                })};
}

} // namespace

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
    } entries[] = {{OutlinerDuplicateEntry, GenericDuplicateCommand},
                   {OutlinerDeleteEntry, GenericDeleteCommand},
                   {OutlinerRenameEntry, GenericRenameCommand}};
    for (const auto& item : entries) {
        if (registered) {
            registered = registry.AddEntry(
                owner.Value(), OutlinerContextMenuName, OutlinerActorEditSection,
                {.kind = MenuEntryKind::Command, .name = item.name, .command = item.command});
        }
    }

    // Asset Options는 ActorEdit 앞(메뉴 첫 묶음)이다(36장 36.3절 20 — UE ActorGeneral).
    if (registered) {
        registered =
            registry.AddDynamicSection(owner.Value(), OutlinerContextMenuName,
                                       {.name = OutlinerActorAssetSection,
                                        .heading = Text(OutlinerAssetOptionsHeading),
                                        .insert = {.position = MenuInsertPosition::Before,
                                                   .target = OutlinerActorEditSection}},
                                       OutlinerViewSection(OutlinerMenuSection::ActorAsset));
    }

    // Actor Options는 ActorEdit 바로 뒤다(36장 36.3절 19 — 배치 묶음은 History 앞에 끼운다).
    if (registered) {
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName,
            {.name = OutlinerActorOptionsSection,
             .heading = Text(OutlinerActorOptionsHeading),
             .insert = {.position = MenuInsertPosition::After, .target = OutlinerActorEditSection}},
            OutlinerViewSection(OutlinerMenuSection::ActorOptions));
    }

    // Preview는 Actor Options 뒤다(54.7절 — UE LevelEditorContextMenu.cpp 605–626행).
    if (registered) {
        registered =
            registry.AddDynamicSection(owner.Value(), OutlinerContextMenuName,
                                       {.name = OutlinerActorPreviewSection,
                                        .heading = Text(OutlinerActorPreviewHeading),
                                        .insert = {.position = MenuInsertPosition::After,
                                                   .target = OutlinerActorOptionsSection}},
                                       OutlinerViewSection(OutlinerMenuSection::ActorPreview));
    }

    // World 줄 묶음은 메뉴 맨 앞이다(41장 41.4절 5 — UE Hierarchy 묶음).
    if (registered) {
        registered = registry.AddDynamicSection(owner.Value(), OutlinerContextMenuName,
                                                {.name = OutlinerWorldSection,
                                                 .heading = Text(OutlinerHierarchyHeading),
                                                 .insert = {.position = MenuInsertPosition::First}},
                                                OutlinerViewSection(OutlinerMenuSection::World));
    }

    if (registered) {
        registered = registry.AddDynamicSection(owner.Value(), OutlinerContextMenuName,
                                                {.name = OutlinerHistorySection},
                                                OutlinerViewSection(OutlinerMenuSection::History));
    }

    if (registered) {
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName,
            {.name = OutlinerCurrentFolderSection, .heading = Text(OutlinerCurrentFolderHeading)},
            OutlinerViewSection(OutlinerMenuSection::CurrentFolder));
    }

    if (!registered) {
        return Result<MenuOwnerToken>::Failure(registered.Error());
    }

    return owner;
}

} // namespace rocks::editor
