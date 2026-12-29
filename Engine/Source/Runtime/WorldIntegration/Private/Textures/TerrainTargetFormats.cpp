#include <WorldIntegration/Textures/TerrainTargetFormats.h>

namespace rocks {

bool CanHoldTerrainHeights(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept {
    using graphics::PixelFormat;
    switch (format) {
    case PixelFormat::RGBA8Unorm:
        return channels == TerrainHeightChannels::RedGreen;
    case PixelFormat::RGBA16Float:
    case PixelFormat::RGBA32Float:
    case PixelFormat::R32Float:
        return true;
    default:
        return false;
    }
}

bool StoresTerrainHeightInRed(graphics::PixelFormat format,
                              TerrainHeightChannels channels) noexcept {
    return channels == TerrainHeightChannels::Red || format == graphics::PixelFormat::R32Float;
}

uint32 TerrainWeightChannels(graphics::PixelFormat format) noexcept {
    using graphics::PixelFormat;
    switch (format) {
    case PixelFormat::R8Unorm:
    case PixelFormat::R16Float:
    case PixelFormat::R32Float:
        return 1;
    case PixelFormat::RG8Unorm:
    case PixelFormat::RG16Float:
    case PixelFormat::RG32Float:
        return 2;
    case PixelFormat::RGBA8Unorm:
    case PixelFormat::RGBA16Float:
    case PixelFormat::RGBA32Float:
        return 4;
    default:
        return 0;
    }
}

} // namespace rocks
