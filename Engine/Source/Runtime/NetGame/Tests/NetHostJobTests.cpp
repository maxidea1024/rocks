#include "NetGameRpcTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTransport/Tests/NetJobTestSupport.h>
#include <TestSupport/Test.h>
#include <string.h>

// 서버의 호스트에서 끝점까지 이은 채로, 연결의 작업을 어떤 순서와 worker와 스레드로 돌려도 같은지
// 보는 시험이다(Docs/Design/GameNetworking 7.42절).
namespace rocks::net::test::net_host_job_tests_file {

using namespace net_game_rpc;

namespace {

constexpr uint32 Peers = 6;
constexpr uint32 Actors = 10;
constexpr uint32 Modes = 4;
constexpr usize LargeBytes = 6'000;

void SetMode(NetJobRunner& jobs, uint32 mode) noexcept {
    if (mode == 1 || mode == 2) {
        jobs.SetShuffled(mode * 104'729, mode * 3);
    } else if (mode == 3) {
        jobs.SetElsewhere();
    } else {
        jobs.SetSerial();
    }
}

// 한 실행에서 견줄 것이다.
struct Outcome {
    uint64 bodies = 0;
    uint64 stats = 0;
    uint64 hostStats = 0;
    uint64 events = 0;
    usize bodyBytes = 0;
    String log{NetAllocator()};
    String gameLog{NetAllocator()};
};

// 서버 하나에 접속자 여섯이다. 상태와 RPC와 큰 RPC가 함께 나가고 패킷을 잃는다.
struct Hall {
    Hall(uint32 mode, Outcome& outcome) noexcept
        : table(NetMode::DedicatedServer), logs(NetAllocator()), out(outcome) {
        logs.infos = &outcome.log;
        logs.transcript = &outcome.gameLog;
        settings.Set("net.capture.ring_bytes", "262144");
        settings.Set("net.debug.checksum", "3");
        settings.Set("net.debug.record_guards", "true");
        settings.Set("net.server.port", "7777");
        table.config.settings = &settings.fixture.Context();
        REQUIRE(table.Start());
        outcome.log.Clear(); // 시작하는 데 걸린 시간이 적혔다
        originNs = table.network.NowNs();
        SetMode(Endpoint().Jobs(), mode);
        for (uint32 at = 0; at < Peers; ++at) {
            table.Connect(peers[at]);
#if ROCKS_WITH_NET_SIMULATION
            NetConditionSimulator* line = peers[at].session.Endpoint().Simulator();
            REQUIRE(line != nullptr);
            line->SetSeed(at + 1);
            line->SetConditions(NetSimulationPresetConditions(NetSimulationPreset::Mobile));
#endif
            for (uint32 frame = 0; frame < 5 * Second && peers[at].started == 0; ++frame) {
                Step();
            }

            REQUIRE(peers[at].started == 1);
        }

        for (uint32 at = 0; at < Actors; ++at) {
            callers[at] = SpawnReplicated<RpcActor>(table, ControllerAt(table, at % Peers));
            scores[at] = SpawnReplicated(table);
        }
    }

    NetEndpoint& Endpoint() noexcept {
        return table.Host().ServerSession()->Endpoint();
    }

    // 접속자는 서버의 frame 뒤에 받고 보낸다.
    void Step() noexcept {
        table.Step();
        if (isDeaf) {
            return;
        }

        for (PeerClient& peer : peers) {
            table.StepPeer(peer);
        }
    }

    // 무작위로 바꾸고 부르며 돈다.
    void Play(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            for (uint32 change = random.NextUInt32Below(4); change != 0; --change) {
                SetScore(*table.Current(), scores[random.NextUInt32Below(Actors)], ++turn);
            }

            Call();
            Step();
        }
    }

    void Call() noexcept {
        const int32 amount = ++turn;
        const uint32 kind = random.NextUInt32Below(16);
        const ObjectHandle actor = callers[random.NextUInt32Below(Actors)];
        CHECK(table.Current()->With<RpcActor>(actor, [&](RpcActor& value) noexcept {
            if (kind < 4) {
                value.SendShout(amount);
            } else if (kind < 8) {
                value.SendFlash();
            } else if (kind < 11) {
                value.SendTell(amount);
            } else if (kind == 11) {
                Array<uint8> bytes(NetAllocator());
                CHECK(bytes.TryResize(LargeBytes));
                value.SendSpread(amount, bytes);
            }
        }));
    }

    // 지금 있는 연결들의 것을 outcome에 더한다.
    void Note() noexcept {
        Endpoint().ForEachConnection([&](NetConnection& connection) noexcept {
            out.stats = DigestStats(connection.Stats(), out.stats * 31 + connection.Id());
            out.events = DigestEvents(connection.Events(), originNs, out.events);
#if ROCKS_WITH_NET_CAPTURE
            const NetCaptureRing& ring = connection.Capture();
            CHECK(ring.Count() != 0);
            for (uint32 index = 0; index < ring.Count(); ++index) {
                const NetCapturedPacket packet = ring.At(index);
                // 첫 패킷의 접속 답에는 서버가 새로 뽑은 값이 있다.
                if (packet.direction != NetCaptureDirection::Sent || packet.number == 0) {
                    continue;
                }

                out.bodyBytes += packet.body.Size();
                for (const uint8 byte : packet.body) {
                    out.bodies = out.bodies * 1'099'511'628'211 + byte + 1;
                }
            }
#endif
        });
        const NetStatBlock& host = Endpoint().Stats().Host();
        for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
            const NetStat& stat = NetStatRegistry::At(index);
            if (stat.Scope() == NetStatScope::Host && stat.Kind() == NetStatKind::Counter) {
                out.hostStats = out.hostStats * 31 + host.Total(stat);
            }
        }
    }

