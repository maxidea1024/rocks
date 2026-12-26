#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/EffectRuleContext.h>
#include <AbilitiesTestFixtures/TestRuleCall.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Result.h>

namespace rocks::abilities_fixture {

// TestEffectRule과 TestEffectCondition이 받은 호출의 기록이고, 그때 할 일이다. 시험이 규칙 에셋에
// 걸어 둔다. 규칙을 쓰는 효과가 모두 떨어질 때까지 살아 있어야 한다.
struct TestRuleProbe {
    static constexpr usize Capacity = 64;

    // 쿠킹한 에셋에서 읽은 TestEffectRule은 자기 probe를 모른다. 그런 규칙이 대신 쓸 probe를
    // 정한다. null이면 기록하지 않는다. 그 규칙을 쓰는 효과가 모두 떨어진 뒤에 null로 되돌린다.
    ROCKS_ABILITIESTESTFIXTURES_API static void UseForCooked(TestRuleProbe* probe) noexcept;
    ROCKS_ABILITIESTESTFIXTURES_API static TestRuleProbe* ForCooked() noexcept;

    struct Seen {
        TestRuleCall call = TestRuleCall::CanApply;
        AbilityEffectHandle effect{};
        uint32 stacks = 0;
        // InhibitionChanged의 인자다.
        bool inhibited = false;
        // Removed의 인자다.
        AbilityEffectRemoval removal = AbilityEffectRemoval::None;
        // 이 상태에서 몇째로 받은 호출인지다(1부터). 상태가 없으면 0이다.
        uint32 order = 0;
    };

    void Add(const Seen& entry) noexcept {
        if (count < Capacity) {
            seen[count] = entry;
        }

        ++count;
    }

    Seen seen[Capacity]{};
    usize count = 0;

    // CreateState를 뺀 모든 호출에서 기록한 뒤에 부른다.
    Function<void(TestRuleCall, EffectRuleContext&)> hook;
    bool allows = true;
    bool attaches = true;
    // CreateState의 오류다.
    ErrorCode stateError = ErrorCode::None;
    // 거짓이면 상태를 만들지 않는다.
    bool makesState = true;
    uint32 liveStates = 0;

    // 실행 객체를 만들 때 EffectDataReader로 읽은 값이다.
    uint32 readTags = 0;
    bool readRequirements = false;
    float readAmount = 0.0f;
    AttributeKey readAttribute{};
    bool readInstant = false;
};

} // namespace rocks::abilities_fixture
