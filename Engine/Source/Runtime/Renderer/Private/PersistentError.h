#pragma once

#include <Core/Result.h>

namespace rocks::render {

// 같은 셰이더와 같은 장치로 다시 해도 되풀이될 오류인가다. 메모리나 자리가 모자랐거나, 셰이더
// 집합이 아직 준비되지 않았거나, 장치를 닫거나 다시 만드는 중인 것은 나중에 될 수 있다.
constexpr bool IsPersistentError(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::None:
    case ErrorCode::OutOfMemory:
    case ErrorCode::CapacityExceeded:
    case ErrorCode::NotReady:
    case ErrorCode::Busy:
    case ErrorCode::Cancelled:
    case ErrorCode::Destroyed:
    case ErrorCode::ShuttingDown:
        return false;
    default:
        return true;
    }
}

} // namespace rocks::render
