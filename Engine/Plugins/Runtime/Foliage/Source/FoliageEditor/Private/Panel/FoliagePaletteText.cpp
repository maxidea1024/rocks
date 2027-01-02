#include "FoliagePaletteText.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePaletteItem.h"

#include <Core/Math/MathUtility.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks {

namespace {

constexpr usize CountUnits = 3;
constexpr TextLiteral CountSuffixes[CountUnits] = {
    Loc("Foliage.Palette.Count.Thousand", "{Value, number}K"),
    Loc("Foliage.Palette.Count.Million", "{Value, number}M"),
    Loc("Foliage.Palette.Count.Billion", "{Value, number}B"),
};
constexpr double CountUnit = 1000.0;

constexpr TextLiteral MissingName = Loc("Foliage.Palette.Missing", "Missing Foliage Type");
constexpr TextLiteral UnknownKind = Loc("Foliage.Palette.UnknownKind", "Foliage Type");
constexpr TextLiteral ItemToolTip =
    Loc("Foliage.Palette.Item.ToolTip",
        "{Name}\nSource Asset Type: {Type}\nInstance Count: {Count, number}");
constexpr TextLiteral GrownItemToolTip =
    Loc("Foliage.Palette.Item.GrownToolTip",
        "{Name}\nSource Asset Type: {Type}\nInstance Count: {Count, number}\nPlaced by Procedural "
        "Foliage Volumes: {Grown, number}");
constexpr TextLiteral BrokenToolTip =
    Loc("Foliage.Palette.Item.Broken",
        "This foliage type cannot be painted. The asset is missing or its settings are not valid.");
constexpr TextLiteral StaleToolTip =
    Loc("Foliage.Palette.Item.Stale",
        "{Count, plural, one {# placed actor no longer matches} other {# placed actors no longer "
        "match}} this foliage type. Use Update Foliage Actors to recreate them.");

// 유효 숫자 셋으로 반올림한다. value는 1 이상 1000 미만이다.
double RoundToThreeDigits(double value) noexcept {
    const double scale = value >= 100.0 ? 1.0 : (value >= 10.0 ? 10.0 : 100.0);
    return math::Round(value * scale) / scale;
}

} // namespace

Text FoliageShortCount(usize count) noexcept {
    double value = static_cast<double>(count);
    if (value < CountUnit) {
        return Text::Integer(static_cast<int64>(count));
    }

    usize unit = 0;
    value = RoundToThreeDigits(value / CountUnit);
    // 999.9K는 반올림하면 1M이다.
    while (value >= CountUnit && unit + 1 < CountUnits) {
        value = RoundToThreeDigits(value / CountUnit);
        ++unit;
    }

    return CountSuffixes[unit].Format({{"Value", value}});
}

Text FoliageItemName(const FoliagePaletteItem& item) noexcept {
    return item.name.IsEmpty() ? Text(MissingName) : Text::FromValue(item.name.View());
}

TypeId FoliageItemClass(const FoliagePaletteItem& item) noexcept {
    if (item.assetClass != TypeId{}) {
        return item.assetClass;
    }

    return item.isActor ? ObjectTypeIdOf<FoliageTypeActor>()
                        : ObjectTypeIdOf<FoliageTypeStaticMesh>();
}

Text FoliageItemToolTip(const FoliagePaletteItem& item,
                        const editor::AssetKindRegistry* kinds) noexcept {
    const editor::AssetKindDesc* const kind =
        kinds != nullptr ? kinds->Find(FoliageItemClass(item)) : nullptr;
    const Text type = kind != nullptr ? kind->displayName.Clone() : Text(UnknownKind);
    const auto count = static_cast<int64>(item.placed);
    if (item.grown == 0) {
        return ItemToolTip.Format(
            {{"Name", FoliageItemName(item)}, {"Type", type.Clone()}, {"Count", count}});
    }

    return GrownItemToolTip.Format({{"Name", FoliageItemName(item)},
                                    {"Type", type.Clone()},
                                    {"Count", count},
                                    {"Grown", static_cast<int64>(item.grown)}});
}

Text FoliageItemProblem(const FoliagePaletteItem& item) noexcept {
    if (item.isBroken) {
        return Text(BrokenToolTip);
    }

    return item.staleActors > 0
               ? StaleToolTip.Format({{"Count", static_cast<int64>(item.staleActors)}})
               : Text();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
