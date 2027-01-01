// 볼륨이 심은 식생의 줄 찾기(Docs/Design/Foliage 13.6절).
#include <FoliageTools/Spawn/FoliageVolumeRows.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

namespace rocks {

Result<void> CollectFoliageVolumeRows(World& world, ObjectHandle volume,
                                      HashSet<FoliageRowKey>& out) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return collected;
    }

    Array<EntityRef> refs(FoliageAllocator());
    for (const ObjectHandle cell : cells) {
        refs.Clear();
        ObjectHandle owner;
        // 빌린 동안에는 다른 객체를 찾지 않는다.
        auto copied = world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                owner = component.GetOwner();
                for (const SoftEntityId& row : component.Volumes()) {
                    auto ref = row.ToRef(FoliageAllocator());
                    if (!ref) {
                        return Result<void>::Failure(ref.Error());
                    }

                    if (auto pushed = refs.TryPushBack(Move(ref.Value())); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
        if (!copied) {
            return copied;
        }

        auto level = world.GetActorLevel(owner);
        for (usize row = 0; row < refs.Size(); ++row) {
            if (refs[row].entity == Guid{} ||
                world.Resolve(refs[row], level ? level.Value() : ObjectHandle{}) != volume) {
                continue;
            }

            if (auto added = out.Add(FoliageRowKey{cell, static_cast<uint32>(row)}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
