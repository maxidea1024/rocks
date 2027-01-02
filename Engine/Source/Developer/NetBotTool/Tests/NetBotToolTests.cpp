#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Text/Json.h>
#include <NetBotTool/NetBotArguments.h>
#include <NetBotTool/NetBotReport.h>
#include <NetBotTool/NetBotRun.h>
#include <Core/Text/NumberText.h>
#include <NetTestFixtures/NetSessionBed.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// NetBot 프로그램의 명령줄, 서버에 묻고 붙기, 명단 파일 따르기, 보고다(Docs/Design/GameNetworking
// 7.58절). 봇의 스레드는 진짜이고 서버와 망의 시각은 시험이 넘긴다.
namespace rocks::net::test {
namespace net_bot_tool_tests_file {
namespace {

constexpr uint32 Forever = 3'600'000;
constexpr uint64 Second = 1'000'000'000;
constexpr StringView KeyText = "000102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F";

// 작업 폴더 아래의 시험 폴더다.
struct Scratch {
    Scratch() noexcept {
        REQUIRE(root.TryAppendFormat("rocks-netbot-{}", platform::MonotonicNanoseconds()));
        REQUIRE(path.TryAppendFormat("{}/file", root.View()));
    }

    ~Scratch() noexcept {
        (void)platform::DeleteDirectoryTree(files, root.View().Data(), root.ByteCount());
    }

    void Put(StringView text) noexcept {
        REQUIRE(WriteFileAtomically(
            files, NetAllocator(), path.View(),
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())));
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    StringBuilder<> root{NetAllocator()};
    StringBuilder<> path{NetAllocator()};
};

struct Host final : public NetSessionServerHandler {
    Result<void> ApproveJoin(NetSessionPlayer&, StringBuilderBase& reason) noexcept override {
        if (!isOpen) {
            (void)reason.TryAppend("The world is not open");
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return Result<void>::Success();
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        CHECK(player.Request().buildId == StringView("build 9"));
        CHECK(session->TryStartPlayer(player, false));
        ++joined;
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        quit += player.Connection().CloseReason() == NetCloseReason::Quit ? 1 : 0;
    }

    NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8>) noexcept override {
        ++reports;
        return NetFrameOutcome::Accepted;
    }

    void DescribeServer(NetServerStatus& status) noexcept override {
        status.protocolVersion += changesProtocol ? 1 : 0;
        status.publicKey.bytes[0] ^= changesKey ? 1 : 0;
        status.contentHash.bytes[0] ^= changesContent ? 2 : 0;
        status.tickRate = tickRate != 0xFFFF ? tickRate : status.tickRate;
        status.instance = instance != 0 ? instance : status.instance;
        ++answers;
    }

    NetSessionServer* session = nullptr;
    uint32 joined = 0;
    uint32 quit = 0;
    uint32 reports = 0;
    uint32 answers = 0;
    bool changesProtocol = false;
    bool changesKey = false;
    bool changesContent = false;
    bool isOpen = true;
    uint16 tickRate = 0xFFFF;
    uint64 instance = 0;
};

struct Arena {
    explicit Arena(NetAuthProvider* check = nullptr, uint8 content = 1) noexcept {
        NetSessionBedDesc desc;
        desc.server.auth = check != nullptr ? check : &auth;
        desc.server.worldName = "Arena";
        desc.server.serverName = "Bench";
        desc.server.buildId = "build 9";
        desc.server.contentHash.bytes[0] = content;
        desc.server.limits.maxPlayers = 64;
        desc.server.limits.joinTimeoutMs = Forever;
        desc.server.limits.authTimeoutMs = Forever;
        desc.server.endpoint.connection.timeoutMs = Forever;
        desc.server.endpoint.handshake.halfOpenMs = Forever;
        REQUIRE(bed.TryInitialize(Move(desc), host));
        host.session = &bed.Server();
    }

    // 봇의 시각은 진짜이므로 망의 시한에 걸리지 않게 길게 둔다.
    NetBotRunDesc Desc() noexcept {
        NetBotRunDesc desc;
        desc.addresses[0] = bed.Server().Endpoint().LocalAddress();
        desc.addressCount = 1;
        desc.crowd.count = 3;
        desc.crowd.joinRate = 1'000;
        desc.crowd.levels = NetBotLevels::None;
        desc.crowd.socket.memoryNetwork = &bed.Network();
        desc.crowd.connection.handshakeTimeoutMs = Forever;
        desc.crowd.connection.timeoutMs = Forever;
        desc.files = &scratch.files;
        return desc;
    }

