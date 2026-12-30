#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>
#include <TextureStreaming/DeviceMemoryBudget.h>

using namespace rocks;
// 장치가 텍스처를 만들지 못했을 때 용량을 배우고 되돌리는 규칙이다(Docs/Design/TextureStreaming
// 5.10.5절).
namespace texture_streaming_pressure_tests_file {

using namespace rocks::streaming;

namespace {

constexpr uint64 Unlimited = NumericLimits<uint64>::Max();
constexpr uint32 MinWait = DeviceMemoryPressure::MinWaitTicks;
constexpr uint32 MaxWait = DeviceMemoryPressure::MaxWaitTicks;
constexpr StreamingRoom Large{.shareBytes = 100000, .temporaryBytes = 100};

// 상한을 올릴 때까지의 Tick 수다. limit 안에 올리지 않으면 0이다.
uint32 TicksToRaise(DeviceMemoryPressure& pressure, const StreamingRoom& room,
                    uint32 limit = MaxWait * 2) noexcept {
    for (uint32 tick = 1; tick <= limit; ++tick) {
        if (pressure.Tick(room)) {
            return tick;
        }
    }

    return 0;
}

} // namespace

// 실패하기 전에는 아무것도 줄이지 않는다.
TEST(TextureStreaming_PressureStartsWithoutALimit) {
    DeviceMemoryPressure pressure;
    CHECK(pressure.CeilingBytes() == Unlimited && pressure.Generation() == 0);
    CHECK(TicksToRaise(pressure, Large) == 0);
    for (const uint64 share : {uint64{0}, uint64{1000}, Unlimited}) {
        const StreamingRoom room = pressure.Limit({.shareBytes = share, .temporaryBytes = 50});
        CHECK(room.shareBytes == share && room.temporaryBytes == 50);
    }
}

// 두 몫의 합이 배운 용량을 넘지 않는다. 임시 상한은 용량의 4분의 1까지다.
TEST(TextureStreaming_PressureLimitsBothParts) {
    DeviceMemoryPressure pressure;
    CHECK(pressure.NoteFailure(1000, 0));
    CHECK(pressure.CeilingBytes() == 1000 && pressure.Generation() == 1);
    StreamingRoom room = pressure.Limit({.shareBytes = Unlimited, .temporaryBytes = 5000});
    CHECK(room.shareBytes == 750 && room.temporaryBytes == 250);
    room = pressure.Limit({.shareBytes = 5000, .temporaryBytes = 100});
    CHECK(room.shareBytes == 900 && room.temporaryBytes == 100);
    room = pressure.Limit({.shareBytes = 300, .temporaryBytes = 5000});
    CHECK(room.shareBytes == 300 && room.temporaryBytes == 250);

    // 쓰던 것이 없는데 실패해도 임시 상한은 0이 되지 않는다. 하나씩은 해 본다.
    for (const uint64 live : {uint64{0}, uint64{1}, uint64{3}}) {
        DeviceMemoryPressure empty;
        CHECK(empty.NoteFailure(live, 0));
        room = empty.Limit(Large);
        CHECK(room.temporaryBytes == 1);
        CHECK(room.shareBytes == (live > 1 ? live - 1 : 0));
    }
}

// 낮추기 전에 시작한 전송이 뒤이어 실패해도 더 낮추지 않는다. 그러나 다시 기다리게는 한다.
TEST(TextureStreaming_PressureLowersOncePerGeneration) {
    DeviceMemoryPressure pressure;
    const uint32 begun = pressure.Generation();
    CHECK(pressure.NoteFailure(1000, begun));
    CHECK(!pressure.NoteFailure(600, begun) && !pressure.NoteFailure(200, begun));
    CHECK(pressure.CeilingBytes() == 1000 && pressure.Generation() == 1);
    CHECK(TicksToRaise(pressure, Large, MinWait - 1) == 0);
    CHECK(!pressure.NoteFailure(200, begun));
    CHECK(TicksToRaise(pressure, Large) == MinWait);

    // 낮춘 뒤에 시작한 것이 실패하면 더 낮춘다. 더 큰 값으로 올리지는 않는다.
    CHECK(pressure.NoteFailure(400, pressure.Generation()));
    CHECK(pressure.CeilingBytes() == 400);
    CHECK(pressure.NoteFailure(900, pressure.Generation()));
    CHECK(pressure.CeilingBytes() == 400);
}

// 한동안 실패가 없으면 임시 상한만큼 올리고, 원래 상한에 닿으면 없앤다.
TEST(TextureStreaming_PressureRisesUntilItIsGone) {
    DeviceMemoryPressure pressure;
    CHECK(pressure.NoteFailure(1000, 0));
    const StreamingRoom room{.shareBytes = 1200, .temporaryBytes = 100};
    CHECK(TicksToRaise(pressure, room) == MinWait && pressure.CeilingBytes() == 1100);
    CHECK(TicksToRaise(pressure, room) == MinWait && pressure.CeilingBytes() == 1200);
    CHECK(TicksToRaise(pressure, room) == MinWait && pressure.CeilingBytes() == Unlimited);
    CHECK(TicksToRaise(pressure, room) == 0);
    // 없앤 뒤에는 옛 generation의 실패도 다시 낮춘다.
    CHECK(pressure.NoteFailure(500, 0) && pressure.CeilingBytes() == 500);

    // 임시 상한이 아주 작아도 16분의 1씩은 오른다.
    DeviceMemoryPressure slow;
    CHECK(slow.NoteFailure(1600, 0));
    CHECK(TicksToRaise(slow, {.shareBytes = 100000, .temporaryBytes = 1}) == MinWait);
    CHECK(slow.CeilingBytes() == 1700);

    // 풀에 끝이 없으면 배운 값의 두 배에서 없앤다. 그러지 않으면 끝없이 올린다.
    DeviceMemoryPressure unbounded;
    const StreamingRoom endlessRoom{.shareBytes = Unlimited, .temporaryBytes = 400};
    CHECK(unbounded.NoteFailure(1000, 0));
    CHECK(TicksToRaise(unbounded, endlessRoom) == MinWait);
    CHECK(unbounded.CeilingBytes() == 1400);
    CHECK(TicksToRaise(unbounded, endlessRoom) == MinWait);
    CHECK(unbounded.CeilingBytes() == 1800);
    CHECK(TicksToRaise(unbounded, endlessRoom) == MinWait);
    CHECK(unbounded.CeilingBytes() == Unlimited);

    // 아주 큰 값도 넘치지 않고 올린다.
    DeviceMemoryPressure endless;
    CHECK(endless.NoteFailure(Unlimited - 10, 0));
    CHECK(TicksToRaise(endless, {.shareBytes = Unlimited, .temporaryBytes = 100}) == MinWait);
    CHECK(endless.CeilingBytes() == Unlimited);
}

// 올린 뒤 바로 또 실패하면 두 배씩 오래 기다린다. 한동안 괜찮았으면 처음 길이로 돌아온다.
TEST(TextureStreaming_PressureWaitsLongerWhenItKeepsFailing) {
    DeviceMemoryPressure pressure;
    CHECK(pressure.NoteFailure(1000, 0));
    for (const uint32 wait : {MinWait, MinWait * 2, MinWait * 4, MaxWait, MaxWait}) {
        CHECK(TicksToRaise(pressure, Large) == wait);
        CHECK(TicksToRaise(pressure, Large, MinWait - 1) == 0);
        CHECK(pressure.NoteFailure(1000, pressure.Generation()));
        CHECK(pressure.CeilingBytes() == 1000);
    }

    CHECK(TicksToRaise(pressure, Large) == MaxWait);
    CHECK(TicksToRaise(pressure, Large, MinWait) == 0);
    CHECK(pressure.NoteFailure(1000, pressure.Generation()));
    CHECK(TicksToRaise(pressure, Large) == MinWait);
}

} // namespace texture_streaming_pressure_tests_file
