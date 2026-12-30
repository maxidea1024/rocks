// Edit Layers의 줄 메뉴(Docs/Design/Terrain 8.11.3절): 이름 고치기, 지우기, 합치기, 보이기, 비우기,
// spline layer의 Splines 도구(8.12.6절), 스크립트 brush 붙이기(18.10.2절).
#include "TerrainEditLayerMenu.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEditing.h"
#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../ScriptBrush/TerrainScriptBrushChoice.h"
#include "../../ScriptBrush/TerrainScriptBrushList.h"
#include "../../ScriptBrush/TerrainScriptBrushText.h"
#include "TerrainEditLayerCommands.h"
#include "TerrainEditLayerListView.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Object/NativeClass.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/TerrainAllocator.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

namespace {

constexpr TextLiteral EditMenuLayersText =
    Loc("TerrainEditor.EditLayers.Menu.Layers", "Edit Layers");
constexpr TextLiteral EditMenuRenameText = Loc("TerrainEditor.EditLayers.Menu.Rename", "Rename");
constexpr TextLiteral EditMenuDeleteText = Loc("TerrainEditor.EditLayers.Menu.Delete", "Delete");
constexpr TextLiteral EditMenuCollapseText =
    Loc("TerrainEditor.EditLayers.Menu.Collapse", "Collapse");
constexpr TextLiteral EditMenuCollapseAllText =
    Loc("TerrainEditor.EditLayers.Menu.CollapseAll", "Collapse All Layers");
constexpr TextLiteral EditMenuVisibilityText =
    Loc("TerrainEditor.EditLayers.Menu.Visibility", "Visibility");
constexpr TextLiteral EditMenuHideText = Loc("TerrainEditor.EditLayers.Menu.Hide", "Hide Selected");
constexpr TextLiteral EditMenuShowText = Loc("TerrainEditor.EditLayers.Menu.Show", "Show Selected");
constexpr TextLiteral EditMenuShowOnlyText =
    Loc("TerrainEditor.EditLayers.Menu.ShowOnly", "Show Only Selected");
constexpr TextLiteral EditMenuShowOnlyTip =
    Loc("TerrainEditor.EditLayers.Menu.ShowOnly.ToolTip", "Show Only Selected Layer");
constexpr TextLiteral EditMenuShowAllText =
    Loc("TerrainEditor.EditLayers.Menu.ShowAll", "Show All Layers");
constexpr TextLiteral EditMenuDataText = Loc("TerrainEditor.EditLayers.Menu.Data", "Data");
constexpr TextLiteral EditMenuClearHeightText =
    Loc("TerrainEditor.EditLayers.Menu.ClearHeight", "Clear Sculpt Layer");
constexpr TextLiteral EditMenuClearHolesText =
    Loc("TerrainEditor.EditLayers.Menu.ClearVisibility", "Clear Visibility Layer");
constexpr TextLiteral EditMenuClearWeightText =
    Loc("TerrainEditor.EditLayers.Menu.ClearWeight", "Clear All Target Layers");
constexpr TextLiteral EditMenuSplinesText = Loc("TerrainEditor.EditLayers.Menu.Splines", "Splines");
constexpr TextLiteral EditMenuToggleSplinesText =
    Loc("TerrainEditor.EditLayers.Menu.ToggleSplines", "Toggle Splines Tool");
constexpr TextLiteral EditMenuToggleSplinesTip =
    Loc("TerrainEditor.EditLayers.Menu.ToggleSplines.ToolTip",
        "Toggles between the Splines tool and the last editing tool");
constexpr TextLiteral EditMenuDoubleClickText =
    Loc("TerrainEditor.EditLayers.Menu.DoubleClick", "Dbl-Click");

constexpr TextLiteral EditMenuBrushesText = Loc("TerrainEditor.EditLayers.Menu.Brushes", "Brushes");
constexpr TextLiteral EditMenuAssignText =
    Loc("TerrainEditor.EditLayers.Menu.AssignBrush", "Assign Existing Brush");
constexpr TextLiteral EditMenuAssignTip =
    Loc("TerrainEditor.EditLayers.Menu.AssignBrush.ToolTip",
        "Adds a script brush of this level that is not assigned to an edit layer");
constexpr TextLiteral EditMenuNoBrushText =
    Loc("TerrainEditor.EditLayers.Menu.AssignBrush.None", "None");
constexpr TextLiteral EditMenuNoBrushTip =
    Loc("TerrainEditor.EditLayers.Menu.AssignBrush.None.ToolTip",
        "Every script brush of this level is assigned to an edit layer");

Text EditMenuClearText(TerrainToolTargetType type) noexcept {
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return Text(EditMenuClearHeightText);
    case TerrainToolTargetType::Weightmap:
        return Text(EditMenuClearWeightText);
    case TerrainToolTargetType::Visibility:
        break;
    }

