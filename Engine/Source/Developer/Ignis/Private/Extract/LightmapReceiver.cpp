#include "LightmapReceiver.h"

#include "../Fingerprint/InstanceValues.h"
#include "IsComponent.h"

#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 라이트맵을 받는 메시의 규칙이다(Docs/Design/Ignis 14.8.4·14.16.7절).
namespace rocks::bake_extract {

bool CanReceiveLightmap(LightmapType type, bool forceVolumeLightmapsOnly,
                        int32 resolution) noexcept {
    return type != LightmapType::ForceVolumetric && !forceVolumeLightmapsOnly && resolution > 0 &&
           resolution <= MaxLightmapResolution;
}

LightmapReceiver ReadLightmapReceiver(World& world, ObjectHandle actor,
                                      ObjectHandle component) noexcept {
    LightmapReceiver receiver;
    // ISM은 볼륨 라이트맵을 쓴다(IG3e1).
    if (world.IsActorHiddenInGame(actor) || IsA<InstancedStaticMeshComponent>(world, component)) {
        return receiver;
    }

    // 정적 메시가 아니면 빈 값 그대로다.
    InstanceValues values;
    if (!ReadInstanceValues(world, component, values)) {
        return receiver;
    }

    (void)world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
        receiver.type = value.LightmapType();
        const bool surface = value.Mobility() == ComponentMobility::Static ||
                             receiver.type == LightmapType::ForceSurface;
        if (!value.GetVisibleFlag() || !surface) {
            return;
        }

        receiver.mesh = values.mesh;
        receiver.overridesResolution = values.overridesResolution;
        receiver.overriddenResolution = values.overriddenResolution;
    });
    return receiver;
}

} // namespace rocks::bake_extract
