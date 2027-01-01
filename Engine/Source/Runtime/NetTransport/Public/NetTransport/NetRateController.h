#pragma once

#include <Base/Types.h>

namespace rocks::net {

struct NetRateLimits {
    // 처음 값이자 상한이다(net.rate.max, 클라이언트는 net.rate.client_max).
    uint32 maximum = 64'000;
    // 아무리 나빠도 이만큼은 보낸다(net.rate.min).
    uint32 minimum = 8'000;
    uint32 intervalMs = 500; // 평가 간격(net.rate.eval_interval)
};

// 평가 때 보는 망의 상태다.
struct NetRateSample {
    double lossPercent = 0.0;
    // 그 손실률을 낸 패킷 수다. 적으면 손실률을 믿지 않는다.
    uint32 lossSampleCount = 0;
    uint64 smoothedRttNs = 0;
    uint64 minimumRttNs = 0;
};

enum class NetRateChange : uint8 {
    None,
    Lowered,
    Raised,
};

// 손실과 지연을 보고 송신 속도(byte/s)를 고른다(Docs/Design/GameNetworking 3.8절). 나빠지면 15%씩
// 낮추고, 2초 동안 괜찮으면 상한의 5%씩 올린다.
class ROCKS_NETTRANSPORT_API NetRateController {
public:
    // 상한부터 시작한다. 낮은 값에서 올라가면 처음 동기화가 늦어진다.
    void Reset(const NetRateLimits& limits, uint64 nowNs) noexcept;

    // 평가할 때가 됐는지다.
    bool IsDue(uint64 nowNs) const noexcept {
        return nowNs >= nextNs_;
    }

    NetRateChange Evaluate(const NetRateSample& sample, uint64 nowNs) noexcept;

    // 이 상태에서 평가하면 낮추는지다.
    static bool IsCongested(const NetRateSample& sample) noexcept;

    // 낮춘 속도를 bytesPerSecond로 되돌린다(상한까지). 지금이 더 빠르면 그대로다. 평가하는 때는
    // 바꾸지 않는다.
    NetRateChange Restore(uint32 bytesPerSecond) noexcept;

    uint32 BytesPerSecond() const noexcept {
        return rate_;
    }

    const NetRateLimits& Limits() const noexcept {
        return limits_;
    }

private:
    NetRateLimits limits_;
    uint32 rate_ = 0;
    uint64 nextNs_ = 0;
    uint64 clearSinceNs_ = 0; // 마지막으로 나빴던 시각
};

} // namespace rocks::net
