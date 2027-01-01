// 지형 편집 모드의 화면 글(Docs/Design/Terrain 7.9.4절, 8.10.3절).
#include "TerrainEditText.h"

#include <Base/InitializerList.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral EditBlockNoLevel =
    Loc("TerrainEditor.Blocked.NoLevel", "Open a level to edit terrain.");
constexpr TextLiteral EditBlockTryout =
    Loc("TerrainEditor.Blocked.Tryout", "Terrain cannot be edited during a Tryout.");
constexpr TextLiteral EditBlockNoTerrain =
    Loc("TerrainEditor.Blocked.NoTerrain", "There is no terrain in the level. Create one first.");
constexpr TextLiteral EditBlockNoOwner =
    Loc("TerrainEditor.Blocked.NoOwner",
        "The Terrain actor that owns this terrain is not loaded, so the terrain cannot be changed. "
        "Load the level that contains it.");
constexpr TextLiteral EditBlockPlacedPrefab =
    Loc("TerrainEditor.Blocked.PlacedPrefab",
        "This terrain belongs to a prefab instance. It cannot be edited in the level yet.");
constexpr TextLiteral EditBlockNoLayer =
    Loc("TerrainEditor.Blocked.NoLayer",
        "No layer selected. You must first choose a layer to work on.");
constexpr TextLiteral EditBlockLayerHidden = Loc(
    "TerrainEditor.Blocked.LayerHidden", "Painting or sculpting in a hidden layer is not allowed.");
constexpr TextLiteral EditBlockLayerLocked =
    Loc("TerrainEditor.Blocked.LayerLocked",
        "This layer is locked. You must unlock it before you can work on this layer.");
constexpr TextLiteral EditBlockLayerSplines =
    Loc("TerrainEditor.Blocked.LayerSplines", "This layer is reserved for Terrain Splines.");
constexpr TextLiteral EditBlockLayerUnsupported = Loc(
    "TerrainEditor.Blocked.LayerUnsupported", "This layer's type doesn't support direct editing.");
constexpr TextLiteral EditBlockLayerRefusesBrushes =
    Loc("TerrainEditor.Blocked.LayerRefusesBrushes",
        "This layer's type doesn't support script brushes.");
constexpr TextLiteral EditBlockSplinesHidden =
    Loc("TerrainEditor.Blocked.SplinesHidden",
        "The Splines edit layer of this terrain is hidden. Show it to edit splines.");
constexpr TextLiteral EditBlockSplinesLocked =
    Loc("TerrainEditor.Blocked.SplinesLocked",
        "The Splines edit layer of this terrain is locked. Unlock it to edit splines.");

constexpr TextLiteral EditBlockNoPaintLayer =
    Loc("TerrainEditor.Blocked.NoPaintLayer",
        "This terrain has no target layers. You must create a target layer before you can paint.");
constexpr TextLiteral EditBlockNoLayerInfo =
    Loc("TerrainEditor.Blocked.NoLayerInfo",
        "This layer has no layer info assigned yet. You must create or assign a layer info before "
        "you can paint this layer.");

constexpr TextLiteral EditBlockNoBrushImage = Loc(
    "TerrainEditor.Blocked.NoBrushImage",
    "The brush has no usable texture. Choose a texture with source data in the brush settings.");

constexpr TextLiteral EditBlockNoRampPoints =
    Loc("TerrainEditor.Blocked.NoRampPoints",
        "Cannot apply ramp, make sure 2 control points are used.");
constexpr TextLiteral EditBlockNoMirrorLine =
    Loc("TerrainEditor.Blocked.NoMirrorLine",
        "Cannot mirror because the mirror point is not inside the terrain. Press \"Recenter\" to "
        "move it to the center.");
constexpr TextLiteral EditBlockNoCopiedRegion =
    Loc("TerrainEditor.Blocked.NoCopiedRegion",
        "There is no copied region to paste. Place the region gizmo and press \"Copy Data to "
        "Gizmo\", or select an area of the terrain and copy it.");
constexpr TextLiteral EditBlockNoHoleMaterial =
    Loc("TerrainEditor.Blocked.NoHoleMaterial",
        "Holes cannot be painted here because the component or terrain material under the brush "
        "has no Terrain Visibility Mask node.");

constexpr TextLiteral NewNoticeFileSize =
    Loc("TerrainEditor.New.FileSizeChanged",
        "The heightmap file now has a different size, so the terrain size was chosen again. Check "
        "it and import again.");
constexpr TextLiteral ResizeNoticeEmpty =
    Loc("TerrainEditor.Resize.Empty", "This terrain has no components.");
constexpr TextLiteral ResizeNoticeInvalid =
    Loc("TerrainEditor.Resize.InvalidSize", "Choose a section size and a number of sections.");
constexpr TextLiteral ResizeNoticeGrid =
    Loc("TerrainEditor.Resize.InvalidGrid", "Choose a region grid size of 0 to 256 components.");