    SettingsTable settings;
    Table table;
    GameLogCounter logs;
    Outcome& out;
    PeerClient peers[Peers];
    ObjectHandle callers[Actors];
    ObjectHandle scores[Actors];
    RandomStream random{2'026};
    uint64 originNs = 0;
    int32 turn = 0;
    // 접속자들이 듣지도 보내지도 않는다. 서버가 보낸 것이 모두 가는 중으로 남는다.
    bool isDeaf = false;
};

} // namespace

// 상태와 RPC를 싣고 가는 중인 연결 셋이 세 길로 한 송신에서 끝난다. 그 앞뒤의 패킷과 통계와 이력과
// 로그가 어느 방식에서나 같고, 나머지 접속자는 그대로 이어진다.
TEST(NetHostJobs_EveryModeSendsTheSamePackets) {
    Outcome outcomes[Modes];
    for (uint32 mode = 0; mode < Modes; ++mode) {
        Outcome& outcome = outcomes[mode];
        auto made = UniquePtr<Hall>::TryMake(NetAllocator(), mode, outcome);
        REQUIRE(made);
        Hall& hall = *made.Value();
        hall.Play(3 * Second);
        hall.Note();

        NetEndpoint& endpoint = hall.Endpoint();
        uint32 ids[Peers] = {};
        uint32 count = 0;
        endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
            REQUIRE(count < Peers);
            ids[count++] = connection.Id();
        });
        REQUIRE(count == Peers);
        // 듣지 않게 해야 번호를 바꾼 뒤에 ACK가 오지 않는다.
        hall.isDeaf = true;
        hall.Play(8);
        endpoint.FindConnection(ids[1])->Close(NetCloseReason::Kicked);
        hall.Play(2);
        CHECK(endpoint.ConnectionCount() == Peers);
        net::detail::NetConnectionTestAccess::UseUpNumbers(*endpoint.FindConnection(ids[3]));
        net::detail::NetConnectionTestAccess::BreakSealing(*endpoint.FindConnection(ids[4]));
        // 셋 모두 보낼 것이 있어야 봉인하다 실패한다.
        SetScore(*hall.table.Current(), hall.scores[0], ++hall.turn);
        hall.Play(1);
        CHECK(endpoint.ConnectionCount() == Peers - 3);
        for (uint32 age = 0; age < 3; ++age) {
            const NetClosedConnection* closed = endpoint.ClosedConnection(age);
            REQUIRE(closed != nullptr);
            // 가장 나중에 끝난 것부터다.
            CHECK(closed->id == ids[age == 0 ? 4 : age == 1 ? 3 : 1]);
            CHECK(closed->reason ==
                  (age == 2 ? NetCloseReason::Kicked : NetCloseReason::InternalError));
            outcome.events = DigestEvents(closed->events, hall.originNs, outcome.events);
            outcome.stats = outcome.stats * 31 + closed->sentBytes;
        }

        hall.isDeaf = false;
        hall.Play(2 * Second);
        CHECK((hall.table.state.logouts == 3 && hall.table.Host().PlayerCount() == Peers - 3));
        hall.Note();
        CHECK(endpoint.ConnectionCount() == Peers - 3);
        // 센 것이 모두 합쳐졌다. 부른 것은 나갔거나, 버렸거나, 아직 기다린다.
        const NetStatBlock& stats = endpoint.Stats().Host();
        CHECK(Games::MeterAgrees(hall.table.Host().ServerReplication()->RpcMeter(), stats));
        CHECK((stats.Total(StatRpcConfirmed) > 100 && stats.Total(StatRpcUnreliableSent) > 50));
        CHECK(hall.logs.replicationErrors == 0);

        const Outcome& first = outcomes[0];
        CHECK((outcome.bodyBytes > 100'000 && outcome.bodyBytes == first.bodyBytes));
        CHECK((outcome.bodies == first.bodies && outcome.stats == first.stats));
        CHECK((outcome.hostStats == first.hostStats && outcome.events == first.events));
        CHECK((!outcome.log.IsEmpty() && outcome.log.View() == first.log.View()));
        CHECK(outcome.gameLog.View() == first.gameLog.View());
    }
}

} // namespace rocks::net::test::net_host_job_tests_file
