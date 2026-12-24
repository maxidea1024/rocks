#pragma once

#include <Base/Types.h>

namespace rocks::commandlet_host {

// 명령의 한 단계가 종료 코드 대신 돌려주는 "계속한다"다. 명령의 종료 코드로 쓰지 않는 값이라,
// 성공으로 끝난 것(0)과 섞이지 않는다.
//
// 예:
//   auto code = nuggets.Open(output, "asset-cook", session.layout.Root());
//   if (!code || code.Value() != ContinueCommand) { return code; }
inline constexpr int32 ContinueCommand = -1;

} // namespace rocks::commandlet_host
