#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::world_condition_fixture {

// TestMood와 모양이 같고 형식이 다른 문맥 struct 값이다.
ROCKS_STRUCT()
struct TestWeather {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 rain = 0;
};

} // namespace rocks::world_condition_fixture
