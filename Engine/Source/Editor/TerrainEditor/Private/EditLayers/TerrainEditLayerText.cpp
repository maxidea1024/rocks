// edit layer 목록의 글(Docs/Design/Terrain 5.5절 테이블, 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerEntry.h"
#include "TerrainEditLayerList.h"
#include "TerrainEditLayerText.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

constexpr usize EditLayerNamesBytes = 256;

constexpr TextLiteral EditLayerCreateText =
    Loc("TerrainEditor.EditLayers.Create.ToolTip", "Creates a new edit layer");
constexpr TextLiteral EditLayerDeleteText =
    Loc("TerrainEditor.EditLayers.Delete.ToolTip", "Delete the edit layer");
constexpr TextLiteral EditLayerRenameText =
    Loc("TerrainEditor.EditLayers.Rename.ToolTip", "Rename the edit layer");
constexpr TextLiteral EditLayerShowText =
    Loc("TerrainEditor.EditLayers.Show.ToolTip", "Toggle the visibility of the edit layer");
constexpr TextLiteral EditLayerAlphaText =
    Loc("TerrainEditor.EditLayers.Alpha.ToolTip", "Set the edit layer's alpha");
constexpr TextLiteral EditLayerCollapseText =
    Loc("TerrainEditor.EditLayers.Collapse.ToolTip",
        "Collapse layer ''{Layer}'' onto layer ''{Base}''");
constexpr TextLiteral EditLayerCollapseAllText = Loc(
    "TerrainEditor.EditLayers.CollapseAll.ToolTip",
    "Collapse all layers into ''{Base}'', preserving data while removing all script brushes and "
    "hidden edit layer data.");
constexpr TextLiteral EditLayerClearHeightsText =
    Loc("TerrainEditor.EditLayers.ClearHeights.ToolTip",
        "Clears all sculpting heightmap data for this edit layer.");
constexpr TextLiteral EditLayerClearHolesText =
    Loc("TerrainEditor.EditLayers.ClearHoles.ToolTip",
        "Removes all holes painted in visibility for this edit layer.");
constexpr TextLiteral EditLayerClearWeightsText =
    Loc("TerrainEditor.EditLayers.ClearWeights.ToolTip",
        "Clears all target layer weightmap data for this edit layer.");

constexpr TextLiteral EditLayerMaxText =
    Loc("TerrainEditor.EditLayers.MaxReached",
        "Currently disabled as the max number of layers has been reached. This can be adjusted in "
        "the terrain settings : maxNumberOfLayers");
constexpr TextLiteral EditLayerOtherKindText =
    Loc("TerrainEditor.EditLayers.OtherKind",
        "The edit layer ''{Layer}'' is of type {Type}, but this tool needs one of type {Wanted}. "
        "Rename or delete it, then try again.");
constexpr TextLiteral EditLayerKindOneText =
    Loc("TerrainEditor.EditLayers.KindExists",
        "Cannot create layer of type {Type} : {Count} layer of this type already exists and only 1 "
        "is allowed");
constexpr TextLiteral EditLayerKindManyText =
    Loc("TerrainEditor.EditLayers.KindsExist",
        "Cannot create layer of type {Type} : {Count} layers of this type already exist and only 1 "
        "is allowed");
constexpr TextLiteral EditLayerLastText =
    Loc("TerrainEditor.EditLayers.LastLayer", "The last layer cannot be deleted");
constexpr TextLiteral EditLayerDeleteLockedText =
    Loc("TerrainEditor.EditLayers.DeleteLocked", "Cannot delete a locked edit layer");
constexpr TextLiteral EditLayerReorderLockedText =
    Loc("TerrainEditor.EditLayers.ReorderLocked", "Cannot reorder a locked edit layer");
constexpr TextLiteral EditLayerRenameLockedText =
    Loc("TerrainEditor.EditLayers.RenameLocked", "Cannot rename a locked edit layer");
constexpr TextLiteral EditLayerNameExistsText =
    Loc("TerrainEditor.EditLayers.NameExists", "This edit layer name already exists");
