#include "FoliageMeshPlacements.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

Result<void> ListFoliagePlacements(World& world, ObjectHandle component,
                                   Array<FoliageMeshPlacement>& out) noexcept {
    out.Clear();
    auto listed = Result<void>::Success();
    auto instanced = world.With<InstancedStaticMeshComponent>(
        component, [&](const InstancedStaticMeshComponent& mesh) noexcept {
            listed = out.TryReserve(static_cast<usize>(mesh.GetInstanceCount()));
            for (int32 index = 0; listed && index < mesh.GetInstanceCount(); ++index) {
                FoliageMeshPlacement placement;
                placement.item.component = component;
                placement.item.item = index;
                auto place = mesh.GetInstanceTransform(index, true);
                if (!place) {
                    listed = Result<void>::Failure(place.Error());
                    return;
                }

                placement.toWorld = place.Value().ToMatrix();
                (void)out.TryPushBack(placement);
            }
        });
    if (instanced) {
        return listed;
    }

    FoliageMeshPlacement placement;
    placement.item.component = component;
    auto placed = world.With<StaticMeshComponent>(
        component, [&placement](const StaticMeshComponent& mesh) noexcept {
            placement.toWorld = mesh.WorldMatrix();
        });
    return placed ? out.TryPushBack(placement) : Move(placed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
