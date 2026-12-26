#include "InteractionNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/InteractionModifyTiming.h>
#include <GameplayInteractions/InteractionTagOperation.h>
#include <GameplayInteractions/InteractionTriggerTiming.h>
#include <GameplayInteractions/Tasks/FindSlotTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotTask.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.generated.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.h>
#include <GameplayInteractions/Tasks/SendSlotEventTask.generated.h>
#include <GameplayInteractions/Tasks/SendSlotEventTask.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTask.generated.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTask.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>

// 정한 때에 자리를 바꾸거나 event를 보내는 노드의 시험이다(Docs/Design/SmartObject 6.5절).
namespace rocks::test {

namespace interaction_slot_change_tests_file {

namespace {

using namespace interaction_test;
using Status = StateTreeRunStatus;

constexpr usize EndingCount = 3;

// tree를 끝내는 방법이다.
enum class Ending : uint8 {
    Succeeded,
    Failed,
    Stopped
};

constexpr Ending Endings[EndingCount] = {Ending::Succeeded, Ending::Failed, Ending::Stopped};

bool End(InteractionUser& user, Ending ending) noexcept {
    switch (ending) {
    case Ending::Succeeded:
        return user.Finish(StateTreeFinishTaskType::Succeeded) == Status::Succeeded;
    case Ending::Failed:
        return user.Finish(StateTreeFinishTaskType::Failed) == Status::Failed;
    case Ending::Stopped:
        return user.Stop();
    }

    return false;
}

struct ModifyCase {
    InteractionModifyTiming timing;
    bool stopIsFailure;
    // 도는 동안 바뀌어 있는지다.
    bool during;
    // Endings의 순서로, 끝난 뒤 바뀌어 있는지다.
    bool after[EndingCount];
};

constexpr ModifyCase ModifyCases[] = {
    {InteractionModifyTiming::OnEnterUndoOnExit, true, true, {false, false, false}},
    {InteractionModifyTiming::OnEnter, true, true, {true, true, true}},
    {InteractionModifyTiming::OnExit, true, false, {true, true, true}},
    {InteractionModifyTiming::OnExitFailed, true, false, {false, true, true}},
    {InteractionModifyTiming::OnExitFailed, false, false, {false, true, false}},
    {InteractionModifyTiming::OnExitSucceeded, true, false, {true, false, false}},
    {InteractionModifyTiming::OnExitSucceeded, false, false, {true, false, true}},
};

// 모든 때와 끝에서 자리가 표대로 바뀌는지 본다. configure(scene)은 노드를 채우고, reset(scene)은
// 자리를 바뀌기 전으로 돌리고, changed(scene)은 바뀌었는지를 준다.
template <class Task, class Configure, class Reset, class Changed>
void CheckModifyTimings(Configure configure, Reset reset, Changed changed) noexcept {
    for (const ModifyCase& each : ModifyCases) {
        NodeScene<Task> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot());
        scene.node.timing = each.timing;
        scene.node.handleExternalStopAsFailure = each.stopIsFailure;
        configure(scene);
        REQUIRE(scene.Open());
        for (usize index = 0; index < EndingCount; ++index) {
            CHECK(scene.Objects().SetSlotEnabled(scene.Slot(), true).IsOk());
            InteractionUser user(scene);
            REQUIRE(user.Sit(scene.Slot()));
            reset(scene);
            REQUIRE(!changed(scene) && user.Start() == Status::Running);
            CHECK(changed(scene) == each.during);
            CHECK(user.Tick() == Status::Running && changed(scene) == each.during);
            CHECK(End(user, Endings[index]));
            CHECK(changed(scene) == each.after[index]);
            CHECK(user.Release());
        }
    }
}

bool HasWaiting(InteractionScene& scene) noexcept {
    return scene.Objects().HasSlotTag(scene.Slot(), scene.Tag("State.Waiting"));
}

void SetWaiting(InteractionScene& scene, bool has) noexcept {
    const tags::Tag tag = scene.Tag("State.Waiting");
    CHECK((has ? scene.Objects().AddSlotTag(scene.Slot(), tag)
               : scene.Objects().RemoveSlotTag(scene.Slot(), tag))
              .IsOk());
}

// 찾은 자리를 바꾸는 tree다: Root[T, FindSlot] - Use[Modify(State.Waiting), Disable]. 0번 자리가
// 1번 자리에 이어져 있다.
struct FoundSlotScene : NodeScene<FindSlotTask> {
    explicit FoundSlotScene(InteractionModifyTiming timing) noexcept {
        node.tag = Tag("Link.Partner");
        const ObjectHandle use = tree.Child(tree.root, "Use");
        auto& modify = tree.Add<ModifySlotTagTask>(use, "Modify");
        modify.tag = Tag("State.Waiting");
        modify.timing = timing;
        auto& disable = tree.Add<SetSlotEnabledTask>(use, "Disable");
        disable.enableSlot = false;
        disable.timing = timing;
        const auto from = FieldSegment<FindSlotTaskInstanceData>(tree, "resultSlot");
        const auto tagged = FieldSegment<ModifySlotTagTaskInstanceData>(tree, "targetSlot");
        const auto disabled = FieldSegment<SetSlotEnabledTaskInstanceData>(tree, "targetSlot");
        ready = ready && OnOwnSlot("referenceSlot") &&
                BindPath(tree, node.id, Segments(&from, 1), modify.id, Segments(&tagged, 1)) &&
                BindPath(tree, node.id, Segments(&from, 1), disable.id, Segments(&disabled, 1));
        auto& link = definition.AddData<SmartObjectSlotLink>(definition.AddSlot());
        link.tag = Tag("Link.Partner");
        link.linkedSlotId = InteractionDefinition::SlotId(2);
        static_cast<void>(definition.AddSlot(Vec3d(100.0, 0.0, 0.0)));
    }

