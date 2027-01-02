#include <MeshTools/StaticMeshLightmapRules.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMesh.h>

namespace rocks {

int32 StaticMeshLightmapResolution(int32 meshResolution, bool useOverride,
                                   int32 overridden) noexcept {
    return useOverride ? overridden : meshResolution;
}

int32 StaticMeshLodLightmapResolution(int32 resolution, uint32 lod) noexcept {
    ROCKS_ASSERT(resolution > 0 && lod < StaticMeshMaxLods);
    if (lod == 0) {
        return resolution;
    }

    // UE BaseLightMapWidth / (2 << (LODIndex − 1)) — 2^lod로 나눈다.
    const uint32 shrunk = static_cast<uint32>(resolution) >> lod;
    return math::Max(static_cast<int32>(shrunk), StaticMeshLodLightmapResolutionFloor);
}

bool StaticMeshLodsShareStaticLighting(const StaticMesh& mesh) noexcept {
    // 조립 메시는 라이트맵이 없고, 구운 그림자의 항목이 LOD 0에만 있다.
    if (!mesh.assembly.IsEmpty()) {
        return true;
    }

    for (usize index = 1; index < mesh.sourceLods.Size(); ++index) {
        const StaticMeshSourceLod& lod = mesh.sourceLods[index];
        if (lod.hasSource || lod.hasBakedSource) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
