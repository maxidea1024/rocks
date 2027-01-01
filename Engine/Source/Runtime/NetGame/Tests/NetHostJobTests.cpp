#include "NetGameRpcTestSupport.h"
#include "NetWorldFilterTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTransport/Tests/NetJobTestSupport.h>
#include <Platform/FloatingPointEnvironment.h>
#include <TestSupport/Test.h>
#include <string.h>

// 서버의 호스트에서 끝점까지 이은 채로, 연결의 작업을 어떤 순서와 worker와 스레드로 돌려도 같은지
// 보는 시험이다(Docs/Design/GameNetworking 7.42절).
namespace rocks::net::test::net_host_job_tests_file {

using namespace net_game_rpc;

namespace {

constexpr uint32 Peers = 6;
constexpr uint32 Actors = 10;
// 0은 번호 순, 1과 2는 섞은 순서, 3은 다른 스레드, 4는 엔진의 worker다.
constexpr uint32 Modes = 5;
constexpr usize LargeBytes = 6'000;

void SetMode(NetJobRunner& jobs, uint32 mode) noexcept {
    if (mode == 1 || mode == 2) {
        jobs.SetShuffled(mode * 104'729, mode * 3);
    } else if (mode == 3) {
        jobs.SetElsewhere();
    } else if (mode == 4) {
        jobs.SetParallel();
    } else {
        jobs.SetSerial();
    }
}

// 접속자와 객체마다 다른 무게다. 작업이 여러 스레드에서 부른다.
class Weights final : public NetPrioritizer {
public:
    double Weigh(const NetFilterConnection& connection,
                 const NetPriorityObject& object) const noexcept override {
        return object.engineWeight *
               (1.0 + (connection.connectionId + object.object.filterData) % 3);
    }
};

// 두 값으로 답하는 필터다. 이것도 작업이 여러 스레드에서 부른다.
class Mixed final : public NetFilter {
public:
    bool Allows(const NetFilterConnection& connection,
                const NetFilterObject& object) const noexcept override {
        return (connection.filterData + object.filterData) % 3 != 0;
    }

    uint32 SlicePasses() const noexcept override {
        return 2;
    }

    bool UsesLeaveDelay() const noexcept override {
        return true;
    }
};

// 필터를 쓰는 Actor다.
void SpawnFiltered(Table& table, StringView filter, uint32 data) noexcept {
    World& world = *table.Current();
    auto name = table.engine->Names().TryIntern(filter);
    auto made = world.SpawnActor(PlacedType());
    REQUIRE((name && made));
    CHECK(SetActorFilter(world, made.Value(), NetFilterKind::Custom, name.Value()));
    CHECK(SetActorFilterData(world, made.Value(), data));
    CHECK(world.With<Actor>(made.Value(),
                            [](Actor& value) noexcept { return value.SetReplicated(true); }));
}

// 한 실행에서 견줄 것이다.
struct Outcome {
    uint64 bodies = 0;
    uint64 stats = 0;
    uint64 hostStats = 0;
    uint64 events = 0;
    usize bodyBytes = 0;
    usize noteBytes = 0;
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
        table.Host().SetPrioritizer(&weights);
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

        auto name = table.engine->Names().TryIntern("Mixed");
        REQUIRE((name && table.Host().AddFilter(name.Value(), mixed)));
        for (uint32 at = 0; at < Actors; ++at) {
            SpawnFiltered(table, "Mixed", at);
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

            if (random.NextUInt32Below(4) == 0) {
                Refilter();
            }

            Call();
            Step();
        }
    }

    // 접속자 하나가 볼 것을 바꾼다. 끝난 접속자면 아무 일도 없다.
    void Refilter() noexcept {
        const uint32 chosen = random.NextUInt32Below(Peers);
        const uint32 data = random.NextUInt32Below(3);
        uint32 at = 0;
        uint32 id = 0;
        Endpoint().ForEachConnection([&](NetConnection& connection) noexcept {
            id = at++ == chosen ? connection.Id() : id;
        });
        (void)table.Host().SetFilterData(id, data);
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

                CHECK(!packet.isNotesCut);
                out.noteBytes += packet.notes.Size();
                for (const uint8 byte : packet.notes) {
                    out.bodies = out.bodies * 1'099'511'628'211 + byte + 1;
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
    Weights weights;
    Mixed mixed;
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
#if ROCKS_WITH_NET_CAPTURE
        CHECK((outcome.noteBytes > 10'000 && outcome.noteBytes == first.noteBytes));
#endif
        CHECK((outcome.bodies == first.bodies && outcome.stats == first.stats));
        CHECK((outcome.hostStats == first.hostStats && outcome.events == first.events));
        CHECK((!outcome.log.IsEmpty() && outcome.log.View() == first.log.View()));
        CHECK(outcome.gameLog.View() == first.gameLog.View());
    }
}

namespace {

// 부른 스레드를 적는다. meeting이 있으면 모두 모일 때까지 저마다 한 번 기다린다.
class Witness final : public NetPrioritizer, public NetFilter {
public:
    explicit Witness(uint32 together) noexcept : meeting_(together) {
    }

    double Weigh(const NetFilterConnection&,
                 const NetPriorityObject& object) const noexcept override {
        See();
        return object.engineWeight;
    }

    bool Allows(const NetFilterConnection&, const NetFilterObject&) const noexcept override {
        See();
        return true;
    }

    mutable uint32 calls = 0;
    mutable uint32 away = 0;
    mutable uint32 missed = 0;
    bool isMeeting = false;

private:
    void See() const noexcept {
        thread_local const Witness* waited = nullptr;
        platform::AtomicFetchAdd(&calls, 1u);
        if (platform::CurrentThreadId() != home_) {
            platform::AtomicFetchAdd(&away, 1u);
        }

        if (isMeeting && waited != this) {
            waited = this;
            platform::AtomicFetchAdd(&missed, meeting_.Join() ? 0u : 1u);
        }
    }

    mutable NetJobMeeting meeting_;
    uint64 home_ = platform::CurrentThreadId();
};

} // namespace

// 엔진의 worker가 접속자마다의 판정과 쓰기를 정말 함께 한다. 설정을 끄거나 worker가 모두 잡혀
// 있으면 게임 스레드가 모두 하고, 그동안에도 접속자는 받는다. 한 송신이 끝나면 worker를 쥐고 있지
// 않는다.
TEST(NetHostJobs_TheEngineWorkersShareTheConnections) {
    constexpr uint32 Together = 3;
    Witness writing(Together);
    Witness judging(Together);
    SettingsTable settings;
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    table.config.gcWorkers = Together - 1;
    REQUIRE(table.Start());
    for (uint32 at = 0; at < Together; ++at) {
        (void)table.Join(at);
    }

    REQUIRE(table.RunUntil([&]() noexcept {
        return table.peers[0].started + table.peers[1].started + table.peers[2].started == Together;
    }));
    const ObjectHandle score = SpawnReplicated(table);
    table.Run(5);
    auto name = table.engine->Names().TryIntern("Judging");
    REQUIRE((name && table.Host().AddFilter(name.Value(), judging)));
    // 접속자 하나를 맡은 스레드는 다른 둘이 들어올 때까지 나가지 않는다.
    judging.isMeeting = true;
    writing.isMeeting = true;
    SpawnFiltered(table, "Judging", 1);
    table.Host().SetPrioritizer(&writing);
    NetEndpoint& endpoint = table.Host().ServerSession()->Endpoint();
    int32 turn = 0;
    const auto play = [&]() noexcept {
        const uint32 written = writing.calls;
        const uint32 judged = judging.calls;
        uint32 frames[Together] = {};
        for (uint32 at = 0; at < Together; ++at) {
            frames[at] = table.peers[at].frames;
        }

        writing.away = 0;
        judging.away = 0;
        SetScore(*table.Current(), score, ++turn);
        table.Run(5);
        bool isHeard = writing.calls >= written + Together && judging.calls >= judged + Together;
        for (uint32 at = 0; at < Together; ++at) {
            isHeard = isHeard && table.peers[at].frames > frames[at];
        }

        return isHeard && endpoint.Jobs().WorkerCount() == 1;
    };
    CHECK(play());
    writing.isMeeting = false;
    judging.isMeeting = false;
    CHECK((writing.missed == 0 && writing.away >= Together - 1));
    CHECK((judging.missed == 0 && judging.away >= Together - 1));
    const NetStatBlock& stats = endpoint.Stats().Host();
    CHECK(stats.Distribution(StatTickWorkers).maximum == Together);
    CHECK(stats.Distribution(StatTickWriteWorkMs).sum > 0.0);
    CHECK(stats.Distribution(StatTickJudgeWorkMs).sum > 0.0);
    CHECK(stats.Distribution(StatTickApplyWorkMs).sum > 0.0);
    CHECK(stats.Distribution(StatTickPrepareWorkMs).sum > 0.0);
    CHECK(stats.Distribution(StatTickCaptureWorkMs).sum > 0.0);
    const auto offered = [&]() noexcept {
        return table.Host().ServerReplication()->LastCapture().offered;
    };
    CHECK(offered() == Together);

    settings.Set("net.send.parallel", "false");
    CHECK((play() && writing.away == 0 && judging.away == 0 && offered() == 1));

    // 무엇인가가 게임 스레드의 부동소수점 환경을 바꿔 놓았다. 게임은 계속되고 통계로 드러난다.
    CHECK(stats.Total(StatTickRepaired) == 0);
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    platform::detail::WriteFloatingPointControl(usual | platform::detail::FlushToZeroBit());
    const bool isPlayed = play();
    platform::detail::WriteFloatingPointControl(usual);
    CHECK((isPlayed && stats.Total(StatTickRepaired) >= 3)); // 담고 판정하고 쓴다
    settings.Set("net.send.parallel", "true");
    {
        const NetBusyWorkers busy(*table.Current()->GcScheduler());
        CHECK((play() && writing.away == 0 && judging.away == 0));
    }

    // World가 바뀌는 동안의 송신에는 worker가 없다.
    REQUIRE(table.Open("Arena"));
    CHECK(endpoint.Jobs().WorkerCount() == 1);
    table.Run(5);
    CHECK(endpoint.Jobs().WorkerCount() == 1);
    table.Host().SetPrioritizer(nullptr);
    table.Host().RemoveFilter(name.Value());
}

} // namespace rocks::net::test::net_host_job_tests_file
