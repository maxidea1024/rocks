#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetWatchedTime.h>

namespace rocks::net {

class NetServerReplication;
class NetWorldReplication;

// 접속자 하나가 처음 상태를 다 받았는지 본다(Docs/Design/GameNetworking 6.68절). 상대가 올린 레벨을
// 모두 알린 뒤 그때 갈 것을 초기 집합으로 찍고, 그것이 모두 도착하면 시작시켜도 된다. 접속 한
// 번에 하나 쓴다. 세션은 모르고, 시각은 부르는 쪽이 준다.
//
// 사용 예:
//   start.Begin(nowNs, watched, sentBytes);           // 로그인했다
//   start.Advance(replication, link, nowNs);          // 송신마다, SendMessages 뒤
//   if (start.IsSynced(replication, link)) { ... }    // 수신마다, 결말을 받은 뒤
//   start.Finish(replication, link, playerId, nowNs, sentBytes, stats); // PlayerStart를 보냈다
class NetServerStart {
public:
    // watched는 같은 때의 NetEndpoint::Watched다. 시한은 그것으로 잰다.
    void Begin(uint64 nowNs, NetWatchedTime watched, uint64 sentBytes) noexcept;

    void Advance(NetWorldReplication& replication, uint32 link, uint64 nowNs) noexcept;

    // 로그인했고 아직 시작하지 않았다.
    bool IsWaiting() const noexcept {
        return state_ == State::WaitingLevels || state_ == State::Syncing;
    }

    bool IsSynced(const NetWorldReplication& replication, uint32 link) const noexcept;

    // timeoutMs가 0이면 언제나 거짓이다.
    bool IsLate(NetWatchedTime watched, uint32 timeoutMs) const noexcept;

    // 시작했다. 걸린 것을 통계와 로그에 남긴다.
    void Finish(const NetWorldReplication& replication, uint32 link, uint32 playerId, uint64 nowNs,
                uint64 sentBytes, NetStatBlock& stats) noexcept;

    // 무엇을 기다리는지 한 구절로 덧붙인다. 기다리는 중일 때만 부른다. 오류: out의 것.
    Result<void> DescribeWait(const NetWorldReplication& replication, uint32 link,
                              StringBuilderBase& out) const noexcept;

    // 로그인한 때부터다.
    double WaitedMs(uint64 nowNs) const noexcept;

private:
    enum class State : uint8 {
        None, // 로그인하지 않았다
        WaitingLevels,
        Syncing,
        Started
    };

    State state_ = State::None;
    // 0이면 아직이다.
    uint64 begunNs_ = 0;
    uint64 syncingNs_ = 0;
    NetWatchedTime begunAt_;
    // 로그인할 때까지 이 연결에 보낸 byte다.
    uint64 sentBytes_ = 0;
};

} // namespace rocks::net
