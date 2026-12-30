#include <Audio/AudioRenderTiming.h>

namespace rocks::audio {

namespace {

using platform::MemoryOrder;

// 백분율 환산 배수다.
constexpr uint64 PercentScale = 100;

} // namespace

uint32 TimingBucketOf(uint64 nanoseconds, uint64 periodNanoseconds) noexcept {
    if (periodNanoseconds == 0) {
        return TimingOverflowBucket;
    }

    // 넘침 경계(200%) 이상은 곱셈 전에 가른다(큰 값의 곱셈 넘침을 피한다).
    if (nanoseconds / periodNanoseconds >= TimingPercentBuckets / PercentScale) {
        return TimingOverflowBucket;
    }

    return static_cast<uint32>(nanoseconds * PercentScale / periodNanoseconds);
}

AudioTimingHistogram Subtract(const AudioTimingHistogram& later,
                              const AudioTimingHistogram& earlier) noexcept {
    const auto minus = [](uint64 left, uint64 right) noexcept {
        return left >= right ? left - right : 0;
    };
    AudioTimingHistogram result;
    result.samples = minus(later.samples, earlier.samples);
    result.totalNanoseconds = minus(later.totalNanoseconds, earlier.totalNanoseconds);
    result.maxNanoseconds = later.maxNanoseconds;
    result.overHalfPeriod = minus(later.overHalfPeriod, earlier.overHalfPeriod);
    result.overPeriod = minus(later.overPeriod, earlier.overPeriod);
    for (uint32 bucket = 0; bucket < TimingBucketCount; ++bucket) {
        result.buckets[bucket] = minus(later.buckets[bucket], earlier.buckets[bucket]);
    }

    return result;
}

uint64 HistogramCount(const AudioTimingHistogram& histogram) noexcept {
    uint64 count = 0;
    for (const uint64 bucket : histogram.buckets) {
        count += bucket;
    }

    return count;
}

uint32 PercentileOfPeriod(const AudioTimingHistogram& histogram, double q) noexcept {
    const uint64 count = HistogramCount(histogram);
    if (count == 0) {
        return 0;
    }

    const double clamped = q <= 0.0 ? 0.0 : (q > 1.0 ? 1.0 : q);
    // q 분위수 표본의 순위(1부터)다. 올림이라 q = 1은 마지막 표본이다.
    uint64 rank = static_cast<uint64>(clamped * static_cast<double>(count));
    if (static_cast<double>(rank) < clamped * static_cast<double>(count)) {
        ++rank;
    }

    rank = rank < 1 ? 1 : rank;
    uint64 seen = 0;
    for (uint32 bucket = 0; bucket < TimingBucketCount; ++bucket) {
        seen += histogram.buckets[bucket];
        if (seen >= rank) {
            return bucket == TimingOverflowBucket ? TimingOverflowPercent : bucket + 1;
        }
    }

    return TimingOverflowPercent;
}

uint32 IntervalMaxPercent(const AudioTimingHistogram& histogram) noexcept {
    for (uint32 bucket = TimingBucketCount; bucket > 0; --bucket) {
        if (histogram.buckets[bucket - 1] != 0) {
            return bucket - 1 == TimingOverflowBucket ? TimingOverflowPercent : bucket;
        }
    }

    return 0;
}

bool WithinHalfPeriodBudget(const AudioTimingHistogram& histogram) noexcept {
    return histogram.overHalfPeriod * TimingBudgetSamplesPerExcess <= histogram.samples;
}

void AudioTimingRecorder::Reset() noexcept {
    samples_.Store<MemoryOrder::Relaxed>(0);
    totalNanoseconds_.Store<MemoryOrder::Relaxed>(0);
    maxNanoseconds_.Store<MemoryOrder::Relaxed>(0);
    overHalfPeriod_.Store<MemoryOrder::Relaxed>(0);
    overPeriod_.Store<MemoryOrder::Relaxed>(0);
    for (platform::Atomic<uint64>& bucket : buckets_) {
        bucket.Store<MemoryOrder::Relaxed>(0);
    }
}

void AudioTimingRecorder::Add(platform::Atomic<uint64>& counter, uint64 value) noexcept {
    counter.Store<MemoryOrder::Relaxed>(counter.Load<MemoryOrder::Relaxed>() + value);
}

void AudioTimingRecorder::Record(uint64 nanoseconds, uint64 periodNanoseconds) noexcept {
    Add(buckets_[TimingBucketOf(nanoseconds, periodNanoseconds)], 1);
    Add(samples_, 1);
    Add(totalNanoseconds_, nanoseconds);
    if (nanoseconds > maxNanoseconds_.Load<MemoryOrder::Relaxed>()) {
        maxNanoseconds_.Store<MemoryOrder::Relaxed>(nanoseconds);
    }

    // 50% 초과는 2 × ns > 기간이다. 정수에서 ns > 기간 / 2(버림)와 같다(같으면 아니다).
    if (nanoseconds > periodNanoseconds / 2) {
        Add(overHalfPeriod_, 1);
    }

    if (nanoseconds > periodNanoseconds) {
        Add(overPeriod_, 1);
    }
}

AudioTimingHistogram AudioTimingRecorder::Snapshot() const noexcept {
    AudioTimingHistogram snapshot;
    snapshot.samples = samples_.Load<MemoryOrder::Relaxed>();
    snapshot.totalNanoseconds = totalNanoseconds_.Load<MemoryOrder::Relaxed>();
    snapshot.maxNanoseconds = maxNanoseconds_.Load<MemoryOrder::Relaxed>();
    snapshot.overHalfPeriod = overHalfPeriod_.Load<MemoryOrder::Relaxed>();
    snapshot.overPeriod = overPeriod_.Load<MemoryOrder::Relaxed>();
    for (uint32 bucket = 0; bucket < TimingBucketCount; ++bucket) {
        snapshot.buckets[bucket] = buckets_[bucket].Load<MemoryOrder::Relaxed>();
    }

    return snapshot;
}

} // namespace rocks::audio
