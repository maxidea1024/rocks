#include "NetGameRpcTestSupport.h"

#include <Base/InitializerList.h>

// 두 엔진 사이의 RPC가 어디로 갔는지 물어보고 기록하는 것이다(Docs/Design/GameNetworking 8.19절).
namespace rocks::net::test::net_game_rpc_diagnostics_tests_file {

using namespace net_game_rpc;

namespace {

struct Notes {
    Notes() noexcept : text(NetAllocator()), logs(NetAllocator()) {
        logs.infos = &text;
    }

    bool Has(StringView part) const noexcept {
        return test::Has(text.View(), part);
    }

    bool IsQuiet() const noexcept {
        return logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0 &&
               logs.replicationWarnings == 0;
    }

    String text;
    GameLogCounter logs;
};

struct Answer {
    StringView Rpcs(NetHost& host, StringView name) noexcept {
        text.Clear();
        CHECK(host.DescribeRpcs(name, text));
        return text.View();
    }

    StringView Object(NetHost& host, NetObjectId id) noexcept {
        text.Clear();
        StringBuilder<32> target(NetAllocator());
        CHECK(target.TryAppendFormat("#{}", id.Index()));
        CHECK(host.DescribeObject(target.View(), 0, text));
        return text.View();
    }

    StringBuilder<1024> text{NetAllocator()};
};

} // namespace

// 부른 쪽과 받은 쪽에서 같은 RPC를 물어본다. 객체에 남은 것도 두 쪽에서 보인다.
TEST(NetGameRpcDiagnostics_BothSidesCountEachRpc) {
    Notes notes;
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    const ObjectHandle mine = games.Remote(actor);
    for (int32 value = 0; value < 3; ++value) {
        games.Use(mine, value);
    }

    const NetObjectId id = games.server.Host().ServerReplication()->Find(actor);
    Answer answer;
    CHECK(Has(answer.Object(games.client.Host(), id), "RPCs to the server: epoch "));
    CHECK(Has(answer.text.View(), "next 3, 0 RpcActor::Use ("));
    CHECK(Has(answer.Rpcs(games.client.Host(), "RpcActor::Use"), "waiting on object #"));
    CHECK(Has(answer.text.View(), ": 3, the first "));
    games.Run(20);
    CHECK(bodies.count == 3);
    CHECK(Has(answer.Rpcs(games.client.Host(), "RpcActor::Use"), "called 3, 0 of them here"));
    CHECK(Has(answer.text.View(), "to connections: 3, confirmed 3"));
    CHECK(!Has(answer.text.View(), "waiting on object"));
    CHECK(Has(answer.Rpcs(games.server.Host(), "RpcActor::Use"), "received 3, ran 3"));
    CHECK(Has(answer.Rpcs(games.server.Host(), {}), "RpcActor::Use"));
    CHECK(Has(answer.Object(games.server.Host(), id), "RPCs from conn "));
    CHECK(Has(answer.text.View(), "expects 3, nothing"));
    CHECK(answer.Rpcs(games.server.Host(), "Door") ==
          "no RPC of this world starts with \"Door\"\n");

    // 서버에서 부른 Server RPC는 이쪽에서 돈다. 등록하지 않은 Actor의 것은 버린다.
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendUse(9); });
    CHECK(Has(answer.Rpcs(games.server.Host(), "RpcActor::Use"), "called 1, 1 of them here"));
    games.Run(5);
    CHECK((games.MetersAgree() && games.IsBalanced() && notes.IsQuiet()));
    CHECK(!notes.Has("RPC ")); // 로그는 꺼져 있다
}

// 부름과 실행이 한 줄씩 남는다. 도는 동안 켜고 끈다.
TEST(NetGameRpcDiagnostics_TheLogFollowsCalls) {
    Notes notes;
    SettingsTable settings;
    BodyLog bodies;
    Games games(&settings.fixture.Context());
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    const ObjectHandle mine = games.Remote(actor);
    settings.Set("net.debug.log_rpc", "true");
    games.Run(2);
    games.Use(mine, 7);
    CHECK(notes.Has("RPC called: RpcActor::Use, object #"));
    CHECK(notes.Has(", number 0, (amount: 7)"));
    games.Run(10);
    CHECK(notes.Has("RPC runs: RpcActor::Use, object #"));
    CHECK((notes.Has(", connection ") && bodies.count == 1));
    notes.text.Clear();
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendUse(9); });
    CHECK(notes.Has("RPC runs here: RpcActor::Use, object #"));

    settings.Set("net.debug.log_rpc", "false");
    games.Run(2);
    notes.text.Clear();
    games.Use(mine, 8);
    games.Run(10);
    CHECK((bodies.count == 3 && !notes.Has("RPC ")));
}

