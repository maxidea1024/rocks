#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <TestSupport/Test.h>

// 런타임 가상 텍스처를 담는 형식의 시험이다(Docs/Design/VirtualTexture 2.4절의 표).
using namespace rocks;
using namespace rocks::render;
using graphics::PixelFormat;
using graphics::PixelFormatCaps;

namespace runtime_virtual_texture_layout_tests_file {

constexpr PixelFormatCaps EveryCap = PixelFormatCaps::Sampled | PixelFormatCaps::Filterable |
                                     PixelFormatCaps::RenderTarget | PixelFormatCaps::Blendable |
                                     PixelFormatCaps::StorageWrite;

struct LayoutBench {
    LayoutBench() noexcept {
        device.SetPixelFormatCaps(EveryCap);
        device.MutableCaps().features.computeShaders = true;
        device.MutableCaps().features.textureRegionCopyReinterpret = true;
    }

    RuntimeVirtualTextureLayout Choose(VirtualTextureContent content, bool compress = true,
                                       bool lowQuality = false) const noexcept {
        RuntimeVirtualTextureValues values;
        values.content = content;
        values.compressTextures = compress;
        values.useLowQualityCompression = lowQuality;
        return ChooseRuntimeVirtualTextureLayout(device, values);
    }

    SystemAllocator allocator;
    render::testing::RecordingDevice device{allocator};
};

bool HasLayers(const RuntimeVirtualTextureLayout& layout,
               RuntimeVirtualTextureCompression compression, PixelFormat first,
               PixelFormat second = PixelFormat::Unknown,
               PixelFormat third = PixelFormat::Unknown) noexcept {
    const uint32 count =
        third != PixelFormat::Unknown ? 3 : (second != PixelFormat::Unknown ? 2 : 1);
    return layout.compression == compression && layout.pool.layerCount == count &&
           layout.pool.layers[0] == first && (count < 2 || layout.pool.layers[1] == second) &&
           (count < 3 || layout.pool.layers[2] == third);
}

TEST(RuntimeVirtualTextureLayout_CompressesWithBc) {
    const LayoutBench bench;
    constexpr auto Bc = RuntimeVirtualTextureCompression::Bc;
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColor), Bc, PixelFormat::BC1UnormSrgb));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::Mask4), Bc, PixelFormat::BC3Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalRoughness), Bc,
                    PixelFormat::BC1Unorm, PixelFormat::BC3Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecular), Bc,
                    PixelFormat::BC3UnormSrgb, PixelFormat::BC3Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecularYCoCg), Bc,
                    PixelFormat::BC3Unorm, PixelFormat::BC5Unorm, PixelFormat::BC1Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg), Bc,
                    PixelFormat::BC3Unorm, PixelFormat::BC5Unorm, PixelFormat::BC3Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::Displacement), Bc, PixelFormat::BC4Unorm));
    // 높이는 압축을 켜도 압축하지 않는다.
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::WorldHeight),
                    RuntimeVirtualTextureCompression::None, PixelFormat::R16Unorm));
}

TEST(RuntimeVirtualTextureLayout_FallsBackToEtcForEveryLayer) {
    LayoutBench bench;
    constexpr auto Etc = RuntimeVirtualTextureCompression::Etc;
    bench.device.OverridePixelFormatCaps(PixelFormat::BC5Unorm, PixelFormatCaps::None);
    // BC3와 BC1은 되지만 한 가상 텍스처의 layer는 모두 같은 방식이다.
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecularYCoCg), Etc,
                    PixelFormat::ETC2RGBA8Unorm, PixelFormat::EACRG11Unorm,
                    PixelFormat::ETC2RGB8Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColor),
                    RuntimeVirtualTextureCompression::Bc, PixelFormat::BC1UnormSrgb));
    bench.device.OverridePixelFormatCaps(PixelFormat::BC1UnormSrgb, PixelFormatCaps::Sampled);
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColor), Etc,
                    PixelFormat::ETC2RGB8UnormSrgb));
    bench.device.OverridePixelFormatCaps(PixelFormat::BC4Unorm, PixelFormatCaps::None);
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::Displacement), Etc,
                    PixelFormat::EACR11Unorm));
}

