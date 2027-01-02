#include "FoliageVolumeStarts.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

Result<void> FoliageVolumeStarts::Read(World& world) noexcept {
    starts_.Clear();
    const auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Success();
    }

    if (auto reserved = starts_.TryReserve(foliage->Volumes().Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle volume : foliage->Volumes()) {
        (void)starts_.TryPushBack(Start{volume, world.GetEntityId(volume)});
    }

    return Result<void>::Success();
}

Result<void> FoliageVolumeStarts::AppendGoneRows(World& world, const HashSet<ObjectHandle>& touched,
                                                 Array<FoliageRowKey>& out) const noexcept {
    HashSet<Guid> gone(FoliageAllocator());
    for (const Start& start : starts_) {
        // 지우기를 기다리는 Actor는 번호로 찾을 수 없다. 지우고 되살린 것과 같은 번호로 다시 만든
        // 것은 찾을 수 있다.
        if (start.entity == Guid{} || !touched.Contains(start.volume) ||
            !world.FindActorByEntityId(start.entity).IsNull()) {
            continue;
        }

        if (auto added = gone.Add(start.entity); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (gone.IsEmpty() || foliage == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto listed = foliage->AppendCells(cells); !listed) {
        return listed;
    }

    for (const ObjectHandle cell : cells) {
        auto read = world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                for (usize row = 0; row < component.Volumes().Size(); ++row) {
                    if (!gone.Contains(component.Volumes()[row].entity)) {
                        continue;
                    }

                    const FoliageRowKey key{cell, static_cast<uint32>(row)};
                    if (auto pushed = out.TryPushBack(key); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
