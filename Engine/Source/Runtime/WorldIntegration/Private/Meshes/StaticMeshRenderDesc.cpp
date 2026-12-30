#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>

#include <Base/Endian.h>
#include <Mesh/Common/MeshCluster.h>
#include <Platform/Memory.h>

#include "MeshRenderDescCommon.h"

namespace rocks {

static_assert(MeshClusterTriangles == render::RenderMeshClusterTriangles,
              "cooked triangle clusters and render mesh clusters must have the same size");

Result<void> MakeStaticMeshRenderDesc(const StaticMeshRenderLod& lod, render::RenderBufferRef bulk,
                                      const MeshBounds& bounds,
                                      StaticMeshRenderStreams& out) noexcept {
    uint32 count = 0;
    out.clusters.Clear();
    if (auto filled =
            mesh_render_desc::FillCommon(lod, bulk, bounds, out.streams, count, out.sections,
                                         out.sectionMaterialIndices, out.desc);
        !filled) {
        return filled;
    }

    out.desc.streams = Span<const render::RenderVertexStreamDesc>(out.streams, count);
    return Result<void>::Success();
}

Result<void> MakeStaticMeshRenderClusters(const StaticMeshRenderLod& lod, Span<const uint8> bytes,
                                          StaticMeshRenderStreams& out) noexcept {
    out.clusters.Clear();
    out.desc.clusters = {};
    const MeshRenderStream& stream = lod.clusters;
    if (stream.byteSize == 0) {
        return Result<void>::Success();
    }

    if (stream.byteSize % MeshClusterBytes != 0 || stream.byteSize > bytes.Size() ||
        stream.offset > bytes.Size() - stream.byteSize) {
        return mesh_render_desc::Invalid();
    }

    const usize count = static_cast<usize>(stream.byteSize / MeshClusterBytes);
    if (auto reserved = out.clusters.TryReserve(count); !reserved) {
        return reserved;
    }

    const uint8* next = bytes.Data() + stream.offset;
    const auto read = [&next]() noexcept {
        const float value = platform::BitCast<float>(LoadLittleEndian<uint32>(next));
        next += sizeof(uint32);
        return value;
    };
    for (usize index = 0; index < count; ++index) {
        render::RenderMeshCluster cluster;
        cluster.min.x = read();
        cluster.min.y = read();
        cluster.min.z = read();
        cluster.max.x = read();
        cluster.max.y = read();
        cluster.max.z = read();
        (void)out.clusters.TryPushBack(cluster);
    }

    out.desc.clusters = out.clusters.View();
    return Result<void>::Success();
}

} // namespace rocks