    void Pin(NetBotRunDesc& desc) noexcept {
        const crypto::ChannelPublicKey key = bed.Server().Endpoint().PublicKey();
        desc.hasKey = true;
        for (usize index = 0; index < crypto::ChannelKeyBytes; ++index) {
            desc.key[index] = key.bytes[index];
        }
    }

    // 실행의 시각이다. 봇의 스레드처럼 진짜로 흐르고, 긴 시한은 시험이 건너뛴다.
    uint64 NowNs() const noexcept {
        return platform::MonotonicNanoseconds() + skippedNs;
    }

    void Step(NetBotRun& run) noexcept {
        run.Update(NowNs());
        bed.Step();
        platform::SleepFor(1);
    }

    template <class Done>
    bool RunUntil(NetBotRun& run, Done&& done) noexcept {
        for (uint32 tick = 0; tick < 30'000 && !done(); ++tick) {
            Step(run);
        }

        return done();
    }

    bool Finish(NetBotRun& run) noexcept {
        return RunUntil(run, [&]() noexcept { return run.Stage() == NetBotRunStage::Done; });
    }

    void PutRoster(uint64 run, uint32 world, uint32 sequence, bool isComplete,
                   uint32 count) noexcept {
        NetLevelRoster roster;
        roster.run = run;
        roster.worldNumber = world;
        roster.sequence = sequence;
        roster.isComplete = isComplete;
        for (uint64 key = 1; key <= count; ++key) {
            NetLevelRosterItem item;
            item.key = Guid{0x4c56, key};
            item.isPersistent = key == 1;
            REQUIRE(roster.levels.TryPushBack(Move(item)));
        }

        StringBuilder<> text(NetAllocator());
        REQUIRE(WriteNetLevelRoster(roster, text));
        scratch.Put(text.View());
    }

