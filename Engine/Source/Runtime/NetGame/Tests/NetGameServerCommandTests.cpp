#include "NetGameRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/CVar.h>
#include <Gameplay/ServerCommandHandler.h>
#include <TestSupport/NFailAllocator.h>
#include <World/CheatSystem.h>
#include <WorldTestFixtures/CheatFixture.h>

// 접속한 사람이 서버의 콘솔 줄을 돌리는 것을 끝에서 끝까지 본다(Docs/Design/GameNetworking 8.18절):
// 권한, 줄의 검사, 답과 그 차례, 치트를 부른 사람, 감사 기록.
namespace rocks::net::test::net_game_server_command_tests_file {

using namespace net_game_rpc;
using rocks::test::NFailAllocator;

namespace {

constexpr StringView Refused = "[server] refused: ";
constexpr StringView CutText = "(the reply was too long and is cut here)";

const WorldSubsystemType CheatSubsystems[] = {CheatSystem::Type()};

ObjectHandle lastCaller;

// 3 byte 글자를 이만큼 쓴다.
Result<void> RunFlood(cvar::CommandContext& context, StringView) noexcept {
    for (uint32 letter = 0; letter < 9'000; ++letter) {
        CHECK(context.Write("가"));
    }

    return Result<void>::Success();
}

// 답의 차례를 본다.
Result<void> RunEcho(cvar::CommandContext& context, StringView text) noexcept {
    lastCaller = context.Caller();
    return context.Write(text);
}

Result<void> RunSilent(cvar::CommandContext&) noexcept {
    return Result<void>::Success();
}

Result<void> RunBroken(cvar::CommandContext& context) noexcept {
    return context.Write("left\xC3 right");
}

constinit cvar::ConsoleCommand FloodCommand =
    cvar::Command<&RunFlood>("net.test.flood").Help("Write a long answer");
constinit cvar::ConsoleCommand EchoCommand =
    cvar::Command<&RunEcho>("net.test.echo").Help("Write the arguments");
constinit cvar::ConsoleCommand SilentCommand =
    cvar::Command<&RunSilent>("net.test.silent").Help("Write nothing");
constinit cvar::ConsoleCommand BrokenCommand =
    cvar::Command<&RunBroken>("net.test.broken").Help("Write a byte that is not UTF-8");

struct ConsoleSettings : SettingsTable {
    explicit ConsoleSettings(const config::ConfigContextOptions& options =
                                 rocks::test::config::DevelopmentRules()) noexcept
        : SettingsTable(options) {
        REQUIRE(
            fixture.Context().Register(FloodCommand, EchoCommand, SilentCommand, BrokenCommand));
        world_fixture::ResetCheatRecord();
        lastCaller = {};
    }

    config::ConfigContext& Context() noexcept {
        return fixture.Context();
    }
};

uint32 CountOf(StringView text, StringView part) noexcept {
    uint32 count = 0;
    for (usize at = text.Find(part, StringComparison::CaseSensitive); at != IndexNone;
         at = text.Find(part, StringComparison::CaseSensitive)) {
        ++count;
        text = text.SliceBytes(at + part.ByteCount(), text.ByteCount() - at - part.ByteCount());
    }

    return count;
}

// 서버에만 콘솔이 있는 두 엔진이다.
struct Desk {
    explicit Desk(uint32 flags = NetAuthAdmin, bool hasConsole = true,
                  const config::ConfigContextOptions& options =
                      rocks::test::config::DevelopmentRules()) noexcept
        : settings(options) {
        logs.transcript = &transcript;
        auth.flags = flags;
        const GamesSetup setup{.server = hasConsole ? &settings.Context() : nullptr,
                               .auth = &auth,
                               .subsystems = CheatSubsystems};
        auto made = UniquePtr<Games>::TryMake(NetAllocator(), setup);
        REQUIRE(made);
        games = Move(made.Value());
        games->Join();
        transcript.Clear();
    }

    bool Has(StringView part) const noexcept {
        return test::Has(transcript.View(), part);
    }

    // 클라이언트의 사람이 친다.
    void Type(StringView line) noexcept {
        StringBuilder<> answer(NetAllocator());
        rules = &games->client.state;
        CHECK(games->client.Host().SendServerLine(line, answer));
        CHECK(answer.View() == "sent to the server\n");
    }

