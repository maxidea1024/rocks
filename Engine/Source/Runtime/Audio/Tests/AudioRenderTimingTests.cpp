#include <Audio/AudioRenderTiming.h>
#include <TestSupport/Test.h>

// AU9d1 렌더 시간 계측 시험이다(Docs/Design/AudioSystem 3.50.10절): 칸 배치(1% 칸·넘침 경계),
// 분위수 (칸 위 끝·넘침 표지·빈 히스토그램·분모는 칸 합), 50% 초과 정확 계수 판정, 두 스냅숏 차이와
// 구간 최댓값(앞 구간의 최대가 남지 않음).
using namespace rocks;
namespace audio_render_timing_tests_file {

using namespace rocks::audio;

namespace {

// 계산하기 쉬운 블록 기간(ns)이다.
constexpr uint64 Period = 1000;
constexpr double P999 = 0.999;

} // namespace

TEST(Audio_RenderTiming_BucketBoundaries) {
    CHECK(TimingBucketOf(0, Period) == 0);
    CHECK(TimingBucketOf(499, Period) == 49);
    CHECK(TimingBucketOf(500, Period) == 50);
    CHECK(TimingBucketOf(999, Period) == 99);
    CHECK(TimingBucketOf(1000, Period) == 100);
    CHECK(TimingBucketOf(1999, Period) == 199);
    CHECK(TimingBucketOf(2000, Period) == TimingOverflowBucket);
    // 큰 값도 곱셈 넘침 없이 넘침 칸이다.
    CHECK(TimingBucketOf(~uint64{0}, Period) == TimingOverflowBucket);
    // 기간을 모르면 넘침 칸이다.
    CHECK(TimingBucketOf(1, 0) == TimingOverflowBucket);
}

// 50% 초과는 같으면 아니다. p99.9 판정은 정확한 계수다(칸 경계 문제가 없다).
TEST(Audio_RenderTiming_RecorderAndBudget) {
    AudioTimingRecorder recorder;
    recorder.Reset();
    CHECK(PercentileOfPeriod(recorder.Snapshot(), P999) == 0);
    CHECK(IntervalMaxPercent(recorder.Snapshot()) == 0);
    CHECK(WithinHalfPeriodBudget(recorder.Snapshot()));
    for (uint32 index = 0; index < 1000; ++index) {
        recorder.Record(100, Period);
    }

    recorder.Record(500, Period);
    AudioTimingHistogram snapshot = recorder.Snapshot();
    CHECK(snapshot.samples == 1001 && snapshot.overHalfPeriod == 0);
    recorder.Record(600, Period);
    snapshot = recorder.Snapshot();
    CHECK(snapshot.overHalfPeriod == 1 && snapshot.overPeriod == 0);
    CHECK(WithinHalfPeriodBudget(snapshot));
    // 순위 올림(0.999 × 1002 → 1001번째) — 칸 50(500 ns)의 위 끝이다.
    CHECK(PercentileOfPeriod(snapshot, P999) == 51);
    CHECK(PercentileOfPeriod(snapshot, 0.5) == 11);
    CHECK(PercentileOfPeriod(snapshot, 1.0) == 61);
    CHECK(IntervalMaxPercent(snapshot) == 61);
    CHECK(snapshot.maxNanoseconds == 600 && snapshot.totalNanoseconds == 1000 * 100 + 1100);
    recorder.Record(600, Period);
    CHECK(!WithinHalfPeriodBudget(recorder.Snapshot()));
    recorder.Record(1001, Period);
    recorder.Record(5000, Period);
    snapshot = recorder.Snapshot();
    CHECK(snapshot.overPeriod == 2 && snapshot.overHalfPeriod == 4);
    CHECK(PercentileOfPeriod(snapshot, 1.0) == TimingOverflowPercent);
    CHECK(IntervalMaxPercent(snapshot) == TimingOverflowPercent);
    recorder.Reset();
    CHECK(recorder.Snapshot().samples == 0 && HistogramCount(recorder.Snapshot()) == 0);
}

// 분위수의 분모는 칸 합이다(필드 사이 찢어진 읽기 — samples가 칸 합과 달라도 칸으로 정한다).
TEST(Audio_RenderTiming_PercentileUsesBucketSum) {
    AudioTimingHistogram histogram;
    histogram.samples = 0;
    histogram.buckets[10] = 999;
    histogram.buckets[70] = 1;
    CHECK(HistogramCount(histogram) == 1000);
    CHECK(PercentileOfPeriod(histogram, P999) == 11);
    CHECK(PercentileOfPeriod(histogram, 1.0) == 71);
}

// 차이: 구간 최댓값은 차이 칸에서 정하므로 앞 구간의 큰 값이 남지 않는다. 누계 최댓값은 뒤 값이다.
TEST(Audio_RenderTiming_SubtractWindows) {
    AudioTimingRecorder recorder;
    recorder.Reset();
    recorder.Record(1500, Period);
    const AudioTimingHistogram first = recorder.Snapshot();
    for (uint32 index = 0; index < 10; ++index) {
        recorder.Record(200, Period);
    }

    const AudioTimingHistogram second = recorder.Snapshot();
    const AudioTimingHistogram window = Subtract(second, first);
    CHECK(window.samples == 10 && HistogramCount(window) == 10);
    CHECK(window.overHalfPeriod == 0 && window.overPeriod == 0);
    CHECK(window.totalNanoseconds == 2000);
    CHECK(IntervalMaxPercent(window) == 21);
    CHECK(window.maxNanoseconds == 1500);
    // 순서가 바뀐(다른 장치 열기의) 스냅숏은 0으로 자른다.
    const AudioTimingHistogram reversed = Subtract(first, second);
    CHECK(reversed.samples == 0 && HistogramCount(reversed) == 0);
}

} // namespace audio_render_timing_tests_file
