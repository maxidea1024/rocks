#include <NetTransport/NetLossWindow.h>

#include <Core/Assert.h>

namespace rocks::net {
namespace {

constexpr double LossPercentScale = 100.0;

} // namespace

NetLossWindow::Bucket& NetLossWindow::At(uint64 nowNs) noexcept {
    const uint64 index = nowNs / BucketNs;
    Bucket& bucket = buckets_[index % LongBuckets];
    if (bucket.index != index) {
        bucket = Bucket{.index = index};
    }

    return bucket;
}

void NetLossWindow::AddDelivered(uint64 nowNs) noexcept {
    ++At(nowNs).delivered;
}

void NetLossWindow::AddLost(uint64 nowNs) noexcept {
    ++At(nowNs).lost;
}

void NetLossWindow::AddLate(uint64 nowNs, uint32 count) noexcept {
    At(nowNs).late += count;
}

void NetLossWindow::Reset() noexcept {
    *this = NetLossWindow();
}

double NetLossWindow::Percent(uint64 nowNs, uint32 bucketCount) const noexcept {
    ROCKS_ASSERT(bucketCount <= LongBuckets);
    const uint64 newest = nowNs / BucketNs;
    uint64 delivered = 0;
    uint64 lost = 0;
    uint64 late = 0;
    for (const Bucket& bucket : buckets_) {
        if (bucket.index <= newest && newest - bucket.index < bucketCount) {
            delivered += bucket.delivered;
            lost += bucket.lost;
            late += bucket.late;
        }
    }

    const uint64 total = delivered + lost;
    const uint64 counted = lost > late ? lost - late : 0;
    return total != 0 ? LossPercentScale * static_cast<double>(counted) / static_cast<double>(total)
                      : 0.0;
}

} // namespace rocks::net
