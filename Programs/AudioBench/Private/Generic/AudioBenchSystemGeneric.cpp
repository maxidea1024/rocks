#include "../AudioBenchSystem.h"

// 조사 방법을 정하지 않은 플랫폼이다(모두 모름 — 결과 표에 그대로 적힌다).
namespace audio_bench {

void QueryBenchSystemInfo(BenchSystemInfo& out) noexcept {
    out = BenchSystemInfo{};
}

rocks::uint32 QueryCurrentCpuMhz() noexcept {
    return 0;
}

} // namespace audio_bench