constexpr TextLiteral ResizeNoticeTooLarge =
    Loc("TerrainEditor.Resize.TooLarge",
        "The terrain would be larger than the maximum supported terrain resolution. Choose a "
        "smaller component size, or another resize mode.");
constexpr TextLiteral ResizeNoticeNothing =
    Loc("TerrainEditor.Resize.NothingLeft",
        "No component of this terrain would be left after clipping it. Choose another resize "
        "mode.");
constexpr TextLiteral ResizeNoticeBrushes =
    Loc("TerrainEditor.Resize.BrushesUpdating",
        "The script brushes of this terrain have not finished updating. Wait for them, or hide or "
        "remove the ones that fail.");
constexpr TextLiteral ResizeNoticeNoRegions =
    Loc("TerrainEditor.Resize.NoRegions",
        "This level uses world streaming, but the terrain has no regions, so all of it stays "
        "loaded.");
constexpr TextLiteral ResizeNoticeFailed =
    Loc("TerrainEditor.Resize.Failed",
        "The new component size or region grid could not be applied. The Output Log has the "
        "details.");
constexpr TextLiteral UnassignedPatchText =
    Loc("TerrainEditor.Patches.UnassignedOne",
        "1 terrain patch is not assigned to an edit layer. It does not change the terrain.");
constexpr TextLiteral UnassignedPatchesText =
    Loc("TerrainEditor.Patches.UnassignedMany",
        "{Count} terrain patches are not assigned to an edit layer. They do not change the "
        "terrain.");
constexpr TextLiteral UnfixedPatchText =
    Loc("TerrainEditor.Patches.UnfixedOne",
        "1 terrain patch could not be assigned to an edit layer. The Output Log has the details.");
constexpr TextLiteral UnfixedPatchesText =
    Loc("TerrainEditor.Patches.UnfixedMany",
        "{Count} terrain patches could not be assigned to an edit layer. The Output Log has the "
        "details.");
constexpr TextLiteral FixPatchesText = Loc("TerrainEditor.Patches.Fix", "Fix Patch Bindings");
constexpr TextLiteral FixPatchesTip =
    Loc("TerrainEditor.Patches.FixTip",
        "Assign every such patch to a patch edit layer. A layer is created when the terrain has "
        "none.");
constexpr TextLiteral SplineNoticeNoLayer =
    Loc("TerrainEditor.Splines.NoLayer",
        "This terrain has no Splines edit layer, so splines do not change it.");
constexpr TextLiteral SplineNoticeFailed =
    Loc("TerrainEditor.Splines.Failed",
        "The splines could not be applied to this terrain. The Output Log has the details.");
constexpr TextLiteral SplineNoticeUnknownLayer =
    Loc("TerrainEditor.Splines.UnknownLayer",
        "The splines name the paint layer \"{Layer}\", but this terrain has no such target layer, "
        "so it is not painted.");
constexpr TextLiteral SplineNoticeNoLayerInfo =
    Loc("TerrainEditor.Splines.NoLayerInfo",
        "The splines name the paint layer \"{Layer}\", but it has no layer info, so it is not "
        "painted.");
constexpr TextLiteral SplineNoticeBadTiling =
    Loc("TerrainEditor.Splines.BadTiling",
        "The splines paint the layer \"{Layer}\" without its falloff modulation, because the "
        "tiling of the modulation is near zero.");
constexpr TextLiteral SplineNoticeUnreadable =
    Loc("TerrainEditor.Splines.UnreadableModulation",
        "The splines could not paint the layer \"{Layer}\", so it keeps its old weights: its "
        "falloff modulation texture could not be read. The Output Log has the details.");
constexpr TextLiteral SplineNoticeMeshesFailed =
    Loc("TerrainEditor.Splines.MeshesFailed",
        "The meshes of the splines could not be updated. The Output Log has the details.");
constexpr TextLiteral SplineNoticeUnreadableMesh =
    Loc("TerrainEditor.Splines.UnreadableMesh",
        "A mesh of the splines could not be read, so the segments that use it keep their old "
        "meshes. The Output Log has the details.");
constexpr TextLiteral SplineNoticeFlatMesh =
    Loc("TerrainEditor.Splines.FlatMesh",
        "A mesh of the splines is not placed, because it has no size along its forward or side "
        "axis. The Output Log has the details.");
constexpr TextLiteral SplineNoticeBadPlacement =
    Loc("TerrainEditor.Splines.BadPlacement",
        "A mesh of the splines could not be placed, because its placement is not finite. The "
        "Output Log has the details.");
constexpr TextLiteral NewNoticeFailed =
    Loc("TerrainEditor.New.CreateFailed",
        "The terrain could not be created. The Output Log has the details.");

constexpr TextLiteral NewLayerFileNoInfo =
    Loc("TerrainEditor.New.LayerFileWithoutInfo", "Can't import a layer file without a layer info");

constexpr TextLiteral LayerNameEmpty =
    Loc("TerrainEditor.Layers.NameEmpty", "Target layer name cannot be empty");
constexpr TextLiteral LayerNameReserved = Loc(
    "TerrainEditor.Layers.NameReserved", "This target layer name is reserved for internal usage");
