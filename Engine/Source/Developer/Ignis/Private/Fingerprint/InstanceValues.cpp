#include "InstanceValues.h"

#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 인스턴스 지문 값 읽기다(Docs/Design/Ignis 14.9.10절).
namespace rocks::bake_extract {

InstanceValues ReadInstanceValues(StaticMeshComponent& component) noexcept {
    InstanceValues values;
    values.mesh = component.GetStaticMesh().asset;
    values.world = component.WorldMatrix();
    values.overridesResolution = component.OverridesLightMapRes();
    values.overriddenResolution = component.OverriddenLightMapRes();
    return values;
}

Result<void> ReadInstanceValues(World& world, ObjectHandle component,
                                InstanceValues& out) noexcept {
    return world.With<StaticMeshComponent>(component, [&out](StaticMeshComponent& value) noexcept {
        out = ReadInstanceValues(value);
    });
}

} // namespace rocks::bake_extract
