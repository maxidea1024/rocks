#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {

// 초당 rate씩 burst까지 차는 양이다. 처음에는 가득하다.
class NetRpcBucket {
public:
    // 시각은 줄지 않는다. 한도는 부를 때마다 달라도 된다.
    void Fill(uint64 nowNs, double rate, double burst) noexcept;

    double Level() const noexcept {
        return level_;
    }

    // 0 아래로 내려갈 수 있다. 음수를 주면 돌려준다.
    void Take(double amount) noexcept {
        level_ -= amount;
    }

private:
    double level_ = 0.0;
    uint64 filledNs_ = 0;
    bool started_ = false;
};

// 1 s 구간마다 받은 양이다. 두 구간 이어서 한도를 넘는 것을 찾는다.
class NetRpcFlood {
public:
    // amount를 더한다. 이 구간과 바로 앞 구간이 모두 limit를 넘었으면 참이다.
    bool Add(uint64 nowNs, double amount, double limit) noexcept;

    // 방금 더한 것을 되돌린다.
    void Undo(double amount) noexcept {
        received_ -= amount;
        over_ = received_ > limit_;
    }

private:
    uint64 startNs_ = 0;
    double received_ = 0.0;
    double limit_ = 0.0; // 마지막에 준 한도다
    bool started_ = false;
    bool over_ = false;       // 이 구간이 넘었다
    bool overBefore_ = false; // 바로 앞 구간이 넘었다
};

// 연결 하나의 RPC 빈도 한도다(Docs/Design/GameNetworking 8.5·8.16절). 보내는 쪽과 받는 쪽이 같은
// 셈을 한다. RPC마다의 한도와 연결 전체의 수·byte 한도가 있고, 셋이 다 남아야 하나를 쓴다. byte는
// 조금이라도 남았으면 쓰고 모자란 만큼 빚진다. 그러지 않으면 큰 RPC는 언제까지나 못 간다.
//
// 사용 예:
//   auto rpc = rates.Find(schema);
//   if (!rpc) { return ...; } // OutOfMemory
//   if (!rates.TryTake(rpc.Value(), NetRpcCost(bits), nowNs)) { /* 한도를 넘었다 */ }
class ROCKS_NETREPLICATION_API NetRpcRates {
public:
    explicit NetRpcRates(const NetRpcSettings& settings) noexcept;

    void SetSettings(const NetRpcSettings& settings) noexcept {
        settings_ = settings;
    }

    // 이 RPC의 번호다. 처음이면 자리를 만든다. 이것이 있는 동안 바뀌지 않는다. 오류: OutOfMemory.
    Result<uint32> Find(const NetRpcSchema& rpc) noexcept;

    bool TryTake(uint32 rpc, uint32 cost, uint64 nowNs) noexcept;
    // TryTake로 쓴 것을 돌려준다.
    void Return(uint32 rpc, uint32 cost) noexcept;

    // 하나를 받았다. 한도의 floodFactor배를 두 구간 이어서 넘었으면 참이다.
    bool NoteReceived(uint32 rpc, uint32 cost, uint64 nowNs) noexcept;
    // NoteReceived를 되돌린다.
    void ForgetReceived(uint32 rpc, uint32 cost) noexcept;

private:
    struct Entry {
        NetRpcBucket bucket{};
        NetRpcFlood flood{};
        // 0이면 settings_의 기본값이다.
        double rate = 0.0;
        uint32 burst = 0;
    };

    double RateOf(const Entry& entry) const noexcept;
    double BurstOf(const Entry& entry) const noexcept;

    NetRpcSettings settings_;
    Array<Entry> entries_;
    HashMap<Guid, uint32> numbers_; // 함수의 안정 ID다. 파생 타입에서도 같다
    NetRpcBucket count_;
    NetRpcBucket bytes_;
    NetRpcFlood countFlood_;
    NetRpcFlood byteFlood_;
};

} // namespace rocks::net
