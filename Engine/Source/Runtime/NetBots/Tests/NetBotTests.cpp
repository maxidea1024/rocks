#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <NetBots/NetBot.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/Tests/NetReplicationTestSupport.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTestFixtures/NetSessionBed.h>
#include <NetTransport/NetTransportStats.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 봇 하나의 접속과 레벨 보고다(Docs/Design/GameNetworking 7.58절). 서버의 레벨 규칙은 진짜
// NetServerLevels가 판정한다. 어긋난 보고는 연결을 닫으므로, 끝까지 붙어 있는 것이 곧 맞게 보고한
// 것이다.
namespace rocks::net::test {
namespace net_bot_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;

struct LevelSpec {
    uint64 key = 0;
    uint32 members = 0;
    uint64 hash = 0x1234;
    bool isPersistent = false;
};

struct Sender final : public NetMessageSender {
    explicit Sender(NetConnection& target) noexcept : connection(target) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options) noexcept override {
        return connection.TrySendMessage(message, options);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return connection.MessageRoom();
    }

    NetConnection& connection;
};

// 레벨의 규칙만 있는 서버다. 접속자마다 번호 하나로 NetServerLevels에 잇는다.
struct Game final : public NetSessionServerHandler {
    static constexpr usize MaxPlayers = 8;

    explicit Game(uint8 worldEpoch) noexcept : side(types, {.worldEpoch = worldEpoch}) {
    }

    uint32 LinkOf(NetSessionPlayer& player) noexcept {
        for (const Link& link : links) {
            if (link.player == player.Id()) {
                return link.connection;
            }
        }

        uint32 connection = 0;
        Connect(player, connection);
        return connection;
    }

    void Connect(NetSessionPlayer& player, uint32& connection) noexcept {
        for (Link& link : links) {
            if (link.player == 0) {
                link.player = player.Id();
                auto added = side.replication.AddConnection(player.Connection().NextPacketNumber());
                REQUIRE(added);
                link.connection = added.Value();
                connection = link.connection;
                return;
            }
        }

        REQUIRE(false);
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        (void)LinkOf(player);
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        leftReason = player.Connection().CloseReason();
        for (Link& link : links) {
            if (link.player == player.Id()) {
                side.replication.RemoveConnection(link.connection);
                link = {};
            }
        }
    }

    NetFrameOutcome OnMessage(NetSessionPlayer& player,
                              Span<const uint8> message) noexcept override {
        ++reports;
        const NetFrameOutcome outcome = Levels().ReadReport(LinkOf(player), message, &side.stats);
        if (outcome == NetFrameOutcome::Accepted && Levels().IsReady(LinkOf(player)) &&
            player.State() == NetPlayerState::Ready) {
            loadedAtReady = LoadedCount(player);
            CHECK(session->TryStartPlayer(player, false));
        }

        return outcome;
    }

    void OnMessageDelivered(NetSessionPlayer& player, uint32 sequence) noexcept override {
        side.replication.OnMessageDelivered(LinkOf(player), sequence);
    }

    void OnPacketFate(NetSessionPlayer& player, const NetPacketFate& fate) noexcept override {
        side.replication.OnPacketFate(LinkOf(player), fate);
    }

    bool WriteFrames(NetSessionPlayer&, NetPacketWriter& packet, uint32) noexcept override {
        if (stateFrames != 0) {
            NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
            bits.WriteBits(0x5A, 8);
            stateFrames -= packet.EndFrame() ? 1 : 0;
        }

        if (rpcFrames != 0) {
            NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Rpc);
            bits.WriteBits(0x3C, 8);
            rpcFrames -= packet.EndFrame() ? 1 : 0;
        }

