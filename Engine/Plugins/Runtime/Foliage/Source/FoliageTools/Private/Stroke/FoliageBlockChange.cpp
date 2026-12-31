#include <FoliageTools/Stroke/FoliageBlockChange.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

Result<void> ApplyFoliageChange(World& world, const FoliageBlockChange& change,
                                bool toBefore) noexcept {
    const Array<FoliageInstance>& wanted = toBefore ? change.before : change.after;
    const Array<FoliageInstance>& other = toBefore ? change.after : change.before;
    return world.With<FoliageCellComponent>(
        change.cell, [&](FoliageCellComponent& cell) noexcept -> Result<void> {
            using Out = Result<void>;
            if (change.block >= cell.Blocks().Size()) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& block = cell.Blocks()[change.block];
            Array<uint32> removed(FoliageAllocator());
            Array<FoliageInstance> moved(FoliageAllocator());
            Array<FoliageInstance> restored(FoliageAllocator());
            usize next = 0;
            for (const FoliageInstance& instance : other) {
                while (next < wanted.Size() && wanted[next].id < instance.id) {
                    ++next;
                }

                const bool isKept = next < wanted.Size() && wanted[next].id == instance.id;
                if (isKept || block.Find(instance.id) == block.instances.Size()) {
                    continue;
                }

                if (auto pushed = removed.TryPushBack(instance.id); !pushed) {
                    return pushed;
                }
            }

            for (const FoliageInstance& instance : wanted) {
                const usize at = block.Find(instance.id);
                const bool isMissing = at == block.instances.Size();
                if (!isMissing && block.instances[at] == instance) {
                    continue;
                }

                if (auto pushed = (isMissing ? restored : moved).TryPushBack(instance); !pushed) {
                    return pushed;
                }
            }

            if (auto set = cell.SetInstances(change.block, moved.View()); !set) {
                return set;
            }

            if (auto back = cell.RestoreInstances(change.block, restored.View()); !back) {
                return back;
            }

            return cell.RemoveInstances(change.block, removed.View());
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
