#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 최근 1초와 10초의 손실률이다(Docs/Design/GameNetworking 3.4절). 결말이 정해진 때의 구간에 센다.
// 상대가 늦게 받아 버렸다고 알린 수는 손실에서 뺀다. 순서 바뀜은 혼잡 신호가 아니다.
class ROCKS_NETTRANSPORT_API NetLossWindow {
public:
    static constexpr uint32 ShortBuckets = 10;
    static constexpr uint32 LongBuckets = 100;

    void AddDelivered(uint64 nowNs) noexcept;
    void AddLost(uint64 nowNs) noexcept;
    void AddLate(uint64 nowNs, uint32 count) noexcept;
    void Reset() noexcept;

    // 0–100이다. 그 구간에 결말이 난 패킷이 없으면 0이다. bucketCount는 LongBuckets 이하다.
    double Percent(uint64 nowNs, uint32 bucketCount) const noexcept;

    // 그 구간에 결말이 난 패킷 수다. 적으면 손실률이 우연에 흔들린다.
    uint32 SampleCount(uint64 nowNs, uint32 bucketCount) const noexcept;

private:
    static constexpr uint64 BucketNs = 100'000'000;

    struct Bucket {
        uint64 index = 0;
        uint32 delivered = 0;
        uint32 lost = 0;
        uint32 late = 0;
    };

    Bucket& At(uint64 nowNs) noexcept;
    Bucket Sum(uint64 nowNs, uint32 bucketCount) const noexcept;

    Bucket buckets_[LongBuckets] = {};
};

} // namespace rocks::net
