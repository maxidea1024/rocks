#include "ShellPanelMenus.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>
#include <Localization/TextSort.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral InspectorMenuText = Loc("Shell.Menu.Window.Inspector", "Inspector");
constexpr TextLiteral InspectorMenuToolTipText =
    Loc("Shell.Menu.Window.InspectorToolTip", "Open an Inspector tab.");

struct PanelMenuRow {
    usize index = 0;
    const Text* name = nullptr;
    StringView id;
};

void AddPanelEntry(ui::MenuBuilder& menu, PanelRegistry& panels, usize index) noexcept {
    PanelRegistry* registry = &panels;
    const StringView id = panels.IdAt(index);
    menu.AddEntry(panels.DisplayNameAt(index),
                  {.execute = Delegate<void()>::CreateLambda([registry, id]() noexcept {
                       if (auto opened = registry->Open(id); !opened) {
                           Log::Warning(LogEditorFramework,
                                        "Panel '{Panel}' could not be opened ({Error})", id,
                                        ErrorCodeName(opened.Error()));
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [registry, id]() noexcept { return registry->IsOpen(id); }),
                   .check = ui::MenuCheckKind::Check,
                   .icon = panels.IconAt(index),
                   .toolTip = panels.ToolTipAt(index).Clone()});
}

} // namespace

Result<void> AddPanelMenuEntries(ui::MenuBuilder& menu, PanelRegistry& panels,
                                 PanelMenuPlace place) noexcept {
    Array<PanelMenuRow> rows(TextAllocator());
    bool hasInspector = false;
    for (usize index = 0; index < panels.Count(); ++index) {
        const PanelMenuPlace own = panels.MenuPlaceAt(index);
        hasInspector = hasInspector || own == PanelMenuPlace::Inspector;
        if (own != place) {
            continue;
        }

        if (auto added = rows.TryPushBack(PanelMenuRow{
                .index = index, .name = &panels.DisplayNameAt(index), .id = panels.IdAt(index)});
            !added) {
            return added;
        }
    }

    auto sorted =
        SortByShownText(rows.View(), CurrentTextContext(),
                        [](const PanelMenuRow& row, ShownTextKey& key) noexcept -> Result<void> {
                            auto added = key.Append(*row.name);
                            return added ? key.AppendIdentifier(row.id) : Move(added);
                        });
    if (!sorted) {
        return sorted;
    }

    if (place == PanelMenuPlace::LevelEditor && hasInspector) {
        PanelRegistry* registry = &panels;
        menu.AddSubMenu(InspectorMenuText,
                        ui::MenuFill::CreateLambda([registry](ui::MenuBuilder& sub) noexcept {
                            return AddPanelMenuEntries(sub, *registry, PanelMenuPlace::Inspector);
                        }),
                        {.icon = panel_icons::Details, .toolTip = InspectorMenuToolTipText});
    }

    for (const PanelMenuRow& row : rows) {
        AddPanelEntry(menu, panels, row.index);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
