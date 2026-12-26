#include "InteractionNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTask.h>
#include <GameplayInteractions/Tasks/FindSlotTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotTask.h>
#include <GameplayInteractions/Tasks/GetSlotActorTask.generated.h>
#include <GameplayInteractions/Tasks/GetSlotActorTask.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTask.generated.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTask.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTask.generated.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTask.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.generated.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.h>
#include <GameplayInteractions/Tasks/SendSlotEventTask.generated.h>
#include <GameplayInteractions/Tasks/SendSlotEventTask.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTask.generated.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTask.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTask.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTask.h>

// 자리가 비었거나 없어진 노드와, 태그를 비운 노드의 시험이다(Docs/Design/SmartObject 6.5절).
namespace rocks::test {

namespace interaction_node_input_tests_file {

namespace {

using namespace interaction_test;
using Status = StateTreeRunStatus;

constexpr const char* TagError = "State Tree ({Asset}) node ({Node}) needs a tag in {Member}";
constexpr const char* EventError =
    "State Tree ({Asset}) node ({Node}) needs an event tag or a payload";

// 빈 자리와 없어진 자리로 시작한 결과가 expected이고 까닭을 한 번 알리는지 본다. Handle은 입력
// name의 형식이고, configure(scene)은 노드를 채운다.
template <class Task, class Handle = SmartObjectSlotHandle, class Configure>
void CheckUnusableSlots(StringView name, Status expected, Configure configure) noexcept {
    for (const bool stale : {false, true}) {
        NodeScene<Task> scene;
        REQUIRE(scene.ready);
        configure(scene);
        const SmartObjectSlotHandle slot = stale ? StaleSlot : SmartObjectSlotHandle{};
        Handle input;
        if constexpr (IsSameV<Handle, SmartObjectSlotHandle>) {
            input = slot;
        } else {
            input.slot = slot;
        }

        using Data = typename NodeScene<Task>::Data;
        REQUIRE(FeedInput<Data>(scene.tree, scene.node.id, name, input) && scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(user.StartAndTick() == expected);
        CHECK(logs.Count(LogLevel::Error, EmptySlotError) == (stale ? 0u : 1u));
        CHECK(logs.Count(LogLevel::Warning, GoneSlotWarning) == (stale ? 1u : 0u));
        CHECK(user.runner.IsActive() == (expected == Status::Running));
        if (user.runner.IsActive()) {
            CHECK(user.Stop());
        }
    }
}

// 태그를 비운 노드가 컴파일되지 않고 message를 count번 알리는지 본다.
template <class Task>
void CheckEmptyTags(StringView input, const char* message, uint32 count) noexcept {
    NodeScene<Task> scene;
    REQUIRE(scene.ready && scene.OnOwnSlot(input));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(scene.tree.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, message) == count);
}

} // namespace

TEST(InteractionNodes_NeedAUsableSlot) {
    const auto nothing = [](auto&) noexcept {};
    CheckUnusableSlots<FindSlotTask>("referenceSlot", Status::Failed, [](auto& scene) noexcept {
        scene.node.tag = scene.Tag("Link.Partner");
    });
    CheckUnusableSlots<FindSlotEntranceTask>("referenceSlot", Status::Failed, nothing);
    CheckUnusableSlots<GetSlotEntranceTagsTask, SmartObjectEntranceHandle>("entrance",
                                                                           Status::Failed, nothing);
    CheckUnusableSlots<GetSlotActorTask>("targetSlot", Status::Failed, nothing);
    CheckUnusableSlots<ListenSlotEventsTask>("targetSlot", Status::Failed, nothing);
    CheckUnusableSlots<ModifySlotTagTask>("targetSlot", Status::Failed, [](auto& scene) noexcept {
        scene.node.tag = scene.Tag("State.Waiting");
    });
    CheckUnusableSlots<SetSlotEnabledTask>("targetSlot", Status::Failed, nothing);
    CheckUnusableSlots<SyncSlotTagStateTask>(
        "targetSlot", Status::Failed, [](auto& scene) noexcept {
            scene.node.tagToMonitor = scene.Tag("State.Waiting");
            scene.node.breakEventTag = scene.Tag("Event.Break");
        });
    CheckUnusableSlots<SyncSlotTagTransitionTask>(
        "targetSlot", Status::Failed, [](auto& scene) noexcept {
            scene.node.transitionFromTag = scene.Tag("State.Waiting");
            scene.node.transitionToTag = scene.Tag("State.Shaking");
            scene.node.transitionEventTag = scene.Tag("Event.Go");
        });

    // 받을 자리가 없어도 상태가 할 일은 남는다.
    CheckUnusableSlots<SendSlotEventTask>("targetSlot", Status::Running, [](auto& scene) noexcept {
        scene.node.eventTag = scene.Tag("Event.Go");
    });
}

TEST(InteractionNodes_NeedTheirTags) {
    CheckEmptyTags<FindSlotTask>("referenceSlot", TagError, 1);
    CheckEmptyTags<ModifySlotTagTask>("targetSlot", TagError, 1);
    CheckEmptyTags<SyncSlotTagStateTask>("targetSlot", TagError, 2);
    CheckEmptyTags<SyncSlotTagTransitionTask>("targetSlot", TagError, 3);
    CheckEmptyTags<SendSlotEventTask>("targetSlot", EventError, 1);
}

} // namespace interaction_node_input_tests_file

} // namespace rocks::test