// 복제하지 않는 Actor와 소유하지 않은 Actor의 부름이다. 번호가 없으면 이쪽의 객체로 적는다.
TEST(NetGameRpcDiagnostics_TheLogSaysWhyCallsAreDropped) {
    Notes notes;
    notes.logs.expectedText = "was dropped";
    SettingsTable settings;
    settings.Set("net.debug.log_rpc", "true");
    Games games(&settings.fixture.Context());
    games.Join();
    const ObjectHandle other = games.SpawnFor({});
    games.Use(games.Remote(other), 1);
    CHECK(notes.Has("RPC call dropped (not_owner): RpcActor::Use, object #"));
    rules = &games.client.state;
    auto alone = games.client.Current()->SpawnActor<RpcActor>();
    REQUIRE(alone);
    games.Use(alone.Value(), 2);
    CHECK(notes.Has("RPC call dropped (no_object): RpcActor::Use, unregistered object "));
    CHECK((notes.logs.expected == 2 && notes.IsQuiet() && games.MetersAgree()));
}

// 등록을 기다리던 부름이다. 쥔 것과, 등록되지 못해 버린 까닭이 이어서 남는다.
TEST(NetGameRpcDiagnostics_TheLogFollowsHeldCalls) {
    for (const bool travels : {true, false}) {
        Notes notes;
        notes.logs.expectedText = "was dropped";
        SettingsTable settings;
        BodyLog bodies;
        Games games(&settings.fixture.Context());
        games.Join();
        settings.Set("net.debug.log_rpc", "true");
        games.Run(2);
        rules = &games.server.state;
        const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
        games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(4); });
        CHECK(notes.Has("RPC held: RpcActor::Shout, unregistered object "));
        if (travels) {
            CHECK(games.server.Open("Harbor"));
        } else {
            CHECK(games.server.Current()->DestroyActor(actor));
        }

        games.StepServer();
        CHECK(notes.Has(
            travels ? "RPC call dropped (world_ended): RpcActor::Shout, unregistered object "
                    : "RPC call dropped (not_registered): RpcActor::Shout, unregistered "
                      "object "));
        CHECK((bodies.count == 0 && notes.logs.expected == (travels ? 0 : 1) && notes.IsQuiet()));
    }
}

// 응답 없이 끝난 접속은 확정되지 않은 것을 적는다. 스스로 나간 접속은 적지 않는다.
TEST(NetGameRpcDiagnostics_LostSessionsNameWhatWasNotConfirmed) {
    constexpr StringView Server = "before it confirmed these reliable RPCs, ";
    constexpr StringView Client = "before the server confirmed these reliable RPCs, ";
    for (const bool lost : {true, false}) {
        Notes notes;
        BodyLog bodies;
        Games games;
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        const ObjectHandle mine = games.Remote(actor);
        games.Use(mine, 1);
        games.Use(mine, 2);
        games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(3); });
        if (lost) {
            // 한쪽씩 멈춘 것으로 둔다. 시각은 서버가 돌 때만 간다.
            for (uint32 frame = 0; frame < 15 * Second && games.server.Host().PlayerCount() != 0;
                 ++frame) {
                games.StepServer();
            }

            CHECK(games.server.Host().PlayerCount() == 0);
            CHECK((notes.Has(Server) && notes.Has("RpcActor::Shout")));
            CHECK(!notes.Has(Client));
            // 쌓인 것을 받은 뒤로 다시 잰다.
            for (uint32 frame = 0;
                 frame < 15 * Second && games.client.Host().State() != NetHostState::Offline;
                 ++frame) {
                games.Step();
            }

            CHECK(notes.Has(Client));
        } else {
            rules = &games.client.state;
            games.client.Host().Disconnect();
            games.ExpectClosed(NetCloseReason::Quit, false);
            CHECK((!notes.Has(Server) && !notes.Has(Client)));
        }
    }
}

