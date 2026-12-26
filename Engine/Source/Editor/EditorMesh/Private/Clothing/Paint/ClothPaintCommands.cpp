#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintCommands.h"

#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MeshPainterCategory = Loc("MeshPainter.Commands.Category", "Mesh Painter");
constexpr TextLiteral ClothPainterCategory = Loc("ClothPainter.Commands.Category", "Cloth Painter");

constexpr TextLiteral RadiusUpText =
    Loc("MeshPainter.Commands.IncreaseBrushRadius", "Increase Brush Radius");
constexpr TextLiteral RadiusUpToolTip =
    Loc("MeshPainter.Commands.IncreaseBrushRadiusToolTip",
        "Press this key to increase brush radius by a percentage of its current size.");
constexpr TextLiteral RadiusDownText =
    Loc("MeshPainter.Commands.DecreaseBrushRadius", "Decrease Brush Size");
constexpr TextLiteral RadiusDownToolTip =
    Loc("MeshPainter.Commands.DecreaseBrushRadiusToolTip",
        "Press this key to decrease brush radius by a percentage of its current size.");
constexpr TextLiteral StrengthUpText =
    Loc("MeshPainter.Commands.IncreaseBrushStrength", "Increase Brush Strength");
constexpr TextLiteral StrengthUpToolTip =
    Loc("MeshPainter.Commands.IncreaseBrushStrengthToolTip",
        "Press this key to increase brush strength by a fixed increment.");
constexpr TextLiteral StrengthDownText =
    Loc("MeshPainter.Commands.DecreaseBrushStrength", "Decrease Brush Strength");
constexpr TextLiteral StrengthDownToolTip =
    Loc("MeshPainter.Commands.DecreaseBrushStrengthToolTip",
        "Press this key to decrease brush strength by a fixed increment.");
constexpr TextLiteral FalloffUpText =
    Loc("MeshPainter.Commands.IncreaseBrushFalloff", "Increase Brush Falloff");
constexpr TextLiteral FalloffUpToolTip =
    Loc("MeshPainter.Commands.IncreaseBrushFalloffToolTip",
        "Press this key to increase brush falloff by a fixed increment.");
constexpr TextLiteral FalloffDownText =
    Loc("MeshPainter.Commands.DecreaseBrushFalloff", "Decrease Brush Falloff");
constexpr TextLiteral FalloffDownToolTip =
    Loc("MeshPainter.Commands.DecreaseBrushFalloffToolTip",
        "Press this key to decrease brush falloff by a fixed increment.");
constexpr TextLiteral ApplyGradientText =
    Loc("ClothPainter.Commands.ApplyGradient", "Apply gradient");
constexpr TextLiteral ApplyGradientToolTip =
    Loc("ClothPainter.Commands.ApplyGradientToolTip",
        "Apply the gradient when the clothing paint gradient tool is active.");

constexpr ClothBrushCommand BrushCommands[] = {
    {SkeletalMeshBrushRadiusUpCommand, ClothBrushStep::RadiusUp},
    {SkeletalMeshBrushRadiusDownCommand, ClothBrushStep::RadiusDown},
    {SkeletalMeshBrushStrengthUpCommand, ClothBrushStep::StrengthUp},
    {SkeletalMeshBrushStrengthDownCommand, ClothBrushStep::StrengthDown},
    {SkeletalMeshBrushFalloffUpCommand, ClothBrushStep::FalloffUp},
    {SkeletalMeshBrushFalloffDownCommand, ClothBrushStep::FalloffDown},
};

} // namespace

Span<const ClothBrushCommand> ClothBrushCommands() noexcept {
    return BrushCommands;
}

Result<void> DefineClothPaintCommands(ui::CommandSet& set) noexcept {
    struct Row {
        Guid id;
        TextLiteral label;
        TextLiteral toolTip;
        ui::KeyChord chord;
        TextLiteral category;
    };

    constexpr input::Key Up = input::Key::RightBracket;
    constexpr input::Key Down = input::Key::LeftBracket;
    const Row rows[] = {
        {SkeletalMeshBrushRadiusUpCommand,
         RadiusUpText,
         RadiusUpToolTip,
         {.key = Up},
         MeshPainterCategory},
        {SkeletalMeshBrushRadiusDownCommand,
         RadiusDownText,
         RadiusDownToolTip,
         {.key = Down},
         MeshPainterCategory},
        {SkeletalMeshBrushStrengthUpCommand,
         StrengthUpText,
         StrengthUpToolTip,
         {.key = Up, .control = true},
         MeshPainterCategory},
        {SkeletalMeshBrushStrengthDownCommand,
         StrengthDownText,
         StrengthDownToolTip,
         {.key = Down, .control = true},
         MeshPainterCategory},
        {SkeletalMeshBrushFalloffUpCommand,
         FalloffUpText,
         FalloffUpToolTip,
         {.key = Up, .shift = true, .control = true},
         MeshPainterCategory},
        {SkeletalMeshBrushFalloffDownCommand,
         FalloffDownText,
         FalloffDownToolTip,
         {.key = Down, .shift = true, .control = true},
         MeshPainterCategory},
        {SkeletalMeshApplyClothGradientCommand,
         ApplyGradientText,
         ApplyGradientToolTip,
         {.key = input::Key::Enter},
         ClothPainterCategory},
    };
    for (const Row& row : rows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(row.id, row.label, row.toolTip,
                                 {.primary = row.chord, .secondary = {}}, row.category);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