TEST(RuntimeVirtualTextureLayout_StaysPlainWhenBlocksCannotBeStored) {
    constexpr auto None = RuntimeVirtualTextureCompression::None;
    const VirtualTextureContent content = VirtualTextureContent::BaseColorNormalSpecular;
    LayoutBench bench;
    CHECK(HasLayers(bench.Choose(content, false), None, PixelFormat::RGBA8UnormSrgb,
                    PixelFormat::RGBA8Unorm));
    for (const PixelFormat blocks : {PixelFormat::RGBA16Uint, PixelFormat::RGBA32Uint}) {
        bench.device.OverridePixelFormatCaps(blocks, PixelFormatCaps::Sampled);
        CHECK(bench.Choose(content).compression == None);
    }

    bench.device.OverridePixelFormatCaps(PixelFormat::Unknown, PixelFormatCaps::None);
    CHECK(bench.Choose(content).compression == RuntimeVirtualTextureCompression::Bc);
    bench.device.MutableCaps().features.textureRegionCopyReinterpret = false;
    CHECK(bench.Choose(content).compression == None);
    bench.device.MutableCaps().features.textureRegionCopyReinterpret = true;
    bench.device.MutableCaps().features.computeShaders = false;
    CHECK(bench.Choose(content).compression == None);
}

TEST(RuntimeVirtualTextureLayout_PlainFormatsFollowTheDevice) {
    constexpr auto None = RuntimeVirtualTextureCompression::None;
    LayoutBench bench;
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::Displacement, false), None,
                    PixelFormat::R16Unorm));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg, false),
                    None, PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm,
                    PixelFormat::RGBA8Unorm));
    bench.device.OverridePixelFormatCaps(PixelFormat::R16Unorm,
                                         PixelFormatCaps::Sampled | PixelFormatCaps::Filterable);
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::WorldHeight), None, PixelFormat::R16Float));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColorNormalSpecular, false), None,
                    PixelFormat::RGBA8UnormSrgb, PixelFormat::RGBA8Unorm));
    // 압축 형식을 하나도 읽지 못하는 장치다.
    bench.device.SetPixelFormatCaps(PixelFormatCaps::None);
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::BaseColor), None,
                    PixelFormat::RGBA8UnormSrgb));
    CHECK(HasLayers(bench.Choose(VirtualTextureContent::Mask4), None, PixelFormat::RGBA8Unorm));
}

TEST(RuntimeVirtualTextureLayout_LowQualityUsesSixteenBitColor) {
    LayoutBench bench;
    const VirtualTextureContent content = VirtualTextureContent::BaseColorNormalRoughness;
    CHECK(HasLayers(bench.Choose(content, true, true), RuntimeVirtualTextureCompression::LowQuality,
                    PixelFormat::R5G6B5Unorm, PixelFormat::R5G6B5Unorm));
    // 압축을 끄거나 다른 종류면 뜻이 없다.
    CHECK(bench.Choose(content, false, true).compression == RuntimeVirtualTextureCompression::None);
    CHECK(bench.Choose(VirtualTextureContent::BaseColor, true, true).compression ==
          RuntimeVirtualTextureCompression::Bc);
    // 섞어 그리지 못하면 보통 압축이다.
    bench.device.OverridePixelFormatCaps(PixelFormat::R5G6B5Unorm,
                                         PixelFormatCaps::Sampled | PixelFormatCaps::Filterable |
                                             PixelFormatCaps::RenderTarget);
    CHECK(bench.Choose(content, true, true).compression == RuntimeVirtualTextureCompression::Bc);
}

TEST(RuntimeVirtualTextureLayout_TakesTheTileShapeAndCountsBytes) {
    const LayoutBench bench;
    RuntimeVirtualTextureValues values;
    values.content = VirtualTextureContent::BaseColorNormalRoughness;
    values.tileSize = VirtualTextureTileSize::Texels128;
    values.tileBorder = VirtualTextureTileBorder::Texels6;
    const VirtualTexturePoolLayout pool =
        ChooseRuntimeVirtualTextureLayout(bench.device, values).pool;
    CHECK(pool.tileSize == 128 && pool.border == 6);
    // 140 × 140 texel은 BC1이 9800, BC3가 19600 byte다. 4 × 2, 2 × 1, 1 × 1 타일이다.
    CHECK(RuntimeVirtualTextureByteCount(pool, IntVec2(4, 2), 2) == uint64{29400} * 11);
    CHECK(RuntimeVirtualTextureByteCount(pool, IntVec2(4, 2), 0) == uint64{29400} * 8);

    // 가장 큰 adaptive에 가장 큰 타일이면 2^64를 넘는다.
    VirtualTexturePoolLayout largest;
    largest.tileSize = 1024;
    largest.border = 4;
    largest.layerCount = 3;
    for (uint32 layer = 0; layer < largest.layerCount; ++layer) {
        largest.layers[layer] = PixelFormat::RGBA8Unorm;
    }

    constexpr int32 Side = 1 << VirtualTextureMaxAdaptiveTileCountLog2;
    CHECK(RuntimeVirtualTextureByteCount(largest, IntVec2(Side, Side),
                                         VirtualTextureMaxAdaptiveTileCountLog2) ==
          NumericLimits<uint64>::Max());
}

} // namespace runtime_virtual_texture_layout_tests_file
