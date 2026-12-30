#include <Platform/ThreadStack.h>

namespace rocks::platform {

// 다른 스레드를 세우고 되짚는 구현이 아직 없다(Docs/Design/PlatformLayer "스레드의 호출 위치").
usize CaptureThreadStack(uint64, ThreadStackFrame*, usize) noexcept {
    return 0;
}

} // namespace rocks::platform
