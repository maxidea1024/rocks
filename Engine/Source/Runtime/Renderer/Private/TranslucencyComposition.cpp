#include <Renderer/TranslucencyComposition.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

TranslucencyBucket TranslucencyBucketOf(material::TranslucencyPass pass,
                                        bool separateAllowed) noexcept {
    if (!separateAllowed) {
        return TranslucencyBucket::Standard;
    }

    switch (pass) {
    case material::TranslucencyPass::AfterDepthOfField:
        return TranslucencyBucket::AfterDepthOfField;
    case material::TranslucencyPass::AfterMotionBlur:
        return TranslucencyBucket::AfterMotionBlur;
    case material::TranslucencyPass::BeforeDepthOfField:
        break;
    }

    return TranslucencyBucket::Standard;
}

float TranslucencyDepthOfFieldBoundary(bool depthOfField, float focalDistance,
                                       float autoBefore) noexcept {
    return depthOfField && autoBefore >= 0.0f
               ? focalDistance / math::Clamp(1.0f - autoBefore, 0.01f, 1.0f)
               : 0.0f;
}

TranslucencyBucket TranslucencyBucketOf(material::TranslucencyPass pass, bool separateAllowed,
                                        float viewDistance, float boundary) noexcept {
    const TranslucencyBucket bucket = TranslucencyBucketOf(pass, separateAllowed);
    const bool background = boundary > 0.0f && viewDistance > boundary;
    return bucket == TranslucencyBucket::AfterDepthOfField && background
               ? TranslucencyBucket::Standard
               : bucket;
}

ThinTranslucentBlend ThinTranslucentBlendOf(uint32 shadingModels,
                                            bool formatDualSourceBlending) noexcept {
    if ((shadingModels & (1u << static_cast<uint32>(ShadingModel::ThinTranslucent))) == 0) {
        return ThinTranslucentBlend::None;
    }

    return formatDualSourceBlending ? ThinTranslucentBlend::DualSource
                                    : ThinTranslucentBlend::GreyTransmittance;
}

graphics::ColorTargetBlend TranslucentBlendFor(BlendMode mode, ThinTranslucentBlend thin,
                                               TranslucentBlendPass pass) noexcept {
    using graphics::BlendFactor;
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    if (pass == TranslucentBlendPass::Holdout) {
        // UE TranslucentRendering.cpp:2358–2367·:2450–2489(TPT_TranslucencyHoldout) — 뒤 → 앞
        // bv = 출력 + bv × ptMul, pt = pt × ptMul(46.7절 HO4).
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::SourceAlpha;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::SourceAlpha;
        return blend;
    }

    if (thin == ThinTranslucentBlend::DualSource) {
        // UE TranslucentRendering.cpp:2385–2417(ThinTranslucent 갈래).
        blend.sourceColor =
            pass == TranslucentBlendPass::Modulate ? BlendFactor::Zero : BlendFactor::One;
        blend.destinationColor = BlendFactor::Source1Color;
        blend.sourceAlpha =
            pass == TranslucentBlendPass::Standard ? BlendFactor::One : BlendFactor::Zero;
        blend.destinationAlpha =
            pass == TranslucentBlendPass::Standard ? BlendFactor::Source1Alpha : BlendFactor::One;
        return blend;
    }

    blend.sourceAlpha = BlendFactor::Zero;
    blend.destinationAlpha = BlendFactor::InverseSourceAlpha;
    if (thin == ThinTranslucentBlend::GreyTransmittance) {
        // UE :2420–2422 — dual이 아니면 premultiplied(셰이더가 회색 투과 α를 낸다).
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        return blend;
    }

    // UE GetTranslucentBlendState(TranslucentRendering.cpp:2433–2470)의 블렌드 모드 갈래다.
    switch (mode) {
    case BlendMode::Additive:
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::One;
        break;
    case BlendMode::Modulate:
        blend.sourceColor = BlendFactor::DestinationColor;
        blend.destinationColor = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::One;
        blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
        break;
    case BlendMode::AlphaComposite:
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        break;
    case BlendMode::AlphaHoldout:
        // UE :2482–2486 — 원본 α 모양으로 배경을 뚫는다(색 배경 × (1 − α), α = α + a × (1 − α)).
        blend.sourceColor = BlendFactor::Zero;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        blend.sourceAlpha = BlendFactor::One;
        break;
    default:
        blend.sourceColor = BlendFactor::SourceAlpha;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        break;
    }

    return blend;
}

bool DrawsInTranslucentModulatePass(BlendMode mode, ThinTranslucentBlend thin) noexcept {
    return mode == BlendMode::Modulate || thin == ThinTranslucentBlend::DualSource;
}

bool AfterMotionBlurComposedInPost(uint32 sampleCount, AntiAliasingMethod antiAliasing,
                                   bool motionBlur) noexcept {
    return sampleCount == 1 && (antiAliasing == AntiAliasingMethod::TemporalAA || motionBlur);
}

} // namespace rocks::render
