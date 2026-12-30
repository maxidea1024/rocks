#pragma once

#include <Core/Result.h>

namespace rocks::net {

// 이미 없어졌거나 없어지는 객체다. 실패가 아니다.
inline bool IsGoneError(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

// 다음에 다시 하면 될 수 있는 실패다.
inline bool IsTransientError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Busy;
}

} // namespace rocks::net
