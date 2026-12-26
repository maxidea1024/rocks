#pragma once

#include <SmartObjects/SmartObjectSlotValidationFilter.h>

namespace rocks::smart_object_fixture {

// 사용자가 넓은 filter다. filter를 고르는 순서를 본다.
ROCKS_CLASS()
class TestWideFilter final : public SmartObjectSlotValidationFilter {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float WideRadius = 60.0f;

    explicit TestWideFilter(Allocator& allocator) noexcept
        : SmartObjectSlotValidationFilter(allocator) {
        entry.userCapsule.radius = WideRadius;
    }
};

} // namespace rocks::smart_object_fixture