    // 답이 하나 올 때까지 돈다.
    void Ask(StringView line) noexcept {
        transcript.Clear();
        Type(line);
        CHECK(games->RunUntil([&]() noexcept { return Has("[server] "); }));
        games->Run(3);
    }

    // 서버의 본문이 받은 것처럼 바로 건넨다.
    void Hand(StringView line) noexcept {
        Hand(ControllerAt(games->server, 0), line);
    }

    void Hand(ObjectHandle controller, StringView line) noexcept {
        rules = &games->server.state;
        auto* handler = games->server.Current()
                            ->GetSubsystem<GameplayWorldSubsystem>()
                            ->GetServerCommandHandler();
        CHECK(handler != nullptr);
        if (handler != nullptr) {
            handler->OnServerCommand(controller, line);
        }
    }

    // 클라이언트의 PlayerController에서 바로 부른다. 보내는 쪽의 검사를 지나지 않는다.
    void SendRaw(StringView line) noexcept {
        rules = &games->client.state;
        World& world = *games->client.Current();
        CHECK(world.With<PlayerController>(
            world.GetSubsystem<GameplayWorldSubsystem>()->ReceivedPlayerController(),
            [line](PlayerController& value) noexcept { value.SendServerCommand(line); }));
    }

    uint64 Pending() noexcept {
        return games->server.Host().ServerReplication()->Rpcs().PendingBytes(
            LinkAt(games->server, 0));
    }

    bool IsConnected() noexcept {
        return games->server.Host().PlayerCount() == 1 &&
               games->client.Host().State() == NetHostState::Started;
    }

    GameLogCounter logs{NetAllocator()};
    String transcript{NetAllocator()};
    ConsoleSettings settings;
    AccountAuth auth;
    UniquePtr<Games> games;
};

// 클라이언트의 콘솔이 보낸 줄을 서버에서 적는다.
struct LineLog final : public ServerCommandHandler {
    void OnServerCommand(ObjectHandle, StringView line) noexcept override {
        ++count;
        CHECK(last.TryAssign(line));
    }

