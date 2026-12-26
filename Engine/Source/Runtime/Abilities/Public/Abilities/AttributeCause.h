#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 수치의 바탕값을 바꾼 효과다(UE FOnAttributeChangeData::GEModData — Docs/Design/Abilities 2.3절).
// 알림은 효과의 처리가 끝난 뒤에 갈 수 있으므로 값만 담는다. 객체가 살아 있는지는 쓰는 쪽이 본다.
struct AttributeCause {
    // 효과의 에셋이다.
    AssetId asset{};
    // 주기 효과다. 즉시 효과면 비었다.
    AbilityEffectHandle effect{};
    ObjectHandle instigator{};
    ObjectHandle causer{};
    // 효과를 쓴 AbilitySystemComponent다.
    ObjectHandle sourceComponent{};
};

} // namespace rocks
