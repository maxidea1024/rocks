#include <Renderer/VirtualShadowReads.h>

#include "EngineComputeDispatch.h"

#include <Core/Containers/Span.h>

namespace rocks::render {

Result<VirtualShadowReads> CreateEmptyVirtualShadowReads(RenderGraph& graph) noexcept {
    const auto pages =
        engine_compute::UploadRawBuffer(graph, Span<const uint8>(), "NoVirtualShadowPages");
    if (!pages) {
        return Result<VirtualShadowReads>::Failure(pages.Error());
    }

    return Result<VirtualShadowReads>::Success(VirtualShadowReads{pages.Value(), GraphTexture{}});
}

void DeclareVirtualShadowReads(const VirtualShadowReads& reads, graphics::ResourceAccess access,
                               GraphPassAccesses& accesses) noexcept {
    accesses.BufferView(reads.pages, access);
    if (!reads.pool.IsNull()) {
        accesses.Texture(reads.pool, access);
    }
}

} // namespace rocks::render
