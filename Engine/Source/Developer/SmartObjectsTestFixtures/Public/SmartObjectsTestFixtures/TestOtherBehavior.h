#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectBuildContext.h>
#include <SmartObjectsTestFixtures/TestRuntimeBehavior.h>

namespace rocks::smart_object_fixture {

// TestSlotBehavior와 관계없는 행동이다. 실행 몫의 marker는 늘 OtherMarker다.
ROCKS_CLASS()
class TestOtherBehavior final : public SmartObjectBehaviorDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestOtherBehavior(Allocator& allocator) noexcept
        : SmartObjectBehaviorDefinition(allocator) {
    }

    static constexpr int32 OtherMarker = 77;

    Result<UniquePtr<SmartObjectRuntimeBehavior>>
    CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept override {
        return context.MakeBehavior<TestRuntimeBehavior>(OtherMarker);
    }
};

} // namespace rocks::smart_object_fixture
