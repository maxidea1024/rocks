// 영역 Actor 기반의 점 판정이다(Docs/Design/AiRuntime 12.7절 — UE AVolume::GetBounds·
// EncompassesPoint).
#include <World/Volume.h>

#include <Core/Diagnostics/Log.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

// 거리를 구하지 못했을 때 outDistance 값이다(UE EncompassesPoint의 −1).
constexpr double VolumeUnknownDistance = -1.0;

} // namespace

bool Volume::HasShape() const noexcept {
    if (HasWorld() && GetWorld().Resolve<ShapeComponent>(RootComponent())) {
        return true;
    }

    if (!shapeWarned_) {
        shapeWarned_ = true;
        Log::Warning(LogWorld, "Volume #{Slot} has no shape component; it encloses no point",
                     Handle().slot);
    }

    return false;
}

Optional<ComponentBounds> Volume::VolumeBounds() const noexcept {
    if (!HasShape()) {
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
    if (!HasShape()) {
        return false;
    }

    // 거리 오류(비유한 점·변환)는 거짓이고 outDistance는 −1이다(UE).
    auto distance =
        GetWorld().With<ShapeComponent>(RootComponent(), [&](ShapeComponent& shape) noexcept {
            return shape.TryDistanceToShape(point);
        });
    if (!distance) {
        if (outDistance != nullptr) {
            *outDistance = VolumeUnknownDistance;
        }

        return false;
    }

    if (outDistance != nullptr) {
        *outDistance = distance.Value();
    }

    return distance.Value() <= sphereRadius;
}

} // namespace rocks
