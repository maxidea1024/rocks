#include <Platform/Simulator.h>

#include <Base/Compiler.h>

namespace rocks::platform {

// 시뮬레이터 실행 파일은 arm64-apple-ios*-simulator 대상으로 따로 빌드되므로 컴파일러의 시뮬레이터
// 환경(ROCKS_PLATFORM_IOS_SIMULATOR — Base/Compiler.h)이 실행 환경과 같다.
bool RunsInSimulator() noexcept {
    return ROCKS_PLATFORM_IOS_SIMULATOR != 0;
}

} // namespace rocks::platform
