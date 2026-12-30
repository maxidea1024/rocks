#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Platform/Atomics.h>

// AudioRT 렌더 시간·깨움 지연 계측이다(Docs/Design/AudioSystem 3.50.10절 AU9d1). 값은 블록 기간
// (blockFrames / sampleRate)에 대한 비율로 칸에 넣는다: 칸 i는 [i%, i + 1%)이고 200% 이상은 넘침
// 칸이다. 50%·100% 초과 수와 누계 최댓값은 칸과 따로 정확히 센다. 단조 시계 차이라 렌더 비용과
// 그 사이 선점된 시간을 함께 담는다.
//
// 사용 예:
//   const AudioRenderTiming before = device.RenderTimingSnapshot();
//   ... 측정 ...
//   const AudioTimingHistogram window =
//       Subtract(device.RenderTimingSnapshot().render, before.render);
//   const bool ok = WithinHalfPeriodBudget(window);           // over50 <= samples × 0.001
//   const uint32 p999 = PercentileOfPeriod(window, 0.999);    // 칸 위 끝(%)
namespace rocks::audio {

// 칸 수(1% 칸 — 0%부터 200% 미만까지)와 넘침 칸 번호다.
inline constexpr uint32 TimingPercentBuckets = 200;
inline constexpr uint32 TimingOverflowBucket = TimingPercentBuckets;
inline constexpr uint32 TimingBucketCount = TimingPercentBuckets + 1;
// 넘침 칸(200% 이상)을 뜻하는 백분율 표지다("> 200%").
inline constexpr uint32 TimingOverflowPercent = TimingPercentBuckets + 1;
// 예산 판정의 허용 비율(p99.9 — 1000 표본에 1개)이다.
inline constexpr uint64 TimingBudgetSamplesPerExcess = 1000;

// 계측 하나(렌더 시간 또는 깨움 지연)의 스냅숏이다. 필드는 원자적으로 함께 읽지 않으므로 분위수의
// 분모는 samples가 아니라 칸 합이다.
struct AudioTimingHistogram {
    uint64 samples = 0;
    uint64 totalNanoseconds = 0;
    // 누계 최댓값이다(Subtract는 뒤 스냅숏 값을 그대로 둔다 — 구간 최대는 IntervalMaxPercent).
    uint64 maxNanoseconds = 0;
    // 블록 기간의 50%·100%를 넘은(초과 — 같으면 아니다) 표본 수다.
    uint64 overHalfPeriod = 0;
    uint64 overPeriod = 0;
    uint64 buckets[TimingBucketCount] = {};
};

// 렌더 시간(블록마다)과 깨움 지연(스레드 렌더가 장치 콜백의 깨우기 신호에서 깨어날 때마다)이다.
struct AudioRenderTiming {
    // 블록 기간(ns)이다. 0이면 계측 전(장치를 열기 전)이다.
    uint64 periodNanoseconds = 0;
    AudioTimingHistogram render;
    AudioTimingHistogram wake;
};

// 값(ns)이 들어갈 칸이다. periodNanoseconds가 0이면 넘침 칸이다.
ROCKS_AUDIO_API uint32 TimingBucketOf(uint64 nanoseconds, uint64 periodNanoseconds) noexcept;

// later − earlier(같은 계측의 두 스냅숏 — later가 뒤)다. 누계 최댓값은 later 값이다. earlier가 더
// 크면(다른 장치 열기의 스냅숏) 그 필드는 0이다.
ROCKS_AUDIO_API AudioTimingHistogram Subtract(const AudioTimingHistogram& later,
                                              const AudioTimingHistogram& earlier) noexcept;

// 칸 합이다(분위수의 분모).
ROCKS_AUDIO_API uint64 HistogramCount(const AudioTimingHistogram& histogram) noexcept;

// q 분위수(0 < q ≤ 1)가 들어 있는 칸의 위 끝(%)이다. 넘침 칸이면 TimingOverflowPercent, 빈
// 히스토그램은 0이다.
ROCKS_AUDIO_API uint32 PercentileOfPeriod(const AudioTimingHistogram& histogram, double q) noexcept;

// 비어 있지 않은 가장 높은 칸의 위 끝(%)이다(구간 최댓값 — 두 스냅숏 차이에 쓴다). 넘침 칸이면
// TimingOverflowPercent, 비었으면 0이다.
ROCKS_AUDIO_API uint32 IntervalMaxPercent(const AudioTimingHistogram& histogram) noexcept;

// 50% 초과 표본이 1000개에 1개 이하인지다(p99.9 ≤ 50%를 칸 경계 없이 정확한 계수로 판정 —
// 3.18절). 빈 히스토그램은 참이다.
ROCKS_AUDIO_API bool WithinHalfPeriodBudget(const AudioTimingHistogram& histogram) noexcept;

// 계측 하나의 기록기다. 쓰는 쪽은 늘 한 스레드다(Load + Store — RMW가 없다). 읽기는 어느
// 스레드에서나 한다(relaxed — 필드 사이 찢어진 읽기는 허용한다). 할당·잠금이 없다.
class ROCKS_AUDIO_API AudioTimingRecorder {
public:
    AudioTimingRecorder() noexcept = default;
    AudioTimingRecorder(const AudioTimingRecorder&) = delete;
    AudioTimingRecorder& operator=(const AudioTimingRecorder&) = delete;

    // 계수를 0으로 되돌린다(쓰는 쪽이 없을 때 — 장치 열기).
    void Reset() noexcept;

    // 쓰는 쪽: 표본 하나를 더한다.
    void Record(uint64 nanoseconds, uint64 periodNanoseconds) noexcept;

    AudioTimingHistogram Snapshot() const noexcept;

private:
    static void Add(platform::Atomic<uint64>& counter, uint64 value) noexcept;

    platform::Atomic<uint64> samples_;
    platform::Atomic<uint64> totalNanoseconds_;
    platform::Atomic<uint64> maxNanoseconds_;
    platform::Atomic<uint64> overHalfPeriod_;
    platform::Atomic<uint64> overPeriod_;
    platform::Atomic<uint64> buckets_[TimingBucketCount];
};

} // namespace rocks::audio
