#include "FoliagePlacedKeys.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

namespace rocks {

namespace {

bool HasFoliageType(Span<const AssetId> types, const AssetId& type) noexcept {
    for (const AssetId& each : types) {
        if (each == type) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> AppendPlacedFoliage(World& world, Span<const AssetId> types,
                                 Array<FoliageInstanceKey>& out) noexcept {
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    auto listed = foliage->AppendCells(cells);
    for (usize index = 0; listed && index < cells.Size(); ++index) {
        const ObjectHandle cell = cells[index];
        // 지우는 중인 칸은 With가 실패한다. 없는 것으로 본다.
        (void)world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& value) noexcept {
                const usize blocks = math::Min(value.Types().Size(), value.Blocks().Size());
                for (usize block = 0; listed && block < blocks; ++block) {
                    if (!types.IsEmpty() && !HasFoliageType(types, value.Types()[block].asset)) {
                        continue;
                    }

                    const Array<FoliageInstance>& plants = value.Blocks()[block].instances;
                    listed = out.TryEnsureCapacity(out.Size() + plants.Size());
                    for (usize at = 0; listed && at < plants.Size(); ++at) {
                        (void)out.TryPushBack(
                            FoliageInstanceKey{cell, static_cast<uint32>(block), plants[at].id});
                    }
                }
            });
    }

    return listed;
}

Result<void> AppendFoliageTypesOf(World& world, Span<const FoliageInstanceKey> keys,
                                  Array<AssetId>& out) noexcept {
    auto listed = Result<void>::Success();
    for (usize index = 0; listed && index < keys.Size(); ++index) {
        const FoliageInstanceKey& key = keys[index];
        // 고른 것은 칸과 묶음의 차례라, 같은 묶음은 이어져 있다.
        if (index > 0 && keys[index - 1].cell == key.cell && keys[index - 1].block == key.block) {
            continue;
        }

        (void)world.With<FoliageCellComponent>(
            key.cell, [&](const FoliageCellComponent& value) noexcept {
                if (key.block < value.Types().Size() &&
                    !HasFoliageType(out.View(), value.Types()[key.block].asset)) {
                    listed = out.TryPushBack(value.Types()[key.block].asset);
                }
            });
    }

    return listed;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
