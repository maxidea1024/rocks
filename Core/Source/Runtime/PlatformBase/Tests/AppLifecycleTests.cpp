#include <Platform/AppLifecycle.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace app_lifecycle_tests_file {

using namespace rocks::platform;

namespace {

constexpr uint32 Capacity = AppLifecycleQueue::Capacity;

struct PostContext {
    AppLifecycleQueue* queue = nullptr;
    AppLifecycleEvent event = AppLifecycleEvent::LowMemory;
    uint32 count = 0;
};

void PostMany(void* context) noexcept {
    const PostContext& post = *static_cast<PostContext*>(context);
    for (uint32 index = 0; index < post.count; ++index) {
        post.queue->Post(post.event);
    }
}

constinit Atomic<uint32> wakes;

void CountWake() noexcept {
    (void)wakes.FetchAdd<MemoryOrder::Relaxed>(1);
}

} // namespace

TEST(PlatformAppLifecycle_KeepsOrder) {
    AppLifecycleQueue queue;
    queue.Post(AppLifecycleEvent::Deactivated);
    queue.Post(AppLifecycleEvent::EnteredBackground);
    queue.Post(AppLifecycleEvent::EnteredForeground);

    // 자리가 모자라면 나머지는 다음에 나온다.
    AppLifecycleEvent events[Capacity];
    REQUIRE(queue.Take(events, 2) == 2);
    CHECK(events[0] == AppLifecycleEvent::Deactivated);
    CHECK(events[1] == AppLifecycleEvent::EnteredBackground);
    REQUIRE(queue.Take(events, Capacity) == 1);
    CHECK(events[0] == AppLifecycleEvent::EnteredForeground);
    CHECK(queue.Take(events, Capacity) == 0 && queue.MergedCount() == 0);
}

// 같은 상태를 다시 알리는 이벤트는 한 번만 나온다.
TEST(PlatformAppLifecycle_SkipsRepeatedState) {
    AppLifecycleQueue queue;
    queue.Post(AppLifecycleEvent::Activated);
    queue.Post(AppLifecycleEvent::EnteredForeground);
    AppLifecycleEvent events[Capacity];
    CHECK(queue.Take(events, Capacity) == 0);
    queue.Post(AppLifecycleEvent::Deactivated);
    queue.Post(AppLifecycleEvent::Deactivated);
    queue.Post(AppLifecycleEvent::LowMemory);
    queue.Post(AppLifecycleEvent::LowMemory);
    CHECK(queue.Take(events, Capacity) == 3 && events[0] == AppLifecycleEvent::Deactivated);
}

// 상태는 아직 꺼내지 않은 이벤트까지 반영한다.
TEST(PlatformAppLifecycle_StateFollowsPosts) {
    AppLifecycleQueue queue;
    CHECK(queue.State().active && !queue.State().background && queue.State().audioFocus);
    queue.Post(AppLifecycleEvent::Deactivated);
    queue.Post(AppLifecycleEvent::EnteredBackground);
    queue.Post(AppLifecycleEvent::AudioFocusLostTransient);
    CHECK(!queue.State().active && queue.State().background && !queue.State().audioFocus);
    queue.Post(AppLifecycleEvent::EnteredForeground);
    queue.Post(AppLifecycleEvent::Activated);
    queue.Post(AppLifecycleEvent::AudioFocusGained);
    CHECK(queue.State().active && !queue.State().background && queue.State().audioFocus);

    // Duck은 소리를 낼 수 있는 상태다. LowMemory와 WillTerminate는 상태를 바꾸지 않는다.
    queue.Post(AppLifecycleEvent::AudioFocusLost);
    queue.Post(AppLifecycleEvent::AudioFocusDuck);
    queue.Post(AppLifecycleEvent::LowMemory);
    queue.Post(AppLifecycleEvent::WillTerminate);
    CHECK(queue.State().active && !queue.State().background && queue.State().audioFocus);
}

// 차면 묶음마다 마지막 것만 차례대로 남는다. 종료 이벤트는 사라지지 않는다.
TEST(PlatformAppLifecycle_MergesWhenFull) {
    AppLifecycleQueue queue;
    queue.Post(AppLifecycleEvent::WillTerminate);
    queue.Post(AppLifecycleEvent::LowMemory);
    queue.Post(AppLifecycleEvent::AudioFocusLost);
    for (uint32 index = 3; index < Capacity; ++index) {
        queue.Post(index % 2 != 0 ? AppLifecycleEvent::EnteredBackground
                                  : AppLifecycleEvent::EnteredForeground);
    }

    CHECK(queue.MergedCount() == 0);
    queue.Post(AppLifecycleEvent::Deactivated);

    AppLifecycleEvent events[Capacity];
    REQUIRE(queue.Take(events, Capacity) == 5);
    CHECK(events[0] == AppLifecycleEvent::WillTerminate);
    CHECK(events[1] == AppLifecycleEvent::LowMemory);
    CHECK(events[2] == AppLifecycleEvent::AudioFocusLost);
    CHECK(events[3] == AppLifecycleEvent::EnteredBackground);
    CHECK(events[4] == AppLifecycleEvent::Deactivated);
    CHECK(queue.MergedCount() == Capacity - 4);
}

// 여러 스레드가 넣어도 꺼낸 수와 합친 수를 더하면 넣은 수다.
TEST(PlatformAppLifecycle_PostsFromThreads) {
    constexpr uint32 PostCount = 1000;
    AppLifecycleQueue queue;
    PostContext memory{&queue, AppLifecycleEvent::LowMemory, PostCount};
    PostContext focus{&queue, AppLifecycleEvent::AudioFocusGained, PostCount};
    Thread first;
    Thread second;
    REQUIRE(first.Start(&PostMany, &memory) == ThreadStatus::Success);
    const bool started = second.Start(&PostMany, &focus) == ThreadStatus::Success;
    AppLifecycleEvent events[Capacity];
    uint64 taken = queue.Take(events, Capacity);
    CHECK(first.Join() == ThreadStatus::Success);
    REQUIRE(started);
    CHECK(second.Join() == ThreadStatus::Success);
    taken += queue.Take(events, Capacity);
    CHECK(taken + queue.MergedCount() == 2 * PostCount);
}

// 프로세스 큐에 넣으면 건 함수가 불린다.
TEST(PlatformAppLifecycle_WakesHost) {
    // 앞서 창을 만든 시험의 이벤트가 남아 있을 수 있다.
    AppLifecycleEvent events[Capacity];
    while (TakeAppLifecycleEvents(events, Capacity) != 0) {
    }

    wakes.Store<MemoryOrder::Relaxed>(0);
    SetAppLifecycleWake(&CountWake);
    PostAppLifecycleEvent(AppLifecycleEvent::LowMemory);
    SetAppLifecycleWake(nullptr);
    PostAppLifecycleEvent(AppLifecycleEvent::LowMemory);
    CHECK(wakes.Load<MemoryOrder::Relaxed>() == 1);
    CHECK(TakeAppLifecycleEvents(events, Capacity) == 2);
    CHECK(events[0] == AppLifecycleEvent::LowMemory && events[1] == AppLifecycleEvent::LowMemory);
}

TEST(PlatformAppLifecycle_NamesEveryEvent) {
    for (uint32 index = 0; index < AppLifecycleEventCount; ++index) {
        const char* name = AppLifecycleEventName(static_cast<AppLifecycleEvent>(index));
        CHECK(name != nullptr && name[0] != 'U');
    }
}

} // namespace app_lifecycle_tests_file
