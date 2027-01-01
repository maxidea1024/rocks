// 칸의 볼륨 표 풀기(Docs/Design/Foliage 13.6절).
#include "FoliageCellVolumes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <World/World.h>

namespace rocks {

Result<void> ResolveFoliageCellVolumes(World& world, ObjectHandle cell,
                                       Array<ObjectHandle>& out) noexcept {
    out.Clear();
    Array<EntityRef> refs(FoliageAllocator());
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
    if (!copied || refs.IsEmpty()) {
        return copied;
    }

    auto level = world.GetActorLevel(owner);
    for (const EntityRef& ref : refs) {
        const ObjectHandle volume =
            ref.entity == Guid{} ? ObjectHandle{}
                                 : world.Resolve(ref, level ? level.Value() : ObjectHandle{});
        if (auto pushed = out.TryPushBack(volume); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool IsFoliageVolume(World& world, ObjectHandle actor) noexcept {
    return !actor.IsNull() &&
           world.With<FoliageVolume>(actor, [](const FoliageVolume&) noexcept {}).IsOk();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
