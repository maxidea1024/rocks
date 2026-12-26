// Target Layers의 줄 메뉴(Docs/Design/Terrain 8.10.5절): 파일 도구로 가기, 이름 고치기, 채우기,
// 비우기.
#include "TerrainLayerMenu.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainPaintLayerEditing.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditText.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerListView.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

namespace {

constexpr TextLiteral LayerMenuTitle = Loc("TerrainEditor.Layers.Menu", "Layer Actions");
constexpr TextLiteral LayerMenuTransfer =
    Loc("TerrainEditor.Layers.Menu.Transfer", "Import From/Export To File...");
constexpr TextLiteral LayerMenuTransferTip =
    Loc("TerrainEditor.Layers.Menu.Transfer.ToolTip",
        "Opens the Terrain Import tool in order to import / export layers from / to external "
        "files.");
constexpr TextLiteral LayerMenuRename = Loc("TerrainEditor.Layers.Menu.Rename", "Rename Layer");
constexpr TextLiteral LayerMenuRenameTip =
    Loc("TerrainEditor.Layers.Menu.Rename.ToolTip", "Rename this target layer.");
constexpr TextLiteral LayerMenuFill = Loc("TerrainEditor.Layers.Menu.Fill", "Fill Layer");
constexpr TextLiteral LayerMenuFillTip =
    Loc("TerrainEditor.Layers.Menu.Fill.ToolTip",
        "Fills this layer to 100% across the entire terrain on this edit layer.");

struct LayerClearText {
    TextLiteral name;
    TextLiteral toolTip;
};

// TerrainLayerTarget의 차례다.
constexpr LayerClearText LayerClearTexts[] = {
    {Loc("TerrainEditor.Layers.Menu.ClearHeight", "Clear Heightmap Layer"),
     Loc("TerrainEditor.Layers.Menu.ClearHeight.ToolTip",
         "Clears all sculpting heightmap data for this edit layer.")},
    {Loc("TerrainEditor.Layers.Menu.ClearVisibility", "Clear Visibility Layer"),
     Loc("TerrainEditor.Layers.Menu.ClearVisibility.ToolTip",
         "Removes all holes painted in the visibility for this edit layer.")},
    {Loc("TerrainEditor.Layers.Menu.ClearWeight", "Clear Weightmap Layer"),
     Loc("TerrainEditor.Layers.Menu.ClearWeight.ToolTip",
         "Clears this target layer to 0% across the entire terrain on this edit layer.")}};

// 할 수 없는 까닭이 있으면 그 글, 아니면 하는 일의 글이다.
Text LayerMenuToolTip(TerrainEditBlock block, const TextLiteral& toolTip) noexcept {
    return block == TerrainEditBlock::None ? Text(toolTip) : TerrainEditBlockText(block);
}

void ClearLayerTarget(TerrainPaintLayerEditing& layers, TerrainLayerTarget target,
                      Name layer) noexcept {
    switch (target) {
    case TerrainLayerTarget::Height:
        (void)layers.ClearHeights();
        break;
    case TerrainLayerTarget::Visibility:
        (void)layers.ClearHoles();
        break;
    case TerrainLayerTarget::Weight:
        (void)layers.Clear(layer);
        break;
    }
}

} // namespace

Result<SharedPtr<ui::Element>> MakeTerrainLayerMenu(Allocator& allocator,
                                                    TerrainLayerListView& list) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const SharedPtr<TerrainLayerCommands>& commands = list.Commands();
    TerrainEditMode* mode = commands->Mode();
    if (mode == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    ui::MenuAnchor& anchor = *list.Menu();
    auto context = ui::MenuContext::ForElement(allocator, list, commands->RowUi().shaper, anchor);
    if (!context) {
        return Made::Failure(context.Error());
    }

    // 메뉴는 목록의 자식에서 열리므로 목록보다 오래 남지 않는다.
    TerrainLayerListView* view = &list;
    ui::MenuBuilder menu(context.Value(), &anchor);
    menu.BeginSection(Text(LayerMenuTitle));
    menu.AddEntry(Text(LayerMenuTransfer), {.execute = Delegate<void()>::CreateWeak(
                                                commands, &TerrainLayerCommands::OpenTransfer),
                                            .toolTip = Text(LayerMenuTransferTip)});
    if (list.MenuTarget() == TerrainLayerTarget::Weight) {
        menu.AddEntry(Text(LayerMenuRename),
                      {.execute = Delegate<void()>::CreateLambda([view]() noexcept {
                           view->Commands()->RequestRename(view->MenuLayer());
                           view->ScheduleRename();
                       }),
                       .toolTip = Text(LayerMenuRenameTip)});
        const TerrainEditBlock block = mode->PaintLayers().FillBlock(list.MenuLayer());
        menu.AddEntry(Text(LayerMenuFill),
                      {.execute = Delegate<void()>::CreateLambda([view]() noexcept {
                           if (TerrainEditMode* now = view->Commands()->Mode()) {
                               (void)now->PaintLayers().Fill(view->MenuLayer());
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [block]() noexcept { return block == TerrainEditBlock::None; }),
                       .toolTip = LayerMenuToolTip(block, LayerMenuFillTip)});
    }

    const LayerClearText& clear = LayerClearTexts[static_cast<usize>(list.MenuTarget())];
    const TerrainEditBlock block = mode->PaintLayers().ClearBlock(list.MenuLayer());
    menu.AddEntry(Text(clear.name),
                  {.execute = Delegate<void()>::CreateLambda([view]() noexcept {
                       if (TerrainEditMode* now = view->Commands()->Mode()) {
                           ClearLayerTarget(now->PaintLayers(), view->MenuTarget(),
                                            view->MenuLayer());
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [block]() noexcept { return block == TerrainEditBlock::None; }),
                   .toolTip = LayerMenuToolTip(block, clear.toolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
