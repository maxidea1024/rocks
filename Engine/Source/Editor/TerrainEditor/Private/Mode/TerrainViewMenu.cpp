// 레벨 viewport의 지형 보기 메뉴(Docs/Design/Terrain 7.9.7절).
#include "TerrainViewMenu.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainEditMode.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks {

namespace {

constexpr StringView TerrainViewMenuOwner = "TerrainEditor.ViewMenu";
constexpr StringView TerrainViewSection = "Terrain";
constexpr StringView TerrainViewEntry = "TerrainVisualizers";
constexpr ui::VectorImageKey TerrainViewIcon = ui::VectorImageKey::FromPath("Terrain/Visualizers");
constexpr TextLiteral TerrainViewLabel = Loc("TerrainEditor.ViewMenu.Label", "Visualizers");
constexpr TextLiteral TerrainViewToolTip =
    Loc("TerrainEditor.ViewMenu.ToolTip", "Select a terrain visualizer");
constexpr TextLiteral TerrainViewHeading =
    Loc("TerrainEditor.ViewMenu.Heading", "Terrain Visualizers");

struct TerrainViewItem {
    TerrainViewMode mode;
    TextLiteral label;
};

// UE와 같은 순서다.
constexpr TerrainViewItem TerrainViewItems[] = {
    {TerrainViewMode::Normal, Loc("TerrainEditor.ViewMenu.Normal", "Normal")},
    {TerrainViewMode::Lod, Loc("TerrainEditor.ViewMenu.Lod", "LOD")},
    {TerrainViewMode::LayerDensity, Loc("TerrainEditor.ViewMenu.LayerDensity", "Layer Density")},
    {TerrainViewMode::LayerUsage, Loc("TerrainEditor.ViewMenu.LayerUsage", "Layer Usage")},
    {TerrainViewMode::LayerDebug, Loc("TerrainEditor.ViewMenu.LayerDebug", "Layer Debug")},
    {TerrainViewMode::LayerContribution,
     Loc("TerrainEditor.ViewMenu.LayerContribution", "Layer Contribution")},
    {TerrainViewMode::WireframeOnTop,
     Loc("TerrainEditor.ViewMenu.WireframeOnTop", "Wireframe on Top")},
};

void ChooseTerrainView(TerrainViewMode mode) noexcept {
    if (mode == terrain::ConsoleViewMode()) {
        return;
    }

    if (auto set = terrain::SetConsoleViewMode(mode); !set) {
        Log::Error(LogTerrainEditor, "The terrain view mode could not be changed: {Error}",
                   ErrorCodeName(set.Error()));
    }
}

} // namespace

Result<void> TerrainViewMenu::Register(editor::MenuRegistry& menus,
                                       const editor::EditorModeManager& modes,
                                       ModuleLease lease) noexcept {
    auto owner = menus.CreateOwner(TerrainViewMenuOwner, Move(lease));
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Result<void> added = menus.RegisterMenu(owner.Value(), MenuName);
    if (added) {
        added = menus.AddDynamicSection(
            owner.Value(), MenuName, {.name = TerrainViewSection, .heading = TerrainViewHeading},
            {.menu = editor::MenuDynamicFill::CreateLambda(
                 [&modes](ui::MenuBuilder& menu, const editor::MenuFillContext&) noexcept {
                     return Fill(menu, modes);
                 })});
    }

    if (added) {
        added = menus.AddSection(owner.Value(), editor::LevelViewportViewModesMenuName,
                                 {.name = TerrainViewSection});
    }

    if (added) {
        added = menus.AddEntry(
            owner.Value(), editor::LevelViewportViewModesMenuName, TerrainViewSection,
            {.kind = editor::MenuEntryKind::SubMenu,
             .name = TerrainViewEntry,
             .label = TerrainViewLabel,
             .action = {.icon = TerrainViewIcon, .toolTip = Text(TerrainViewToolTip)},
             .subMenu = MenuName});
    }

    if (added) {
        owner_ = Move(owner.Value());
    }

    return added;
}

Result<void> TerrainViewMenu::Fill(ui::MenuBuilder& menu,
                                   const editor::EditorModeManager& modes) noexcept {
    const bool isEditing = modes.ActiveId() == TerrainEditMode::Id;
    for (const TerrainViewItem& item : TerrainViewItems) {
        if (IsEditModeOnly(item.mode) && !isEditing) {
            continue;
        }

        const TerrainViewMode mode = item.mode;
        menu.AddEntry(Text(item.label),
                      {.execute = Delegate<void()>::CreateLambda(
                           [mode]() noexcept { ChooseTerrainView(mode); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [mode]() noexcept { return terrain::ConsoleViewMode() == mode; }),
                       .check = ui::MenuCheckKind::Radio});
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
