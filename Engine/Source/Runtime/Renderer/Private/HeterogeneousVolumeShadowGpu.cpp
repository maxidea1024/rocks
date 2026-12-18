#include <Renderer/HeterogeneousVolumeShadowGpu.h>

#include <Core/Containers/Span.h>

namespace rocks::render {

namespace {

// clear 값 (65504, 0, 1, 1)의 RGBA16Float 비트다(little endian — 0x7BFF, 0x0000, 0x3C00, 0x3C00).
constexpr uint8 HeterogeneousVolumeShadowClearTexel[] = {0xFF, 0x7B, 0x00, 0x00,
                                                         0x00, 0x3C, 0x00, 0x3C};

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

} // namespace rocks::render
