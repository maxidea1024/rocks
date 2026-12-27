#include <Renderer/RuntimeVirtualTextureLayout.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>

// 런타임 가상 텍스처를 담는 형식이다(Docs/Design/VirtualTexture 2.4절, UE
// URuntimeVirtualTexture::GetLayerFormat).
namespace rocks::render {

namespace {

using graphics::PixelFormat;
using graphics::PixelFormatCaps;

// layer 하나를 압축하는 모양이다.
enum class LayerBlock : uint8 {
    Rgb,
    Rgba,
    R,
    Rg,
};

struct LayerRule {
    LayerBlock block = LayerBlock::Rgb;
    bool srgb = false;
};

struct ContentRule {
    LayerRule layers[VirtualTextureMaxLayers];
    // 압축하지 않을 때 16 bit 값 하나로 담는다.
    bool height = false;
    // 압축을 켜도 압축하지 않는다.
    bool uncompressed = false;
};

ContentRule RuleOf(VirtualTextureContent content) noexcept {
    ContentRule rule;
    switch (content) {
    case VirtualTextureContent::BaseColor:
        rule.layers[0] = {LayerBlock::Rgb, true};
        break;
    case VirtualTextureContent::Mask4:
        rule.layers[0] = {LayerBlock::Rgba, false};
        break;
    case VirtualTextureContent::BaseColorNormalRoughness:
        rule.layers[0] = {LayerBlock::Rgb, false};
        rule.layers[1] = {LayerBlock::Rgba, false};
        break;
    case VirtualTextureContent::BaseColorNormalSpecular:
        rule.layers[0] = {LayerBlock::Rgba, true};
        rule.layers[1] = {LayerBlock::Rgba, false};
        break;
    case VirtualTextureContent::BaseColorNormalSpecularYCoCg:
        rule.layers[0] = {LayerBlock::Rgba, false};
        rule.layers[1] = {LayerBlock::Rg, false};
        rule.layers[2] = {LayerBlock::Rgb, false};
        break;
    case VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg:
        rule.layers[0] = {LayerBlock::Rgba, false};
        rule.layers[1] = {LayerBlock::Rg, false};
        rule.layers[2] = {LayerBlock::Rgba, false};
        break;
    case VirtualTextureContent::WorldHeight:
        rule.layers[0] = {LayerBlock::R, false};
        rule.height = true;
        rule.uncompressed = true;
        break;
    case VirtualTextureContent::Displacement:
        rule.layers[0] = {LayerBlock::R, false};
        rule.height = true;
        break;
    }

    return rule;
}

PixelFormat BcFormat(const LayerRule& rule) noexcept {
    switch (rule.block) {
    case LayerBlock::Rgb:
        return rule.srgb ? PixelFormat::BC1UnormSrgb : PixelFormat::BC1Unorm;
    case LayerBlock::Rgba:
        return rule.srgb ? PixelFormat::BC3UnormSrgb : PixelFormat::BC3Unorm;
    case LayerBlock::R:
        return PixelFormat::BC4Unorm;
    case LayerBlock::Rg:
        return PixelFormat::BC5Unorm;
    }

    return PixelFormat::Unknown;
}

PixelFormat EtcFormat(const LayerRule& rule) noexcept {
    switch (rule.block) {
    case LayerBlock::Rgb:
        return rule.srgb ? PixelFormat::ETC2RGB8UnormSrgb : PixelFormat::ETC2RGB8Unorm;
    case LayerBlock::Rgba:
        return rule.srgb ? PixelFormat::ETC2RGBA8UnormSrgb : PixelFormat::ETC2RGBA8Unorm;
    case LayerBlock::R:
        return PixelFormat::EACR11Unorm;
    case LayerBlock::Rg:
        return PixelFormat::EACRG11Unorm;
    }

    return PixelFormat::Unknown;
}

bool Has(const graphics::Device& device, PixelFormat format, PixelFormatCaps caps) noexcept {
    return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format), caps);
}

bool CanFilter(const graphics::Device& device, PixelFormat format) noexcept {
    return Has(device, format, PixelFormatCaps::Sampled | PixelFormatCaps::Filterable);
}

// 그리며 섞고, 셰이더가 읽는 형식인지다.
bool CanPaint(const graphics::Device& device, PixelFormat format) noexcept {
    return CanFilter(device, format) &&
           Has(device, format, PixelFormatCaps::RenderTarget | PixelFormatCaps::Blendable);
}

// 압축한 블록을 compute로 적어 형식이 다른 텍스처로 옮길 수 있는지다.
bool CanStoreBlocks(const graphics::Device& device) noexcept {
    return device.Caps().features.computeShaders &&
           device.Caps().features.textureRegionCopyReinterpret &&
           Has(device, PixelFormat::RGBA16Uint, PixelFormatCaps::StorageWrite) &&
           Has(device, PixelFormat::RGBA32Uint, PixelFormatCaps::StorageWrite);
}