        return sendsAllAtOnce && stateFrames != 0;
    }

    NetServerLevels& Levels() noexcept {
        return side.replication.Levels();
    }

    // 이 접속자가 올렸다고 해서 이쪽과 이어진 레벨의 수다.
    uint32 LoadedCount(NetSessionPlayer& player) noexcept {
        uint32 count = 0;
        for (uint64 key = 1; key <= 64; ++key) {
            const NetLevelLink link = Levels().LinkOf(LinkOf(player), Guid{0x4c56, key});
            count += link != NetLevelLink::None && link != NetLevelLink::Closing ? 1 : 0;
        }

        return count;
    }

    // 구성원은 모두 이미 없어진 것으로 한다. 번호와 명단은 그대로 간다.
    NetServerLevelId Open(const LevelSpec& spec) noexcept {
        NetServerLevelId level{};
        Open(spec, level);
        return level;
    }

    void Open(const LevelSpec& spec, NetServerLevelId& level) noexcept {
        StringBuilder<32> name(NetAllocator());
        REQUIRE(name.TryAppendFormat("Level \"{}\"", spec.key));
        auto added = Levels().TryAdd({.key = Guid{0x4c56, spec.key},
                                      .name = name.View(),
                                      .memberCount = spec.members,
                                      .rosterHash = spec.hash,
                                      .persistent = spec.isPersistent});
        REQUIRE(added);
        for (uint32 member = 0; member < spec.members; ++member) {
            Levels().SkipMember(added.Value(), member, NetMemberEnd::Destroyed);
        }

        REQUIRE(Levels().Publish(added.Value()));
        level = added.Value();
    }

    void Speak() noexcept {
        side.Pass();
        session->ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            if (player.State() == NetPlayerState::Ready ||
                player.State() == NetPlayerState::Playing) {
                Sender sender(player.Connection());
                Levels().SendMessages(LinkOf(player), sender, &side.stats);
                mismatches += Levels().MismatchOf(LinkOf(player)) != nullptr ? 1 : 0;
            }
        });
    }

    struct Link {
        uint32 player = 0;
        uint32 connection = 0;
    };

    ReplicationTypes types;
    ServerSide side;
    NetSessionServer* session = nullptr;
    Link links[MaxPlayers];
    uint32 left = 0;
    uint32 reports = 0;
    uint32 mismatches = 0;
    uint32 loadedAtReady = 0;
    uint32 stateFrames = 0;
    uint32 rpcFrames = 0;
    bool sendsAllAtOnce = false; // 남은 상태를 한 tick에 여러 패킷으로 보낸다
    NetCloseReason leftReason = NetCloseReason::None;
};

struct Table {
    explicit Table(uint32 worlds = 1) noexcept : game(static_cast<uint8>(worlds)) {
        NetSessionBedDesc desc;
        desc.server.auth = &auth;
        desc.server.worldName = "Arena";
        desc.server.contentHash.bytes[0] = 1; // 0이면 서버가 모두 거절한다
        REQUIRE(bed.TryInitialize(Move(desc), game));
        game.session = &bed.Server();
        while (bed.Server().WorldNumber() < worlds) {
            REQUIRE(bed.Server().TrySetWorld("Arena", {}));
        }
    }

    NetSessionClientDesc Session() noexcept {
        NetSessionClientDesc session;
        session.endpoint.socket.memoryNetwork = &bed.Network();
        session.endpoint.stats.role = NetStatRole::Client;
        session.address = bed.Server().Endpoint().LocalAddress();
        session.serverPublicKey = bed.Server().Endpoint().PublicKey();
        session.request.contentHash.bytes[0] = 1;
        session.request.playerName = "Bot";
        session.request.platform = NetLocalPlatform();
        return session;
    }

    void Step(NetBot& bot) noexcept {
        game.Speak();
        lastStep = bot.Step(bed.Tick()) ? ErrorCode::None : ErrorCode::Destroyed;
        bed.Step();
    }

    void Run(NetBot& bot, uint32 ticks) noexcept {
        for (uint32 tick = 0; tick < ticks; ++tick) {
            Step(bot);
        }
    }

    template <class Done>
    bool RunUntil(NetBot& bot, Done&& done, uint32 ticks = 3 * TicksPerSecond) noexcept {
        for (uint32 tick = 0; tick < ticks && !done(); ++tick) {
            Step(bot);
        }

        return done();
    }

