#include "FoliageSelectionExtent.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageToolTypes.h"
#include "FoliageSelection.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <World/World.h>

namespace rocks {

namespace {

// type의 메시를 원점에서 감싸는 반지름이다. 아직 읽지 않은 타입이면 0이다.
double FoliageRadiusOf(const FoliageToolTypes& types, const AssetId& type) noexcept {
    const FoliageToolType* entry = types.Find(type);
    if (entry == nullptr || !entry->paint) {
        return 0.0;
    }

    const ComponentBounds& bounds = entry->paint->Shape().bounds;
    return bounds.origin.Length() + bounds.sphereRadius;
}

void AddFoliageExtent(const FoliageCellComponent& cell, Span<const FoliageInstanceKey> keys,
                      const FoliageToolTypes& types, FoliageSelectionExtent& extent) noexcept {
    const Transform toWorld = cell.WorldTransformOrComponents();
    uint32 known = NumericLimits<uint32>::Max();
    double radius = 0.0;
    for (const FoliageInstanceKey& key : keys) {
        if (key.block >= cell.Blocks().Size()) {
            continue;
        }

        const FoliageEditBlock& block = cell.Blocks()[key.block];
        const usize index = block.Find(key.id);
        if (index >= block.instances.Size()) {
            continue;
        }

        if (key.block != known) {
            known = key.block;
            radius = FoliageRadiusOf(types, cell.Types()[key.block].asset);
        }

        const FoliageInstance& plant = block.instances[index];
        const Vec3d at = toWorld.TransformPoint(Vec3d(plant.position));
        const bool isFirst = extent.count == 0;
        extent.low = isFirst ? at
                             : Vec3d(math::Min(extent.low.x, at.x), math::Min(extent.low.y, at.y),
                                     math::Min(extent.low.z, at.z));
        extent.high = isFirst
                          ? at
                          : Vec3d(math::Max(extent.high.x, at.x), math::Max(extent.high.y, at.y),
                                  math::Max(extent.high.z, at.z));
        if (isFirst) {
            extent.rotation = Quatd(toWorld.rotation) * Quatd(plant.rotation);
        }

        const double scale =
            math::Max(math::Abs(plant.scale.x),
                      math::Max(math::Abs(plant.scale.y), math::Abs(plant.scale.z)));
        extent.plantRadius = math::Max(extent.plantRadius, radius * scale);
        ++extent.count;
    }
}

} // namespace

FoliageSelectionExtent MeasureFoliageSelection(World& world, const FoliageSelection& selection,
                                               const FoliageToolTypes& types) noexcept {
    FoliageSelectionExtent extent;
    const Span<const FoliageInstanceKey> keys = selection.Keys();
    for (usize first = 0; first < keys.Size();) {
        usize last = first;
        while (last < keys.Size() && keys[last].cell == keys[first].cell) {
            ++last;
        }

        // 지워진 칸의 식생은 지금 없는 것이다.
        (void)world.With<FoliageCellComponent>(
            keys[first].cell, [&](const FoliageCellComponent& cell) noexcept {
                AddFoliageExtent(cell, keys.Slice(first, last - first), types, extent);
            });
        first = last;
    }

    return extent;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
