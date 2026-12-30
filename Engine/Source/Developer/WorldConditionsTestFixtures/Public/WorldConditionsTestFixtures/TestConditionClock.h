#pragma once

#include <Base/Types.h>
#include <Core/TypeKey.h>

namespace rocks::world_condition_fixture {

// 문맥으로 주는 시험 서비스다. 넣는 쪽(시험)과 찾는 쪽(이 모듈의 조건)이 다른 모듈이다.
struct TestConditionClock {
    int32 hour = 0;
};

} // namespace rocks::world_condition_fixture

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::world_condition_fixture::TestConditionClock,
                              ROCKS_WORLDCONDITIONSTESTFIXTURES_API)
