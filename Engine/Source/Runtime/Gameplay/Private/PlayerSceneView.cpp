#include <Gameplay/PlayerSceneView.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

namespace rocks {

bool PlayerSceneView::IsValid() const noexcept {
    return viewProjection.IsFinite() && origin.IsFinite() && rectMin.IsFinite() &&
           rectSize.IsFinite() && rectSize.x > 0 && rectSize.y > 0;
}

bool PlayerSceneView::Contains(Vec2 pixel) const noexcept {
    return pixel.x >= rectMin.x && pixel.y >= rectMin.y && pixel.x < rectMin.x + rectSize.x &&
           pixel.y < rectMin.y + rectSize.y;
}

bool PlayerSceneView::MightSee(const ComponentBounds& bounds) const noexcept {
    constexpr uint32 CornerCount = 8;
    // 여덟 꼭짓점이 모두 같은 면의 바깥이면 상자도 바깥이다.
    bool allLeft = true, allRight = true, allBelow = true, allAbove = true, allBehind = true;
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        const Vec3d at =
            bounds.origin + Vec3d((corner & 1) != 0 ? bounds.boxExtent.x : -bounds.boxExtent.x,
                                  (corner & 2) != 0 ? bounds.boxExtent.y : -bounds.boxExtent.y,
                                  (corner & 4) != 0 ? bounds.boxExtent.z : -bounds.boxExtent.z);
        const auto clip = viewProjection.TransformVector4({at.x, at.y, at.z, 1});
        if (!clip.IsFinite()) {
            return true;
        }

        allLeft = allLeft && clip.x < -clip.w;
        allRight = allRight && clip.x > clip.w;
        allBelow = allBelow && clip.y < -clip.w;
        allAbove = allAbove && clip.y > clip.w;
        allBehind = allBehind && clip.w <= 0;
    }

    return !allLeft && !allRight && !allBelow && !allAbove && !allBehind;
}

bool PlayerSceneView::RayThrough(Vec2 pixel, Vec3d& start, Vec3d& direction) const noexcept {
    // 방향을 재는 두 번째 점의 깊이다. 먼 면(0)은 무한히 멀 수 있다.
    constexpr double MiddleDepth = 0.5;
    auto inverse = viewProjection.TryInverse();
    if (!inverse || !IsValid() || !pixel.IsFinite()) {
        return false;
    }

    const double x = (double(pixel.x) - rectMin.x) / rectSize.x * 2.0 - 1.0;
    const double y = 1.0 - (double(pixel.y) - rectMin.y) / rectSize.y * 2.0;
    const auto front = inverse.Value().TransformVector4({x, y, 1.0, 1.0});
    const auto middle = inverse.Value().TransformVector4({x, y, MiddleDepth, 1.0});
    if (front.w == 0 || middle.w == 0) {
        return false;
    }

    const Vec3d from(front.x / front.w, front.y / front.w, front.z / front.w);
    const Vec3d through(middle.x / middle.w, middle.y / middle.w, middle.z / middle.w);
    const Vec3d along = through - from;
    auto unit = along.TryNormalize();
    if (!unit) {
        return false;
    }

    start = from;
    direction = unit.Value();
    return true;
}

bool PlayerSceneView::Project(const Vec3d& world, Vec2& pixel) const noexcept {
    const auto clip = viewProjection.TransformVector4({world.x, world.y, world.z, 1.0});
    if (!clip.IsFinite() || clip.w <= 0.0 || !IsValid()) {
        return false;
    }

    const Vec2 at(static_cast<float>(rectMin.x + (clip.x / clip.w + 1.0) * 0.5 * rectSize.x),
                  static_cast<float>(rectMin.y + (1.0 - clip.y / clip.w) * 0.5 * rectSize.y));
    if (!at.IsFinite()) {
        return false;
    }

    pixel = at;
    return true;
}

} // namespace rocks
