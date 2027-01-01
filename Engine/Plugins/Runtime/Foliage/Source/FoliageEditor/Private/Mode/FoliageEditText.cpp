#include "FoliageEditText.h"

#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral NoTypesText =
    Loc("Foliage.Notice.NoTypes", "Choose the foliage types to use");
constexpr TextLiteral TypesNotReadyText =
    Loc("Foliage.Notice.TypesNotReady",
        "Nothing was placed because the foliage types are still loading. Try again in a moment.");
constexpr TextLiteral TypesBrokenText = Loc(
    "Foliage.Notice.TypesBroken",
    "The chosen foliage types cannot be used. Check that each one has a mesh. The output log has "
    "the details.");
constexpr TextLiteral BrushTooLargeText =
    Loc("Foliage.Notice.BrushTooLarge",
        "The brush is too large for this density, so only part of it was painted");
constexpr TextLiteral ReadOnlyLevelText =
    Loc("Foliage.Notice.ReadOnlyLevel",
        "The level is read only, so {Count} foliage instances were not changed");
constexpr TextLiteral LevelLockedText =
    Loc("Foliage.Notice.LevelLocked", "The level is read only, so its foliage cannot be changed");
constexpr TextLiteral MeshNotReadyText =
    Loc("Foliage.Notice.MeshNotReady",
        "Some foliage was not placed because a mesh is still loading. Try again in a moment.");
constexpr TextLiteral NoCollisionText =
    Loc("Foliage.Notice.NoCollision",
        "Foliage cannot be placed on this mesh because it has no collision");
constexpr TextLiteral NothingToFillText =
    Loc("Foliage.Notice.NothingToFill", "This actor has no mesh to fill with foliage");
constexpr TextLiteral FillTooManyText =
    Loc("Foliage.Notice.FillTooMany",
        "This actor is too large to fill at the density of the chosen foliage types");
constexpr TextLiteral SnapMissedText =
    Loc("Foliage.Notice.SnapMissed", "No ground was found below {Count} foliage instances");
constexpr TextLiteral SnapWaitingText =
    Loc("Foliage.Notice.SnapWaiting",
        "{Count} foliage instances were not moved because their types could not be loaded");
constexpr TextLiteral NoInvalidText =
    Loc("Foliage.Notice.NoInvalid", "All foliage instances are on a valid surface");
constexpr TextLiteral InvalidUndecidedText =
    Loc("Foliage.Notice.InvalidUndecided", "{Count} foliage instances could not be checked");
constexpr TextLiteral EditFailedText =
    Loc("Foliage.Notice.EditFailed", "The foliage edit failed. The output log has the details.");
constexpr TextLiteral TryoutBlockText =
    Loc("Foliage.Blocked.Tryout", "Foliage cannot be edited during a Tryout");
constexpr TextLiteral FillTitle = Loc("Foliage.Fill.Title", "Fill with Foliage");
constexpr TextLiteral FillQuestion =
    Loc("Foliage.Fill.Question",
        "This places about {Count} foliage instances and may take a while. Do you want to "
        "continue?");
constexpr TextLiteral RemoveTypeTitle = Loc("Foliage.Remove.Title", "Remove Foliage Type");
constexpr TextLiteral RemoveTypeQuestion =
    Loc("Foliage.Remove.Question",
        "This also removes {Count} foliage instances from the level. Do you want to continue?");
constexpr TextLiteral SpawnerNotCreatedText =
    Loc("Foliage.Notice.SpawnerNotCreated",
        "The foliage spawner could not be created. The output log has the details.");
constexpr TextLiteral TypeNotCreatedText =
    Loc("Foliage.Notice.TypeNotCreated",
        "The foliage type could not be created. The output log has the details.");

Text WithCount(const TextLiteral& literal, uint64 count) noexcept {
    return literal.Format({{"Count", count}});
}

} // namespace

Text FoliageEditNoticeText(const FoliageEditNotice& notice) noexcept {
    switch (notice.kind) {
    case FoliageEditNoticeKind::NoTypes:
        return Text(NoTypesText);
    case FoliageEditNoticeKind::TypesNotReady:
        return Text(TypesNotReadyText);
    case FoliageEditNoticeKind::TypesBroken:
        return Text(TypesBrokenText);
    case FoliageEditNoticeKind::BrushTooLarge:
        return Text(BrushTooLargeText);
    case FoliageEditNoticeKind::ReadOnlyLevel:
        return WithCount(ReadOnlyLevelText, notice.count);
    case FoliageEditNoticeKind::LevelLocked:
        return Text(LevelLockedText);
    case FoliageEditNoticeKind::MeshNotReady:
        return Text(MeshNotReadyText);
    case FoliageEditNoticeKind::NoCollision:
        return Text(NoCollisionText);
    case FoliageEditNoticeKind::NothingToFill:
        return Text(NothingToFillText);
    case FoliageEditNoticeKind::FillTooMany:
        return Text(FillTooManyText);
    case FoliageEditNoticeKind::SnapMissed:
        return WithCount(SnapMissedText, notice.count);
    case FoliageEditNoticeKind::SnapWaiting:
        return WithCount(SnapWaitingText, notice.count);
    case FoliageEditNoticeKind::NoInvalid:
        return Text(NoInvalidText);
    case FoliageEditNoticeKind::InvalidUndecided:
        return WithCount(InvalidUndecidedText, notice.count);
    case FoliageEditNoticeKind::TypeNotCreated:
        return Text(TypeNotCreatedText);
    case FoliageEditNoticeKind::SpawnerNotCreated:
        return Text(SpawnerNotCreatedText);
    case FoliageEditNoticeKind::EditFailed:
        break;
    }

    return Text(EditFailedText);
}

bool IsFoliageEditFailure(FoliageEditNoticeKind kind) noexcept {
    return kind != FoliageEditNoticeKind::NoInvalid && kind != FoliageEditNoticeKind::NoTypes;
}

Text FoliageTryoutBlockText() noexcept {
    return Text(TryoutBlockText);
}

FoliageQuestion FoliageFillQuestion(uint64 count) noexcept {
    return {.title = Text(FillTitle), .message = WithCount(FillQuestion, count)};
}

FoliageQuestion FoliageRemoveQuestion(uint64 count) noexcept {
    return {.title = Text(RemoveTypeTitle), .message = WithCount(RemoveTypeQuestion, count)};
}

} // namespace rocks
