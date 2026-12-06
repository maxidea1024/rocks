#include <Platform/Simulator.h>

#include <TargetConditionals.h>

namespace rocks::platform {

// 시뮬레이터 실행 파일은 arm64-apple-ios*-simulator 대상으로 따로 빌드되므로 SDK가 정하는
// TARGET_OS_SIMULATOR가 실행 환경과 같다.
bool RunsInSimulator() noexcept {
    return TARGET_OS_SIMULATOR != 0;
}

} // namespace rocks::platform