    uint64 skippedNs = 0;
    NetAuthNone auth;
    Host host;
    NetSessionBed bed;
    Scratch scratch;
};

ErrorCode ParseError(std::initializer_list<StringView> arguments, StringView expected) noexcept {
    StringView rejected;
    auto parsed =
        ParseNetBotArguments(Span<const StringView>(arguments.begin(), arguments.size()), rejected);
    CHECK(rejected == expected);
    return parsed ? ErrorCode::None : parsed.Error();
}

} // namespace

TEST(NetBotArguments_ReadsEveryArgument) {
    const StringView all[] = {"--count",
                              "200",
                              "game.example:7000",
                              "--threads",
                              "4",
                              "--join-rate",
                              "30",
                              "--duration",
                              "90",
                              "--seed",
                              "77",
                              "--name",
                              "Load ",
                              "--key",
                              KeyText,
                              "--token-file",
                              "tokens.txt",
                              "--levels-file",
                              "levels.json",
                              "--level-set",
                              "all",
                              "--report",
                              "out.json",
                              "--exit-on-input-end",
                              "--instance",
                              "00000000000000Ff"};
    StringView rejected;
    auto parsed = ParseNetBotArguments(Span<const StringView>(all), rejected);
    REQUIRE(parsed);
    const NetBotArguments& read = parsed.Value();
    CHECK(rejected.IsEmpty() && read.host == StringView("game.example:7000"));
    CHECK(read.count == 200 && read.threads == 4 && read.joinRate == 30);
    CHECK(read.durationSeconds == 90 && read.seed == 77 && read.name == StringView("Load "));
    CHECK(read.hasKey && read.key[0] == 0 && read.key[10] == 10 && read.key[31] == 31);
    CHECK(read.tokenPath == StringView("tokens.txt") && read.password.IsEmpty());
    CHECK(read.levelsPath == StringView("levels.json") && read.levels == NetBotLevels::All);
    CHECK(read.reportPath == StringView("out.json") && read.exitsOnInputEnd);
    CHECK(read.instance == 255);
}

// 명단 파일을 주면 주 레벨을 보고하고, 주지 않으면 하나도 보고하지 않는다.
TEST(NetBotArguments_LevelsFollowTheFile) {
    StringView rejected;
    const StringView plain[] = {"127.0.0.1"};
    auto parsed = ParseNetBotArguments(Span<const StringView>(plain), rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().levels == NetBotLevels::None && parsed.Value().count == 1);
    CHECK(!parsed.Value().hasKey && !parsed.Value().exitsOnInputEnd);
    const StringView file[] = {"127.0.0.1", "--levels-file", "a"};
    parsed = ParseNetBotArguments(Span<const StringView>(file), rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().levels == NetBotLevels::Persistent);
    const StringView none[] = {"127.0.0.1", "--level-set", "none", "--levels-file", "a"};
    parsed = ParseNetBotArguments(Span<const StringView>(none), rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().levels == NetBotLevels::None);
}

TEST(NetBotArguments_RefusesWrongOnes) {
    constexpr ErrorCode Bad = ErrorCode::InvalidArgument;
    CHECK(ParseError({}, "<address>") == Bad);
    CHECK(ParseError({"a", "b"}, "<address>") == Bad);
    CHECK(ParseError({"a", ""}, "<address>") == Bad);
    // 비밀번호의 글은 오류에 적지 않는다.
    CHECK(ParseError({"a", "--password=hunter2"}, "--password") == Bad);
    CHECK(ParseError({"a", "--key", KeyText, "--password", "open", "sesame"}, "<address>") == Bad);
    CHECK(ParseError({"a", "--what", "1"}, "--what") == Bad);
    CHECK(ParseError({"a", "--count"}, "--count") == Bad);
    const struct {
        StringView name;
        StringView value;
    } wrong[] = {{"--count", "0"},
                 {"--count", "65537"},
                 {"--count", "x"},
                 {"--threads", "0"},
                 {"--threads", "9"},
                 {"--join-rate", "0"},
                 {"--join-rate", "1001"},
                 {"--duration", "-1"},
                 {"--duration", "604801"},
                 {"--seed", "x"},
                 {"--name", "a\nb"},
                 {"--key", "00"},
                 {"--level-set", "some"},
                 {"--sim", "awful"},
                 {"--report", ""},
                 {"--password", ""},
                 {"--token-file", ""},
                 {"--levels-file", ""},
                 {"--instance", "ff"},
                 {"--instance", "0000000000000000"},
                 {"--instance", "000000000000000g"},
                 {"--key", "g00102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F"},
                 {"--key", "0g0102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F"}};
    for (const auto& entry : wrong) {
        CHECK(ParseError({"a", entry.name, entry.value}, entry.name) == Bad);
    }

    // 자격 증명은 누구에게 주는지 알아야 준다.
    CHECK(ParseError({"a", "--password", "p"}, "--password") == Bad);
    CHECK(ParseError({"a", "--token-file", "t"}, "--token-file") == Bad);
    CHECK(ParseError({"a", "--password", "p", "--key", KeyText}, "") == ErrorCode::None);
    CHECK(ParseError({"a", "--password", "p", "--key", KeyText, "--token-file", "t"},
                     "--password") == Bad);
    CHECK(ParseError({"a", "--level-set", "all"}, "--level-set") == Bad);
#if ROCKS_WITH_NET_SIMULATION
    CHECK(ParseError({"a", "--sim", "poor"}, "") == ErrorCode::None);
    CHECK(ParseError({"a", "--sim", "Poor"}, "") == ErrorCode::None);
#else
    CHECK(ParseError({"a", "--sim", "poor"}, "--sim") == ErrorCode::Unsupported);
#endif
}

TEST(NetBotTokens_OnePerLine) {
    Scratch scratch;
    Array<Array<uint8>> tokens(NetAllocator());
    const auto read = [&](uint32 count) noexcept {
        auto done = ReadNetBotTokens(scratch.files, scratch.path.View(), count, tokens);
        return done ? ErrorCode::None : done.Error();
    };
    CHECK(read(1) == ErrorCode::NotFound);
    scratch.Put("one\r\n\ntwo\nthree");
    CHECK(read(3) == ErrorCode::None && tokens.Size() == 3);
    CHECK(tokens[0].Size() == 3 && tokens[1].Size() == 3 && tokens[2].Size() == 5);
    CHECK(tokens[1][0] == 't' && tokens[2][4] == 'e');
    CHECK(read(2) == ErrorCode::None && tokens.Size() == 2);
    CHECK(read(4) == ErrorCode::NotReady);

    Array<char> line(NetAllocator());
    REQUIRE(line.TryResize(NetMaxJoinTokenBytes));
    for (char& letter : line) {
        letter = 'a';
    }

    scratch.Put(StringView(line.Data(), line.Size()));
    CHECK(read(1) == ErrorCode::None && tokens[0].Size() == NetMaxJoinTokenBytes);
    REQUIRE(line.TryPushBack('a'));
    scratch.Put(StringView(line.Data(), line.Size()));
    CHECK(read(1) == ErrorCode::CapacityExceeded);
}

// 묻고, 붙고, 시간이 되면 알리고 나간다.
TEST(NetBotRun_JoinsAndLeavesOnTime) {
    Arena arena;
    NetBotRun run;
    NetBotRunDesc desc = arena.Desc();
    desc.durationMs = 600'000;
    CHECK(run.Stage() == NetBotRunStage::Idle && run.RunningNs() == 0);
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    CHECK(run.Stage() == NetBotRunStage::Asking);
    CHECK(run.TryStart(arena.Desc(), arena.NowNs()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    CHECK(run.Stage() == NetBotRunStage::Running && run.ThreadCount() == 1);
    CHECK(run.ServerName() == StringView("Bench") && run.WorldName() == StringView("Arena"));
    CHECK(run.Desc().crowd.tickRate == 60);
    CHECK(run.Instance() == arena.bed.Server().Instance() && run.End() == NetBotRunEnd::Running);
    arena.Step(run);
    CHECK(run.Stage() == NetBotRunStage::Running);
    arena.skippedNs = 600 * Second;
    REQUIRE(arena.Finish(run));
    CHECK(run.RunningNs() >= 600 * Second && run.End() == NetBotRunEnd::Time);
    CHECK(!run.HasFailed() && run.Failure().IsEmpty() && run.Status().left == 3);
    CHECK(run.StatusBeforeLeaving().playing == 3);
    arena.bed.Run(30);
    CHECK(arena.host.quit == 3);
    run.Update(arena.NowNs()); // 끝난 뒤에는 아무 일도 없다
    CHECK(run.Stage() == NetBotRunStage::Done);
}

// 봇은 서버가 답한 tick rate로 돈다. 기계가 느리면 더 걸릴 뿐이므로 아래쪽만 본다.
TEST(NetBotRun_TurnsAtTheRateOfTheServer) {
    Arena arena;
    arena.host.tickRate = 5;
    NetBotRun run;
    REQUIRE(run.TryStart(arena.Desc(), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().steps >= 3 * 10; }));
    // 봇 하나의 열 번째 차례는 적어도 여덟 간격 뒤다.
    CHECK(run.Desc().crowd.tickRate == 5);
    CHECK(run.RunningNs() >= Second * 8 / 5);
}

// 시간 안에 시작하지 못한 봇이 있으면 잰 것이 조건과 다르므로 실패다.
TEST(NetBotRun_FailsWhenTimeIsUpBeforeAllStart) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.crowd.count = 5;
    desc.crowd.levels = NetBotLevels::Persistent;
    desc.durationMs = 600'000;
    REQUIRE(desc.levelsPath.TryAssign(arena.scratch.path.View())); // 파일이 없다
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().waitingForLevels == 5; }));
    // Travel을 겪어도 시작한 것이 아니다.
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().travels == 5; }));
    arena.skippedNs = 600 * Second;
    REQUIRE(arena.Finish(run));
    CHECK(run.HasFailed() && run.Failure().Find("5 of 5 bots") != StringView::NotFound);
    CHECK(run.End() == NetBotRunEnd::Time);
    CHECK(run.Status().failed == 0 && run.StatusBeforeLeaving().neverPlayed == 5);
    CHECK(run.LevelsFile() == NetBotLevelsFile::Missing);
}

