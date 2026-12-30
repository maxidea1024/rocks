#include "BakeMaterialWarpTexture.h"

#include <IgnisCore/Texture/BakeCube.h>

#include <Core/Math/MathUtility.h>
#include <Texture/TextureSource.h>

namespace rocks::bake_material_warp {

namespace warp_texture_file {

namespace {

using material::IrTextureKind;

constexpr uint32 ColorChannels = 4;
// 의사 난수 섞기 상수다(32 bit 정수 hash).
constexpr uint32 TexelPrime = 0x9E3779B1u;
constexpr uint32 MixMultiplier = 0x7FEB352Du;
constexpr uint32 MixShift = 15;
// texel 값의 bit 수와 배율이다(1 / 256 배수).
constexpr uint32 ValueShift = 24;
constexpr float ValueScale = 1.0f / 256.0f;

float TexelValue(uint32 seed, usize index) noexcept {
    uint32 value = seed ^ (static_cast<uint32>(index) * TexelPrime);
    value ^= value >> MixShift;
    value *= MixMultiplier;
    value ^= value >> MixShift;
    return static_cast<float>(value >> ValueShift) * ValueScale;
}

uint32 SlicesOf(const WarpTexture& description) noexcept {
    switch (description.kind) {
    case IrTextureKind::TextureCube:
        return bake_texture::BakeCubeFaces;
    case IrTextureKind::TextureCubeArray:
        return bake_texture::BakeCubeFaces * description.layers;
    case IrTextureKind::Texture2DArray:
        return description.layers;
    default:
        break;
    }

    return 1;
}

graphics::PixelFormat FormatOf(const WarpTexture& description) noexcept {
    return description.singleChannel ? graphics::PixelFormat::R32Float
                                     : graphics::PixelFormat::RGBA32Float;
}

graphics::TextureDimension DimensionOf(IrTextureKind kind) noexcept {
    switch (kind) {
    case IrTextureKind::TextureCube:
        return graphics::TextureDimension::TextureCube;
    case IrTextureKind::TextureCubeArray:
        return graphics::TextureDimension::TextureCubeArray;
    case IrTextureKind::Texture2DArray:
        return graphics::TextureDimension::Texture2DArray;
    case IrTextureKind::Texture3D:
        return graphics::TextureDimension::Texture3D;
    default:
        break;
    }

    return graphics::TextureDimension::Texture2D;
}

// 두 열거형은 같은 순서의 같은 값이다(Texture 모듈이 GraphicsTypes를 따라 정했다).
static_assert(static_cast<uint32>(TextureSamplerFilter::AnisotropicLinear) ==
              static_cast<uint32>(graphics::Filter::AnisotropicLinear));
static_assert(static_cast<uint32>(TextureAddress::Border) ==
              static_cast<uint32>(graphics::AddressMode::Border));
static_assert(static_cast<uint32>(TextureBorderColor::OpaqueWhite) ==
              static_cast<uint32>(graphics::BorderColor::OpaqueWhite));

} // namespace

} // namespace warp_texture_file

Result<void> MakeWarpBakeTexture(const WarpTexture& description, uint32 seed,
                                 bake_texture::BakeTexture& out) noexcept {
    using namespace warp_texture_file;
    out.kind = description.kind;
    out.slices = SlicesOf(description);
    out.mips.Clear();
    out.texels.Clear();

    TextureSamplerSettings settings;
    settings.filter = description.filter;
    settings.addressU = description.address;
    settings.addressV = description.address;
    settings.addressW = description.address;
    settings.borderColor = description.border;
    out.sampler = bake_texture::MakeBakeTextureSampler(settings, FormatOf(description));

    usize value = 0;
    for (uint32 level = 0; level < description.mips; ++level) {
        bake_texture::BakeTextureMip mip;
        mip.sizeX = math::Max(description.sizeX >> level, 1u);
        mip.sizeY = math::Max(description.sizeY >> level, 1u);
        mip.sizeZ = math::Max(description.depth >> level, 1u);
        mip.firstTexel = out.texels.Size();
        if (auto pushed = out.mips.TryPushBack(mip); !pushed) {
            return pushed;
        }

        const usize count = static_cast<usize>(mip.sizeX) * mip.sizeY * mip.sizeZ * out.slices;
        for (usize texel = 0; texel < count; ++texel) {
            float channels[ColorChannels];
            for (float& channel : channels) {
                channel = TexelValue(seed, value++);
            }

            const LinearColor color =
                description.singleChannel
                    ? LinearColor(channels[0], 0.0f, 0.0f, 1.0f)
                    : LinearColor(channels[0], channels[1], channels[2], channels[3]);
            if (auto pushed = out.texels.TryPushBack(color); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<graphics::TextureHandle>
CreateWarpTexture(Allocator& allocator, graphics::Device& device, const WarpTexture& description,
                  const bake_texture::BakeTexture& texels) noexcept {
    using namespace warp_texture_file;
    // 장치 배치도 mip 순, slice(깊이) 순, 행 우선이라 순서를 바꾸지 않는다.
    Array<float> values(allocator);
    const uint32 channels = description.singleChannel ? 1 : ColorChannels;
    const usize first = texels.mips[description.missingMips].firstTexel;
    const Span<const LinearColor> uploaded =
        texels.texels.View().Slice(first, texels.texels.Size() - first);
    if (auto reserved = values.TryReserve(uploaded.Size() * channels); !reserved) {
        return Result<graphics::TextureHandle>::Failure(reserved.Error());
    }

    for (const LinearColor& texel : uploaded) {
        const float components[ColorChannels] = {texel.r, texel.g, texel.b, texel.a};
        for (uint32 channel = 0; channel < channels; ++channel) {
            (void)values.TryPushBack(components[channel]);
        }
    }

    graphics::TextureDesc desc;
    desc.dimension = DimensionOf(description.kind);
    desc.width = math::Max(description.sizeX >> description.missingMips, 1u);
    desc.height = math::Max(description.sizeY >> description.missingMips, 1u);
    desc.depth = math::Max(description.depth >> description.missingMips, 1u);
    desc.arraySize = description.layers;
    desc.format = FormatOf(description);
    desc.mipLevels = description.mips - description.missingMips;
    desc.sampler.filter = static_cast<graphics::Filter>(description.filter);
    desc.sampler.addressU = static_cast<graphics::AddressMode>(description.address);
    desc.sampler.addressV = desc.sampler.addressU;
    desc.sampler.addressW = desc.sampler.addressU;
    desc.sampler.borderColor = static_cast<graphics::BorderColor>(description.border);
    return device.CreateTexture(desc,
                                Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                                  values.Size() * sizeof(float)));
}

graphics::SamplerDesc WarpSharedSampler(graphics::AddressMode address) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Bilinear;
    desc.addressU = address;
    desc.addressV = address;
    desc.addressW = address;
    return desc;
}

} // namespace rocks::bake_material_warp
