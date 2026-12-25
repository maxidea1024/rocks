#include <RenderData/RenderParticles.h>

namespace rocks::render {

uint32 RenderSpriteAttributeComponents(RenderSpriteAttribute attribute) noexcept {
    switch (attribute) {
    case RenderSpriteAttribute::Position:
    case RenderSpriteAttribute::Velocity:
    case RenderSpriteAttribute::Facing:
    case RenderSpriteAttribute::Alignment:
    case RenderSpriteAttribute::PreviousPosition:
    case RenderSpriteAttribute::PreviousVelocity:
    case RenderSpriteAttribute::PreviousFacing:
    case RenderSpriteAttribute::PreviousAlignment:
        return 3;
    case RenderSpriteAttribute::Color:
    case RenderSpriteAttribute::DynamicParameter0:
    case RenderSpriteAttribute::DynamicParameter1:
    case RenderSpriteAttribute::DynamicParameter2:
    case RenderSpriteAttribute::DynamicParameter3:
        return 4;
    case RenderSpriteAttribute::Size:
    case RenderSpriteAttribute::UvScale:
    case RenderSpriteAttribute::Pivot:
    case RenderSpriteAttribute::PreviousSize:
    case RenderSpriteAttribute::PreviousPivot:
        return 2;
    case RenderSpriteAttribute::Rotation:
    case RenderSpriteAttribute::SubImage:
    case RenderSpriteAttribute::CameraOffset:
    case RenderSpriteAttribute::NormalizedAge:
    case RenderSpriteAttribute::MaterialRandom:
    case RenderSpriteAttribute::PreviousRotation:
    case RenderSpriteAttribute::PreviousCameraOffset:
        return 1;
    }

    return 1;
}

RenderSpriteAttributes::RenderSpriteAttributes() noexcept {
    for (uint32 index = 0; index < RenderSpriteAttributeCount; ++index) {
        offsets[index] = RenderParticleNoAttribute;
        defaults[index] = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    const Vec4 size(50.0f, 50.0f, 0.0f, 0.0f);
    const Vec4 axis(1.0f, 0.0f, 0.0f, 0.0f);
    const Vec4 center(0.5f, 0.5f, 0.0f, 0.0f);
    const Vec4 one(1.0f, 1.0f, 1.0f, 1.0f);
    SetDefault(RenderSpriteAttribute::Size, size);
    SetDefault(RenderSpriteAttribute::PreviousSize, size);
    SetDefault(RenderSpriteAttribute::Color, one);
    SetDefault(RenderSpriteAttribute::Facing, axis);
    SetDefault(RenderSpriteAttribute::PreviousFacing, axis);
    SetDefault(RenderSpriteAttribute::Alignment, axis);
    SetDefault(RenderSpriteAttribute::PreviousAlignment, axis);
    SetDefault(RenderSpriteAttribute::UvScale, Vec4(1.0f, 1.0f, 0.0f, 0.0f));
    SetDefault(RenderSpriteAttribute::Pivot, center);
    SetDefault(RenderSpriteAttribute::PreviousPivot, center);
    SetDefault(RenderSpriteAttribute::DynamicParameter0, one);
    SetDefault(RenderSpriteAttribute::DynamicParameter1, one);
    SetDefault(RenderSpriteAttribute::DynamicParameter2, one);
    SetDefault(RenderSpriteAttribute::DynamicParameter3, one);
}

} // namespace rocks::render