constexpr TextLiteral EditLayerShowLockedText = Loc(
    "TerrainEditor.EditLayers.ShowLocked", "Cannot change the visibility of a locked edit layer");
constexpr TextLiteral EditLayerAlphaTypeText =
    Loc("TerrainEditor.EditLayers.AlphaUnsupported",
        "Cannot change alpha : the type of layer {Layer} ({Type}) doesn't support alpha");
constexpr TextLiteral EditLayerAlphaLockedText =
    Loc("TerrainEditor.EditLayers.AlphaLocked", "Cannot change the alpha of a locked edit layer");
constexpr TextLiteral EditLayerNotEnoughText =
    Loc("TerrainEditor.EditLayers.NotEnough", "Not enough layers to do collapse");
constexpr TextLiteral EditLayerFirstText =
    Loc("TerrainEditor.EditLayers.FirstLayer", "Cannot collapse the first layer");
constexpr TextLiteral EditLayerCollapseToText =
    Loc("TerrainEditor.EditLayers.CannotCollapseTo",
        "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. The type of layer ''{Layer}'' "
        "({Type}) "
        "doesn't support collapsing to another one");
constexpr TextLiteral EditLayerCollapseAwayText =
    Loc("TerrainEditor.EditLayers.CannotBeCollapsedAway",
        "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. The type of layer ''{Base}'' "
        "({Type}) "
        "doesn't support being collapsed away");
constexpr TextLiteral EditLayerTopLockedText = Loc(
    "TerrainEditor.EditLayers.TopLocked",
    "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. Layer ''{Layer}'' will be deleted in "
    "the operation but it is currently locked");
constexpr TextLiteral EditLayerBottomLockedText =
    Loc("TerrainEditor.EditLayers.BottomLocked",
        "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. Destination layer ''{Base}'' is "
        "currently locked");
constexpr TextLiteral EditLayerTopBrushesText =
    Loc("TerrainEditor.EditLayers.TopHasBrushes",
        "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. Layer ''{Layer}'' contains "
        "script brushes");
constexpr TextLiteral EditLayerBottomBrushesText =
    Loc("TerrainEditor.EditLayers.BottomHasBrushes",
        "Cannot collapse layer ''{Layer}'' onto layer ''{Base}''. Layer ''{Base}'' contains script "
        "brushes");
constexpr TextLiteral EditLayerBrushesUpdatingText =
    Loc("TerrainEditor.EditLayers.BrushesUpdating",
        "Cannot collapse all layers. The script brushes have not finished updating. Wait for them, "
        "or hide or remove the ones that fail.");
constexpr TextLiteral EditLayerAllAwayText =
    Loc("TerrainEditor.EditLayers.AllCannotBeCollapsedAway",
        "Cannot collapse all layers onto layer ''{Base}''. The type of layer ''{Type}'' doesn't "
        "support being collapsed away");
constexpr TextLiteral EditLayerOneLockedText =
    Loc("TerrainEditor.EditLayers.OneLocked",
        "Cannot collapse all layers. ''{Layers}'' is included in the collapse but is locked.");
constexpr TextLiteral EditLayerManyLockedText =
    Loc("TerrainEditor.EditLayers.ManyLocked",
        "Cannot collapse all layers. ''{Layers}'' are included in the collapse but are locked.");

constexpr TextLiteral EditLayerNameEmpty =
    Loc("TerrainEditor.EditLayers.NameEmpty", "Edit layer name cannot be empty");
constexpr TextLiteral EditLayerNameInvalid =
    Loc("TerrainEditor.EditLayers.NameInvalid", "This edit layer name cannot be used");
constexpr TextLiteral EditLayerFailed =
    Loc("TerrainEditor.EditLayers.Failed",
        "The edit layers could not be changed. The Output Log has the details.");
constexpr TextLiteral EditLayerSplinesFailed =
    Loc("TerrainEditor.EditLayers.SplinesFailed",
        "The layers were not collapsed because the splines could not be applied to the terrain "
        "first. The Output Log has the details.");
