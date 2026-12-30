#include "PolyteSphereMath.h"

#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_sphere_math {

// float로 줄일 때의 반올림보다 큰 여유다.
constexpr double RadiusMargin = 1.0 + 2.5e-7;

struct PointSource {
    Span<const Vec3> points;

    usize Size() const noexcept {
        return points.Size();
    }

    PolyteSphere At(usize index) const noexcept {
        return PolyteSphere{points[index], 0.0f};
    }
};

struct SphereSource {
    Span<const PolyteSphere> spheres;

    usize Size() const noexcept {
        return spheres.Size();
    }

    PolyteSphere At(usize index) const noexcept {
        return spheres[index];
    }
};

template <class Source>
double RadiusAround(const Source& source, const Vec3& center) noexcept {
    double radius = 0.0;
    for (usize index = 0; index < source.Size(); ++index) {
        const PolyteSphere item = source.At(index);
        radius = math::Max(radius,
                           PointDistance(center, item.center) + static_cast<double>(item.radius));
    }

    return radius;
}

template <class Source>
Vec3 BoxCenter(const Source& source) noexcept {
    Vec3d low{};
    Vec3d high{};
    for (usize index = 0; index < source.Size(); ++index) {
        const PolyteSphere item = source.At(index);
        const Vec3d center(item.center);
        const double radius = item.radius;
        const Vec3d itemLow(center.x - radius, center.y - radius, center.z - radius);
        const Vec3d itemHigh(center.x + radius, center.y + radius, center.z + radius);
        low = index == 0 ? itemLow
                         : Vec3d(math::Min(low.x, itemLow.x), math::Min(low.y, itemLow.y),
                                 math::Min(low.z, itemLow.z));
        high = index == 0 ? itemHigh
                          : Vec3d(math::Max(high.x, itemHigh.x), math::Max(high.y, itemHigh.y),
                                  math::Max(high.z, itemHigh.z));
    }

    return Vec3(static_cast<float>((low.x + high.x) * 0.5),
                static_cast<float>((low.y + high.y) * 0.5),
                static_cast<float>((low.z + high.z) * 0.5));
}

// 밖에 있는 것이 나올 때마다 구를 그쪽으로 넓히며 옮긴 가운데다(Ritter).
template <class Source>
Vec3 GrownCenter(const Source& source, const Vec3& start) noexcept {
    Vec3d center(start);
    double radius = 0.0;
    for (usize index = 0; index < source.Size(); ++index) {
        const PolyteSphere item = source.At(index);
        const Vec3d offset = Vec3d(item.center) - center;
        const double distance = offset.Length();
        const double reach = distance + static_cast<double>(item.radius);
        if (reach <= radius) {
            continue;
        }

        const double grown = math::Max((radius + reach) * 0.5, static_cast<double>(item.radius));
        if (distance > 0.0) {
            // 새 구가 지금 구를 다 감싸면 그 가운데까지만 간다.
            const double shift = math::Min(math::Max(grown - radius, 0.0), distance);
            center = center + offset * (shift / distance);
        }

        radius = grown;
    }

    return Vec3(static_cast<float>(center.x), static_cast<float>(center.y),
                static_cast<float>(center.z));
}

template <class Source>
PolyteSphere Enclose(const Source& source) noexcept {
    if (source.Size() == 0) {
        return {};
    }

    const Vec3 box = BoxCenter(source);
    const Vec3 grown = GrownCenter(source, box);
    const double boxRadius = RadiusAround(source, box);
    const double grownRadius = RadiusAround(source, grown);
    PolyteSphere sphere;
    sphere.center = grownRadius < boxRadius ? grown : box;
    sphere.radius = static_cast<float>(math::Min(grownRadius, boxRadius) * RadiusMargin);
    return sphere;
}

} // namespace polyte_sphere_math

} // namespace

double PointDistance(const Vec3& a, const Vec3& b) noexcept {
    return (Vec3d(a) - Vec3d(b)).Length();
}

PolyteSphere EnclosePoints(Span<const Vec3> points) noexcept {
    return polyte_sphere_math::Enclose(polyte_sphere_math::PointSource{points});
}

PolyteSphere EncloseSpheres(Span<const PolyteSphere> spheres) noexcept {
    return polyte_sphere_math::Enclose(polyte_sphere_math::SphereSource{spheres});
}

} // namespace rocks::polyte_build
