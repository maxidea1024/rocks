#include <Renderer/RuntimeVirtualTextureSpace.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

RuntimeVirtualTextureSpace::RuntimeVirtualTextureSpace(const Transform& localToWorld) noexcept
    : origin(localToWorld.translation) {
    const Vec3d scale = localToWorld.scale;
    const auto axis = [&](const Vec3d& unit, double axisScale) noexcept {
        const Vec3d turned = localToWorld.rotation.RotateVector(unit);
        return axisScale < 0.0 ? turned * -1.0 : turned;
    };
    axes[0] = axis(Vec3d::UnitX(), scale.x);
    axes[1] = axis(Vec3d::UnitY(), scale.y);
    axes[2] = axis(Vec3d::UnitZ(), scale.z);
    size = Vec3d(math::Abs(scale.x), math::Abs(scale.y), math::Abs(scale.z));
    isMirrored = ((scale.x < 0.0) != (scale.y < 0.0)) != (scale.z < 0.0);
}

Vec3d RuntimeVirtualTextureSpace::ToLocal(const Vec3d& world) const noexcept {
    const Vec3d offset = world - origin;
    return Vec3d(Dot(offset, axes[0]), Dot(offset, axes[1]), Dot(offset, axes[2]));
}

Box<double>
RuntimeVirtualTextureSpace::ToLocal(const BoxSphereBounds<double>& world) const noexcept {
    const Vec3d center = ToLocal(world.origin);
    const auto extentOn = [&world](const Vec3d& axis) noexcept {
        return math::Abs(axis.x) * world.boxExtent.x + math::Abs(axis.y) * world.boxExtent.y +
               math::Abs(axis.z) * world.boxExtent.z;
    };
    const Vec3d extent(extentOn(axes[0]), extentOn(axes[1]), extentOn(axes[2]));
    return Box<double>(center - extent, center + extent);
}

Vec3d RuntimeVirtualTextureSpace::ToWorld(const Vec3d& local) const noexcept {
    return origin + axes[0] * local.x + axes[1] * local.y + axes[2] * local.z;
}

Box<double> RuntimeVirtualTextureSpace::PageBox(IntVec2 tiles,
                                                const VirtualTexturePoolLayout& layout,
                                                const VirtualTexturePage& page) const noexcept {
    // level이 하나 오를 때마다 페이지가 덮는 변이 두 배다.
    const double span = static_cast<double>(uint64{1} << page.level);
    const double width = size.x * span / tiles.x;
    const double height = size.y * span / tiles.y;
    const double border = static_cast<double>(layout.border) / layout.tileSize;
    return Box<double>(
        Vec3d((page.x - border) * width, (page.y - border) * height, 0.0),
        Vec3d((page.x + 1.0 + border) * width, (page.y + 1.0 + border) * height, size.z));
}

RuntimeVirtualTextureSpace::HeightRange RuntimeVirtualTextureSpace::WorldHeight() const noexcept {
    // 볼륨이 납작하면 나누는 수가 0이 된다.
    constexpr double MinHeightRange = 1.0;
    const double edges[] = {axes[0].z * size.x, axes[1].z * size.y, axes[2].z * size.z};
    HeightRange range;
    range.lowest = origin.z;
    range.size = 0.0;
    for (const double edge : edges) {
        range.lowest += math::Min(edge, 0.0);
        range.size += math::Abs(edge);
    }

    range.size = math::Max(range.size, MinHeightRange);
    return range;
}

bool RuntimeVirtualTextureSpace::Overlaps(const Box<double>& left,
                                          const Box<double>& right) noexcept {
    return left.min.x <= right.max.x && right.min.x <= left.max.x && left.min.y <= right.max.y &&
           right.min.y <= left.max.y && left.min.z <= right.max.z && right.min.z <= left.max.z;
}

} // namespace rocks::render
