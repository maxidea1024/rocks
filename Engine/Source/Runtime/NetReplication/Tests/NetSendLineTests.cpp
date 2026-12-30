#include "NetSendLineTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 좁은 회선에서 무엇이 언제 가는지다(Docs/Design/GameNetworking 7.18절). 자기 Pawn은 언제나 자주
// 가고, 큰 것과 낮은 것도 정한 패킷 안에 간다.
namespace rocks::net::test {
namespace net_send_line_tests_file {

constexpr LineObjectDesc Pawn{.owner = 0, .controller = 0};
constexpr uint32 Gaps[] = {1, 2, 3};

// at이 패킷 limit개 안에 도착하는지다. 패스마다 always를 바꾼다.
bool ArrivesIn(SendLine& line, usize at, uint32 limit, Span<const usize> always) noexcept {
    const uint32 before = line.packets;
    while (!line.HasArrived(at)) {
        for (const usize busy : always) {
            line.Touch(busy);
        }

        line.Step();
        if (line.packets - before > limit) {
            printf("  %u packets were not enough\n", limit);
            return false;
        }
    }

    return true;
}

// 매 패스 바뀌는 자기 Pawn이 있어도 패킷을 거의 채우는 생성 레코드가 간다.
TEST(NetSendLine_LargeCreatesShareTheLineWithThePawn) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    for (const uint32 gap : Gaps) {
        for (const usize bytes : {900u, 960u, 1'020u, 1'060u}) {
            SendLine line(types, {.gap = gap});
            const usize pawn = line.Add(Pawn);
            line.Settle();
            const usize crate = line.Add({.bytes = bytes});
            CHECK(ArrivesIn(line, crate, 3, Span<const usize>(&pawn, 1)));
            CHECK((line.WaitedPackets(pawn) <= 2 && line.large == 0));
        }
    }

    CHECK(logs.errors == 0);
}

// 큰 신뢰 RPC를 부르고 바로 없앤 객체도 RPC가 돈 뒤에 없어진다.
TEST(NetSendLine_SealedDestroysArrive) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        for (const usize bytes : {600u, 1'000u}) {
            SendLine line(types, {.gap = gap});
            const usize pawn = line.Add(Pawn);
            const usize bomb = line.Add();
            // 나머지가 언제나 패킷보다 많다.
            Array<usize> rest(types.allocator);
            for (uint32 count = 0; count < 12; ++count) {
                CHECK(rest.TryPushBack(line.Add({.bytes = 200})));
            }

            line.Settle();
            const uint64 executed = line.bed.Got(StatRpcExecuted);
            line.Call(bomb, bytes);
            line.Destroy(bomb);
            const uint32 before = line.packets;
            while (!line.IsGone(bomb) && line.packets - before < 20) {
                line.Touch(pawn);
                for (const usize busy : rest) {
                    line.Touch(busy);
                }

                line.Step();
            }

            CHECK(line.packets - before <= 3);
            CHECK(line.bed.Got(StatRpcExecuted) == executed + 1);
            CHECK(line.WaitedPackets(pawn) <= 2);
        }
    }
}

// 필수 객체 여섯이 매 패스 바뀌며 큰 신뢰 RPC를 쌓는다. 상태가 멈추거나 메시지로 묶이지 않는다.
TEST(NetSendLine_StackedCallsDoNotStopTheState) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        SendLine line(types, {.gap = gap});
        for (uint32 count = 0; count < 6; ++count) {
            (void)line.Add({.required = NetRequired::All});
        }

        line.Settle();
        for (usize at = 0; at < line.Count(); ++at) {
            for (uint32 calls = 0; calls < 8; ++calls) {
                line.Call(at, 500);
            }
        }

        const uint32 before = line.packets;
        while (line.bed.Rpcs().PendingCalls(line.bed.Connection()) != 0 &&
               line.packets - before < 200) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            line.Step();
        }

        // 한 패킷에 하나씩, 몫을 걸지 않는 차례에는 둘까지다.
        CHECK(line.packets - before <= 60);
        for (usize at = 0; at < line.Count(); ++at) {
            CHECK((line.Heard(at) == 8 && line.WaitedPackets(at) <= 2));
        }

        CHECK(line.large == 0);
    }
}

