#pragma once

#include "NetGameTestSupport.h"
#include "NetWorldReceiverTestSupport.h"

#include <Gameplay/Private/ReceivedPlayTestAccess.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>

// 서버 World 하나와 거기에 접속하는 엔진을 잇는 시험 도구다(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test::net_game {

// SessionWorld가 읽지 않고 받기만 하는 메시지의 종류다.
inline constexpr uint8 FillerMessageKind = NetLastReplicationMessageKind;

class SessionSender final : public NetMessageSender {
public:
    explicit SessionSender(NetConnection& connection) noexcept : connection_(connection) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options) noexcept override {
        return connection_.TrySendMessage(message, options);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return connection_.MessageRoom();
    }

private:
    NetConnection& connection_;
};

// 서버 World 하나를 상대 서버의 세션에 잇는다. 접속자는 한 번에 하나다.
struct SessionWorld final : public NetSessionServerHandler {
    // Serve한 뒤, 접속하기 전에 부른다.
    void Open(PeerServer& target) noexcept {
        peer = &target;
        server.desc.worldEpoch = static_cast<uint8>(target.session.WorldNumber());
        REQUIRE(server.Open());
        target.state = this;
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        auto added = server.replication->AddConnection(player.Connection().NextPacketNumber());
        REQUIRE(added);
        link = added.Value();
        playerId = player.Id();
    }

    void OnPlayerLeft(NetSessionPlayer&) noexcept override {
        if (link != 0) {
            server.replication->RemoveConnection(link);
            link = 0;
        }
    }

    bool WriteFrames(NetSessionPlayer&, NetPacketWriter& packet, uint32 worker) noexcept override {
        return link != 0 && server.replication->WriteStateAs(worker, link, packet);
    }

    void OnFramesWritten() noexcept override {
        if (server.replication) {
            server.replication->FinishWrites();
        }
    }

    NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8> message) noexcept override {
        if (message[0] == FillerMessageKind) {
            return holdsMessages ? NetFrameOutcome::Retry : NetFrameOutcome::Accepted;
        }

        if (message[0] == NetLevelReportMessageKind) {
            return link != 0 ? server.Server().Levels().ReadReport(link, message, nullptr)
                             : NetFrameOutcome::Accepted;
        }

        NetStateRequest request;
        if (!ReadStateRequest(message, request) ||
            request.worldEpoch != (server.desc.worldEpoch & NetWorldEpochMask)) {
            return NetFrameOutcome::Rejected;
        }

        ++requests;
        requested = request.object;
        if (link != 0) {
            server.Server().Resend(link, request.object);
        }

        return NetFrameOutcome::Accepted;
    }

    void OnMessageDelivered(NetSessionPlayer&, uint32 sequence) noexcept override {
        if (link != 0) {
            server.Server().OnMessageDelivered(link, sequence);
        }
    }

    void OnPacketFate(NetSessionPlayer&, const NetPacketFate& fate) noexcept override {
        if (link != 0) {
            server.Server().OnPacketFate(link, fate);
        }
    }

    NetSessionPlayer* Player() noexcept {
        return link != 0 ? peer->session.FindPlayer(playerId) : nullptr;
    }

    // 서버 World의 frame 하나다.
    void Step() noexcept {
        server.Frame();
        server.Send();
        if (NetSessionPlayer* player = Player(); player != nullptr) {
            SessionSender sender(player->Connection());
            server.replication->SendMessages(link, sender);
        }
    }

    // 접속하는 것이 엔진이다.
    ServerWorld server{{}, false, {}, WorldTypes::Engine};
    PeerServer* peer = nullptr;
    uint32 link = 0;
    uint32 playerId = 0;
    // 다시 보내 달라는 요청의 수와 마지막 것이다.
    uint32 requests = 0;
    NetObjectId requested{};
    // FillerMessageKind를 받지 못한 것으로 한다. 클라이언트의 신뢰 흐름이 그 뒤로 막힌다.
    bool holdsMessages = false;
};

