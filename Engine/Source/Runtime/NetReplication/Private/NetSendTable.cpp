#include <NetReplication/NetSendTable.h>

namespace rocks::net {

NetSendTable::NetSendTable(const NetSendSettings& settings) noexcept : settings_(settings) {
    constexpr double FarShare = 0.25;
    constexpr double Farthest = Distances - 1;
    for (usize distance = 0; distance < Distances; ++distance) {
        const auto steps = static_cast<double>(distance);
        const double share = steps / Farthest;
        // 1이면 반경 밖에서 떠나기를 기다리는 것까지 모두 든다.
        const auto isWithin = [share](double limit) noexcept {
            return share < limit || limit >= 1.0;
        };
        const uint32 stage = isWithin(settings.nearShare) ? 0 : isWithin(settings.midShare) ? 1 : 2;
        const uint8 interval = settings.intervals[stage];
        intervals_[distance] = interval > 1 ? interval : 1;
        shares_[distance] = 1.0 - (1.0 - FarShare) * steps / Farthest;
    }
}

} // namespace rocks::net