// 필수 객체가 한 패킷을 넘고, 패킷만 한 레코드와 RPC가 함께 밀렸다.
TEST(NetSendLine_RequiredLargerThanAPacketLetTheOthersThrough) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        SendLine line(types, {.gap = gap});
        for (uint32 count = 0; count < 4; ++count) {
            (void)line.Add({.bytes = 300, .required = NetRequired::All});
        }

        const usize caller = line.Add({.required = NetRequired::All});
        line.Settle();
        const usize first = line.Add({.bytes = 900});
        (void)line.Add({.bytes = 900});
        (void)line.Add({.bytes = 900});
        line.Call(caller, 1'040);
        const uint32 before = line.packets;
        const auto isDone = [&]() noexcept {
            return line.HasArrived(first) && line.HasArrived(first + 1) &&
                   line.HasArrived(first + 2) && line.Heard(caller) == 1;
        };
        while (!isDone() && line.packets - before < 60) {
            for (usize at = 0; at < 4; ++at) {
                line.Touch(at);
            }

            line.Step();
        }

        // 미룬 차례는 두 패킷에 한 번이고 넷이 있다.
        CHECK(line.packets - before <= 9);
        for (usize at = 0; at < 4; ++at) {
            CHECK(line.WaitedPackets(at) <= 4);
        }
    }
}

// 필수 객체가 한 패킷을 넘고 그 가운데 몇이 몫보다 큰 신뢰 RPC를 쉬지 않고 부른다. 부르는 것이
// 차례의 시작을 붙들어 나머지의 상태가 멈추거나, 앞의 하나가 뒤의 RPC를 굶기면 안 된다.
TEST(NetSendLine_BusyCallersDoNotHoldTheTurn) {
    ReplicationTypes types;
    for (const uint32 gap : {1u, 3u}) {
        for (const uint32 callers : {1u, 2u, 3u}) {
            for (const bool areFirst : {false, true}) {
                for (const usize bytes : {600u, 1'000u}) {
                    SendLine line(types, {.gap = gap});
                    const usize firstCaller = areFirst ? 0 : 4;
                    for (uint32 count = 0; count < 4 + callers; ++count) {
                        const bool isCaller = count >= firstCaller && count < firstCaller + callers;
                        (void)line.Add({.bytes = isCaller ? usize{0} : usize{300},
                                        .required = NetRequired::All});
                    }

                    line.Settle();
                    uint32 made[3] = {};
                    while (line.packets < 240) {
                        for (usize at = 0; at < line.Count(); ++at) {
                            line.Touch(at);
                        }

                        for (uint32 caller = 0; caller < callers; ++caller) {
                            // 언제나 셋이 쌓여 있다.
                            while (made[caller] < line.Heard(firstCaller + caller) + 3) {
                                line.Call(firstCaller + caller, bytes);
                                ++made[caller];
                            }
                        }

                        line.Step();
                    }

                    uint32 worst = 0;
                    for (usize at = 0; at < line.Count(); ++at) {
                        const uint32 mine = line.WaitedPackets(at);
                        worst = mine > worst ? mine : worst;
                    }

                    usize least = ~usize{0};
                    for (uint32 caller = 0; caller < callers; ++caller) {
                        const usize heard = line.Heard(firstCaller + caller);
                        least = heard < least ? heard : least;
                    }

                    CHECK((worst <= 4 && least >= 90 / callers && line.large == 0));
                }
            }
        }
    }
}

// 매 패스 바뀌는 필수 객체가 한 패킷을 넘어도 모두 돌아가며 간다.
TEST(NetSendLine_RequiredTakeTurns) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        SendLine line(types, {.gap = gap});
        for (uint32 count = 0; count < 4; ++count) {
            (void)line.Add({.bytes = 300, .required = NetRequired::All});
        }

        line.Settle();
        while (line.packets < 60) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            line.Step();
        }

        for (usize at = 0; at < line.Count(); ++at) {
            CHECK((line.WaitedPackets(at) <= 2 && line.At(at).arrivals >= 40));
        }
    }
}

