#include <Renderer/LayeredRoughRefraction.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RoughRefraction.h>

// 겉층의 거친 굴절의 CPU 참조 식이다(Docs/Design/LayeredSurface 11.2절).
namespace rocks::render {

namespace {

constexpr double LayeredRoughMinimumPixelSize = 1.0e-6;

} // namespace

double LayeredRoughRefractionPixels(double roughness, double thickness, double blurScale,
                                    double pixelRadius) noexcept {
    const double deviation = RoughRefractionDeviation(roughness) * math::Max(thickness, 0.0) *
                             platform::PlatformMath::Sqrt(math::Max(blurScale, 0.0));
    return deviation / math::Max(2.0 * pixelRadius, LayeredRoughMinimumPixelSize);
}

} // namespace rocks::render
