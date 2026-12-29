#include "NetSendLineTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 자리가 모자랄 때 차례가 고르게 도는지다(Docs/Design/GameNetworking 7.18절). 규칙 하나가 빠지면
// 무엇이 굶는지를 장면마다 본다.
namespace rocks::net::test {
namespace net_send_turn_tests_file {

void TouchFrom(SendLine& line, usize first, usize end) noexcept {
    for (usize at = first; at < end; ++at) {
        line.Touch(at);
    }
}

// 부르는 필수 객체 둘에서 다섯이 상태와 RPC의 크기를 달리하며 패킷을 넘긴다. 어떤 짝에서도 하나가
// 영영 빠지거나 상태가 멈추지 않는다. 장면은 모형으로 규칙을 하나씩 뺐을 때 굶은 것들과 같은
// 무작위다.
TEST(NetSendTurn_NoRequiredObjectIsLeftOut) {
    ReplicationTypes types;
    constexpr uint32 Rates[] = {533, 1'067, 1'232, 1'600, 1'900, 2'400};
    constexpr usize States[] = {0, 20, 100, 300, 500, 700, 900};
    constexpr usize Calls[] = {60, 300, 500, 560, 700, 1'000};
    constexpr usize Tells[] = {0, 0, 40, 150, 300, 590, 1'000};
    double least = 1.0;
    uint32 worst = 0;
    for (uint64 seed = 1; seed <= 200; ++seed) {
        RandomStream random(seed);
        const auto pick = [&](int32 low, int32 high) noexcept {
            return static_cast<usize>(random.NextInt32InRange(low, high));
        };
        SendLine line(types, {.rate = Rates[pick(0, 5)],
                              .lag = static_cast<uint32>(pick(0, 3)),
                              .messageShare = static_cast<uint32>(50 + 25 * pick(0, 2)),
                              .seed = seed});
        const usize required = pick(2, 5);
        bool moves[5] = {};
        usize calls[5] = {};
        for (usize at = 0; at < required; ++at) {
            (void)line.Add({.bytes = States[pick(0, 6)], .required = NetRequired::All});
            moves[at] = pick(0, 2) != 0;
            calls[at] = pick(0, 4) != 0 ? Calls[pick(0, 5)] : 0;
        }

        const usize rest = pick(0, 1) * 3;
        for (usize at = 0; at < rest; ++at) {
            (void)line.Add({.bytes = States[pick(1, 2)]});
        }

        const usize told = Tells[pick(0, 6)];
        line.Settle();
        const uint32 before = line.packets;
        usize made[5] = {};
        for (uint32 pass = 0; pass < 300; ++pass) {
            for (usize at = 0; at < required; ++at) {
                if (moves[at]) {
                    line.Touch(at);
                }

                while (calls[at] != 0 && made[at] < line.Heard(at) + 2) {
                    line.Call(at, calls[at]);
                    ++made[at];
                }
            }

            TouchFrom(line, required, line.Count());
            if (told != 0 && line.told < 2'000) {
                line.Tell(told);
            }

            line.Step();
        }

        const uint32 sent = line.packets - before;
        for (usize at = 0; at < required; ++at) {
            const uint32 waited = line.WaitedPackets(at);
            worst = moves[at] && waited > worst ? waited : worst;
            // 고르게 나눈 패킷 하나에 몇 번 갔는지다.
            const double share =
                calls[at] != 0 ? static_cast<double>(line.Heard(at) * required) / sent : 1.0;
            least = share < least ? share : least;
            if (share < 0.08 || (moves[at] && waited > 24)) {
                printf("  seed %llu object %zu: share %.3f, waited %u\n",
                       static_cast<unsigned long long>(seed), at, share, waited);
            }
        }
    }

    printf("  the smallest share was %.3f, a state waited at most %u packets\n", least, worst);
    CHECK((least >= 0.08 && worst <= 24));
}

// 필수 객체가 매 패킷을 거의 채우는 동안 작은 것 예순이 없어지거나 바뀐다. 남는 자리는 없거나 몇
// byte다. 미룬 차례마다 하나씩이거나 남는 자리로만 새어 나가면 쌓인다.
TEST(NetSendTurn_SmallOnesShareTheDeferredTurn) {
    ReplicationTypes types;
    uint32 slowest[2] = {};
    for (const bool destroys : {true, false}) {
        for (usize filler = 330; filler < 366; ++filler) {
            SendLine line(types);
            for (uint32 count = 0; count < 6; ++count) {
                (void)line.Add(
                    {.bytes = count % 3 == 0 ? filler : usize{355}, .required = NetRequired::All});
            }

            constexpr usize First = 6;
            for (uint32 count = 0; count < 60; ++count) {
                (void)line.Add();
            }

            line.Settle();
            for (usize at = First; at < line.Count(); ++at) {
                if (destroys) {
                    line.Destroy(at);
                } else {
                    line.Touch(at);
                }
            }

            const uint32 before = line.packets;
            const auto isDone = [&]() noexcept {
                for (usize at = First; at < line.Count(); ++at) {
                    if (destroys ? !line.IsGone(at) : !line.HasArrived(at)) {
                        return false;
                    }
                }

                return true;
            };
            while (!isDone() && line.packets - before < 200) {
                TouchFrom(line, 0, First);
                line.Step();
            }

            const uint32 took = line.packets - before;
            slowest[destroys] = took > slowest[destroys] ? took : slowest[destroys];
            for (usize at = 0; at < First; ++at) {
                CHECK(line.WaitedPackets(at) <= 5);
            }
        }
    }

    printf("  sixty destroys took at most %u packets, updates %u\n", slowest[1], slowest[0]);
    CHECK((slowest[1] <= 8 && slowest[0] <= 8));
}

// 200패스에 한 번 가는 객체다. 회선이 밀려 있어도 RPC, 구성과 소유의 변경, 파괴는 그 간격을
// 기다리지 않는다.
TEST(NetSendTurn_EventsPassTheirIntervalOnABusyLine) {
    ReplicationTypes types;
    enum class Event {
        Call,
        Structure,
        Owner,
        Destroy
    };
    for (const Event event : {Event::Call, Event::Structure, Event::Owner, Event::Destroy}) {
        SendLine line(types);
        const usize slow = line.Add({.schedule = {.minInterval = 200}});
        for (uint32 count = 0; count < 12; ++count) {
            (void)line.Add({.bytes = 200});
        }

        line.Settle();
        line.Whisper(slow);
        for (uint32 count = 0; count < 2; ++count) {
            line.Touch(slow);
            line.Step();
        }

        const auto step = [&]() noexcept {
            TouchFrom(line, 1, line.Count());
            line.Step();
        };
        for (uint32 pass = 0; pass < 20; ++pass) {
            step();
        }

        CHECK(!line.HasArrived(slow));
        SendLine::Object& object = line.At(slow);
        const auto secret = [&]() noexcept {
            const auto* mine = line.bed.Client().Get<reflection_fixture::ReplicatedBulk>(object.id);
            return mine != nullptr ? mine->secret : -1;
        };
        CHECK(secret() == 0);
        switch (event) {
        case Event::Call:
            line.Call(slow, 100);
            break;
        case Event::Structure:
            CHECK(line.Server().RemoveSubobject(object.part.Handle()));
            break;
        case Event::Owner:
            CHECK(line.Server().SetOwner(object.id, line.bed.Connection()));
            break;
        case Event::Destroy:
            line.Destroy(slow);
            break;
        }

        const uint32 before = line.packets;
        const auto isDone = [&]() noexcept {
            switch (event) {
            case Event::Call:
                return line.Heard(slow) == 1;
            case Event::Structure:
                return line.bed.Client().Get<reflection_fixture::RpcEvents>(object.id, 1) ==
                       nullptr;
            case Event::Owner:
                return secret() == 1;
            case Event::Destroy:
                return line.IsGone(slow);
            }

            return false;
        };
        while (!isDone() && line.packets - before < 60) {
            step();
        }

        CHECK(line.packets - before <= 4);
        // 밀린 값도 함께 갔다.
        CHECK((event == Event::Destroy || line.HasArrived(slow)));
    }
}

// 65,536패스가 넘게 기다려도 처음부터 센 것으로 돌아가지 않는다.
TEST(NetSendTurn_LongWaitsDoNotWrap) {
    ReplicationTypes types;
    SendLine line(types);
    const usize big = line.Add({.bytes = 700});
    line.Settle();
    line.Touch(big);
    const uint32 connection = line.bed.Connection();
    uint32 wrong = 0;
    for (uint32 pass = 0; pass < 70'000; ++pass) {
        line.bed.Pass();
        TestPacket packet;
        line.bed.Write(packet, 0, 60); // 여기에는 들어가지 않는다
        wrong +=
            packet.bytes != 0 || (pass > 40 && line.Server().LinkCounts(connection).starved != 1);
    }

    CHECK(wrong == 0);
    line.Step();
    CHECK(line.HasArrived(big));
}

// 한 패스에 여러 패킷이 나가는 동안 여섯이 신뢰 RPC를 쌓아 두고 부른다. 한 패킷에 한 객체의 둘이
// 실린다. 여섯을 넘는 패킷은 순서가 빈 뒤의 것이므로 그 자리도 돌아가며 써야 고르다.
TEST(NetSendTurn_LeftCallsTakeTurns) {
    ReplicationTypes types;
    for (const uint32 lag : {0u, 2u}) {
        for (const uint32 packets : {2u, 5u, 8u}) {
            SendLine line(types, {.packets = packets, .lag = lag});
            for (uint32 count = 0; count < 6; ++count) {
                (void)line.Add();
            }

            line.Settle();
            usize made[6] = {};
            for (uint32 pass = 0; pass < 200; ++pass) {
                for (usize at = 0; at < line.Count(); ++at) {
                    while (made[at] < line.Heard(at) + 16) {
                        line.Call(at, 500);
                        ++made[at];
                    }
                }

                line.Step();
            }

            usize least = ~usize{0};
            usize most = 0;
            for (usize at = 0; at < line.Count(); ++at) {
                const usize heard = line.Heard(at);
                least = heard < least ? heard : least;
                most = heard > most ? heard : most;
            }

            printf("  %u packets a pass, lag %u: between %zu and %zu calls each\n", packets, lag,
                   least, most);
            // 지연이 없으면 확인이 같은 패스에 와서 순서를 패킷마다 새로 만든다. 갓 보낸 것도
            // 점수가 같아 조금 덜 고르다. 실제 회선에는 없다.
            CHECK((least * 10 >= most * (lag == 0 ? 7 : 8) && line.large == 0));
        }
    }
}

// 남은 자리에 들지 않는 큰 RPC를 하나가 이어 부르고, 앞은 메시지나 부르는 필수 객체가 쓴다. 큰 것이
// 시작을 붙들면 그 바로 뒤의 하나만 남은 자리를 얻는다.
TEST(NetSendTurn_LargeCallsDoNotHoldTheTurn) {
    ReplicationTypes types;
    for (const bool hasMessages : {true, false}) {
        for (const uint32 packets : {8u, 12u}) {
            SendLine line(types, {.packets = packets, .lag = 2});
            const usize front = line.Add({.required = NetRequired::All});
            const usize big = line.Add();
            for (uint32 count = 0; count < 4; ++count) {
                (void)line.Add();
            }

            line.Settle();
            usize made[6] = {};
            for (uint32 pass = 0; pass < 200; ++pass) {
                for (usize at = 0; at < line.Count(); ++at) {
                    const bool isQuiet = at == front && hasMessages;
                    while (!isQuiet && made[at] < line.Heard(at) + (at == big ? 8 : 24)) {
                        line.Call(at, at == big ? 700 : 500);
                        ++made[at];
                    }
                }

                while (hasMessages && line.told < 8'000) {
                    line.Tell(500);
                }

                line.Step();
            }

            usize least = ~usize{0};
            usize most = 0;
            for (usize at = big + 1; at < line.Count(); ++at) {
                const usize heard = line.Heard(at);
                least = heard < least ? heard : least;
                most = heard > most ? heard : most;
            }

            printf("  %u packets behind %s: between %zu and %zu calls each, %zu large\n", packets,
                   hasMessages ? "messages" : "calls", least, most, line.Heard(big));
            CHECK((least * 10 >= most * 7 && line.Heard(big) >= 100));
        }
    }
}

// 파괴가 몰린 동안 다른 것의 몫은 줄지만 몇 패킷 안에는 간다. 패킷을 거의 채우는 필수 객체와,
// 메시지가 절반을 쓰는 회선의 나머지다.
TEST(NetSendTurn_FloodsOfDestroysDelayOthersBriefly) {
    ReplicationTypes types;
    for (const bool hasMessages : {true, false}) {
        SendLine line(types);
        const usize others = hasMessages ? 12 : 1;
        for (usize count = 0; count < others; ++count) {
            (void)line.Add({.bytes = hasMessages ? usize{90} : usize{850},
                            .required = hasMessages ? NetRequired::None : NetRequired::All});
        }

        for (uint32 count = 0; count < 3'000; ++count) {
            (void)line.Add();
        }

        line.Settle();
        for (usize at = others; at < line.Count(); ++at) {
            line.Destroy(at);
        }

        const uint32 before = line.packets;
        while (!line.IsGone(line.Count() - 1) && line.packets - before < 200) {
            TouchFrom(line, 0, others);
            while (hasMessages && line.told < 2'000) {
                line.Tell(600);
            }

            line.Step();
        }

        uint32 worst = 0;
        for (usize at = 0; at < others; ++at) {
            const uint32 waited = line.WaitedPackets(at);
            worst = waited > worst ? waited : worst;
        }

        const uint32 took = line.packets - before;
        printf("  %u packets of destroys, the others waited at most %u\n", took, worst);
        CHECK((took >= 10 && took <= 60 && worst <= (hasMessages ? 12u : 3u)));
    }
}

// 수천이 한꺼번에 없어지는 동안에도 나머지는 패킷의 절반을 받는다. 메시지도 큰 필수 객체도 없으면
// 미룬 차례가 파괴에 몫을 더 주지 않는다.
TEST(NetSendTurn_FloodsOfDestroysLeaveHalf) {
    ReplicationTypes types;
    SendLine line(types);
    constexpr usize Rest = 20;
    for (usize count = 0; count < Rest; ++count) {
        (void)line.Add({.bytes = 90});
    }

    for (uint32 count = 0; count < 4'000; ++count) {
        (void)line.Add();
    }

    line.Settle();
    for (usize at = Rest; at < line.Count(); ++at) {
        line.Destroy(at);
    }

    const uint32 before = line.packets;
    while (!line.IsGone(line.Count() - 1) && line.packets - before < 200) {
        TouchFrom(line, 0, Rest);
        line.Step();
    }

    uint32 arrivals = 0;
    for (usize at = 0; at < Rest; ++at) {
        arrivals += line.At(at).arrivals;
    }

    const uint32 took = line.packets - before;
    printf("  %u packets of destroys carried %u updates\n", took, arrivals);
    // 파괴도 제 절반을 받는다. 나머지가 늘 넘치므로, 남는 자리로만 가면 몇 배가 걸린다.
    CHECK((took >= 10 && took <= 26 && arrivals >= took * 5));
}

// 상태와 함께는 패킷에 들지 않는 신뢰 RPC다. 미룬 자리를 쥐고 있어야 거듭 남은 것으로 세어져
// 메시지로 간다. 놓으면 다른 부르는 객체들과 차례를 나누는 만큼 늦는다.
TEST(NetSendTurn_CallsThatNeverFitBecomeMessages) {
    ReplicationTypes types;
    SendLine line(types);
    const usize heavy = line.Add({.bytes = 700, .required = NetRequired::All});
    for (uint32 count = 0; count < 4; ++count) {
        (void)line.Add({.required = NetRequired::All});
    }

    line.Settle();
    line.Call(heavy, 520);
    usize made[5] = {};
    const uint32 before = line.packets;
    while (line.Heard(heavy) == 0 && line.packets - before < 200) {
        for (usize at = 0; at < line.Count(); ++at) {
            line.Touch(at);
            while (at != heavy && made[at] < line.Heard(at) + 2) {
                line.Call(at, 560);
                ++made[at];
            }
        }

        line.Step();
    }

    printf("  the call went as a message after %u packets\n", line.packets - before);
    CHECK((line.packets - before <= 8 && line.large == 1));
    CHECK(line.WaitedPackets(heavy) <= 4);
}

// 확인을 기다리는 항목이 많아 이 패킷에 적을 항목이 둘이나 셋뿐이다. 상태만 실리고 RPC의 항목이
// 없던 객체는 다음에 먼저 온다. 다 간 것으로 치면 앞의 객체가 언제나 먼저다.
TEST(NetSendTurn_CallsWithoutAnItemComeFirstNext) {
    ReplicationTypes types;
    for (const usize items : {2u, 3u}) {
        SendLine line(types, {.items = items});
        for (usize count = 0; count < items; ++count) {
            (void)line.Add({.required = NetRequired::All});
        }

        const usize caller = line.Count() - 1;
        line.Settle();
        line.Call(caller, 10);
        const uint32 before = line.packets;
        while (line.Heard(caller) == 0 && line.packets - before < 40) {
            TouchFrom(line, 0, line.Count());
            line.Step();
        }

        CHECK(line.packets - before <= 4);
    }
}

// 아직 싣지 못한 상태가 있으면 남은 자리를 몫을 넘은 RPC로 채우지 않는다. 그 상태는 다음 패킷에
// 온다.
TEST(NetSendTurn_StatesComeBeforeLeftCalls) {
    ReplicationTypes types;
    SendLine line(types);
    const usize first = line.Add({.required = NetRequired::All});
    const usize second = line.Add({.required = NetRequired::All});
    const usize crate = line.Add({.bytes = 900});
    line.Settle();
    line.Call(first, 300);
    line.Call(second, 300);
    line.Touch(crate);
    line.Step();
    CHECK((line.Heard(first) == 1 && line.Heard(second) == 0 && !line.HasArrived(crate)));
    CHECK(line.packet.more);
    line.Step();
    CHECK(line.HasArrived(crate));
    line.Step();
    CHECK((line.Heard(second) == 1 && !line.packet.more));
}

} // namespace net_send_turn_tests_file
} // namespace rocks::net::test
