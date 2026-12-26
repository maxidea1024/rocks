#pragma once

#include <Meta/Annotations.h>
#include <WorldConditions/WorldCondition.h>
#include <WorldConditionsTestFixtures/TestConditionProbe.h>

namespace rocks::world_condition_fixture {

// probe가 답을 정하는 시험 조건이다(Docs/Design/SmartObject 2.7절).
ROCKS_CLASS()
class TestWorldCondition : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestWorldCondition(Allocator& allocator) noexcept : WorldCondition(allocator) {
    }

    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    // 만들기 실패(Unsupported)와 빈 포인터 성공을 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
    // 정렬 32의 상태를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool hasState = false;
    // 4바이트 상태를 쓰는 다른 조건이 된다. probe는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool hasSmallState = false;
    ROCKS_NATIVE() TestConditionProbe* probe = nullptr;
};

} // namespace rocks::world_condition_fixture
