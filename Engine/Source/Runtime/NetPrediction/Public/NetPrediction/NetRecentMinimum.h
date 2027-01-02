#pragma once

#include <Base/Types.h>
#include <NetBase/NetTick.h>

namespace rocks::net {

// 최근 windowNs 동안 넣은 값 가운데 가장 작은 것과 그 tick이다. 창을 여덟 칸으로 나눠 칸마다 하나만
// 쥐므로, 실제로 보는 길이는 창의 7/8과 창 사이다.
//
// 사용 예:
//   NetRecentMinimum margins(NetMsToNs(250));
//   margins.Add(0.8, tick, nowNs);
//   if (const auto* smallest = margins.Find(nowNs)) { ... smallest->value ... }
class ROCKS_NETPREDICTION_API NetRecentMinimum {
public:
    struct Entry {
        double value = 0.0;
        NetTick tick;
    };

    // windowNs가 0이면 1로 본다.
    explicit NetRecentMinimum(uint64 windowNs) noexcept;

    void Add(double value, NetTick tick, uint64 nowNs) noexcept;
    // 창 안에 넣은 것이 없으면 null이다. 다음에 넣거나 비울 때까지 유효하다.
    const Entry* Find(uint64 nowNs) const noexcept;
    void Clear() noexcept;

private:
    static constexpr uint32 SlotCount = 8;

    struct Slot {
        Entry smallest;
        uint64 period = 0;
        bool used = false;
    };

    Slot slots_[SlotCount];
    uint64 periodNs_;
};

} // namespace rocks::net