    // 서버가 지금 내보낸 것의 명단이다.
    SharedPtr<const NetLevelRoster> Roster(bool isComplete = true) noexcept {
        SharedPtr<const NetLevelRoster> roster;
        List(isComplete, roster);
        return roster;
    }

    void List(bool isComplete, SharedPtr<const NetLevelRoster>& out) noexcept {
        auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
        REQUIRE(made);
        NetLevelRoster& roster = *made.Value();
        REQUIRE(game.Levels().TryListPublished(roster.levels));
        roster.worldNumber = bed.Server().WorldNumber();
        roster.sequence = ++sequence;
        roster.isComplete = isComplete;
        out = made.Value();
    }

    uint32 ServerLoaded() noexcept {
        uint32 count = 0;
        bed.Server().ForEachPlayer(
            [&](NetSessionPlayer& player) noexcept { count += game.LoadedCount(player); });
        return count;
    }

    NetAuthNone auth;
    Game game;
    uint32 sequence = 0;
    ErrorCode lastStep = ErrorCode::None;
    NetSessionBed bed; // 위의 것들보다 먼저 없어진다
};

} // namespace

// 명단을 쓰지 않는 봇은 접속하자마자 하나도 없다고 하고 시작한다.
TEST(NetBot_JoinsWithoutLevels) {
    Table table;
    table.game.Open({.key = 1, .members = 2, .isPersistent = true});
    NetBot bot;
    CHECK(bot.State() == NetSessionClientState::Idle && bot.Connection() == nullptr);
    CHECK(bot.DroppedDatagrams() == 0);
    REQUIRE(bot.TryJoin(table.Session(), {}));
    bot.FollowLevels(table.Roster());
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
    table.Run(bot, TicksPerSecond);
    CHECK(bot.LoadedLevels() == 0 && table.ServerLoaded() == 0);
    CHECK(bot.EndReason() == NetCloseReason::None && bot.Connection() != nullptr);

    bot.Leave();
    REQUIRE(table.RunUntil(
        bot, [&]() noexcept { return bot.State() == NetSessionClientState::Closed; }));
    CHECK(bot.EndReason() == NetCloseReason::Quit);
    CHECK(bot.Step(table.bed.Tick()).Error() == ErrorCode::Destroyed);
    CHECK(table.game.left == 1 && table.game.leftReason == NetCloseReason::Quit);
}

// 거절당한 봇은 까닭을 남기고 닫힌다.
TEST(NetBot_KeepsWhyItWasRefused) {
    Table table;
    NetSessionClientDesc session = table.Session();
    session.request.contentHash.bytes[0] = 2;
    NetBot bot;
    REQUIRE(bot.TryJoin(Move(session), {}));
    REQUIRE(table.RunUntil(
        bot, [&]() noexcept { return bot.State() == NetSessionClientState::Closed; }));
    CHECK(!bot.IsPlaying() && bot.EndReason() == NetCloseReason::ContentMismatch);
    CHECK(bot.Step(table.bed.Tick()).Error() == ErrorCode::Destroyed);
}

// 명단을 기다렸다가 고른 것을 모두 보고하고, 그 뒤에 시작한다.
TEST(NetBot_ReportsTheRosterBeforeItStarts) {
    for (const NetBotLevels levels : {NetBotLevels::Persistent, NetBotLevels::All}) {
        Table table(3); // 월드 번호가 1이 아니어도 된다
        table.game.Open({.key = 1, .members = 3, .hash = 0xAAAA, .isPersistent = true});
        for (uint64 key = 2; key <= 40; ++key) {
            table.game.Open({.key = key, .members = static_cast<uint32>(key % 3)});
        }

        NetBot bot;
        REQUIRE(bot.TryJoin(table.Session(), {.levels = levels}));
        table.Run(bot, TicksPerSecond);
        // 명단이 오지 않았거나 온전하지 않거나 다른 월드의 것이면 시작하지 않는다.
        CHECK(bot.State() == NetSessionClientState::Loading && table.game.reports == 0);
        bot.FollowLevels(table.Roster(false));
        bot.FollowLevels({});
        table.Run(bot, 10);
        CHECK(bot.State() == NetSessionClientState::Loading && table.game.reports == 0);
        auto old = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
        REQUIRE(old);
        old.Value()->isComplete = true;
        old.Value()->worldNumber = 2;
        bot.FollowLevels(old.Value());
        table.Run(bot, 10);
        CHECK(bot.State() == NetSessionClientState::Loading && table.game.reports == 0);

        bot.FollowLevels(table.Roster());
        REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
        const uint32 wanted = levels == NetBotLevels::All ? 40 : 1;
        CHECK(bot.LoadedLevels() == wanted && bot.SkippedLevels() == 40 - wanted);
        // 시작하는 때에 서버가 이미 모두 알았다.
        CHECK(table.game.loadedAtReady == wanted);
        CHECK(table.ServerLoaded() == wanted && table.game.mismatches == 0);
        table.Run(bot, TicksPerSecond);
        CHECK(bot.EndReason() == NetCloseReason::None);
    }
}

