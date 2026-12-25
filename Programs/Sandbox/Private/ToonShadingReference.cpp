#include "ToonShadingReference.h"

#include "ForwardLightingReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double HatchingSteps = 4.0;
constexpr double MinRampWeight = 0.0001;
constexpr double MinQuantizedReflection = 0.001;

double Mix(double a, double b, double t) noexcept {
    return a + (b - a) * t;
}

} // namespace

render::RenderToonRampSample ReferenceToonRamp(Span<const render::RenderToonRampSample> ramp,
                                               uint32 resolution, double position) noexcept {
    render::RenderToonRampSample result;
    if (ramp.Size() != render::RenderToonRampSamples || resolution < 2) {
        return result;
    }

    const double width = resolution;
    const double x = math::Clamp(math::Clamp(position, 0.0, 1.0) * width - 0.5, 0.0, width - 1.0);
    const double left = math::Min(math::Floor(x), width - 2.0);
    const double weight = x - left;
    // texel 가운데의 표본이다.
    const uint32 half = (render::RenderToonRampSamples - 1) / (2 * resolution);
    const uint32 column = static_cast<uint32>(left);
    const render::RenderToonRampSample& a = ramp[(2 * column + 1) * half];
    const render::RenderToonRampSample& b = ramp[(2 * column + 3) * half];
    for (uint32 channel = 0; channel < 3; ++channel) {
        result.diffuse[channel] =
            static_cast<float>(Mix(a.diffuse[channel], b.diffuse[channel], weight));
        result.specular[channel] =
            static_cast<float>(Mix(a.specular[channel], b.specular[channel], weight));
    }

    result.hatching = static_cast<float>(Mix(a.hatching, b.hatching, weight));
    result.specularIndirect =
        static_cast<float>(Mix(a.specularIndirect, b.specularIndirect, weight));
    return result;
}

double ReferenceToonTransmittance(const ReferenceToonSurface& toon, double transmittance) noexcept {
    if (!(toon.hatchingStrength > 0.0)) {
        return transmittance;
    }

    const double ramped = ReferenceToonRamp(toon.ramp, toon.resolution, transmittance).hatching;
    const double level = math::Clamp(ramped, 0.0, 1.0) * HatchingSteps;
    // 진한 것부터 A, B, G, R, 흰색 순이다.
    const double tones[] = {toon.hatching[3], toon.hatching[2], toon.hatching[1], toon.hatching[0],
                            1.0};
    double shade = tones[0];
    for (uint32 step = 1; step < 5; ++step) {
        shade = Mix(shade, tones[step], math::Clamp(level - (step - 1.0), 0.0, 1.0));
    }

    return Mix(1.0, shade, toon.hatchingStrength);
}

Vec3d ReferenceToonUnifiedRamp(const ReferenceToonSurface& toon,
                               const Vec2d& accumulated) noexcept {
    const double position = accumulated.y / math::Max(accumulated.x, MinRampWeight);
    const render::RenderToonRampSample sample =
        ReferenceToonRamp(toon.ramp, toon.resolution, position);
    return Vec3d(sample.diffuse[0], sample.diffuse[1], sample.diffuse[2]);
}

Vec3d ReferenceToonQuantize(Span<const render::RenderToonRampSample> ramp, uint32 resolution,
                            double repetition, const Vec3d& color) noexcept {
    if (!(repetition > 0.0)) {
        return color;
    }

    const auto logarithm = [](double channel) noexcept {
        return platform::PlatformMath::Log(math::Max(channel, MinQuantizedReflection));
    };
    Vec3d hsv = ReferenceRgbToHsvBranchless(
        Vec3d(logarithm(color.x), logarithm(color.y), logarithm(color.z)));
    const double level = hsv.z * repetition;
    const double whole = math::Floor(level);
    const double ramped = ReferenceToonRamp(ramp, resolution, level - whole).specularIndirect;
    hsv.z = (whole + ramped) / repetition;
    const Vec3d stepped = ReferenceHsvToRgb(hsv);
    return Vec3d(platform::PlatformMath::Exp(stepped.x), platform::PlatformMath::Exp(stepped.y),
                 platform::PlatformMath::Exp(stepped.z));
}

} // namespace sandbox
