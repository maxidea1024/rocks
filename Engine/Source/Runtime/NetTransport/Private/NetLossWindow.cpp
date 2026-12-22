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

NetLossWindow::Bucket NetLossWindow::Sum(uint64 nowNs, uint32 bucketCount) const noexcept {
    ROCKS_ASSERT(bucketCount <= LongBuckets);
    const uint64 newest = nowNs / BucketNs;
    Bucket sum;
    for (const Bucket& bucket : buckets_) {
        if (bucket.index <= newest && newest - bucket.index < bucketCount) {
            sum.delivered += bucket.delivered;
            sum.lost += bucket.lost;
            sum.late += bucket.late;
        }
    }

    return sum;
}

double NetLossWindow::Percent(uint64 nowNs, uint32 bucketCount) const noexcept {
    const Bucket sum = Sum(nowNs, bucketCount);
    const uint32 total = sum.delivered + sum.lost;
    const uint32 counted = sum.lost > sum.late ? sum.lost - sum.late : 0;
    return total != 0 ? LossPercentScale * static_cast<double>(counted) / static_cast<double>(total)
                      : 0.0;
}

uint32 NetLossWindow::SampleCount(uint64 nowNs, uint32 bucketCount) const noexcept {
    const Bucket sum = Sum(nowNs, bucketCount);
    return sum.delivered + sum.lost;
}

} // namespace rocks::net
