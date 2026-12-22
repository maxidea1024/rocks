#include "ExtractInstanceSurface.h"

#include "ExtractState.h"

#include <IgnisCore/Scene/BakeSurfaceSize.h>

namespace rocks::bake_extract {

namespace {

namespace extract_instance_surface {

bake_material::BakeSupplyInstance InstanceValues(const MeshComponent& component, uint32 subIndex,
                                                 const MeshAsset& asset) noexcept {
    bake_material::BakeSupplyInstance values;
    values.localToWorld = InstanceWorld(component, subIndex);
    if (auto inverse = values.localToWorld.TryInverse(); inverse) {
        values.worldToLocal = inverse.Value();
    } else {
        // 크기 0 축이 있으면 런타임처럼 3 × 3 부분과 이동이 0이다.
        values.worldToLocal = Mat4d::Zero();
        values.worldToLocal.SetRow(3, Vec4d(0.0, 0.0, 0.0, 1.0));
    }

    values.determinantSign = values.localToWorld.Determinant() < 0.0 ? -1.0f : 1.0f;
    values.actorPosition = component.actorPosition;
    // 런타임 메시 에셋의 경계는 LOD 0이다.
    const MeshBuildBounds& bounds = asset.lods[0].bounds;
    values.boundsCenter = (bounds.boxMin + bounds.boxMax) * 0.5;
    values.boundsExtent = (bounds.boxMax - bounds.boxMin) * 0.5;
    values.sphereRadius = bounds.sphereRadius;
    return values;
}

} // namespace extract_instance_surface

} // namespace

InstanceSurfaceInput InstanceSurfaceInputOf(const ExtractState& state, const BakeScene& scene,
                                            const BakeInstanceSurface& surface) noexcept {
    const BakeInstance& instance = scene.instances[surface.instance];
    const InstanceRecord& record = state.instances[state.instanceOrder[surface.instance]];
    const MeshComponent& component = state.meshComponents[record.component];
    const MeshAsset& asset = state.meshes[component.mesh];
    const StaticMeshBuildResult& built = asset.lods[record.lod];
    const MeshBuildSection& section = built.sections[surface.section];

    InstanceSurfaceInput input;
    input.sampling = surface.sampling;
    input.size = surface.sampling == BakeSurfaceSampling::Grid
                     ? BakeInstanceGridSize(scene.allocations[instance.allocation].resolution)
                     : built.VertexCount();
    input.mesh = component.mesh;
    input.lod = record.lod;
    input.built = &built;
    input.firstTriangle = section.firstIndex / 3;
    input.triangleCount = section.triangleCount;
    input.lightmapChannel = asset.lightmapChannel;
    input.instance = extract_instance_surface::InstanceValues(component, record.subIndex, asset);
    return input;
}

} // namespace rocks::bake_extract
