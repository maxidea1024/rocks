// 스크립트 brush 목록의 줄 메뉴(Docs/Design/Terrain 18.10.2절): 보임, 다시 그리기, 떼기.
#include "TerrainScriptBrushMenu.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../ScriptBrush/TerrainScriptBrushEntry.h"
#include "../../ScriptBrush/TerrainScriptBrushText.h"
#include "TerrainScriptBrushCommands.h"
#include "TerrainScriptBrushListView.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks {

namespace {

constexpr TextLiteral BrushMenuVisibilityText =
    Loc("TerrainEditor.ScriptBrush.Menu.Visibility", "Visibility");
constexpr TextLiteral BrushMenuShowOnlyText =
    Loc("TerrainEditor.ScriptBrush.Menu.ShowOnly", "Show Only Selected");
constexpr TextLiteral BrushMenuShowOnlyTip =
    Loc("TerrainEditor.ScriptBrush.Menu.ShowOnly.ToolTip",
        "Hides every other brush of this edit layer, so that they do not change the terrain.");
constexpr TextLiteral BrushMenuHideText =
    Loc("TerrainEditor.ScriptBrush.Menu.Hide", "Hide Selected");
constexpr TextLiteral BrushMenuHideTip =
    Loc("TerrainEditor.ScriptBrush.Menu.Hide.ToolTip",
        "Hides the brush, so that it does not change the terrain.");
constexpr TextLiteral BrushMenuShowText =
    Loc("TerrainEditor.ScriptBrush.Menu.Show", "Show Selected");
constexpr TextLiteral BrushMenuShowTip = Loc("TerrainEditor.ScriptBrush.Menu.Show.ToolTip",
                                             "Shows the brush, so that it changes the terrain.");
constexpr TextLiteral BrushMenuBrushText = Loc("TerrainEditor.ScriptBrush.Menu.Brush", "Brush");
constexpr TextLiteral BrushMenuUpdateText = Loc("TerrainEditor.ScriptBrush.Menu.Update", "Update");
constexpr TextLiteral BrushMenuUpdateTip =
    Loc("TerrainEditor.ScriptBrush.Menu.Update.ToolTip",
        "Draws the brushes of this edit layer again. A brush that failed is tried once more.");
constexpr TextLiteral BrushMenuDuplicateText = ui::CommonText::Duplicate;
constexpr TextLiteral BrushMenuDuplicateTip =
    Loc("TerrainEditor.ScriptBrush.Menu.Duplicate.ToolTip",
        "Makes a copy of the brush with the same settings and adds it to the end of this edit "
        "layer.");
constexpr TextLiteral BrushMenuRemoveText = Loc("TerrainEditor.ScriptBrush.Menu.Remove", "Remove");
constexpr TextLiteral BrushMenuRemoveTip =
    Loc("TerrainEditor.ScriptBrush.Menu.Remove.ToolTip",
        "Removes the brush from this edit layer. Its actor stays in the level.");

// 메뉴의 brush를 메뉴에 담는다. 메뉴가 닫히기 전에 다른 줄의 메뉴가 열려도 섞이지 않는다.
template <typename Command>
Delegate<void()> BrushMenuCall(const TerrainScriptBrushListView& list, const Command&) noexcept {
    return Delegate<void()>::CreateLambda(
        [commands = list.Commands(), brush = list.MenuBrush()]() noexcept {
            Command{}(*commands, brush);
        });
}

} // namespace

Result<SharedPtr<ui::Element>>
MakeTerrainScriptBrushMenu(Allocator& allocator, TerrainScriptBrushListView& list) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    using Commands = TerrainScriptBrushCommands;
    const SharedPtr<TerrainScriptBrushCommands>& commands = list.Commands();
    const TerrainScriptBrushEntry* const entry = commands->Find(list.MenuBrush());
    if (entry == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    ui::MenuAnchor& anchor = *list.Menu();
    auto context = ui::MenuContext::ForElement(allocator, list, commands->RowUi().shaper, anchor);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &anchor);
    menu.BeginSection(Text(BrushMenuVisibilityText));
    menu.AddEntry(
        Text(BrushMenuShowOnlyText),
        {.execute = BrushMenuCall(
             list, [](Commands& target, ObjectHandle brush) noexcept { target.ShowOnly(brush); }),
         .toolTip = Text(BrushMenuShowOnlyTip)});
    menu.AddEntry(Text(entry->isVisible ? BrushMenuHideText : BrushMenuShowText),
                  {.execute = BrushMenuCall(list,
                                            [](Commands& target, ObjectHandle brush) noexcept {
                                                target.ToggleVisible(brush);
                                            }),
                   .toolTip = Text(entry->isVisible ? BrushMenuHideTip : BrushMenuShowTip)});

    const bool isLocked = commands->IsLocked();
    menu.BeginSection(Text(BrushMenuBrushText));
    menu.AddEntry(
        Text(BrushMenuUpdateText),
        {.execute = BrushMenuCall(
             list, [](Commands& target, ObjectHandle brush) noexcept { target.Update(brush); }),
         .toolTip = Text(BrushMenuUpdateTip)});
    menu.AddEntry(
        Text(BrushMenuDuplicateText),
        {.execute = BrushMenuCall(
             list, [](Commands& target, ObjectHandle brush) noexcept { target.Duplicate(brush); }),
         .canExecute = Delegate<bool()>::CreateLambda([isLocked]() noexcept { return !isLocked; }),
         .toolTip = isLocked ? TerrainScriptBrushLayerLockedText() : Text(BrushMenuDuplicateTip)});
    menu.AddEntry(
        Text(BrushMenuRemoveText),
        {.execute = BrushMenuCall(
             list, [](Commands& target, ObjectHandle brush) noexcept { target.Remove(brush); }),
         .canExecute = Delegate<bool()>::CreateLambda([isLocked]() noexcept { return !isLocked; }),
         .toolTip = isLocked ? TerrainScriptBrushLayerLockedText() : Text(BrushMenuRemoveTip)});

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