constexpr TextLiteral LayerNameExists =
    Loc("TerrainEditor.Layers.NameExists", "This target layer name already exists");
constexpr TextLiteral LayerInfoReserved =
    Loc("TerrainEditor.Layers.InfoReserved", "This layer info is reserved for internal usage");
constexpr TextLiteral LayerInfoInUse =
    Loc("TerrainEditor.Layers.InfoInUse", "Another target layer already uses this layer info");
constexpr TextLiteral LayerInfoMismatch =
    Loc("TerrainEditor.Layers.InfoMismatch",
        "Can't use this layer info because the layer name does not match");
constexpr TextLiteral LayerInfoFailed =
    Loc("TerrainEditor.Layers.InfoFailed",
        "The layer info could not be created. The Output Log has the details.");
constexpr TextLiteral LayerFailed =
    Loc("TerrainEditor.Layers.Failed",
        "The target layers could not be changed. The Output Log has the details.");
constexpr TextLiteral LayerNoMaterials =
    Loc("TerrainEditor.Layers.NoMaterialLayers",
        "The materials of this terrain have no layers that are missing from the list.");
constexpr TextLiteral LayerAutoFillNothing =
    Loc("TerrainEditor.Layers.AutoFillNothing",
        "{Folder} has no other layer info assets for these target layers.");
constexpr TextLiteral LayerAutoFillAssigned = Loc(
    "TerrainEditor.Layers.AutoFillAssigned", "Every target layer already has a layer info asset.");
constexpr TextLiteral LayerBusy =
    Loc("TerrainEditor.Layers.Busy",
        "Another edit is still in progress. Finish it before changing the target layers.");
constexpr TextLiteral LayerAutoFillPartial =
    Loc("TerrainEditor.Layers.AutoFillPartial",
        "Some target layers could not be filled. The Output Log has the details.");

constexpr TextLiteral ExportNoticeWriting =
    Loc("TerrainEditor.Transfer.Exporting", "Exporting {File}\u2026");
constexpr TextLiteral ExportNoticeDone = Loc("TerrainEditor.Transfer.Exported", "Exported {File}.");
constexpr TextLiteral ExportNoticeWritingFiles =
    Loc("TerrainEditor.Transfer.ExportingFiles", "Exporting {Count} files\u2026");
constexpr TextLiteral ExportNoticeDoneFiles =
    Loc("TerrainEditor.Transfer.ExportedFiles", "Exported {Count} files.");
constexpr TextLiteral ExportNoticeClash =
    Loc("TerrainEditor.Transfer.ExportClash", "Two exports write to the same file.");
constexpr TextLiteral ExportNoticeFailed =
    Loc("TerrainEditor.Transfer.ExportFailed",
        "The terrain could not be exported. The log has the reason.");
constexpr TextLiteral ExportNoticeLeftover =
    Loc("TerrainEditor.Transfer.ExportLeftover",
        "The terrain was exported, but the folder still has \"{File}\" from an earlier export that "
        "had more tiles. Delete the old tiles, or importing the tiles together will mix them.");
constexpr TextLiteral ExportNoticeFormat =
    Loc("TerrainEditor.Transfer.ExportFormat",
        "The terrain cannot be written to a file with this extension.");
constexpr TextLiteral ExportNoticeRegionChanged =
    Loc("TerrainEditor.Region.ExportChanged",
        "The copied data changed while the files were chosen. Export again.");
constexpr TextLiteral ImportNoticeRegionMissing =
    Loc("TerrainEditor.Region.MissingFile",
        "Choose the gizmo heightmap file and a file for every checked layer.");
constexpr TextLiteral ImportNoticeReason =
    Loc("TerrainEditor.Transfer.FileReason", "{File}: {Reason}");
constexpr TextLiteral ImportNoticeDone = Loc("TerrainEditor.Transfer.Imported", "Imported {File}.");
constexpr TextLiteral ImportNoticeDoneFiles =
    Loc("TerrainEditor.Transfer.ImportedFiles", "Imported {Count} files.");
constexpr TextLiteral ImportNoticeReading =
    Loc("TerrainEditor.Transfer.Reading", "Reading files\u2026");
constexpr TextLiteral ImportNoticeUnchanged = Loc(
    "TerrainEditor.Transfer.ImportUnchanged", "The terrain already has the values of the file.");
constexpr TextLiteral ImportNoticeUnchangedFiles =
    Loc("TerrainEditor.Transfer.ImportUnchangedFiles",
        "The terrain already has the values of the files.");
constexpr TextLiteral ImportNoticeMissingFile =
    Loc("TerrainEditor.Transfer.MissingFile", "Choose a file for every checked row.");
constexpr TextLiteral ImportNoticeChanged =
    Loc("TerrainEditor.Transfer.ImportChanged",
        "The files or the target layers changed while the files were read. Import again.");
constexpr TextLiteral ImportNoticeMismatch =
    Loc("TerrainEditor.Transfer.ImportSizeMismatch",
        "The size of this file ({FileWidth}\u00D7{FileHeight}) is not the same as the other files "
        "({Width}\u00D7{Height}).");
