#include <Core/Move.h>
#include <Graphics/CountedDeviceMemory.h>
#include <Graphics/DeviceMemoryCounter.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

using namespace rocks;
// 장치 메모리를 세는 시험이다(Docs/Design/TextureStreaming 5.10.1절).
namespace device_memory_counter_tests_file {

using namespace rocks::graphics;

namespace {

bool Holds(const DeviceMemoryCounter& counter, uint64 streamed, uint64 retiring,
           uint64 other) noexcept {
    const DeviceMemoryUsage usage = counter.Usage();
    return usage.streamedTextureBytes == streamed && usage.retiringStreamedBytes == retiring &&
           usage.otherBytes == other;
}

constexpr uint32 Rounds = 20000;

void CountMany(void* context) noexcept {
    DeviceMemoryCounter& counter = *static_cast<DeviceMemoryCounter*>(context);
    for (uint32 round = 0; round < Rounds; ++round) {
        CountedDeviceMemory streamed(counter, 3 + round % 5, true);
        const CountedDeviceMemory other(counter, 2, false);
        streamed.BeginRetiring();
    }
}

} // namespace

// 스트리밍 텍스처와 그 밖의 것을 따로 세고, 사라질 때 뺀다.
TEST(DeviceMemoryCounter_CountsWhileTheMemoryLives) {
    DeviceMemoryCounter counter;
    CHECK(Holds(counter, 0, 0, 0));
    {
        const CountedDeviceMemory streamed(counter, 100, true);
        const CountedDeviceMemory other(counter, 7, false);
        CHECK(streamed.Bytes() == 100 && other.Bytes() == 7);
        CHECK(Holds(counter, 100, 0, 7));
        const CountedDeviceMemory empty;
        CHECK(empty.Bytes() == 0);
        CHECK(Holds(counter, 100, 0, 7));
    }

    CHECK(Holds(counter, 0, 0, 0));
}

// 놓은 스트리밍 텍스처는 해제될 때까지 두 칸에 든다. 그 밖의 것은 놓아도 그대로다.
TEST(DeviceMemoryCounter_RetiringMemoryStaysUntilItIsFreed) {
    DeviceMemoryCounter counter;
    CountedDeviceMemory streamed(counter, 100, true);
    CountedDeviceMemory other(counter, 7, false);
    streamed.BeginRetiring();
    streamed.BeginRetiring();
    other.BeginRetiring();
    CHECK(Holds(counter, 100, 100, 7));

    // 회수 대기로 옮겨도 한 번만 센다.
    CountedDeviceMemory retired = Move(streamed);
    CHECK(streamed.Bytes() == 0 && retired.Bytes() == 100);
    CHECK(Holds(counter, 100, 100, 7));
    retired = CountedDeviceMemory();
    CHECK(Holds(counter, 0, 0, 7));
    other = CountedDeviceMemory();
    CHECK(Holds(counter, 0, 0, 0));
}

// 옮겨 넣으면 전에 들던 것을 빼고 새것을 든다. 자기 자신으로 옮겨도 그대로다.
TEST(DeviceMemoryCounter_MoveReplacesTheHeldMemory) {
    DeviceMemoryCounter counter;
    CountedDeviceMemory held(counter, 5, false);
    held = CountedDeviceMemory(counter, 30, true);
    CHECK(Holds(counter, 30, 0, 0));
    CountedDeviceMemory& same = held;
    held = Move(same);
    CHECK(held.Bytes() == 30);
    CHECK(Holds(counter, 30, 0, 0));

    // 빈 값은 놓을 것이 없다.
    CountedDeviceMemory moved = Move(held);
    held.BeginRetiring();
    CHECK(Holds(counter, 30, 0, 0));
    moved.BeginRetiring();
    CHECK(Holds(counter, 30, 30, 0));
}

// 여러 스레드가 만들고 놓아도 합이 맞는다.
TEST(DeviceMemoryCounter_ThreadsAddUp) {
    constexpr uint32 ThreadCount = 4;
    DeviceMemoryCounter counter;
    const CountedDeviceMemory kept(counter, 11, true);
    platform::Thread threads[ThreadCount];
    for (platform::Thread& thread : threads) {
        REQUIRE(thread.Start(&CountMany, &counter) == platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        if (thread.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("DeviceMemoryCounter test thread failed to join");
        }
    }

    CHECK(Holds(counter, 11, 0, 0));
}

} // namespace device_memory_counter_tests_file
