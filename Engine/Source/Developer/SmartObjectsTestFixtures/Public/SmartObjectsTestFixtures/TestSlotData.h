#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks::smart_object_fixture {

// 정의와 자리의 자유 값이다.
ROCKS_STRUCT()
struct TestSlotData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 price = 0;
    // 실행 handle은 저장 데이터에 남지 않아야 한다.
    ROCKS_PROPERTY() SmartObjectSlotHandle handle;
};

} // namespace rocks::smart_object_fixture
