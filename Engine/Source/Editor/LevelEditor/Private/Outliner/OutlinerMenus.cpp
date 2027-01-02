#include "OutlinerMenus.h"

#include "OutlinerView.h"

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
    // Asset Options다(36장 36.3절 20 — UE ActorGeneral). 배치 하위 메뉴는 PlacementMenus가 이
    // 묶음에 더한다.
    if (registered) {
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName,
            {.name = OutlinerActorAssetSection, .heading = Text(OutlinerAssetOptionsHeading)},
            OutlinerViewSection(OutlinerMenuSection::ActorAsset));
    }

    // Actor Options는 Asset Options 바로 뒤다(36장 36.3절 19).
    if (registered) {
        registered =
            registry.AddDynamicSection(owner.Value(), OutlinerContextMenuName,
                                       {.name = OutlinerActorOptionsSection,
                                        .heading = Text(OutlinerActorOptionsHeading),
                                        .insert = {.position = MenuInsertPosition::After,
                                                   .target = OutlinerActorAssetSection}},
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

    // Outliner는 Hierarchy 바로 뒤다(UE MainSection).
    if (registered) {
        registered = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName,
            {.name = OutlinerItemsSection,
             .heading = Text(OutlinerItemsHeading),
             .insert = {.position = MenuInsertPosition::After, .target = OutlinerWorldSection}},
            OutlinerViewSection(OutlinerMenuSection::Items));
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
