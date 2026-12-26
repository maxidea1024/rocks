#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <WorldConditions/WorldConditionQuery.h>

namespace rocks::world_condition_fixture {

// 식 하나를 필드로 가진 객체다.
ROCKS_CLASS()
class TestConditionOwner final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TestConditionOwner(Allocator& allocator) noexcept : query(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Test") WorldConditionQuery query;
};

} // namespace rocks::world_condition_fixture
