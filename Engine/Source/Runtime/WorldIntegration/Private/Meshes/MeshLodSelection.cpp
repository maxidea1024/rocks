#include <WorldIntegration/Meshes/MeshLodSelection.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// UE가 r.SkeletalMeshLODRadiusScale을 자르는 범위다.
constexpr double MinRadiusScale = 0.25;
constexpr double MaxRadiusScale = 1.0;
// 이보다 가까운 거리는 이 거리로 본다(cm² — UE ComputeBoundsScreenRadiusSquared).
constexpr double MinDistanceSquared = 1.0;

double ScreenRadiusSquared(const MeshLodView& view, const Vec3d& center, double radius) noexcept {
    const double distance = view.isPerspective ? (center - view.origin).LengthSquared() : 0.0;
    const double projected = view.screenMultiple * radius;
    return projected * projected / math::Max(MinDistanceSquared, distance);
}

// 문턱(화면 지름)이 화면의 구보다 큰지다.
bool IsSmallerThan(double screenRadiusSquared, double screenSize) noexcept {
    const double radius = screenSize * 0.5;
    return radius * radius > screenRadiusSquared;
}

int32 Finer(int32 chosen, int32 lod) noexcept {
    return chosen == NoMeshLod ? lod : math::Min(chosen, lod);
}

} // namespace

MeshLodView MeshLodViewOf(const render::ViewDesc& view) noexcept {
    const IntVec2 size = view.renderSize;
    const double aspect =
        size.x > 0 && size.y > 0 ? static_cast<double>(size.x) / static_cast<double>(size.y) : 1.0;
    MeshLodView made;
    made.origin = view.cameraLocation;
    made.isPerspective = view.projection != render::ViewProjection::Orthographic;
    const double across =
        made.isPerspective ? 1.0 / math::Tan(view.horizontalFov * 0.5) : 2.0 / view.orthoWidth;
    made.screenMultiple = 0.5 * math::Max(across, across * aspect);
    made.lodDistanceFactor = view.lodDistanceFactor;
    return made;
}

double MeshScreenSize(const MeshLodView& view, const Vec3d& center, double radius) noexcept {
    return 2.0 * math::Sqrt(ScreenRadiusSquared(view, center, radius));
}

int32 SelectStaticMeshLod(Span<const MeshLodView> views, const Vec3d& center, double radius,
                          Span<const float> screenSizes, int32 minLod,
                          float distanceScale) noexcept {
    int32 chosen = NoMeshLod;
    for (const MeshLodView& view : views) {
        const double projected = ScreenRadiusSquared(view, center, radius);
        const double scale = static_cast<double>(distanceScale) * view.lodDistanceFactor;
        int32 lod = static_cast<int32>(screenSizes.Size()) - 1;
        while (lod > minLod &&
               !IsSmallerThan(projected,
                              static_cast<double>(screenSizes[static_cast<usize>(lod)]) * scale)) {
            --lod;
        }

        chosen = Finer(chosen, math::Max(lod, minLod));
    }

    return chosen;
}

int32 SelectSkinnedMeshLod(Span<const MeshLodView> views, const Vec3d& center, double radius,
                           Span<const SkinnedMeshLodThreshold> lods, int32 currentLod,
                           float radiusScale) noexcept {
    const double scale =
        math::Clamp(static_cast<double>(radiusScale), MinRadiusScale, MaxRadiusScale);
    int32 chosen = NoMeshLod;
    for (const MeshLodView& view : views) {
        const double projected = ScreenRadiusSquared(view, center, radius * scale);
        int32 lod = static_cast<int32>(lods.Size()) - 1;
        for (; lod > 0; --lod) {
            const SkinnedMeshLodThreshold& threshold = lods[static_cast<usize>(lod)];
            const float margin = lod <= currentLod ? threshold.hysteresis : 0.0f;
            if (IsSmallerThan(projected, static_cast<double>(threshold.screenSize) +
                                             static_cast<double>(margin))) {
                break;
            }
        }

        chosen = Finer(chosen, math::Max(lod, 0));
    }

    return chosen;
}

} // namespace rocks