// 먼저 답한 주소에 붙는다. 답하지 않는 주소가 섞여 있어도 된다.
TEST(NetBotRun_UsesTheAddressThatAnswers) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.addresses[1] = desc.addresses[0];
    desc.addresses[0] = NetAddress::Memory(4'000);
    desc.addressCount = 2;
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    run.Leave();
    REQUIRE(arena.Finish(run));
    CHECK(!run.HasFailed());
}

// 다른 주소의 늦은 답은 봇이 도는 동안 와도 목적지를 바꾸지 않는다. 다른 서버일 수 있다.
TEST(NetBotRun_IgnoresALateAnswerFromAnotherAddress) {
    Arena arena;
    Host otherHost;
    otherHost.changesProtocol = true;
    NetSessionServer other;
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
    REQUIRE(key);
    NetSessionServerDesc described;
    described.auth = &arena.auth;
    described.worldName = "Elsewhere";
    described.contentHash.bytes[0] = 1;
    described.endpoint.serverKey = Move(key.Value());
    described.endpoint.socket.memoryNetwork = &arena.bed.Network();
    described.endpoint.stats.role = NetStatRole::Server;
    REQUIRE(other.TryInitialize(Move(described), otherHost));
    otherHost.session = &other;

    NetBotRunDesc desc = arena.Desc();
    desc.addresses[1] = other.Endpoint().LocalAddress();
    desc.addressCount = 2;
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Stage() == NetBotRunStage::Running; }));
    CHECK(otherHost.answers == 0);
    for (uint32 tick = 0; tick < 60; ++tick) {
        (void)other.Receive(arena.bed.Tick());
        (void)other.Send(arena.bed.Tick());
        arena.Step(run);
    }

    CHECK(otherHost.answers != 0);
    CHECK(!run.HasFailed() && run.WorldName() == StringView("Arena"));
    CHECK(run.Instance() == arena.bed.Server().Instance());
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    run.Leave();
    REQUIRE(arena.Finish(run));
    CHECK(!run.HasFailed());
}

