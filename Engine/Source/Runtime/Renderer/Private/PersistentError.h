#pragma once

#include <Core/Result.h>

namespace rocks::render {

// 같은 셰이더와 같은 장치로 다시 해도 되풀이될 오류인가다. 메모리가 모자랐거나 셰이더 집합이 아직
// 준비되지 않은 것은 다음 프레임에 될 수 있다.
constexpr bool IsPersistentError(ErrorCode error) noexcept {
    return error != ErrorCode::None && error != ErrorCode::OutOfMemory &&
           error != ErrorCode::NotReady;
}

} // namespace rocks::render
