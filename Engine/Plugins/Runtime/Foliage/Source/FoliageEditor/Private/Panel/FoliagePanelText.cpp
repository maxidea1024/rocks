#include "FoliagePanelText.h"

#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral SelectName = Loc("Foliage.Tool.Select", "Select");
constexpr TextLiteral SelectToolTip =
    Loc("Foliage.Tool.Select.ToolTip",
        "Select foliage instances one at a time. Hold Ctrl to select more than one.");
constexpr TextLiteral LassoName = Loc("Foliage.Tool.Lasso", "Lasso");
constexpr TextLiteral LassoToolTip =
    Loc("Foliage.Tool.Lasso.ToolTip",
        "Select foliage with a brush. Only the active foliage types are selected.");
constexpr TextLiteral PaintName = Loc("Foliage.Tool.Paint", "Paint");
constexpr TextLiteral PaintToolTip =
    Loc("Foliage.Tool.Paint.ToolTip", "Paint the active foliage types. Hold Shift to erase.");
constexpr TextLiteral ReapplyName = Loc("Foliage.Tool.Reapply", "Reapply");
constexpr TextLiteral ReapplyToolTip =
    Loc("Foliage.Tool.Reapply.ToolTip",
        "Apply the current settings of the active foliage types to instances that are already "
        "placed");
constexpr TextLiteral SingleName = Loc("Foliage.Tool.Single", "Single");
constexpr TextLiteral SingleToolTip =
    Loc("Foliage.Tool.Single.ToolTip", "Place one instance of the active foliage types");
constexpr TextLiteral FillName = Loc("Foliage.Tool.Fill", "Fill");
constexpr TextLiteral FillToolTip =
    Loc("Foliage.Tool.Fill.ToolTip",
        "Fill the clicked actor with the active foliage types. Hold Shift to erase.");
constexpr TextLiteral EraseName = Loc("Foliage.Tool.Erase", "Erase");
constexpr TextLiteral EraseToolTip =
    Loc("Foliage.Tool.Erase.ToolTip", "Erase the active foliage types");

constexpr TextLiteral AllName = Loc("Foliage.Command.All", "All");
constexpr TextLiteral AllToolTip = Loc("Foliage.Command.All.ToolTip", "Select all foliage");
constexpr TextLiteral DeselectName = Loc("Foliage.Command.Deselect", "Deselect");
constexpr TextLiteral DeselectToolTip =
    Loc("Foliage.Command.Deselect.ToolTip", "Deselect all foliage instances");
constexpr TextLiteral InvalidName = Loc("Foliage.Command.Invalid", "Invalid");
constexpr TextLiteral InvalidToolTip =
    Loc("Foliage.Command.Invalid.ToolTip",
        "Select the foliage instances that are no longer on a valid surface");
constexpr TextLiteral RemoveName = Loc("Foliage.Command.Remove", "Remove");
constexpr TextLiteral RemoveToolTip =
    Loc("Foliage.Command.Remove.ToolTip", "Remove the selected foliage");

FoliageToolLook MakeLook(const TextLiteral& name, const TextLiteral& toolTip,
                         ui::VectorImageKey icon) noexcept {
    return {Text(name), Text(toolTip), icon};
}

} // namespace

FoliageToolLook LookOf(FoliageToolKind tool) noexcept {
    switch (tool) {
    case FoliageToolKind::Select:
        return MakeLook(SelectName, SelectToolTip, ui::VectorImageKey::FromPath("Foliage/Select"));
    case FoliageToolKind::Lasso:
        return MakeLook(LassoName, LassoToolTip, ui::VectorImageKey::FromPath("Foliage/Lasso"));
    case FoliageToolKind::Paint:
        return MakeLook(PaintName, PaintToolTip, ui::VectorImageKey::FromPath("Foliage/Paint"));
    case FoliageToolKind::Reapply:
        return MakeLook(ReapplyName, ReapplyToolTip,
                        ui::VectorImageKey::FromPath("Foliage/Reapply"));
    case FoliageToolKind::Single:
        return MakeLook(SingleName, SingleToolTip, ui::VectorImageKey::FromPath("Foliage/Single"));
    case FoliageToolKind::Fill:
        return MakeLook(FillName, FillToolTip, ui::VectorImageKey::FromPath("Foliage/Fill"));
    case FoliageToolKind::Erase:
        return MakeLook(EraseName, EraseToolTip, ui::VectorImageKey::FromPath("Foliage/Erase"));
    }

    return {};
}

FoliageToolLook LookOf(FoliageToolCommand command) noexcept {
    switch (command) {
    case FoliageToolCommand::SelectAll:
        return MakeLook(AllName, AllToolTip, ui::VectorImageKey::FromPath("Foliage/All"));
    case FoliageToolCommand::Deselect:
        return MakeLook(DeselectName, DeselectToolTip,
                        ui::VectorImageKey::FromPath("Foliage/Deselect"));
    case FoliageToolCommand::SelectInvalid:
        return MakeLook(InvalidName, InvalidToolTip,
                        ui::VectorImageKey::FromPath("Foliage/Invalid"));
    case FoliageToolCommand::RemoveSelected:
        return MakeLook(RemoveName, RemoveToolTip, ui::VectorImageKey::FromPath("Foliage/Remove"));
    }

    return {};
}

} // namespace rocks
