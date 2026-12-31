#include <Renderer/VirtualShadowReads.h>

#include "EngineComputeDispatch.h"

#include <Core/Containers/Span.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

Result<VirtualShadowReads> CreateEmptyVirtualShadowReads(RenderGraph& graph) noexcept {
    const auto pages =
        engine_compute::UploadRawBuffer(graph, Span<const uint8>(), "NoVirtualShadowPages");
    if (!pages) {
        return Result<VirtualShadowReads>::Failure(pages.Error());
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = virtual_shadow_layout::VirtualShadowPoolLayers;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Sampled;
    const auto pool = graph.CreateTexture(desc, "NoVirtualShadowPool");
    if (!pool) {
        return Result<VirtualShadowReads>::Failure(pool.Error());
    }

    const uint8 empty[virtual_shadow_layout::VirtualShadowPoolLayers * sizeof(uint32)] = {};
    if (auto uploaded = graph.UploadTexture(pool.Value(), 0, Span<const uint8>(empty)); !uploaded) {
        return Result<VirtualShadowReads>::Failure(uploaded.Error());
    }

    return Result<VirtualShadowReads>::Success(VirtualShadowReads{pages.Value(), pool.Value()});
}

void DeclareVirtualShadowReads(const VirtualShadowReads& reads, graphics::ResourceAccess access,
                               GraphPassAccesses& accesses) noexcept {
    accesses.BufferView(reads.pages, access).Texture(reads.pool, access);
}

} // namespace rocks::render
