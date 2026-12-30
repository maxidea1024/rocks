#include <RenderData/RenderRibbonBatch.h>

namespace rocks::render {

uint32 RenderRibbonAttributeComponents(RenderRibbonAttribute attribute) noexcept {
    switch (attribute) {
    case RenderRibbonAttribute::Position:
    case RenderRibbonAttribute::Velocity:
    case RenderRibbonAttribute::Facing:
    case RenderRibbonAttribute::PreviousPosition:
    case RenderRibbonAttribute::PreviousFacing:
        return 3;
    case RenderRibbonAttribute::Color:
    case RenderRibbonAttribute::DynamicParameter0:
    case RenderRibbonAttribute::DynamicParameter1:
    case RenderRibbonAttribute::DynamicParameter2:
    case RenderRibbonAttribute::DynamicParameter3:
        return 4;
    case RenderRibbonAttribute::V0RangeOverride:
    case RenderRibbonAttribute::V1RangeOverride:
        return 2;
    case RenderRibbonAttribute::Width:
    case RenderRibbonAttribute::Twist:
    case RenderRibbonAttribute::NormalizedAge:
    case RenderRibbonAttribute::MaterialRandom:
    case RenderRibbonAttribute::DistanceFromStart:
    case RenderRibbonAttribute::U0Override:
    case RenderRibbonAttribute::U1Override:
    case RenderRibbonAttribute::PreviousWidth:
    case RenderRibbonAttribute::PreviousTwist:
        return 1;
    }

    return 1;
}

RenderRibbonAttributes::RenderRibbonAttributes() noexcept {
    for (uint32 index = 0; index < RenderRibbonAttributeCount; ++index) {
        offsets[index] = RenderParticleNoAttribute;
        defaults[index] = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    const Vec4 one(1.0f, 1.0f, 1.0f, 1.0f);
    const Vec4 range(0.0f, 1.0f, 0.0f, 0.0f);
    SetDefault(RenderRibbonAttribute::Width, one);
    SetDefault(RenderRibbonAttribute::PreviousWidth, one);
    SetDefault(RenderRibbonAttribute::Color, one);
    SetDefault(RenderRibbonAttribute::DynamicParameter0, one);
    SetDefault(RenderRibbonAttribute::DynamicParameter1, one);
    SetDefault(RenderRibbonAttribute::DynamicParameter2, one);
    SetDefault(RenderRibbonAttribute::DynamicParameter3, one);
    SetDefault(RenderRibbonAttribute::V0RangeOverride, range);
    SetDefault(RenderRibbonAttribute::V1RangeOverride, range);
}

} // namespace rocks::render
