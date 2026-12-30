#pragma once

#include "EffectScriptSetup.h"

#include <Tags/TagIdSet.h>

namespace rocks {

class AbilitySystemComponent;
class EffectCalculationContext;
class EffectExecutionContext;
class EffectExecutionOutput;
class EffectRuleContext;
class EffectSpecView;
class World;

namespace detail {

// Sparks 규칙의 Receive 함수 하나가 도는 동안 보이는 것이다(Docs/Design/Abilities 9.7절).
struct EffectScriptScope {
    World& world;
    const EffectScriptSetup& setup;
    const EffectSpecView& effect;
    const AbilitySystemComponent& target;
    const tags::TagIdSet& targetTags;
    // 규칙의 종류에 따라 있다.
    const EffectRuleContext* condition = nullptr;
    const EffectCalculationContext* calculation = nullptr;
    const EffectExecutionContext* execution = nullptr;
    EffectExecutionOutput* output = nullptr;
};

} // namespace detail
} // namespace rocks
