#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <Renderer/RuntimeVirtualTexturePageTargets.h>
#include <TestSupport/Test.h>

// 페이지를 그리는 target의 형식과 블렌드의 시험이다(Docs/Design/VirtualTexture 6.3절의 테이블).
using namespace rocks;
using namespace rocks::render;
using graphics::ColorWriteMask;
using graphics::PixelFormat;
using graphics::PixelFormatCaps;
using material::MaterialVirtualTextureOutput;
using material::VirtualTextureOutputBit;

namespace runtime_virtual_texture_page_targets_tests_file {

constexpr PixelFormatCaps PaintCaps = PixelFormatCaps::Sampled | PixelFormatCaps::Filterable |
                                      PixelFormatCaps::RenderTarget | PixelFormatCaps::Blendable;

struct TargetsBench {
    TargetsBench() noexcept {
        device.SetPixelFormatCaps(PaintCaps | PixelFormatCaps::StorageWrite);
        device.MutableCaps().features.computeShaders = true;
        device.MutableCaps().features.textureRegionCopyReinterpret = true;
    }

    RuntimeVirtualTexturePageTargets Choose(VirtualTextureContent content, bool compress,
                                            bool lowQuality = false) const noexcept {
        RuntimeVirtualTextureValues values;
        values.content = content;
        values.compressTextures = compress;
        values.useLowQualityCompression = lowQuality;
        layout = ChooseRuntimeVirtualTextureLayout(device, values);
        return ChooseRuntimeVirtualTexturePageTargets(device, content, layout);
    }

    SystemAllocator allocator;
    render::testing::RecordingDevice device{allocator};
    mutable RuntimeVirtualTextureLayout layout;
};

ColorWriteMask MaskOf(RuntimeVirtualTexturePassOutput output, uint32 target,
                      MaterialVirtualTextureOutput value) noexcept {
    return RuntimeVirtualTexturePageBlend(output, target, VirtualTextureOutputBit(value)).writeMask;
}

} // namespace runtime_virtual_texture_page_targets_tests_file

using namespace runtime_virtual_texture_page_targets_tests_file;

// 정리 단계 없이 복사하는 종류는 target의 형식이 풀의 layer와 같아야 한다.
TEST(RuntimeVirtualTexturePageTargets_DirectCopiesMatchThePool) {
    TargetsBench bench;
    for (uint32 content = 0; content < VirtualTextureContentCount; ++content) {
        const VirtualTextureContent kind = static_cast<VirtualTextureContent>(content);
        for (const bool isLowQuality : {false, true}) {
            const RuntimeVirtualTexturePageTargets targets =
                bench.Choose(kind, isLowQuality, isLowQuality);
            CHECK(targets.output == RuntimeVirtualTexturePassOutputOf(kind));
            const bool isPlain =
                bench.layout.compression == RuntimeVirtualTextureCompression::None ||
                bench.layout.compression == RuntimeVirtualTextureCompression::LowQuality;
            if (!isPlain || RuntimeVirtualTextureNeedsPacking(kind)) {
                continue;
            }

            REQUIRE(targets.count == bench.layout.pool.layerCount);
            for (uint32 layer = 0; layer < targets.count; ++layer) {
                CHECK(targets.formats[layer] == bench.layout.pool.layers[layer]);
            }
        }
    }
}

