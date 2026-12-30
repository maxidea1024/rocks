#include <Mesh/StaticMesh/StaticMeshLodGeometry.h>

#include "../Common/MeshLodReader.h"

namespace rocks {

Result<void> ReadStaticMeshLodGeometry(const StaticMeshRenderLod& lod, Span<const uint8> data,
                                       Array<Vec3>& positions, Array<uint32>& indices) noexcept {
    positions.Clear();
    indices.Clear();
    const mesh_render_lod::LodReader reader(lod, data);
    if (auto reserved = positions.TryReserve(lod.vertexCount); !reserved) {
        return reserved;
    }

    if (auto reserved = indices.TryReserve(reader.IndexCount()); !reserved) {
        return reserved;
    }

    // 용량을 앞에서 잡았으므로 실패하지 않는다.
    for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        (void)positions.TryPushBack(reader.Position(vertex));
    }

    for (usize index = 0; index < reader.IndexCount(); ++index) {
        (void)indices.TryPushBack(reader.Index(index));
    }

    return Result<void>::Success();
}

} // namespace rocks
