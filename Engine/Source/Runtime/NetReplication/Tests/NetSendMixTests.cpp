#include "NetSendLineTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 여러 가지를 섞은 좁은 회선이다(Docs/Design/GameNetworking 7.18절). 무엇도 굶지 않고, 끝나면
// 양쪽이 같다.
namespace rocks::net::test {
namespace net_send_mix_tests_file {

// 신뢰 RPC가 수십 개 쌓인 객체 둘이 나머지를 막지 않고, 저마다의 순서로 모두 간다.
TEST(NetSendMix_StackedCallsShareWithTheRest) {
    ReplicationTypes types;
    for (const uint32 gap : {1u, 2u, 3u}) {
        SendLine line(types, {.gap = gap});
        const usize first = line.Add();
        const usize second = line.Add();
        for (uint32 count = 0; count < 50; ++count) {
            (void)line.Add({.bytes = 40});
        }

        line.Settle();
        for (uint32 calls = 0; calls < 40; ++calls) {
            line.Call(first, 300);
            line.Call(second, 300);
        }

        const uint32 before = line.packets;
        uint32 firstDone = 0;
        uint32 secondDone = 0;
        while ((firstDone == 0 || secondDone == 0) && line.packets - before < 400) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            line.Step();
            firstDone = firstDone == 0 && line.Heard(first) == 40 ? line.packets : firstDone;
            secondDone = secondDone == 0 && line.Heard(second) == 40 ? line.packets : secondDone;
        }

        // 나머지는 세 패킷 남짓이면 한 바퀴다. 상태가 자리를 채워 RPC가 여덟 번 이어서 남으면 그
        // 객체는 메시지로 간다(8.15절).
        uint32 worst = 0;
        for (usize at = 2; at < line.Count(); ++at) {
            const uint32 mine = line.WaitedPackets(at);
            worst = mine > worst ? mine : worst;
        }

        printf("  gap %u: 80 calls took %u and %u packets, the rest waited at most %u\n", gap,
               firstDone - before, secondDone - before, worst);
        CHECK((firstDone != 0 && secondDone != 0 && worst <= 12 && line.large <= 2));
    }
}

// 작은 것이 패킷의 항목 수를 넘는다. 남은 것은 다음 패킷에 간다.
TEST(NetSendMix_PacketsHoldALimitedNumberOfItems) {
    ReplicationTypes types;
    SendLine line(types);
    for (uint32 count = 0; count < 900; ++count) {
        (void)line.Add();
    }

    line.Settle();
    for (usize at = 0; at < line.Count(); ++at) {
        line.Destroy(at);
    }

    usize most = 0;
    uint32 steps = 0;
    do {
        line.Step();
        most = line.stateItems > most ? line.stateItems : most;
    } while (line.packet.more && ++steps < 20);

    CHECK((most == NetMaxPacketItems && steps == 3));
    for (usize at = 0; at < line.Count(); ++at) {
        CHECK(line.IsGone(at));
    }
}

// 서버가 연결을 도는 차례가 달라도 연결마다의 패킷은 같다.
TEST(NetSendMix_PacketsDoNotDependOnTheOtherConnections) {
    ReplicationTypes types;
    constexpr uint32 Passes = 40;
    uint32 sums[2][2][Passes] = {};
    for (uint32 run = 0; run < 2; ++run) {
        RpcEventBed bed(types, {.clients = 2});
        Array<RpcEventBed::Object> objects(types.allocator);
        for (int32 count = 0; count < 120; ++count) {
            CHECK(objects.TryPushBack(bed.Add({.owner = count % 5 == 0 ? count % 2 : -1,
                                               .filter = NetObjectFilter::Spatial,
                                               .sync = false})));
            const uint32 index = objects[static_cast<usize>(count)].id.Index();
            bed.server.replication.Interest().SetRange(index, 1'000.0, true);
            bed.server.replication.Interest().SetRoot(index, index);
            CHECK(
                bed.server.replication.Interest().SetPlace(index, {count * 8.0, 0.0, 0.0}, false));
        }

        for (uint32 at = 0; at < 2; ++at) {
            const Vec3d views[] = {{at * 900.0, 0.0, 0.0}};
            bed.server.replication.Interest().SetViews(bed.Connection(at), views);
        }

        for (uint32 pass = 0; pass < Passes; ++pass) {
            for (usize at = 0; at < objects.Size(); ++at) {
                if ((at + pass) % 3 == 0) {
                    CHECK(bed.Server(objects[at]).score != -1);
                    bed.Server(objects[at]).score = static_cast<int32>(pass * 1'000 + at);
                    bed.server.Mark(objects[at].root.Handle(), "score");
                }
            }

            if (pass % 4 == 0) {
                bed.Server(objects[pass]).SendTell(static_cast<int32>(pass));
            }

            bed.Pass();
            // 패스마다 두 패킷까지다. 두 연결의 패킷을 번갈아 쓰기도 한다.
            TestPacket packets[2][2];
            const uint32 orders[3][4] = {{0, 0, 1, 1}, {1, 1, 0, 0}, {0, 1, 0, 1}};
            uint32 made[2] = {};
            for (const uint32 at : orders[run == 0 ? 0 : 1 + pass % 2]) {
                TestPacket& packet = packets[at][made[at]++];
                bed.Write(packet, at, 200);
                for (usize byte = 0; byte < packet.bytes; ++byte) {
                    sums[run][at][pass] = sums[run][at][pass] * 16'777'619u + packet.body[byte] + 1;
                }
            }

            for (uint32 at = 0; at < 2; ++at) {
                for (uint32 number = 0; number < 2; ++number) {
                    if (packets[at][number].bytes != 0) {
                        const bool arrived = (pass + at + number) % 7 != 0;
                        CHECK((!arrived || bed.Read(packets[at][number], at) == ErrorCode::None));
                        bed.Resolve(packets[at][number], arrived, at);
                    }
                }
            }
        }
    }

    for (uint32 at = 0; at < 2; ++at) {
        for (uint32 pass = 0; pass < Passes; ++pass) {
            CHECK((sums[0][at][pass] == sums[1][at][pass] && sums[0][at][pass] != 0));
        }
    }
}

// 반드시 받아야 할 것이 그룹이나 소유에 막히면 연결마다 한 번 알린다.
TEST(NetSendMix_RequiredObjectsBehindAGateAreTold) {
    ReplicationTypes types;
    for (uint32 way = 0; way < 6; ++way) {
        LogCounter logs(types.allocator);
        SendLine line(types);
        NetServerReplication& replication = line.Server();
        const uint32 connection = line.bed.Connection();
        auto group = replication.AddGroup("Hidden");
        REQUIRE(group);
        const usize plain = line.Add();
        const usize hidden = line.Add({.filter = NetObjectFilter::OwnerOnly});
        line.Step();
        line.Step();
        CHECK(logs.warnings == 0);
        usize told = hidden;
        if (way == 0) {
            const NetObjectId targets[] = {line.At(hidden).id};
            replication.SetViewTargets(connection, targets);
        } else if (way == 1) {
            told = line.Add({.filter = NetObjectFilter::OwnerOnly, .required = NetRequired::All});
        } else if (way == 2) {
            CHECK(replication.SetController(line.At(hidden).id, connection));
        } else if (way == 3) {
            told = plain;
            CHECK(replication.SetController(line.At(plain).id, connection));
            line.Step();
            CHECK(logs.warnings == 0);
            CHECK(replication.SetObjectGroup(line.At(plain).id, group.Value()));
        } else if (way == 4) {
            // 소유하면 받는다.
            CHECK(replication.SetOwner(line.At(hidden).id, connection));
            CHECK(replication.SetController(line.At(hidden).id, connection));
        } else {
            told = line.Add({.required = NetRequired::Owner});
            CHECK(replication.SetObjectGroup(line.At(told).id, group.Value())); // 주인이 없다
        }

        line.Step();
        line.Step();
        CHECK(logs.warnings == (way < 4 ? 1u : 0u));
        CHECK(replication.IsRequiredFor(connection, line.At(told).id) == (way != 5));
        // 다시 막혀도 되풀이하지 않는다.
        const NetObjectId again[] = {line.At(plain).id, line.At(hidden).id};
        replication.SetViewTargets(connection, again);
        line.Step();
        CHECK(logs.warnings == (way == 4 ? 0u : 1u));
        CHECK(logs.errors == 0);
    }
}

// 크기와 주기와 종류를 섞는다. 한 번 부탁한 것은 정한 패킷 안에 가고, 매 패스 바뀌는 필수 객체도
// 멈추지 않는다. 손실이 있어도 끝나면 양쪽이 같다.
TEST(NetSendMix_NothingStarves) {
    ReplicationTypes types;
    uint32 longest = 0;
    uint32 slowest = 0;
    for (uint64 seed = 1; seed <= 60; ++seed) {
        RandomStream random(seed);
        const auto pick = [&](int32 low, int32 high) noexcept {
            return random.NextInt32InRange(low, high);
        };
        const bool loses = seed % 2 == 0;
        SendLine line(types, {.gap = static_cast<uint32>(pick(1, 3)),
                              .packets = static_cast<uint32>(pick(1, 2)),
                              .lag = static_cast<uint32>(loses ? pick(1, 4) : pick(0, 2)),
                              .loss = loses ? 0.1 * pick(1, 3) : 0.0,
                              .seed = seed});
        const usize required = static_cast<usize>(pick(1, 5));
        for (usize at = 0; at < required; ++at) {
            (void)line.Add(
                {.bytes = static_cast<usize>(pick(0, 400)), .required = NetRequired::All});
        }

        const usize busy = static_cast<usize>(pick(0, 8));
        for (usize at = 0; at < busy; ++at) {
            (void)line.Add({.bytes = static_cast<usize>(pick(0, 300)),
                            .schedule = {.minInterval = static_cast<uint8>(pick(1, 4))}});
        }

        line.Settle();
        const usize tells = static_cast<usize>(pick(0, 2)) * static_cast<usize>(pick(50, 400));
        const auto touch = [&]() noexcept {
            for (usize at = 0; at < required + busy; ++at) {
                line.Touch(at);
            }

            if (tells != 0 && line.told < 2'000) {
                line.Tell(tells);
            }

            line.Step();
        };
        for (uint32 round = 0; round < 6; ++round) {
            // 큰 레코드, 큰 RPC, 봉인한 파괴 가운데 하나씩이다.
            const usize crate = line.Add({.bytes = static_cast<usize>(pick(100, 1'060))});
            const usize caller = static_cast<usize>(pick(0, static_cast<int32>(required) - 1));
            const usize heard = line.Heard(caller);
            line.Call(caller, static_cast<usize>(pick(10, 1'040)));
            const usize bomb = line.Add();
            line.Call(bomb, static_cast<usize>(pick(10, 1'000)));
            if (pick(0, 1) == 0) {
                touch();
            }

            line.Destroy(bomb);
            const uint32 before = line.packets;
            // 한 번도 가지 않은 채 없앤 것은 생기지 않으므로 없어졌는지만 본다.
            while (!(line.HasArrived(crate) && line.Heard(caller) > heard && line.IsGone(bomb) &&
                     line.Server().RecordState(line.bed.Connection(), line.At(bomb).id) ==
                         NetRecordState::None) &&
                   line.packets - before < 200) {
                touch();
            }

            const uint32 took = line.packets - before;
            longest = took > longest ? took : longest;
            // 나머지 아홉이 미룬 차례에 하나씩 간다. 그 차례는 두 패킷에 한 번이고 세 종류를 돈다.
            CHECK(took < (loses ? 80u : 9 * 6 + 2u));
            line.Destroy(crate);
        }

        for (usize at = 0; at < required; ++at) {
            const uint32 mine = line.WaitedPackets(at);
            slowest = mine > slowest ? mine : slowest;
            CHECK(mine <= (loses ? 40u : 12u));
        }

        Array<NetObjectId> ids(types.allocator);
        for (usize at = 0; at < required + busy; ++at) {
            CHECK(ids.TryPushBack(line.At(at).id));
        }

        line.line.loss = 0.0;
        for (uint32 pass = 0; pass < 60; ++pass) {
            line.Step();
        }

        CHECK(line.Server().IsSettled(line.bed.Connection()));
        CHECK(HasConverged(line.bed.server, line.bed.Client(), line.bed.Connection(), ids.View()));
    }

    printf("  the slowest event took %u packets, a required object waited at most %u\n", longest,
           slowest);
}

} // namespace net_send_mix_tests_file
} // namespace rocks::net::test
