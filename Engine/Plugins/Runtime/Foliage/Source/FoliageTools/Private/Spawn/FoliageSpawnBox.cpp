// 식생 볼륨의 상자(Docs/Design/Foliage 13.7절).
#include <FoliageTools/Spawn/FoliageSpawnBox.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks {

namespace {

// 수직선과 이만큼 나란한 면은 만나지 않는다고 본다.
constexpr double FoliageParallelSlope = 1.0e-9;

} // namespace

FoliageSpawnBox FoliageSpawnBox::Of(const BoxComponent& box) noexcept {
    const Transform place = box.WorldTransformOrComponents();
    const Vec3d extent = box.UnscaledBoxExtent() * place.scale;
    FoliageSpawnBox out;
    out.center = place.translation;
    for (Vec3d& axis : out.axes) {
        axis = place.rotation.RotateVector(axis);
    }

    out.half = Vec3d(math::Abs(extent.x), math::Abs(extent.y), math::Abs(extent.z));
    return out;
}

bool FoliageSpawnBox::HasInside() const noexcept {
    return half.x > 0.0 && half.y > 0.0 && half.z > 0.0;
}

Vec3d FoliageSpawnBox::Reach() const noexcept {
    const double sizes[3] = {half.x, half.y, half.z};
    Vec3d reach{};
    for (usize index = 0; index < 3; ++index) {
        const Vec3d& axis = axes[index];
        reach =
            reach + Vec3d(math::Abs(axis.x), math::Abs(axis.y), math::Abs(axis.z)) * sizes[index];
    }

    return reach;
}

Box2<double> FoliageSpawnBox::Area() const noexcept {
    const Vec3d reach = Reach();
    return Box2<double>(Vec2d(center.x - reach.x, center.y - reach.y),
                        Vec2d(center.x + reach.x, center.y + reach.y));
}

Optional<Interval<double>> FoliageSpawnBox::ClipVertical(double x, double y,
                                                         double growBy) const noexcept {
    // 가운데에서 잰 높이다. 넓힌 상자도 원래 높이를 벗어나지 않는다.
    const double tall = Reach().z;
    double low = -tall;
    double high = tall;
    const double sizes[3] = {half.x, half.y, half.z};
    for (usize index = 0; index < 3; ++index) {
        const Vec3d& axis = axes[index];
        const double size = sizes[index] + growBy;
        const double along = (x - center.x) * axis.x + (y - center.y) * axis.y;
        if (math::Abs(axis.z) < FoliageParallelSlope) {
            if (math::Abs(along) > size) {
                return {};
            }

            continue;
        }

        const double first = (-size - along) / axis.z;
        const double second = (size - along) / axis.z;
        low = math::Max(low, math::Min(first, second));
        high = math::Min(high, math::Max(first, second));
    }

    return low <= high
               ? Optional<Interval<double>>(Interval<double>{center.z + low, center.z + high})
               : Optional<Interval<double>>();
}

double FoliageSpawnBox::DistanceRatio(double x, double y) const noexcept {
    const Vec3d reach = Reach();
    const double size = math::Max(reach.x, reach.y);
    const double distance = Vec2d(x - center.x, y - center.y).Length();
    return size > distance ? distance / size : 1.0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
