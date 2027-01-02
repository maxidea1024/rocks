#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::net {

// 이 기계의 이름을 out에 덧붙인다(gethostname). 같은 망의 기계를 가르는 데 쓴다. 이름 서버에 묻지
// 않는다. ASCII 밖의 글자와 공백은 byte마다 _가 된다. 오류: OS가 주지 못하면 DependencyFailed,
// OutOfMemory.
//
// 사용 예:
//   StringBuilder<> name(allocator);
//   if (!AppendNetMachineName(name)) { name.Clear(); }
ROCKS_NETSOCKET_API Result<void> AppendNetMachineName(StringBuilderBase& out) noexcept;

} // namespace rocks::net
