#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks {

// 영역 Actor의 추상 기반이다(UE AVolume — Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절
// 14). 배치 목록의 Volumes 분류가 이 파생을 모은다(UE PlacementModeModule의 IsChildOf(AVolume)).
// UE AVolume은 ABrush(BSP brush 모양) 파생이지만 Rocks에는 brush가 없어 Actor를 바로 상속하고,
// 영역 모양은 각 볼륨의 선언 Component가 맡는다(PhysicsVolume·NavMeshBoundsVolume·
// NavModifierVolume의 BoxComponent — 36.6절 12). 스스로는 만들 수 없다(Abstract).
//
// 사용 예(볼륨 파생 판정):
//   if (auto volume = types.IsA(type, ObjectTypeIdOf<Volume>()); volume && volume.Value()) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API Volume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit Volume(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

} // namespace rocks
