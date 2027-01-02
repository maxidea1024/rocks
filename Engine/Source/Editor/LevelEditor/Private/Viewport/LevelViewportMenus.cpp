#include "LevelViewportMenus.h"

#include "../Outliner/OutlinerMenus.h"
#include "LevelViewportPanel.h"

#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace LevelViewportMenus_cpp {

namespace {

constexpr TextLiteral ViewOptionsHeading = Loc("LevelEditor.ViewportMenu.ViewOptions", "View Options");
constexpr TextLiteral GeneralHeading = Loc("LevelEditor.ViewportMenu.General", "General");

MenuSectionFill PanelSection(LevelViewportMenuSection section) noexcept {
    return {.menu = MenuDynamicFill::CreateLambda(
                [section](ui::MenuBuilder& menu,
                          const MenuFillContext& context) noexcept -> Result<void> {
                    LevelViewportPanel* panel = context.Find<LevelViewportPanel>();
                    if (panel == nullptr) {
                        return Result<void>::Failure(ErrorCode::NotFound);
                    }

                    panel->FillMenuSection(section, menu);
                    return Result<void>::Success();
                })};
}

} // namespace

} // namespace LevelViewportMenus_cpp

using namespace LevelViewportMenus_cpp;

Result<void> RegisterLevelViewportMenus(MenuRegistry& registry,
                                        const MenuOwnerToken& owner) noexcept {
    struct Section {
        StringView menu;
        StringView name;
        TextLiteral heading;
        LevelViewportMenuSection fill;
    };
    // 차례가 메뉴의 차례다(UE LevelEditorContextMenu.cpp 285–626행과 844행).
    const Section sections[] = {
        {LevelEditorActorMenuName, LevelViewportMenuAssetSection, OutlinerAssetOptionsHeading,
         LevelViewportMenuSection::Asset},
        {LevelEditorActorMenuName, LevelViewportMenuViewSection, ViewOptionsHeading,
         LevelViewportMenuSection::View},
        {LevelEditorActorMenuName, LevelViewportMenuOptionsSection, OutlinerActorOptionsHeading,
         LevelViewportMenuSection::Options},
        {LevelEditorActorMenuName, LevelViewportMenuPreviewSection, OutlinerActorPreviewHeading,
         LevelViewportMenuSection::Preview},
        {LevelEditorEmptySelectionMenuName, LevelViewportMenuGeneralSection, GeneralHeading,
         LevelViewportMenuSection::General},
    };
    auto registered = registry.RegisterMenu(owner, LevelEditorActorMenuName);
    if (registered) {
        registered = registry.RegisterMenu(owner, LevelEditorEmptySelectionMenuName);
    }

    for (const Section& section : sections) {
        if (registered) {
            registered = registry.AddDynamicSection(
                owner, section.menu, {.name = section.name, .heading = Text(section.heading)},
                PanelSection(section.fill));
        }
    }

    return registered;
}

} // namespace rocks::editor
