#include <Platform/Simulator.h>

namespace rocks::platform {

// 이 플랫폼에는 시뮬레이터 실행이 없다(Platform/Simulator.h).
bool RunsInSimulator() noexcept {
    return false;
}

} // namespace rocks::platform
