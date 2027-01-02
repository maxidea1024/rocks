#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/NetEventLedger.h>
#include <Gameplay/NetSteppable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 예측을 다시 돌 때 이미 알린 일을 가려내는 기록의 시험이다(Docs/Design/GameNetworking 9.23절).
// 게임의 객체가 그것을 받는 것은 NetStepSubsystem의 시험이 본다.
using namespace rocks;
namespace net_event_ledger_tests_file {

namespace {

constexpr NetEventKey Jump{.kind = 1};
constexpr NetEventKey Land{.kind = 2};
constexpr ObjectHandle Mine{.slot = 3, .generation = 1};
constexpr ObjectHandle Other{.slot = 4, .generation = 1};

struct Bed {
    // tick을 처음 돈다. happens면 key의 일이 난다.
    bool Once(uint64 tick, NetEventKey key = Jump, ObjectHandle object = Mine) noexcept {
        return ledger.Once(object, tick, key);
    }

    // first부터 last까지 다시 돈다. 일은 tick at에서만 나고, 결과는 그것을 알려야 하는지다.
    bool Rerun(uint64 first, uint64 last, uint64 at) noexcept {
        bool isNew = false;
        for (uint64 tick = first; tick <= last; ++tick) {
            isNew = (tick == at && Once(tick)) || isNew;
            ledger.NoteRerun(Mine, tick);
        }

        return isNew;
    }

    uint32 Cancelled(uint64 beforeTick) noexcept {
        uint32 count = 0;
        NetEventLedger::Event event;
        while (ledger.TakeCancelled(beforeTick, event)) {
            CHECK((event.object == Mine && event.key == Jump));
            ++count;
        }

        return count;
    }

