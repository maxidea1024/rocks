#pragma once

#include <Core/Result.h>

namespace rocks {

// 읽는 자료와 상관없이 나는 오류인지다: 메모리나 이름 pool이 다 찼거나 pool이 닫히는 중이다. 이런
// 오류를 문서나 프로그램이 틀렸다는 뜻으로 바꾸면 안 된다. 그대로 돌려준다.
//
// 사용 예:
//   auto name = names.TryIntern(text);
//   if (!name && IsAnimationSystemError(name.Error())) {
//       return Result<void>::Failure(name.Error());
//   }
constexpr bool IsAnimationSystemError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::CapacityExceeded ||
           error == ErrorCode::ShuttingDown;
}

} // namespace rocks
