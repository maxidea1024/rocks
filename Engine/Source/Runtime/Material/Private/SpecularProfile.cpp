#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>

namespace rocks {

namespace {

Result<void> SetWhiteCurve(ColorCurveSource& source) noexcept {
    constexpr float Ends[] = {0.0f, 1.0f};
    TangentCurve* const channels[] = {&source.r, &source.g, &source.b};
    for (TangentCurve* channel : channels) {
        channel->Reset();
        for (const float position : Ends) {
            if (auto added = channel->TryAddKey(position, 1.0f); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    source.a.Reset();
    return Result<void>::Success();
}

} // namespace

Result<void> SpecularProfile::TrySetDefaultColors() noexcept {
    if (auto set = SetWhiteCurve(viewColor); !set) {
        return set;
    }

    return SetWhiteCurve(lightColor);
}

} // namespace rocks
