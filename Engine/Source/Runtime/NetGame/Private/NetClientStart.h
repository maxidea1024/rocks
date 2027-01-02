#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetWatchedTime.h>
#include <NetReplication/NetObjectId.h>
#include <NetSession/NetSessionMessages.h>

namespace rocks {
class GameInstance;
class World;
} // namespace rocks

namespace rocks::net {

class NetWorldReceiver;

// NetClientStart::Update의 결과다.
enum class NetStartResult : uint8 {
    Waiting,
    Started, // 이번에 시작했다. 한 번만 온다
    Running,
    NoLocalPlayer, // 이 기기에 이을 사람이 없다
    TimedOut,
};

// 접속한 World에서 플레이어를 시작한다(Docs/Design/GameNetworking 6.66절). 서버가 시작해도 된다고
// 하고, World가 시작하고, 이 연결의 PlayerController가 오고, 그때 에셋을 기다리던 객체가 끝나면 이
// 기기의 사람과 잇는다. 시작한 뒤에도 서버가 PlayerController를 다시 만들면 새것과 잇는다. 접속 한
// 번에 하나 쓴다. 세션은 모르고, 시각은 부르는 쪽이 준다.
//
// 사용 예:
//   start.Begin(nowNs);                 // WorldReady를 보냈다
//   start.Allow(message, nowNs, watched); // PlayerStart가 왔다
//   switch (start.Update(game, world, receiver, nowNs, watched, timeoutMs)) { ... } // frame마다,
//   World Tick 밖
//
// watched는 NetEndpoint::Watched다. 시한은 그것으로 재고, nowNs는 로그에 쓴다.
class NetClientStart {
public:
    void Begin(uint64 nowNs) noexcept;

    // 두 번째부터는 아무것도 하지 않는다.
    void Allow(const NetPlayerStart& message, uint64 nowNs, NetWatchedTime watched) noexcept;

    // 게임 코드가 돈다. 그 안에서 접속을 끝낼 수 있다. timeoutMs가 0이면 끝없이 기다린다.
    NetStartResult Update(GameInstance& game, World& world, const NetWorldReceiver& receiver,
                          uint64 nowNs, NetWatchedTime watched, uint32 timeoutMs) noexcept;

    bool HasStarted() const noexcept {
        return startedNs_ != 0;
    }

    // 시작한 뒤에 PlayerController가 없어졌고 새것이 아직 오지 않았다.
    bool HasLostController() const noexcept {
        return lostNs_ != 0;
    }

    // 무엇을 기다리는지 한 구절로 덧붙인다. 시작했으면 아무것도 쓰지 않는다. 오류: out의 것.
    Result<void> DescribeWait(World& world, const NetWorldReceiver& receiver,
                              StringBuilderBase& out) const noexcept;

private:
    static constexpr uint64 ReportIntervalNs = 10'000'000'000;

    // 에셋 말고 남은 것이 있는지다.
    bool IsBlocked(World& world, const NetWorldReceiver& receiver) const noexcept;
    // 끝난 객체를 waiting_에서 뺀다.
    void DropFinishedAssets(const NetWorldReceiver& receiver) noexcept;
    void ReportWait(World& world, const NetWorldReceiver& receiver, uint64 nowNs) noexcept;
    void ReportStart(uint64 nowNs) const noexcept;
    // 시작한 뒤에 이어져 있는지를 적고, 끊긴 채면 때마다 알린다.
    void NoteLinked(bool linked, uint64 nowNs) noexcept;

    // PlayerStart를 받은 때에 에셋을 기다리던 객체다. 그 뒤에 온 것은 기다리지 않는다.
    Array<NetObjectId> waiting_{NetAllocator()};
    // 0이면 아직이다.
    uint64 begunNs_ = 0;
    uint64 allowedNs_ = 0;
    NetWatchedTime allowedAt_; // allowedNs_가 0이 아닐 때만 뜻이 있다
    uint64 startedNs_ = 0;
    uint64 lostNs_ = 0;
    uint64 reportedNs_ = 0;
    bool needsPlayerState_ = false;
    bool listed_ = false;
};

} // namespace rocks::net
