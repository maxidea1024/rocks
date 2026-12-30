#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectRejection.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>

namespace rocks {

// 찾는 자리가 갖출 것이다(UE FSmartObjectRequestFilter — Docs/Design/SmartObject 4.7절). 기본값은
// 지금 예약할 수 있는 모든 자리다.
//
// 사용 예:
//   SmartObjectRequestFilter filter(allocator);
//   (void)filter.behaviorClasses.TryPushBack(ClassRef<SmartObjectBehaviorDefinition>(sitClass));
//   auto found = objects->FindSmartObject(box, filter, user);
ROCKS_STRUCT()
struct SmartObjectRequestFilter {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectRequestFilter(Allocator& allocator) noexcept
        : userTags(allocator), activityRequirements(allocator), behaviorClasses(allocator) {
    }

    // 사용자의 태그다. 정의의 사용자 태그 질의와 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") tags::TagSet userTags;
    // 자리의 활동 태그가 맞아야 할 질의다. 비면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") tags::TagQuery activityRequirements;
    // 이 가운데 하나의 행동이 있는 자리만 찾는다. 비면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    Array<ClassRef<SmartObjectBehaviorDefinition>> behaviorClasses;
    // 이 우선순위로 예약할 수 있는 자리를 찾는다. 더 낮은 우선순위로 예약만 한 자리도 든다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    SmartObjectClaimPriority claimPriority = SmartObjectClaimPriority::Normal;
    // 선택 조건을 평가한다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") bool evaluateConditions = true;
    // 예약하거나 점유한 자리도 찾는다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") bool includeClaimedSlots = false;
    // 켜진 객체의 꺼진 자리도 찾는다. 꺼진 객체는 늘 거른다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") bool includeDisabledSlots = false;

    // 객체를 받을지 정하는 코드다. predicateData를 그대로 준다. 이 안에서는 subsystem을 고칠 수
    // 없다.
    using Predicate = bool (*)(void* data, SmartObjectHandle object) noexcept;
    ROCKS_NATIVE() Predicate predicate = nullptr;
    ROCKS_NATIVE() void* predicateData = nullptr;
    // 거른 까닭을 받을 목록이다. 부르는 쪽이 찾는 동안 살려 둔다.
    ROCKS_NATIVE() Array<SmartObjectRejection>* rejections = nullptr;
};

} // namespace rocks