constexpr TextLiteral EditLayerBusy =
    Loc("TerrainEditor.EditLayers.Busy",
        "Another edit is still in progress. Finish it before changing the edit layers.");

Text EditLayerName(const TerrainEditLayerEntry* entry) noexcept {
    return Text::FromValue(entry != nullptr ? entry->nameText.View() : StringView());
}

Text EditLayerKind(const TerrainEditLayerEntry* entry) noexcept {
    return entry != nullptr ? entry->kindName.Clone() : Text();
}

// 잠긴 layer의 이름들을 넣은 까닭이다. 아래 layer부터다.
Text EditLayersLockedText(const TerrainEditLayerList& list) noexcept {
    StringBuilder<EditLayerNamesBytes> names(TerrainAllocator());
    usize count = 0;
    const Span<const TerrainEditLayerEntry> entries = list.Entries();
    for (usize index = entries.Size(); index > 0; --index) {
        const TerrainEditLayerEntry& entry = entries[index - 1];
        if (entry.isLocked) {
            names.Append(names.View().IsEmpty() ? StringView() : StringView(", "));
            names.Append(entry.nameText.View());
            ++count;
        }
    }

    return (count == 1 ? EditLayerOneLockedText : EditLayerManyLockedText)
        .Format({{"Layers", Text::FromValue(names.View())}});
}

Text EditLayerLockedText(TerrainEditLayerAction action, const TerrainEditLayerList& list) noexcept {
    switch (action) {
    case TerrainEditLayerAction::Delete:
        return Text(EditLayerDeleteLockedText);
    case TerrainEditLayerAction::Rename:
        return Text(EditLayerRenameLockedText);
    case TerrainEditLayerAction::Show:
        return Text(EditLayerShowLockedText);
    case TerrainEditLayerAction::Alpha:
        return Text(EditLayerAlphaLockedText);
    case TerrainEditLayerAction::Reorder:
        return Text(EditLayerReorderLockedText);
    case TerrainEditLayerAction::CollapseAll:
        return EditLayersLockedText(list);
    case TerrainEditLayerAction::Create:
    case TerrainEditLayerAction::Collapse:
    case TerrainEditLayerAction::Clear:
        break;
    }

    return Text(EditLayerFailed);
}

} // namespace

Text TerrainEditLayerActionText(TerrainEditLayerAction action, TerrainToolTargetType type,
                                const TerrainEditLayerEntry* layer,
                                const TerrainEditLayerEntry* below) noexcept {
    switch (action) {
    case TerrainEditLayerAction::Create:
        return Text(EditLayerCreateText);
    case TerrainEditLayerAction::Delete:
        return Text(EditLayerDeleteText);
    case TerrainEditLayerAction::Rename:
        return Text(EditLayerRenameText);
    case TerrainEditLayerAction::Show:
        return Text(EditLayerShowText);
    case TerrainEditLayerAction::Alpha:
        return Text(EditLayerAlphaText);
    case TerrainEditLayerAction::Collapse:
        return EditLayerCollapseText.Format(
            {{"Layer", EditLayerName(layer)}, {"Base", EditLayerName(below)}});
    case TerrainEditLayerAction::CollapseAll:
        return EditLayerCollapseAllText.Format({{"Base", EditLayerName(below)}});
    case TerrainEditLayerAction::Clear:
        switch (type) {
        case TerrainToolTargetType::Heightmap:
            return Text(EditLayerClearHeightsText);
        case TerrainToolTargetType::Weightmap:
            return Text(EditLayerClearWeightsText);
        case TerrainToolTargetType::Visibility:
            return Text(EditLayerClearHolesText);
        }

        break;
    case TerrainEditLayerAction::Reorder:
        break;
    }

    return Text();
}

