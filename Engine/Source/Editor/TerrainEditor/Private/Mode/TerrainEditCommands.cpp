// 지형 편집 모드의 명령 정의(Docs/Design/Terrain 7.9.4절).
#include "TerrainEditCommands.h"

#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

namespace {

constexpr TextLiteral TerrainCommandsCategory = Loc("TerrainEditor.Commands", "Terrain Editor");

struct TerrainCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
};

constexpr TerrainCommandRow TerrainCommandRows[] = {
    {TerrainPreviousToolCommand,
     Loc("TerrainEditor.Commands.PreviousTool", "Previous Tool"),
     Loc("TerrainEditor.Commands.PreviousToolToolTip",
         "Switch to the previous terrain tool in the tool bar"),
     {.key = input::Key::Comma}},
    {TerrainNextToolCommand,
     Loc("TerrainEditor.Commands.NextTool", "Next Tool"),
     Loc("TerrainEditor.Commands.NextToolToolTip",
         "Switch to the next terrain tool in the tool bar"),
     {.key = input::Key::Period}},
    {TerrainDecreaseBrushSizeCommand,
     Loc("TerrainEditor.Commands.DecreaseBrushSize", "Decrease Brush Size"),
     Loc("TerrainEditor.Commands.DecreaseBrushSizeToolTip", "Decrease the size of the brush"),
     {.key = input::Key::LeftBracket}},
    {TerrainIncreaseBrushSizeCommand,
     Loc("TerrainEditor.Commands.IncreaseBrushSize", "Increase Brush Size"),
     Loc("TerrainEditor.Commands.IncreaseBrushSizeToolTip", "Increase the size of the brush"),
     {.key = input::Key::RightBracket}},
    {TerrainDecreaseBrushStrengthCommand,
     Loc("TerrainEditor.Commands.DecreaseBrushStrength", "Decrease Brush Strength"),
     Loc("TerrainEditor.Commands.DecreaseBrushStrengthToolTip",
         "Decrease the strength of the tool"),
     {.key = input::Key::LeftBracket, .control = true}},
    {TerrainIncreaseBrushStrengthCommand,
     Loc("TerrainEditor.Commands.IncreaseBrushStrength", "Increase Brush Strength"),
     Loc("TerrainEditor.Commands.IncreaseBrushStrengthToolTip",
         "Increase the strength of the tool"),
     {.key = input::Key::RightBracket, .control = true}},
    {TerrainDecreaseBrushFalloffCommand,
     Loc("TerrainEditor.Commands.DecreaseBrushFalloff", "Decrease Brush Falloff"),
     Loc("TerrainEditor.Commands.DecreaseBrushFalloffToolTip", "Decrease the falloff of the brush"),
     {.key = input::Key::LeftBracket, .shift = true, .control = true}},
    {TerrainIncreaseBrushFalloffCommand,
     Loc("TerrainEditor.Commands.IncreaseBrushFalloff", "Increase Brush Falloff"),
     Loc("TerrainEditor.Commands.IncreaseBrushFalloffToolTip", "Increase the falloff of the brush"),
     {.key = input::Key::RightBracket, .shift = true, .control = true}},
    // UE처럼 기본 키가 없다.
    {TerrainDecreaseBrushRotationCommand,
     Loc("TerrainEditor.Commands.DecreaseBrushRotation", "Decrease Alpha Brush Rotation"),
     Loc("TerrainEditor.Commands.DecreaseBrushRotationToolTip",
         "Decrease the rotation of the brush texture by a fixed increment"),
     {}},
    {TerrainIncreaseBrushRotationCommand,
     Loc("TerrainEditor.Commands.IncreaseBrushRotation", "Increase Alpha Brush Rotation"),
     Loc("TerrainEditor.Commands.IncreaseBrushRotationToolTip",
         "Increase the rotation of the brush texture by a fixed increment"),
     {}},
};

} // namespace

Result<void> DefineTerrainEditCommands(ui::CommandSet& set) noexcept {
    for (const TerrainCommandRow& row : TerrainCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added =
                set.Add(row.id, Text(row.label), Text(row.description),
                        {.primary = row.chord, .secondary = {}}, Text(TerrainCommandsCategory));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
