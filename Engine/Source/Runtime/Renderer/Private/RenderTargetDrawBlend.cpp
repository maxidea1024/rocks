#include <Renderer/RenderTargetDrawBlend.h>

namespace rocks::render {

graphics::ColorTargetBlend RenderTargetDrawBlend(BlendMode mode,
                                                 ThinTranslucentBlend thin) noexcept {
    using graphics::BlendFactor;
    graphics::ColorTargetBlend blend;
    if (thin == ThinTranslucentBlend::None &&
        (mode == BlendMode::Opaque || mode == BlendMode::Masked)) {
        return blend;
    }

    blend.enable = true;
    blend.sourceAlpha = BlendFactor::One;
    blend.destinationAlpha = BlendFactor::InverseSourceAlpha;
    if (thin != ThinTranslucentBlend::None) {
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = thin == ThinTranslucentBlend::DualSource
                                     ? BlendFactor::Source1Color
                                     : BlendFactor::InverseSourceAlpha;
        return blend;
    }

    switch (mode) {
    case BlendMode::Additive:
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::One;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::One;
        break;
    case BlendMode::Modulate:
        blend.sourceColor = BlendFactor::Zero;
        blend.destinationColor = BlendFactor::SourceColor;
        blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
        break;
    case BlendMode::AlphaComposite:
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        break;
    case BlendMode::AlphaHoldout:
        blend.sourceColor = BlendFactor::Zero;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        blend.sourceAlpha = BlendFactor::Zero;
        break;
    default:
        blend.sourceColor = BlendFactor::SourceAlpha;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        break;
    }

    return blend;
}

} // namespace rocks::render
