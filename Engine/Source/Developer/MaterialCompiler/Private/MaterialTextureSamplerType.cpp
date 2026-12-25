#include <MaterialCompiler/MaterialTextureSamplerType.h>

namespace rocks::material {

SamplerType MaterialTextureSamplerType(const MaterialTextureFacts& facts,
                                       bool forceNoVirtual) noexcept {
    if (facts.kind == IrTextureKind::External) {
        return SamplerType::External;
    }

    if (facts.lodGroup == TextureGroup::EightBitData ||
        facts.lodGroup == TextureGroup::SixteenBitData) {
        return SamplerType::Data;
    }

    const bool virtualTexture = !forceNoVirtual && facts.virtualTexture;
    switch (facts.compression) {
    case TextureCompressionSettings::Normalmap:
        return virtualTexture ? SamplerType::VirtualNormal : SamplerType::Normal;
    case TextureCompressionSettings::Grayscale:
        return facts.srgb
                   ? (virtualTexture ? SamplerType::VirtualGrayscale : SamplerType::Grayscale)
                   : (virtualTexture ? SamplerType::VirtualLinearGrayscale
                                     : SamplerType::LinearGrayscale);
    case TextureCompressionSettings::Alpha:
        return virtualTexture ? SamplerType::VirtualAlpha : SamplerType::Alpha;
    case TextureCompressionSettings::Masks:
        return virtualTexture ? SamplerType::VirtualMasks : SamplerType::Masks;
    case TextureCompressionSettings::DistanceFieldFont:
        return SamplerType::DistanceFieldFont;
    default:
        return facts.srgb
                   ? (virtualTexture ? SamplerType::VirtualColor : SamplerType::Color)
                   : (virtualTexture ? SamplerType::VirtualLinearColor : SamplerType::LinearColor);
    }
}

} // namespace rocks::material