constexpr TextLiteral LayerFileNoInfo =
    Loc("TerrainEditor.Transfer.LayerWithoutInfo",
        "This layer doesn't have a valid Layer Info object assigned.");
constexpr TextLiteral ImportNoticeFailed =
    Loc("TerrainEditor.Transfer.ImportFailed",
        "The files could not be imported. The log has the reason.");
constexpr TextLiteral ImportNoticeNotMerged =
    Loc("TerrainEditor.Transfer.ImportNotMerged",
        "The files were imported, but the edit layers could not be merged. The log has the "
        "reason.");
constexpr TextLiteral ImportNoticeOutside =
    Loc("TerrainEditor.Transfer.ImportOutside",
        "The file does not cover any component of the terrain. Move the import position.");
constexpr TextLiteral ImportNoticeFileSize =
    Loc("TerrainEditor.Transfer.ImportFileSizeChanged",
        "A file changed to another size. Check the placement, then import again.");
constexpr TextLiteral ImportSizeQuestionText =
    Loc("TerrainEditor.Transfer.ImportSize.Message",
        "The import size ({FileWidth}\u00D7{FileHeight}) does not match the current Terrain "
        "extent ({Width}\u00D7{Height}), if you continue it will be padded/clipped to fit");

constexpr TextLiteral NewToolNameText = Loc("TerrainEditor.Tool.New", "New");
constexpr TextLiteral NewToolTipText =
    Loc("TerrainEditor.Tool.New.Description", "Create or import a new terrain.");
constexpr TextLiteral SelectToolNameText = Loc("TerrainEditor.Tool.Select", "Select");
constexpr TextLiteral SelectToolTipText =
    Loc("TerrainEditor.Tool.Select.Description",
        "Select terrain components to limit later tools, or to edit their details.");
constexpr TextLiteral AddToolNameText = Loc("TerrainEditor.Tool.Add", "Add");
constexpr TextLiteral AddToolTipText =
    Loc("TerrainEditor.Tool.Add.Description",
        "Add new components to the terrain. A green outline shows where they can be added.");
constexpr TextLiteral DeleteToolNameText = Loc("TerrainEditor.Tool.Delete", "Delete");
constexpr TextLiteral DeleteToolTipText =
    Loc("TerrainEditor.Tool.Delete.Description",
        "Delete the selected terrain components, or the ones under the brush.");
constexpr TextLiteral ImportExportToolNameText =
    Loc("TerrainEditor.Tool.ImportExport", "Import Export");
constexpr TextLiteral ImportExportToolTipText =
    Loc("TerrainEditor.Tool.ImportExport.Description",
        "Import or export the heightmap and the layers of the terrain.");
constexpr TextLiteral ResizeToolNameText = Loc("TerrainEditor.Tool.Resize", "Resize");
constexpr TextLiteral ResizeToolTipText =
    Loc("TerrainEditor.Tool.Resize.Description", "Change the component size of the terrain.");
constexpr TextLiteral SplinesToolNameText = Loc("TerrainEditor.Tool.Splines", "Splines");
constexpr TextLiteral SplinesToolTipText =
    Loc("TerrainEditor.Tool.Splines.Description",
        "Create a Terrain Spline to carve your terrain, modify blendmasks and deform meshes into "
        "roads and other linear features. The settings of the selected points and segments are in "
        "the Inspector.");
constexpr TextLiteral ScriptBrushToolNameText =
    Loc("TerrainEditor.Tool.ScriptBrush", "Script Brush");
constexpr TextLiteral ScriptBrushToolTipText =
    Loc("TerrainEditor.Tool.ScriptBrush.Description",
        "Place script brushes that change the selected edit layer. Choose a brush class, then "
        "click the terrain.");
constexpr TextLiteral SculptToolNameText = Loc("TerrainEditor.Tool.Sculpt", "Sculpt");
constexpr TextLiteral SculptToolTipText =
    Loc("TerrainEditor.Tool.Sculpt.Description",
        "Sculpt height data. Click to raise, Shift+Click to lower.");
constexpr TextLiteral EraseToolNameText = Loc("TerrainEditor.Tool.Erase", "Erase");
constexpr TextLiteral EraseToolTipText =
    Loc("TerrainEditor.Tool.Erase.Description", "Erase the height data of the edit layer.");
constexpr TextLiteral SmoothToolNameText = Loc("TerrainEditor.Tool.Smooth", "Smooth");
constexpr TextLiteral SmoothToolTipText =
    Loc("TerrainEditor.Tool.Smooth.Description", "Smooth the height data under the brush.");
constexpr TextLiteral FlattenToolNameText = Loc("TerrainEditor.Tool.Flatten", "Flatten");
constexpr TextLiteral FlattenToolTipText =
    Loc("TerrainEditor.Tool.Flatten.Description",
        "Flatten an area of height data to the height of the clicked point or a target height.");