// 서버가 레벨을 더하고 빼고 다른 내용으로 바꾸면 새 명단대로 따라간다.
TEST(NetBot_FollowsChangingLevels) {
    Table table;
    table.game.Open({.key = 1, .members = 1, .isPersistent = true});
    NetServerLevelId second = table.game.Open({.key = 2, .members = 2});
    table.game.Open({.key = 3, .members = 1});
    NetBot bot;
    REQUIRE(bot.TryJoin(table.Session(), {.levels = NetBotLevels::All}));
    bot.FollowLevels(table.Roster());
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
    CHECK(bot.LoadedLevels() == 3);
    const uint32 reports = table.game.reports;

    // 같은 명단을 다시 받으면 아무것도 보내지 않는다.
    bot.FollowLevels(table.Roster());
    table.Run(bot, 10);
    CHECK(table.game.reports == reports);

    // 둘째는 다른 내용이고 셋째는 그대로이고 넷째가 새로 생겼다.
    table.game.Levels().Remove(second);
    table.Run(bot, 5);
    table.game.Open({.key = 2, .members = 5, .hash = 0xBEEF});
    const NetServerLevelId fourth = table.game.Open({.key = 4, .members = 1});
    bot.FollowLevels(table.Roster());
    table.Run(bot, TicksPerSecond);
    CHECK(bot.LoadedLevels() == 4 && table.ServerLoaded() == 4);
    CHECK(table.game.mismatches == 0 && bot.EndReason() == NetCloseReason::None);

    // 없어진 것은 내린다.
    table.game.Levels().Remove(fourth);
    bot.FollowLevels(table.Roster());
    table.Run(bot, TicksPerSecond);
    CHECK(bot.LoadedLevels() == 3 && table.ServerLoaded() == 3);
    CHECK(table.game.side.replication.IsSettled(1));
}

// 서버가 같은 내용으로 다시 올리면 내렸다 다시 올리라고 한다. 답하지 않으면 그 레벨이 끊긴 채로
// 남는다.
TEST(NetBot_AnswersReloads) {
    Table table;
    table.game.Open({.key = 1, .members = 1, .isPersistent = true});
    NetServerLevelId second = table.game.Open({.key = 2, .members = 2});
    NetBot bot;
    REQUIRE(bot.TryJoin(table.Session(), {.levels = NetBotLevels::All}));
    bot.FollowLevels(table.Roster());
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
    table.Run(bot, 10);
    CHECK(table.game.Levels().LinkOf(1, Guid{0x4c56, 2}) == NetLevelLink::Open);

    for (uint32 round = 0; round < 3; ++round) {
        table.game.Levels().Remove(second);
        second = table.game.Open({.key = 2, .members = 2});
        // 명단의 내용은 앞의 것과 같다. 겹쳐 와도 한 번만 내린다.
        const uint32 reports = table.game.reports;
        if (round == 1) {
            bot.FollowLevels(table.Roster());
        }

        table.Run(bot, TicksPerSecond);
        CHECK(table.game.reports == reports + 2);
        CHECK(table.game.Levels().LinkOf(1, Guid{0x4c56, 2}) == NetLevelLink::Open);
        CHECK(bot.LoadedLevels() == 2 && bot.EndReason() == NetCloseReason::None);
    }

    // 다시 올리라는 말이 가는 동안 명단에서 없어졌다. 내리기만 한다.
    table.game.Levels().Remove(second);
    second = table.game.Open({.key = 2, .members = 2});
    table.game.Speak();
    table.game.Levels().Remove(second);
    bot.FollowLevels(table.Roster());
    table.Run(bot, TicksPerSecond);
    CHECK(bot.LoadedLevels() == 1 && table.ServerLoaded() == 1);
    CHECK(bot.EndReason() == NetCloseReason::None);
}

