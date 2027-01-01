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

namespace {

// 볼륨이 없어졌는데 남은 식생을 손으로 놓은 것으로 바꾼다. level은 칸의 Level이다.
Result<void> ForgetLostFoliageVolumes(World& world, ObjectHandle level,
                                      FoliageCellEditData& data) noexcept {
    Array<bool> isGone(FoliageAllocator());
    if (auto resized = isGone.TryResize(data.volumes.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < data.volumes.Size(); ++index) {
        auto ref = data.volumes[index].ToRef(FoliageAllocator());
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        isGone[index] = data.volumes[index].IsNull() || world.Resolve(ref.Value(), level).IsNull();
    }

    data.ForgetVolumes(isGone.View());
    return Result<void>::Success();
}

} // namespace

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
        const ObjectHandle level = EditableFoliageLevel(world, sink, cell);
        if (level.IsNull()) {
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

        if (auto forgot = ForgetLostFoliageVolumes(world, level, swap.data); !forgot) {
            return Out::Failure(forgot.Error());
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
