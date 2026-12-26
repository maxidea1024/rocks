#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 앞 조건까지의 답과 이 조건을 묶는 연산이다(UE EWorldConditionOperator — UE Copy는 접기 안에서만
// 쓰는 값이라 저장하지 않는다). 식의 첫 조건은 읽지 않는다.
ROCKS_ENUM()
enum class WorldConditionOperator : uint8 {
    And,
    Or
};

} // namespace rocks
