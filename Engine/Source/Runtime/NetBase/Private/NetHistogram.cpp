#include <NetBase/NetHistogram.h>

#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr uint32 DoubleMantissaBits = 52;
constexpr uint32 DoubleExponentBias = 1023;
constexpr uint32 OctaveStepBits = 2;
static_assert(1U << OctaveStepBits == NetHistogramBucketsPerOctave);

// 히스토그램이 담는 가장 작은 단위다. 96 bucket이 약 24 옥타브이므로 위쪽 한계는 이 값의 약 1,200만
// 배다.
constexpr double FirstMillisecondBound = 0.1;
constexpr double FirstNanosecondBound = 16.0;
constexpr double FirstCentimeterBound = 0.01;
constexpr double FirstPercentBound = 0.01;
constexpr double FirstSecondBound = 0.01;

} // namespace

double NetHistogramFirstBound(NetStatUnit unit) noexcept {
    switch (unit) {
    case NetStatUnit::Nanoseconds:
        return FirstNanosecondBound;
    case NetStatUnit::Milliseconds:
        return FirstMillisecondBound;
    case NetStatUnit::Seconds:
        return FirstSecondBound;
    case NetStatUnit::Percent:
        return FirstPercentBound;
    case NetStatUnit::Centimeters:
        return FirstCentimeterBound;
    case NetStatUnit::Count:
    case NetStatUnit::Bytes:
    case NetStatUnit::Bits:
    case NetStatUnit::Ticks:
    case NetStatUnit::Hertz:
        break;
    }

    return 1.0;
}

uint32 NetHistogramBucketOf(double value, double firstBound) noexcept {
    const double ratio = value / firstBound;
    if (!(ratio >= 1.0)) {
        return 0;
    }

    const uint64 bits = platform::BitCast<uint64>(ratio);
    const uint32 octave = static_cast<uint32>(bits >> DoubleMantissaBits) - DoubleExponentBias;
    const uint32 step = static_cast<uint32>(bits >> (DoubleMantissaBits - OctaveStepBits)) &
                        (NetHistogramBucketsPerOctave - 1);
    const uint32 bucket = 1 + octave * NetHistogramBucketsPerOctave + step;
    return bucket < NetHistogramBucketCount ? bucket : NetHistogramBucketCount - 1;
}

double NetHistogramLowerBound(uint32 bucket, double firstBound) noexcept {
    if (bucket == 0) {
        return 0.0;
    }

    const uint32 octave = (bucket - 1) / NetHistogramBucketsPerOctave;
    const uint32 step = (bucket - 1) % NetHistogramBucketsPerOctave;
    const double base =
        platform::BitCast<double>(uint64{DoubleExponentBias + octave} << DoubleMantissaBits);
    return firstBound * base * (1.0 + static_cast<double>(step) / NetHistogramBucketsPerOctave);
}

uint64 NetHistogram::Count() const noexcept {
    uint64 count = 0;
    for (const uint64 bucket : buckets) {
        count += bucket;
    }

    return count;
}

double NetHistogram::Mean() const noexcept {
    const uint64 count = Count();
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

double NetHistogram::Quantile(double fraction) const noexcept {
    const uint64 count = Count();
    if (count == 0) {
        return 0.0;
    }

    const double clamped = !(fraction > 0.0) ? 0.0 : fraction < 1.0 ? fraction : 1.0;
    const double rank = clamped * static_cast<double>(count);
    double passed = 0.0;
    double value = maximum;
    for (uint32 index = 0; index < NetHistogramBucketCount; ++index) {
        const double here = static_cast<double>(buckets[index]);
        if (here > 0.0 && passed + here >= rank) {
            const double lower = NetHistogramLowerBound(index, firstBound);
            const double upper = NetHistogramLowerBound(index + 1, firstBound);
            value = lower + (upper - lower) * ((rank - passed) / here);
            break;
        }

        passed += here;
    }

    if (value < minimum) {
        return minimum;
    }

    return value > maximum ? maximum : value;
}

void NetHistogram::Record(double value) noexcept {
    const bool first = Count() == 0;
    ++buckets[NetHistogramBucketOf(value, firstBound)];
    sum += value;
    minimum = first || value < minimum ? value : minimum;
    maximum = first || value > maximum ? value : maximum;
}

void NetHistogram::Merge(const NetHistogram& other) noexcept {
    if (other.Count() == 0) {
        return;
    }

    const bool first = Count() == 0;
    for (uint32 index = 0; index < NetHistogramBucketCount; ++index) {
        buckets[index] += other.buckets[index];
    }

    sum += other.sum;
    minimum = first || other.minimum < minimum ? other.minimum : minimum;
    maximum = first || other.maximum > maximum ? other.maximum : maximum;
}

NetHistogram NetHistogram::Since(const NetHistogram& earlier) const noexcept {
    NetHistogram result;
    result.firstBound = firstBound;
    bool any = false;
    for (uint32 index = 0; index < NetHistogramBucketCount; ++index) {
        const uint64 added =
            buckets[index] > earlier.buckets[index] ? buckets[index] - earlier.buckets[index] : 0;
        result.buckets[index] = added;
        if (added == 0) {
            continue;
        }

        if (!any) {
            result.minimum = NetHistogramLowerBound(index, firstBound);
            any = true;
        }

        result.maximum = NetHistogramLowerBound(index + 1, firstBound);
    }

    if (!any) {
        return result;
    }

    // 전체 범위를 벗어날 수는 없다. 첫 bucket의 아래 경계(0)와 마지막 bucket의 위 경계도 여기서
    // 바로잡힌다.
    result.sum = sum - earlier.sum;
    result.minimum = result.minimum < minimum || result.buckets[0] != 0 ? minimum : result.minimum;
    result.maximum = result.maximum > maximum || result.buckets[NetHistogramBucketCount - 1] != 0
                         ? maximum
                         : result.maximum;
    return result;
}

} // namespace rocks::net
