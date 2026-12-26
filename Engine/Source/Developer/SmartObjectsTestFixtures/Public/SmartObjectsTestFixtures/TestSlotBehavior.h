#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>

namespace rocks::smart_object_fixture {

// 시험 행동이다(Docs/Design/SmartObject 3.7절). marker를 실행 몫에 옮긴다.
ROCKS_CLASS()
class ROCKS_SMARTOBJECTSTESTFIXTURES_API TestSlotBehavior : public SmartObjectBehaviorDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSlotBehavior(Allocator& allocator) noexcept
        : SmartObjectBehaviorDefinition(allocator) {
    }

    Result<UniquePtr<SmartObjectRuntimeBehavior>>
    CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Test") int32 marker = 0;
    // 만들기 실패(Unsupported)와 빈 포인터 성공을 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
};

} // namespace rocks::smart_object_fixture