    return Text(EditMenuClearHolesText);
}

// 메뉴의 layer를 메뉴에 담는다. 메뉴가 닫히기 전에 다른 줄의 메뉴가 열려도 섞이지 않는다.
class EditLayerMenuMaker {
public:
    EditLayerMenuMaker(ui::MenuBuilder& menu, TerrainEditLayerListView& list) noexcept
        : menu_(menu), list_(list), layer_(list.MenuLayer()) {
    }

    // 할 수 있는지 볼 것이 없는 항목이다. command는 (명령, layer, 목록)을 받는다.
    template <typename Command>
    void Add(const TextLiteral& name, Text&& toolTip, const Command&,
             Text&& keybinding = {}) noexcept {
        menu_.AddEntry(
            Text(name),
            {.execute = Call<Command>(), .toolTip = Move(toolTip), .keybinding = Move(keybinding)});
    }

    // action을 지금 할 수 없으면 꺼지고 툴팁이 까닭이다.
    template <typename Command>
    void Add(Text&& name, TerrainEditLayerAction action, const Command&) noexcept {
        TerrainEditLayerCheck check = list_.Commands()->Check(action, layer_);
        menu_.AddEntry(Move(name),
                       {.execute = Call<Command>(),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [isAllowed = check.isAllowed]() noexcept { return isAllowed; }),
                        .toolTip = Move(check.toolTip)});
    }

private:
    // 메뉴는 목록의 자식에서 열리므로 목록보다 오래 남지 않는다.
    template <typename Command>
    Delegate<void()> Call() noexcept {
        return Delegate<void()>::CreateLambda([list = &list_, layer = layer_]() noexcept {
            Command{}(*list->Commands(), layer, *list);
        });
    }

    ui::MenuBuilder& menu_;
    TerrainEditLayerListView& list_;
    Guid layer_;
};

void AddEditLayerEntries(ui::MenuBuilder& menu, EditLayerMenuMaker& maker) noexcept {
    using Action = TerrainEditLayerAction;
    using Commands = TerrainEditLayerCommands;
    using List = TerrainEditLayerListView;
    menu.BeginSection(Text(EditMenuLayersText));
    maker.Add(Text(EditMenuRenameText), Action::Rename,
              [](Commands& commands, const Guid& layer, List& list) noexcept {
                  commands.RequestRename(layer);
                  list.ScheduleRename();
              });
    maker.Add(Text(EditMenuDeleteText), Action::Delete,
              [](Commands& commands, const Guid& layer, List& list) noexcept {
                  commands.AskDelete(layer, list);
              });
    maker.Add(Text(EditMenuCollapseText), Action::Collapse,
              [](Commands& commands, const Guid& layer, List& list) noexcept {
                  commands.AskCollapse(layer, list);
              });
    maker.Add(Text(EditMenuCollapseAllText), Action::CollapseAll,
              [](Commands& commands, const Guid&, List& list) noexcept {
                  commands.AskCollapseAll(list);
              });
}

void AddVisibilityEntries(ui::MenuBuilder& menu, EditLayerMenuMaker& maker,
                          bool isVisible) noexcept {
    using Commands = TerrainEditLayerCommands;
    using List = TerrainEditLayerListView;
    menu.BeginSection(Text(EditMenuVisibilityText));
    maker.Add(Text(isVisible ? EditMenuHideText : EditMenuShowText), TerrainEditLayerAction::Show,
              [](Commands& commands, const Guid& layer, List&) noexcept {
                  commands.ToggleVisible(layer);
              });
    maker.Add(
        EditMenuShowOnlyText, Text(EditMenuShowOnlyTip),
        [](Commands& commands, const Guid& layer, List&) noexcept { commands.ShowOnly(layer); });
    maker.Add(EditMenuShowAllText, Text(EditMenuShowAllText),
              [](Commands& commands, const Guid&, List&) noexcept { commands.ShowAll(); });
}

