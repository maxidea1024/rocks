#include <Renderer/VolumetricFogGrid.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 볼륨 안개 froxel 격자다(Docs/Design/Renderer 40.5a절 VF1).
namespace rocks::render {

namespace {

// supersample 수 단계다(UE).
constexpr uint32 VolumetricFogSupersampleSteps[] = {1, 4, 8, 16};

int32 VolumetricFogDivideRoundUp(int32 value, uint32 divisor) noexcept {
    return (value + static_cast<int32>(divisor) - 1) / static_cast<int32>(divisor);
}

} // namespace

uint32 SnapVolumetricFogSupersampleCount(uint32 count) noexcept {
    for (const uint32 step : VolumetricFogSupersampleSteps) {
        if (count <= step) {
            return step;
        }
    }

    return VolumetricFogSupersampleSteps[3];
}

uint32 VolumetricFogEffectivePixelSize(IntVec2 renderSize, uint32 pixelSize,
                                       int32 maxDimension) noexcept {
    if (pixelSize == 0 || maxDimension <= 0) {
        return 0;
    }

    uint32 size = pixelSize;
    while (VolumetricFogDivideRoundUp(renderSize.x, size) > maxDimension ||
           VolumetricFogDivideRoundUp(renderSize.y, size) > maxDimension) {
        ++size;
    }

    return size;
}

IntVec3 VolumetricFogGridSize(IntVec2 renderSize, uint32 pixelSize, uint32 sizeZ,
                              int32 maxDimension) noexcept {
    const uint32 size = VolumetricFogEffectivePixelSize(renderSize, pixelSize, maxDimension);
    if (size == 0 || sizeZ == 0 || renderSize.x <= 0 || renderSize.y <= 0) {
        return IntVec3(0, 0, 0);
    }

    return IntVec3(VolumetricFogDivideRoundUp(renderSize.x, size),
                   VolumetricFogDivideRoundUp(renderSize.y, size), static_cast<int32>(sizeZ));
}

Vec3d VolumetricFogGridZParams(double nearPlane, double farPlane, uint32 sizeZ,
                               double scale) noexcept {
    const double n = nearPlane + VolumetricFogNearOffset;
    const double f = farPlane > n ? farPlane : n + 1.0;
    const double s = scale;
    const double o =
        (f - n * platform::PlatformMath::Pow(2.0, static_cast<double>(sizeZ) / s)) / (f - n);
    const double b = (1.0 - o) / n;
    return Vec3d(b, o, s);
}

double VolumetricFogZSliceFromDepth(double depth, const Vec3d& zParams) noexcept {
    return platform::PlatformMath::Log2(depth * zParams.x + zParams.y) * zParams.z;
}

double VolumetricFogDepthFromZSlice(double slice, const Vec3d& zParams) noexcept {
    return (platform::PlatformMath::Pow(2.0, slice / zParams.z) - zParams.y) / zParams.x;
}

} // namespace rocks::render
