#include "SkyCarrierMeshMaterial.h"

#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace sandbox {

rocks::Result<rocks::RuntimeMaterialId>
SkyCarrierMeshMaterial(rocks::World& world, rocks::ObjectHandle mesh, rocks::int32 slot) noexcept {
    using Made = rocks::Result<rocks::RuntimeMaterialId>;
    if (world.GetRenderMaterialScene() == nullptr) {
        return Made::Success(rocks::RuntimeMaterialId{});
    }

    auto made =
        world.With<rocks::MeshComponent>(mesh, [slot](rocks::MeshComponent& component) noexcept {
            return component.CreateRuntimeMaterial(slot);
        });
    if (!made && made.Error() == rocks::ErrorCode::NotFound) {
        return Made::Success(rocks::RuntimeMaterialId{});
    }

    return made;
}

} // namespace sandbox
