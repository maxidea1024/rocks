#include <Renderer/RuntimeVirtualTexturePageTargets.h>

#include <Core/Assert.h>
#include <Graphics/Device.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>

namespace rocks::render {

namespace {

using graphics::ColorWriteMask;
using graphics::PixelFormat;
using material::MaterialVirtualTextureOutput;

// 머티리얼의 출력 하나가 target 하나에서 쓰는 채널이다(6.3절의 테이블).
struct ChannelRule {
    RuntimeVirtualTexturePassOutput output;
    uint32 target;
    MaterialVirtualTextureOutput value;
    ColorWriteMask channels;
};

constexpr ColorWriteMask Rgb = ColorWriteMask::Red | ColorWriteMask::Green | ColorWriteMask::Blue;

constexpr ChannelRule ChannelRules[] = {
    {RuntimeVirtualTexturePassOutput::BaseColor, 0, MaterialVirtualTextureOutput::BaseColor, Rgb},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness, 0,
     MaterialVirtualTextureOutput::BaseColor, Rgb},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness, 1,
     MaterialVirtualTextureOutput::Normal, ColorWriteMask::Red | ColorWriteMask::Blue},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness, 1,
     MaterialVirtualTextureOutput::Roughness, ColorWriteMask::Green},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 0,
     MaterialVirtualTextureOutput::BaseColor, Rgb},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 1,
     MaterialVirtualTextureOutput::Normal, ColorWriteMask::Red | ColorWriteMask::Green},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 1,
     MaterialVirtualTextureOutput::Mask, ColorWriteMask::Blue},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 2,
     MaterialVirtualTextureOutput::Specular, ColorWriteMask::Red},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 2,
     MaterialVirtualTextureOutput::Roughness, ColorWriteMask::Green},
    {RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular, 2,
     MaterialVirtualTextureOutput::Normal, ColorWriteMask::Blue},
    {RuntimeVirtualTexturePassOutput::Mask4, 0, MaterialVirtualTextureOutput::Mask4, Rgb},
    {RuntimeVirtualTexturePassOutput::Mask4, 1, MaterialVirtualTextureOutput::Mask4,
     ColorWriteMask::Red},
    {RuntimeVirtualTexturePassOutput::WorldHeight, 0, MaterialVirtualTextureOutput::WorldHeight,
     ColorWriteMask::Red},
    {RuntimeVirtualTexturePassOutput::Displacement, 0, MaterialVirtualTextureOutput::Displacement,
     ColorWriteMask::Red},
};

// 법선의 x나 y가 0, z가 1일 때의 값이다(RuntimeVirtualTexturePass.rsf와 같다).
constexpr float FlatNormal = 127.0f / 255.0f;
constexpr float UpNormal = 254.0f / 255.0f;

} // namespace

RuntimeVirtualTexturePageTargets
ChooseRuntimeVirtualTexturePageTargets(const graphics::Device& device,
                                       VirtualTextureContent content,
                                       const RuntimeVirtualTextureLayout& layout) noexcept {
    RuntimeVirtualTexturePageTargets targets;
    targets.output = RuntimeVirtualTexturePassOutputOf(content);
    for (graphics::ClearColor& clear : targets.clears) {
        clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
    }

    switch (targets.output) {
    case RuntimeVirtualTexturePassOutput::BaseColor:
        targets.count = 1;
        targets.formats[0] = PixelFormat::RGBA8UnormSrgb;
        break;
    case RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness: {
        // 셰이더가 색을 sRGB로 바꿔 적는다. 낮은 품질은 풀의 형식에 바로 그린다.
        const bool isLowQuality =
            layout.compression == RuntimeVirtualTextureCompression::LowQuality;
        targets.count = 2;
        for (uint32 target = 0; target < targets.count; ++target) {
            targets.formats[target] =
                isLowQuality ? layout.pool.layers[target] : PixelFormat::RGBA8Unorm;
        }

        targets.clears[1] = {FlatNormal, 0.0f, FlatNormal, 0.0f};
        break;
    }
    case RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular:
        targets.count = 3;
        targets.formats[0] = PixelFormat::RGBA8UnormSrgb;
        targets.formats[1] = PixelFormat::RGBA8Unorm;
        targets.formats[2] = PixelFormat::RGBA8Unorm;
        targets.clears[1] = {FlatNormal, FlatNormal, 0.0f, 0.0f};
        targets.clears[2] = {0.0f, 0.0f, UpNormal, 0.0f};
        break;
    case RuntimeVirtualTexturePassOutput::Mask4:
        targets.count = 2;
        targets.formats[0] = PixelFormat::RGBA8Unorm;
        targets.formats[1] = PixelFormat::RGBA8Unorm;
        break;
    case RuntimeVirtualTexturePassOutput::WorldHeight:
    case RuntimeVirtualTexturePassOutput::Displacement:
        targets.count = 1;
        targets.formats[0] = RuntimeVirtualTextureHeightFormat(device);
        break;
    }

    return targets;
}

uint8 RuntimeVirtualTextureMaterialOutputs(
    const material::MaterialShaderTraitsFixed& traits) noexcept {
    constexpr uint8 EveryOutput = 0xFF;
    return traits.engineDefaultMaterial ? EveryOutput : traits.virtualTextureOutputs;
}

graphics::ColorTargetBlend RuntimeVirtualTexturePageBlend(RuntimeVirtualTexturePassOutput output,
                                                          uint32 target, uint8 outputs) noexcept {
    ROCKS_ASSERT(target < RuntimeVirtualTextureMaxTargets);
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::InverseSourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    if (output == RuntimeVirtualTexturePassOutput::WorldHeight) {
        blend.colorOperation = graphics::BlendOperation::Max;
        blend.destinationColor = graphics::BlendFactor::One;
    }

    blend.writeMask = ColorWriteMask::None;
    for (const ChannelRule& rule : ChannelRules) {
        if (rule.output == output && rule.target == target &&
            (outputs & material::VirtualTextureOutputBit(rule.value)) != 0) {
            blend.writeMask = blend.writeMask | rule.channels;
        }
    }

    return blend;
}

} // namespace rocks::render