constexpr TextLiteral RampToolNameText = Loc("TerrainEditor.Tool.Ramp", "Ramp");
constexpr TextLiteral RampToolTipText =
    Loc("TerrainEditor.Tool.Ramp.Description", "Creates a ramp between two points.");
constexpr TextLiteral ErosionToolNameText = Loc("TerrainEditor.Tool.Erosion", "Erosion");
constexpr TextLiteral ErosionToolTipText =
    Loc("TerrainEditor.Tool.Erosion.Description",
        "Thermal Erosion - Simulates erosion caused by the movement of soil from higher areas to "
        "lower areas.");
constexpr TextLiteral HydroToolNameText = Loc("TerrainEditor.Tool.HydroErosion", "Hydro");
constexpr TextLiteral HydroToolTipText =
    Loc("TerrainEditor.Tool.HydroErosion.Description",
        "Hydro Erosion - Simulates erosion caused by rainfall.");
constexpr TextLiteral NoiseToolNameText = Loc("TerrainEditor.Tool.Noise", "Noise");
constexpr TextLiteral NoiseToolTipText =
    Loc("TerrainEditor.Tool.Noise.Description", "Add noise to the height data.");

constexpr TextLiteral VisibilityToolNameText = Loc("TerrainEditor.Tool.Visibility", "Visibility");
constexpr TextLiteral VisibilityToolTipText =
    Loc("TerrainEditor.Tool.Visibility.Description",
        "Mask out the visibility and collision of areas of the terrain. Click to cut holes, "
        "Shift+Click to fill them. The material needs a Terrain Visibility Mask node.");
constexpr TextLiteral MirrorToolNameText = Loc("TerrainEditor.Tool.Mirror", "Mirror");
constexpr TextLiteral MirrorToolTipText =
    Loc("TerrainEditor.Tool.Mirror.Description",
        "Copy one side of a terrain to the other side so that you can easily mirror or rotate the "
        "terrain geometry along the X or Y axis.");
constexpr TextLiteral CopyPasteToolNameText = Loc("TerrainEditor.Tool.CopyPaste", "Copy/Paste");
constexpr TextLiteral CopyPasteToolTipText =
    Loc("TerrainEditor.Tool.CopyPaste.Description",
        "Copy terrain data from one area to another, or to another terrain. Move the region gizmo "
        "over an area, copy the data to the gizmo, then move the gizmo and paste with the brush.");
constexpr TextLiteral MaskToolNameText = Loc("TerrainEditor.Tool.Mask", "Region Selection");
constexpr TextLiteral MaskToolTipText =
    Loc("TerrainEditor.Tool.Mask.Description",
        "Select a region of the terrain to use as a mask for other tools. Shift+Click to remove "
        "from the region.");

constexpr TextLiteral PaintToolNameText = Loc("TerrainEditor.Tool.Paint", "Paint");
constexpr TextLiteral PaintToolTipText =
    Loc("TerrainEditor.Tool.Paint.Description", "Paint weight data. Click to paint, Shift+Click to "
                                                "erase.");
constexpr TextLiteral PaintSmoothToolTipText =
    Loc("TerrainEditor.Tool.PaintSmooth.Description",
        "Smooth the weights of the selected target layer under the brush.");
constexpr TextLiteral PaintFlattenToolTipText =
    Loc("TerrainEditor.Tool.PaintFlatten.Description",
        "Flatten the weights of the selected target layer to the weight of the clicked point.");
constexpr TextLiteral PaintNoiseToolTipText =
    Loc("TerrainEditor.Tool.PaintNoise.Description",
        "Add noise to the weights of the selected target layer.");

constexpr TextLiteral ManageModeNameText = Loc("TerrainEditor.ToolMode.Manage", "Manage");
constexpr TextLiteral ManageModeTipText =
    Loc("TerrainEditor.ToolMode.Manage.Description",
        "Create terrain, and select, add or delete its components.");
constexpr TextLiteral SculptModeNameText = Loc("TerrainEditor.ToolMode.Sculpt", "Sculpt");
constexpr TextLiteral SculptModeTipText =
    Loc("TerrainEditor.ToolMode.Sculpt.Description", "Change the shape of the terrain.");
constexpr TextLiteral PaintModeNameText = Loc("TerrainEditor.ToolMode.Paint", "Paint");
constexpr TextLiteral PaintModeTipText =
    Loc("TerrainEditor.ToolMode.Paint.Description", "Paint the target layers of the terrain.");

} // namespace

