#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 큰 지형의 격자 한 칸 Actor다(Docs/Design/Terrain 2.2절 — UE ALandscapeStreamingProxy,
// L/Classes/LandscapeStreamingProxy.h). 주인 Terrain을 SoftEntityId로 가리키고 그 칸의 component를
// 갖는다. 상속 공유 속성은 주인 값을 받고, 덮어쓰기 가능 공유 속성 중 표지를 붙인 것은
// overriddenSharedProperties에 이름이 남아 region 값을 지킨다(복사 규칙·토글 —
// TerrainSharedProperties, TN2b2).
//
// 사용 예:
//   auto region = world.SpawnActor<TerrainRegion>();
//   (void)world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
//       return value.terrain.Assign(ownerRef);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_TERRAIN_API TerrainRegion : public TerrainProxy {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainRegion(Allocator& allocator) noexcept;
    ~TerrainRegion() noexcept override;

    TerrainRegion* AsRegion() noexcept override {
        return this;
    }

    // 주인 Terrain이다(UE LandscapeActorRef).
    ROCKS_PROPERTY(Edit, Category = "Terrain", DisplayName = "Terrain Actor",
                   Help = "The terrain this region belongs to.")
    SoftEntityId terrain;

    // 덮어쓴 공유 속성 이름이다(UE OverriddenSharedProperties — 공유 속성 표 순서·중복 없음,
    // SetTerrainSharedPropertyOverride가 지킨다).
    ROCKS_PROPERTY()
    Array<Name> overriddenSharedProperties;
};

} // namespace rocks
