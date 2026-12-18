#include <Renderer/HeterogeneousVolumeShadowGpu.h>

#include <Core/Containers/Span.h>

namespace rocks::render {

namespace {

// clear 값 (65504, 0, 1, 1)의 RGBA16Float 비트다(little endian — 0x7BFF, 0x0000, 0x3C00, 0x3C00).
constexpr uint8 HeterogeneousVolumeShadowClearTexel[] = {0xFF, 0x7B, 0x00, 0x00,
                                                         0x00, 0x3C, 0x00, 0x3C};
// 빈 AVSM 버퍼(uint 넷 — indirection 한 칸 0)다.
constexpr uint8 HeterogeneousVolumeShadowAvsmEmptyBytes[16] = {};

} // namespace

graphics::SamplerDesc HeterogeneousVolumeShadowMapSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<GraphTexture> CreateHeterogeneousVolumeShadowMapEmpty(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = 1;
    desc.format = HeterogeneousVolumeShadowMapFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "HeterogeneousVolumeShadowMapsEmpty");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0,
                                Span<const uint8>(HeterogeneousVolumeShadowClearTexel,
                                                  sizeof(HeterogeneousVolumeShadowClearTexel)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphBufferView> CreateHeterogeneousVolumeShadowAvsmEmpty(RenderGraph& graph) noexcept {
    graphics::BufferDesc desc;
    desc.size = sizeof(HeterogeneousVolumeShadowAvsmEmptyBytes);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, "HeterogeneousVolumeShadowAvsmEmpty");
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(), Span<const uint8>(HeterogeneousVolumeShadowAvsmEmptyBytes,
                                              sizeof(HeterogeneousVolumeShadowAvsmEmptyBytes)));
        !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::R32Uint;
    view.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(buffer.Value(), view);
}

} // namespace rocks::render
