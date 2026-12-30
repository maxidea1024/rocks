#pragma once

#include <Base/Types.h>

namespace rocks::world_condition_fixture {

// 문맥의 서비스 자리를 채우는 형식들이다. Number마다 열쇠가 다르다. 한 모듈 안에서만 쓴다.
template <uint32 Number>
struct TestConditionService {
    int32 value = 0;
};

} // namespace rocks::world_condition_fixture
