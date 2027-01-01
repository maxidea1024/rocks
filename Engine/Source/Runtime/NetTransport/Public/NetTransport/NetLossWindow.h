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

    // 지금까지 센 것을 적어 둔다. 상대의 소식이 이어지는 동안 거듭 부른다.
    void Mark(uint64 nowNs) noexcept;

    // 마지막 Mark 뒤에 센 손실을 없던 것으로 한다. 상대가 멈춰 있어 소식이 없던 동안 시간으로
    // 정한 손실은 회선의 것이 아니다(7.54절). 받은 것으로 센 것은 남는다.
    // 없앤 수를 돌려준다.
    uint32 ForgiveSinceMark() noexcept;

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
    Bucket marked_; // 적어 둔 때의 구간과 그때까지 그 구간에 센 것이다
};

} // namespace rocks::net
