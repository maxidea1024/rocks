#include "FoliageSpawnText.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnReport.h"

#include <Core/Error.h>
#include <FoliageTools/Spawn/FoliageSpawnProgress.h>
#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral SpawnTitleText = Loc("Foliage.Spawn.Title", "Simulating Procedural Foliage");
constexpr TextLiteral SpawnPreparingText =
    Loc("Foliage.Spawn.Preparing", "Loading the foliage types");
constexpr TextLiteral SpawnSimulatingText =
    Loc("Foliage.Spawn.Simulating", "Growing tiles: {Done, number} of {Total, number}");
constexpr TextLiteral SpawnWaitingText =
    Loc("Foliage.Spawn.Waiting", "Waiting for the level to load");
constexpr TextLiteral SpawnPlacingText =
    Loc("Foliage.Spawn.Placing", "Finding ground: {Done, number} of {Total, number} plants");
constexpr TextLiteral SpawnPlantingText = Loc("Foliage.Spawn.Planting", "Planting");
constexpr TextLiteral SpawnQuestionText =
    Loc("Foliage.Spawn.Question",
        "This changes {Count, number} foliage instances, which is too many to undo. Do you want to "
        "continue?");
constexpr TextLiteral SpawnPlantedText = Loc(
    "Foliage.Spawn.Planted",
    "Planted {Added, number}, removed {Removed, number} and kept {Kept, number} foliage instances");
constexpr TextLiteral SpawnUnchangedText =
    Loc("Foliage.Spawn.Unchanged",
        "The procedural foliage is already up to date with {Kept, number} foliage instances");
constexpr TextLiteral SpawnNothingText =
    Loc("Foliage.Spawn.Nothing",
        "Unable to spawn instances. Ensure a large enough surface exists within the volume.");
constexpr TextLiteral SpawnClearedText =
    Loc("Foliage.Spawn.Cleared",
        "{Count, plural, one {Removed # foliage instance} other {Removed # foliage instances}}");
constexpr TextLiteral SpawnCancelledText =
    Loc("Foliage.Spawn.Cancelled",
        "The procedural foliage simulation was canceled. The level was not changed.");
constexpr TextLiteral SpawnTooLargeTypeText =
    Loc("Foliage.Spawn.TooLargeType",
        "The forest has too many plants. Reduce the density of {Asset} or the size of the volume.");
constexpr TextLiteral SpawnTooLargeText =
    Loc("Foliage.Spawn.TooLarge",
        "The forest has too many plants. Reduce the density of the foliage types or the size of "
        "the volume.");
constexpr TextLiteral SpawnBrokenAssetText =
    Loc("Foliage.Spawn.BrokenAsset",
        "No foliage was planted because {Asset} cannot be used. The output log has the details.");
constexpr TextLiteral SpawnFailedText =
    Loc("Foliage.Spawn.Failed",
        "The procedural foliage could not be changed. The output log has the details.");
constexpr TextLiteral SpawnTwinsText =
    Loc("Foliage.Spawn.Twins",
        "{Count, plural, one {# plant was skipped because another volume already has it} other {# "
        "plants were skipped because another volume already has them}}");
constexpr TextLiteral SpawnRefusedText =
    Loc("Foliage.Spawn.Refused",
        "{Count, plural, one {# foliage instance is in a read-only level and was not changed} "
        "other {# foliage instances are in a read-only level and were not changed}}");
constexpr TextLiteral SpawnTwoDetailsText = Loc("Foliage.Spawn.TwoDetails", "{First}. {Second}.");
constexpr TextLiteral BlockNoVolumeText =
    Loc("Foliage.Volume.NoVolume", "Select a procedural foliage volume");
constexpr TextLiteral BlockLevelLockedText =
    Loc("Foliage.Volume.LevelLocked",
        "Foliage cannot be changed while the level is read only or a Tryout is running");
constexpr TextLiteral BlockRunningText =
    Loc("Foliage.Volume.Running", "Procedural foliage is already being simulated");
constexpr TextLiteral BlockEditOpenText =
    Loc("Foliage.Volume.EditOpen", "Finish the current edit first");
constexpr TextLiteral BlockNoSpawnerText =
    Loc("Foliage.Volume.NoSpawner", "The volume has no foliage spawner");
constexpr TextLiteral BlockNoTypesText =
    Loc("Foliage.Volume.NoTypes", "The foliage spawner has no foliage types");
