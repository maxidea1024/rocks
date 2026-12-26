#pragma once

#include <Abilities/AttributeRef.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과가 보내는 연출 신호다(UE FGameplayEffectCue — Docs/Design/Abilities 8.2절). AbilityEffect의
// 하위 객체다. 게임 결과를 바꾸지 않는다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectCue final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCue(Allocator& allocator) noexcept : tags(allocator) {
    }

    // 보낼 신호의 태그다.
    ROCKS_PROPERTY(Edit, Category = "Cue") tags::TagSet tags;
    // 신호의 크기로 보낼 변경의 수치다. 비면 효과의 레벨만 보낸다.
    ROCKS_PROPERTY(Edit, Category = "Cue") AttributeRef magnitude;
    // 효과의 레벨을 이 범위에서 0과 1 사이로 바꿔 보낸다. 둘이 같으면 늘 1이다.
    ROCKS_PROPERTY(Edit, Category = "Cue") float minLevel = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Cue") float maxLevel = 0.0f;
};

} // namespace rocks
