#include "NetServerBots.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_NET_BOTS

#include "NetGameLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetSession/NetSessionServer.h>

namespace rocks::net {
namespace {

constexpr uint64 ReadIntervalNs = 1'000'000'000;
// 들어오지 못한 봇이 줄지어 늘어도 이보다 자주 적지 않는다.
constexpr uint64 FailureReportNs = 10'000'000'000;
// 다시 붙으려는 봇이 이만큼 남아 있으면 적는다. 맵을 여는 보통의 시간보다 길다.
constexpr uint64 WaitingReportNs = 60'000'000'000;

// "ServerFull 3, TimedOut 1"처럼 쓴다. 오류: out의 것.
Result<void> DescribeFailures(const NetBotCrowdStatus& status, StringBuilderBase& out) noexcept {
    StringView separator;
    for (uint32 index = 0; index < NetCloseReasonCount; ++index) {
        if (status.reasons[index] != 0) {
            out.AppendFormat("{}{} {}", separator,
                             NetCloseReasonName(static_cast<NetCloseReason>(index)),
                             status.reasons[index]);
            separator = ", ";
        }
    }

    if (status.errors != 0) {
        out.AppendFormat("{}errors of this process {} (the last one was {})", separator,
                         status.errors, ErrorCodeName(status.lastError));
    }

    return out.Status();
}

} // namespace

NetAddress NetServerBots::JoinAddressOf(const NetAddress& local) noexcept {
    for (const uint8 byte : local.Bytes()) {
        if (byte != 0) {
            return local;
        }
    }

    // IPv6 주소를 정해 연 소켓은 IPv4를 받지 않는다. 주소를 정하지 않은 소켓은 둘 다 받는다.
    return local.Kind() == NetAddressKind::Ipv6 ? NetAddress::Ipv6Loopback(local.Port())
                                                : NetAddress::Ipv4Loopback(local.Port());
}

void NetServerBots::OpenWorld(NetSessionServer& session, const NetServerBotsDesc& desc) noexcept {
    if (!isRunning_ && (desc.count == 0 || hasTriedStart_)) {
        return;
    }

    const NetAddress local = session.Endpoint().LocalAddress();
    if (!local.IsIp()) {
        Log::Warning(LogNetGame, "net.bots.count needs a server on a network socket; this one has "
                                 "another kind, so no bots join it");
        hasTriedStart_ = true;
        return;
    }

    NetBotTarget target;
    target.address = JoinAddressOf(local);
    target.publicKey = session.Endpoint().PublicKey();
    target.schemaHash = session.SchemaHash();
    target.contentHash = session.ContentHash();
    if (isRunning_) {
        crowd_.Retarget(target);
        return;
    }

    hasTriedStart_ = true;
    count_ = desc.count;
    Start(session, target, desc);
}

void NetServerBots::Start(NetSessionServer& session, const NetBotTarget& target,
                          const NetServerBotsDesc& desc) noexcept {
    NetBotCrowdDesc crowd;
    crowd.count = count_;
    crowd.tickRate = desc.tickRate;
    // 명단은 게임 스레드가 넘긴다.
    crowd.levels = NetBotLevels::Persistent;
    // 게임 스레드는 맵을 여는 동안 접속에 답하지 않는다.
    crowd.keepsTrying = true;
    auto started = crowd.namePrefix.TryAssign("Bot ");
    if (started) {
        started = crowd.buildId.TryAssign(desc.buildId);
    }

    if (started) {
        started = crowd_.TryStart(Move(crowd), target);
    }

    if (!started) {
        Log::Error(LogNetGame, "The server runs without its {Count} bots: {Error}", count_,
                   ErrorCodeName(started.Error()));
        return;
    }

    isRunning_ = true;
    status_ = crowd_.Status();
    Log::Info(LogNetGame,
              "{Count} bots join this server from its own process on {Threads} threads. Their work "
              "counts as work of the server",
              count_, crowd_.ThreadCount());
    if (const uint32 most = session.Limits().maxPlayers; count_ > most) {
        Log::Warning(LogNetGame,
                     "Only {Most} players fit into this server (net.session.max_players), which is "
                     "fewer than its {Count} bots",
                     most, count_);
    }
}

void NetServerBots::FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept {
    crowd_.FollowLevels(Move(roster));
}

void NetServerBots::Update(uint64 nowNs) noexcept {
    if (!isRunning_ || nowNs - readNs_ < ReadIntervalNs) {
        return;
    }

    readNs_ = nowNs;
    status_ = crowd_.Status();
    if (!hasToldAllPlay_ && status_.playing == count_) {
        hasToldAllPlay_ = true;
        Log::Info(LogNetGame, "All {Count} bots of this server play", count_);
    }

    if (status_.failed > toldFailures_ &&
        (toldFailures_ == 0 || nowNs - toldNs_ >= FailureReportNs)) {
        ReportFailures(nowNs);
    }

    ReportWaiting(nowNs);
}

void NetServerBots::ReportWaiting(uint64 nowNs) noexcept {
    const uint32 outside = status_.waiting + status_.joining;
    if (outside == 0 || waitingSinceNs_ == 0) {
        waitingSinceNs_ = nowNs;
        toldRetries_ = status_.retries;
        return;
    }

    if (nowNs - waitingSinceNs_ < WaitingReportNs || status_.retries == toldRetries_) {
        return;
    }

    waitingSinceNs_ = nowNs;
    Log::Warning(
        LogNetGame,
        "{Outside} of the {Count} bots of this server are not in the game and keep trying. "
        "The server refused or did not answer them {Retries} times in the last {Seconds} "
        "seconds",
        outside, count_, status_.retries - toldRetries_, WaitingReportNs / 1'000'000'000);
    toldRetries_ = status_.retries;
}

void NetServerBots::ReportFailures(uint64 nowNs) noexcept {
    StringBuilder<256> reasons(NetAllocator());
    (void)DescribeFailures(status_, reasons); // 잘린 글도 까닭을 보인다
    Log::Warning(LogNetGame,
                 "{Failed} of the {Count} bots of this server could not stay in it and do not come "
                 "back: {Reasons}",
                 status_.failed, count_, reasons.View());
    toldFailures_ = status_.failed;
    toldNs_ = nowNs;
}

void NetServerBots::Stop() noexcept {
    if (isRunning_) {
        crowd_.Stop();
        isRunning_ = false;
    }
}

} // namespace rocks::net

#endif