    // 두 노드가 slot을 바꾸어 놓았는지다.
    bool IsChanged(uint16 slot) noexcept {
        const bool tagged = Objects().HasSlotTag(Slot(slot), Tag("State.Waiting"));
        CHECK(Objects().IsSlotEnabled(Slot(slot)) != tagged);
        return tagged;
    }
};

} // namespace

// 나갈 때 하는 노드는 그때 이어진 자리를 바꾸고, 되돌리는 노드는 들어갈 때의 자리를 되돌린다.
TEST(InteractionSlotChange_FollowsTheBindingWhenLeaving) {
    for (const InteractionModifyTiming timing :
         {InteractionModifyTiming::OnExit, InteractionModifyTiming::OnExitFailed,
          InteractionModifyTiming::OnEnterUndoOnExit}) {
        const bool undoes = timing == InteractionModifyTiming::OnEnterUndoOnExit;
        FoundSlotScene scene(timing);
        REQUIRE(scene.ready && scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot(0)) && user.Start() == Status::Running);
        CHECK(!scene.IsChanged(0) && scene.IsChanged(1) == undoes);
        CHECK(scene.Read(user, [&](FindSlotTaskInstanceData& data) noexcept {
            data.resultSlot = scene.Slot(0);
        }));
        CHECK(user.Stop());
        CHECK(scene.IsChanged(0) == !undoes && !scene.IsChanged(1));
    }
}

// 나갈 때 자리가 이미 없으면 아무 말 없이 나간다.
TEST(InteractionSlotChange_LeavesAGoneSlotAlone) {
    for (const ModifyCase& each : ModifyCases) {
        FoundSlotScene scene(each.timing);
        REQUIRE(scene.ready && scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot(0)) && user.Start() == Status::Running);
        REQUIRE(scene.Objects().Destroy(scene.object));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(user.Stop() && scene.tree.log.Count("T", TestCall::ExitState) == 1);
        static_cast<void>(logs.logs.Pump());
        CHECK(logs.capture.count == 0);
    }
}

TEST(InteractionModifySlotTag_AddsAtEachTiming) {
    CheckModifyTimings<ModifySlotTagTask>(
        [](auto& scene) noexcept {
            scene.node.tag = scene.Tag("State.Waiting");
            scene.node.operation = InteractionTagOperation::Add;
        },
        [](InteractionScene& scene) noexcept { SetWaiting(scene, false); },
        [](InteractionScene& scene) noexcept { return HasWaiting(scene); });
}

TEST(InteractionModifySlotTag_RemovesAtEachTiming) {
    CheckModifyTimings<ModifySlotTagTask>(
        [](auto& scene) noexcept {
            scene.node.tag = scene.Tag("State.Waiting");
            scene.node.operation = InteractionTagOperation::Remove;
        },
        [](InteractionScene& scene) noexcept { SetWaiting(scene, true); },
        [](InteractionScene& scene) noexcept { return !HasWaiting(scene); });
}

// 되돌리는 노드는 자기가 바꾼 것만 되돌린다.
TEST(InteractionModifySlotTag_UndoKeepsWhatWasThere) {
    for (const bool adds : {true, false}) {
        NodeScene<ModifySlotTagTask> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot());
        scene.node.tag = scene.Tag("State.Waiting");
        scene.node.operation =
            adds ? InteractionTagOperation::Add : InteractionTagOperation::Remove;
        scene.node.timing = InteractionModifyTiming::OnEnterUndoOnExit;
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        SetWaiting(scene, adds);
        REQUIRE(user.Start() == Status::Running);
        CHECK(HasWaiting(scene) == adds);
        CHECK(user.Stop() && HasWaiting(scene) == adds);
    }
}

