#pragma once

#include <Base/Types.h>

// 멈춘 셰이더 워커의 판정이다(Docs/Design/ShaderSystem 16.8절 SSD115). 벽시계만으로 판정하지
// 않는다: 가장 긴 셰이더는 한가한 기계에서도 5–10분이고, 워커는 우선순위가 낮아 바쁜 기계에서 몇
// 배로 늘어난다. 그래서 워커가 쓴 CPU 시간을 함께 본다.
//
// - 도는 멈춤(Spinning): job 하나가 CPU 시간을 limit만큼 썼다(외부 컴파일러의 무한 반복).
// - 자는 멈춤(Sleeping): limit 동안 CPU 시간이 IdleProgressMilliseconds도 늘지 않았다(교착). 굶는
//   워커도 그 시간이면 이만큼은 돈다.
//
// 시계와 프로세스를 직접 읽지 않는다. 부르는 쪽이 표본(ShaderWorkerWatchSample)을 준다. 한 번의
// 관측은 MaxStepMilliseconds까지만 지난 것으로 센다. 그래서 절전에서 깨어난 시간은 기다린 시간이
// 아니다.
//
// 사용 예:
//   ShaderWorkerWatch watch(limitMilliseconds);
//   watch.Begin(sample);                       // job을 시작할 때마다
//   switch (watch.Observe(sample)) { ... }     // 기다리는 동안 MaxStepMilliseconds보다 자주
namespace rocks::shader {

struct ShaderWorkerWatchSample {
    // 단조 시계(ns)와, 워커와 자손이 띄운 때부터 쓴 CPU 시간(ns)이다.
    uint64 now = 0;
    uint64 cpu = 0;
};

enum class ShaderWorkerWatchVerdict : uint8 {
    // 계속 기다린다.
    Running,
    // 계속 기다리되 오래 걸리고 있다(ReportMilliseconds마다 한 번).
    Slow,
    // job이 CPU 시간을 다 썼다.
    Spinning,
    // CPU 시간이 늘지 않는다.
    Sleeping
};

class ROCKS_SHADERCOMPILER_API ShaderWorkerWatch final {
public:
    // Slow를 알리는 간격이다.
    static constexpr uint32 ReportMilliseconds = 600'000;
    // 관측 하나가 셀 수 있는 가장 긴 시간이다.
    static constexpr uint32 MaxStepMilliseconds = 10'000;
    // 이만큼 CPU 시간이 늘면 자고 있지 않다.
    static constexpr uint32 IdleProgressMilliseconds = 1'000;

    // limitMilliseconds가 0이면 멈춤으로 판정하지 않는다(Slow는 알린다).
    explicit ShaderWorkerWatch(uint32 limitMilliseconds) noexcept;

    // 새 job을 재기 시작한다.
    void Begin(const ShaderWorkerWatchSample& sample) noexcept;

    ShaderWorkerWatchVerdict Observe(const ShaderWorkerWatchSample& sample) noexcept;

    // 이 job이 지금까지 기다린 시간과 쓴 CPU 시간(ns)이다.
    uint64 WaitedNanoseconds() const noexcept {
        return waited_;
    }

    uint64 CpuNanoseconds() const noexcept {
        return spent_;
    }

private:
    uint64 limit_ = 0;
    uint64 lastNow_ = 0;
    uint64 lastCpu_ = 0;
    uint64 waited_ = 0;
    uint64 spent_ = 0;
    // 마지막으로 CPU 시간이 IdleProgressMilliseconds 늘어난 뒤의 시간과 CPU 시간이다.
    uint64 idle_ = 0;
    uint64 idleSpent_ = 0;
    uint64 nextReport_ = 0;
};

} // namespace rocks::shader
