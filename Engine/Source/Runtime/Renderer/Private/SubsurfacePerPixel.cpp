#include <Renderer/SubsurfacePerPixel.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/SubsurfacePerPixelLayout.h>
#include <Shared/SubsurfaceProfileLayout.h>
#include <Shared/SubsurfaceTileLayout.h>

namespace rocks::render {

namespace {

double PerpendicularScaling(double albedo) noexcept {
    const double value = math::Abs(albedo - 0.8);
    return 1.85 - albedo + 7.0 * value * value * value;
}

double ReferenceScaling() noexcept {
    const double value = static_cast<double>(SubsurfacePerPixelReferenceAlbedo) - 0.33;
    return 3.5 + 100.0 * value * value * value * value;
}

double PerPixelCdf(double distance, double radius) noexcept {
    return 1.0 - 0.25 * platform::PlatformMath::Exp(-radius / distance) -
           0.75 * platform::PlatformMath::Exp(-radius / (3.0 * distance));
}

double ScatterDistance(double meanFreePathCm, double albedo) noexcept {
    return meanFreePathCm * SubsurfaceBurleyCmToMm /
           (static_cast<double>(SubsurfacePerPixelMeanFreePathScale) *
            PerpendicularScaling(albedo));
}

double EncodeDistance(double distanceMm) noexcept {
    const double minimum =
        platform::PlatformMath::Pow(2.0, static_cast<double>(SubsurfacePerPixelLog2Minimum));
    const double log2Distance = platform::PlatformMath::Log(math::Max(distanceMm, minimum)) /
                                platform::PlatformMath::Log(2.0);
    return math::Clamp((log2Distance - SubsurfacePerPixelLog2Minimum) / SubsurfacePerPixelLog2Range,
                       0.0, 1.0);
}

double DecodeDistance(double code) noexcept {
    return platform::PlatformMath::Pow(2.0, code * SubsurfacePerPixelLog2Range +
                                                SubsurfacePerPixelLog2Minimum);
}

double LargestComponent(const Vec3d& value) noexcept {
    return math::Max(value.x, math::Max(value.y, value.z));
}

} // namespace

bool SubsurfaceIsPerPixel(uint32 profileNumber) noexcept {
    return profileNumber == SubsurfacePerPixelProfileRow;
}

Vec3d SubsurfaceScatterDistance(const Vec3d& meanFreePathCm, const Vec3d& albedo) noexcept {
    return Vec3d(ScatterDistance(meanFreePathCm.x, albedo.x),
                 ScatterDistance(meanFreePathCm.y, albedo.y),
                 ScatterDistance(meanFreePathCm.z, albedo.z));
}

Vec3d EncodeSubsurfaceScatterDistance(const Vec3d& distanceMm) noexcept {
    return Vec3d(EncodeDistance(distanceMm.x), EncodeDistance(distanceMm.y),
                 EncodeDistance(distanceMm.z));
}

Vec3d DecodeSubsurfaceScatterDistance(const Vec3d& code) noexcept {
    return Vec3d(DecodeDistance(code.x), DecodeDistance(code.y), DecodeDistance(code.z));
}

SubsurfaceBurleyParameters PerPixelSubsurfaceBurleyParameters(const Vec3d& distanceMm) noexcept {
    const double albedo = SubsurfacePerPixelReferenceAlbedo;
    const Vec3d path = distanceMm * ReferenceScaling();
    SubsurfaceBurleyParameters parameters;
    parameters.surfaceAlbedo = Vec4d(albedo, albedo, albedo, albedo);
    parameters.diffuseMeanFreePath = Vec4d(path.x, path.y, path.z, LargestComponent(path));
    parameters.worldUnitScale = 1.0;
    parameters.surfaceOpacity = 1.0;
    return parameters;
}

Vec4d SubsurfacePerPixelKernel(const Vec3d& distanceMm, uint32 index, uint32 count) noexcept {
    const double radius = math::Max(LargestComponent(distanceMm) * ReferenceScaling(),
                                    static_cast<double>(SubsurfacePerPixelMinimumRadius));
    const double range = 2 * count - 1 > SubsurfacePerPixelWideKernelSamples
                             ? SubsurfacePerPixelWideKernelRange
                             : SubsurfacePerPixelKernelRange;
    const double last = static_cast<double>(count - 1);
    const auto squared = [range, last](double position) noexcept {
        const double r = range * position / last;
        return r * r / range;
    };
    const double inner = index == 0 ? 0.0 : radius * squared(index - 0.5);
    const double outer = radius * squared(index + 0.5);
    const double limit = radius * range * (1.0 + 0.5 / last);
    const auto weight = [inner, outer, limit](double distance) noexcept {
        return (PerPixelCdf(distance, outer) - PerPixelCdf(distance, inner)) /
               PerPixelCdf(distance, limit);
    };
    const double position =
        SubsurfacePerPixelKernelPositionScale * squared(index) * (radius / SubsurfaceBurleyCmToMm) /
        (static_cast<double>(SubsurfaceRadiusScale) * SubsurfaceKernelTableMaxA);
    return Vec4d(weight(distanceMm.x), weight(distanceMm.y), weight(distanceMm.z), position);
}

double SubsurfacePerPixelRadiusScale(const Vec3d& distanceMm) noexcept {
    return SubsurfacePerPixelKernel(distanceMm, SubsurfaceKernel2Size - 1u, SubsurfaceKernel2Size)
               .w *
           SubsurfaceKernelTableMaxA;
}

Vec3d SubsurfacePerPixelTransmittance(const Vec3d& meanFreePathCm, const Vec3d& albedo,
                                      double opticalDepth) noexcept {
    const double minimum = SubsurfacePerPixelMinimumMeanFreePath;
    const double mean = (meanFreePathCm.x + meanFreePathCm.y + meanFreePathCm.z) / 3.0;
    const double thickness = opticalDepth * math::Max(mean, minimum);
    const auto transmit = [minimum, thickness](double path, double color) noexcept {
        const double falloff = PerpendicularScaling(color) * thickness / math::Max(path, minimum);
        return 0.25 * (platform::PlatformMath::Exp(-falloff) +
                       3.0 * platform::PlatformMath::Exp(-falloff / 3.0));
    };
    return Vec3d(transmit(meanFreePathCm.x, albedo.x), transmit(meanFreePathCm.y, albedo.y),
                 transmit(meanFreePathCm.z, albedo.z));
}

} // namespace rocks::render