// 할 것이 없는 하위 메뉴의 꺼진 항목 하나다. reason이 툴팁이다.
void AddNoBrushEntry(ui::MenuBuilder& menu, Text&& reason) noexcept {
    menu.AddEntry(Text(EditMenuNoBrushText),
                  {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                   .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return false; }),
                   .toolTip = Move(reason)});
}

// layer에 붙일 수 있는 brush의 하위 메뉴를 채운다.
Result<void> FillAssignMenu(ui::MenuBuilder& menu,
                            const SharedPtr<TerrainEditLayerCommands>& commands,
                            const Guid& layer) noexcept {
    TerrainEditMode* const mode = commands->Mode();
    const TerrainEditLayerEntry* const entry = commands->Find(layer);
    if (mode == nullptr || entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!entry->acceptsBrushes || entry->isLocked) {
        AddNoBrushEntry(menu, !entry->acceptsBrushes
                                  ? TerrainScriptBrushLayerRefusedText(entry->kindName)
                                  : TerrainScriptBrushLayerLockedText());
        return Result<void>::Success();
    }

    Array<TerrainScriptBrushChoice> brushes(TerrainAllocator());
    if (auto read = mode->ScriptBrushList().ReadUnassigned(brushes); !read) {
        return read;
    }

    if (brushes.IsEmpty()) {
        AddNoBrushEntry(menu, Text(EditMenuNoBrushTip));
    }

    for (const TerrainScriptBrushChoice& choice : brushes) {
        menu.AddEntry(Text::FromValue(choice.label.View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [commands, layer, brush = choice.brush]() noexcept {
                               commands->AssignBrush(brush, layer);
                           })});
    }

    return Result<void>::Success();
}

void AddBrushEntries(ui::MenuBuilder& menu, const TerrainEditLayerListView& list) noexcept {
    menu.BeginSection(Text(EditMenuBrushesText));
    menu.AddSubMenu(
        Text(EditMenuAssignText),
        ui::MenuFill::CreateLambda([commands = list.Commands(),
                                    layer = list.MenuLayer()](ui::MenuBuilder& builder) noexcept {
            return FillAssignMenu(builder, commands, layer);
        }),
        {.toolTip = Text(EditMenuAssignTip)});
}

} // namespace

Result<SharedPtr<ui::Element>> MakeTerrainEditLayerMenu(Allocator& allocator,
                                                        TerrainEditLayerListView& list) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const SharedPtr<TerrainEditLayerCommands>& commands = list.Commands();
    TerrainEditMode* mode = commands->Mode();
    const TerrainEditLayerEntry* entry = commands->Find(list.MenuLayer());
    if (mode == nullptr || entry == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    ui::MenuAnchor& anchor = *list.Menu();
    auto context = ui::MenuContext::ForElement(allocator, list, commands->RowUi().shaper, anchor);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &anchor);
    EditLayerMenuMaker maker(menu, list);
    AddEditLayerEntries(menu, maker);
    AddVisibilityEntries(menu, maker, entry->isVisible);
    if (mode->AffectsEditLayers() && entry->storesData) {
        menu.BeginSection(Text(EditMenuDataText));
        maker.Add(EditMenuClearText(mode->LayerTargetType()), TerrainEditLayerAction::Clear,
                  [](TerrainEditLayerCommands& commands, const Guid& layer,
                     TerrainEditLayerListView& view) noexcept { commands.AskClear(layer, view); });
    }

    AddBrushEntries(menu, list);
    if (entry->kind == ObjectTypeIdOf<TerrainSplineLayer>()) {
        menu.BeginSection(Text(EditMenuSplinesText));
        maker.Add(
            EditMenuToggleSplinesText, Text(EditMenuToggleSplinesTip),
            [](TerrainEditLayerCommands& commands, const Guid& layer,
               TerrainEditLayerListView&) noexcept { commands.ToggleSplinesTool(layer); },
            Text(EditMenuDoubleClickText));
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