// 명단이 서버의 것과 다르면 진짜 클라이언트처럼 드러난다.
TEST(NetBot_WrongRostersAreMismatches) {
    Table table;
    table.game.Open({.key = 1, .members = 1, .isPersistent = true});
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(made);
    REQUIRE(table.game.Levels().TryListPublished(made.Value()->levels));
    made.Value()->worldNumber = 1;
    made.Value()->isComplete = true;
    made.Value()->levels[0].rosterHash ^= 1;
    NetBot bot;
    REQUIRE(bot.TryJoin(table.Session(), {.levels = NetBotLevels::Persistent}));
    bot.FollowLevels(made.Value());
    CHECK(table.RunUntil(bot, [&]() noexcept { return table.game.mismatches != 0; }));
}

// 접속자 하나가 올릴 수 있는 수에서 멈추고, 못 올린 수를 남긴다.
TEST(NetBot_StopsAtTheLevelLimit) {
    Table table;
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(made);
    made.Value()->worldNumber = 1;
    made.Value()->isComplete = true;
    for (uint64 key = 1; key <= NetMaxLoadedLevels + 3; ++key) {
        NetLevelRosterItem item;
        item.key = Guid{0x4c56, key};
        REQUIRE(made.Value()->levels.TryPushBack(Move(item)));
    }

    NetBot bot;
    REQUIRE(bot.TryJoin(table.Session(), {.levels = NetBotLevels::All}));
    bot.FollowLevels(made.Value());
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.LoadedLevels() != 0; }));
    CHECK(bot.SkippedLevels() == 3);
}

// 이미 올린 레벨의 명단이 달라지면 서버가 다시 올리라고 하기 앞에 스스로 내렸다 올린다.
TEST(NetBot_ReloadsWhatTheRosterChanged) {
    for (const bool isHash : {true, false}) {
        Table table;
        table.game.Open({.key = 1, .members = 1, .isPersistent = true});
        NetBot bot;
        REQUIRE(bot.TryJoin(table.Session(), {.levels = NetBotLevels::Persistent}));
        bot.FollowLevels(table.Roster());
        REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
        table.Run(bot, 10);
        CHECK(table.game.mismatches == 0);

        // 서버의 것은 그대로다. 봇이 새 명단대로 다시 올렸다고 해야 서버가 다르다고 안다.
        auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
        REQUIRE(made);
        REQUIRE(table.game.Levels().TryListPublished(made.Value()->levels));
        made.Value()->worldNumber = 1;
        made.Value()->isComplete = true;
        made.Value()->levels[0].rosterHash += isHash ? 1 : 0;
        made.Value()->levels[0].memberCount += isHash ? 0 : 1;
        bot.FollowLevels(made.Value());
        CHECK(table.RunUntil(bot, [&]() noexcept { return table.game.mismatches != 0; }));
        // 어긋난 보고로 닫힌 것은 아니다.
        CHECK(bot.EndReason() == NetCloseReason::None && bot.LoadedLevels() == 1);
    }
}

