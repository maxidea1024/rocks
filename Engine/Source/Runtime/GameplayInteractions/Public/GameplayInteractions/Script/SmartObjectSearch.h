#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <Tags/Tag.h>

namespace rocks {

// Sparks가 찾는 자리가 갖출 것이다(Docs/Design/SmartObject 7.2절). C++는 SmartObjectRequestFilter를
// 쓴다. 활동 태그의 세 목록은 모두 맞아야 하고, 빈 목록은 보지 않는다. 기본값은 지금 예약할 수 있는
// 모든 자리다.
//
// 사용 예(Sparks):
//   var search = SmartObjectSearch();
//   search.AnyActivityTags.Add(Tag("Activity.Sit"));
//   let slots = World.System<SmartObjectSystem>().Find(search, Location, vec3(500, 500, 200),
//   this);
ROCKS_STRUCT(ScriptType)
struct SmartObjectSearch {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectSearch(Allocator& allocator) noexcept
        : userTags(allocator), anyActivityTags(allocator), allActivityTags(allocator),
          noActivityTags(allocator) {
    }

    // 사용자의 태그다. 비면 사용자가 가진 태그를 쓴다.
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet userTags;
    // 자리의 활동 태그에 하나라도 있어야 한다.
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet anyActivityTags;
    // 자리의 활동 태그에 모두 있어야 한다.
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet allActivityTags;
    // 자리의 활동 태그에 하나도 없어야 한다.
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet noActivityTags;
    // 이 행동이 있는 자리만 찾는다. 비면 보지 않는다.
    ROCKS_PROPERTY(ScriptWritable) ClassRef<SmartObjectBehaviorDefinition> behavior;
    // 이 우선순위로 예약할 수 있는 자리를 찾는다. ClaimNearest는 이것으로 예약한다.
    ROCKS_PROPERTY(ScriptWritable)
    SmartObjectClaimPriority claimPriority = SmartObjectClaimPriority::Normal;
    // 선택 조건을 평가한다.
    ROCKS_PROPERTY(ScriptWritable) bool evaluateConditions = true;
    // 예약하거나 점유한 자리도 찾는다.
    ROCKS_PROPERTY(ScriptWritable) bool includeClaimedSlots = false;
    // 켜진 객체의 꺼진 자리도 찾는다.
    ROCKS_PROPERTY(ScriptWritable) bool includeDisabledSlots = false;
};

} // namespace rocks
