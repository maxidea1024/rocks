#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 효과의 크기나 기간을 정하는 방법이다(UE FGameplayEffectModifierMagnitude — Docs/Design/Abilities
// 3.3절). 효과 에셋의 하위 객체이고, 종류는 LeveledMagnitude·AttributeMagnitude·CallerMagnitude
// 셋이다. 게임이 짠 계산은 CalculatedMagnitude로 넣는다(AB3).
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API EffectMagnitude : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectMagnitude(Allocator& allocator) noexcept;
    ~EffectMagnitude() noexcept;
};

} // namespace rocks