    SystemAllocator allocator;
    NetEventLedger ledger{allocator};
};

} // namespace

TEST(NetEventLedger_TellsEachEventOnceInATick) {
    Bed bed;
    CHECK(bed.Once(10));
    CHECK(!bed.Once(10));
    CHECK(bed.Once(10, Land));
    CHECK(bed.Once(10, {.kind = 1, .value = 1}));
    CHECK(bed.Once(10, Jump, Other));
    CHECK(!bed.Once(10, Jump, Other));
    // 처음 도는 동안에는 이어진 tick도 다른 일이다.
    CHECK(bed.Once(11));
    // 한 바퀴 돈 자리에 앞의 것이 남지 않는다.
    CHECK(bed.Once(10 + NetEventLedger::TickCount));
    CHECK(bed.Cancelled(1'000) == 0);

    // 손으로 만든 문맥은 늘 참이고 바로 돈다.
    uint32 ran = 0;
    const NetStepContext context;
    CHECK((context.Once(Jump) && context.Once(Jump)));
    context.Defer([&ran]() noexcept { ++ran; });
    CHECK(ran == 1);
}

// 상태의 tick이 10이고 20까지 돌았다. 일은 15에서 났다.
TEST(NetEventLedger_MatchesWhatMovedByOneTick) {
    struct Case {
        uint64 at;
        bool isNew;
        uint32 cancelled;
    };
    for (const Case& one : {Case{15, false, 0}, Case{14, false, 0}, Case{16, false, 0},
                            Case{13, true, 1}, Case{17, true, 1}, Case{0, false, 1}}) {
        Bed bed;
        CHECK(bed.Once(15));
        bed.ledger.BeginRepair(10);
        CHECK(bed.ledger.IsRepairing());
        CHECK(bed.Rerun(11, 20, one.at) == one.isNew);
        bed.ledger.EndRepair(true);
        CHECK(!bed.ledger.IsRepairing());
        CHECK(bed.Cancelled(20) == one.cancelled);
        // 옮겨 간 자리에서 다시 견준다.
        bed.ledger.BeginRepair(10);
        CHECK(!bed.Rerun(11, 20, one.at));
        bed.ledger.EndRepair(true);
        CHECK(bed.Cancelled(20) == 0);
    }
}

TEST(NetEventLedger_MatchesTheOldestFirst) {
    Bed bed;
    CHECK((bed.Once(14) && bed.Once(15) && bed.Once(16)));
    bed.ledger.BeginRepair(10);
    for (uint64 tick = 11; tick <= 20; ++tick) {
        if (tick >= 15 && tick <= 17) {
            CHECK(!bed.Once(tick)); // 셋이 모두 한 tick 밀렸다
            CHECK(!bed.Once(tick));
        }

        bed.ledger.NoteRerun(Mine, tick);
    }

    bed.ledger.EndRepair(true);
    CHECK(bed.Cancelled(20) == 0);
}

// 상태의 tick과 그다음 것은 서버에서 한 tick 먼저 일어나 상태에 들어 있을 수 있다.
TEST(NetEventLedger_TreatsWhatTheStateMayHoldAsConfirmed) {
    {
        Bed bed;
        CHECK(bed.Once(11));
        bed.ledger.BeginRepair(10);
        CHECK(!bed.Rerun(11, 20, 0));
        bed.ledger.EndRepair(true);
        CHECK(bed.Cancelled(20) == 0);
    }

    {
        // 확인된 tick의 일이 이쪽에서 한 tick 늦게 다시 났다.
        Bed bed;
        CHECK(bed.Once(10));
        bed.ledger.BeginRepair(10);
        CHECK(!bed.Rerun(11, 20, 11));
        bed.ledger.EndRepair(true);
        CHECK(bed.Cancelled(20) == 0);
    }

    {
        // 확인된 것이 한 tick 밀려도 그 뒤의 것은 제 짝을 지킨다.
        Bed bed;
        CHECK((bed.Once(10) && bed.Once(12)));
        bed.ledger.BeginRepair(10);
        CHECK(!bed.Once(11));
        bed.ledger.NoteRerun(Mine, 11);
        CHECK(!bed.Once(12));
        bed.ledger.NoteRerun(Mine, 12);
        bed.ledger.EndRepair(true);
        CHECK(bed.Cancelled(20) == 0);
    }

    {
        // 이어진 두 번은 저마다 제 짝이 있다. 셋째는 새 일이다.
        Bed bed;
        CHECK((bed.Once(10) && bed.Once(11)));
        bed.ledger.BeginRepair(10);
        CHECK(!bed.Once(11));
        bed.ledger.NoteRerun(Mine, 11);
        CHECK(bed.Once(12));
        bed.ledger.NoteRerun(Mine, 12);
        bed.ledger.EndRepair(true);
        CHECK(bed.Cancelled(20) == 0);
    }
}

// 가장 새 tick의 일은 다음 스텝으로 밀렸을 수 있다.
TEST(NetEventLedger_WaitsForTheNextTickBeforeItCancelsTheNewest) {
    for (const bool isShifted : {true, false}) {
        Bed bed;
        CHECK(bed.Once(20));
        for (uint32 round = 0; round < 2; ++round) {
            bed.ledger.BeginRepair(12 + round);
            CHECK(!bed.Rerun(13 + round, 20, 0));
            bed.ledger.EndRepair(true);
            CHECK(bed.Cancelled(20) == 0);
        }

        if (isShifted) {
            CHECK(!bed.Once(21));
        }

        CHECK(bed.Cancelled(21) == (isShifted ? 0 : 1));
        CHECK(bed.Once(22)); // 이제 새 일이다
    }
}

// 다시 돌지 않은 객체의 일과, 놓기만 한 때의 일은 그대로 둔다.
TEST(NetEventLedger_KeepsWhatDidNotRunAgain) {
    Bed bed;
    bool isNoted = false;
    CHECK((bed.Once(15) && bed.Once(15, Jump, Other)));
    bed.ledger.BeginRepair(10);
    CHECK(!bed.Rerun(11, 20, 15));
    bed.ledger.EndRepair(true);
    CHECK(bed.Cancelled(20) == 0);
    CHECK(!bed.Once(15, Jump, Other));

    bed.ledger.BeginRepair(10);
    CHECK(!bed.Rerun(11, 17, 0));
    bed.ledger.EndRepair(false);
    CHECK(bed.Cancelled(20) == 0);
    CHECK(!bed.Once(15));

    // 그만둔 재실행에서 새로 난 일은 알리지 않았으므로 다음에 다시 알린다.
    for (const bool isOver : {false, true, true}) {
        bed.ledger.BeginRepair(10);
        CHECK(bed.Rerun(11, 20, 18) == !isNoted);
        bed.ledger.EndRepair(isOver);
        isNoted = isOver;
    }
}

// 미룬 것은 끝난 뒤 부른 차례로 꺼낸다. 도중에 그만두면 버린다.
TEST(NetEventLedger_DefersOnlyDuringARepair) {
    Bed bed;
    uint32 order = 0;
    const auto add = [&](uint32 digit) noexcept {
        auto function = Delegate<void()>::CreateLambda(
            [&order, digit]() noexcept { order = order * 10 + digit; });
        return bed.ledger.TryDefer(Mine, function);
    };
    CHECK(!add(1));
    bed.ledger.BeginRepair(10);
    CHECK((add(1) && add(2)));
    bed.ledger.EndRepair(true);
    Array<NetEventLedger::Deferred> taken = bed.ledger.TakeDeferred();
    REQUIRE(taken.Size() == 2);
    taken[0].function.Execute();
    taken[1].function.Execute();
    CHECK((order == 12 && bed.ledger.TakeDeferred().IsEmpty()));

    bed.ledger.BeginRepair(10);
    CHECK(add(3));
    bed.ledger.EndRepair(false);
    CHECK(bed.ledger.TakeDeferred().IsEmpty());
}

// 똑같이 다시 돌면 아무것도 새로 알리지 않고 아무것도 거두지 않는다.
TEST(NetEventLedger_SaysNothingWhenARerunRepeatsTheSameEvents) {
    for (uint32 seed = 1; seed <= 50; ++seed) {
        Bed bed;
        uint64 random = seed * 0x9E37'79B9'7F4A'7C15ull;
        const auto next = [&random](uint64 limit) noexcept {
            random ^= random << 13;
            random ^= random >> 7;
            random ^= random << 17;
            return random % limit;
        };
        bool happened[512]{};
        uint64 state = 0;
        for (uint64 tick = 1; tick < 512; ++tick) {
            happened[tick] = next(3) == 0;
            CHECK((!happened[tick] || bed.Once(tick)));
            CHECK(bed.Cancelled(tick) == 0);
            if (next(4) != 0) {
                continue;
            }

            const uint64 oldest = tick > 60 ? tick - 60 : 0;
            state = state > oldest ? state : oldest;
            state += next(tick - state + 1);
            bed.ledger.BeginRepair(state);
            for (uint64 again = state + 1; again <= tick; ++again) {
                CHECK((!happened[again] || !bed.Once(again)));
                bed.ledger.NoteRerun(Mine, again);
            }

            bed.ledger.EndRepair(true);
            CHECK(bed.Cancelled(tick) == 0);
        }
    }
}

// 메모리가 모자라면 소리가 나지 않는 것보다 두 번 나는 쪽이다.
TEST(NetEventLedger_TellsAgainWhenItCannotRemember) {
    SystemAllocator system;
    for (uint64 failAt = 1; failAt <= 4; ++failAt) {
        test::NFailAllocator failing(system);
        failing.FailFromAttempt(failAt);
        NetEventLedger ledger(failing);
        CHECK(ledger.Once(Mine, 10, Jump));
        CHECK(ledger.Once(Mine, 10, Land));
        ledger.BeginRepair(9);
        uint32 ran = 0;
        auto function = Delegate<void()>::CreateLambda([&ran]() noexcept { ++ran; });
        if (!ledger.TryDefer(Mine, function)) {
            function.Execute();
            CHECK(ran == 1);
        }

        ledger.EndRepair(true);
    }
}

} // namespace net_event_ledger_tests_file
