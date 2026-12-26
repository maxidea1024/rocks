#pragma once

#include <Abilities/AbilityEffect.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Tags/Tag.h>

namespace rocks {

// 태그의 수가 거는 효과 하나다(UE FGameplayTagResponseTableEntry — Docs/Design/Abilities 5.7절).
// TagEffectTable의 하위 객체다. 두 태그의 수를 뺀 것이 레벨이다.
//
// 예: 빨라짐과 느려짐이 서로를 지운다. tag = State.Haste, effects = [Haste],
// opposingTag = State.Slow, opposingEffects = [Slow]면 빨라짐 셋과 느려짐 둘일 때 Haste가 레벨 1로
// 붙는다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API TagEffectEntry final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TagEffectEntry(Allocator& allocator) noexcept
        : effects(allocator), opposingEffects(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Tag") tags::Tag tag;
    // tag가 더 많을 때 거는 효과다. 즉시 효과는 쓰지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Tag") ObjectRefArray<AbilityEffect> effects;
    // tag를 이보다 많이 세지 않는다. 0이면 한도가 없다.
    ROCKS_PROPERTY(Edit, Category = "Tag") uint32 countLimit = 0;

    // tag의 수에서 빼는 태그다. 비워도 된다.
    ROCKS_PROPERTY(Edit, Category = "Opposing Tag") tags::Tag opposingTag;
    // opposingTag가 더 많을 때 거는 효과다.
    ROCKS_PROPERTY(Edit, Category = "Opposing Tag") ObjectRefArray<AbilityEffect> opposingEffects;
    ROCKS_PROPERTY(Edit, Category = "Opposing Tag") uint32 opposingCountLimit = 0;
};

} // namespace rocks
