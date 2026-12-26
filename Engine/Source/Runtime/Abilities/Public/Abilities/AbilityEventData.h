#pragma once

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityTargetData.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// 능력을 시작시키는 이벤트다(UE FGameplayEventData — Docs/Design/Abilities 6.6절). 객체는 약하게
// 가리킨다. 살아 있는지는 쓰는 쪽이 본다.
//
// 사용 예(피한 쪽이 반격한다):
//   AbilityEventData dodged{.tag = DodgeTag.Id(), .instigator = attacker, .target = self};
//   (void)SendAbilityEvent(world, self, dodged);
struct ROCKS_ABILITIES_API AbilityEventData {
    // 받은 이벤트를 뒤에 쓰려면 베낀다. 오류: context.custom이나 targetData에 베낄 수 없는 구조체가
    // 있으면 Unsupported, 할당 실패.
    Result<AbilityEventData> TryClone(Allocator& allocator) const noexcept;

    // context를 비워 두고 베낀다. context를 쓰지 않는 쪽은 custom을 베낄 수 있는지와 상관없다.
    // 오류: targetData에 베낄 수 없는 구조체가 있으면 Unsupported, 할당 실패.
    Result<AbilityEventData> TryCloneWithoutContext(Allocator& allocator) const noexcept;

    // 이벤트의 이름이다. 비울 수 없다.
    tags::TagId tag{};
    // 게임이 정하는 크기다. 예: 받은 피해.
    float magnitude = 0.0f;
    // 일으킨 Actor와 당한 Actor다.
    ObjectHandle instigator{};
    ObjectHandle target{};
    // 게임이 정하는 객체다. 예: 맞은 무기와 방패.
    ObjectHandle object{};
    ObjectHandle object2{};
    AbilityEffectContext context{};
    // 정의의 source와 target 조건이 보는 태그다. 비면 instigator와 target이 지금 가진 태그를 본다.
    // 이때 instigator가 비었으면 태그가 없는 것이고, target이 비었으면 이벤트를 받은 쪽의 태그다.
    // 이벤트가 일어난 때의 태그로 보게 하려면 준다. World의 태그 사전으로 만든다.
    Optional<tags::TagIdSet> instigatorTags{};
    Optional<tags::TagIdSet> targetTags{};
    // 조준한 쪽이 고른 대상이다.
    Optional<AbilityTargetData> targetData{};
};

} // namespace rocks
