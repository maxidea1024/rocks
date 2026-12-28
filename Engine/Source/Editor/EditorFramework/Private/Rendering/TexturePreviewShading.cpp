#include "TexturePreviewShading.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 표시 값 계산이다(Docs/Design/TextureEditor.ko.md 4장·7.1절).
namespace rocks::editor {

namespace {

constexpr uint32 BitsPerByte = 8;
constexpr uint32 SwizzleChannels = 4;

constexpr TexturePreviewKind PreviewKinds[TexturePreviewKindCount] = {
    {graphics::TextureDimension::Texture2D, TexturePreviewComponent::Float,
     render::TextureInspector2DPixelType, render::TextureInspector2DSourceName},
    {graphics::TextureDimension::Texture2DArray, TexturePreviewComponent::Float,
     render::TextureInspector2DArrayPixelType, render::TextureInspector2DArraySourceName},
    {graphics::TextureDimension::TextureCube, TexturePreviewComponent::Float,
     render::TextureInspectorCubePixelType, render::TextureInspectorCubeSourceName},
    {graphics::TextureDimension::TextureCubeArray, TexturePreviewComponent::Float,
     render::TextureInspectorCubeArrayPixelType, render::TextureInspectorCubeArraySourceName},
    {graphics::TextureDimension::Texture3D, TexturePreviewComponent::Float,
     render::TextureInspectorVolumePixelType, render::TextureInspectorVolumeSourceName},
    {graphics::TextureDimension::Texture2D, TexturePreviewComponent::Uint,
     render::TextureInspector2DUintPixelType, render::TextureInspector2DUintSourceName},
    {graphics::TextureDimension::Texture2DArray, TexturePreviewComponent::Uint,
     render::TextureInspector2DArrayUintPixelType, render::TextureInspector2DArrayUintSourceName},
    {graphics::TextureDimension::TextureCube, TexturePreviewComponent::Uint,
     render::TextureInspectorCubeUintPixelType, render::TextureInspectorCubeUintSourceName},
    {graphics::TextureDimension::Texture3D, TexturePreviewComponent::Uint,
     render::TextureInspectorVolumeUintPixelType, render::TextureInspectorVolumeUintSourceName},
    {graphics::TextureDimension::Texture2D, TexturePreviewComponent::Int,
     render::TextureInspector2DIntPixelType, render::TextureInspector2DIntSourceName},
    {graphics::TextureDimension::Texture2DArray, TexturePreviewComponent::Int,
     render::TextureInspector2DArrayIntPixelType, render::TextureInspector2DArrayIntSourceName},
    {graphics::TextureDimension::TextureCube, TexturePreviewComponent::Int,
     render::TextureInspectorCubeIntPixelType, render::TextureInspectorCubeIntSourceName},
    {graphics::TextureDimension::Texture3D, TexturePreviewComponent::Int,
     render::TextureInspectorVolumeIntPixelType, render::TextureInspectorVolumeIntSourceName}};

// 노멀 맵 쿠킹 swizzle(rg01)이다(형식과 무관하다 — RenderBase 6.5절).
bool IsNormalMapSwizzle(const graphics::ChannelSwizzle& swizzle) noexcept {
    return swizzle.red == graphics::SwizzleSource::Red &&
           swizzle.green == graphics::SwizzleSource::Green &&
           swizzle.blue == graphics::SwizzleSource::Zero &&
           swizzle.alpha == graphics::SwizzleSource::One;
}

uint32 ChannelCountOf(const graphics::PixelFormatInfo& info) noexcept {
    uint32 count = 0;
    for (uint32 bits = info.channels; bits != 0; bits >>= 1) {
        count += bits & 1u;
    }

    return count;
}

// 정수 성분의 최댓값(부호 있는 형식은 양수 최댓값)이 1이 되는 배율이다.
float IntegerScaleOf(const graphics::PixelFormatInfo& info, bool isSigned) noexcept {
    const uint32 channels = ChannelCountOf(info);
    if (channels == 0 || info.blockBytes == 0) {
        return 1.0f;
    }

    const uint32 bits = info.blockBytes * BitsPerByte / channels;
    const uint64 maximum = (uint64{1} << (isSigned ? bits - 1 : bits)) - 1;
    return maximum == 0 ? 1.0f : static_cast<float>(1.0 / static_cast<double>(maximum));
}

// 고른 mip에서 고를 수 있는 층의 마지막 번호다.
uint32 LastLayer(const TextureRenderInfo& info, uint32 depth) noexcept {
    uint32 layers = 1;
    switch (info.dimension) {
    case graphics::TextureDimension::Texture2DArray:
        layers = info.slices;
        break;
    case graphics::TextureDimension::TextureCubeArray:
        layers = info.slices / graphics::CubeFaceCount;
        break;
    case graphics::TextureDimension::Texture3D:
        layers = depth;
        break;
    default:
        break;
    }

    return layers == 0 ? 0 : layers - 1;
}

} // namespace

TexturePreviewTraits DescribeTexturePreview(graphics::PixelFormat format,
                                            const graphics::ChannelSwizzle& swizzle) noexcept {
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(format);
    TexturePreviewTraits traits;
    if (info.shaderType == graphics::PixelShaderType::Uint ||
        info.shaderType == graphics::PixelShaderType::Int) {
        const bool isSigned = info.shaderType == graphics::PixelShaderType::Int;
        traits.component = isSigned ? TexturePreviewComponent::Int : TexturePreviewComponent::Uint;
        traits.integerScale = IntegerScaleOf(info, isSigned);
        return traits;
    }

    if (IsNormalMapSwizzle(swizzle)) {
        traits.display = render::TextureInspectorDisplay::Normal;
    } else if (info.componentType == graphics::PixelComponentType::Float ||
               info.componentType == graphics::PixelComponentType::Ufloat) {
        traits.display = render::TextureInspectorDisplay::Hdr;
    }

    return traits;
}

bool TexturePreviewUsesExposure(const TextureRenderInfo& info) noexcept {
    return DescribeTexturePreview(info.format, info.swizzle).display ==
           render::TextureInspectorDisplay::Hdr;
}

render::TextureInspectorConstants
MakeTexturePreviewConstants(const TextureRenderInfo& info,
                            const TexturePreviewView& view) noexcept {
    const TexturePreviewTraits traits = DescribeTexturePreview(info.format, info.swizzle);
    // GPU mip 0은 논리 mip baseMip이다.
    const uint32 gpuMips = info.mips > info.baseMip ? info.mips - info.baseMip : 1u;
    float lod = math::Clamp(view.lod - static_cast<float>(info.baseMip), 0.0f,
                            static_cast<float>(gpuMips - 1));
    if (view.nearest || traits.component != TexturePreviewComponent::Float) {
        // texel 하나를 그대로 읽으므로 mip도 하나로 정한다.
        lod = platform::PlatformMath::Round(lod);
    }

    const uint32 logicalMip =
        info.baseMip + static_cast<uint32>(platform::PlatformMath::Round(lod));
    const uint32 depth = graphics::MipExtent(info.depth, logicalMip);
    render::TextureInspectorConstants constants;
    constants.exposure[0] = render::TonemapConstants::DefaultExposureScale *
                            platform::PlatformMath::Pow(2.0f, view.exposure);
    constants.filmWhite[1] = static_cast<float>(view.channels);
    constants.filmWhite[2] = view.nearest ? 1.0f : 0.0f;
    constants.filmWhite[3] = view.desaturate ? 1.0f : 0.0f;
    constants.selection[0] = lod;
    constants.selection[1] = static_cast<float>(math::Min(view.layer, LastLayer(info, depth)));
    constants.selection[2] = static_cast<float>(depth);
    constants.selection[3] = static_cast<float>(traits.display);
    for (uint32 channel = 0; channel < SwizzleChannels; ++channel) {
        constants.swizzle[channel] = static_cast<float>(info.swizzle.Channel(channel));
    }

    constants.integer[0] = traits.integerScale;
    constants.integer[1] = static_cast<float>(graphics::MipExtent(info.width, logicalMip));
    constants.integer[2] = static_cast<float>(graphics::MipExtent(info.height, logicalMip));
    constants.integer[3] = static_cast<float>(math::Min(view.cubeFace, graphics::CubeFaceCount));
    constants.mapping[0] = static_cast<float>(view.uvScale.x);
    constants.mapping[1] = static_cast<float>(view.uvScale.y);
    constants.mapping[2] = static_cast<float>(view.uvOffset.x);
    constants.mapping[3] = static_cast<float>(view.uvOffset.y);
    return constants;
}

render::TexturePreviewBackgroundConstants
MakeTexturePreviewBackgroundConstants(const TexturePreviewView& view) noexcept {
    const TexturePreviewBackground& background = view.background;
    render::TexturePreviewBackgroundConstants constants;
    constants.mapping[0] = static_cast<float>(view.uvScale.x);
    constants.mapping[1] = static_cast<float>(view.uvScale.y);
    constants.mapping[2] = static_cast<float>(view.uvOffset.x);
    constants.mapping[3] = static_cast<float>(view.uvOffset.y);
    constants.color = {background.color.r, background.color.g, background.color.b,
                       background.isCheckeredOutside ? 1.0f : 0.0f};
    constants.light = {background.checkerLight.r, background.checkerLight.g,
                       background.checkerLight.b, math::Max(background.checkerSize, 1.0f)};
    constants.dark = {background.checkerDark.r, background.checkerDark.g, background.checkerDark.b,
                      background.isCheckeredBehind ? 1.0f : 0.0f};
    return constants;
}

bool ReadsCubeAsArray(const TexturePreviewKind& kind) noexcept {
    return kind.dimension == graphics::TextureDimension::TextureCube &&
           kind.component != TexturePreviewComponent::Float;
}

const TexturePreviewKind& TexturePreviewKindAt(uint32 index) noexcept {
    return PreviewKinds[index < TexturePreviewKindCount ? index : 0];
}

uint32 FindTexturePreviewKind(graphics::TextureDimension dimension,
                              TexturePreviewComponent component) noexcept {
    for (uint32 index = 0; index < TexturePreviewKindCount; ++index) {
        if (PreviewKinds[index].dimension == dimension &&
            PreviewKinds[index].component == component) {
            return index;
        }
    }

    return TexturePreviewKindCount;
}

} // namespace rocks::editor
