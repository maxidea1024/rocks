#pragma once

#include <Meta/Annotations.h>
#include <WorldConditions/WorldCondition.h>
#include <WorldConditionsTestFixtures/TestConditionProbe.h>

namespace rocks::world_condition_fixture {

// 문맥의 Mood 값이 0보다 큰지 보고, User·TestConditionService가 있는지 probe에 적는 시험 조건이다.
ROCKS_CLASS()
class TestDataCondition final : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestDataCondition(Allocator& allocator) noexcept : WorldCondition(allocator) {
    }

    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    ROCKS_NATIVE() TestConditionProbe* probe = nullptr;
};

} // namespace rocks::world_condition_fixture
