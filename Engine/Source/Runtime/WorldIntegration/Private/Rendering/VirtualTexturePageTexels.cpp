#include "VirtualTexturePageTexels.h"

#include <Core/Math/MathUtility.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks {

double
VirtualTexturePageTexelLength(const render::RenderVirtualTextureVolumeDesc& volume,
                              const render::RenderVirtualTextureTileSettings& settings) noexcept {
    const Vec3d& size = volume.localToWorld.scale;
    const bool hasRoom = size.x > 0.0 && size.y > 0.0 && size.z > 0.0;
    if (!settings.enabled || !hasRoom ||
        CheckRuntimeVirtualTexture(volume.values) != RuntimeVirtualTextureIssue::None) {
        return 0.0;
    }

    // 타일 수가 2^20까지 갈 수 있어 texel 수는 double로 센다.
    const IntVec2 tiles = RuntimeVirtualTextureTiles(
        volume.values, size.x, size.y, settings.TileCountBias(volume.scalabilityGroup));
    const double tileTexels = static_cast<double>(volume.values.tileSize);
    return math::Min(size.x / (static_cast<double>(tiles.x) * tileTexels),
                     size.y / (static_cast<double>(tiles.y) * tileTexels));
}

double VirtualTextureTiltScale(const Transform& volume, const Vec3d& up) noexcept {
    if (up == Vec3d(0.0, 0.0, 0.0)) {
        return 1.0;
    }

    const Vec3d axis = volume.TransformDirection(Vec3d(0.0, 0.0, 1.0));
    return math::Min(math::Abs(Dot(axis, up)), 1.0);
}

} // namespace rocks
