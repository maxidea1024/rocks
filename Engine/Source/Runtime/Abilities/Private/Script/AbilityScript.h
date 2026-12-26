#pragma once

#include "AbilityScriptFunctions.h"

#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityActivationReasons.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Ability;
class AbilityEffectSpec;

namespace detail {

struct AbilityInstance;

// 능력의 일을 Sparks의 Receive 함수에 넘긴다(Docs/Design/Abilities 9.1절). Ability의 가상 함수의
// 기본 본문이 부른다. instance가 null이거나 Sparks 클래스의 것이 아니면 재정의한 함수가 없는
// 것과 같다.
struct AbilityScript {
    // 하나도 재정의하지 않았으면 참이다. 오류를 돌려주거나 부르지 못하면 거짓이다.
    static bool CanActivate(Ability& ability, AbilityInstance* instance,
                            const AbilityActivationContext& context,
                            AbilityActivationReasons& reasons) noexcept;
    static bool CanPayExtraCost(Ability& ability, AbilityInstance* instance) noexcept;

    // 받을 함수가 없거나 그 함수가 오류로 끝나면 이 시작을 취소한다.
    static void Activate(Ability& ability, AbilityInstance* instance,
                         const AbilityActivationContext& context) noexcept;
    static void End(Ability& ability, AbilityInstance* instance, bool cancelled) noexcept;

    // 값 없이 알리기만 하는 함수다.
    static void Tell(Ability& ability, AbilityInstance* instance,
                     AbilityScriptFunction function) noexcept;

    // function은 PrepareCost나 PrepareCooldown이다. 부르는 동안만 spec을 빌려 준다.
    static Result<void> Prepare(Ability& ability, AbilityInstance* instance,
                                AbilityScriptFunction function, AbilityEffectSpec& spec) noexcept;

private:
    static bool Overrides(const Ability& ability, const AbilityInstance* instance,
                          AbilityScriptFunction function) noexcept;
    // 답하지 못한 까닭을 능력 객체마다 한 번 남긴다.
    static void ReportAnswer(AbilityInstance& instance, StringView function,
                             ErrorCode error) noexcept;
    // 부른 결과에서 답을 꺼낸다. 답이 없으면 알리고 거짓이다.
    template <class Outcome>
    static bool ReadAnswer(AbilityInstance& instance, StringView function,
                           Outcome&& outcome) noexcept;
};

} // namespace detail
} // namespace rocks
