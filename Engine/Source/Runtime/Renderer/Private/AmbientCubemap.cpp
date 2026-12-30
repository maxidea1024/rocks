#include <Renderer/AmbientCubemap.h>

#include <Platform/PlatformMath.h>

namespace rocks::render {

double AmbientCubemapMipCount(uint32 width) noexcept {
    return width == 0 ? 0.0 : platform::PlatformMath::Log2(static_cast<double>(width)) + 1.0;
}

double AmbientCubemapDiffuseMip(double mipCount) noexcept {
    return mipCount - AmbientCubemapDiffuseConvolveMipLevel;
}

double AmbientCubemapSpecularMip(double roughness, double mipCount) noexcept {
    const double clamped =
        roughness > AmbientCubemapMinRoughness ? roughness : AmbientCubemapMinRoughness;
    const double level = AmbientCubemapRoughestLevel -
                         AmbientCubemapRoughnessMipScale * platform::PlatformMath::Log2(clamped);
    return mipCount - 1.0 - level;
}

Vec3d AmbientCubemapAverageColor(const Vec3d (&faces)[6]) noexcept {
    Vec3d sum(0.0, 0.0, 0.0);
    for (const Vec3d& face : faces) {
        sum = sum + face;
    }

    return sum / 6.0;
}

} // namespace rocks::render
