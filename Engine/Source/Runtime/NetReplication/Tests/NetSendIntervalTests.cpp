#include "NetSendLineTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 얼마나 자주 보내는지와, 낮은 것도 언젠가 가는지다(Docs/Design/GameNetworking 7.18·7.19절).
namespace rocks::net::test {
namespace net_send_interval_tests_file {

constexpr double Radius = 1'000.0;

void Look(SendLine& line, double x) noexcept {
    const Vec3d views[] = {{x, 0.0, 0.0}};
    line.Server().Interest().SetViews(line.bed.Connection(), views);
}

void Place(SendLine& line, usize at, double x, usize root) noexcept {
    NetInterest& interest = line.Server().Interest();
    const uint32 index = line.At(at).id.Index();
    interest.SetRange(index, Radius, true);
    interest.SetRoot(index, line.At(root).id.Index());
    CHECK(interest.SetPlace(index, {x, 0.0, 0.0}, false));
}

usize AddAt(SendLine& line, double x, const LineObjectDesc& given = {}) noexcept {
    LineObjectDesc desc = given;
    desc.filter = NetObjectFilter::Spatial;
    const usize at = line.Add(desc);
    Place(line, at, x, at);
    return at;
}

void TouchAll(SendLine& line) noexcept {
    for (usize at = 0; at < line.Count(); ++at) {
        line.Touch(at);
    }
}

// 조용한 동안 위상을 지난 것은 바로 간다. 그 첫 번을 지나 모두 자기 위상에 놓이게 한다.
void Align(SendLine& line) noexcept {
    for (uint32 pass = 0; pass < 8; ++pass) {
        TouchAll(line);
        line.Step();
    }

    line.Restart();
}

// 회선이 넉넉하면 정한 간격마다 정확히 한 번이고, 좁아도 회선의 간격만큼만 늦는다.
TEST(NetSendInterval_EveryPhaseHasItsTurn) {
    ReplicationTypes types;
    for (const uint32 gap : {1u, 2u, 3u}) {
        SendLine line(types, {.gap = gap});
        for (uint32 interval = 2; interval <= 4; ++interval) {
            for (uint32 phase = 0; phase < interval; ++phase) {
                (void)line.Add({.schedule = {.minInterval = static_cast<uint8>(interval)}});
            }
        }

        const usize always = line.Add();
        line.Settle();
        Align(line);
        constexpr uint32 Passes = 240;
        for (uint32 pass = 0; pass < Passes; ++pass) {
            TouchAll(line);
            line.Step();
        }

        usize at = 0;
        for (uint32 interval = 2; interval <= 4; ++interval) {
            for (uint32 phase = 0; phase < interval; ++phase, ++at) {
                const SendLine::Object& object = line.At(at);
                CHECK(object.worstPasses <= interval + gap - 1);
                if (gap == 1) {
                    CHECK((object.arrivals == Passes / interval && object.worstPasses == interval));
                }
            }
        }

        CHECK(line.At(always).arrivals == Passes / gap);
    }
}

// 멀수록 드물다. 소유한 것과 단계를 끈 것은 거리와 무관하지만 자기 간격은 지킨다.
TEST(NetSendInterval_FartherActorsGoLessOften) {
    ReplicationTypes types;
    SendLine line(types);
    Look(line, 0.0);
    struct Case {
        double x;
        LineObjectDesc desc;
        uint32 interval;
    };
    const Case cases[] = {
        {100.0, {}, 1},
        {390.0, {}, 1},
        {550.0, {}, 2},
        {690.0, {}, 2},
        {950.0, {}, 4},
        {950.0, {.schedule = {.usesDistance = false}}, 1},
        {950.0, {.schedule = {.minInterval = 3, .usesDistance = false}}, 3},
        {550.0, {.schedule = {.minInterval = 3}}, 3},
        {950.0, {.owner = 0}, 1},
        {1'000.0, {.owner = 0}, 1},
        {1'340.0, {.owner = 0}, 1},
        {100'000.0, {.owner = 0}, 1},
        {100'000.0, {.owner = 0, .schedule = {.minInterval = 3}}, 3},
        {950.0, {.required = NetRequired::All}, 1},
        {950.0, {.required = NetRequired::All, .schedule = {.minInterval = 2}}, 2},
        {950.0, {.required = NetRequired::Owner}, 4},
        {950.0, {.owner = 0, .controller = 0}, 1},
    };
    for (const Case& given : cases) {
        (void)AddAt(line, given.x, given.desc);
    }

    line.Settle();
    Align(line);
    for (uint32 pass = 0; pass < 120; ++pass) {
        TouchAll(line);
        line.Step();
    }

    for (usize at = 0; at < line.Count(); ++at) {
        const SendLine::Object& object = line.At(at);
        const bool isRight =
            object.arrivals == 120 / cases[at].interval && object.worstPasses == cases[at].interval;
        if (!isRight) {
            printf("  case %zu arrived %u times, at most %u passes apart\n", at, object.arrivals,
                   object.worstPasses);
        }

        CHECK(isRight);
    }
}

// 보고 있는 것은 멀어도 매 패스 간다. 보기를 그치면 돌아간다. 필터를 바꾸면 거리도 잊는다.
TEST(NetSendInterval_ChangesTakeEffectAtOnce) {
    ReplicationTypes types;
    SendLine line(types);
    Look(line, 0.0);
    const usize watched = AddAt(line, 950.0);
    const usize shared = AddAt(line, 950.0);
    const usize slowed = AddAt(line, 0.0);
    line.Settle();
    const auto run = [&](usize at, uint32 interval) noexcept {
        Align(line);
        for (uint32 pass = 0; pass < 24; ++pass) {
            TouchAll(line);
            line.Step();
        }

        return line.At(at).arrivals == 24 / interval;
    };
    CHECK((run(watched, 4) && run(shared, 4) && run(slowed, 1)));
    const NetObjectId targets[] = {NetObjectId{}, line.At(watched).id};
    line.Server().SetViewTargets(line.bed.Connection(), targets);
    CHECK((run(watched, 1) && run(shared, 4)));
    line.Server().SetViewTargets(line.bed.Connection(), {});
    CHECK(run(watched, 4));
    CHECK(line.Server().SetFilter(line.At(shared).id, NetObjectFilter::Always, false));
    CHECK(run(shared, 1));
    CHECK(line.Server().SetSchedule(line.At(slowed).id, {.minInterval = 6}));
    CHECK((run(slowed, 6) && line.Server().ScheduleOf(line.At(slowed).id).minInterval == 6));
    line.Server().SetSendSettings({.intervals = {1, 2, 8}});
    CHECK(run(watched, 8));
    // 쓸 수 없는 값은 앞의 것을 둔다.
    for (const NetObjectSchedule& bad :
         {NetObjectSchedule{.priority = 0.0f}, NetObjectSchedule{.priority = -1.0f},
          NetObjectSchedule{.priority = platform::PlatformMath::QuietNaN<float>()},
          NetObjectSchedule{.minInterval = 0}}) {
        CHECK(line.Server().SetSchedule(line.At(slowed).id, bad).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(run(slowed, 6));
}

// 묶음은 뿌리의 거리와 위상을 함께 쓴다. 탄 사람과 차가 같은 패스에 간다.
TEST(NetSendInterval_PassengersGoWithTheirCar) {
    ReplicationTypes types;
    SendLine line(types);
    Look(line, 0.0);
    const usize car = AddAt(line, 950.0);
    for (uint32 rider = 0; rider < 4; ++rider) {
        Place(line, line.Add({.filter = NetObjectFilter::Spatial}), 950.0, car);
    }

    line.Settle();
    Align(line);
    for (uint32 pass = 0; pass < 24; ++pass) {
        TouchAll(line);
        line.Step();
        for (usize at = 1; at < line.Count(); ++at) {
            CHECK(line.At(at).seen == line.At(car).seen);
        }
    }

    CHECK(line.At(car).arrivals == 6);
}

// 생기고 없어지는 것과 RPC는 간격을 기다리지 않는다.
TEST(NetSendInterval_EventsDoNotWait) {
    ReplicationTypes types;
    SendLine line(types);
    const usize first = line.Add({.schedule = {.minInterval = 200}});
    line.Step();
    CHECK(line.HasArrived(first));
    line.Step();
    // 위상이 언제인지에 따라 바로 갈 수도 있다. 한 번 간 뒤에는 기다린다.
    line.Touch(first);
    line.Step();
    line.Touch(first);
    line.Step();
    CHECK((!line.HasArrived(first) && !line.packet.more));
    CHECK(!line.Server().IsSettled(line.bed.Connection()));
    line.Call(first, 10);
    line.Step();
    CHECK((line.Heard(first) == 1 && line.HasArrived(first)));
    line.Touch(first);
    line.Destroy(first);
    line.Step();
    CHECK(line.IsGone(first));
}

// 패킷 60개만큼 밀린 회선이다. 가장 낮은 것도 간다.
TEST(NetSendInterval_LowPrioritiesArriveInTheEnd) {
    ReplicationTypes types;
    struct Case {
        uint32 gap;
        float high;
        float low;
        uint32 packets; // 이 안에 두 번 간다
    };
    // 밀린 상대가 P를 기다리면 비의 제곱근 × P쯤이다.
    for (const Case& given : {Case{1, 100.0f, 0.1f, 5'000}, Case{3, 100.0f, 0.1f, 5'000},
                              Case{1, 1.0e6f, 1.0e-6f, 16'000}}) {
        SendLine line(types, {.gap = given.gap});
        const usize low = line.Add({.bytes = 700, .schedule = {.priority = given.low}});
        for (uint32 count = 0; count < 60; ++count) {
            (void)line.Add({.bytes = 700, .schedule = {.priority = given.high}});
        }

        line.Settle();
        while (line.At(low).arrivals < 2 && line.packets < given.packets) {
            for (usize at = 0; at < line.Count(); ++at) {
                if (line.HasArrived(at)) {
                    line.Touch(at);
                }
            }

            line.Step();
        }

        printf("  priority %g beside %g arrived every %u packets\n", static_cast<double>(given.low),
               static_cast<double>(given.high), line.WaitedPackets(low));
        CHECK(line.At(low).arrivals == 2);
        for (usize at = 1; at < line.Count(); ++at) {
            CHECK(line.WaitedPackets(at) <= 63);
        }
    }
}

// 잃은 것은 이미 기다린 만큼 앞선다.
TEST(NetSendInterval_LostUpdatesKeepTheirPlace) {
    ReplicationTypes types;
    SendLine line(types, {.lag = 4});
    for (uint32 count = 0; count < 40; ++count) {
        (void)line.Add({.bytes = 700});
    }

    line.Settle();
    const auto run = [&](uint32 count) noexcept {
        for (uint32 pass = 0; pass < count; ++pass) {
            for (usize at = 0; at < line.Count(); ++at) {
                if (line.HasArrived(at)) {
                    line.Touch(at);
                }
            }

            line.Step();
        }
    };
    run(100);
    CHECK((line.WaitedPackets(7) >= 35 && line.WaitedPackets(7) <= 41));
    line.dropWith = 7;
    run(100);
    CHECK((line.dropWith == SendLine::NoObject && line.At(7).arrivals >= 4));
    // 잃은 것을 아는 데 네 패스가 더 걸린다. 처음부터 다시 줄을 서면 80이다.
    CHECK((line.WaitedPackets(7) >= 41 && line.WaitedPackets(7) <= 48));
}

// 굶은 수를 센다. 회선이 풀리면 0이다.
TEST(NetSendInterval_StarvedObjectsAreCounted) {
    ReplicationTypes types;
    SendLine line(types);
    for (uint32 count = 0; count < 45; ++count) {
        (void)line.Add({.bytes = 700});
    }

    line.Settle();
    const uint32 connection = line.bed.Connection();
    CHECK(line.Server().LinkCounts(connection).starved == 0);
    TouchAll(line);
    uint32 most = 0;
    for (uint32 pass = 0; pass < 45; ++pass) {
        line.Step();
        const uint32 starved = line.Server().LinkCounts(connection).starved;
        CHECK((pass > 29 || starved == 0));
        most = starved > most ? starved : most;
    }

    CHECK((most >= 13 && most <= 15));
    line.Step();
    CHECK(line.Server().LinkCounts(connection).starved == 0);
    CHECK((line.Server().LinkCounts(0).starved == 0 && line.Server().LinkCounts(9).starved == 0));
}

} // namespace net_send_interval_tests_file
} // namespace rocks::net::test
