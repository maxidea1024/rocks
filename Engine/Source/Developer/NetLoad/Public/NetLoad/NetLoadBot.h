#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <NetSession/NetSessionClient.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSimulation.h>

namespace rocks::net {

class NetBitWriter;
class NetServerLevels;

struct NetLoadBotDesc {
    // 셋 다 봇보다 오래 산다. 서버의 주소와 공개키, 해시는 세션에서 읽는다.
    NetMemoryNetwork* network = nullptr;
    class NetSessionServer* server = nullptr;
    // 봇마다 달라야 한다. 이름과 망의 난수를 정한다.
    uint32 number = 0;
    uint64 seed = 1;
    NetSimulationConditions conditions = {};
};

// 엔진 없이 접속해 받기만 하는 클라이언트다. 접속 절차, 복호, ACK는 실제와 같다. 받은 내용은
// 풀지 않고 해시에만 넣는다. 서버를 재는 동안 봇의 일이 CPU 캐시를 덜 밀어내게 하려는 것이다.
//
// 사용 예:
//   NetLoadBot bot;
//   REQUIRE(bot.TryJoin({.network = &network, .server = host.ServerSession(), .number = 1}));
//   // 서버의 frame마다
//   REQUIRE(bot.Step(tick));
class ROCKS_NETLOAD_API NetLoadBot final : private NetSessionClientHandler {
public:
    NetLoadBot() noexcept = default;
    ~NetLoadBot() noexcept = default;

    NetLoadBot(const NetLoadBot&) = delete;
    NetLoadBot& operator=(const NetLoadBot&) = delete;

    // 한 번 부른다. 오류는 NetSessionClient::TryConnect와 같다.
    Result<void> TryJoin(const NetLoadBotDesc& desc) noexcept;

    // 받고 보낸다. 오류: 소켓의 것, 접속이 끝났으면 Destroyed.
    Result<void> Step(NetTick tick) noexcept;

    // key의 레벨을 서버의 levels와 같은 내용으로 올렸다고 보고한다. 접속한 뒤에 부른다. 서버가 아직
    // 내보내지 않은 레벨이거나 보낼 자리가 없으면 거짓이다. 다음 tick에 다시 부른다.
    bool TryReportLevel(const NetServerLevels& levels, const Guid& key) noexcept;
    // 가장 뒤에 올렸다고 한 레벨을 내렸다고 보고한다. 보낼 자리가 없으면 거짓이다.
    bool TryReportUnload(const NetServerLevels& levels) noexcept;

    bool IsPlaying() const noexcept {
        return session_.State() == NetSessionClientState::Playing;
    }

    // 끝난 까닭이다. 끝나지 않았으면 None이다.
    NetCloseReason EndReason() const noexcept {
        return endReason_;
    }

    // 받은 상태와 메시지의 평문을 받은 순서대로 넣은 해시다. 같은 seed의 실행끼리 견준다.
    uint64 PlaintextHash() const noexcept {
        return hash_;
    }

    uint64 ReceivedBytes() const noexcept {
        return receivedBytes_;
    }

    // 망의 조건이 버린 것이다. 받는 것과 보내는 것을 더했다.
    uint64 DroppedDatagrams() noexcept;

private:
    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override;
    void OnSessionClosed(const NetSessionEnd& end) noexcept override;
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override;

    // 올린 레벨도 더 올릴 레벨도 없다고 알린다. 서버는 이것을 받아야 시작시킨다.
    void ReportLevels(uint32 worldNumber) noexcept;
    bool TrySendReport(const NetBitWriter& writer) noexcept;
    void Mix(uint64 value) noexcept;

    NetSessionClient session_;
    uint64 hash_ = 0xcbf2'9ce4'8422'2325;
    uint64 receivedBytes_ = 0;
    // 마지막으로 올린 레벨의 차례다. 1부터 센다.
    uint32 levelSerial_ = 0;
    NetCloseReason endReason_ = NetCloseReason::None;
    bool isClosed_ = false;
};

} // namespace rocks::net
