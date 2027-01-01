#include "FoliageEditCommands.h"

#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

namespace {

constexpr TextLiteral FoliageCommandsCategory = Loc("Foliage.Commands", "Foliage Editor");

struct FoliageCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
};

constexpr FoliageCommandRow FoliageCommandRows[] = {
    {FoliageDecreaseBrushSizeCommand,
     Loc("Foliage.Commands.DecreaseBrushSize", "Decrease Brush Size"),
     Loc("Foliage.Commands.DecreaseBrushSizeToolTip", "Decrease the size of the foliage brush"),
     {.key = input::Key::LeftBracket}},
    {FoliageIncreaseBrushSizeCommand,
     Loc("Foliage.Commands.IncreaseBrushSize", "Increase Brush Size"),
     Loc("Foliage.Commands.IncreaseBrushSizeToolTip", "Increase the size of the foliage brush"),
     {.key = input::Key::RightBracket}},
    {FoliageDecreasePaintDensityCommand,
     Loc("Foliage.Commands.DecreasePaintDensity", "Decrease Paint Density"),
     Loc("Foliage.Commands.DecreasePaintDensityToolTip",
         "Decrease how densely the foliage brush paints"),
     {.key = input::Key::LeftBracket, .control = true}},
    {FoliageIncreasePaintDensityCommand,
     Loc("Foliage.Commands.IncreasePaintDensity", "Increase Paint Density"),
     Loc("Foliage.Commands.IncreasePaintDensityToolTip",
         "Increase how densely the foliage brush paints"),
     {.key = input::Key::RightBracket, .control = true}},
    {FoliageDecreaseEraseDensityCommand,
     Loc("Foliage.Commands.DecreaseEraseDensity", "Decrease Erase Density"),
     Loc("Foliage.Commands.DecreaseEraseDensityToolTip",
         "Decrease the density of foliage that remains after erasing"),
     {.key = input::Key::LeftBracket, .shift = true, .control = true}},
    {FoliageIncreaseEraseDensityCommand,
     Loc("Foliage.Commands.IncreaseEraseDensity", "Increase Erase Density"),
     Loc("Foliage.Commands.IncreaseEraseDensityToolTip",
         "Increase the density of foliage that remains after erasing"),
     {.key = input::Key::RightBracket, .shift = true, .control = true}},
    // UE처럼 처음에는 단축키가 없다. 보기 메뉴에도 있다.
    {FoliageReflectSelectionCommand,
     Loc("Foliage.Commands.ReflectSelection", "Reflect Selection in Palette"),
     Loc("Foliage.Commands.ReflectSelectionToolTip",
         "Select the foliage types of the selected instances in the palette"),
     {}},
    {FoliageResimulateCommand,
     Loc("Foliage.Commands.Resimulate", "Resimulate Procedural Foliage"),
     Loc("Foliage.Commands.ResimulateToolTip",
         "Grow the forests of the selected procedural foliage volumes again"),
     {}},
    {FoliageClearVolumesCommand,
     Loc("Foliage.Commands.ClearVolumes", "Clear Procedural Foliage"),
     Loc("Foliage.Commands.ClearVolumesToolTip",
         "Remove the foliage that the selected procedural foliage volumes planted"),
     {}},
};

} // namespace

Result<void> DefineFoliageEditCommands(ui::CommandSet& set) noexcept {
    for (const FoliageCommandRow& row : FoliageCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added =
                set.Add(row.id, Text(row.label), Text(row.description),
                        {.primary = row.chord, .secondary = {}}, Text(FoliageCommandsCategory));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
