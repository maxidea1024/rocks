#include <MaterialCompiler/MaterialTextureSamplerType.h>

namespace rocks::material {

namespace {

// UE EMaterialSamplerType 표시 이름이다(EngineTypes.h:946–970).
constexpr StringView SamplerTypeNames[] = {"Color",
                                           "Grayscale",
                                           "Alpha",
                                           "Normal",
                                           "Masks",
                                           "Distance Field Font",
                                           "Linear Color",
                                           "Linear Grayscale",
                                           "Data",
                                           "External",
                                           "Virtual Color",
                                           "Virtual Grayscale",
                                           "Virtual Alpha",
                                           "Virtual Normal",
                                           "Virtual Mask",
                                           "Virtual Linear Color",
                                           "Virtual Linear Grayscale"};

} // namespace

StringView SamplerTypeDisplayName(SamplerType type) noexcept {
    const usize index = static_cast<usize>(type);
    return index < sizeof(SamplerTypeNames) / sizeof(SamplerTypeNames[0]) ? SamplerTypeNames[index]
                                                                          : StringView();
}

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

SamplerType MaterialFontPageSamplerType(const MaterialTextureFacts& page) noexcept {
    if (page.compression == TextureCompressionSettings::DistanceFieldFont) {
        return SamplerType::DistanceFieldFont;
    }

    return page.srgb ? SamplerType::Color : SamplerType::LinearColor;
}

} // namespace rocks::material