// 본문이 도는 동안 콘솔이 하는 것을 물어본다. 도는 것과 돈 것은 줄에 없고, 남은 것만 있다.
TEST(NetGameRpcDiagnostics_BodiesCanAsk) {
    struct Asker {
        static void Ask(Object& object, void* user) noexcept {
            Asker& self = *static_cast<Asker*>(user);
            if (static_cast<RpcActor&>(object).lastAmount != 2) {
                return;
            }

            for (NetHost* host : {&self.games->server.Host(), &self.games->client.Host()}) {
                (void)self.answer.Rpcs(*host, {});
                (void)self.answer.Rpcs(*host, self.rpc);
                self.left += Has(self.answer.text.View(), ": 1, the first ") ? 1 : 0;
                (void)self.answer.Object(*host, self.id);
                self.shown += Has(self.answer.text.View(), self.expected) ? 1 : 0;
            }
        }

        Games* games;
        NetObjectId id{};
        StringView rpc{};
        StringView expected{};
        uint32 left = 0;
        uint32 shown = 0;
        Answer answer{};
    };

    Notes notes;
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    const ObjectHandle mine = games.Remote(actor);
    Asker asker{.games = &games, .id = games.server.Host().ServerReplication()->Find(actor)};
    bodies.react = &Asker::Ask;
    bodies.user = &asker;
    asker.rpc = "RpcActor::Use";
    asker.expected = "expects 3, 2 RpcActor::Use (";
    for (int32 value = 1; value <= 3; ++value) {
        games.Use(mine, value);
    }

    // 서버가 돌릴 때 클라이언트의 줄에는 확정되지 않은 셋이 남아 있을 수 있다.
    CHECK(games.RunUntil([&]() noexcept { return bodies.count == 3; }));
    CHECK((asker.left >= 1 && asker.shown == 1));

    asker.left = asker.shown = 0;
    asker.rpc = "RpcActor::Shout";
    asker.expected = "RPCs from the server: expects 3, 2 RpcActor::Shout (";
    games.Tell(actor, [](RpcActor& value) noexcept {
        for (int32 amount = 1; amount <= 3; ++amount) {
            value.SendShout(amount);
        }
    });
    CHECK(games.RunUntil([&]() noexcept { return bodies.count == 6; }));
    CHECK((asker.left >= 1 && asker.shown == 1));
    games.Run(20);
    CHECK((games.MetersAgree() && games.IsBalanced() && notes.IsQuiet()));
}

// 나갔다가 다시 들어오면 복제의 번호는 같다. 로그에는 net.conns의 새 번호가 남는다.
TEST(NetGameRpcDiagnostics_TheLogShowsTheNumberOfTheSession) {
    Notes notes;
    SettingsTable settings;
    BodyLog bodies;
    Games games(&settings.fixture.Context());
    games.Join();
    rules = &games.client.state;
    games.client.Host().Disconnect();
    games.ExpectClosed(NetCloseReason::Quit, false);
    games.Connect();
    REQUIRE(games.RunUntil([&]() noexcept {
        return games.server.state.starts == 2 &&
               games.client.Host().State() == NetHostState::Started &&
               games.client.Current()->State() == WorldState::Playing;
    }));
    const ObjectHandle actor = games.SpawnOwned();
    const ObjectHandle mine = games.Remote(actor);
    settings.Set("net.debug.log_rpc", "true");
    games.Run(2);
    games.Use(mine, 7);
    games.Run(10);
    REQUIRE(bodies.count == 1);
    const NetServerReplication& replication = *games.server.Host().ServerReplication();
    const uint32 link = games.server.Host().ReplicationLinkOf(bodies.connection);
    REQUIRE((link != 0 && link != bodies.connection));
    CHECK(replication.LogNumberOf(link) == bodies.connection);
    StringBuilder<64> expected(NetAllocator());
    expected.AppendFormat(", connection {}, number 0, (amount: 7)", bodies.connection);
    CHECK(notes.Has(expected.View()));
}

} // namespace rocks::net::test::net_game_rpc_diagnostics_tests_file
