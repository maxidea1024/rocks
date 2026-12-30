#include "BakeTextureSampler.h"

#include <Texture/TextureSource.h>

namespace rocks::bake_texture {

BakeTextureFilter BakeFilterOf(TextureSamplerFilter filter) noexcept {
    switch (filter) {
    case TextureSamplerFilter::Point:
        return BakeTextureFilter::Point;
    case TextureSamplerFilter::Bilinear:
    case TextureSamplerFilter::AnisotropicPoint:
        return BakeTextureFilter::Bilinear;
    case TextureSamplerFilter::Trilinear:
    case TextureSamplerFilter::AnisotropicLinear:
        break;
    }

    return BakeTextureFilter::Trilinear;
}

LinearColor BakeBorderColor(TextureBorderColor color, graphics::PixelFormat format) noexcept {
    const float level = color == TextureBorderColor::OpaqueWhite ? 1.0f : 0.0f;
    const float alpha = color == TextureBorderColor::TransparentBlack ? 0.0f : 1.0f;
    const uint8 channels = graphics::GetPixelFormatInfo(format).channels;
    const auto stored = [channels](graphics::PixelChannel channel) noexcept {
        return (channels & static_cast<uint8>(channel)) != 0;
    };
    return LinearColor(level, stored(graphics::PixelChannel::G) ? level : 0.0f,
                       stored(graphics::PixelChannel::B) ? level : 0.0f,
                       stored(graphics::PixelChannel::A) ? alpha : 1.0f);
}

BakeTextureSampler MakeBakeTextureSampler(const TextureSamplerSettings& settings,
                                          graphics::PixelFormat format) noexcept {
    BakeTextureSampler sampler;
    sampler.filter = BakeFilterOf(settings.filter);
    sampler.addressU = settings.addressU;
    sampler.addressV = settings.addressV;
    sampler.addressW = settings.addressW;
    sampler.border = BakeBorderColor(settings.borderColor, format);
    return sampler;
}

BakeTextureSampler SharedBakeTextureSampler(TextureAddress address) noexcept {
    BakeTextureSampler sampler;
    sampler.filter = BakeTextureFilter::Bilinear;
    sampler.addressU = address;
    sampler.addressV = address;
    sampler.addressW = address;
    return sampler;
}

} // namespace rocks::bake_texture
