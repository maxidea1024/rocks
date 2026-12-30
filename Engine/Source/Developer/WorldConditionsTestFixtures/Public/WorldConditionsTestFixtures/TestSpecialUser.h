#pragma once

#include <Meta/Annotations.h>
#include <WorldConditionsTestFixtures/TestConditionUser.h>

namespace rocks::world_condition_fixture {

// TestConditionUser의 파생 객체다.
ROCKS_CLASS()
class TestSpecialUser final : public TestConditionUser {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSpecialUser(Allocator& allocator) noexcept : TestConditionUser(allocator) {
    }
};

} // namespace rocks::world_condition_fixture
