#include <Collision/BodyCollisionDefaults.generated.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.generated.h>
#include <Terrain/Splines/TerrainSplinePointMesh.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.generated.h>
#include <Terrain/Splines/TerrainSplineSegmentMeshes.h>

#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>

// 지형 spline의 메시 값이다(Docs/Design/Terrain 8.13.2절).
namespace rocks {

TerrainSplinePointMesh::TerrainSplinePointMesh() noexcept
    : mesh(TerrainAllocator()), materialOverrides(TerrainAllocator()),
      rendering(TerrainAllocator()) {
}

const TerrainSplinePointMesh& TerrainSplinePointMesh::Default() noexcept {
    static const TerrainSplinePointMesh value;
    return value;
}

bool TerrainSplinePointMesh::IsSame(const TerrainSplinePointMesh& other) const noexcept {
    return mesh == other.mesh && detail::SameValue(materialOverrides, other.materialOverrides) &&
           detail::SameValue(rendering, other.rendering);
}

Result<TerrainSplinePointMesh>
TerrainSplinePointMesh::Copy(const SoftObjectRef<StaticMesh>& mesh,
                             const Array<SoftObjectRef<MaterialBase>>& materialOverrides,
                             const TerrainSplineMeshSettings& rendering) noexcept {
    TerrainSplinePointMesh copy;
    auto copied = copy.mesh.TryAssign(mesh);
    if (copied) {
        copied =
            detail::TryCopyValue(copy.materialOverrides, materialOverrides, TerrainAllocator());
    }

    if (copied) {
        copied = detail::TryCopyValue(copy.rendering, rendering, TerrainAllocator());
    }

    return copied ? Result<TerrainSplinePointMesh>::Success(Move(copy))
                  : Result<TerrainSplinePointMesh>::Failure(copied.Error());
}

TerrainSplineSegmentMeshes::TerrainSplineSegmentMeshes() noexcept
    : meshes(TerrainAllocator()), rendering(TerrainAllocator()) {
}

const TerrainSplineSegmentMeshes& TerrainSplineSegmentMeshes::Default() noexcept {
    static const TerrainSplineSegmentMeshes value;
    return value;
}

bool TerrainSplineSegmentMeshes::IsSame(const TerrainSplineSegmentMeshes& other) const noexcept {
    return detail::SameValue(meshes, other.meshes) && detail::SameValue(rendering, other.rendering);
}

Result<TerrainSplineSegmentMeshes>
TerrainSplineSegmentMeshes::Copy(const Array<TerrainSplineSegmentMesh>& meshes,
                                 const TerrainSplineMeshSettings& rendering) noexcept {
    TerrainSplineSegmentMeshes copy;
    auto copied = detail::TryCopyValue(copy.meshes, meshes, TerrainAllocator());
    if (copied) {
        copied = detail::TryCopyValue(copy.rendering, rendering, TerrainAllocator());
    }

    return copied ? Result<TerrainSplineSegmentMeshes>::Success(Move(copy))
                  : Result<TerrainSplineSegmentMeshes>::Failure(copied.Error());
}

} // namespace rocks
