#include <Renderer/SceneInstance.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

Mat4d SceneInstanceToWorld(const RenderScene& scene, const SceneInstance& instance) noexcept {
    const RenderInstanceGroup* group = scene.InstanceGroup(instance.row);
    return group == nullptr
               ? scene.LocalToWorld(instance.row)
               : InstanceWorldMatrix(group->Local(instance.slot), scene.LocalToWorld(instance.row));
}

BoxSphereBounds<double> SceneInstanceWorldBounds(const RenderScene& scene,
                                                 const SceneInstance& instance) noexcept {
    if (scene.InstanceGroup(instance.row) == nullptr) {
        return scene.WorldBounds(instance.row);
    }

    const RenderLocalBounds& mesh = scene.LocalBounds(instance.row);
    BoxSphereBounds<double> bounds = TransformBoxSphereBounds(
        BoxSphereBounds<double>{mesh.center, mesh.extent, mesh.sphereRadius},
        SceneInstanceToWorld(scene, instance));
    const double pad = scene.FirstLodWorldOffsetExtent(instance.row);
    bounds.boxExtent = bounds.boxExtent + Vec3d(pad, pad, pad);
    bounds.sphereRadius += pad * math::Sqrt(3.0);
    return bounds;
}

bool IsSceneInstanceMirrored(const RenderScene& scene, const SceneInstance& instance) noexcept {
    const RenderInstanceGroup* group = scene.InstanceGroup(instance.row);
    const bool isLocalMirrored =
        group != nullptr && IsInstanceMirrored(group->Local(instance.slot));
    return scene.NegativeDeterminant(instance.row) != isLocalMirrored;
}

uint32 SceneInstanceGpuRow(const GpuScene& gpuScene, const SceneInstance& instance) noexcept {
    // 묶음의 행에는 이 번호가 없다.
    if (const uint32 single = gpuScene.GpuRowOf(instance.row); single != NoGpuSceneRow) {
        return single;
    }

    const ElementRange rows = gpuScene.GroupRowsOf(instance.row);
    return instance.slot < rows.count ? rows.first + instance.slot : NoGpuSceneRow;
}

} // namespace rocks::render
