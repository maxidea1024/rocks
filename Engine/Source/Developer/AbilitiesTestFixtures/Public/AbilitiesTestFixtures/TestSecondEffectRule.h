#pragma once

#include <AbilitiesTestFixtures/TestEffectRule.h>

namespace rocks::abilities_fixture {

// 한 효과에 게임 규칙을 둘 넣을 때 쓰는 다른 종류의 규칙이다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestSecondEffectRule final : public TestEffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSecondEffectRule(Allocator& allocator) noexcept : TestEffectRule(allocator) {
    }

    ~TestSecondEffectRule() noexcept;
};

} // namespace rocks::abilities_fixture