    uint32 count = 0;
    String last{NetAllocator()};
};

} // namespace

TEST(NetGameServerCommand_AnAdminRunsLinesAndReadsTheAnswers) {
    Desk desk;
    desk.Ask("net.status");
    CHECK((desk.Has("Gameplay: [server] ") && desk.Has("Arena")));
    CHECK(desk.Has("NetAudit: Player "));
    CHECK(desk.Has("(acct-7) ran a console line, which the console accepted: net.status"));

    // 앞뒤 공백과 인자는 그대로 가고, 줄마다 한 줄씩 적는다.
    desk.Ask("  net.test.echo one  two ");
    CHECK(desk.Has("[server] one  two\n"));
    CHECK(lastCaller == ControllerAt(desk.games->server, 0));

    desk.Ask("net.test.silent");
    CHECK(desk.Has("[server] done\n"));
    desk.Ask("net.test.broken");
    CHECK(desk.Has("[server] left? right\n"));

    // 변수를 읽고 쓴다.
    desk.Ask("net.sim.delay 3");
    desk.Ask("net.sim.delay");
    CHECK(desk.Has("3"));

    // 없는 이름도 답이 온다.
    desk.Ask("net.test.nothing");
    CHECK(desk.Has("which the console does not know: net.test.nothing"));
    CHECK((desk.IsConnected() && desk.logs.errors == 0 && desk.logs.warnings == 0));
    CHECK((desk.logs.replicationErrors == 0 && desk.logs.replicationWarnings == 0));
}

TEST(NetGameServerCommand_TheAccountDecidesWhatRuns) {
    struct Case {
        const char* line;
        bool developer;
    };
    // net.sim의 변수와 obj.set은 치트로 등록했다.
    constexpr Case Cases[] = {
        {"net.status", true},       {"net.player", true},
        {"net.top", true},          {"cheat.grant 5", true},
        {"net.sim.delay 9", true},  {"net.rpc.max_large_bytes 100", false},
        {"net.kick 999", false},    {"net.dump_state", false},
        {"net.test.echo x", false}, {"cheat.enabled 0", false},
        {"NET.STATUS", false},      {"net.statusx", false},
        {"\"net.status\"", false},  {"net.status;net.kick 1", false},
        {"cheat.nothing", false},   {"obj.set x y z", true},
        {"net.rpcs Rpc", true},
    };
    for (const uint32 flags : {uint32{0}, NetAuthDeveloper, NetAuthAdmin | NetAuthDeveloper}) {
        Desk desk(flags);
        bool first = true;
        for (const Case& entry : Cases) {
            desk.Ask(entry.line);
            const bool allowed =
                (flags & NetAuthAdmin) != 0 || (flags == NetAuthDeveloper && entry.developer);
            if (desk.Has(Refused) == allowed) {
                printf("  flags %u: '%s'\n", flags, entry.line);
            }

            CHECK(desk.Has(Refused) != allowed);
            CHECK(desk.Has(" ran a console line") == allowed);
            // 권한이 없는 계정의 것은 처음 것만 적는다.
            CHECK(desk.Has(" was refused a console line") == (!allowed && (flags != 0 || first)));
            first = false;
            desk.games->Run(10); // 한 플레이어의 빈도를 넘기지 않는다
        }

        CHECK(world_fixture::LastCheat().calls == (flags == 0 ? 0 : 1));
        CHECK(desk.IsConnected());
    }
}

TEST(NetGameServerCommand_ACheatKnowsWhoCalledIt) {
    Desk desk(NetAuthDeveloper);
    desk.Ask("cheat.grant 12");
    const auto& cheat = world_fixture::LastCheat();
    CHECK((cheat.calls == 1 && cheat.i32 == 12));
    CHECK(cheat.world == desk.games->server.Current());
    CHECK((!cheat.caller.IsNull() && cheat.caller == ControllerAt(desk.games->server, 0)));

    // 서버가 치트를 껐으면 콘솔에 넣지 않는다.
    desk.settings.Set("cheat.enabled", "false");
    desk.Ask("cheat.grant 13");
    CHECK((cheat.calls == 1 && desk.Has("[server] refused: cheats are off on this server\n")));

    // 서버의 콘솔에서 친 것에는 부른 사람이 없다.
    desk.settings.Set("cheat.enabled", "true");
    CHECK(desk.settings.Context().ExecuteConsoleLine("cheat.grant 14", {}));
    desk.games->Run(3);
    CHECK((cheat.calls == 2 && cheat.i32 == 14 && cheat.caller.IsNull()));
}

// 콘솔은 치트가 꺼져 있어도 치트 변수를 되돌린다. 개발자는 그것도 못 하고, 관리자는 한다.
TEST(NetGameServerCommand_DevelopersCannotResetCheatsThatAreOff) {
    for (const uint32 flags : {NetAuthDeveloper, NetAuthAdmin}) {
        Desk desk(flags);
        auto made = SharedPtr<ConsoleText>::TryMake(NetAllocator());
        REQUIRE(made);
        SharedPtr<ConsoleText> console = Move(made.Value());
        const auto delay = [&]() noexcept {
            console->text.Clear();
            CHECK(desk.settings.Context().ExecuteConsoleLine("net.sim.delay", console));
            CHECK(desk.settings.Context().Sync());
            String text(NetAllocator());
            CHECK(text.TryAssign(console->text.View()));
            return text;
        };
        const String original = delay();
        CHECK(desk.settings.Context().ExecuteConsoleLine("net.sim.delay 7", {}));
        CHECK(desk.settings.Context().Sync());
        const String changed = delay();
        CHECK(changed.View() != original.View());
        desk.settings.Set("cheat.enabled", "false");
        const String off = delay();
        desk.Ask("net.sim.delay reset");
        CHECK(desk.Has(Refused) == (flags == NetAuthDeveloper));
        CHECK((flags != NetAuthDeveloper || delay().View() == off.View()));
        desk.Ask("net.sim.delay");
        CHECK(desk.Has(Refused) == (flags == NetAuthDeveloper));
        // 보기만 하는 것은 치트와 무관하다.
        desk.Ask("net.status");
        CHECK((!desk.Has(Refused) && desk.IsConnected()));
    }
}

// 아무나 감사 기록을 채우지 못한다.
TEST(NetGameServerCommand_RefusedAccountsDoNotFillTheLog) {
    constexpr const char* Line = " was refused a console line";
    Desk desk(0);
    for (uint32 again = 0; again < 30; ++again) {
        desk.Hand("net.kick 1");
    }

    CHECK((CountOf(desk.transcript.View(), Line) == 1 && desk.Has("(acct-7) was refused")));
    desk.games->Run(9 * Second);
    CHECK(!desk.Has(" more console lines"));
    desk.games->Run(2 * Second);
    CHECK(CountOf(desk.transcript.View(), " was refused 29 more console lines") == 1);

    // 때가 지났으면 다시 적는다. 그사이에 없었으면 수를 적지 않는다.
    desk.transcript.Clear();
    desk.Hand("net.kick 2");
    CHECK((CountOf(desk.transcript.View(), Line) == 1 && desk.Has("net.kick 2")));
    desk.games->Run(11 * Second);
    CHECK(!desk.Has(" more console lines"));

    // 나가거나 World가 끝나면 남은 수를 바로 적는다.
    desk.Hand("net.kick 3");
    desk.Hand("net.kick 4");
    desk.Hand("net.kick 5");
    desk.games->client.Host().Disconnect();
    CHECK(desk.games->RunUntil(
        [&]() noexcept { return desk.games->server.Host().PlayerCount() == 0; }));
    desk.games->Run(3);
    CHECK(CountOf(desk.transcript.View(), " was refused 2 more console lines") == 1);

    Desk ending(0);
    ending.Hand("net.kick 6");
    ending.Hand("net.kick 7");
    ending.games.Reset();
    CHECK(CountOf(ending.transcript.View(), " was refused 1 more console lines") == 1);
    CHECK((desk.logs.errors == 0 && ending.logs.errors == 0));
}

// 이쪽의 빈도 한도를 넘은 줄은 가지 않는다. 보냈다고 하지 않는다.
TEST(NetGameServerCommand_TheAnswerSaysWhatWasNotSent) {
    Desk desk;
    uint32 sent = 0;
    uint32 lost = 0;
    for (uint32 again = 0; again < 60; ++again) {
        StringBuilder<> answer(NetAllocator());
        CHECK(desk.games->client.Host().SendServerLine("net.test.echo x", answer));
        const bool went = answer.View() == "sent to the server\n";
        CHECK((went || answer.View() == "not sent to the server (rate)\n"));
        ++(went ? sent : lost);
    }

    CHECK((sent != 0 && lost != 0));
    desk.games->Run(3 * Second);
    CHECK(CountOf(desk.transcript.View(), " ran a console line") +
              CountOf(desk.transcript.View(), " was refused a console line") ==
          sent);
    desk.Ask("net.test.echo again");
    CHECK((desk.Has("[server] again\n") && desk.IsConnected()));
}

TEST(NetGameServerCommand_AServerWithoutAConsoleSaysSo) {
    Desk desk(NetAuthAdmin, false);
    desk.Ask("net.status");
    CHECK(desk.Has("[server] refused: this server has no console\n"));
    CHECK(desk.IsConnected());
}

// 출시 규칙의 서버는 자기 콘솔을 켜도 접속한 사람의 줄을 받지 않는다(Docs/Design/GameConsole.ko.md
// 3장).
TEST(NetGameServerCommand_AReleaseServerRefusesLinesEvenWithItsConsoleOn) {
    config::ConfigContextOptions options;
    options.releaseRules = true;
    options.allowConsoleInRelease = true;
    Desk desk(NetAuthAdmin, true, options);
    CHECK(desk.settings.Context().AcceptsConsoleInput());
    desk.Ask("net.status");
    CHECK(desk.Has("[server] refused: this server has no console\n"));
    CHECK(desk.IsConnected());
}

TEST(NetGameServerCommand_BadLinesDoNotReachTheConsole) {
    Desk desk;
    Array<char> letters(NetAllocator());
    REQUIRE(letters.TryResize(PlayerController::MaxServerCommandBytes + 1));
    for (char& letter : letters) {
        letter = 'a';
    }

    const StringView tooLong(letters.Data(), letters.Size());
    for (const StringView line : {StringView(""), StringView("  "), StringView("net.status\nnet.x"),
                                  StringView("\xC3("), tooLong}) {
        StringBuilder<> answer(NetAllocator());
        CHECK(desk.games->client.Host().SendServerLine(line, answer));
        CHECK(answer.View().StartsWith("a line for the server must have 1 to 1024 bytes"));
    }

    // 고친 클라이언트가 보낸 것이다. 감사 기록에 그 줄을 적지 않는다.
    for (const StringView line :
         {StringView("net.status\nNetAudit: forged"), StringView(""), StringView("\t \t")}) {
        desk.transcript.Clear();
        desk.SendRaw(line);
        CHECK(desk.games->RunUntil([&]() noexcept { return desk.Has(Refused); }));
        CHECK(desk.Has("the line is empty, too long or has control characters"));
        CHECK((desk.Has("(not shown)") == !line.IsEmpty() && !desk.Has("forged")));
        desk.games->Run(10);
    }

    // 가장 긴 줄은 간다.
    desk.Ask(tooLong.SliceBytes(0, PlayerController::MaxServerCommandBytes));
    CHECK((desk.Has("which the console does not know: aaaa") && desk.IsConnected()));
}

TEST(NetGameServerCommand_LongAnswersAreCutBetweenLetters) {
    Desk desk;
    desk.Ask("net.test.flood");
    CHECK((CountOf(desk.transcript.View(), CutText) == 1 && desk.Has("[server] (the reply")));
    const uint32 letters = CountOf(desk.transcript.View(), "가");
    const usize note = CutText.ByteCount() + 1;
    CHECK(letters == (PlayerController::MaxServerReplyBytes - note) / 3);
    CHECK(desk.transcript.View().IsValidUtf8());

    // 큰 인자를 보내지 않는 서버의 답은 그만큼 짧다.
    for (const StringView most : {"0", "2000", "9000"}) {
        desk.settings.Set("net.rpc.max_large_bytes", most);
        desk.Ask("net.test.flood");
        const uint32 shorter = CountOf(desk.transcript.View(), "가");
        CHECK((shorter > 200 && shorter * 3 < (most == StringView("9000") ? 9000 : 2000)));
        CHECK(CountOf(desk.transcript.View(), CutText) == 1);
    }

    CHECK((desk.IsConnected() && desk.logs.errors == 0));
}

TEST(NetGameServerCommand_AnswersKeepTheOrderAndTheLimit) {
    Desk desk;
    constexpr const char* Lines[] = {"net.test.echo a", "net.test.echo b", "net.test.flood",
                                     "net.test.echo d", "net.test.silent", "net.test.echo f",
                                     "net.test.echo g", "net.test.echo h"};
    for (const char* line : Lines) {
        desk.Hand(line);
    }

    // 여덟을 넘으면 거절하고, 거절의 답도 여덟을 넘으면 답하지 않는다.
    for (uint32 extra = 0; extra < 12; ++extra) {
        desk.Hand("net.test.echo late");
    }

    CHECK(CountOf(desk.transcript.View(), " ran a console line") == 8);
    CHECK(CountOf(desk.transcript.View(), " was refused a console line") == 12);
    desk.transcript.Clear();
    CHECK(desk.games->RunUntil([&]() noexcept {
        return CountOf(desk.transcript.View(), "too many lines are waiting") == 8;
    }));
    desk.games->Run(Second);
    CHECK(CountOf(desk.transcript.View(), "too many lines are waiting") == 8);
    CHECK(!desk.Has("late"));
    StringView rest = desk.transcript.View();
    for (const StringView next :
         {"[server] a\n", "[server] b\n", "[server] 가", "[server] d\n", "[server] done\n",
          "[server] f\n", "[server] g\n", "[server] h\n", "[server] refused: "}) {
        const usize at = rest.Find(next, StringComparison::CaseSensitive);
        CHECK(at != IndexNone);
        if (at != IndexNone) {
            rest = rest.SliceBytes(at, rest.ByteCount() - at);
        }
    }

    // 답이 나가면 다시 칠 수 있다.
    desk.Ask("net.test.echo again");
    CHECK((desk.Has("[server] again\n") && desk.IsConnected()));
}

TEST(NetGameServerCommand_SlowConnectionsAreNotClosedByAnswers) {
    Desk desk;
    desk.settings.Set("net.sim.delay", "150");
    desk.settings.Set("net.sim.loss", "15");
    desk.settings.Set("net.rpc.max_pending_bytes", "65536");
    uint32 sent = 0;
    uint64 most = 0;
    CHECK(desk.games->RunUntil(
        [&]() noexcept {
            if (sent < 24 && CountOf(desk.transcript.View(), " ran a console line") -
                                     CountOf(desk.transcript.View(), CutText) <
                                 8) {
                desk.Hand("net.test.flood");
                ++sent;
            }

            most = desk.Pending() > most ? desk.Pending() : most;
            return CountOf(desk.transcript.View(), CutText) == 24;
        },
        240 * Second));
    // 1/4을 넘지 않은 동안에만 하나를 더한다.
    CHECK(most <= 65'536 / 4 + PlayerController::MaxServerReplyBytes + 64);
    CHECK((desk.IsConnected() && desk.logs.errors == 0));
}

TEST(NetGameServerCommand_LeavingOrEndingTheWorldDropsTheAnswers) {
    {
        Desk desk;
        desk.Hand("net.test.echo gone");
        desk.games->client.Host().Disconnect();
        CHECK(desk.games->RunUntil(
            [&]() noexcept { return desk.games->server.Host().PlayerCount() == 0; }));
        desk.games->Run(10);
        CHECK((!lastCaller.IsNull() && !desk.Has("[server]") && desk.logs.errors == 0));
        // 나간 사람의 줄로 온 것은 버린다.
        desk.Hand(lastCaller, "net.test.echo nobody");
        CHECK(desk.Has("A console line of a player without a connection was dropped"));
    }

    {
        Desk desk;
        desk.Hand("net.test.echo gone");
        rules = &desk.games->server.state;
        CHECK(desk.games->server.Open("Harbor"));
        desk.games->Run(Second);
        CHECK((!lastCaller.IsNull() && !desk.Has("[server] gone") && desk.logs.errors == 0));
    }

    // 답이 남은 채 서버가 끝난다.
    Desk desk;
    desk.Hand("net.test.echo gone");
    desk.games.Reset();
    CHECK(desk.settings.Context().Sync());
    CHECK(desk.logs.errors == 0);
}

TEST(NetGameServerCommand_KicksAreAudited) {
    Desk desk;
    desk.Ask("net.player");
    BodyLog bodies;
    const ObjectHandle actor = desk.games->SpawnOwned();
    desk.games->Use(desk.games->Remote(actor), 1);
    CHECK(desk.games->RunUntil([&]() noexcept { return bodies.count == 1; }));
    desk.transcript.Clear();
    StringBuilder<> line(NetAllocator());
    line.AppendFormat("net.kick {} Enough", bodies.connection);
    desk.Type(line.View());
    desk.games->ExpectClosed(NetCloseReason::Kicked);
    CHECK(desk.Has("(acct-7) ran a console line, which the console accepted: net.kick "));
    CHECK(desk.Has("(acct-7) is kicked: 'Enough'"));
}

TEST(NetGameServerCommand_RunningOutOfMemoryLosesOnlyTheAnswer) {
    for (uint64 attempt = 1;; ++attempt) {
        NFailAllocator failing(NetAllocator());
        Desk desk;
        uint64 attempts = 0;
        {
            ScopedNetAllocatorOverride memory(failing);
            failing.FailOnAttempt(attempt);
            desk.Hand("net.test.echo first");
            attempts = failing.Attempts();
            failing.DisableFailure();
            desk.games->Run(20);
            CHECK((desk.Has("[server] first\n") || desk.Has(Refused) ||
                   desk.Has(" was refused a console line, OutOfMemory")));
            desk.Hand("net.test.echo second");
            desk.games->Run(20);
            CHECK((desk.Has("[server] second\n") && desk.IsConnected()));
            desk.games.Reset();
        }

        if (attempts < attempt) {
            break;
        }

        REQUIRE(attempt < 64);
    }
}

TEST(NetGameServerCommand_TheClientConsoleSendsCheatsAndLines) {
    GameLogCounter logs(NetAllocator());
    ConsoleSettings settings;
    config::ConfigContext& context = settings.Context();
    auto made = SharedPtr<ConsoleText>::TryMake(NetAllocator());
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const auto run = [&](StringView line) noexcept {
        console->text.Clear();
        CHECK(context.ExecuteConsoleLine(line, console));
        CHECK(context.Sync());
        return console->text.View();
    };
    const auto& cheat = world_fixture::LastCheat();
    Games games(GamesSetup{.client = &context, .subsystems = CheatSubsystems});
    // 접속하기 전에는 이 자리에서 돈다.
    CHECK(Has(run("net.server.exec net.status"), "not connected to a server"));
    CHECK(run("net.server.exec").StartsWith("usage: net.server.exec"));
    (void)run("cheat.grant 1");
    CHECK((cheat.calls == 1 && cheat.caller.IsNull()));

    games.Connect();
    REQUIRE(games.RunUntil(
        [&]() noexcept { return games.client.Host().State() == NetHostState::Connecting; }));
    CHECK(Has(run("net.server.exec net.status"), "not playing on a server yet"));
    REQUIRE(games.RunUntil([&]() noexcept {
        return games.client.Host().State() == NetHostState::Started &&
               games.client.Current()->State() == WorldState::Playing;
    }));
    games.Run(10);

    LineLog lines;
    auto* gameplay = games.server.Current()->GetSubsystem<GameplayWorldSubsystem>();
    ServerCommandHandler* original = gameplay->GetServerCommandHandler();
    CHECK(original != nullptr);
    gameplay->SetServerCommandHandler(&lines);
    CHECK(run("net.server.exec net.kick 3 \"Too many\"") == "sent to the server\n");
    games.Run(10);
    CHECK((lines.count == 1 && lines.last.View() == "net.kick 3 \"Too many\""));

    // Authority 치트는 이쪽에서 돌지 않고 줄 그대로 간다. 인자는 서버가 본다.
    CHECK(run("cheat.grant 5") == "sent to the server\n");
    CHECK(run("cheat.grant  not a number") == "sent to the server\n");
    games.Run(10);
    CHECK((lines.count == 3 && lines.last.View() == "cheat.grant not a number"));
    CHECK(cheat.calls == 1);
    // 그 밖의 치트는 이쪽에서 돈다.
    (void)run("cheat.say hi");
    CHECK((cheat.calls == 2 && lines.count == 3));

    // 이쪽의 치트가 꺼졌으면 보내지 않는다.
    settings.Set("cheat.enabled", "false");
    CHECK(!Has(run("cheat.grant 6"), "sent to the server"));
    games.Run(10);
    CHECK(lines.count == 3);
    settings.Set("cheat.enabled", "true");
    gameplay->SetServerCommandHandler(original);

    // 권한이 없는 사람도 답을 받는다.
    String transcript(NetAllocator());
    logs.transcript = &transcript;
    CHECK(run("cheat.grant 7") == "sent to the server\n");
    CHECK(games.RunUntil([&]() noexcept { return Has(transcript.View(), Refused); }));
    logs.transcript = nullptr;

    // 접속이 끝나면 다시 이 자리에서 돈다.
    games.client.Host().Disconnect();
    REQUIRE(games.RunUntil(
        [&]() noexcept { return games.client.Host().State() == NetHostState::Offline; }));
    games.Run(10);
    CHECK(Has(run("net.server.exec net.status"), "not connected to a server"));
    (void)run("cheat.grant 8");
    CHECK((cheat.calls == 3 && cheat.i32 == 8));
    CHECK(logs.errors == 0);
}

TEST(NetGameServerCommand_TheServerRunsItsOwnLinesOnItsConsole) {
    Desk desk;
    StringBuilder<> answer(NetAllocator());
    CHECK(desk.games->server.Host().SendServerLine("net.status", answer));
    CHECK(Has(answer.View(), "this is the server"));
}

} // namespace rocks::net::test::net_game_server_command_tests_file
