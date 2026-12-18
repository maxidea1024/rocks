#include <World/LightBake/LightBakeVolumeShape.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 굽기 볼륨 역할 컴포넌트의 형상(Docs/Design/Ignis 14.8.2절).
namespace rocks {

LightBakeVolumeShapeStatus LightBakeVolumeShapeOf(const SceneComponent& role,
                                                  VolumeShape& shape) noexcept {
    if (!role.HasWorld() || role.Parent().IsNull()) {
        return LightBakeVolumeShapeStatus::ParentNotShape;
    }

    // With는 부모가 ShapeComponent가 아니면 실패한다(형 불일치 — 리버브 존과 같은 판정).
    auto visited =
        role.GetWorld().With<ShapeComponent>(role.Parent(), [&](ShapeComponent& parent) noexcept {
            auto world = parent.TryWorldVolumeShape();
            if (!world) {
                return LightBakeVolumeShapeStatus::ShapeFailed;
            }

            shape = world.Value();
            return LightBakeVolumeShapeStatus::Ok;
        });
    if (!visited) {
        return LightBakeVolumeShapeStatus::ParentNotShape;
    }

    return visited.Value();
}

} // namespace rocks
