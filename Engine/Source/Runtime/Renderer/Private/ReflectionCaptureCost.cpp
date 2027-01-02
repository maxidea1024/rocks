#include <Renderer/ReflectionCaptureCost.h>

#include <Renderer/RenderMeshTable.h>
#include <Renderer/Renderer.h>

namespace rocks::render {

RenderPath ReflectionCaptureRenderPath(Span<const RenderViewResult> packetViews,
                                       bool drawsPolyte) noexcept {
    if (!drawsPolyte) {
        return RenderPath::ForwardPlus;
    }

    for (const RenderViewResult& view : packetViews) {
        if (view.view.renderPath == RenderPath::Deferred) {
            return RenderPath::Deferred;
        }
    }

    return packetViews.IsEmpty() ? RenderPath::Deferred : RenderPath::ForwardPlus;
}

uint64 CountBatchTriangles(Span<const InstanceBatch> batches,
                           const RenderMeshTable& meshes) noexcept {
    uint64 triangles = 0;
    for (const InstanceBatch& batch : batches) {
        const RenderMesh* const mesh = meshes.Find(batch.mesh);
        if (mesh == nullptr || batch.section >= mesh->sections.Size()) {
            continue;
        }

        triangles += uint64{mesh->sections[batch.section].indexCount / 3} * batch.count;
    }

    return triangles;
}

} // namespace rocks::render