Text TerrainEditLayerRefusalText(TerrainEditLayerAction action, TerrainEditLayerRefusal refusal,
                                 const TerrainEditLayerList& list,
                                 const TerrainEditLayerEntry* layer) noexcept {
    const TerrainEditLayerEntry* below =
        layer != nullptr ? list.Below(layer->layer) : list.Bottom();
    // 글이 쓰지 않는 인자는 넣지 않는다(Text::Format의 계약).
    const auto collapse = [&](const TextLiteral& text) noexcept {
        return text.Format({{"Layer", EditLayerName(layer)}, {"Base", EditLayerName(below)}});
    };
    const auto collapseOf = [&](const TextLiteral& text,
                                const TerrainEditLayerEntry* kind) noexcept {
        return text.Format({{"Layer", EditLayerName(layer)},
                            {"Base", EditLayerName(below)},
                            {"Type", EditLayerKind(kind)}});
    };
    switch (refusal) {
    case TerrainEditLayerRefusal::None:
        return Text();
    case TerrainEditLayerRefusal::MaxLayersReached:
        return Text(EditLayerMaxText);
    case TerrainEditLayerRefusal::LastLayer:
        return Text(EditLayerLastText);
    case TerrainEditLayerRefusal::Locked:
        return EditLayerLockedText(action, list);
    case TerrainEditLayerRefusal::NameExists:
        return Text(EditLayerNameExistsText);
    case TerrainEditLayerRefusal::AlphaUnsupported:
        return EditLayerAlphaTypeText.Format(
            {{"Layer", EditLayerName(layer)}, {"Type", EditLayerKind(layer)}});
    case TerrainEditLayerRefusal::NotEnoughLayers:
        return Text(EditLayerNotEnoughText);
    case TerrainEditLayerRefusal::FirstLayer:
        return Text(EditLayerFirstText);
    case TerrainEditLayerRefusal::CannotCollapseTo:
        return collapseOf(EditLayerCollapseToText, layer);
    case TerrainEditLayerRefusal::CannotBeCollapsedAway:
        if (action == TerrainEditLayerAction::CollapseAll) {
            return EditLayerAllAwayText.Format(
                {{"Base", EditLayerName(below)}, {"Type", EditLayerKind(below)}});
        }

        return collapseOf(EditLayerCollapseAwayText, below);
    case TerrainEditLayerRefusal::TopLocked:
        return collapse(EditLayerTopLockedText);
    case TerrainEditLayerRefusal::BottomLocked:
        return collapse(EditLayerBottomLockedText);
    case TerrainEditLayerRefusal::TopHasBrushes:
        return collapse(EditLayerTopBrushesText);
    case TerrainEditLayerRefusal::BottomHasBrushes:
        return collapse(EditLayerBottomBrushesText);
    case TerrainEditLayerRefusal::BrushesUpdating:
        return Text(EditLayerBrushesUpdatingText);
    case TerrainEditLayerRefusal::SingleLayerKindExists:
    case TerrainEditLayerRefusal::Hidden:
    case TerrainEditLayerRefusal::ReservedForSplines:
    case TerrainEditLayerRefusal::EditingUnsupported:
    case TerrainEditLayerRefusal::NoLayerInfo:
        break;
    }

    return Text(EditLayerFailed);
}

Text TerrainEditLayerKindExistsText(Text&& kind, usize count) noexcept {
    return (count == 1 ? EditLayerKindOneText : EditLayerKindManyText)
        .Format({{"Type", kind}, {"Count", static_cast<uint64>(count)}});
}

Text TerrainEditLayerOtherKindText(const TerrainEditLayerEntry& layer,
                                   const Text& wanted) noexcept {
    return EditLayerOtherKindText.Format({{"Layer", Text::FromValue(layer.nameText.View())},
                                          {"Type", layer.kindName},
                                          {"Wanted", wanted}});
}

Text TerrainEditLayerNameEmptyText() noexcept {
    return Text(EditLayerNameEmpty);
}

Text TerrainEditLayerNameInvalidText() noexcept {
    return Text(EditLayerNameInvalid);
}

Text TerrainEditLayerFailedText() noexcept {
    return Text(EditLayerFailed);
}

Text TerrainEditLayerSplinesFailedText() noexcept {
    return Text(EditLayerSplinesFailed);
}

Text TerrainEditLayerBusyText() noexcept {
    return Text(EditLayerBusy);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
