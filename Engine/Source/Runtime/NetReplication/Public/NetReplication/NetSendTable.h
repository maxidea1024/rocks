#pragma once

#include <Base/Types.h>
#include <NetReplication/NetSendSettings.h>

namespace rocks::net {

// 보낼 객체 하나의 점수를 정하는 것이다.
struct NetSendScore {
    float priority = 1.0f;
    uint8 distance = 0; // NetInterest::DistanceOf
    bool isOwned = false;
    bool isNew = false;       // 아직 만들지 않았다
    bool hasReliable = false; // 신뢰 RPC가 걸렸다
    uint32 waited = 0;        // 보낼 것이 된 뒤의 패스 수
    uint32 interval = 1;
};

// 간격을 뺀 기다린 패스다. 1 이상이다.
constexpr uint32 NetWaitedPasses(uint32 waited, uint32 interval) noexcept {
    return waited > interval ? waited - (interval - 1) : 1;
}

// 객체를 보내는 간격과 점수를 셈한다(Docs/Design/GameNetworking 7.18·7.19절). 송신 한 번에 연결마다
// 수천 개를 셈하므로, 거리 256가지의 것은 만들 때 구해 둔다.
class NetSendTable {
public:
    ROCKS_NETREPLICATION_API explicit NetSendTable(const NetSendSettings& settings = {}) noexcept;

    const NetSendSettings& Settings() const noexcept {
        return settings_;
    }

    // 객체가 몇 패스마다 차례인지다. 1 이상이다. distance는 NetInterest::DistanceOf의 값이고,
    // usesDistance가 거짓이면 보지 않는다.
    uint32 IntervalOf(uint32 minInterval, uint8 distance, bool usesDistance) const noexcept {
        const uint32 least = usesDistance ? intervals_[distance] : 1;
        return minInterval > least ? minInterval : least;
    }

    // 회선이 모자랄 때 차지하는 몫이다. 기다린 것은 넣지 않는다. 0.01–100이다.
    double WeightOf(const NetSendScore& of) const noexcept {
        constexpr double OwnerFactor = 2.0;
        double weight = double{of.priority} * shares_[of.distance];
        weight *= of.isOwned ? OwnerFactor : 1.0;
        weight *= of.isNew ? settings_.createBoost : 1.0;
        weight *= of.hasReliable ? settings_.rpcBoost : 1.0;
        return ClampWeight(weight);
    }

    // weight를 같은 범위로 자르고 기다린 것을 곱한다. weight는 유한하다.
    double ScoreOf(const NetSendScore& of, double weight) const noexcept {
        const double wait = NetWaitedPasses(of.waited, of.interval);
        const double starve = settings_.starvePasses;
        return ClampWeight(weight) * (wait > starve ? wait * wait / starve : wait);
    }

    // 큰 것이 먼저다. 언제나 유한하고 0보다 크다.
    double ScoreOf(const NetSendScore& of) const noexcept {
        return ScoreOf(of, WeightOf(of));
    }

private:
    static constexpr usize Distances = 256;

    // 0이거나 음수면 기다릴수록 나아지지 않고, 비가 크면 회선이 밀린 동안 끝내 가지 못한다. 셀 수
    // 없는 값은 가장 낮은 것으로 친다.
    static double ClampWeight(double weight) noexcept {
        constexpr double Lowest = 0.01;
        constexpr double Highest = 100.0;
        weight = weight > Lowest ? weight : Lowest;
        return weight < Highest ? weight : Highest;
    }

    NetSendSettings settings_;
    double shares_[Distances] = {};
    uint8 intervals_[Distances] = {};
};

} // namespace rocks::net
