#include "UnbuiltComponents.h"

#include "../Extract/LightValues.h"
#include "../Extract/LightmapReceiver.h"

#include <Core/Optional.h>
#include <Ignis/IgnisValidityProvider.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 다시 구워야 하는 컴포넌트 가리기다(Docs/Design/Ignis 14.16.7절).
namespace rocks::bake_validity {

namespace unbuilt_components {

namespace {

bool IsUnbuiltPrimitive(const UnbuiltQuery& query, ObjectHandle actor,
                        ObjectHandle component) noexcept {
    return FindReceivedLightmapResolution(query.world, query.provider,
                                          query.forceVolumeLightmapsOnly, actor, component) != 0 &&
           !query.registry.FindValidInstance(component, 0).IsFound();
}

bool IsUnbuiltLight(const UnbuiltQuery& query, ObjectHandle component) noexcept {
    bake_extract::LightValues values;
    return bake_extract::ReadLightValues(query.world, component, values) && values.bakeable &&
           values.hasIntensity && !query.registry.FindValidLight(component).IsFound();
}

} // namespace

} // namespace unbuilt_components

Result<void> ListLiveComponents(World& world, ObjectHandle actor,
                                Array<ObjectHandle>& out) noexcept {
    out.Clear();
    // 굽기가 건너뛰는 것(CollectActor)은 세지 않는다.
    if (world.IsPendingDestroy(actor) || world.IsTransientActor(actor)) {
        return Result<void>::Success();
    }

    Result<void> listed = Result<void>::Success();
    // 없어진 Actor는 볼 것이 없다.
    (void)world.With<Actor>(
        actor, [&](Actor& value) noexcept { listed = out.TryAppend(value.Components()); });
    return listed;
}

int32 FindReceivedLightmapResolution(World& world, IgnisValidityProvider& provider,
                                     bool forceVolumeLightmapsOnly, ObjectHandle actor,
                                     ObjectHandle component) noexcept {
    const bake_extract::LightmapReceiver receiver =
        bake_extract::ReadLightmapReceiver(world, actor, component);
    if (receiver.mesh.IsNull()) {
        return 0;
    }

    // 모르는 메시는 provider가 읽은 뒤 다시 묻는다. 읽을 수 없는 메시는 그릴 것도 구울 것도 없다.
    const Optional<int32> meshResolution = provider.FindLightmapResolution(receiver.mesh);
    if (!meshResolution.HasValue()) {
        return 0;
    }

    const int32 resolution = StaticMeshLightmapResolution(
        *meshResolution, receiver.overridesResolution, receiver.overriddenResolution);
    return bake_extract::CanReceiveLightmap(receiver.type, forceVolumeLightmapsOnly, resolution)
               ? resolution
               : 0;
}

UnbuiltKind ClassifyUnbuilt(const UnbuiltQuery& query, ObjectHandle actor,
                            ObjectHandle component) noexcept {
    using namespace unbuilt_components;
    if (component.IsNull() || query.world.IsPendingDestroy(component)) {
        return UnbuiltKind::None;
    }

    if (bake_extract::IsBakeLightComponent(query.world, component)) {
        return IsUnbuiltLight(query, component) ? UnbuiltKind::Light : UnbuiltKind::None;
    }

    return IsUnbuiltPrimitive(query, actor, component) ? UnbuiltKind::Primitive : UnbuiltKind::None;
}

} // namespace rocks::bake_validity
