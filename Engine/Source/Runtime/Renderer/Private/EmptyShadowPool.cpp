#include "EmptyShadowPool.h"

#include "EngineComputeDispatch.h"

#include <Core/Containers/Span.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

Result<const VirtualShadowDrawParameters*> CreateEmptyShadowPool(RenderGraph& graph) noexcept {
    using Out = Result<const VirtualShadowDrawParameters*>;
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = virtual_shadow_layout::VirtualShadowPoolLayers;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    graphics::TextureViewDesc viewDesc;
    viewDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    viewDesc.mipCount = 1;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto* const parameters = graph.AllocateParameters<VirtualShadowDrawParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const auto words =
        engine_compute::UploadRawBuffer(graph, Span<const uint8>(), "NoVirtualShadowMaps");
    if (!words) {
        return Out::Failure(words.Error());
    }

    const auto texture = graph.CreateTexture(desc, "NoVirtualShadowDepths");
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    const auto depths = graph.CreateTextureView(texture.Value(), viewDesc);
    if (!depths) {
        return Out::Failure(depths.Error());
    }

    parameters->virtualShadowMaps.view = words.Value();
    parameters->virtualShadowTable.view = words.Value();
    parameters->virtualShadowDepths.view = depths.Value();
    return Out::Success(parameters);
}

void DeclareShadowPool(const VirtualShadowDrawParameters& pool,
                       GraphPassAccesses& accesses) noexcept {
    accesses.BufferView(pool.virtualShadowMaps.view, graphics::ResourceAccess::SrvGraphics)
        .BufferView(pool.virtualShadowTable.view, graphics::ResourceAccess::SrvGraphics)
        .TextureView(pool.virtualShadowDepths.view, graphics::ResourceAccess::UavGraphics);
}

} // namespace rocks::render
