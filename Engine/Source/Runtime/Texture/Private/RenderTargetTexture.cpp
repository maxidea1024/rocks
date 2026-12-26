#include <GraphicsTypes/TextureDimension.h>
#include <Object/TypeRegistry.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>

// render target 에셋의 값 규칙이다(Docs/Design/RenderTargetTexture.ko.md 4장).
namespace rocks {

namespace {

// 차원마다 한 변의 상한이다.
uint32 MaxSideOf(TextureDimension dimension) noexcept {
    return dimension == TextureDimension::Volume ? RenderTargetTextureMaxVolumeSize
                                                 : RenderTargetTextureMaxSize;
}

uint32 ClampSide(uint32 value, uint32 maximum) noexcept {
    return value == 0 ? 1 : (value > maximum ? maximum : value);
}

bool SideFits(uint32 value, uint32 maximum) noexcept {
    return value != 0 && value <= maximum;
}

// 차원이 크기·층 칸과 맞고 상한 안인지다.
bool SizeFits(const RenderTargetTextureDesc& desc) noexcept {
    const uint32 maximum = MaxSideOf(desc.dimension);
    if (!SideFits(desc.sizeX, maximum) || !SideFits(desc.sizeY, maximum)) {
        return false;
    }

    switch (desc.dimension) {
    case TextureDimension::Texture2D:
        return desc.sizeZ == 1 && desc.slices == 1;
    case TextureDimension::Texture2DArray:
        return desc.sizeZ == 1 && SideFits(desc.slices, RenderTargetTextureMaxSlices);
    case TextureDimension::TextureCube:
        return desc.sizeX == desc.sizeY && desc.sizeZ == 1 && desc.slices == 1;
    case TextureDimension::Volume:
        return SideFits(desc.sizeZ, maximum) && desc.slices == 1;
    case TextureDimension::TextureCubeArray:
        break;
    }

    return false;
}

} // namespace

graphics::PixelFormat RenderTargetPixelFormat(RenderTargetTextureFormat format) noexcept {
    using graphics::PixelFormat;
    switch (format) {
    case RenderTargetTextureFormat::R8:
        return PixelFormat::R8Unorm;
    case RenderTargetTextureFormat::RG8:
        return PixelFormat::RG8Unorm;
    case RenderTargetTextureFormat::RGBA8:
        return PixelFormat::RGBA8Unorm;
    case RenderTargetTextureFormat::RGBA8Srgb:
        return PixelFormat::RGBA8UnormSrgb;
    case RenderTargetTextureFormat::R16Float:
        return PixelFormat::R16Float;
    case RenderTargetTextureFormat::RG16Float:
        return PixelFormat::RG16Float;
    case RenderTargetTextureFormat::RGBA16Float:
        return PixelFormat::RGBA16Float;
    case RenderTargetTextureFormat::R32Float:
        return PixelFormat::R32Float;
    case RenderTargetTextureFormat::RG32Float:
        return PixelFormat::RG32Float;
    case RenderTargetTextureFormat::RGBA32Float:
        return PixelFormat::RGBA32Float;
    case RenderTargetTextureFormat::RGB10A2:
        return PixelFormat::RGB10A2Unorm;
    case RenderTargetTextureFormat::R32Sint:
        return PixelFormat::R32Sint;
    case RenderTargetTextureFormat::R32Uint:
        return PixelFormat::R32Uint;
    }

    return PixelFormat::Unknown;
}

const char* RenderTargetTextureIssueName(RenderTargetTextureIssue issue) noexcept {
    switch (issue) {
    case RenderTargetTextureIssue::None:
        return "None";
    case RenderTargetTextureIssue::Size:
        return "Size";
    case RenderTargetTextureIssue::Value:
        return "Value";
    case RenderTargetTextureIssue::SrgbStorage:
        return "SrgbStorage";
    case RenderTargetTextureIssue::IntegerMips:
        return "IntegerMips";
    }

    return "Unknown";
}

RenderTargetTextureIssue CheckRenderTargetDesc(const RenderTargetTextureDesc& desc) noexcept {
    if (!SizeFits(desc)) {
        return RenderTargetTextureIssue::Size;
    }

    if (RenderTargetPixelFormat(desc.format) == graphics::PixelFormat::Unknown ||
        desc.mipsFilter > TextureFilter::Trilinear) {
        return RenderTargetTextureIssue::Value;
    }

    if (desc.supportsStorage && desc.format == RenderTargetTextureFormat::RGBA8Srgb) {
        return RenderTargetTextureIssue::SrgbStorage;
    }

    if (desc.autoGenerateMips && IsIntegerRenderTargetFormat(desc.format)) {
        return RenderTargetTextureIssue::IntegerMips;
    }

    return RenderTargetTextureIssue::None;
}

uint32 RenderTargetMipCount(const RenderTargetTextureDesc& desc) noexcept {
    if (!desc.autoGenerateMips) {
        return 1;
    }

    uint32 longest = desc.sizeX > desc.sizeY ? desc.sizeX : desc.sizeY;
    if (desc.dimension == TextureDimension::Volume && desc.sizeZ > longest) {
        longest = desc.sizeZ;
    }

    uint32 count = 1;
    while (longest > 1) {
        longest >>= 1;
        ++count;
    }

    return count;
}

bool SameRenderTargetStorage(const RenderTargetTextureDesc& left,
                             const RenderTargetTextureDesc& right) noexcept {
    return left.dimension == right.dimension && left.sizeX == right.sizeX &&
           left.sizeY == right.sizeY && left.sizeZ == right.sizeZ && left.slices == right.slices &&
           left.format == right.format && left.supportsStorage == right.supportsStorage &&
           RenderTargetMipCount(left) == RenderTargetMipCount(right);
}

RenderTargetShape RenderTargetShapeOf(const RenderTargetTextureDesc& desc) noexcept {
    RenderTargetShape shape;
    shape.sizeX = desc.sizeX;
    shape.sizeY = desc.sizeY;
    shape.sizeZ = desc.sizeZ;
    shape.slices = desc.slices;
    shape.format = desc.format;
    shape.autoGenerateMips = desc.autoGenerateMips;
    return shape;
}

void ApplyRenderTargetShape(const RenderTargetShape& shape,
                            RenderTargetTextureDesc& desc) noexcept {
    desc.sizeX = shape.sizeX;
    desc.sizeY = shape.sizeY;
    desc.sizeZ = shape.sizeZ;
    desc.slices = shape.slices;
    desc.format = shape.format;
    desc.autoGenerateMips = shape.autoGenerateMips;
}

bool RenderTargetDimensionOf(const TypeLease& type, TextureDimension& dimension) noexcept {
    if (type.IsA(TypeIdOf<RenderTargetTexture2D>())) {
        dimension = TextureDimension::Texture2D;
    } else if (type.IsA(TypeIdOf<RenderTargetTexture2DArray>())) {
        dimension = TextureDimension::Texture2DArray;
    } else if (type.IsA(TypeIdOf<RenderTargetTextureCube>())) {
        dimension = TextureDimension::TextureCube;
    } else if (type.IsA(TypeIdOf<RenderTargetVolumeTexture>())) {
        dimension = TextureDimension::Volume;
    } else {
        return false;
    }

    return true;
}

RenderTargetTextureDesc ReadRenderTargetDesc(const RenderTargetTexture& texture,
                                             TextureDimension dimension) noexcept {
    RenderTargetTextureDesc desc;
    desc.dimension = dimension;
    desc.format = texture.targetFormat;
    desc.clearColor = texture.clearColor;
    desc.supportsStorage = texture.supportsStorage;
    desc.autoGenerateMips = texture.autoGenerateMips;
    desc.mipsFilter = texture.mipsFilter;
    desc.sampler = texture.platformData.sampler;
    switch (dimension) {
    case TextureDimension::Texture2D: {
        const auto& typed = static_cast<const RenderTargetTexture2D&>(texture);
        desc.sizeX = typed.sizeX;
        desc.sizeY = typed.sizeY;
        break;
    }
    case TextureDimension::Texture2DArray: {
        const auto& typed = static_cast<const RenderTargetTexture2DArray&>(texture);
        desc.sizeX = typed.sizeX;
        desc.sizeY = typed.sizeY;
        desc.slices = typed.slices;
        break;
    }
    case TextureDimension::TextureCube: {
        const auto& typed = static_cast<const RenderTargetTextureCube&>(texture);
        desc.sizeX = typed.sizeX;
        desc.sizeY = typed.sizeX;
        break;
    }
    case TextureDimension::Volume: {
        const auto& typed = static_cast<const RenderTargetVolumeTexture&>(texture);
        desc.sizeX = typed.sizeX;
        desc.sizeY = typed.sizeY;
        desc.sizeZ = typed.sizeZ;
        break;
    }
    case TextureDimension::TextureCubeArray:
        break;
    }

    return desc;
}

void ReadRenderTargetAddress(const RenderTargetTexture& texture, TextureDimension dimension,
                             TextureSamplerSettings& sampler) noexcept {
    sampler.addressU = TextureAddress::Clamp;
    sampler.addressV = TextureAddress::Clamp;
    sampler.addressW = TextureAddress::Clamp;
    if (dimension == TextureDimension::Texture2D) {
        const auto& typed = static_cast<const RenderTargetTexture2D&>(texture);
        sampler.addressU = typed.addressX;
        sampler.addressV = typed.addressY;
    } else if (dimension == TextureDimension::Texture2DArray) {
        const auto& typed = static_cast<const RenderTargetTexture2DArray&>(texture);
        sampler.addressU = typed.addressX;
        sampler.addressV = typed.addressY;
    }
}

uint64 RenderTargetBytes(const RenderTargetTextureDesc& desc) noexcept {
    if (!SizeFits(desc) || RenderTargetPixelFormat(desc.format) == graphics::PixelFormat::Unknown) {
        return 0;
    }

    const uint64 layers =
        desc.dimension == TextureDimension::TextureCube ? graphics::CubeFaceCount : desc.slices;
    return graphics::MipChainBytes(RenderTargetPixelFormat(desc.format), desc.sizeX, desc.sizeY,
                                   desc.sizeZ, RenderTargetMipCount(desc)) *
           layers;
}

void NormalizeRenderTargetSettings(RenderTargetTexture& texture,
                                   TextureDimension dimension) noexcept {
    texture.srgb = texture.targetFormat == RenderTargetTextureFormat::RGBA8Srgb ? 1 : 0;
    const uint32 maximum = MaxSideOf(dimension);
    switch (dimension) {
    case TextureDimension::Texture2D: {
        auto& typed = static_cast<RenderTargetTexture2D&>(texture);
        typed.sizeX = ClampSide(typed.sizeX, maximum);
        typed.sizeY = ClampSide(typed.sizeY, maximum);
        return;
    }
    case TextureDimension::Texture2DArray: {
        auto& typed = static_cast<RenderTargetTexture2DArray&>(texture);
        typed.sizeX = ClampSide(typed.sizeX, maximum);
        typed.sizeY = ClampSide(typed.sizeY, maximum);
        typed.slices = ClampSide(typed.slices, RenderTargetTextureMaxSlices);
        return;
    }
    case TextureDimension::TextureCube: {
        auto& typed = static_cast<RenderTargetTextureCube&>(texture);
        typed.sizeX = ClampSide(typed.sizeX, maximum);
        return;
    }
    case TextureDimension::Volume: {
        auto& typed = static_cast<RenderTargetVolumeTexture&>(texture);
        typed.sizeX = ClampSide(typed.sizeX, maximum);
        typed.sizeY = ClampSide(typed.sizeY, maximum);
        typed.sizeZ = ClampSide(typed.sizeZ, maximum);
        return;
    }
    case TextureDimension::TextureCubeArray:
        return;
    }
}

} // namespace rocks
