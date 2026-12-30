#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>

namespace rocks {

Result<graphics::TextureDesc> MakeRenderTargetDeviceDesc(const RenderTargetTextureDesc& desc,
                                                         const graphics::Device& device) noexcept {
    using graphics::PixelFormatCaps;
    using graphics::TextureUsage;
    using Desc = Result<graphics::TextureDesc>;
    graphics::TextureDesc out;
    if (CheckRenderTargetDesc(desc) != RenderTargetTextureIssue::None ||
        !MakePlatformSampler(desc.sampler, out.sampler)) {
        return Desc::Failure(ErrorCode::InvalidArgument);
    }

    out.dimension = GraphicsTextureDimension(desc.dimension);
    out.width = desc.sizeX;
    out.height = desc.sizeY;
    out.depth = desc.sizeZ;
    out.arraySize = desc.slices;
    out.format = RenderTargetPixelFormat(desc.format);
    out.mipLevels = RenderTargetMipCount(desc);
    out.usage = TextureUsage::RenderTarget;
    const graphics::DeviceCaps& caps = device.Caps();
    const PixelFormatCaps formatCaps = device.GetPixelFormatCaps(out.format);
    const bool mipsByCompute =
        out.mipLevels > 1 && caps.features.computeShaders &&
        graphics::HasPixelFormatCaps(formatCaps, PixelFormatCaps::StorageWrite);
    if (desc.supportsStorage || mipsByCompute) {
        out.usage = out.usage | TextureUsage::Storage;
    }

    PixelFormatCaps required = graphics::RequiredPixelFormatCaps(out);
    if (desc.supportsStorage && IsIntegerRenderTargetFormat(desc.format)) {
        required = required | PixelFormatCaps::StorageAtomic;
    }

    if (!graphics::HasPixelFormatCaps(formatCaps, required) ||
        !graphics::CheckTextureLimits(caps, out)) {
        return Desc::Failure(ErrorCode::UnsupportedCapability);
    }

    return Desc::Success(out);
}

bool CanFilterRenderTarget(const RenderTargetTextureDesc& desc,
                           const graphics::Device& device) noexcept {
    return IsIntegerRenderTargetFormat(desc.format) ||
           desc.sampler.filter == TextureSamplerFilter::Point ||
           graphics::HasPixelFormatCaps(
               device.GetPixelFormatCaps(RenderTargetPixelFormat(desc.format)),
               graphics::PixelFormatCaps::Filterable);
}

render::MipGenerationFilter RenderTargetMipFilter(TextureFilter filter) noexcept {
    return filter == TextureFilter::Nearest ? render::MipGenerationFilter::Nearest
                                            : render::MipGenerationFilter::Average;
}

} // namespace rocks
