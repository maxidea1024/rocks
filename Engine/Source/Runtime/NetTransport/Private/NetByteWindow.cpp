#include <NetTransport/NetByteWindow.h>

namespace rocks::net {

void NetByteWindow::Add(uint64 nowNs, usize byteCount) noexcept {
    const uint64 index = nowNs / BucketNs;
    Bucket& bucket = buckets_[index % BucketCount];
    if (bucket.index > index) {
        return; // 창보다 오래된 도착이다
    }

    if (bucket.index != index) {
        bucket = Bucket{.index = index};
    }

    bucket.bytes += byteCount;
}

uint64 NetByteWindow::BytesPerSecond(uint64 nowNs) const noexcept {
    // 창이 1초이므로 합이 곧 초당 값이다.
    static_assert(BucketCount * BucketNs == 1'000'000'000);
    const uint64 newest = nowNs / BucketNs;
    uint64 bytes = 0;
    for (const Bucket& bucket : buckets_) {
        if (bucket.index <= newest && newest - bucket.index < BucketCount) {
            bytes += bucket.bytes;
        }
    }

    return bytes;
}

} // namespace rocks::net
