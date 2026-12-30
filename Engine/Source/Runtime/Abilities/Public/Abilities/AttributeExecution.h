#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Base/Types.h>

namespace rocks {

struct AbilityEffectContext;
struct AbilityEffectTemplate;

// 즉시 효과나 주기 효과가 바탕값에 하는 변경 하나다(UE FGameplayEffectModCallbackData —
// Docs/Design/Abilities 4.2절). AttributeSet의 CanExecute와 OnEffectExecuted가 받는다. 참조는 그
// hook 안에서만 유효하다.
struct AttributeExecution {
    AttributeKey attribute{};
    AttributeOp op = AttributeOp::Add;
    // 쌓인 수까지 곱한 크기다. CanExecute가 고칠 수 있다.
    float magnitude = 0.0f;
    // 바꾸기 앞뒤의 바탕값이다. OnEffectExecuted에서만 정해진다. 자른 뒤의 값이므로 now - old가
    // 실제로 바뀐 만큼이다.
    float old = 0.0f;
    float now = 0.0f;
    // 주기 효과다. 즉시 효과면 비었다.
    AbilityEffectHandle effect{};
    const AbilityEffectTemplate& data;
    const AbilityEffectContext& context;
    float level = 0.0f;
    uint32 stacks = 1;
};

} // namespace rocks
