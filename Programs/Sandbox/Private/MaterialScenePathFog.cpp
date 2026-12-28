#include "MaterialScenePathFog.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

using namespace rocks;

namespace sandbox {

using platform::PlatformMath;

double PathGreensteinPhase(double g, double cosine) noexcept {
    const double base = 1.0 + g * g - 2.0 * g * cosine;
    return (1.0 - g * g) / (4.0 * math::Pi<double> * base * math::Sqrt(base));
}

PathFogReference::PathFogReference(const render::RenderHeightFogDesc& fog,
                                   const Vec3d& camera) noexcept
    : fog_(fog), camera_(camera) {
    for (uint32 layer = 0; layer < 2; ++layer) {
        const double extinction = 0.5 * fog.density[layer];
        const double thinning =
            PlatformMath::Log2(extinction / 1.0e-6) / static_cast<double>(fog.heightFalloff[layer]);
        bottom_ = math::Min(bottom_, fog.height[layer] - PathFogRadius);
        top_ = math::Max(top_, fog.height[layer] + math::Min(PathFogRadius, thinning));
    }
}

double PathFogReference::ExtinctionAt(double height) const noexcept {
    const double densest = PlatformMath::Log2(static_cast<double>(PathFogDensityClamp));
    double sum = 0.0;
    for (uint32 layer = 0; layer < 2; ++layer) {
        const double falling = (height - fog_.height[layer]) * fog_.heightFalloff[layer];
        sum += 0.5 * fog_.density[layer] * PlatformMath::Pow(2.0, -math::Max(falling, -densest));
    }

    return sum;
}

double PathFogReference::ExitOf(const Vec3d& start, const Vec3d& direction) const noexcept {
    const double edge = direction.z > 0.0 ? top_ : bottom_;
    const double vertical = (edge - start.z) / direction.z;
    const Vec3d offset = start - camera_;
    const double across = direction.x * direction.x + direction.y * direction.y;
    const double toward = offset.x * direction.x + offset.y * direction.y;
    const double outside =
        offset.x * offset.x + offset.y * offset.y - PathFogRadius * PathFogRadius;
    const double side = (math::Sqrt(toward * toward - across * outside) - toward) / across;
    return math::Min(vertical, side);
}

double PathFogReference::DepthTo(const Vec3d& start, const Vec3d& direction, double reach,
                                 uint32 steps) const noexcept {
    double sum = 0.0;
    for (uint32 step = 0; step < steps; ++step) {
        const double along = reach * (step + 0.5) / steps;
        sum += ExtinctionAt(start.z + direction.z * along);
    }

    return sum * reach / steps;
}

} // namespace sandbox
