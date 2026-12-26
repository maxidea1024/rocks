#pragma once

#include <Meta/Annotations.h>
#include <SmartObjectsTestFixtures/TestSlotBehavior.h>

namespace rocks::smart_object_fixture {

// TestSlotBehavior의 파생이다. 클래스로 찾기 시험에 쓴다.
ROCKS_CLASS()
class TestSitBehavior final : public TestSlotBehavior {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSitBehavior(Allocator& allocator) noexcept : TestSlotBehavior(allocator) {
    }
};

} // namespace rocks::smart_object_fixture