// 붙어도 소용없는 서버면 까닭을 남기고 봇을 만들지 않는다.
TEST(NetBotRun_TellsWhyItCannotJoin) {
    const auto failure = [](Arena& arena, NetBotRunDesc desc, StringView part) noexcept {
        NetBotRun run;
        REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
        REQUIRE(arena.Finish(run));
        CHECK(run.HasFailed() && run.Failure().Find(part) != StringView::NotFound);
        CHECK(run.ThreadCount() == 0 && arena.host.joined == 0 && run.RunningNs() == 0);
    };
    {
        Arena arena;
        NetBotRunDesc desc = arena.Desc();
        desc.addresses[0] = NetAddress::Memory(4'000);
        failure(arena, Move(desc), "No answer");
        arena.host.changesProtocol = true;
        failure(arena, arena.Desc(), "protocol");
        arena.host.changesProtocol = false;
        NetBotRunDesc other = arena.Desc();
        arena.Pin(other);
        other.key[31] ^= 1;
        failure(arena, Move(other), "public key");
        NetBotRunDesc restarted = arena.Desc();
        arena.host.instance = 7;
        restarted.instance = 8;
        failure(arena, Move(restarted), "Another server");
        arena.host.tickRate = 0;
        failure(arena, arena.Desc(), "tick rate");
        arena.host.tickRate = 1'001;
        failure(arena, arena.Desc(), "tick rate");
    }
    {
        Arena arena(nullptr, 0);
        failure(arena, arena.Desc(), "content hash");
    }
    {
        auto keyId = crypto::TryNewKeyId();
        REQUIRE(keyId);
        auto secret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
        REQUIRE(secret);
        NetAuthSharedSecret check(Move(secret.Value()));
        Arena arena(&check);
        failure(arena, arena.Desc(), "password");
    }
}

TEST(NetBotRun_RefusesBadSettings) {
    Arena arena;
    const auto start = [&](auto&& change) noexcept {
        NetBotRunDesc desc = arena.Desc();
        change(desc);
        NetBotRun run;
        auto started = run.TryStart(Move(desc), arena.NowNs());
        return started ? ErrorCode::None : started.Error();
    };
    constexpr ErrorCode Bad = ErrorCode::InvalidArgument;
    CHECK(start([](NetBotRunDesc&) noexcept {}) == ErrorCode::None);
    CHECK(start([](NetBotRunDesc& desc) noexcept { desc.addressCount = 0; }) == Bad);
    CHECK(start([](NetBotRunDesc& desc) noexcept { desc.addressCount = 5; }) == Bad);
    CHECK(start([](NetBotRunDesc& desc) noexcept { CHECK(desc.password.TryAssign("x")); }) == Bad);
    CHECK(start([](NetBotRunDesc& desc) noexcept {
              CHECK(desc.crowd.tokens.TryPushBack(Array<uint8>(NetAllocator())));
          }) == Bad);
    CHECK(start([](NetBotRunDesc& desc) noexcept { desc.crowd.levels = NetBotLevels::All; }) ==
          Bad);
}

// 묻는 동안 그만두라고 하면 바로 끝난다. 실패는 아니다.
TEST(NetBotRun_StopsWhileAsking) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.addresses[0] = NetAddress::Memory(4'000);
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    run.Update(arena.NowNs());
    CHECK(run.Stage() == NetBotRunStage::Asking);
    run.Leave();
    run.Update(arena.NowNs());
    CHECK(run.Stage() == NetBotRunStage::Done && !run.HasFailed());
}

// 명단 파일은 이 실행의 서버가 쓴 온전한 것만 따르고, 못 따르는 까닭을 보인다.
TEST(NetBotRun_FollowsTheLevelsFile) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.crowd.levels = NetBotLevels::All;
    REQUIRE(desc.levelsPath.TryAssign(arena.scratch.path.View()));
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    const auto sees = [&](NetBotLevelsFile state) noexcept {
        arena.skippedNs += Second; // 다음에 볼 때로
        return arena.RunUntil(run, [&]() noexcept { return run.LevelsFile() == state; });
    };
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().joining == 3; }));
    CHECK(run.LevelsFile() == NetBotLevelsFile::Missing);
    const uint64 instance = arena.bed.Server().Instance();
    arena.scratch.Put("{");
    REQUIRE(sees(NetBotLevelsFile::Unreadable));
    arena.PutRoster(instance ^ 1, 1, 1, true, 2);
    REQUIRE(sees(NetBotLevelsFile::OtherRun));
    arena.PutRoster(instance, 1, 1, false, 2);
    REQUIRE(sees(NetBotLevelsFile::Incomplete));
    CHECK(run.Status().playing == 0 && arena.host.reports == 0);
    CHECK(run.FollowedLevels().listed == 0);

    arena.PutRoster(instance, 1, 2, true, 2);
    REQUIRE(sees(NetBotLevelsFile::Followed));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().loadedLevels == 6; }));
    // 차례 번호가 오르면 새 것을 따른다. 그대로면 다시 읽어도 넘기지 않는다.
    arena.PutRoster(instance, 1, 3, true, 4);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().loadedLevels == 12; }));
    CHECK(run.LevelsFile() == NetBotLevelsFile::Followed && run.FollowedLevels().listed == 4);

    // 다음 월드의 명단은 차례 번호가 같아도 새 것이다.
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.RunUntil(run, [&]() noexcept {
        return run.Status().travels == 3 && arena.bed.Server().SeatCount() == 0;
    }));
    REQUIRE(arena.bed.Server().TrySetWorld("Canyon", {}));
    arena.PutRoster(instance, arena.bed.Server().WorldNumber(), 3, true, 4);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().loadedLevels == 12; }));
    run.Leave();
    REQUIRE(arena.Finish(run));
    CHECK(run.StatusBeforeLeaving().loadedLevels == 12 && run.Status().loadedLevels == 0);
}

