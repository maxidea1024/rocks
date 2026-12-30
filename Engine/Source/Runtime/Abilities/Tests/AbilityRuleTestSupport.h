#pragma once

#include "AbilityActiveTestSupport.h"

#include <Abilities/EffectRuleContext.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AbilitiesTestFixtures/TestRuleCall.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>
#include <Base/InitializerList.h>

// 효과 규칙을 다루는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

using abilities_fixture::TestEffectRule;
using abilities_fixture::TestRuleCall;
using abilities_fixture::TestRuleProbe;

// 지난 확인 뒤 probe가 받은 호출이 정확히 calls인지다. 본 것은 비운다. seen은 남으므로 바로 뒤에
// 읽어도 된다.
inline bool Took(TestRuleProbe& probe, std::initializer_list<TestRuleCall> calls) noexcept {
    bool matched = probe.count == calls.size();
    usize index = 0;
    for (const TestRuleCall call : calls) {
        matched = matched && probe.seen[index].call == call;
        ++index;
    }

    probe.count = 0;
    return matched;
}

// 규칙이 있는 효과를 다룬다. effect는 최대 체력을 50 올리는, 끝없이 붙는 효과다.
struct RuleScene : ActiveScene {
    RuleScene() noexcept {
        (void)Change(effect, "maxHealth", AttributeOp::Add, 50.0f);
        (void)MakeInfinite(effect);
    }

    // 붙은 규칙의 상태가 probe를 쓴다.
    ~RuleScene() {
        world.End();
        CHECK(probe.liveStates == 0);
    }

    // data에 probe에 적는 게임 규칙을 더한다.
    template <class Rule = TestEffectRule>
    Rule& Observe(ObjectHandle data, TestRuleProbe& to) noexcept {
        Rule& rule = assets.AddRule<Rule>(data);
        rule.probe = &to;
        return rule;
    }

    TestEffectRule& Observe() noexcept {
        return Observe<TestEffectRule>(effect, probe);
    }

    // to가 호출을 받을 때마다 function을 부른다.
    template <class Function>
    void Hook(TestRuleProbe& to, Function function) noexcept {
        auto made = rocks::Function<void(TestRuleCall, EffectRuleContext&)>::TryCreate(
            world.system, Move(function));
        if (!made) {
            platform::Fatal("Test rule hook could not be made");
        }

        to.hook = Move(made.Value());
    }

    void Tag(StringView name) noexcept {
        if (!Target().AddLooseTag(world.Tag(name))) {
            platform::Fatal("Test tag could not be given");
        }
    }

    void Untag(StringView name) noexcept {
        if (!Target().RemoveLooseTag(world.Tag(name))) {
            platform::Fatal("Test tag could not be taken");
        }
    }

    uint32 TagCount(StringView name) noexcept {
        return Target().TagCount(world.Tag(name));
    }

    // effect의 변경이 듣고 있는지다.
    bool Works() noexcept {
        return MaxHealth() == 150.0f;
    }

    TestRuleProbe probe;
};

} // namespace rocks::ability_test
