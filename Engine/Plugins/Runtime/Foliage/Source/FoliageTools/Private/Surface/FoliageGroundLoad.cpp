// 심을 땅이 다 읽혔는지 보기(Docs/Design/Foliage 13.8절).
#include "FoliageGroundLoad.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

Result<bool> IsFoliageGroundLoaded(World& world) noexcept {
    using Out = Result<bool>;
    if (!world.IsLoadSettled()) {
        return Out::Success(false);
    }

    Array<ObjectHandle> actors(FoliageAllocator());
    auto listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed) {
            listed = actors.TryPushBack(actor);
        }
    });
    if (!listed) {
        return Out::Failure(listed.Error());
    }

    Array<ObjectHandle> components(FoliageAllocator());
    for (const ObjectHandle actor : actors) {
        components.Clear();
        auto read = world.With<Actor>(actor, [&components](const Actor& value) noexcept {
            return components.TryAppend(value.Components());
        });
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(read.Error());
        }

        for (const ObjectHandle component : components) {
            bool isPending = false;
            (void)world.With<StaticMeshComponent>(
                component, [&isPending](const StaticMeshComponent& mesh) noexcept {
                    isPending = mesh.IsMeshLoadPending();
                });
            if (isPending) {
                return Out::Success(false);
            }
        }
    }

    return Out::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
