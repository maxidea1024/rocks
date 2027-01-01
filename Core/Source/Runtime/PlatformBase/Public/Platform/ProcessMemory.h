#pragma once

#include <Base/Types.h>

// 이 프로세스의 메모리를 재는 함수다. 거의 모든 소스가 여는 Memory.h와 따로 둔다.
namespace rocks::platform {

// 이 프로세스가 지금 차지한 실제 메모리(byte)를 쓰고 true를 돌려준다. Windows는 working set,
// POSIX는 resident set이다. 다른 프로세스와 나눠 쓰는 쪽(실행 파일 등)도 든다. OS 조회가 실패하면
// false이고 bytes는 그대로다. 어느 스레드에서나 부를 수 있다. 운영 지표가 쓴다. 자주 부를 만큼 싸지
// 않다.
ROCKS_PLATFORMBASE_API bool TryProcessResidentMemory(uint64& bytes) noexcept;

} // namespace rocks::platform
