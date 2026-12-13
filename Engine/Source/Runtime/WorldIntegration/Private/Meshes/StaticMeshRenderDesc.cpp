#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>

#include "MeshRenderDescCommon.h"

namespace rocks {

Result<void> MakeStaticMeshRenderDesc(const StaticMeshRenderLod& lod, render::RenderBufferRef bulk,
                                      const MeshBounds& bounds,
                                      StaticMeshRenderStreams& out) noexcept {
    uint32 count = 0;
    if (auto filled =
            mesh_render_desc::FillCommon(lod, bulk, bounds, out.streams, count, out.sections,
                                         out.sectionMaterialIndices, out.desc);
        !filled) {
        return filled;
    }

    out.desc.streams = Span<const render::RenderVertexStreamDesc>(out.streams, count);
    return Result<void>::Success();
}

} // namespace rocks
