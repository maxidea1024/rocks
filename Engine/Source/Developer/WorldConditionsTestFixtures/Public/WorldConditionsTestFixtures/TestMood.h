#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::world_condition_fixture {

// 문맥 struct 값이다.
ROCKS_STRUCT()
struct TestMood {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 happiness = 0;
};

} // namespace rocks::world_condition_fixture