Text TerrainEditBlockText(TerrainEditBlock block) noexcept {
    switch (block) {
    case TerrainEditBlock::NoLevel:
        return Text(EditBlockNoLevel);
    case TerrainEditBlock::Tryout:
        return Text(EditBlockTryout);
    case TerrainEditBlock::NoTerrain:
        return Text(EditBlockNoTerrain);
    case TerrainEditBlock::NoOwner:
        return Text(EditBlockNoOwner);
    case TerrainEditBlock::PlacedPrefab:
        return Text(EditBlockPlacedPrefab);
    case TerrainEditBlock::NoLayer:
        return Text(EditBlockNoLayer);
    case TerrainEditBlock::LayerHidden:
        return Text(EditBlockLayerHidden);
    case TerrainEditBlock::LayerLocked:
        return Text(EditBlockLayerLocked);
    case TerrainEditBlock::LayerSplines:
        return Text(EditBlockLayerSplines);
    case TerrainEditBlock::LayerUnsupported:
        return Text(EditBlockLayerUnsupported);
    case TerrainEditBlock::LayerRefusesBrushes:
        return Text(EditBlockLayerRefusesBrushes);
    case TerrainEditBlock::SplinesHidden:
        return Text(EditBlockSplinesHidden);
    case TerrainEditBlock::SplinesLocked:
        return Text(EditBlockSplinesLocked);
    case TerrainEditBlock::NoPaintLayer:
        return Text(EditBlockNoPaintLayer);
    case TerrainEditBlock::NoLayerInfo:
        return Text(EditBlockNoLayerInfo);
    case TerrainEditBlock::NoBrushImage:
        return Text(EditBlockNoBrushImage);
    case TerrainEditBlock::NoRampPoints:
        return Text(EditBlockNoRampPoints);
    case TerrainEditBlock::NoMirrorLine:
        return Text(EditBlockNoMirrorLine);
    case TerrainEditBlock::NoCopiedRegion:
        return Text(EditBlockNoCopiedRegion);
    case TerrainEditBlock::NoHoleMaterial:
        return Text(EditBlockNoHoleMaterial);
    case TerrainEditBlock::None:
        break;
    }

    return Text();
}

Text TerrainSplinesNoLayerText() noexcept {
    return Text(SplineNoticeNoLayer);
}

Text TerrainSplinesFailedText() noexcept {
    return Text(SplineNoticeFailed);
}

Text TerrainSplineIssueText(TerrainSplineLayerIssueKind kind, StringView layer) noexcept {
    const TextLiteral* text = &SplineNoticeUnreadable;
    switch (kind) {
    case TerrainSplineLayerIssueKind::UnknownLayer:
        text = &SplineNoticeUnknownLayer;
        break;
    case TerrainSplineLayerIssueKind::NoLayerInfo:
        text = &SplineNoticeNoLayerInfo;
        break;
    case TerrainSplineLayerIssueKind::BadTiling:
        text = &SplineNoticeBadTiling;
        break;
    case TerrainSplineLayerIssueKind::UnreadableModulation:
        break;
    }

    return text->Format({{"Layer", Text::FromValue(layer)}});
}

Text TerrainSplineMeshesFailedText() noexcept {
    return Text(SplineNoticeMeshesFailed);
}

Text TerrainSplineMeshIssueText(TerrainSplineMeshIssueKind kind) noexcept {
    switch (kind) {
    case TerrainSplineMeshIssueKind::FlatMesh:
        return Text(SplineNoticeFlatMesh);
    case TerrainSplineMeshIssueKind::BadPlacement:
        return Text(SplineNoticeBadPlacement);
    case TerrainSplineMeshIssueKind::UnreadableMesh:
        break;
    }

    return Text(SplineNoticeUnreadableMesh);
}

Text TerrainNewSizeChangedText() noexcept {
    return Text(NewNoticeFileSize);
}

Text TerrainNewFailedText() noexcept {
    return Text(NewNoticeFailed);
}

Text TerrainResizeRefusalText(TerrainResizeRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainResizeRefusal::Empty:
        return Text(ResizeNoticeEmpty);
    case TerrainResizeRefusal::InvalidSize:
        return Text(ResizeNoticeInvalid);
    case TerrainResizeRefusal::InvalidGrid:
        return Text(ResizeNoticeGrid);
    case TerrainResizeRefusal::TooLarge:
        return Text(ResizeNoticeTooLarge);
    case TerrainResizeRefusal::NothingLeft:
        return Text(ResizeNoticeNothing);
    case TerrainResizeRefusal::BrushesUpdating:
        return Text(ResizeNoticeBrushes);
    case TerrainResizeRefusal::None:
    case TerrainResizeRefusal::SameSize:
        break;
    }

    return Text();
}

Text TerrainUnassignedPatchesText(usize count) noexcept {
    return count == 1 ? Text(UnassignedPatchText)
                      : UnassignedPatchesText.Format({{"Count", static_cast<uint64>(count)}});
}

Text TerrainUnfixedPatchesText(usize count) noexcept {
    return count == 1 ? Text(UnfixedPatchText)
                      : UnfixedPatchesText.Format({{"Count", static_cast<uint64>(count)}});
}

Text TerrainFixPatchesText() noexcept {
    return Text(FixPatchesText);
}

Text TerrainFixPatchesToolTip() noexcept {
    return Text(FixPatchesTip);
}

Text TerrainResizeFailedText() noexcept {
    return Text(ResizeNoticeFailed);
}

Text TerrainNoRegionsText() noexcept {
    return Text(ResizeNoticeNoRegions);
}

StringView TerrainFileDisplayName(StringView path) noexcept {
    const auto name = Path::FileName(path);
    return name && !name.Value().IsEmpty() ? name.Value() : path;
}

