#pragma once

#include <Base/Types.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>

namespace rocks::smart_object_fixture {

// TestSlotBehavior의 실행 몫이다. 어느 정의에서 왔는지 marker로 안다.
class TestRuntimeBehavior final : public SmartObjectRuntimeBehavior {
public:
    explicit TestRuntimeBehavior(int32 value) noexcept : marker(value) {
    }

    const int32 marker;
};

} // namespace rocks::smart_object_fixture
