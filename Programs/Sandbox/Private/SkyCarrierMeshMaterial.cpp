#include "SkyCarrierMeshMaterial.h"

#include <Core/Text/NamePool.h>
#include <World/Materials/RenderMaterialScene.h>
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

rocks::Result<void> SkyCarrierMaterialName(rocks::World& world, rocks::StringView parameter,
                                           rocks::Name& name) noexcept {
    rocks::NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotReady);
    }

    auto made = names->TryIntern(parameter);
    if (!made) {
        return rocks::Result<void>::Failure(made.Error());
    }

    name = made.Value();
    return rocks::Result<void>::Success();
}

rocks::Result<void> SetSkyCarrierScalar(rocks::World& world, rocks::RuntimeMaterialId material,
                                        rocks::Name name, double value) noexcept {
    return material.IsNull() ? rocks::Result<void>::Success()
                             : world.GetRenderMaterialScene()->SetScalar(material, name,
                                                                         static_cast<float>(value));
}

} // namespace sandbox
