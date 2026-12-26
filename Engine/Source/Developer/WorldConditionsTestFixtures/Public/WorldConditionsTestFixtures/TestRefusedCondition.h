#pragma once

#include <Meta/Annotations.h>
#include <WorldConditionsTestFixtures/TestWorldCondition.h>

namespace rocks::world_condition_fixture {

// 시험 스키마가 받지 않는 조건이다.
ROCKS_CLASS()
class TestRefusedCondition final : public TestWorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestRefusedCondition(Allocator& allocator) noexcept : TestWorldCondition(allocator) {
    }
};

} // namespace rocks::world_condition_fixture