// Travel 뒤에는 상태를 다시 물어 바뀐 것을 봇에 넘긴다. 공개키가 달라졌으면 그만둔다.
TEST(NetBotRun_AsksAgainAfterTravel) {
    Arena arena;
    NetBotRun run;
    REQUIRE(run.TryStart(arena.Desc(), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.RunUntil(run, [&]() noexcept {
        return run.Status().travels == 3 && arena.bed.Server().SeatCount() == 0;
    }));
    REQUIRE(arena.bed.Server().TrySetWorld("Canyon", {}));
    REQUIRE(arena.RunUntil(run, [&]() noexcept {
        return run.Status().playing == 3 && run.WorldName() == StringView("Canyon");
    }));
    CHECK(!run.HasFailed() && arena.host.joined == 6);
    // 모두 돌아온 뒤의 답을 받으면 더 묻지 않는다.
    REQUIRE(arena.RunUntil(run, [&]() noexcept {
        const uint32 answers = arena.host.answers;
        arena.skippedNs += 2 * Second;
        for (uint32 step = 0; step < 300; ++step) {
            arena.Step(run);
        }

        return arena.host.answers == answers;
    }));

    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    arena.host.changesProtocol = true;
    REQUIRE(arena.Finish(run));
    CHECK(run.HasFailed() && run.Failure().Find("protocol") != StringView::NotFound);
}

// 바뀐 목적지는 봇에 간다. 월드가 열리기 전까지 거절되던 봇이 새 해시로 붙다가 거절된다.
TEST(NetBotRun_HandsTheNewTargetToTheBots) {
    Arena arena;
    NetBotRun run;
    REQUIRE(run.TryStart(arena.Desc(), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    arena.host.isOpen = false;
    arena.host.changesContent = true;
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.Finish(run));
    CHECK(run.Status().failed == 3 && run.End() == NetBotRunEnd::NoBots);
    CHECK(run.Status().reasons[static_cast<uint32>(NetCloseReason::ContentMismatch)] == 3);
}

// 고정한 공개키는 Travel 뒤의 답에도 견준다.
TEST(NetBotRun_StopsWhenTheKeyChanges) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    arena.Pin(desc);
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    arena.host.isOpen = false;
    arena.host.changesKey = true;
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.Finish(run));
    CHECK(run.HasFailed() && run.Failure().Find("public key") != StringView::NotFound);
    CHECK(run.End() == NetBotRunEnd::Failure);
}

// 답한 뒤에 서버가 다시 떴으면 명단의 실행이 다르다. 상태를 다시 물어 따라간다.
TEST(NetBotRun_FollowsAServerStartedAgain) {
    Arena arena;
    arena.host.instance = 5;
    NetBotRunDesc desc = arena.Desc();
    desc.crowd.levels = NetBotLevels::All;
    REQUIRE(desc.levelsPath.TryAssign(arena.scratch.path.View()));
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().waitingForLevels == 3; }));
    arena.host.instance = 9;
    arena.PutRoster(9, arena.bed.Server().WorldNumber(), 1, true, 2);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().loadedLevels == 6; }));
    CHECK(run.Instance() == 9 && run.LevelsFile() == NetBotLevelsFile::Followed);
}

