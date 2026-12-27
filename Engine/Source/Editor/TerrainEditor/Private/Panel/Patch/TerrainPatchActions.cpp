// 텍스처 패치의 Inspector 단추가 하는 일(Docs/Design/Terrain 15.11절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchActions.h"

#include "../../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Localization/Loc.h>
#include <TerrainTools/Patch/TerrainTexturePatchOps.h>
#include <World/World.h>

namespace rocks {

namespace {

// 단추 하나의 글과 하는 일이다.
struct PatchActionRow {
    // undo 메뉴에 보이는 이름이다.
    StringView title;
    TextLiteral name;
    TextLiteral toolTip;
};

// TerrainPatchAction의 차례다.
constexpr PatchActionRow PatchActionRows[] = {
    {"Reinitialize Height",
     Loc("TerrainEditor.PatchDetails.ReinitializeHeight", "Reinitialize Height"),
     Loc("TerrainEditor.PatchDetails.ReinitializeHeightTip",
         "Store the current height of the terrain below the patch in the patch. The source mode "
         "becomes Internal.")},
    {"Reinitialize Weights",
     Loc("TerrainEditor.PatchDetails.ReinitializeWeights", "Reinitialize Weights"),
     Loc("TerrainEditor.PatchDetails.ReinitializeWeightsTip",
         "Store the current weights of every paint layer of the terrain in weight patches.")},
    {"Snap To Terrain", Loc("TerrainEditor.PatchDetails.SnapToTerrain", "Snap To Terrain"),
     Loc("TerrainEditor.PatchDetails.SnapToTerrainTip",
         "Align the location, rotation and size of the patch with the vertices of the terrain.")}};

// TerrainTexturePatchRefusal의 차례다. None은 쓰지 않는다.
constexpr TextLiteral PatchRefusalTexts[] = {
    Loc("TerrainEditor.PatchDetails.RefusedNone", "Nothing to do."),
    Loc("TerrainEditor.PatchDetails.RefusedDisabled", "The patch is disabled."),
    Loc("TerrainEditor.PatchDetails.RefusedNotBound",
        "The patch is not assigned to a terrain and a patch edit layer."),
    Loc("TerrainEditor.PatchDetails.RefusedTextureAsset",
        "The heights come from a texture asset. Change the source mode first."),
    Loc("TerrainEditor.PatchDetails.RefusedZeroSize",
        "The size or scale of the patch or its terrain is zero."),
    Loc("TerrainEditor.PatchDetails.RefusedNothingToStore",
        "The terrain has no paint layer whose weight patch uses internal data.")};
static_assert(sizeof(PatchRefusalTexts) / sizeof(PatchRefusalTexts[0]) ==
              static_cast<usize>(TerrainTexturePatchRefusal::NothingToStore) + 1);

constexpr TextLiteral PatchRefusedOneText =
    Loc("TerrainEditor.PatchDetails.RefusedOne", "{Action} did not change the patch. {Reason}");
constexpr TextLiteral PatchRefusedManyText =
    Loc("TerrainEditor.PatchDetails.RefusedMany",
        "{Action} did not change {Refused} of {Total} patches. {Reason}");
constexpr TextLiteral PatchFailedText =
    Loc("TerrainEditor.PatchDetails.Failed", "{Action} failed. The patches were not changed.");
constexpr TextLiteral PatchPartlyChangedText =
    Loc("TerrainEditor.PatchDetails.PartlyChanged",
        "{Action} failed and could not be undone. Some patches may have changed.");

const PatchActionRow& PatchRowOf(TerrainPatchAction action) noexcept {
    return PatchActionRows[static_cast<usize>(action)];
}

Result<TerrainTexturePatchRefusal> RunPatchActionOn(World& world,
                                                    TerrainPaintLayerSource& paintLayers,
                                                    TerrainPatchAction action,
                                                    ObjectHandle patch) noexcept {
    switch (action) {
    case TerrainPatchAction::ReinitializeHeight:
        return TerrainTexturePatchOps::ReinitializeHeight(world, patch, paintLayers);
    case TerrainPatchAction::ReinitializeWeights:
        return TerrainTexturePatchOps::ReinitializeWeights(world, patch, paintLayers);
    case TerrainPatchAction::SnapToTerrain:
        break;
    }

    return TerrainTexturePatchOps::SnapToTerrain(world, patch);
}

} // namespace

TerrainPatchActionOutcome RunTerrainPatchAction(World& world, editor::TransactionHistory& history,
                                                TerrainPaintLayerSource& paintLayers,
                                                TerrainPatchAction action,
                                                Span<const ObjectHandle> patches) noexcept {
    TerrainPatchActionOutcome outcome;
    editor::TransactionScope scope(history, PatchRowOf(action).title);
    if (!scope.IsOpen()) {
        // 까닭은 범위가 남겼다.
        outcome.failure = ErrorCode::Busy;
        return outcome;
    }

    for (const ObjectHandle patch : patches) {
        const auto done = RunPatchActionOn(world, paintLayers, action, patch);
        if (!done) {
            // 조작이 까닭을 남겼다. 일부만 바뀌었을 수 있다.
            outcome = {.failure = done.Error()};
            if (auto cancelled = scope.Cancel(); !cancelled) {
                outcome.isPartlyChanged = true;
                Log::Error(LogTerrainEditor,
                           "The failed change of the terrain patches could not be taken back: "
                           "{Error}",
                           ErrorCodeName(cancelled.Error()));
            }

            return outcome;
        }

        if (done.Value() == TerrainTexturePatchRefusal::None) {
            ++outcome.applied;
            continue;
        }

        outcome.firstRefusal = outcome.refused == 0 ? done.Value() : outcome.firstRefusal;
        ++outcome.refused;
    }

    return outcome;
}

Text TerrainPatchActionName(TerrainPatchAction action) noexcept {
    return Text(PatchRowOf(action).name);
}

Text TerrainPatchActionToolTip(TerrainPatchAction action) noexcept {
    return Text(PatchRowOf(action).toolTip);
}

Text TerrainPatchActionMessage(TerrainPatchAction action,
                               const TerrainPatchActionOutcome& outcome) noexcept {
    if (outcome.failure != ErrorCode::None) {
        const TextLiteral& failed =
            outcome.isPartlyChanged ? PatchPartlyChangedText : PatchFailedText;
        return failed.Format({{"Action", TerrainPatchActionName(action)}});
    }

    if (outcome.refused == 0) {
        return Text();
    }

    const uint32 total = outcome.applied + outcome.refused;
    Text reason(PatchRefusalTexts[static_cast<usize>(outcome.firstRefusal)]);
    return total == 1 ? PatchRefusedOneText.Format(
                            {{"Action", TerrainPatchActionName(action)}, {"Reason", Move(reason)}})
                      : PatchRefusedManyText.Format({{"Action", TerrainPatchActionName(action)},
                                                     {"Refused", outcome.refused},
                                                     {"Total", total},
                                                     {"Reason", Move(reason)}});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