// 신뢰 메시지의 대기열이 넘치면 연결이 닫힌다. 자리만큼 보내고 다음 tick에 잇는다. 수를 하나씩
// 바꿔, 레벨과 끝을 알리는 것이 모두 한 번은 자리가 없을 때에 걸리게 한다.
TEST(NetBot_WaitsForRoomToReport) {
    for (uint32 count = 8; count <= 48; ++count) {
        Table table;
        for (uint64 key = 1; key <= count; ++key) {
            table.game.Open({.key = key, .members = 1});
        }

        NetSessionClientDesc session = table.Session();
        session.endpoint.connection.reliable.maxMessageBytes = 1024;
        session.endpoint.connection.reliable.maxQueuedBytes = 4096;
        NetBot bot;
        REQUIRE(bot.TryJoin(Move(session), {.levels = NetBotLevels::All}));
        bot.FollowLevels(table.Roster());
        REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
        CHECK(table.game.loadedAtReady == count && bot.LoadedLevels() == count);

        // 서버의 레벨은 그대로 있다. 빠진 보고가 있으면 그것이 이어진 채로 남는다.
        auto empty = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
        REQUIRE(empty);
        empty.Value()->worldNumber = 1;
        empty.Value()->isComplete = true;
        bot.FollowLevels(empty.Value());
        table.Run(bot, TicksPerSecond);
        CHECK(bot.LoadedLevels() == 0 && table.ServerLoaded() == 0);
        CHECK(table.game.side.replication.IsSettled(1));
        CHECK(bot.EndReason() == NetCloseReason::None && table.game.mismatches == 0);
    }
}

// 장면이 스스로 정하는 길이다. 되풀이한 보고는 보내지 않는다.
TEST(NetBot_ScenesReportTheirOwnLevels) {
    Table table;
    table.game.Open({.key = 1, .members = 1});
    const SharedPtr<const NetLevelRoster> roster = table.Roster();
    const NetLevelRosterItem& level = roster->levels[0];
    NetBot bot;
    CHECK(!bot.TryReportLoaded(level) && !bot.TryReportUnloaded(level.key));
    REQUIRE(bot.TryJoin(table.Session(), {}));
    CHECK(!bot.TryReportLoaded(level)); // 아직 받아들여지지 않았다
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(!bot.TryReportUnloaded(level.key));
        CHECK(bot.TryReportLoaded(level) && !bot.TryReportLoaded(level));
        table.Run(bot, 20);
        CHECK(table.ServerLoaded() == 1);
        CHECK(bot.TryReportUnloaded(level.key));
        table.Run(bot, 20);
        CHECK(table.ServerLoaded() == 0);
    }

    CHECK(bot.EndReason() == NetCloseReason::None);
}

// 받은 것을 센다. 상태의 간격은 받은 Step 사이의 시간이다.
TEST(NetBot_CountsWhatItReceives) {
    Table table;
    NetBot bot;
    REQUIRE(bot.TryJoin(table.Session(), {}));
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
    CHECK(bot.Received().stateFrames == 0 && bot.Received().rpcFrames == 0);
    const uint64 hash = bot.PlaintextHash();
    const uint64 bytes = bot.Received().bytes;
    table.game.stateFrames = 5;
    table.Run(bot, TicksPerSecond);
    CHECK(bot.Received().stateFrames == 5 && bot.PlaintextHash() != hash);
    CHECK(bot.Received().bytes == bytes + 5);
    CHECK(bot.Received().stateGapMs.Count() == 4);
    CHECK(bot.Received().stateGapMs.maximum < 40.0);

    // 한 tick에 온 여러 패킷은 간격 하나다.
    table.game.sendsAllAtOnce = true;
    table.game.stateFrames = 4;
    table.Run(bot, TicksPerSecond);
    CHECK(bot.Received().stateFrames == 9 && bot.Received().stateGapMs.Count() == 5);

    table.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        const uint8 rpc[] = {NetRpcMessageKind, 1, 2, 3};
        CHECK(player.Connection().TrySendMessage(Span<const uint8>(rpc)));
    });
    table.Run(bot, 10);
    CHECK(bot.Received().rpcFrames == 1);
    table.game.rpcFrames = 2;
    table.Run(bot, 10);
    CHECK(bot.Received().rpcFrames == 3);
}

