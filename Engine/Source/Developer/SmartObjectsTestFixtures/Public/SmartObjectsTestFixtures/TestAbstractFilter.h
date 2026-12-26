#pragma once

#include <SmartObjects/SmartObjectSlotValidationFilter.h>

namespace rocks::smart_object_fixture {

// 값을 읽을 수 없는 filter다.
ROCKS_CLASS(Abstract)
class TestAbstractFilter : public SmartObjectSlotValidationFilter {
    ROCKS_GENERATED_BODY()

public:
    explicit TestAbstractFilter(Allocator& allocator) noexcept
        : SmartObjectSlotValidationFilter(allocator) {
    }
};

} // namespace rocks::smart_object_fixture