// 다시 붙고 있는 봇은 시작한 적이 있으므로, 그때 시간이 다 되어도 실패가 아니다.
TEST(NetBotRun_TimeMayEndDuringTravel) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.durationMs = 600'000;
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    arena.host.isOpen = false;
    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().returning == 3; }));
    arena.skippedNs = 600 * Second;
    REQUIRE(arena.Finish(run));
    CHECK(!run.HasFailed() && run.End() == NetBotRunEnd::Time);
    CHECK(run.StatusBeforeLeaving().playing == 0);
}

// 고른 스레드의 수, 회선의 조건, 토큰이 봇까지 간다.
TEST(NetBotRun_PassesTheSettingsOn) {
    struct Tokens final : public NetAuthProvider {
        void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext&,
                         NetAuthSink& sink) noexcept override {
            seen |= token.Size() == 1 ? 1u << token[0] : 0x8000'0000;
            sink.OnVerified(request, Result<NetAuthResult>::Success({}));
        }

        uint32 seen = 0;
    };

    Tokens check;
    Arena arena(&check);
    NetBotRunDesc desc = arena.Desc();
    arena.Pin(desc);
    desc.crowd.threads = 2;
    for (uint8 number = 1; number <= 3; ++number) {
        Array<uint8> token(NetAllocator());
        REQUIRE(token.TryPushBack(number) && desc.crowd.tokens.TryPushBack(Move(token)));
    }

#if ROCKS_WITH_NET_SIMULATION
    desc.crowd.conditions.lossPercent = 30.0F;
#endif
    NetBotRun run;
    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 3; }));
    CHECK(run.ThreadCount() == 2 && check.seen == 0b1110);
#if ROCKS_WITH_NET_SIMULATION
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().lostProbes != 0; }));
#endif
}

// 비밀번호는 답한 키로 한 번 준비해 모두가 쓴다.
TEST(NetBotRun_ProvesThePassword) {
    struct LateSecret final : public NetAuthProvider {
        void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext& context,
                         NetAuthSink& sink) noexcept override {
            sink.OnVerified(request,
                            secret.Verify(context.handshakeHash, token)
                                ? Result<NetAuthResult>::Success({})
                                : Result<NetAuthResult>::Failure(ErrorCode::AuthenticationFailed));
        }

        bool RequiresPassword() const noexcept override {
            return true;
        }

        NetSharedSecret secret;
    };

    LateSecret check;
    Arena arena(&check);
    auto secret =
        NetSharedSecret::TryDerive("open sesame", arena.bed.Server().Endpoint().PublicKey().id);
    REQUIRE(secret);
    check.secret = Move(secret.Value());
    for (const bool isRight : {true, false}) {
        NetBotRunDesc desc = arena.Desc();
        arena.Pin(desc);
        REQUIRE(desc.password.TryAssign(isRight ? "open sesame" : "let me in"));
        NetBotRun run;
        REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
        REQUIRE(arena.RunUntil(run, [&]() noexcept {
            return (isRight ? run.Status().playing : run.Status().failed) == 3;
        }));
        run.Leave();
        REQUIRE(arena.Finish(run));
        CHECK(run.HasFailed() == !isRight);
        StringBuilder<> text(NetAllocator());
        REQUIRE(WriteNetBotStatus(run, text) && WriteNetBotReport(run, text));
        CHECK(text.View().Find("open sesame") == StringView::NotFound);
        CHECK(text.View().Find("let me in") == StringView::NotFound);
    }
}

