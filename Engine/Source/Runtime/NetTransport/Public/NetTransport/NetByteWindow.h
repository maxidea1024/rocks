#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 최근 1초에 오간 byte 수다. 연결의 지금 대역을 보여 주는 데 쓴다.
class ROCKS_NETTRANSPORT_API NetByteWindow {
public:
    // 시각은 앞의 것보다 이를 수 있다. 창보다 오래된 것은 버린다.
    void Add(uint64 nowNs, usize byteCount) noexcept;
    uint64 BytesPerSecond(uint64 nowNs) const noexcept;

private:
    static constexpr uint32 BucketCount = 10;
    static constexpr uint64 BucketNs = 100'000'000;

    struct Bucket {
        uint64 index = 0;
        uint64 bytes = 0;
    };

    Bucket buckets_[BucketCount] = {};
};

} // namespace rocks::net
