#include "SectionMaterialSummary.h"

#include <Core/Math/MathUtility.h>
#include <MaterialSchema/PolyteMaterialSupport.h>
#include <RenderData/PolyteDisplacementRange.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

void SectionMaterialSummary::Add(const RenderMaterial& material,
                                 bool evaluatesWorldOffset) noexcept {
    const material::MaterialShaderTraitsFixed& traits = material.traits;
    worldOffsetActive = worldOffsetActive ||
                        (traits.usesWpo && (evaluatesWorldOffset || traits.alwaysEvaluatesWpo));
    worldOffsetAlways = worldOffsetAlways || (traits.usesWpo && traits.alwaysEvaluatesWpo);
    largestWorldOffset = math::Max(largestWorldOffset, material.maxWorldPositionOffset);
    animatesPixelShape = animatesPixelShape || traits.animatesPixelShape;
    // 대체 메시로 그릴 때는 밀지 않지만, 무엇으로 그릴지는 view마다 정한다.
    if (traits.usesDisplacement) {
        displacementReach =
            math::Max(displacementReach, PolyteDisplacementRangeOf(material.displacement).Reach());
    }

    const bool translucent = TranslucentPassNeeded(traits);
    const bool ownPass = SingleLayerWaterPassNeeded(traits) || SkyPassNeeded(traits);
    hasOpaque = hasOpaque || !translucent;
    hasExcluded = hasExcluded || ownPass;
    pixelAnimation =
        pixelAnimation || (!translucent && !ownPass &&
                           (traits.hasPixelAnimation || traits.usesTemporalResponsiveness ||
                            traits.usesMotionVectorOffset));
    const material::PolyteMaterialSupport support = material::PolyteMaterialSupportOf(traits);
    polyteSupported = polyteSupported && support != material::PolyteMaterialSupport::Unsupported;
    hasMasked = hasMasked || support == material::PolyteMaterialSupport::Masked;
    hasPolyteShaders = hasPolyteShaders && material.polyteShaders;
}

void SectionMaterialSummary::MergeMotion(const SectionMaterialSummary& other) noexcept {
    const float own = WorldOffsetExtent();
    const float theirs = other.WorldOffsetExtent();
    // 켜진 WPO의 한도 0은 제한이 없다는 뜻이라 가장 크다.
    const bool unlimited =
        (worldOffsetActive && own <= 0.0f) || (other.worldOffsetActive && theirs <= 0.0f);
    largestWorldOffset = unlimited ? 0.0f : math::Max(own, theirs);
    worldOffsetActive = worldOffsetActive || other.worldOffsetActive;
    worldOffsetAlways = worldOffsetAlways || other.worldOffsetAlways;
    displacementReach = math::Max(displacementReach, other.displacementReach);
    pixelAnimation = pixelAnimation || other.pixelAnimation;
    animatesPixelShape = animatesPixelShape || other.animatesPixelShape;
}

} // namespace rocks::render
