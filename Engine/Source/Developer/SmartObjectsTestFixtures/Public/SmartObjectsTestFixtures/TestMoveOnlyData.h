#pragma once

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/Annotations.h>

namespace rocks::smart_object_fixture {

// 복사할 수 없는 자유 값이다. 실행 사본에 옮기지 못하는 정의 값의 시험에 쓴다.
ROCKS_STRUCT()
struct TestMoveOnlyData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 price = 0;
    ROCKS_NATIVE() UniquePtr<int32> owned;
};

} // namespace rocks::smart_object_fixture
