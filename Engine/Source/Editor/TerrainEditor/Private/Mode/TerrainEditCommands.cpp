// 지형 편집 모드의 명령 정의(Docs/Design/Terrain 7.9.4절).
#include "TerrainEditCommands.h"

#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

namespace {

constexpr TextLiteral TerrainCommandsCategory = Loc("TerrainEditor.Commands", "Terrain Editor");

struct TerrainCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    input::Key key;
};

constexpr TerrainCommandRow TerrainCommandRows[] = {
    {TerrainPreviousToolCommand, Loc("TerrainEditor.Commands.PreviousTool", "Previous Tool"),
     Loc("TerrainEditor.Commands.PreviousToolToolTip",
         "Switch to the previous terrain tool in the tool bar"),
     input::Key::Comma},
    {TerrainNextToolCommand, Loc("TerrainEditor.Commands.NextTool", "Next Tool"),
     Loc("TerrainEditor.Commands.NextToolToolTip",
         "Switch to the next terrain tool in the tool bar"),
     input::Key::Period},
    {TerrainDecreaseBrushSizeCommand,
     Loc("TerrainEditor.Commands.DecreaseBrushSize", "Decrease Brush Size"),
     Loc("TerrainEditor.Commands.DecreaseBrushSizeToolTip", "Decrease the size of the brush"),
     input::Key::LeftBracket},
    {TerrainIncreaseBrushSizeCommand,
     Loc("TerrainEditor.Commands.IncreaseBrushSize", "Increase Brush Size"),
     Loc("TerrainEditor.Commands.IncreaseBrushSizeToolTip", "Increase the size of the brush"),
     input::Key::RightBracket},
};

} // namespace

Result<void> DefineTerrainEditCommands(ui::CommandSet& set) noexcept {
    for (const TerrainCommandRow& row : TerrainCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(row.id, Text(row.label), Text(row.description),
                                 {.primary = {.key = row.key}, .secondary = {}},
                                 Text(TerrainCommandsCategory));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
