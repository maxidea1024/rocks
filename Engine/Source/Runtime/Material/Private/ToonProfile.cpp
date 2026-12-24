#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/ToonProfileDefaults.h>

namespace rocks {

namespace {

Result<void> SetToonRampKeys(TangentCurve& curve, Span<const material::ToonRampKey> keys) noexcept {
    curve.Reset();
    for (const material::ToonRampKey& key : keys) {
        if (auto added = curve.TryAddKey(key.position, key.value); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> SetToonColorRampKeys(ColorCurveSource& ramp,
                                  Span<const material::ToonRampKey> keys) noexcept {
    TangentCurve* const channels[] = {&ramp.r, &ramp.g, &ramp.b};
    for (TangentCurve* channel : channels) {
        if (auto set = SetToonRampKeys(*channel, keys); !set) {
            return set;
        }
    }

    ramp.a.Reset();
    return Result<void>::Success();
}

} // namespace

Result<void> ToonProfile::TrySetDefaultRamps() noexcept {
    if (auto set = SetToonColorRampKeys(diffuseRamp, material::ToonDefaultDiffuseRamp()); !set) {
        return set;
    }

    if (auto set = SetToonColorRampKeys(specularRamp, material::ToonDefaultSpecularRamp()); !set) {
        return set;
    }

    if (auto set =
            SetToonRampKeys(hatchingDistributionRamp.curve, material::ToonDefaultLinearRamp());
        !set) {
        return set;
    }

    return SetToonRampKeys(specularIndirectRamp.curve, material::ToonDefaultLinearRamp());
}

} // namespace rocks