using BlockFormatOf = PixelFormat (*)(const LayerRule&) noexcept;

bool FillBlocks(const graphics::Device& device, const ContentRule& rule, BlockFormatOf formatOf,
                VirtualTexturePoolLayout& pool) noexcept {
    for (uint32 layer = 0; layer < pool.layerCount; ++layer) {
        const PixelFormat format = formatOf(rule.layers[layer]);
        if (!CanFilter(device, format)) {
            return false;
        }

        pool.layers[layer] = format;
    }

    return true;
}

PixelFormat PlainFormat(const graphics::Device& device, const ContentRule& rule,
                        const LayerRule& layer) noexcept {
    if (rule.height) {
        // 16 bit 정규화 형식에 그리지 못하는 장치는 정밀도가 11 bit로 준다.
        return CanPaint(device, PixelFormat::R16Unorm) ? PixelFormat::R16Unorm
                                                       : PixelFormat::R16Float;
    }

    // 압축하지 않는 종류도 채널을 compute로 묶어 적은 뒤 옮긴다(6.5절). OpenGL ES처럼 BGRA에 적지
    // 못하는 장치는 RGBA다. sRGB 형식에는 적지 않으므로 linear 형식으로 본다.
    const PixelFormat swapped = layer.srgb ? PixelFormat::BGRA8UnormSrgb : PixelFormat::BGRA8Unorm;
    if (CanPaint(device, swapped) &&
        Has(device, PixelFormat::BGRA8Unorm, PixelFormatCaps::StorageWrite)) {
        return swapped;
    }

    return layer.srgb ? PixelFormat::RGBA8UnormSrgb : PixelFormat::RGBA8Unorm;
}

} // namespace

const char*
RuntimeVirtualTextureCompressionName(RuntimeVirtualTextureCompression compression) noexcept {
    switch (compression) {
    case RuntimeVirtualTextureCompression::None:
        return "None";
    case RuntimeVirtualTextureCompression::LowQuality:
        return "LowQuality";
    case RuntimeVirtualTextureCompression::Bc:
        return "Bc";
    case RuntimeVirtualTextureCompression::Etc:
        return "Etc";
    }

    return "Unknown";
}

RuntimeVirtualTextureLayout
ChooseRuntimeVirtualTextureLayout(const graphics::Device& device,
                                  const RuntimeVirtualTextureValues& values) noexcept {
    const ContentRule rule = RuleOf(values.content);
    RuntimeVirtualTextureLayout layout;
    VirtualTexturePoolLayout& pool = layout.pool;
    pool.tileSize = static_cast<uint32>(values.tileSize);
    pool.border = static_cast<uint32>(values.tileBorder);
    pool.layerCount = RuntimeVirtualTextureLayerCount(values.content);
    ROCKS_ASSERT(pool.layerCount != 0);
    if (values.compressTextures && !rule.uncompressed) {
        const bool lowQuality = values.useLowQualityCompression &&
                                values.content == VirtualTextureContent::BaseColorNormalRoughness;
        if (lowQuality && CanPaint(device, PixelFormat::R5G6B5Unorm)) {
            pool.layers[0] = PixelFormat::R5G6B5Unorm;
            pool.layers[1] = PixelFormat::R5G6B5Unorm;
            layout.compression = RuntimeVirtualTextureCompression::LowQuality;
            return layout;
        }

        if (CanStoreBlocks(device)) {
            if (FillBlocks(device, rule, BcFormat, pool)) {
                layout.compression = RuntimeVirtualTextureCompression::Bc;
                return layout;
            }

            if (FillBlocks(device, rule, EtcFormat, pool)) {
                layout.compression = RuntimeVirtualTextureCompression::Etc;
                return layout;
            }
        }
    }

    for (uint32 layer = 0; layer < pool.layerCount; ++layer) {
        pool.layers[layer] = PlainFormat(device, rule, rule.layers[layer]);
    }

    return layout;
}

uint64 RuntimeVirtualTextureByteCount(const VirtualTexturePoolLayout& layout, IntVec2 tiles,
                                      uint32 maxLevel) noexcept {
    const uint32 padded = layout.PaddedTileSize();
    uint64 bytesPerTile = 0;
    for (uint32 layer = 0; layer < layout.layerCount; ++layer) {
        bytesPerTile += graphics::PixelFormatImageBytes(layout.layers[layer], padded, padded);
    }

    uint64 count = 0;
    for (uint32 level = 0; level <= maxLevel; ++level) {
        const uint64 columns = static_cast<uint64>(math::Max(tiles.x >> level, 1));
        const uint64 rows = static_cast<uint64>(math::Max(tiles.y >> level, 1));
        count += columns * rows;
    }

    return count * bytesPerTile;
}

} // namespace rocks::render
