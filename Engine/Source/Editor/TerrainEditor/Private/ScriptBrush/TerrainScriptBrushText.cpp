// 스크립트 brush의 화면 글(Docs/Design/Terrain 18.10절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainScriptBrushText.h"

#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral BrushReasonInput =
    Loc("TerrainEditor.ScriptBrush.Reason.Input", "the terrain under it could not be read");
constexpr TextLiteral BrushReasonTarget =
    Loc("TerrainEditor.ScriptBrush.Reason.Target", "its render targets could not be made");
constexpr TextLiteral BrushReasonScript =
    Loc("TerrainEditor.ScriptBrush.Reason.Script", "its script failed");
constexpr TextLiteral BrushReasonDraw =
    Loc("TerrainEditor.ScriptBrush.Reason.Draw", "drawing it failed");
constexpr TextLiteral BrushReasonValue =
    Loc("TerrainEditor.ScriptBrush.Reason.Value", "it wrote a height that is not a finite number");
constexpr TextLiteral BrushReasonStore =
    Loc("TerrainEditor.ScriptBrush.Reason.Store", "its result could not be stored");
constexpr TextLiteral BrushReasonState = Loc("TerrainEditor.ScriptBrush.Reason.State",
                                             "the script brushes of the terrain could not be read");

constexpr TextLiteral BrushStateUpdating =
    Loc("TerrainEditor.ScriptBrush.State.Updating", "Updating the terrain.");
constexpr TextLiteral BrushStateBlocked =
    Loc("TerrainEditor.ScriptBrush.State.Blocked",
        "Another brush of this edit layer failed. The last good result of the layer stays in the "
        "terrain.");
constexpr TextLiteral BrushStatePaintLayer =
    Loc("TerrainEditor.ScriptBrush.State.PaintLayer",
        "A layer in Affected Layers is not on this terrain or has no layer info. It is not "
        "painted.");
constexpr TextLiteral BrushStateFailed =
    Loc("TerrainEditor.ScriptBrush.State.Failed",
        "This brush could not be applied: {Reason}. The last good result stays in the terrain. "
        "The Output Log has the details.");

constexpr TextLiteral BrushNoticeFailed =
    Loc("TerrainEditor.ScriptBrush.Failed",
        "The script brush \"{Brush}\" could not be applied: {Reason}. Its last good result stays "
        "in the terrain.");
constexpr TextLiteral BrushNoticeFailedOne =
    Loc("TerrainEditor.ScriptBrush.FailedOne",
        "The script brushes of 1 edit layer could not be applied. Their last good result stays in "
        "the terrain. The Output Log has the details.");
constexpr TextLiteral BrushNoticeFailedMany =
    Loc("TerrainEditor.ScriptBrush.FailedMany",
        "The script brushes of {Count} edit layers could not be applied. Their last good results "
        "stay in the terrain. The Output Log has the details.");
constexpr TextLiteral BrushNoticeUnread =
    Loc("TerrainEditor.ScriptBrush.Unread",
        "The script brushes of this terrain could not be read. Their last good results stay in the "
        "terrain. The Output Log has the details.");
constexpr TextLiteral BrushNoticeUpdating =
    Loc("TerrainEditor.ScriptBrush.Updating", "Updating script brushes...");
constexpr TextLiteral BrushNoticeUnassignedOne =
    Loc("TerrainEditor.ScriptBrush.UnassignedOne",
        "1 script brush is not assigned to an edit layer. It does not change the terrain.");
constexpr TextLiteral BrushNoticeUnassignedMany =
    Loc("TerrainEditor.ScriptBrush.UnassignedMany",
        "{Count} script brushes are not assigned to an edit layer. They do not change the "
        "terrain.");

constexpr TextLiteral BrushLayerRefused =
    Loc("TerrainEditor.ScriptBrush.LayerRefused",
        "This layer's type ({Type}) doesn't support script brushes.");
constexpr TextLiteral BrushLayerLocked =
    Loc("TerrainEditor.ScriptBrush.LayerLocked",
        "This layer is locked. Unlock it to add, move or remove its script brushes.");
