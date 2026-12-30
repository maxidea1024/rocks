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

// 저장된 바이트를 읽다가 난 오류가 바이트와 상관없는지다. 여기서는 CapacityExceeded가 바이트에
// 적힌 길이나 개수가 상한을 넘었다는 뜻이므로 바이트가 틀린 것이다. 이름 pool이 다 찬 것은 이
// 값으로 가릴 수 없으니 AnimationSettingsReader::NameError로 먼저 확인한다.
constexpr bool IsAnimationReadSystemError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::ShuttingDown;
}

} // namespace rocks
