#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 일반 수치 출력 핀 타입을 고르는 규칙이다(UE ENiagaraNumericOutputTypeSelectionMode).
ROCKS_ENUM()
enum class PlumeNumericOutputTypeSelection : uint8 {
    // 고르지 않는다(출력 타입이 정해져 있다).
    None = 0,
    // 입력 가운데 가장 큰 차원의 타입이다.
    Largest = 1,
    // 입력 가운데 가장 작은 차원의 타입이다.
    Smallest = 2,
    // 스칼라(float·int·bool 가운데 입력 기준)다.
    Scalar = 3,
    // 노드가 직접 정한다.
    Custom = 4,
};

} // namespace rocks
