#pragma once

#include "NetBotPacer.h"

#include <NetBots/NetBotCrowd.h>

namespace rocks::net {

struct NetBotGroupDesc {
    // 무리가 끝날 때까지 산다. 바뀌지 않는다.
    const NetBotCrowdDesc* crowd = nullptr;
    // 이 무리가 맡는 봇은 first, first + stride, …다.
    uint32 first = 0;
    uint32 stride = 1;
    uint64 startNs = 0;
};

// 스레드 하나가 맡는 봇들이다. 시각은 부르는 쪽이 넣으므로 스레드 없이도 시험한다. 봇의 소켓과
// 통계는 만든 스레드에서 없애야 하므로 처음 Step을 부른 스레드에서 없앤다.
class NetBotGroup final {
public:
    // Travel로 끊긴 뒤, 또 거절된 뒤 다시 붙을 때까지다.
    static constexpr uint64 RetryNs = 1'000'000'000;
    // Travel 뒤에 처음 다시 붙으려 한 때부터 이만큼 지나도 붙지 못하거나, 붙은 채로 이만큼 지나도
    // 시작하지 못하면 끊긴 것이다. 봇이 많으면 접속의 차례가 한 바퀴 도는 데만 이보다 걸리므로
    // LeastReturns번은 해 본다.
    static constexpr uint64 ReturnLimitNs = 60'000'000'000;
    static constexpr uint32 LeastReturns = 3;
    static constexpr uint64 SampleNs = 1'000'000'000;

    ROCKS_NETBOTS_API explicit NetBotGroup(const NetBotGroupDesc& desc) noexcept;
    ROCKS_NETBOTS_API ~NetBotGroup() noexcept;

    NetBotGroup(const NetBotGroup&) = delete;
    NetBotGroup& operator=(const NetBotGroup&) = delete;

    // 자리를 잡는다. 오류: OutOfMemory.
    ROCKS_NETBOTS_API Result<void> TryInitialize() noexcept;

    void Retarget(const NetBotTarget& target) noexcept {
        target_ = target;
    }

    ROCKS_NETBOTS_API void FollowLevels(const SharedPtr<const NetLevelRoster>& roster) noexcept;
    ROCKS_NETBOTS_API void Leave() noexcept;

    // 봇마다, 또 다시 붙을 때마다 다른 난수의 씨다.
    static uint64 SeedOf(const NetBotCrowdDesc& crowd, uint32 number, uint32 attempt) noexcept {
        return crowd.seed + number + uint64{attempt} * crowd.count;
    }

    // 차례 하나를 돈다.
    ROCKS_NETBOTS_API void Step(const NetBotTurn& turn, uint64 nowNs) noexcept;

    ROCKS_NETBOTS_API NetBotCrowdStatus Status() const noexcept;

private:
    enum class Stage : uint8 {
        Waiting,
        Joining,
        Playing,
        Left,
        Failed
    };

    struct Slot {
        UniquePtr<NetBot> bot;
        // Waiting이면 이때부터 붙을 수 있다.
        uint64 dueNs = 0;
        // Travel 뒤에 처음 다시 붙으려 하면 정해진다. 그 전에는 0이다.
        uint64 returnEndNs = 0;
        uint64 sampleNs = 0;
        // 마지막 접속을 시작한 때다.
        uint64 joinNs = 0;
        uint32 attempts = 0;
        // Travel 뒤로 해 본 수다.
        uint32 returns = 0;
        // 지금의 접속에서 playing인 시간을 여기까지 셌다.
        uint64 countedNs = 0;
        Stage stage = Stage::Waiting;
        bool isReturning = false;
        bool hasPlayed = false;
    };

    void JoinDue(uint64 nowNs) noexcept;
    // 기다린 지 가장 오래된 봇을 붙인다.
    void JoinOldest(uint64 nowNs) noexcept;
    Result<void> TryJoin(usize index) noexcept;
    void StepSlot(Slot& slot, NetTick tick, uint64 nowNs) noexcept;
    bool IsOutOfReturns(const Slot& slot, uint64 nowNs) const noexcept {
        return slot.returnEndNs != 0 && nowNs >= slot.returnEndNs && slot.returns >= LeastReturns;
    }

    // 접속이 끝났다. 다시 붙을지, 나간 것인지, 실패인지 정한다.
    void Finish(Slot& slot, NetCloseReason reason, uint64 nowNs) noexcept;
    void Fail(Slot& slot, NetCloseReason reason) noexcept;
    void FailWith(Slot& slot, ErrorCode error) noexcept;
    // 봇이 받은 것을 더하고 없앤다.
    void Release(Slot& slot) noexcept;

    NetBotGroupDesc desc_;
    NetBotTarget target_;
    SharedPtr<const NetLevelRoster> roster_;
    Array<Slot> slots_{NetAllocator()};
    // 다음 접속을 시작해도 되는 때다.
    uint64 nextJoinNs_ = 0;
    uint64 joinGapNs_ = 0;
    // 자리(Count)와 레벨은 비워 둔다. 살아 있는 봇의 것은 Status가 더한다.
    NetBotCrowdStatus totals_;
    bool isLeaving_ = false;
};

} // namespace rocks::net
