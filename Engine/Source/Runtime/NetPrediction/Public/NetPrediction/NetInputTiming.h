#pragma once

#include <Base/Types.h>
#include <NetPrediction/NetRecentMinimum.h>

namespace rocks::net {

// 도착한 입력을 어떻게 다룰지다.
enum class NetInputArrival : uint8 {
    Waiting,   // 첫 사본이고 아직 그 tick을 돌리지 않았다. queue에 넣는다
    Late,      // 첫 사본이지만 그 tick을 이미 돌렸다
    TooLate,   // 기억하는 것보다 낡아 첫 사본인지 모른다. 버린다
    TooEarly,  // queue의 깊이보다 먼 tick이다. 버린다
    Duplicate, // 이미 받은 것의 사본이다. 아무 일도 하지 않는다
};

// 서버가 연결마다 입력이 얼마나 일찍 오는지를 재는 것이다(Docs/Design/GameNetworking 9.18절).
//
// 여유는 "그 tick을 실제로 돌린 frame의 수신 시각 − 입력이 도착한 시각"을 tick 길이로 나눈 값이다.
// 실제로 쓴 때와 견주므로 서버가 밀리거나 몰아서 도는 것이 저절로 들어간다. 음수면 늦은 것이다.
// 클라이언트의 NetTickClock이 이 값으로 자기 시계를 맞춘다.
//
// 사용 예:
//   NetInputTiming timing(tickNs, NetMsToNs(250));
//   timing.Start(currentTick);
//   if (timing.Arrive(tick, connection.LastReceiveNs()) == NetInputArrival::Waiting) { ... }
//   timing.Run(tick, receiveNs);                          // 스텝마다, tick 차례로
//   if (const auto* margin = timing.Smallest(nowNs)) { ... }   // Clock frame에 싣는다
//
// 시각은 모두 같은 단조 시계의 ns다.
class ROCKS_NETPREDICTION_API NetInputTiming {
public:
    // 이보다 먼저 돌린 tick의 시각은 잊는다. 그런 입력의 여유는 음수로 이만큼이다.
    static constexpr uint32 RememberedTicks = 64;
    // 아직 돌리지 않은 입력을 이만큼 앞까지 받는다(queue의 깊이).
    static constexpr uint32 QueueTicks = 16;

    // tickNs는 tick 하나의 실제 길이다(0이면 1로 본다).
    NetInputTiming(uint64 tickNs, uint64 windowNs) noexcept;

    // lastRun까지 돌린 것으로 하고 처음부터 잰다.
    void Start(NetTick lastRun) noexcept;
    // 잰 것만 버린다. 시간이 멈췄다 이어진 때에 쓴다.
    void ClearMargins() noexcept;
    void SetTickNs(uint64 tickNs) noexcept;

    NetInputArrival Arrive(NetTick tick, uint64 arrivalNs) noexcept;
    // 그 tick을 돌리기 시작한다. receiveNs는 그 frame이 수신을 시작한 시각이다. 앞의 것보다 큰
    // tick이어야 한다. 입력이 와 있으면 참이다.
    bool Run(NetTick tick, uint64 receiveNs) noexcept;

    // 최근 창에서 가장 작은 여유(tick 단위)와 그 입력의 tick이다. 잰 것이 없으면 null이다.
    const NetRecentMinimum::Entry* Smallest(uint64 nowNs) const noexcept {
        return margins_.Find(nowNs);
    }

    // 입력 없이 돌렸는데 더 새 입력은 이미 와 있던 tick의 수다. 겹쳐 보낸 것까지 모두 잃은 것이다.
    uint64 GapCount() const noexcept {
        return gaps_;
    }

    NetTick LastRun() const noexcept {
        return lastRun_;
    }

private:
    // 돌린 것과 기다리는 것이 같은 칸을 쓰지 않는다.
    static constexpr uint32 EntryCount = 128;
    static_assert(EntryCount >= RememberedTicks + QueueTicks);

    struct Entry {
        NetTick tick;
        uint64 arrivalNs = 0;
        uint64 runNs = 0;
        bool received = false;
        bool ran = false;
    };

    Entry& EntryOf(NetTick tick) noexcept;
    void AddMargin(double margin, NetTick tick, uint64 nowNs) noexcept;

    Entry entries_[EntryCount];
    NetRecentMinimum margins_;
    NetTick lastRun_;
    NetTick newest_;
    uint64 tickNs_;
    uint64 gaps_ = 0;
};

} // namespace rocks::net