// 큰 신뢰 메시지가 두 패스마다 온다. 메시지도, Pawn도, 패킷만 한 레코드도 간다.
TEST(NetSendLine_MessagesDoNotStopThePawn) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        SendLine line(types, {.gap = gap});
        const usize pawn = line.Add(Pawn);
        line.Settle();
        const usize crate = line.Add({.bytes = 1'000});
        const uint32 before = line.packets;
        for (uint32 pass = 0; pass < 120; ++pass) {
            line.Touch(pawn);
            if (pass % 2 == 0) {
                line.Tell(3'000);
            }

            line.Step();
            if (line.packets - before >= 4) {
                CHECK(line.HasArrived(crate));
            }
        }

        CHECK((line.WaitedPackets(pawn) <= 4 && line.large == 0));
    }
}

// 매 패스 작은 신뢰 메시지가 패킷의 앞을 차지해도 큰 레코드와 봉인한 파괴가 간다. 그 패킷의 남은
// 자리에는 메시지가 실린다.
TEST(NetSendLine_SmallMessagesDoNotBlockWholePackets) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        for (const usize told : {100u, 200u}) {
            SendLine line(types, {.gap = gap});
            const usize pawn = line.Add(Pawn);
            const usize bomb = line.Add();
            line.Settle();
            const usize crate = line.Add({.bytes = 1'040});
            line.Call(bomb, 1'000);
            line.Destroy(bomb);
            const uint32 before = line.packets;
            bool isMixed = false;
            bool hasMessageAfterState = false;
            while (line.packets - before < 40) {
                line.Touch(pawn);
                line.Tell(20); // 큰 레코드 뒤에도 들어간다
                line.Tell(told);
                const uint32 whole = line.wholePackets;
                line.Step();
                const bool isSent = line.packets != before;
                isMixed = isMixed || (isSent && line.wholePackets == whole &&
                                      line.stateItems != 0 && line.messageBytes != 0);
                hasMessageAfterState =
                    hasMessageAfterState || (line.wholePackets != whole && line.messageBytes != 0);
                if (line.packets - before >= 8) {
                    CHECK((line.HasArrived(crate) && line.IsGone(bomb)));
                }
            }

            CHECK((line.wholePackets != 0 && line.wholePackets <= 6 && line.large == 0));
            CHECK((isMixed && hasMessageAfterState && line.told < 3 * (told + 20) * gap + 1'100));
            CHECK(line.WaitedPackets(pawn) <= 4);
        }
    }
}

// 신뢰 메시지가 거의 모든 패킷의 절반을 차지하고, 매 패스 바뀌는 필수 객체가 신뢰 RPC를 부른다.
// RPC는 메시지가 없는 패킷을 받아야 간다. 그것이 시작에 머물러 뒤의 상태가 멈추면 안 된다.
TEST(NetSendLine_MessagesDoNotHoldRequiredCalls) {
    ReplicationTypes types;
    uint32 slowest = 0;
    uint32 worst = 0;
    for (const uint32 gap : Gaps) {
        for (const uint32 share : {50u, 75u, 100u}) {
            for (const usize told : {40u, 300u, 570u, 590u}) {
                for (const usize bytes : {300u, 520u, 700u}) {
                    for (const usize state : {40u, 700u}) {
                        SendLine line(types, {.gap = gap, .messageShare = share});
                        const usize caller =
                            line.Add({.bytes = state, .required = NetRequired::All});
                        for (uint32 count = 0; count < 3; ++count) {
                            (void)line.Add({.bytes = 250, .required = NetRequired::All});
                        }

                        line.Settle();
                        for (int32 round = 0; round < 5; ++round) {
                            const usize heard = line.Heard(caller);
                            line.Call(caller, bytes);
                            const uint32 before = line.packets;
                            while (line.Heard(caller) == heard && line.packets - before < 100) {
                                for (usize at = 0; at < line.Count(); ++at) {
                                    line.Touch(at);
                                }

                                line.Tell(told);
                                line.Step();
                            }

                            const uint32 took = line.packets - before;
                            slowest = took > slowest ? took : slowest;
                        }

                        for (usize at = 0; at < line.Count(); ++at) {
                            const uint32 mine = line.WaitedPackets(at);
                            worst = mine > worst ? mine : worst;
                        }
                    }
                }
            }
        }
    }

    printf("  a call took at most %u packets, a state waited at most %u\n", slowest, worst);
    CHECK((slowest <= 12 && worst <= 10));
}

// 이 연결이 받지 않는 필드만 매 패스 바뀌는 필수 객체다. 쓸 것이 없는 그것이 차례를 차지해, 메시지
// 뒤에 들어가지 못한 큰 레코드가 영영 기다리면 안 된다.
TEST(NetSendLine_HiddenChangesDoNotHoldTheTurn) {
    ReplicationTypes types;
    for (const uint32 share : {50u, 75u, 100u}) {
        for (const bool hasMissedRequired : {false, true}) {
            SendLine line(types, {.messageShare = share});
            const usize quiet = line.Add({.required = NetRequired::All});
            line.Settle();
            for (uint32 round = 0; round < 6; ++round) {
                const usize crate = line.Add(
                    {.bytes = 1'040,
                     .required = hasMissedRequired ? NetRequired::All : NetRequired::None});
                const uint32 before = line.passes;
                while (!line.HasArrived(crate) && line.passes - before < 40) {
                    line.Whisper(quiet);
                    line.Tell(150);
                    line.Step();
                }

                CHECK(line.passes - before <= 4);
            }

            CHECK(line.large == 0);
        }
    }
}

// 필수 객체의 비신뢰 RPC는 수명(100 ms) 안에 가야 한다. 몫보다 큰 것도, 앞의 객체가 몫을 다 쓴 것도
// 언제나 버려지면 안 된다.
TEST(NetSendLine_UnreliableCallsOfRequiredObjectsArrive) {
    ReplicationTypes types;
    for (const usize bytes : {100u, 700u}) {
        SendLine line(types);
        const usize busy = line.Add({.required = NetRequired::All});
        const usize caller = line.Add({.required = NetRequired::All});
        for (uint32 count = 0; count < 12; ++count) {
            (void)line.Add({.bytes = 200});
        }

        line.Settle();
        for (uint32 pass = 0; pass < 200; ++pass) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            if (pass % 4 == 0) {
                line.Spray(caller, bytes);
            }

            if (line.bed.Rpcs().PendingCalls(line.bed.Connection()) < 6) {
                line.Call(busy, 500);
            }

            line.Step();
        }

        printf("  %zu bytes: heard %zu of 50, the other %zu\n", bytes, line.Heard(caller),
               line.Heard(busy));
        CHECK((line.Heard(caller) >= 45 && line.Heard(busy) >= 60));
    }
}

// 한 객체가 작은 RPC를 쉬지 않고 부르며 다른 종류의 큰 RPC를 부른다. 작은 것이 실렸다고 큰 것이 간
// 것으로 치면 큰 것은 미룬 차례를 얻지 못한다.
TEST(NetSendLine_SmallCallsDoNotHideLargeOnes) {
    ReplicationTypes types;
    for (const uint32 packets : {1u, 2u}) {
        for (const bool isLargeReliable : {true, false}) {
            for (const usize bytes : {600u, 700u, 1'000u}) {
                SendLine line(types, {.packets = packets});
                const usize caller = line.Add({.required = NetRequired::All});
                for (uint32 count = 0; count < 16; ++count) {
                    (void)line.Add({.bytes = 200});
                }

                line.Settle();
                uint32 worst = 0;
                uint32 lost = 0;
                for (uint32 round = 0; round < 30; ++round) {
                    const uint32 larges = line.HeardOf(caller, bytes);
                    if (isLargeReliable) {
                        line.Call(caller, bytes);
                    } else {
                        line.Spray(caller, bytes);
                    }

                    const uint32 before = line.packets;
                    for (uint32 pass = 0; pass < 8; ++pass) {
                        for (usize at = 0; at < line.Count(); ++at) {
                            line.Touch(at);
                        }

                        if (isLargeReliable) {
                            line.Spray(caller, 30);
                        } else {
                            line.Call(caller, 20);
                        }

                        line.Step();
                        if (line.HeardOf(caller, bytes) != larges) {
                            const uint32 took = line.packets - before;
                            worst = took > worst ? took : worst;
                            break;
                        }
                    }

                    lost += line.HeardOf(caller, bytes) == larges ? 1 : 0;
                }

                CHECK((worst <= 5 && lost <= (isLargeReliable ? 0u : 2u) && line.large == 0));
            }
        }
    }
}

// 상태와 함께는 들어가지 않는 비신뢰 RPC를 쉬지 않고 부르는 객체가 있다. 미룬 자리를 쥐고 놓지
// 않으면 다른 필수 객체의 큰 신뢰 RPC가 영영 가지 못한다.
TEST(NetSendLine_HopelessUnreliableCallsReleaseTheTurn) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        for (const uint32 every : {1u, 3u}) {
            SendLine line(types, {.gap = gap});
            const usize hopeless = line.Add({.bytes = 700, .required = NetRequired::All});
            const usize first = line.Add({.required = NetRequired::All});
            const usize second = line.Add({.required = NetRequired::All});
            line.Settle();
            line.Call(first, 700);
            line.Call(second, 700);
            const uint32 before = line.packets;
            for (uint32 pass = 0; line.packets - before < 60; ++pass) {
                for (usize at = 0; at < line.Count(); ++at) {
                    line.Touch(at);
                }

                if (pass % every == 0) {
                    line.Spray(hopeless, 500);
                }

                line.Step();
                if (line.Heard(first) == 1 && line.Heard(second) == 1) {
                    break;
                }
            }

            CHECK(line.packets - before <= 12);
            CHECK(line.WaitedPackets(hopeless) <= 4);
        }
    }
}

// 큰 신뢰 RPC를 이어 부르는 필수 객체 셋이다. 어느 자리에 있든 저마다 몫을 받는다. 넉넉한
// 패킷에서만 후보로 치면, 그때마다 다른 것이 뽑히는 하나가 영영 가지 못한다.
TEST(NetSendLine_EveryCallerHasItsTurn) {
    ReplicationTypes types;
    constexpr usize States[] = {500, 100, 0};
    constexpr usize Calls[] = {560, 560, 1'000};
    constexpr usize Orders[][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                   {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    usize least = ~usize{0};
    for (const uint32 packets : {1u, 2u}) {
        for (const usize told : {0u, 40u, 300u}) {
            for (const auto& order : Orders) {
                SendLine line(types, {.packets = packets});
                for (const usize kind : order) {
                    (void)line.Add({.bytes = States[kind], .required = NetRequired::All});
                }

                line.Settle();
                usize made[3] = {};
                for (uint32 pass = 0; pass < 300; ++pass) {
                    for (usize at = 0; at < 3; ++at) {
                        if (order[at] != 2) {
                            line.Touch(at);
                        }

                        if (made[at] < line.Heard(at) + 2) {
                            line.Call(at, Calls[order[at]]);
                            ++made[at];
                        }
                    }

                    if (told != 0) {
                        line.Tell(told);
                    }

                    line.Step();
                }

                for (usize at = 0; at < 3; ++at) {
                    const usize heard = line.Heard(at);
                    least = heard < least ? heard : least;
                }
            }
        }
    }

    printf("  the slowest caller was heard %zu times in 300 passes\n", least);
    CHECK(least >= 25);
}

// 패킷을 거의 채우는 봉인한 파괴 여럿이 쉬지 않고 바뀌는 것과 함께 간다. 보낼 필수 객체가 없으면
// 미룬 차례가 이어져 두 배 빠르다.
TEST(NetSendLine_SealedDestroysFollowEachOther) {
    ReplicationTypes types;
    SendLine line(types);
    constexpr usize Busy = 6;
    for (usize count = 0; count < Busy; ++count) {
        (void)line.Add({.bytes = 200});
    }

    for (uint32 count = 0; count < 5; ++count) {
        (void)line.Add();
    }

    line.Settle();
    for (usize bomb = Busy; bomb < line.Count(); ++bomb) {
        line.Call(bomb, 1'000);
        line.Destroy(bomb);
    }

    const uint32 before = line.packets;
    uint32 gone = 0;
    while (gone < 5 && line.packets - before < 60) {
        for (usize at = 0; at < Busy; ++at) {
            line.Touch(at);
        }

        line.Step();
        gone = 0;
        for (usize bomb = Busy; bomb < line.Count(); ++bomb) {
            gone += line.IsGone(bomb) ? 1 : 0;
        }
    }

    printf("  five sealed destroys took %u packets\n", line.packets - before);
    CHECK(line.packets - before <= 13);
}

// 한 패킷에 다 실렸으면 더 없다고 답한다. 앞 단계의 몫에 걸린 것을 뒤의 단계가 실은 때도 같다.
TEST(NetSendLine_NothingIsLeftAfterTheLastRecord) {
    ReplicationTypes types;
    SendLine line(types);
    const usize caller = line.Add({.required = NetRequired::All});
    const usize other = line.Add();
    const usize first = line.Count();
    for (uint32 count = 0; count < 200; ++count) {
        (void)line.Add();
    }

    line.Settle();
    line.Call(caller, 700);
    line.Step();
    CHECK((line.Heard(caller) == 1 && !line.packet.more));
    // 파괴가 절반 몫을 넘지만 나머지를 싣고도 자리가 남는다.
    for (usize at = first; at < line.Count(); ++at) {
        line.Destroy(at);
    }

    line.Touch(other);
    line.Step();
    CHECK((line.stateItems == 201 && !line.packet.more && line.HasArrived(other)));
    // 남은 것이 있으면 있다고 답한다.
    line.Call(caller, 700);
    line.Call(caller, 700);
    line.Step();
    CHECK(line.packet.more);
    line.Step();
    CHECK((line.Heard(caller) == 3 && !line.packet.more));
}

// 매 패스 바뀌는 것이 하나도 없다. 작은 메시지가 앞을 차지한 패킷에 큰 RPC도 큰 생성도 들어가지
// 않으면 빈 패킷이 나가고, 그것이 되풀이되면 모두 멈춘다.
TEST(NetSendLine_NothingSmallToSendDoesNotStopTheRest) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        for (const usize bytes : {600u, 700u, 1'000u}) {
            for (const uint32 crates : {0u, 1u, 2u, 3u}) {
                SendLine line(types, {.gap = gap});
                const usize caller = line.Add({.required = NetRequired::All});
                line.Settle();
                // 앞에 미룬 차례가 있었던 것과 없었던 것 둘 다다.
                for (uint32 round = 0; round < 4; ++round) {
                    const usize first = line.Count();
                    for (uint32 count = 0; count < crates; ++count) {
                        (void)line.Add({.bytes = 1'050});
                    }

                    const usize heard = line.Heard(caller);
                    line.Call(caller, bytes);
                    const uint32 before = line.packets;
                    const auto isDone = [&]() noexcept {
                        bool hasAll = line.Heard(caller) == heard + 1;
                        for (usize at = first; at < line.Count(); ++at) {
                            hasAll = hasAll && line.HasArrived(at);
                        }

                        return hasAll;
                    };
                    while (!isDone() && line.packets - before < 40) {
                        line.Tell(150);
                        line.Step();
                    }

                    // 하나에 두 패킷까지다. 메시지만 실린 것과 빈 것이 번갈아 온다.
                    CHECK(line.packets - before <= 2 * (crates + 1) + 1);
                }

                CHECK(line.large == 0);
            }
        }
    }
}

// 나머지가 비지 않는 동안 PlayerController에 큰 신뢰 RPC를 부른다. 상태가 그대로여도, 매 패스
// 바뀌어도 간다.
TEST(NetSendLine_CallsLargerThanTheirShareArrive) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        for (const bool changes : {false, true}) {
            SendLine line(types, {.gap = gap});
            const usize controller = line.Add({.owner = 0, .required = NetRequired::Owner});
            for (uint32 count = 0; count < 12; ++count) {
                (void)line.Add({.bytes = 200});
            }

            line.Settle();
            line.Call(controller, 1'000);
            const uint32 before = line.packets;
            while (line.Heard(controller) == 0 && line.packets - before < 40) {
                for (usize at = changes ? 0 : 1; at < line.Count(); ++at) {
                    line.Touch(at);
                }

                line.Step();
            }

            CHECK((line.packets - before <= 3 && line.large == 0));
        }
    }
}

// PlayerController가 매 패스 큰 신뢰 RPC를 부른다. Pawn의 RPC가 밀리지 않는다.
TEST(NetSendLine_BusyControllersLeaveRoomForThePawn) {
    ReplicationTypes types;
    for (const uint32 gap : Gaps) {
        SendLine line(types, {.gap = gap});
        const usize controller = line.Add({.owner = 0, .required = NetRequired::Owner});
        const usize pawn = line.Add(Pawn);
        for (uint32 count = 0; count < 12; ++count) {
            (void)line.Add({.bytes = 200});
        }

        line.Settle();
        for (uint32 round = 0; round < 8; ++round) {
            const usize heard = line.Heard(pawn);
            line.Call(pawn, 300);
            const uint32 before = line.packets;
            while (line.Heard(pawn) == heard && line.packets - before < 40) {
                line.Call(controller, 500);
                for (usize at = 0; at < line.Count(); ++at) {
                    line.Touch(at);
                }

                line.Step();
            }

            CHECK(line.packets - before <= 3);
        }

        CHECK(line.WaitedPackets(pawn) <= 2);
    }
}

// 조용하던 것이 한꺼번에 바뀌거나 없어져도 자기 Pawn과 눈앞의 적은 자주 간다.
TEST(NetSendLine_FloodsDoNotStopWhatIsNear) {
    ReplicationTypes types;
    struct Case {
        bool destroys;
        uint32 packets;
        uint32 passes;
    };
    for (const auto& [destroys, packets, passes] :
         {Case{false, 2, 12}, Case{true, 2, 12}, Case{true, 1, 24}}) {
        SendLine line(types, {.packets = packets, .lag = 3});
        const usize pawn = line.Add(Pawn);
        const usize enemy = line.Add({.filter = NetObjectFilter::Spatial});
        NetInterest& interest = line.Server().Interest();
        const Vec3d views[] = {{0.0, 0.0, 0.0}};
        interest.SetViews(line.bed.Connection(), views);
        const auto place = [&](usize at, double x) noexcept {
            const uint32 index = line.At(at).id.Index();
            interest.SetRange(index, 15'000.0, true);
            interest.SetRoot(index, index);
            CHECK(interest.SetPlace(index, {x, 0.0, 0.0}, false));
        };
        place(enemy, 1'000.0);
        const uint32 count = destroys ? 2'000 : 5'000;
        const usize first = line.Count();
        for (uint32 number = 0; number < count; ++number) {
            place(line.Add({.filter = NetObjectFilter::Spatial}), 12'000.0);
        }

        line.Settle();
        for (usize at = first; at < line.Count(); ++at) {
            if (destroys) {
                line.Destroy(at);
            } else {
                line.Touch(at);
            }
        }

        uint32 rounds = 0;
        const auto isDone = [&]() noexcept {
            for (usize at = line.Count(); at-- > first;) {
                if (destroys ? !line.IsGone(at) : !line.HasArrived(at)) {
                    return false;
                }
            }

            return true;
        };
        for (; rounds < 1'000 && !isDone(); ++rounds) {
            line.Touch(pawn);
            line.Touch(enemy);
            line.Step();
        }

        printf("  %u objects took %u passes, pawn %u, enemy %u\n", count, rounds,
               line.At(pawn).worstPasses, line.At(enemy).worstPasses);
        // 밀린 것도 기다린 만큼 앞선다. 먼 것의 거리 계수가 0.4이므로 P패스를 기다린 것이 가까운
        // 적의 0.42 P패스와 같다. 열 패스면 넷이다.
        // 파괴는 절반까지만 쓰므로 매 패스 간다.
        CHECK((rounds <= passes && line.At(pawn).worstPasses == 1 &&
               line.At(enemy).worstPasses <= (destroys ? 1u : 5u)));
    }
}

} // namespace net_send_line_tests_file
} // namespace rocks::net::test