Text TerrainExportingText(StringView file, usize count) noexcept {
    return count > 1 ? ExportNoticeWritingFiles.Format({{"Count", static_cast<uint64>(count)}})
                     : ExportNoticeWriting.Format({{"File", Text::FromValue(file)}});
}

Text TerrainExportedText(StringView file, usize count) noexcept {
    return count > 1 ? ExportNoticeDoneFiles.Format({{"Count", static_cast<uint64>(count)}})
                     : ExportNoticeDone.Format({{"File", Text::FromValue(file)}});
}

Text TerrainExportProblemText(TerrainExportProblem problem) noexcept {
    switch (problem) {
    case TerrainExportProblem::UnknownFormat:
        return Text(ExportNoticeFormat);
    case TerrainExportProblem::Clash:
        return Text(ExportNoticeClash);
    case TerrainExportProblem::None:
        break;
    }

    return {};
}

Text TerrainRegionExportChangedText() noexcept {
    return Text(ExportNoticeRegionChanged);
}

Text TerrainRegionMissingFileText() noexcept {
    return Text(ImportNoticeRegionMissing);
}

Text TerrainFileReasonText(StringView file, Text&& reason) noexcept {
    return ImportNoticeReason.Format({{"File", Text::FromValue(file)}, {"Reason", Move(reason)}});
}

Text TerrainExportFailedText() noexcept {
    return Text(ExportNoticeFailed);
}

Text TerrainExportLeftoverText(StringView file) noexcept {
    return ExportNoticeLeftover.Format({{"File", Text::FromValue(file)}});
}

Text TerrainImportedText(StringView file, usize count) noexcept {
    return count > 1 ? ImportNoticeDoneFiles.Format({{"Count", static_cast<uint64>(count)}})
                     : ImportNoticeDone.Format({{"File", Text::FromValue(file)}});
}

Text TerrainImportUnchangedText(usize count) noexcept {
    return Text(count > 1 ? ImportNoticeUnchangedFiles : ImportNoticeUnchanged);
}

Text TerrainTransferMissingFileText() noexcept {
    return Text(ImportNoticeMissingFile);
}

Text TerrainImportChangedText() noexcept {
    return Text(ImportNoticeChanged);
}

Text TerrainImportMismatchText(const TerrainFileSize& file, const TerrainFileSize& other) noexcept {
    return ImportNoticeMismatch.Format({{"FileWidth", file.width},
                                        {"FileHeight", file.height},
                                        {"Width", other.width},
                                        {"Height", other.height}});
}

Text TerrainNewLayerFileNoInfoText() noexcept {
    return Text(NewLayerFileNoInfo);
}

Text TerrainLayerFileNoInfoText() noexcept {
    return Text(LayerFileNoInfo);
}

Text TerrainReadingText() noexcept {
    return Text(ImportNoticeReading);
}

Text TerrainImportFailedText() noexcept {
    return Text(ImportNoticeFailed);
}

Text TerrainImportNotMergedText() noexcept {
    return Text(ImportNoticeNotMerged);
}

Text TerrainImportOutsideText() noexcept {
    return Text(ImportNoticeOutside);
}

Text TerrainImportSizeChangedText() noexcept {
    return Text(ImportNoticeFileSize);
}

Text TerrainImportSizeQuestion(const TerrainFileSize& file,
                               const TerrainFileSize& terrain) noexcept {
    return ImportSizeQuestionText.Format({{"FileWidth", file.width},
                                          {"FileHeight", file.height},
                                          {"Width", terrain.width},
                                          {"Height", terrain.height}});
}

Text TerrainToolModeName(TerrainToolMode mode) noexcept {
    switch (mode) {
    case TerrainToolMode::Manage:
        return Text(ManageModeNameText);
    case TerrainToolMode::Sculpt:
        return Text(SculptModeNameText);
    case TerrainToolMode::Paint:
        break;
    }

    return Text(PaintModeNameText);
}

Text TerrainToolModeDescription(TerrainToolMode mode) noexcept {
    switch (mode) {
    case TerrainToolMode::Manage:
        return Text(ManageModeTipText);
    case TerrainToolMode::Sculpt:
        return Text(SculptModeTipText);
    case TerrainToolMode::Paint:
        break;
    }

    return Text(PaintModeTipText);
}

Text TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainTargetLayerRefusal::None:
        break;
    case TerrainTargetLayerRefusal::EmptyName:
        return Text(LayerNameEmpty);
    case TerrainTargetLayerRefusal::ReservedName:
        return Text(LayerNameReserved);
    case TerrainTargetLayerRefusal::NameExists:
        return Text(LayerNameExists);
    case TerrainTargetLayerRefusal::ReservedLayerInfo:
        return Text(LayerInfoReserved);
    case TerrainTargetLayerRefusal::LayerInfoInUse:
        return Text(LayerInfoInUse);
    }

    return Text();
}

Text TerrainLayerFailedText() noexcept {
    return Text(LayerFailed);
}

