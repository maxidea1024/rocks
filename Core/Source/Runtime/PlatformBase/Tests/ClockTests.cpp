#include <TestSupport/Test.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <Platform/ProcessMemory.h>
#include <Platform/VirtualMemory.h>

using namespace rocks;
namespace clock_tests_file {

using namespace rocks::platform;

namespace {

// Clock.h가 약속한 tick → ns 관계(초·나머지로 나눈 소수 버림)를 시험 쪽에서 따로 계산한다.
uint64 TicksToNanoseconds(uint64 ticks, uint64 frequency) {
    constexpr uint64 NanosecondsPerSecond = 1000000000;
    return ticks / frequency * NanosecondsPerSecond +
           ticks % frequency * NanosecondsPerSecond / frequency;
}

} // namespace

TEST(PlatformMonotonicTickFrequencyIsPositiveAndStable) {
    const uint64 frequency = MonotonicTickFrequency();
    CHECK(frequency != 0);
    for (int attempt = 0; attempt < 16; ++attempt) {
        CHECK(MonotonicTickFrequency() == frequency);
    }
}

TEST(PlatformMonotonicTicksDoNotDecrease) {
    uint64 previous = MonotonicTicks();
    for (int attempt = 0; attempt < 4096; ++attempt) {
        const uint64 current = MonotonicTicks();
        CHECK(current >= previous);
        previous = current;
    }
}

// MonotonicNanoseconds는 MonotonicTicks와 같은 원천이다. 두 tick 읽기 사이에서 읽은 ns는 두 tick을
// 같은 규칙으로 바꾼 값 사이에 있어야 한다. 원천이 다르면(예: 한쪽만 절전 시간을 포함하거나 기준
// 시점이 다르면) 이 구간을 벗어난다. 시간 문턱 없이 순서만 본다.
TEST(PlatformMonotonicNanosecondsShareTickSource) {
    const uint64 frequency = MonotonicTickFrequency();
    for (int attempt = 0; attempt < 1024; ++attempt) {
        const uint64 before = MonotonicTicks();
        const uint64 nanoseconds = MonotonicNanoseconds();
        const uint64 after = MonotonicTicks();
        CHECK(TicksToNanoseconds(before, frequency) <= nanoseconds);
        CHECK(nanoseconds <= TicksToNanoseconds(after, frequency));
    }
}

// 두 시계로 잰 같은 구간의 길이도 일치해야 한다(구간 끝을 tick 읽기로 감싼다).
TEST(PlatformMonotonicElapsedAgreesBetweenTicksAndNanoseconds) {
    const uint64 frequency = MonotonicTickFrequency();
    const uint64 outerStart = MonotonicTicks();
    const uint64 startNanoseconds = MonotonicNanoseconds();
    const uint64 innerStart = MonotonicTicks();
    uint64 spin = 0;
    for (int index = 0; index < 100000; ++index) {
        spin += static_cast<uint64>(index);
    }
    CHECK(spin != 0);
    const uint64 innerEnd = MonotonicTicks();
    const uint64 endNanoseconds = MonotonicNanoseconds();
    const uint64 outerEnd = MonotonicTicks();
    const uint64 elapsed = endNanoseconds - startNanoseconds;
    CHECK(elapsed <=
          TicksToNanoseconds(outerEnd, frequency) - TicksToNanoseconds(outerStart, frequency));
    CHECK(elapsed >=
          TicksToNanoseconds(innerEnd, frequency) - TicksToNanoseconds(innerStart, frequency));
}
// 프로세스의 CPU 시간은 이 스레드가 일한 만큼 이상 는다. 벽시계의 문턱을 두지 않고 늘 때까지 돈다.
TEST(PlatformProcessCpuTimeGrowsWithWork) {
    uint64 before = 0;
    REQUIRE(TryProcessCpuTime(before));
    uint64 after = before;
    uint64 spin = 0;
    while (after < before + 20'000'000) {
        for (uint64 index = 0; index < 100'000; ++index) {
            spin += index * spin + 1;
        }

        uint64 now = 0;
        REQUIRE(TryProcessCpuTime(now));
        REQUIRE(now >= after);
        after = now;
    }

    CHECK(spin != 0);
    CpuTimes times;
    if (QueryCpuTimes(times) == CpuTimesQuery::Ok) {
        CHECK(times.process * 100 >= after); // 같은 값을 뒤에 읽었다
    }
}

// 쓴 만큼 는다. 쓰지 않은 예약은 들지 않으므로 쪽마다 쓴다. 할당기가 주는 블록은 앞서 해제한,
// 아직 상주하는 것일 수 있어 OS에서 새 쪽을 얻는다.
TEST(PlatformProcessResidentMemoryGrowsWithTouchedPages) {
    uint64 before = 0;
    REQUIRE((TryProcessResidentMemory(before) && before > 0));
    constexpr usize Bytes = usize{64} << 20;
    VirtualMemoryRegion region;
    REQUIRE(region.Reserve(Bytes));
    REQUIRE(region.Commit(0, Bytes));
    bool isRead = true;
    bool isGrown = false;
    // 메모리가 모자란 기계에서는 OS가 그사이 쪽을 거둘 수 있다. 그러면 다시 쓴다.
    for (int32 attempt = 0; attempt < 1'000 && isRead && !isGrown; ++attempt) {
        MemorySet(region.Address(), attempt, Bytes);
        uint64 after = 0;
        isRead = TryProcessResidentMemory(after);
        isGrown = after >= before + Bytes / 2;
    }

    CHECK(region.Release());
    CHECK((isRead && isGrown));
}

} // namespace clock_tests_file
