#pragma once

#include <AbilitiesTestFixtures/TestAbilityCall.h>
#include <Core/Function.h>
#include <Core/Result.h>
#include <Tags/TagId.h>

namespace rocks {

class AbilityEffectSpec;
struct AbilityActivationContext;

} // namespace rocks

namespace rocks::abilities_fixture {

class TestAbility;

// 사는 동안 모든 TestAbility가 받은 호출을 듣고 그때 할 일을 정한다. 한 번에 하나만 만든다. 능력
// 객체는 컴포넌트가 만들므로 객체마다 걸 수 없다.
class ROCKS_ABILITIESTESTFIXTURES_API TestAbilityProbe {
public:
    TestAbilityProbe() noexcept;
    ~TestAbilityProbe();

    TestAbilityProbe(const TestAbilityProbe&) = delete;
    TestAbilityProbe& operator=(const TestAbilityProbe&) = delete;

    // 살아 있는 것이다. 없으면 null이다.
    static TestAbilityProbe* Current() noexcept;

    // 모든 호출에서 기록을 위해 먼저 부른다. cancelled는 End의 인자다.
    Function<void(TestAbilityCall, const TestAbility&, bool cancelled)> onCall;
    // CanActivate를 뺀 호출에서 그다음에 부른다. 능력을 바꿔도 된다.
    Function<void(TestAbilityCall, TestAbility&)> hook;
    // CanActivate의 답이다.
    bool allows = true;
    // 거절할 때 더하는 까닭이다. 비면 더하지 않는다.
    tags::TagId reason{};
    // CanActivate와 OnActivate가 받은 문맥이다. 다른 함수보다 먼저 부른다.
    Function<void(TestAbilityCall, const AbilityActivationContext&)> onContext;
    // CanActivate 안에서 부른다.
    Function<void(const TestAbility&)> whileAsked;
    // PrepareCost와 PrepareCooldown이 부르고 그 답을 돌려준다.
    Function<Result<void>(const TestAbility&, AbilityEffectSpec&)> prepareCost;
    Function<Result<void>(const TestAbility&, AbilityEffectSpec&)> prepareCooldown;
    // CanPayExtraCost의 답이다. 비었으면 낼 수 있다.
    Function<bool(const TestAbility&)> affordsExtra;
    // PayExtraCost가 부른다.
    Function<void(TestAbility&)> payExtra;
};

} // namespace rocks::abilities_fixture