Text TerrainLayerInfoFailedText() noexcept {
    return Text(LayerInfoFailed);
}

Text TerrainLayerInfoMismatchText() noexcept {
    return Text(LayerInfoMismatch);
}

Text TerrainNoMaterialLayersText() noexcept {
    return Text(LayerNoMaterials);
}

Text TerrainAutoFillNothingText(StringView folder) noexcept {
    return LayerAutoFillNothing.Format({{"Folder", Text::FromValue(folder)}});
}

Text TerrainAutoFillAssignedText() noexcept {
    return Text(LayerAutoFillAssigned);
}

Text TerrainLayerBusyText() noexcept {
    return Text(LayerBusy);
}

Text TerrainAutoFillPartialText() noexcept {
    return Text(LayerAutoFillPartial);
}

Text TerrainToolName(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::New:
        return Text(NewToolNameText);
    case TerrainToolKind::ImportExport:
        return Text(ImportExportToolNameText);
    case TerrainToolKind::Select:
        return Text(SelectToolNameText);
    case TerrainToolKind::Add:
        return Text(AddToolNameText);
    case TerrainToolKind::Delete:
        return Text(DeleteToolNameText);
    case TerrainToolKind::Resize:
        return Text(ResizeToolNameText);
    case TerrainToolKind::Splines:
        return Text(SplinesToolNameText);
    case TerrainToolKind::ScriptBrush:
        return Text(ScriptBrushToolNameText);
    case TerrainToolKind::Sculpt:
        return Text(SculptToolNameText);
    case TerrainToolKind::Erase:
        return Text(EraseToolNameText);
    case TerrainToolKind::Smooth:
        return Text(SmoothToolNameText);
    case TerrainToolKind::Flatten:
        return Text(FlattenToolNameText);
    case TerrainToolKind::Ramp:
        return Text(RampToolNameText);
    case TerrainToolKind::Erosion:
        return Text(ErosionToolNameText);
    case TerrainToolKind::HydroErosion:
        return Text(HydroToolNameText);
    case TerrainToolKind::Noise:
        return Text(NoiseToolNameText);
    case TerrainToolKind::Visibility:
        return Text(VisibilityToolNameText);
    case TerrainToolKind::Mirror:
        return Text(MirrorToolNameText);
    case TerrainToolKind::CopyPaste:
        return Text(CopyPasteToolNameText);
    case TerrainToolKind::Mask:
        return Text(MaskToolNameText);
    case TerrainToolKind::Paint:
        return Text(PaintToolNameText);
    case TerrainToolKind::PaintSmooth:
        return Text(SmoothToolNameText);
    case TerrainToolKind::PaintFlatten:
        return Text(FlattenToolNameText);
    case TerrainToolKind::PaintNoise:
        return Text(NoiseToolNameText);
    case TerrainToolKind::PaintMask:
        return Text(MaskToolNameText);
    }

    return Text();
}

Text TerrainToolDescription(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::New:
        return Text(NewToolTipText);
    case TerrainToolKind::ImportExport:
        return Text(ImportExportToolTipText);
    case TerrainToolKind::Select:
        return Text(SelectToolTipText);
    case TerrainToolKind::Add:
        return Text(AddToolTipText);
    case TerrainToolKind::Delete:
        return Text(DeleteToolTipText);
    case TerrainToolKind::Resize:
        return Text(ResizeToolTipText);
    case TerrainToolKind::Splines:
        return Text(SplinesToolTipText);
    case TerrainToolKind::ScriptBrush:
        return Text(ScriptBrushToolTipText);
    case TerrainToolKind::Sculpt:
        return Text(SculptToolTipText);
    case TerrainToolKind::Erase:
        return Text(EraseToolTipText);
    case TerrainToolKind::Smooth:
        return Text(SmoothToolTipText);
    case TerrainToolKind::Flatten:
        return Text(FlattenToolTipText);
    case TerrainToolKind::Ramp:
        return Text(RampToolTipText);
    case TerrainToolKind::Erosion:
        return Text(ErosionToolTipText);
    case TerrainToolKind::HydroErosion:
        return Text(HydroToolTipText);
    case TerrainToolKind::Noise:
        return Text(NoiseToolTipText);
    case TerrainToolKind::Visibility:
        return Text(VisibilityToolTipText);
    case TerrainToolKind::Mirror:
        return Text(MirrorToolTipText);
    case TerrainToolKind::CopyPaste:
        return Text(CopyPasteToolTipText);
    case TerrainToolKind::Mask:
        return Text(MaskToolTipText);
    case TerrainToolKind::Paint:
        return Text(PaintToolTipText);
    case TerrainToolKind::PaintSmooth:
        return Text(PaintSmoothToolTipText);
    case TerrainToolKind::PaintFlatten:
        return Text(PaintFlattenToolTipText);
    case TerrainToolKind::PaintNoise:
        return Text(PaintNoiseToolTipText);
    case TerrainToolKind::PaintMask:
        return Text(MaskToolTipText);
    }

    return Text();
}

} // namespace rocks
