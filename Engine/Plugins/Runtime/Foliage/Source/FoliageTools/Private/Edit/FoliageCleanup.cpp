#include <FoliageTools/Edit/FoliageCleanup.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"

#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

usize FoliageCleanup::ByteSize() const noexcept {
    usize size = 0;
    for (const FoliageCellSwap& swap : swaps) {
        size += swap.data.ByteSize();
    }

    return size;
}

Result<FoliageCleanup> PlanFoliageCleanup(World& world, FoliageChangeSink& sink) noexcept {
    using Out = Result<FoliageCleanup>;
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    FoliageCleanup cleanup;
    for (const ObjectHandle cell : cells) {
        if (EditableFoliageLevel(world, sink, cell).IsNull()) {
            continue;
        }

        FoliageCellSwap swap;
        swap.cell = cell;
        ObjectHandle owner;
        auto copied = world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept {
                owner = component.GetOwner();
                return component.CopyEditData(swap.data);
            });
        if (!copied) {
            return Out::Failure(copied.Error());
        }

        // 지울 칸은 맞바꾸지 않는다. 되살리면 옛 번호 그대로라 앞의 기록과 맞는다.
        const bool isCellActor =
            world.With<FoliageCellActor>(owner, [](const FoliageCellActor&) noexcept {}).IsOk();
        if (swap.data.IsEmpty() && isCellActor) {
            if (auto pushed = cleanup.emptyActors.TryPushBack(owner); !pushed) {
                return Out::Failure(pushed.Error());
            }

            continue;
        }

        auto removed = swap.data.RemoveUnused();
        if (!removed) {
            return Out::Failure(removed.Error());
        }

        if (removed.Value() == 0) {
            continue;
        }

        cleanup.removedRows += removed.Value();
        if (auto pushed = cleanup.swaps.TryPushBack(Move(swap)); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(Move(cleanup));
}

Result<void> SwapFoliageCell(World& world, FoliageCellSwap& swap) noexcept {
    return world.With<FoliageCellComponent>(swap.cell,
                                            [&swap](FoliageCellComponent& component) noexcept {
                                                return component.SwapEditData(swap.data);
                                            });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
