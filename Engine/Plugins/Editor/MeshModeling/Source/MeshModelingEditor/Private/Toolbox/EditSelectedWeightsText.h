#pragma once

#include <Localization/Loc.h>

// Edit Selection과 Edit Weights의 글이다(UE SkinWeightDetailCustomization.cpp).
namespace rocks::editor::edit_selected_weights_text {

inline constexpr TextLiteral SelectionCategory =
    Loc("MeshTools.EditSkinWeights.EditSelection", "Edit Selection");
inline constexpr TextLiteral WeightsCategory =
    Loc("MeshTools.EditSkinWeights.EditWeights", "Edit Weights");

inline constexpr TextLiteral Vertices = Loc("MeshTools.EditSkinWeights.Vertices", "Vertices");
inline constexpr TextLiteral VerticesToolTip =
    Loc("MeshTools.EditSkinWeights.Vertices.ToolTip",
        "Select mesh vertices. Ctrl-clicking converts the current selection to vertices.");
inline constexpr TextLiteral Edges = Loc("MeshTools.EditSkinWeights.Edges", "Edges");
inline constexpr TextLiteral EdgesToolTip =
    Loc("MeshTools.EditSkinWeights.Edges.ToolTip",
        "Select mesh edges. Ctrl-clicking converts the current selection to edges.");
inline constexpr TextLiteral Faces = Loc("MeshTools.EditSkinWeights.Faces", "Faces");
inline constexpr TextLiteral FacesToolTip =
    Loc("MeshTools.EditSkinWeights.Faces.ToolTip",
        "Select mesh faces. Ctrl-clicking converts the current selection to faces.");

inline constexpr TextLiteral Grow = Loc("MeshTools.EditSkinWeights.Grow", "Grow");
inline constexpr TextLiteral GrowToolTip =
    Loc("MeshTools.EditSkinWeights.Grow.ToolTip",
        "Grow the current selection by adding connected neighbors to current selection.");
inline constexpr TextLiteral Shrink = Loc("MeshTools.EditSkinWeights.Shrink", "Shrink");
inline constexpr TextLiteral ShrinkToolTip =
    Loc("MeshTools.EditSkinWeights.Shrink.ToolTip",
        "Shrink the current selection by removing components on the border of the current "
        "selection.");
inline constexpr TextLiteral Flood = Loc("MeshTools.EditSkinWeights.FloodSelection", "Flood");
inline constexpr TextLiteral FloodToolTip =
    Loc("MeshTools.EditSkinWeights.FloodSelection.ToolTip",
        "Flood the current selection by adding all connected components to the current "
        "selection.");
inline constexpr TextLiteral Affected = Loc("MeshTools.EditSkinWeights.Affected", "Affected");
inline constexpr TextLiteral AffectedToolTip =
    Loc("MeshTools.EditSkinWeights.Affected.ToolTip",
        "Select vertices that are affected by the currently selected bone(s).\n"
        "Holding Shift or Ctrl will add or subtract affected vertices from the current "
        "selection.");
inline constexpr TextLiteral Border = Loc("MeshTools.EditSkinWeights.Border", "Convert to Border");
inline constexpr TextLiteral BorderToolTip =
    Loc("MeshTools.EditSkinWeights.Border.ToolTip",
        "Select vertices on the border of the current selection.");
inline constexpr TextLiteral InfluenceCount =
    Loc("MeshTools.EditSkinWeights.InfluenceCount", "Influence Count");
inline constexpr TextLiteral InfluenceCountToolTip =
    Loc("MeshTools.EditSkinWeights.InfluenceCount.ToolTip",
        "Select vertices that are affected by at least N influences.");

inline constexpr TextLiteral NothingSelected =
    Loc("MeshTools.EditSkinWeights.NothingSelected",
        "Select vertices on target mesh to edit weights...");

inline constexpr TextLiteral FloodWeights =
    Loc("MeshTools.EditSkinWeights.FloodWeights", "Flood Weights Slider");
inline constexpr TextLiteral FloodModeToolTip =
    Loc("MeshTools.EditSkinWeights.FloodWeights.Mode.ToolTip",
        "Add: applies the current weight plus the flood value to the new weight.\n"
        "Multiply: applies the current weight multiplied by the flood value to the new weight.\n"
        "This operation applies interactively while dragging the slider. It operates on the "
        "currently selected vertices.");
inline constexpr TextLiteral FloodWeightsToolTip =
    Loc("MeshTools.EditSkinWeights.FloodWeights.ToolTip",
        "Drag the slider to interactively adjust weights on the selected vertices.");
inline constexpr TextLiteral Add = Loc("MeshTools.EditSkinWeights.AddWeights", "Add");
inline constexpr TextLiteral AddToolTip =
    Loc("MeshTools.EditSkinWeights.AddWeights.ToolTip",
        "Add: applies the current weight plus the flood value to the new weight.\n"
        "This operation applies to the currently selected vertices.");
inline constexpr TextLiteral AddValueToolTip =
    Loc("MeshTools.EditSkinWeights.AddWeights.Value.ToolTip",
        "Adjust the value to Add to the selected vertices.");
inline constexpr TextLiteral Multiply =
    Loc("MeshTools.EditSkinWeights.MultiplyWeights", "Multiply");
inline constexpr TextLiteral Replace = Loc("MeshTools.EditSkinWeights.ReplaceWeights", "Replace");
inline constexpr TextLiteral ReplaceToolTip =
    Loc("MeshTools.EditSkinWeights.ReplaceWeights.ToolTip",
        "Replace: the weight of selected vertices is replaced by the specified value.\n"
        "This operation applies to the currently selected vertices.");
inline constexpr TextLiteral ReplaceValueToolTip =
    Loc("MeshTools.EditSkinWeights.ReplaceWeights.Value.ToolTip",
        "Adjust the value to Replace on the selected vertices.");
inline constexpr TextLiteral Average = Loc("MeshTools.EditSkinWeights.Average", "Average");
inline constexpr TextLiteral AverageToolTip =
    Loc("MeshTools.EditSkinWeights.Average.ToolTip",
        "Weights on all selected vertices are set to the average of all selected vertices.");
inline constexpr TextLiteral AverageValueToolTip =
    Loc("MeshTools.EditSkinWeights.Average.Value.ToolTip",
        "Blend the amount to Average the weights on the selected vertices.");
inline constexpr TextLiteral Relax = Loc("MeshTools.EditSkinWeights.RelaxWeights", "Relax");
inline constexpr TextLiteral RelaxToolTip =
    Loc("MeshTools.EditSkinWeights.RelaxWeights.ToolTip",
        "Relax: the weight of each selected vertex is replaced by the average of its neighbors.\n"
        "This smooths weights across the mesh.");
inline constexpr TextLiteral RelaxValueToolTip =
    Loc("MeshTools.EditSkinWeights.RelaxWeights.Value.ToolTip",
        "Blend the amount to Relax the weights on the selected vertices.");

inline constexpr TextLiteral MirrorPlane =
    Loc("MeshTools.EditSkinWeights.MirrorPlane", "Mirror Plane");
inline constexpr TextLiteral MirrorPlaneToolTip =
    Loc("MeshTools.EditSkinWeights.MirrorPlane.ToolTip", "The plane to copy weights across.");
inline constexpr TextLiteral AxisToolTip =
    Loc("MeshTools.EditSkinWeights.MirrorAxis.ToolTip", "X: copies weights across the YZ plane.\n"
                                                        "Y: copies weights across the XZ plane.\n"
                                                        "Z: copies weights across the XY plane.");
inline constexpr TextLiteral AxisX = Loc("MeshTools.EditSkinWeights.MirrorAxis.X", "X");
inline constexpr TextLiteral AxisY = Loc("MeshTools.EditSkinWeights.MirrorAxis.Y", "Y");
inline constexpr TextLiteral AxisZ = Loc("MeshTools.EditSkinWeights.MirrorAxis.Z", "Z");
inline constexpr TextLiteral DirectionToolTip =
    Loc("MeshTools.EditSkinWeights.MirrorDirection.ToolTip",
        "The direction that determines what side of the plane to copy weights from.");
inline constexpr TextLiteral PositiveToNegative =
    Loc("MeshTools.EditSkinWeights.MirrorDirection.PositiveToNegative", "+ to -");
inline constexpr TextLiteral NegativeToPositive =
    Loc("MeshTools.EditSkinWeights.MirrorDirection.NegativeToPositive", "- to +");
inline constexpr TextLiteral Mirror = Loc("MeshTools.EditSkinWeights.Mirror", "Mirror");
inline constexpr TextLiteral MirrorToolTip =
    Loc("MeshTools.EditSkinWeights.Mirror.ToolTip",
        "Weights are copied across the given plane in the given direction.\n"
        "This command operates on the selected vertices.");

inline constexpr TextLiteral Normalize = Loc("MeshTools.EditSkinWeights.Normalize", "Normalize");
inline constexpr TextLiteral NormalizeToolTip =
    Loc("MeshTools.EditSkinWeights.Normalize.ToolTip",
        "Forces the weights on the selected vertices to sum to 1.\n"
        "This command operates on the selected vertices.");
inline constexpr TextLiteral Hammer = Loc("MeshTools.EditSkinWeights.Hammer", "Hammer");
inline constexpr TextLiteral HammerToolTip =
    Loc("MeshTools.EditSkinWeights.Hammer.ToolTip",
        "Copies the weight of the nearest non-selected vertex.\n"
        "This command operates on the selected vertices.");
inline constexpr TextLiteral Prune = Loc("MeshTools.EditSkinWeights.Prune", "Prune");
inline constexpr TextLiteral PruneToolTip =
    Loc("MeshTools.EditSkinWeights.Prune.ToolTip",
        "Removes influences with weights below the given threshold value.\n"
        "Pruned bones are removed from the list of bones affecting the given vertex.\n"
        "Pruned bones will no longer receive weight when a vertex is normalized.\n"
        "This command operates on the selected vertices.");
inline constexpr TextLiteral Clamp = Loc("MeshTools.EditSkinWeights.Clamp", "Clamp");
inline constexpr TextLiteral ClampToolTip =
    Loc("MeshTools.EditSkinWeights.Clamp.ToolTip",
        "Clamp the number of influences to not exceed the target value.\n"
        "Removes smallest influences first.\n"
        "This command operates on the selected vertices.");
inline constexpr TextLiteral Copy = Loc("MeshTools.EditSkinWeights.Copy", "Copy");
inline constexpr TextLiteral CopyToolTip =
    Loc("MeshTools.EditSkinWeights.Copy.ToolTip",
        "Copy the average weights of the selected vertices to the clipboard.\n"
        "This is designed to work with the Paste command.");
inline constexpr TextLiteral Paste = Loc("MeshTools.EditSkinWeights.Paste", "Paste");
inline constexpr TextLiteral PasteToolTip =
    Loc("MeshTools.EditSkinWeights.Paste.ToolTip",
        "Paste the weights on the selected vertices.\n"
        "This command requires the clipboard contain weights from the Copy command.");
inline constexpr TextLiteral BoneWeights =
    Loc("MeshTools.EditSkinWeights.BoneWeights", "Component Editor");

} // namespace rocks::editor::edit_selected_weights_text