TEST(InteractionSetSlotEnabled_ChangesAtEachTiming) {
    for (const bool enables : {true, false}) {
        CheckModifyTimings<SetSlotEnabledTask>(
            [=](auto& scene) noexcept { scene.node.enableSlot = enables; },
            [=](InteractionScene& scene) noexcept {
                CHECK(scene.Objects().SetSlotEnabled(scene.Slot(), !enables).IsOk());
            },
            [=](InteractionScene& scene) noexcept {
                return scene.Objects().IsSlotEnabled(scene.Slot()) == enables;
            });
    }
}

// 들어갈 때 이미 꺼져 있던 자리는 나갈 때도 꺼져 있다.
TEST(InteractionSetSlotEnabled_UndoRestoresTheValueBefore) {
    NodeScene<SetSlotEnabledTask> scene;
    REQUIRE(scene.ready && scene.OnOwnSlot());
    scene.node.enableSlot = false;
    scene.node.timing = InteractionModifyTiming::OnEnterUndoOnExit;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && scene.Objects().SetSlotEnabled(scene.Slot(), false));
    REQUIRE(user.Start() == Status::Running);
    CHECK(user.Stop() && !scene.Objects().IsSlotEnabled(scene.Slot()));
}

TEST(InteractionSendSlotEvent_SendsAtEachTiming) {
    struct Case {
        InteractionTriggerTiming timing;
        bool stopIsFailure;
        usize during;
        usize after[EndingCount];
    };

    const Case cases[] = {
        {InteractionTriggerTiming::OnEnter, true, 1, {1, 1, 1}},
        {InteractionTriggerTiming::OnExit, true, 0, {1, 1, 1}},
        {InteractionTriggerTiming::OnExitFailed, true, 0, {0, 1, 1}},
        {InteractionTriggerTiming::OnExitFailed, false, 0, {0, 1, 0}},
        {InteractionTriggerTiming::OnExitSucceeded, true, 0, {1, 0, 0}},
        {InteractionTriggerTiming::OnExitSucceeded, false, 0, {1, 0, 1}},
    };
    for (const Case& each : cases) {
        EventLog events;
        NodeScene<SendSlotEventTask> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot());
        scene.node.eventTag = scene.Tag("Event.Go");
        scene.node.timing = each.timing;
        scene.node.handleExternalStopAsFailure = each.stopIsFailure;
        REQUIRE(scene.Open() && scene.Objects().Subscribe(scene.object, events.Listener()));
        for (usize index = 0; index < EndingCount; ++index) {
            InteractionUser user(scene);
            REQUIRE(user.Sit(scene.Slot()));
            events.count = 0;
            REQUIRE(user.Start() == Status::Running);
            CHECK(events.count == each.during);
            CHECK(End(user, Endings[index]) && events.count == each.after[index]);
            if (events.count != 0) {
                CHECK(events.seen[0].reason == SmartObjectChangeReason::Event);
                CHECK(events.seen[0].slot == scene.Slot());
                CHECK(events.seen[0].tag == scene.Tag("Event.Go") && !events.seen[0].payload);
            }

            CHECK(user.Release());
        }
    }
}

// 태그 없이 payload만 보내도 된다.
TEST(InteractionSendSlotEvent_SendsAPayload) {
    EventLog events;
    NodeScene<SendSlotEventTask> scene;
    REQUIRE(scene.ready && scene.OnOwnSlot());
    REQUIRE(scene.node.payload.Emplace<state_tree_fixture::TestContextValue>(
        scene.tree.scene.env.types, scene.tree.scene.env.allocator));
    REQUIRE(scene.Open() && scene.Objects().Subscribe(scene.object, events.Listener()));
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    events.count = 0;
    REQUIRE(user.Start() == Status::Running);
    CHECK(events.count == 1 && events.seen[0].payload && events.seen[0].tag == tags::Tag{});
    CHECK(user.Stop());
}

TEST(InteractionSendSlotEvent_ReselectSendsAgain) {
    for (const bool again : {true, false}) {
        EventLog events;
        NodeScene<SendSlotEventTask> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot());
        scene.node.eventTag = scene.Tag("Event.Go");
        scene.node.triggerOnReselect = again;
        auto* const transition = scene.tree.Get<StateTreeTransition>(
            scene.tree.Goto(scene.tree.root, StateTreeTransitionTrigger::OnEvent, scene.tree.root));
        REQUIRE(transition != nullptr);
        transition->requiredEvent.tag = scene.Tag("Event.Break");
        REQUIRE(scene.Open() && scene.Objects().Subscribe(scene.object, events.Listener()));
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        events.count = 0;
        REQUIRE(user.Start() == Status::Running && events.count == 1);
        CHECK(user.runner.SendEvent(scene.Tag("Event.Break")));
        CHECK(user.Tick() == Status::Running);
        CHECK(events.count == (again ? 2u : 1u));
        CHECK(user.Stop());
    }
}

} // namespace interaction_slot_change_tests_file

} // namespace rocks::test
