#pragma once

#include <Core/Result.h>

namespace rocks::detail {

// 에셋의 참조를 읽지 못한 까닭이, 가리키는 객체가 없거나 다른 타입이라 데이터의 잘못으로 볼
// 것인지다. 나머지는 읽기 자체의 실패다.
constexpr bool IsBrokenReference(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle ||
           error == ErrorCode::TypeMismatch;
}

} // namespace rocks::detail