TEST(RuntimeVirtualTexturePageTargets_FormatsAndClears) {
    TargetsBench bench;
    for (const VirtualTextureContent content :
         {VirtualTextureContent::BaseColorNormalSpecular,
          VirtualTextureContent::BaseColorNormalSpecularYCoCg,
          VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg}) {
        const RuntimeVirtualTexturePageTargets targets = bench.Choose(content, true);
        CHECK(targets.count == 3 && targets.formats[0] == PixelFormat::RGBA8UnormSrgb &&
              targets.formats[1] == PixelFormat::RGBA8Unorm &&
              targets.formats[2] == PixelFormat::RGBA8Unorm);
        CHECK(targets.clears[0].r == 0.0f && targets.clears[0].a == 0.0f);
        CHECK(targets.clears[1].r == 127.0f / 255.0f && targets.clears[1].g == 127.0f / 255.0f &&
              targets.clears[1].b == 0.0f);
        CHECK(targets.clears[2].r == 0.0f && targets.clears[2].b == 254.0f / 255.0f);
    }

    const RuntimeVirtualTexturePageTargets low =
        bench.Choose(VirtualTextureContent::BaseColorNormalRoughness, true, true);
    CHECK(low.count == 2 && low.formats[0] == PixelFormat::R5G6B5Unorm &&
          low.formats[1] == PixelFormat::R5G6B5Unorm);
    CHECK(low.clears[1].r == 127.0f / 255.0f && low.clears[1].g == 0.0f &&
          low.clears[1].b == 127.0f / 255.0f);
    CHECK(bench.Choose(VirtualTextureContent::Mask4, true).count == 2);

    // 변위는 압축해도 16 bit에 그린다. 그리지 못하면 float이다.
    CHECK(bench.Choose(VirtualTextureContent::Displacement, true).formats[0] ==
          PixelFormat::R16Unorm);
    bench.device.OverridePixelFormatCaps(PixelFormat::R16Unorm,
                                         PixelFormatCaps::Sampled | PixelFormatCaps::Filterable);
    CHECK(bench.Choose(VirtualTextureContent::Displacement, true).formats[0] ==
          PixelFormat::R16Float);
    CHECK(bench.Choose(VirtualTextureContent::WorldHeight, false).formats[0] ==
          PixelFormat::R16Float);
}

// 머티리얼이 낸 출력의 채널만 열고 alpha는 늘 닫는다.
TEST(RuntimeVirtualTexturePageTargets_BlendOpensOnlySuppliedChannels) {
    using Output = RuntimeVirtualTexturePassOutput;
    using Value = MaterialVirtualTextureOutput;
    constexpr ColorWriteMask Rgb =
        ColorWriteMask::Red | ColorWriteMask::Green | ColorWriteMask::Blue;
    CHECK(MaskOf(Output::BaseColor, 0, Value::BaseColor) == Rgb);
    CHECK(MaskOf(Output::BaseColor, 0, Value::Normal) == ColorWriteMask::None);
    CHECK(MaskOf(Output::BaseColorNormalRoughness, 1, Value::Normal) ==
          (ColorWriteMask::Red | ColorWriteMask::Blue));
    CHECK(MaskOf(Output::BaseColorNormalRoughness, 1, Value::Roughness) == ColorWriteMask::Green);
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 1, Value::Normal) ==
          (ColorWriteMask::Red | ColorWriteMask::Green));
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 1, Value::Mask) == ColorWriteMask::Blue);
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 2, Value::Specular) == ColorWriteMask::Red);
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 2, Value::Roughness) == ColorWriteMask::Green);
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 2, Value::Normal) == ColorWriteMask::Blue);
    CHECK(MaskOf(Output::BaseColorNormalSpecular, 2, Value::BaseColor) == ColorWriteMask::None);
    CHECK(MaskOf(Output::Mask4, 0, Value::Mask4) == Rgb);
    CHECK(MaskOf(Output::Mask4, 1, Value::Mask4) == ColorWriteMask::Red);

    // 셰이더가 있는 출력마다 여는 채널이 하나는 있다. 엔진 기본 머티리얼은 모두 연다.
    material::MaterialShaderTraitsFixed traits;
    traits.engineDefaultMaterial = true;
    const uint8 every = RuntimeVirtualTextureMaterialOutputs(traits);
    traits.engineDefaultMaterial = false;
    traits.virtualTextureOutputs = VirtualTextureOutputBit(Value::Mask);
    CHECK(RuntimeVirtualTextureMaterialOutputs(traits) == VirtualTextureOutputBit(Value::Mask));
    for (uint32 output = 0; output < RuntimeVirtualTexturePassOutputCount; ++output) {
        const graphics::ColorTargetBlend blend =
            RuntimeVirtualTexturePageBlend(static_cast<Output>(output), 0, every);
        CHECK(blend.enable && blend.writeMask != ColorWriteMask::None);
        CHECK((blend.writeMask & ColorWriteMask::Alpha) == ColorWriteMask::None);
        CHECK(blend.sourceColor == graphics::BlendFactor::One);
        // alpha는 쓰지 않지만 값은 그대로 남기는 식이다.
        CHECK(blend.sourceAlpha == graphics::BlendFactor::Zero);
        CHECK(blend.destinationAlpha == graphics::BlendFactor::One);
        const bool isHeight = static_cast<Output>(output) == Output::WorldHeight;
        CHECK((blend.colorOperation == graphics::BlendOperation::Max) == isHeight);
        CHECK(isHeight || blend.destinationColor == graphics::BlendFactor::InverseSourceAlpha);
    }
}
