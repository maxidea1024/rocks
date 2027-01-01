#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetAddress.h>
#include <NetGame/NetGameSettings.h>

#if ROCKS_WITH_NET_BOTS
#include <NetBots/NetBotCrowd.h>
#endif

namespace rocks::net {

class NetSessionServer;
struct NetLevelRoster;

struct NetServerBotsDesc {
    // 0이면 봇이 없다.
    uint32 count = 0;
    // 서버의 것과 같게 준다.
    uint32 tickRate = 60;
    StringView buildId{};
};

// 서버가 자기 프로세스에서 돌리는 봇들이다(net.bots.count, Docs/Design/GameNetworking 7.58절). 다른
// 접속자처럼 loopback의 OS 소켓으로 붙으므로 서버는 봇을 가리지 않는다. 봇은 자기 스레드에서 돌고,
// 이 객체는 게임 스레드에서만 부른다. 배포 빌드에서는 아무 일도 하지 않는다.
//
// 사용 예(NetServerHost):
//   bots.OpenWorld(session, {.count = 20});   // World를 열 때마다
//   if (bots.WantsLevels()) { bots.FollowLevels(roster); }
//   bots.Update(nowNs);                       // tick마다
//   bots.Stop();                              // 서버를 닫기 전에
class ROCKS_NETGAME_API NetServerBots final {
public:
    // 이 프로세스에서 local에 붙는 주소다. 모든 주소에서 듣는 소켓이면 loopback이다.
    static NetAddress JoinAddressOf(const NetAddress& local) noexcept;

#if ROCKS_WITH_NET_BOTS
    // 처음이면 봇들이 접속을 시작하고, 그 뒤에는 봇이 다시 붙을 월드를 알린다. 시작하지 못해도
    // 서버는 돈다. 까닭은 로그에 남긴다.
    void OpenWorld(NetSessionServer& session, const NetServerBotsDesc& desc) noexcept;

    bool WantsLevels() const noexcept {
        return isRunning_;
    }

    void FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept;

    // 1초마다 봇의 상태를 읽는다. 모두 들어왔거나, 들어오지 못한 봇이 늘었거나, 다시 붙으려는 봇이
    // 오래 남아 있으면 로그에 남긴다.
    void Update(uint64 nowNs) noexcept;

    // 마지막으로 읽은, 플레이하는 봇의 수다.
    uint32 PlayingCount() const noexcept {
        return status_.playing;
    }

    // 마지막 Update가 읽은 것이다. 배포 빌드에는 없다.
    const NetBotCrowdStatus& Status() const noexcept {
        return status_;
    }

    // 봇의 스레드를 끝낸다. 서버에 알리지 않는다.
    void Stop() noexcept;

private:
    void Start(NetSessionServer& session, const NetBotTarget& target,
               const NetServerBotsDesc& desc) noexcept;
    void ReportFailures(uint64 nowNs) noexcept;
    void ReportWaiting(uint64 nowNs) noexcept;

    NetBotCrowd crowd_;
    NetBotCrowdStatus status_;
    uint32 count_ = 0;
    uint64 readNs_ = 0;
    // 로그에 마지막으로 남긴 실패의 수와 때다.
    uint32 toldFailures_ = 0;
    uint64 toldNs_ = 0;
    uint64 toldRetries_ = 0;
    uint64 waitingSinceNs_ = 0;
    bool hasTriedStart_ = false;
    bool isRunning_ = false;
    bool hasToldAllPlay_ = false;
#else
    void OpenWorld(NetSessionServer&, const NetServerBotsDesc&) noexcept {
    }

    bool WantsLevels() const noexcept {
        return false;
    }

    void FollowLevels(SharedPtr<const NetLevelRoster>) noexcept {
    }

    void Update(uint64) noexcept {
    }

    uint32 PlayingCount() const noexcept {
        return 0;
    }

    void Stop() noexcept {
    }
#endif
};

} // namespace rocks::net
