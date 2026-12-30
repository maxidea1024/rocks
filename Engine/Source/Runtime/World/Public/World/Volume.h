#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 영역 Actor의 추상 기반이다(UE AVolume — Docs/Design/RocksStrata 36.3절
// 14). 배치 목록의 Volumes 분류가 이 파생을 모은다(UE PlacementModeModule의 IsChildOf(AVolume)).
// UE AVolume은 ABrush(BSP brush 모양) 파생이지만 Rocks에는 brush가 없어 Actor를 바로 상속하고,
// 영역 모양은 각 볼륨의 선언 Component가 맡는다(PhysicsVolume·NavMeshBoundsVolume·
// NavModifierVolume의 BoxComponent — 36.6절 12). 스스로는 만들 수 없다(Abstract).
//
// 사용 예(볼륨 파생 판정):
//   if (auto volume = types.IsA(type, ObjectTypeIdOf<Volume>()); volume && volume.Value()) { ... }
// 사용 예(점 판정 — Docs/Design/AiRuntime 12.7절):
//   if (volume.EncompassesPoint(location)) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API Volume : public Actor {
    ROCKS_GENERATED_BODY()
public:
    explicit Volume(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 영역 bounds다(UE AVolume::GetBounds — 뿌리 ShapeComponent의 Bounds()). 뿌리가 형상이 아니면
    // Actor마다 한 번 Warning 뒤 비었다(World 밖도 비었다).
    Optional<ComponentBounds> VolumeBounds() const noexcept;

    // 점이 영역 안인지다(UE AVolume::EncompassesPoint): 뿌리 형상까지 거리가 sphereRadius 이하면
    // 참이고 outDistance(null 아니면)에 거리를 쓴다. 뿌리 형상이 없으면 Actor마다 한 번 Warning 뒤
    // 거짓(UE "No BrushComponent" — outDistance는 그대로), 거리 오류(비유한 점·변환)는 거짓이고
    // outDistance는 −1이다(UE).
    bool EncompassesPoint(const Vec3d& point, double sphereRadius = 0.0,
                          double* outDistance = nullptr) const noexcept;

private:
    // 뿌리가 ShapeComponent인지다(아니면 Actor마다 한 번 Warning).
    bool HasShape() const noexcept;

    // 형상 없음 Warning을 냈는지다.
    ROCKS_NATIVE() mutable bool shapeWarned_ = false;
};

} // namespace rocks
