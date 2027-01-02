#include "ExtractInstanceSurface.h"

#include "ExtractState.h"

#include <AssetNugget/NuggetKey.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>

namespace rocks::bake_extract {

uint64 CustomPrimitiveDataReadsOf(const ExtractState& state,
                                  const MaterialRecord& record) noexcept {
    return record.translation == NoMaterialTranslation
               ? 0
               : state.translations[record.translation]->scan.customPrimitiveData;
}

void WriteCustomPrimitiveData(
    NuggetKeyWriter& writer, uint64 reads,
    const float (&values)[material::MaxCustomPrimitiveDataFloats]) noexcept {
    for (usize index = 0; index < static_cast<usize>(material::MaxCustomPrimitiveDataFloats);
         ++index) {
        if (((reads >> index) & 1u) != 0) {
            writer.WriteF32(values[index]);
        }
    }
}

bake_material::BakeSupplyInstance SupplyInstanceOf(const ExtractState& state,
                                                   const InstanceRecord& record) noexcept {
    const MeshComponent& component = state.meshComponents[record.component];
    const MeshAsset& asset = state.meshes[component.mesh];
    bake_material::BakeSupplyInstance values;
    values.localToWorld = InstanceWorld(component, record.subIndex);
    if (auto inverse = values.localToWorld.TryInverse(); inverse) {
        values.worldToLocal = inverse.Value();
    } else {
        // 크기 0 축이 있으면 런타임처럼 3 × 3 부분과 이동이 0이다.
        values.worldToLocal = Mat4d::Zero();
        values.worldToLocal.SetRow(3, Vec4d(0.0, 0.0, 0.0, 1.0));
    }

    values.determinantSign = values.localToWorld.Determinant() < 0.0 ? -1.0f : 1.0f;
    values.actorPosition = component.actorPosition;
    const MeshBuildBounds& bounds = asset.materialBounds;
    values.boundsCenter = (bounds.boxMin + bounds.boxMax) * 0.5;
    values.boundsExtent = (bounds.boxMax - bounds.boxMin) * 0.5;
    values.sphereRadius = bounds.sphereRadius;
    for (usize index = 0; index < static_cast<usize>(material::MaxCustomPrimitiveDataFloats);
         ++index) {
        values.customPrimitiveData[index] = component.customPrimitiveData[index];
    }

    return values;
}

bake_material::BakeSupplyMesh SupplyMeshOf(const StaticMeshBuildResult& built,
                                           uint32 lightmapChannel) noexcept {
    bake_material::BakeSupplyMesh mesh;
    mesh.indices = built.indices.View();
    mesh.positions = built.positions.View();
    mesh.normals = built.normals.View();
    mesh.tangents = built.tangents.View();
    mesh.binormalSigns = built.binormalSigns.View();
    mesh.texCoordChannels = built.texCoordChannels;
    mesh.texCoords = built.texCoords.View();
    mesh.colors = built.colors.View();
    mesh.lightmapChannel = lightmapChannel;
    return mesh;
}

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
    input.instance = SupplyInstanceOf(state, record);
    return input;
}

} // namespace rocks::bake_extract
