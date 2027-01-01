#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NetBase/NetHistogram.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetSession/NetSessionClient.h>
#include <NetSocket/NetSimulation.h>

namespace rocks::net {

// 봇이 올렸다고 보고할 레벨이다.
enum class NetBotLevels : uint8 {
    None,       // 접속하자마자 하나도 없다고 보고한다
    Persistent, // 월드의 주 레벨만이다. 스트리밍 월드에서는 실제보다 적게 받는다
    All,        // 명단에 있는 것 모두다. 실제보다 많이 받는다
};

// 봇이 보내는 패킷에 게임의 것을 싣는 쪽이다. 봇은 게임의 타입을 모르므로 이것이 없으면 RPC를
// 부르지 않는다. 부하 장면이 쓴다. 봇의 스레드에서 부른다.
class NetBotFeed {
public:
    // 참이면 이 패킷에 다 들어가지 않았다.
    virtual bool WriteFrames(NetPacketWriter& packet) noexcept = 0;
    // 보낸 패킷의 결말이다. 이것이 싣지 않은 항목도 든다.
    virtual void OnPacketFate(const NetPacketFate& fate) noexcept = 0;

protected:
    ~NetBotFeed() = default;
};

struct NetBotDesc {
    // 망의 조건을 쓰는 난수의 씨다. 봇마다 달라야 한다.
    uint64 seed = 1;
    // 이 봇의 소켓에 건다. 시뮬레이터가 없는 구성(ROCKS_WITH_NET_SIMULATION)에서 조건을 주면
    // TryJoin이 Unsupported로 실패한다.
    NetSimulationConditions conditions = {};
    // None이 아니면 자기 월드의 명단(FollowLevels)이 온전해질 때까지 기다렸다가 시작한다.
    NetBotLevels levels = NetBotLevels::None;
    // 시작한 뒤 이 간격마다 ACK를 부르는 작은 것을 보낸다. 0이면 보내지 않는다. 봇은 입력을 보내지
    // 않으므로, 이것이 없으면 상태를 받는 동안 보내는 것이 ACK뿐이라 왕복 시간과 손실을 잴 수 없다.
    uint32 probeMs = 0;
    // 봇보다 오래 산다. 없어도 된다.
    NetBotFeed* feed = nullptr;
};

// 봇이 접속한 뒤로 받은 것이다.
struct NetBotReceived {
    // 푼 frame과 메시지의 byte다. 패킷의 머리는 빠진다.
    uint64 bytes = 0;
    uint64 stateFrames = 0;
    // frame이나 메시지로 온 서버의 RPC 묶음이다.
    uint64 rpcFrames = 0;
    // 상태를 받은 Step과 그 앞에 받은 Step 사이의 시간(ms)이다. 봇이 도는 간격보다 잘게 재지
    // 못한다.
    NetHistogram stateGapMs;
    // 결말이 정해진 probe의 수와, 그 가운데 서버에 닿지 않은 수다.
    uint64 probes = 0;
    uint64 lostProbes = 0;
};

// 엔진과 콘텐츠 없이 서버에 붙어 받기만 하는 클라이언트다(Docs/Design/GameNetworking 7.58절, store
// 방식). 접속 절차, 복호, ACK, 신뢰 메시지, 레벨 보고는 실제와 같다. 상태와 RPC의 본문은 게임의
// 타입을 모르므로 풀지 않고 세기만 한다. feed가 없으면 입력과 RPC를 보내지 않는다.
//
// 사용 예:
//   NetSessionClientDesc session;
//   session.address = address;
//   session.serverPublicKey = status.publicKey;
//   session.request.schemaHash = status.schemaHash;
//   session.request.contentHash = status.contentHash;
//   session.request.playerName = "Bot 1";
//   session.request.platform = NetLocalPlatform();
//   NetBot bot;
//   if (auto joined = bot.TryJoin(Move(session), {.seed = 1}); !joined) { return joined; }
//   // tick마다. 접속이 끝나면 Destroyed로 실패하고 까닭은 EndReason에 있다.
//   auto stepped = bot.Step(tick);
//
// 한 스레드에서 쓴다.
class ROCKS_NETBOTS_API NetBot final : private NetSessionClientHandler {
public:
    NetBot() noexcept;
    ~NetBot() noexcept;

    NetBot(const NetBot&) = delete;
    NetBot& operator=(const NetBot&) = delete;

    // 접속을 시작한다. 한 번 부른다. 오류: conditions가 있는데 시뮬레이터가 없으면 Unsupported, 그
    // 밖은 NetSessionClient::TryConnect와 같다. 실패한 봇은 버린다.
    Result<void> TryJoin(NetSessionClientDesc session, const NetBotDesc& desc) noexcept;

    // 받고, 명단을 따라 보고하고, 보낸다. 오류: 소켓의 것, 접속이 끝났으면 Destroyed.
    Result<void> Step(NetTick tick) noexcept;

    // 서버가 새로 쓴 명단이다. 여러 봇이 한 명단을 함께 가리켜도 된다. 온전하지 않은 것은
    // 흘려버리고 앞의 것을 따른다. 자기 월드의 것이 아니면 자기 월드의 것이 올 때까지 아무것도
    // 보고하지 않는다. levels가 None이면 아무 일도 하지 않는다.
    //
    // 서버를 다시 띄우면 월드 번호가 처음부터 다시 가고, 첫 명단을 쓰기 전까지 옛 파일이 남는다.
    // 파일을 읽어 넘기는 쪽이 run을 서버가 답한 NetServerStatus::instance와 견주어 거른다.
    void FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept;