constexpr TextLiteral BrushNothing =
    Loc("TerrainEditor.ScriptBrush.Nothing",
        "{Brush} changes neither the height, the paint layers nor the visibility, so it was not "
        "placed. Choose what it changes in its ReceivePlaced function.");
constexpr TextLiteral BrushNotCopied =
    Loc("TerrainEditor.ScriptBrush.NotCopied",
        "This brush cannot be duplicated. It belongs to a prefab instance or is not saved with "
        "the level.");
constexpr TextLiteral BrushFailedChange =
    Loc("TerrainEditor.ScriptBrush.FailedChange",
        "The script brush could not be changed. The Output Log has the details.");
constexpr TextLiteral BrushBusy =
    Loc("TerrainEditor.ScriptBrush.Busy",
        "The script brushes cannot be changed until the current edit is finished.");

} // namespace

Text TerrainScriptBrushReasonText(TerrainBrushFailureReason reason) noexcept {
    switch (reason) {
    case TerrainBrushFailureReason::Input:
        return Text(BrushReasonInput);
    case TerrainBrushFailureReason::Target:
        return Text(BrushReasonTarget);
    case TerrainBrushFailureReason::Script:
        return Text(BrushReasonScript);
    case TerrainBrushFailureReason::Draw:
        return Text(BrushReasonDraw);
    case TerrainBrushFailureReason::Value:
        return Text(BrushReasonValue);
    case TerrainBrushFailureReason::Store:
        return Text(BrushReasonStore);
    case TerrainBrushFailureReason::State:
        break;
    }

    return Text(BrushReasonState);
}

Text TerrainScriptBrushStateText(TerrainScriptBrushState state,
                                 TerrainBrushFailureReason reason) noexcept {
    switch (state) {
    case TerrainScriptBrushState::Updating:
        return Text(BrushStateUpdating);
    case TerrainScriptBrushState::Blocked:
        return Text(BrushStateBlocked);
    case TerrainScriptBrushState::PaintLayerMissing:
        return Text(BrushStatePaintLayer);
    case TerrainScriptBrushState::Failed:
        return Text::Format(Text(BrushStateFailed),
                            {{"Reason", TerrainScriptBrushReasonText(reason)}});
    case TerrainScriptBrushState::None:
        break;
    }

    return Text();
}

Text TerrainScriptBrushFailedText(StringView brush, TerrainBrushFailureReason reason) noexcept {
    return Text::Format(
        Text(BrushNoticeFailed),
        {{"Brush", Text::FromValue(brush)}, {"Reason", TerrainScriptBrushReasonText(reason)}});
}

Text TerrainScriptBrushesFailedText(usize count) noexcept {
    return count == 1 ? Text(BrushNoticeFailedOne)
                      : BrushNoticeFailedMany.Format({{"Count", static_cast<uint64>(count)}});
}

Text TerrainScriptBrushesUnreadText() noexcept {
    return Text(BrushNoticeUnread);
}

Text TerrainScriptBrushesUpdatingText() noexcept {
    return Text(BrushNoticeUpdating);
}

Text TerrainUnassignedScriptBrushesText(usize count) noexcept {
    return count == 1 ? Text(BrushNoticeUnassignedOne)
                      : BrushNoticeUnassignedMany.Format({{"Count", static_cast<uint64>(count)}});
}

Text TerrainScriptBrushLayerRefusedText(const Text& kind) noexcept {
    return Text::Format(Text(BrushLayerRefused), {{"Type", kind.Clone()}});
}

Text TerrainScriptBrushLayerLockedText() noexcept {
    return Text(BrushLayerLocked);
}

Text TerrainScriptBrushNothingText(StringView brush) noexcept {
    return BrushNothing.Format({{"Brush", Text::FromValue(brush)}});
}

Text TerrainScriptBrushNotCopiedText() noexcept {
    return Text(BrushNotCopied);
}

Text TerrainScriptBrushFailedChangeText() noexcept {
    return Text(BrushFailedChange);
}

Text TerrainScriptBrushBusyText() noexcept {
    return Text(BrushBusy);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
