#include "InstanceValues.h"

#include "../Extract/IsComponent.h"

#include <ContentHashing/ContentHasher.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 인스턴스 지문 값 읽기다(Docs/Design/Ignis 14.9.10절).
namespace rocks::bake_extract {

Result<void> ReadInstanceValues(World& world, ObjectHandle component,
                                InstanceValues& out) noexcept {
    InstanceValues values;
    auto read =
        world.With<StaticMeshComponent>(component, [&values](StaticMeshComponent& value) noexcept {
            values.mesh = value.GetStaticMesh().asset;
            values.world = value.WorldMatrix();
            values.overridesResolution = value.OverridesLightMapRes();
            values.overriddenResolution = value.OverriddenLightMapRes();
        });
    if (!read) {
        return read;
    }

    if (IsA<SplineMeshComponent>(world, component)) {
        read = world.With<SplineMeshComponent>(component,
                                               [&values](SplineMeshComponent& value) noexcept {
                                                   const ComponentBounds none;
                                                   ContentHasher hasher;
                                                   value.CurveFor(none, none).HashDeform(hasher);
                                                   values.bend = hasher.Finish();
                                               });
        if (!read) {
            return read;
        }
    }

    if (IsA<InstancedStaticMeshComponent>(world, component)) {
        values.isInstanced = true;
        read = world.With<InstancedStaticMeshComponent>(
            component, [&values](InstancedStaticMeshComponent& value) noexcept {
                values.placedHash = value.InstancesHash();
            });
        if (!read) {
            return read;
        }
    }

    out = values;
    return Result<void>::Success();
}

} // namespace rocks::bake_extract
