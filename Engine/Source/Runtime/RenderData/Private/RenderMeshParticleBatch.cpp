#include <RenderData/RenderMeshParticleBatch.h>

namespace rocks::render {

uint32 RenderMeshParticleAttributeComponents(RenderMeshParticleAttribute attribute) noexcept {
    switch (attribute) {
    case RenderMeshParticleAttribute::Position:
    case RenderMeshParticleAttribute::Velocity:
    case RenderMeshParticleAttribute::Scale:
    case RenderMeshParticleAttribute::PreviousPosition:
    case RenderMeshParticleAttribute::PreviousVelocity:
    case RenderMeshParticleAttribute::PreviousScale:
        return 3;
    case RenderMeshParticleAttribute::Rotation:
    case RenderMeshParticleAttribute::Color:
    case RenderMeshParticleAttribute::DynamicParameter0:
    case RenderMeshParticleAttribute::DynamicParameter1:
    case RenderMeshParticleAttribute::DynamicParameter2:
    case RenderMeshParticleAttribute::DynamicParameter3:
    case RenderMeshParticleAttribute::PreviousRotation:
        return 4;
    case RenderMeshParticleAttribute::SubImage:
    case RenderMeshParticleAttribute::CameraOffset:
    case RenderMeshParticleAttribute::NormalizedAge:
    case RenderMeshParticleAttribute::MaterialRandom:
    case RenderMeshParticleAttribute::PreviousCameraOffset:
        return 1;
    }

    return 1;
}

RenderMeshParticleAttributes::RenderMeshParticleAttributes() noexcept {
    for (uint32 index = 0; index < RenderMeshParticleAttributeCount; ++index) {
        offsets[index] = RenderParticleNoAttribute;
        defaults[index] = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    const Vec4 one(1.0f, 1.0f, 1.0f, 1.0f);
    const Vec4 identity(0.0f, 0.0f, 0.0f, 1.0f);
    SetDefault(RenderMeshParticleAttribute::Rotation, identity);
    SetDefault(RenderMeshParticleAttribute::PreviousRotation, identity);
    SetDefault(RenderMeshParticleAttribute::Scale, one);
    SetDefault(RenderMeshParticleAttribute::PreviousScale, one);
    SetDefault(RenderMeshParticleAttribute::Color, one);
    SetDefault(RenderMeshParticleAttribute::DynamicParameter0, one);
    SetDefault(RenderMeshParticleAttribute::DynamicParameter1, one);
    SetDefault(RenderMeshParticleAttribute::DynamicParameter2, one);
    SetDefault(RenderMeshParticleAttribute::DynamicParameter3, one);
}

} // namespace rocks::render