// 켜지 않으면 보내지 않는다. NetLoad의 장면은 켜지 않아 기준 해시가 그대로다.
TEST(NetBot_ProbesOnlyWhenAsked) {
    for (const uint32 probeMs : {0u, 50u}) {
        Table table;
        NetBot bot;
        REQUIRE(bot.TryJoin(table.Session(), {.probeMs = probeMs}));
        REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }));
        table.Run(bot, 2 * TicksPerSecond);
        const uint64 probes = bot.Received().probes;
        // 50 ms는 60 Hz의 세 tick이다.
        CHECK(probeMs == 0 ? probes == 0 : probes >= 35 && probes <= 41);
        CHECK(bot.Received().lostProbes == 0);
        CHECK(!bot.Connection()->Stats().Total(StatPacketLost));
    }
}

// 조건은 봇의 소켓에만 걸리고, 잃어도 보고는 차례대로 닿는다.
TEST(NetBot_SurvivesLoss) {
#if ROCKS_WITH_NET_SIMULATION
    Table table;
    table.game.Open({.key = 1, .members = 1, .isPersistent = true});
    for (uint64 key = 2; key <= 30; ++key) {
        table.game.Open({.key = key, .members = 1});
    }

    NetBot bot;
    NetBotDesc desc{.seed = rocks::test::CurrentSeed(), .levels = NetBotLevels::All};
    desc.conditions.lossPercent = 15.0F;
    desc.conditions.delayMs = 30.0F;
    desc.conditions.jitterMs = 20.0F;
    REQUIRE(bot.TryJoin(table.Session(), desc));
    bot.FollowLevels(table.Roster());
    REQUIRE(table.RunUntil(bot, [&]() noexcept { return bot.IsPlaying(); }, 20 * TicksPerSecond));
    CHECK(table.game.loadedAtReady == 30 && bot.DroppedDatagrams() != 0);
    CHECK(table.game.mismatches == 0);
#endif
}

// 할당이 어디에서 실패해도 같은 레벨을 두 번 올렸다고 하지 않고, 메모리가 돌아오면 마저 한다.
TEST(NetBot_LevelReportsSurviveAllocationFailure) {
    bool isDone = false;
    for (uint64 attempt = 1; attempt < 200 && !isDone; ++attempt) {
        Table table;
        table.game.Open({.key = 1, .members = 1, .isPersistent = true});
        for (uint64 key = 2; key <= 12; ++key) {
            table.game.Open({.key = key, .members = 1});
        }

        rocks::test::NFailAllocator allocator(NetAllocator());
        const SharedPtr<const NetLevelRoster> roster = table.Roster();
        auto bot = UniquePtr<NetBot>();
        {
            const ScopedNetAllocatorOverride scope(allocator);
            auto made = UniquePtr<NetBot>::TryMake(NetAllocator());
            REQUIRE(made);
            bot = Move(made.Value());
            REQUIRE(bot->TryJoin(table.Session(), {.levels = NetBotLevels::All}));
        }

        table.Run(*bot, TicksPerSecond);
        REQUIRE(bot->State() == NetSessionClientState::Loading);
        bot->FollowLevels(roster);
        // 봇의 배열은 모두 이 allocator로 돈다.
        allocator.FailOnAttempt(attempt);
        table.Run(*bot, 3);
        isDone = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        // 멈춰 있지 않는다. 다 했거나, 메모리가 없어 닫혔다.
        CHECK(table.RunUntil(*bot, [&]() noexcept {
            return bot->IsPlaying() || bot->State() == NetSessionClientState::Closed;
        }));
        if (bot->IsPlaying()) {
            CHECK(table.game.loadedAtReady == 12 && bot->LoadedLevels() == 12);
        }

        // 보고가 어긋나 닫힌 것은 아니다.
        CHECK(bot->EndReason() != NetCloseReason::ProtocolViolation);
        CHECK(table.game.leftReason != NetCloseReason::ProtocolViolation);
        CHECK(table.game.mismatches == 0);
        bot.Reset();
    }

    CHECK(isDone);
}

} // namespace net_bot_tests_file
} // namespace rocks::net::test
