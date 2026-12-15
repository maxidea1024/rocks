// 영역 Actor 기반의 점 판정이다(Docs/Design/AiRuntime 12.7절 — UE AVolume::GetBounds·
// EncompassesPoint).
#include <World/Volume.h>

#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/World.h>
#include <Core/Diagnostics/Log.h>
#include <World/WorldLog.h>

namespace rocks {

Optional<ComponentBounds> Volume::VolumeBounds() const noexcept {
    if (!HasWorld()) {
        return {};
    }

    auto bounds = GetWorld().With<ShapeComponent>(
        RootComponent(), [](ShapeComponent& shape) noexcept { return shape.Bounds(); });
    if (!bounds) {
        return {};
    }

    return bounds.Value();
}

bool Volume::EncompassesPoint(const Vec3d& point, double sphereRadius,
                              double* outDistance) const noexcept {
    if (!HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    if (!world.Resolve<ShapeComponent>(RootComponent())) {
        if (!shapeWarned_) {
            shapeWarned_ = true;
            Log::Warning(LogWorld,
                         "Volume #{Slot} has no shape component; EncompassesPoint is false",
                         Handle().slot);
        }

        return false;
    }

    // 거리 오류(비유한 점·변환)는 거짓이다.
    auto distance =
        world.With<ShapeComponent>(RootComponent(), [&](ShapeComponent& shape) noexcept {
            return shape.TryDistanceToShape(point);
        });
    if (!distance) {
        return false;
    }

    if (outDistance != nullptr) {
        *outDistance = distance.Value();
    }

    return distance.Value() <= sphereRadius;
}

} // namespace rocks
