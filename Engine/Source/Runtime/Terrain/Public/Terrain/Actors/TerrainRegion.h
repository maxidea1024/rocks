#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <World/SoftEntityId.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

// 큰 지형의 격자 한 칸 Actor다(Docs/Design/Terrain 2.2절 — UE ALandscapeStreamingProxy,
// L/Classes/LandscapeStreamingProxy.h). 주인 Terrain을 SoftEntityId로 가리키고 그 칸의 component를
// 갖는다. 상속 공유 속성은 주인 값을 받고, 덮어쓰기 가능 공유 속성 중 마커를 붙인 것은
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

#if ROCKS_WITH_EDITOR_DATA
    // 편집 가능 판정 hook이다(Docs/Design/Terrain 2.2절 TN2b2b2 — UE ALandscapeProxy·
    // ALandscapeStreamingProxy::CanEditChange, LandscapeEdit.cpp:5941·6323). 출처가 User·Tool인
    // 편집만 본다(Tool 잠금은 Rocks 결정 — 2.2절): 상속 공유 속성은 거짓, 덮어쓰기 가능 공유 속성은
    // overriddenSharedProperties에 이름이 있을 때만 참, 그 밖의 필드는 참이다. 주인 → region
    // 복사(Propagation)·undo는 늘 참이다. World에 없는 region(prefab 원형 등 — UE IsTemplate)은
    // 상속 필드를 열고, 덮어쓰기 가능 필드는 마커가 없으면 거짓·있으면 참이다(이름 pool이 없어
    // 이름을 대조하지 못한다 — 2.2절 한계). 마커가 있는데 World 이름 pool이 없거나 이름 찾기가
    // NotFound 밖으로 실패하면 거짓과 Error 로그다. 편집 진입점(EditObjects·EditField·
    // InteractiveEdit)과 CanEditTargets가 부른다 — 직접 부를 일은 시험뿐이다. 예:
    //   bool editable = region.CanEdit(EditQuery{castShadowField, path, EditOrigin::User});
    bool CanEdit(const EditQuery& query) const noexcept;

    // 이 region이 공유 속성 name(테이블의 이름, ASCII 대소문자 무시)을 덮어썼는지다(UE
    // ALandscapeStreamingProxy::IsSharedPropertyOverridden). World 밖에서는 이름을 대조하지 못해
    // 마커가 하나라도 있으면 참이다. World의 이름 pool이 없거나 이름 찾기가 NotFound 밖으로
    // 실패하면 거짓과 Error 로그다. 예: const bool isOwn = region.IsOverridden("castShadow");
    bool IsOverridden(StringView name) const noexcept;

    // region은 지형의 일부라 혼자 복제하지 않는다(UE ALandscapeStreamingProxy::ShouldExport).
    // 지형을 복제하면 함께 복제된다(Docs/Design/Terrain 19장).
    bool CanBeDuplicated() const noexcept override {
        return false;
    }

    // TerrainProxy의 것에 더해, 도구가 지은 이름이면 새 주인의 이름으로 다시 짓는다.
    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override;

    // 등록된 지형의 주인이다(UE ALandscapeStreamingProxy::GetSceneOutlinerParent). 없으면 null이다.
    ObjectHandle OutlinerParent() const noexcept override;
#endif

    // 주인 Terrain이다(UE LandscapeActorRef). 지형 도구만 바꾼다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Terrain", DisplayName = "Terrain Actor",
                   Help = "The terrain this region belongs to.")
    SoftEntityId terrain;

    // 덮어쓴 공유 속성 이름이다(UE OverriddenSharedProperties — 공유 속성 테이블 순서·중복 없음,
    // SetTerrainSharedPropertyOverride가 지킨다).
    ROCKS_PROPERTY()
    Array<Name> overriddenSharedProperties;
};

} // namespace rocks
