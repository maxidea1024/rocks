#include "SkeletalMeshPortTransforms.h"

#include "SkeletalMeshPortInstanceData.h"
#include "StaticMeshPortTransforms.h"

#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// SkeletalMesh 포트의 변환이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.5절 — 식은 StaticMesh 포트 9.20.5절과 같다).
namespace rocks {

void SkeletalMeshPortReadTransforms(SkeletalMeshPortInstanceData& state, World* world) noexcept {
    state.systemWorldTransform = state.instance->GetTransform();
    state.tileOffset = -(Vec3d(state.instance->LwcTile()) * static_cast<double>(PlumeLwcTileSize));
    state.componentWorldTransform = state.systemWorldTransform;
    if (world == nullptr || state.sourceComponent.IsNull()) {
        return;
    }

    auto component =
        world->With<SceneComponent>(state.sourceComponent, [](SceneComponent& scene) noexcept {
            return scene.WorldTransformOrComponents();
        });
    if (component) {
        state.componentWorldTransform = component.Value();
    }
}

void SkeletalMeshPortApplyTransforms(SkeletalMeshPortInstanceData& state) noexcept {
    Transform mesh = state.componentWorldTransform;
    mesh.translation = mesh.translation + state.tileOffset;
    state.transform = Mat4(mesh.ToMatrix());
    state.transformInverseTransposed = Mat4(StaticMeshPortInverseTransposed(mesh));
    state.rotation = Quat(mesh.rotation);
    state.scale = Vec3(static_cast<float>(mesh.scale.x), static_cast<float>(mesh.scale.y),
                       static_cast<float>(mesh.scale.z));
}

void SkeletalMeshPortKeepPrevious(SkeletalMeshPortInstanceData& state) noexcept {
    state.prevTransform = state.transform;
    state.prevTransformInverseTransposed = state.transformInverseTransposed;
    state.prevRotation = state.rotation;
    state.prevScale = state.scale;
}

} // namespace rocks
