#include <ShaderCompiler/ShaderWorkerWatch.h>

// 멈춘 셰이더 워커의 판정(Docs/Design/ShaderSystem 16.8절 SSD115)이다. 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::shader {

namespace {

constexpr uint64 NanosecondsPerMillisecond = 1'000'000;
constexpr uint64 ReportNanoseconds =
    ShaderWorkerWatch::ReportMilliseconds * NanosecondsPerMillisecond;
constexpr uint64 MaxStepNanoseconds =
    ShaderWorkerWatch::MaxStepMilliseconds * NanosecondsPerMillisecond;
constexpr uint64 IdleProgressNanoseconds =
    ShaderWorkerWatch::IdleProgressMilliseconds * NanosecondsPerMillisecond;

} // namespace

ShaderWorkerWatch::ShaderWorkerWatch(uint32 limitMilliseconds) noexcept
    : limit_(limitMilliseconds * NanosecondsPerMillisecond) {
}

void ShaderWorkerWatch::Begin(const ShaderWorkerWatchSample& sample) noexcept {
    lastNow_ = sample.now;
    lastCpu_ = sample.cpu;
    waited_ = 0;
    spent_ = 0;
    idle_ = 0;
    idleSpent_ = 0;
    nextReport_ = ReportNanoseconds;
}

ShaderWorkerWatchVerdict
ShaderWorkerWatch::Observe(const ShaderWorkerWatchSample& sample) noexcept {
    const uint64 elapsed = sample.now > lastNow_ ? sample.now - lastNow_ : 0;
    const uint64 step = elapsed < MaxStepNanoseconds ? elapsed : MaxStepNanoseconds;
    // 끝난 자손의 몫이 빠져 줄어든 CPU 시간은 늘지 않은 것으로 본다(macOS — Process::CpuTime).
    const uint64 spent = sample.cpu > lastCpu_ ? sample.cpu - lastCpu_ : 0;
    lastNow_ = sample.now;
    lastCpu_ = sample.cpu;
    waited_ += step;
    spent_ += spent;
    idle_ += step;
    idleSpent_ += spent;
    if (idleSpent_ >= IdleProgressNanoseconds) {
        idle_ = 0;
        idleSpent_ = 0;
    }

    if (limit_ != 0 && spent_ >= limit_) {
        return ShaderWorkerWatchVerdict::Spinning;
    }

    if (limit_ != 0 && idle_ >= limit_) {
        return ShaderWorkerWatchVerdict::Sleeping;
    }

    if (waited_ >= nextReport_) {
        nextReport_ += ReportNanoseconds;
        return ShaderWorkerWatchVerdict::Slow;
    }

    return ShaderWorkerWatchVerdict::Running;
}

} // namespace rocks::shader
