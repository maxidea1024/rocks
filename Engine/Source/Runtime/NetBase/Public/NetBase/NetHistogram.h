#pragma once

#include <Base/Types.h>
#include <NetBase/NetStat.h>

namespace rocks::net {

// bucket 배치다: 첫 bucket은 첫 경계보다 작은 값(0·음수 포함), 그 위로 2배 구간마다 같은 폭 넷이다.
// 마지막 bucket은 그 위의 값을 모두 받는다.
inline constexpr uint32 NetHistogramBucketsPerOctave = 4;
inline constexpr uint32 NetHistogramBucketCount = 96;

// 단위의 첫 경계다. 이보다 작은 값은 구분하지 않는다.
ROCKS_NETBASE_API double NetHistogramFirstBound(NetStatUnit unit) noexcept;

// value가 들어가는 bucket 번호다. bit 연산만 쓰므로 모든 플랫폼에서 같다. 유한하지 않은 값을 넣지
// 않는다.
ROCKS_NETBASE_API uint32 NetHistogramBucketOf(double value, double firstBound) noexcept;

// bucket이 담는 값의 아래 경계(포함)다. 0번은 0이다. bucket이 NetHistogramBucketCount면 마지막
// bucket의 위 경계다.
ROCKS_NETBASE_API double NetHistogramLowerBound(uint32 bucket, double firstBound) noexcept;

// 분포의 사본이다(NetStatBlock·NetStatPublisher가 낸다). 합치고 빼고 분위를 읽는다. 할당하지
// 않는다.
//
// 사용 예:
//   const NetHistogram sizes = publisher.Distribution(StatPacketSize);
//   Log::Info(LogNet, "p95 packet {Bytes} bytes", sizes.Quantile(0.95));
//
// 분위 값의 오차는 bucket 폭(값의 25%) 이하다. 다른 스레드가 쓰는 블록을 읽은 사본은 마지막 기록 몇
// 개가 일부 칸에만 들어가 있을 수 있다.
struct ROCKS_NETBASE_API NetHistogram {
    double firstBound = 1.0;
    uint64 buckets[NetHistogramBucketCount] = {};
    double sum = 0.0;
    // count가 0이면 둘 다 0이다.
    double minimum = 0.0;
    double maximum = 0.0;

    // 모든 bucket의 합이다.
    uint64 Count() const noexcept;

    double Mean() const noexcept;

    // 0–1의 분위 값이다. bucket 안은 선형으로 메우고 [minimum, maximum]으로 자른다. 비었으면 0이다.
    double Quantile(double fraction) const noexcept;

    void Record(double value) noexcept;

    // 다른 분포를 더한다. firstBound가 같아야 한다.
    void Merge(const NetHistogram& other) noexcept;

    // earlier 뒤로 쌓인 것만 남긴 분포다. 그 구간의 정확한 최소·최대는 알 수 없어 bucket 경계로
    // 어림한다. earlier는 이 분포의 이전 사본이다.
    NetHistogram Since(const NetHistogram& earlier) const noexcept;
};

} // namespace rocks::net