// 줄과 보고는 JSON으로 읽힌다.
TEST(NetBotReport_WritesWhatHappened) {
    Arena arena;
    NetBotRunDesc desc = arena.Desc();
    desc.crowd.count = 2;
    NetBotRun run;
    NetBotStatusWatch watch;
    const auto line = [&](JsonDocument& document) noexcept {
        StringBuilder<> text(NetAllocator());
        REQUIRE(WriteNetBotStatus(run, text));
        CHECK(text.View().Find("\n") == text.View().ByteCount() - 1);
        REQUIRE(document.Parse(text.View()).Succeeded());
    };
    {
        // 잰 것이 없으면 손실률도 없다. 0으로 적으면 잃지 않은 것으로 읽힌다.
        StringBuilder<> text(NetAllocator());
        JsonDocument idle(NetAllocator());
        REQUIRE(WriteNetBotReport(run, text) && idle.Parse(text.View()).Succeeded());
        CHECK(idle.Root().Find("upstream").Find("probes").RawNumber() == StringView("0"));
        CHECK(!idle.Root().Find("upstream").Find("loss_pct").IsValid());
    }

    REQUIRE(run.TryStart(Move(desc), arena.NowNs()));
    CHECK(watch.IsDue(run, 5) && !watch.IsDue(run, 6));
    CHECK(!watch.IsDue(run, 4 + NetBotStatusWatch::IntervalNs));
    CHECK(watch.IsDue(run, 5 + NetBotStatusWatch::IntervalNs));
    JsonDocument document(NetAllocator());
    line(document);
    CHECK(document.Root().Find("stage").GetString() == StringView("asking"));
    CHECK(!document.Root().Find("late_pct").IsValid()); // 잰 것이 없다
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().playing == 2; }));
    CHECK(watch.IsDue(run, 6 + NetBotStatusWatch::IntervalNs)); // 단계가 바뀌었다
    line(document);
    CHECK(document.Root().Find("stage").GetString() == StringView("running"));
    CHECK(document.Root().Find("playing").RawNumber() == StringView("2"));
    CHECK(document.Root().Find("waiting_for_levels").RawNumber() == StringView("0"));
    CHECK(document.Root().Find("reasons").Size() == 0);
    CHECK(document.Root().Find("levels_file").GetString() == StringView("unused"));
    CHECK(!document.Root().Find("failure").IsValid());

    // 아래에서 견주는 것이 생길 때까지 둔다. probe는 100 ms마다 나가고 서버가 확인해야 센다.
    REQUIRE(arena.RunUntil(
        run, [&]() noexcept { return run.Status().steps != 0 && run.Status().probes != 0; }));

    // 하나를 내쫓는다. 잦은 바뀜은 LeastNs마다 한 줄이다.
    bool isFirst = true;
    arena.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        if (isFirst) {
            player.Connection().Close(NetCloseReason::Kicked);
        }

        isFirst = false;
    });
    REQUIRE(arena.RunUntil(run, [&]() noexcept { return run.Status().failed == 1; }));
    const uint64 writtenNs = 6 + NetBotStatusWatch::IntervalNs;
    CHECK(!watch.IsDue(run, writtenNs + NetBotStatusWatch::LeastNs - 1));
    CHECK(watch.IsDue(run, writtenNs + NetBotStatusWatch::LeastNs));
    run.Leave();
    REQUIRE(arena.Finish(run));
    line(document);
    CHECK(document.Root().Find("reasons").Find("kicked").RawNumber() == StringView("1"));

    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetBotReport(run, text));
    REQUIRE(document.Parse(text.View()).Succeeded());
    const JsonValue root = document.Root();
    CHECK(!root.Find("ok").GetBool());
    CHECK(root.Find("conditions").Find("bots").RawNumber() == StringView("2"));
    CHECK(root.Find("conditions").Find("tick_rate").RawNumber() == StringView("60"));
    CHECK(root.Find("conditions").Find("level_set").GetString() == StringView("none"));
    CHECK(root.Find("server").Find("world").GetString() == StringView("Arena"));
    CHECK(root.Find("bots").Find("playing_at_end").RawNumber() == StringView("1"));
    CHECK(root.Find("bots").Find("left").RawNumber() == StringView("1"));
    // 상태를 받지 않았으므로 간격은 수만 있다.
    CHECK(root.Find("received").Find("state_gap_ms").Size() == 1);
    const NetBotCrowdStatus& status = run.Status();
    const auto is = [](JsonValue value, double expected) noexcept {
        auto read = TryParseDouble(value.RawNumber());
        return read && read.Value() > expected - 0.001 && read.Value() < expected + 0.001;
    };
    CHECK(root.Find("ended_by").GetString() == StringView("request"));
    CHECK(
        is(root.Find("received").Find("payload_bytes"), static_cast<double>(status.receivedBytes)));
    CHECK(is(root.Find("bots").Find("playing_s"), static_cast<double>(status.playingNs) * 1e-9));
    CHECK(is(root.Find("bots").Find("turns"), static_cast<double>(status.steps)));
    CHECK(is(root.Find("bots").Find("never_started"), 0.0));
    REQUIRE(status.steps != 0 && status.probes != 0);
    CHECK(is(root.Find("bots").Find("late_pct"),
             100.0 * static_cast<double>(status.lateSteps) / static_cast<double>(status.steps)));
    CHECK(is(root.Find("upstream").Find("probes"), static_cast<double>(status.probes)));
    // 실제 시계로 도므로 바쁜 컴퓨터에서는 늦은 것이 손실로 세어질 수 있다.
    CHECK(is(root.Find("upstream").Find("loss_pct"),
             100.0 * static_cast<double>(status.lostProbes) / static_cast<double>(status.probes)));
    CHECK(root.Find("levels").Size() == 0); // 따르지 않았다
    CHECK(root.Find("client_input").GetString() == StringView("none"));
}

} // namespace net_bot_tool_tests_file
} // namespace rocks::net::test