constexpr TextLiteral BlockNoSpaceText =
    Loc("Foliage.Volume.NoSpace", "The volume has no space inside");
constexpr TextLiteral BlockNoPlantsText =
    Loc("Foliage.Volume.NoPlants", "The volume has not planted any foliage");

Text CountText(const TextLiteral& text, usize count) noexcept {
    return Text::Format(text, {{"Count", static_cast<int64>(count)}});
}

Text StepText(const TextLiteral& text, const FoliageSpawnProgress& progress) noexcept {
    return Text::Format(text, {{"Done", static_cast<int64>(progress.done)},
                               {"Total", static_cast<int64>(progress.total)}});
}

} // namespace

Text FoliageSpawnTitleText() noexcept {
    return Text(SpawnTitleText);
}

Text FoliageSpawnStageText(const FoliageSpawnProgress& progress) noexcept {
    switch (progress.stage) {
    case FoliageSpawnStage::Preparing:
        return Text(SpawnPreparingText);
    case FoliageSpawnStage::Simulating:
        return StepText(SpawnSimulatingText, progress);
    case FoliageSpawnStage::WaitingForGround:
        return Text(SpawnWaitingText);
    case FoliageSpawnStage::Placing:
        return StepText(SpawnPlacingText, progress);
    case FoliageSpawnStage::Ready:
        return Text(SpawnPlantingText);
    case FoliageSpawnStage::Stopped:
        break;
    }

    return Text();
}

Text FoliageSpawnQuestionText(usize count) noexcept {
    return CountText(SpawnQuestionText, count);
}

Text FoliageSpawnEndText(const FoliageSpawnReport& report, StringView asset) noexcept {
    if (report.error == ErrorCode::Cancelled) {
        return Text(SpawnCancelledText);
    }

    if (report.error != ErrorCode::None) {
        const bool isTooLarge = report.error == ErrorCode::CapacityExceeded;
        if (asset.IsEmpty()) {
            return Text(isTooLarge ? SpawnTooLargeText : SpawnFailedText);
        }

        return Text::Format(isTooLarge ? SpawnTooLargeTypeText : SpawnBrokenAssetText,
                            {{"Asset", Text::FromValue(asset)}});
    }

    if (report.isClear) {
        return CountText(SpawnClearedText, report.removed);
    }

    if (report.HasNothing()) {
        return Text(SpawnNothingText);
    }

    if (report.added + report.removed == 0 && report.kept > 0) {
        return Text::Format(SpawnUnchangedText, {{"Kept", static_cast<int64>(report.kept)}});
    }

    return Text::Format(SpawnPlantedText, {{"Added", static_cast<int64>(report.added)},
                                           {"Removed", static_cast<int64>(report.removed)},
                                           {"Kept", static_cast<int64>(report.kept)}});
}

Text FoliageSpawnEndDetail(const FoliageSpawnReport& report) noexcept {
    if (report.HasNothing() && report.removed > 0) {
        return CountText(SpawnClearedText, report.removed);
    }

    if (report.error != ErrorCode::None || report.twins + report.refused == 0) {
        return Text();
    }

    if (report.refused == 0) {
        return CountText(SpawnTwinsText, report.twins);
    }

    if (report.twins == 0) {
        return CountText(SpawnRefusedText, report.refused);
    }

    return Text::Format(SpawnTwoDetailsText,
                        {{"First", CountText(SpawnTwinsText, report.twins)},
                         {"Second", CountText(SpawnRefusedText, report.refused)}});
}

Text FoliageVolumeBlockText(FoliageVolumeBlock block) noexcept {
    switch (block) {
    case FoliageVolumeBlock::None:
        break;
    case FoliageVolumeBlock::NoVolume:
        return Text(BlockNoVolumeText);
    case FoliageVolumeBlock::LevelLocked:
        return Text(BlockLevelLockedText);
    case FoliageVolumeBlock::Running:
        return Text(BlockRunningText);
    case FoliageVolumeBlock::EditOpen:
        return Text(BlockEditOpenText);
    case FoliageVolumeBlock::NoSpawner:
        return Text(BlockNoSpawnerText);
    case FoliageVolumeBlock::NoTypes:
        return Text(BlockNoTypesText);
    case FoliageVolumeBlock::NoSpace:
        return Text(BlockNoSpaceText);
    case FoliageVolumeBlock::NoPlants:
        return Text(BlockNoPlantsText);
    }

    return Text();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
