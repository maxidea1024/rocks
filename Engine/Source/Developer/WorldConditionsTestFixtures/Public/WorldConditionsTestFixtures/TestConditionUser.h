#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::world_condition_fixture {

// 문맥 객체 값이다.
ROCKS_CLASS()
class TestConditionUser : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TestConditionUser(Allocator& allocator) noexcept {
        (void)allocator;
    }
};

} // namespace rocks::world_condition_fixture
