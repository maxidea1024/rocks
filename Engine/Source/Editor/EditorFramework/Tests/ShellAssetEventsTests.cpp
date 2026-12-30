#include <EditorFramework/Shell/ShellAssetEvents.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셸 에셋 알림 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.4절 3): 같은 revision은
// 다시 알리지 않음, 묶이지 않은 listener 거부, 알리는 중 구독(이번 알림은 받지 않고 다음부터),
// 알리는 중 해제(차례가 아직이면 불리지 않음), 알리는 중 더한 구독의 해제, 재진입 Publish 무시.
using namespace rocks;

namespace shell_asset_events_tests_file {

using editor::ShellAssetEvents;

namespace {

// 알림 기록이다(listener가 무엇을 했는지 시험이 본다).
struct Recorder {
    ShellAssetEvents* events = nullptr;
    uint64 calls[4] = {};
    uint64 last[4] = {};
    // 첫 listener가 알림 안에서 할 일이다.
    uint64 removeDuring = 0;
    bool subscribeDuring = false;
    uint64 subscribedDuring = 0;
    bool publishDuring = false;
};

ShellAssetEvents::Listener Listen(Recorder& recorder, usize slot) noexcept {
    Recorder* target = &recorder;
    return ShellAssetEvents::Listener::CreateLambda([target, slot](uint64 revision) noexcept {
        ++target->calls[slot];
        target->last[slot] = revision;
        if (slot != 0) {
            return;
        }

        if (target->removeDuring != 0) {
            target->events->Unsubscribe(target->removeDuring);
            target->removeDuring = 0;
        }

        if (target->subscribeDuring) {
            target->subscribeDuring = false;
            auto added = target->events->Subscribe(Listen(*target, 3));
            target->subscribedDuring = added ? added.Value() : 0;
        }

        if (target->publishDuring) {
            target->publishDuring = false;
            target->events->Publish(revision + 100);
        }
    });
}

} // namespace

TEST(ShellAssetEvents_PublishesOnChange) {
    SystemAllocator allocator;
    ShellAssetEvents events(allocator);
    Recorder recorder;
    recorder.events = &events;
    CHECK(events.Subscribe(ShellAssetEvents::Listener()).Error() == ErrorCode::InvalidArgument);
    auto first = events.Subscribe(Listen(recorder, 0));
    auto second = events.Subscribe(Listen(recorder, 1));
    REQUIRE(first && second && first.Value() != 0 && first.Value() != second.Value());

    events.Publish(5);
    CHECK(recorder.calls[0] == 1 && recorder.calls[1] == 1 && recorder.last[1] == 5);
    CHECK(events.Revision() == 5);
    // 같은 revision은 다시 알리지 않는다.
    events.Publish(5);
    CHECK(recorder.calls[0] == 1 && recorder.calls[1] == 1);

    events.Unsubscribe(second.Value());
    events.Unsubscribe(second.Value());
    events.Unsubscribe(9999);
    events.Publish(6);
    CHECK(recorder.calls[0] == 2 && recorder.calls[1] == 1);
}

TEST(ShellAssetEvents_ChangesDuringPublish) {
    SystemAllocator allocator;
    ShellAssetEvents events(allocator);
    Recorder recorder;
    recorder.events = &events;
    auto first = events.Subscribe(Listen(recorder, 0));
    auto second = events.Subscribe(Listen(recorder, 1));
    auto third = events.Subscribe(Listen(recorder, 2));
    REQUIRE(first && second && third);

    // 첫 listener가 둘째를 빼고(차례가 아직 — 불리지 않는다) 새로 구독한다(이번에는 받지 않는다).
    recorder.removeDuring = second.Value();
    recorder.subscribeDuring = true;
    events.Publish(1);
    CHECK(recorder.calls[0] == 1 && recorder.calls[1] == 0 && recorder.calls[2] == 1);
    CHECK(recorder.subscribedDuring != 0 && recorder.calls[3] == 0);

    events.Publish(2);
    CHECK(recorder.calls[0] == 2 && recorder.calls[1] == 0 && recorder.calls[2] == 2);
    CHECK(recorder.calls[3] == 1 && recorder.last[3] == 2);

    // 알리는 중 더한 구독을 같은 알림 안에서 빼면 옮기지 않는다.
    recorder.subscribeDuring = true;
    events.Publish(3);
    const uint64 added = recorder.subscribedDuring;
    CHECK(added != 0);
    events.Unsubscribe(added);
    recorder.subscribedDuring = 0;
    const uint64 before = recorder.calls[3];
    events.Publish(4);
    CHECK(recorder.calls[3] == before + 1);

    // 다시 구독하고 그 알림 안에서 바로 빼면 다음 알림에 없다.
    recorder.subscribeDuring = true;
    recorder.removeDuring = 0;
    events.Publish(5);
    const uint64 pending = recorder.subscribedDuring;
    REQUIRE(pending != 0);
    recorder.removeDuring = pending;
    const uint64 slotThree = recorder.calls[3];
    events.Publish(6);
    // 빠진 것은 pending에서 옮겨진 뒤의 구독이다(첫 listener가 앞 차례라 불리기 전에 빠진다).
    CHECK(recorder.calls[3] == slotThree + 1);

    // 재진입 Publish는 무시한다(알리는 중 다른 revision을 알리지 않는다).
    recorder.publishDuring = true;
    const uint64 firstCalls = recorder.calls[0];
    events.Publish(7);
    CHECK(recorder.calls[0] == firstCalls + 1 && events.Revision() == 7);
}

} // namespace shell_asset_events_tests_file
