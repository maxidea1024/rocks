#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/Interactive/FoliageSpringSettings.h>

namespace rocks {

Result<void> FoliageSpringSettings::Validate(const FoliageSpringSettings& settings) noexcept {
    for (const float value :
         {settings.damageImpulseScale, settings.touchImpulseScale, settings.stiffness,
          settings.stiffnessQuadratic, settings.damping, settings.maxDamageImpulse,
          settings.maxTouchImpulse, settings.maxForce}) {
        if (!math::IsFinite(value) || value < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