    // 장면이 봇의 레벨을 스스로 정할 때 쓴다(levels가 None인 봇). level을 올렸다고 보고한다. 접속한
    // 뒤에 부른다. 이미 올렸거나 보낼 자리가 없으면 거짓이다. 자리가 없었으면 다음 tick에 다시
    // 부른다.
    bool TryReportLoaded(const NetLevelRosterItem& level) noexcept;
    // 올렸다고 한 레벨을 내렸다고 보고한다. 올린 적이 없거나 보낼 자리가 없으면 거짓이다.
    bool TryReportUnloaded(const Guid& key) noexcept;

    // 서버에 알리고 나간다. 끝날 때까지 Step을 부른다.
    void Leave() noexcept {
        session_.Disconnect();
    }

    NetSessionClientState State() const noexcept {
        return session_.State();
    }

    bool IsPlaying() const noexcept {
        return session_.State() == NetSessionClientState::Playing;
    }

    // 서버는 받아들였고, 자기 월드의 온전한 명단을 기다린다.
    bool IsWaitingForLevels() const noexcept {
        return session_.State() == NetSessionClientState::Loading && levels_ != NetBotLevels::None;
    }

    // 끝난 까닭이다. 끝나지 않았으면 None이다.
    NetCloseReason EndReason() const noexcept {
        return endReason_;
    }

    // 서버와의 연결이다. 없으면 null이다. RTT와 손실을 읽는다.
    NetConnection* Connection() noexcept {
        return session_.Connection();
    }

    // 이 봇의 소켓의 주소다. 서버는 이것을 연결의 RemoteAddress로 본다.
    NetAddress LocalAddress() noexcept {
        return session_.Endpoint().LocalAddress();
    }

    const NetBotReceived& Received() const noexcept {
        return received_;
    }

    // 받은 상태와 메시지의 평문을 받은 순서대로 넣은 해시다. 같은 seed의 실행끼리 견준다.
    uint64 PlaintextHash() const noexcept {
        return hash_;
    }

    // 망의 조건이 버린 것이다. 받는 것과 보내는 것을 더했다.
    uint64 DroppedDatagrams() noexcept;

    // 지금 올렸다고 보고한 레벨의 수다.
    uint32 LoadedLevels() const noexcept {
        return static_cast<uint32>(loaded_.Count());
    }

    // 따르는 명단에 있지만 보고하지 않은 레벨의 수다. 고르지 않은 것과 상한(NetMaxLoadedLevels)을
    // 넘은 것이다.
    uint32 SkippedLevels() const noexcept {
        return skippedLevels_;
    }

private:
    // 올렸다고 한 레벨이다.
    struct Loaded {
        uint32 serial = 0;
        uint32 memberCount = 0;
        uint64 rosterHash = 0;
        // 새 명단에 그대로 있으면 그 명단을 따른 차례다.
        uint32 seen = 0;
        // 서버가 내렸다 다시 올리라고 했다.
        bool isReloadAsked = false;
    };

    // 명단을 따르려고 할 일이다. 앞에서부터 한다.
    struct Work {
        // 올릴 레벨의 명단 자리다. NoItem이면 key를 내린다.
        uint32 item = NoItem;
        Guid key{};
    };

    static constexpr uint32 NoItem = 0xFFFF'FFFF;

    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override;
    void OnSessionClosed(const NetSessionEnd& end) noexcept override;
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override;
    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                     uint32 worker) noexcept override;
    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override;

    void AdvanceLevels() noexcept;
    // 따르는 명단과 지금 올린 것의 차로 할 일을 만든다. 메모리가 모자라면 거짓이다.
    bool TryPlanLevels() noexcept;
    bool TrySend(const NetBitWriter& writer) noexcept;
    // 서버의 월드 번호다. 받아들여지기 전에는 부르지 않는다.
    uint32 WorldNumber() const noexcept {
        return session_.Accepted()->worldNumber;
    }

    void NoteState() noexcept;
    void Mix(uint64 value) noexcept;

    NetSessionClient session_;
    NetBotReceived received_;
    // 이번 Step이 시작한 때다. 한 Step에서 받은 것은 모두 이때 받은 것으로 본다.
    uint64 stepNs_ = 0;
    uint64 lastStateNs_ = 0;
    uint64 probeNs_ = 0;
    uint64 nextProbeNs_ = 0;
    NetBotFeed* feed_ = nullptr;
    uint64 hash_ = 0xcbf2'9ce4'8422'2325;

    NetBotLevels levels_ = NetBotLevels::None;
    SharedPtr<const NetLevelRoster> roster_;
    HashMap<Guid, Loaded> loaded_{NetAllocator()};
    Array<Work> work_{NetAllocator()};
    usize workDone_ = 0;
    uint32 levelSerial_ = 0;
    uint32 planCount_ = 0;
    uint32 skippedLevels_ = 0;
    // 할 일을 다시 만들어야 한다.
    bool isPlanStale_ = false;
    bool isReadySent_ = false;

    NetCloseReason endReason_ = NetCloseReason::None;
    bool isClosed_ = false;
};

} // namespace rocks::net