// 접속자가 받은 상태를 실제로 읽는 World다. 알린 설정과 다르게 쓴 레코드는 읽지 못한다.
struct PeerWorld final : public NetSessionClientHandler {
    // subsystems는 World가 끝날 때까지 있어야 한다.
    explicit PeerWorld(Span<const WorldSubsystemType> subsystems = {}) noexcept
        : client(true, subsystems, WorldTypes::Engine) {
    }

    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override {
        NetClientReplicationDesc desc;
        desc.recordGuards = (accepted.stateChecks & NetCheckRecordGuards) != 0;
        desc.checksum = (accepted.stateChecks & NetCheckStateSums) != 0;
        desc.worldEpoch = static_cast<uint8>(accepted.worldNumber);
        client.Open(desc);
    }

    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        return kind != NetFrameKind::State ? NetFrameOutcome::Accepted
                                           : Judge(client.receiver->ReadState(reader, nullptr));
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8> message) noexcept override {
        return Judge(client.receiver->ReadMessage(message, nullptr));
    }

    static NetFrameOutcome Judge(const Result<void>& read) noexcept {
        CHECK(read);
        return read ? NetFrameOutcome::Accepted : NetFrameOutcome::Rejected;
    }

    // 서버가 엔진이다.
    ClientWorld client;
};

// 서버 World와 그 서버에 접속하는 엔진이다. World의 메모리 함정이 엔진보다 오래 산다.
struct Joined {
    // 서버가 레코드에 표식을 싣는지와 합의 간격이다.
    explicit Joined(bool guards = false, uint32 checksumInterval = 0) noexcept
        : table(NetMode::Standalone) {
        world.server.desc.recordGuards = guards;
        world.server.desc.checksumInterval = checksumInterval;
        table.Serve("Arena", 30,
                    static_cast<uint8>((guards ? NetCheckRecordGuards : 0) |
                                       (checksumInterval != 0 ? NetCheckStateSums : 0)));
        world.Open(table.server);
    }

    void Step() noexcept {
        world.Step();
        table.Step();
    }

    template <class Done>
    bool RunUntil(Done&& done, uint32 maxFrames = 5 * Second) noexcept {
        for (uint32 frame = 0; frame < maxFrames && !done(); ++frame) {
            Step();
        }

        return done();
    }

    // 서버 World에는 Director가 없다. 그것이 하는 대로 GameState를 만들고 경기를 시작한 것으로
    // 한다. 접속한 World는 이것을 받아야 시작한다. begun이 거짓이면 아직 시작하지 않은 것이다.
    ObjectHandle SpawnGameState(bool begun = true) noexcept {
        World& there = *world.server.world;
        auto made = there.SpawnActorDeferred(ObjectTypeIdOf<GameState>(), {});
        CHECK(made);
        const ObjectHandle state = made ? made.Value() : ObjectHandle{};
        CHECK(there.With<GameState>(state, [begun](GameState& value) noexcept {
            rocks::detail::ReceivedPlayTestAccess::SetHasBegunPlay(value, begun);
        }));
        CHECK(there.FinishSpawning(state));
        return state;
    }

    // 접속해서 이쪽 World가 시작할 때까지 돈다. 그러려고 서버에 GameState가 하나 생긴다. plays가
    // 거짓이면 만들지 않고, World가 시작하기를 기다리지도 않는다.
    void Join(bool plays = true) noexcept {
        if (plays) {
            (void)SpawnGameState();
        }

        REQUIRE(table.Start());
        REQUIRE(table.Host().TryConnect(table.connect));
        REQUIRE(RunUntil([&]() noexcept {
            return table.Host().State() == NetHostState::Playing && world.link != 0 &&
                   (!plays || table.Current()->State() == WorldState::Playing);
        }));
    }

    // 지금까지 바뀐 것이 모두 도착할 때까지 돈다.
    bool Settle(uint32 maxFrames = 5 * Second) noexcept {
        Step();
        return RunUntil(
            [&]() noexcept {
                return world.link != 0 && world.server.Server().IsSettled(world.link);
            },
            maxFrames);
    }

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        const NetClientReplication* replication = table.Host().ClientReplication();
        return replication != nullptr ? replication->Find(world.server.Find(actor))
                                      : ObjectHandle{};
    }

    // 메뉴로 돌아왔다.
    bool RunUntilOffline() noexcept {
        return RunUntil([&]() noexcept { return table.Host().State() == NetHostState::Offline; });
    }

    SessionWorld world;
    Table table;
};

} // namespace rocks::net::test::net_game
