#include "InteractionNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/InteractionModifyTiming.h>
#include <GameplayInteractions/InteractionSlotUser.generated.h>
#include <GameplayInteractions/InteractionSlotUser.h>
#include <GameplayInteractions/Tasks/FindSlotTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotTask.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTask.generated.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTask.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.generated.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTask.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTask.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTask.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>

// 자리의 event를 듣는 노드의 시험이다(Docs/Design/SmartObject 6.5절).
namespace rocks::test {

namespace interaction_slot_event_tests_file {

namespace {

using namespace interaction_test;
using Reason = SmartObjectChangeReason;
using Status = StateTreeRunStatus;

bool AddTag(InteractionScene& scene, StringView name, uint16 slot = 0) noexcept {
    return scene.Objects().AddSlotTag(scene.Slot(slot), scene.Tag(name)).IsOk();
}

bool RemoveTag(InteractionScene& scene, StringView name) noexcept {
    return scene.Objects().RemoveSlotTag(scene.Slot(), scene.Tag(name)).IsOk();
}

// 상대의 자세를 보는 Root[T, N]이다. 자세가 풀리면 tree가 성공으로 끝난다.
struct StateSyncScene : NodeScene<SyncSlotTagStateTask> {
    StateSyncScene() noexcept {
        node.tagToMonitor = Tag("State.Sitting");
        node.breakEventTag = Tag("Event.Break");
        ready = ready && OnOwnSlot() && SucceedsOn(node.breakEventTag);
    }
};

// Event.Go로 함께 넘어가는 Root[T, N]이다. 넘어가면 tree가 성공으로 끝난다.
struct TransitionSyncScene : NodeScene<SyncSlotTagTransitionTask> {
    TransitionSyncScene() noexcept {
        node.transitionFromTag = Tag("State.Waiting");
        node.transitionToTag = Tag("State.Sitting");
        node.transitionEventTag = Tag("Event.Go");
        ready = ready && OnOwnSlot() && SucceedsOn(node.transitionEventTag);
    }
};

// 두 자리가 서로를 이은 정의와, 상대를 기다렸다가 함께 넘어가는 tree다:
//   Root[T, FindSlot] - Wait[Listen, Modify(State.Waiting), SyncTransition] - Shake[Modify, S]
struct HandshakeScene : NodeScene<FindSlotTask> {
    HandshakeScene() noexcept {
        node.tag = Tag("Link.Partner");
        const ObjectHandle wait = tree.Child(tree.root, "Wait");
        const ObjectHandle shake = tree.Child(tree.root, "Shake");
        auto& listen = tree.Add<ListenSlotEventsTask>(wait, "Listen");
        auto& waiting = tree.Add<ModifySlotTagTask>(wait, "Waiting");
        waiting.tag = Tag("State.Waiting");
        waiting.timing = InteractionModifyTiming::OnEnterUndoOnExit;
        auto& sync = tree.Add<SyncSlotTagTransitionTask>(wait, "Sync");
        sync.transitionFromTag = Tag("State.Waiting");
        sync.transitionToTag = Tag("State.Shaking");
        sync.transitionEventTag = Tag("Event.Go");
        auto& shaking = tree.Add<ModifySlotTagTask>(shake, "Shaking");
        shaking.tag = Tag("State.Shaking");
        shaking.timing = InteractionModifyTiming::OnEnterUndoOnExit;
        auto* const transition = tree.Get<StateTreeTransition>(
            tree.Goto(wait, StateTreeTransitionTrigger::OnEvent, shake));
        const auto from = FieldSegment<FindSlotTaskInstanceData>(tree, "resultSlot");
        const auto to = FieldSegment<SyncSlotTagTransitionTaskInstanceData>(tree, "targetSlot");
        ready = ready && transition != nullptr && OnOwnSlot("referenceSlot") &&
                tree.BindOwnSlot<ListenSlotEventsTaskInstanceData>(listen.id, "targetSlot") &&
                tree.BindOwnSlot<ModifySlotTagTaskInstanceData>(waiting.id, "targetSlot") &&
                tree.BindOwnSlot<ModifySlotTagTaskInstanceData>(shaking.id, "targetSlot") &&
                BindPath(tree, node.id, Segments(&from, 1), sync.id, Segments(&to, 1)) &&
                !tree.Task(shake, "S").IsNull();
        if (transition != nullptr) {
            transition->requiredEvent.tag = Tag("Event.Go");
        }

        for (const uint64 partner : {2u, 1u}) {
            auto& slot = definition.AddSlot(Vec3d(100.0 * static_cast<double>(partner), 0.0, 0.0));
            auto& link = definition.AddData<SmartObjectSlotLink>(slot);
            link.tag = Tag("Link.Partner");
            link.linkedSlotId = InteractionDefinition::SlotId(partner);
        }
    }
};

} // namespace

// 자기 자리의 event만 tree에 전한다.
TEST(InteractionListenSlotEvents_ForwardsTheEventsOfTheSlot) {
    NodeScene<ListenSlotEventsTask> scene;
    REQUIRE(scene.ready && scene.OnOwnSlot() && scene.SucceedsOn(scene.Tag("Event.Go")));
    static_cast<void>(scene.definition.AddSlot());
    static_cast<void>(scene.definition.AddSlot(Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    const tags::Tag go = scene.Tag("Event.Go");
    CHECK(scene.Objects().SendSlotEvent(scene.Slot(1), go, {}).IsOk());
    CHECK(user.Tick() == Status::Running);

    // 태그가 바뀐 것은 event가 아니다.
    CHECK(scene.Objects().AddSlotTag(scene.Slot(), go).IsOk());
    CHECK(user.Tick() == Status::Running);
    CHECK(scene.Objects().SendSlotEvent(scene.Slot(), scene.Tag("Event.Break"), {}).IsOk());
    CHECK(user.Tick() == Status::Running);
    CHECK(scene.Objects().SendSlotEvent(scene.Slot(), go, {}).IsOk());
    CHECK(user.Tick() == Status::Succeeded);

    // 나간 뒤에는 듣지 않는다.
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(scene.Objects().SendSlotEvent(scene.Slot(), go, {}).IsOk());
    static_cast<void>(logs.logs.Pump());
    CHECK(logs.capture.count == 0);
}

TEST(InteractionListenSlotEvents_ForwardsThePayload) {
    NodeScene<ListenSlotEventsTask> scene;
    REQUIRE(scene.ready && scene.OnOwnSlot() &&
            scene.SucceedsOn(scene.Tag("Event.Go"), GeneratedType<InteractionSlotUser>::Id()));
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    CHECK(scene.Objects().SendSlotEvent(scene.Slot(), scene.Tag("Event.Go"), {}).IsOk());
    CHECK(user.Tick() == Status::Running);
    {
        // tree는 사본을 갖는다.
        InstancedStruct<> payload;
        REQUIRE(payload.Emplace<InteractionSlotUser>(scene.world.Current().Objects().Types(),
                                                     scene.world.allocator));
        CHECK(scene.Objects().SendSlotEvent(scene.Slot(), scene.Tag("Event.Go"), payload).IsOk());
    }

    CHECK(user.Tick() == Status::Succeeded);
}

// 자세가 풀리면 자리와 tree에 한 번씩 알린다.
TEST(InteractionSyncSlotTagState_BreaksWhenTheTagGoes) {
    EventLog events;
    StateSyncScene scene;
    REQUIRE(scene.ready && scene.Open());
    REQUIRE(scene.Objects().Subscribe(scene.object, events.Listener()));
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && AddTag(scene, "State.Sitting") &&
            AddTag(scene, "State.Sitting.Cross"));
    events.count = 0;
    REQUIRE(user.Start() == Status::Running);

    // 하위 태그가 남아 있으면 아직 그 자세다.
    CHECK(RemoveTag(scene, "State.Sitting"));
    CHECK(events.Is({Reason::TagRemoved}) && user.Tick() == Status::Running);
    CHECK(RemoveTag(scene, "State.Sitting.Cross"));
    CHECK(events.Is({Reason::TagRemoved, Reason::TagRemoved, Reason::Event}));
    CHECK(events.seen[2].tag == scene.Tag("Event.Break") && events.seen[2].slot == scene.Slot());
    CHECK(user.Tick() == Status::Succeeded && events.Count(Reason::Event) == 1);
}

TEST(InteractionSyncSlotTagState_BreaksAtOnceWithoutTheTag) {
    EventLog events;
    StateSyncScene scene;
    REQUIRE(scene.ready && scene.Open());
    REQUIRE(scene.Objects().Subscribe(scene.object, events.Listener()));
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    events.count = 0;
    CHECK(user.Start() == Status::Running && events.Is({Reason::Event}));
    CHECK(user.Tick() == Status::Succeeded && events.Is({Reason::Event}));
}

// 먼저 나가는 쪽도 상대에게 알린다.
TEST(InteractionSyncSlotTagState_LeavingBreaks) {
    EventLog events;
    StateSyncScene scene;
    REQUIRE(scene.ready && scene.Open());
    REQUIRE(scene.Objects().Subscribe(scene.object, events.Listener()));
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && AddTag(scene, "State.Sitting"));
    events.count = 0;
    REQUIRE(user.Start() == Status::Running && events.count == 0);
    CHECK(user.Stop() && events.Is({Reason::Event}));
    CHECK(events.seen[0].tag == scene.Tag("Event.Break"));

    // 듣기를 멈췄다.
    CHECK(RemoveTag(scene, "State.Sitting"));
    CHECK(events.Is({Reason::Event, Reason::TagRemoved}));
}

// 상대가 준비되면 상대에게 알리고, 상대가 넘어가면 자기도 넘어간다.
TEST(InteractionSyncSlotTagTransition_FollowsThePartner) {
    EventLog events;
    TransitionSyncScene scene;
    REQUIRE(scene.ready && scene.Open());
    REQUIRE(scene.Objects().Subscribe(scene.object, events.Listener()));
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    events.count = 0;
    REQUIRE(user.Start() == Status::Running && events.count == 0);
    CHECK(AddTag(scene, "State.Shaking") && events.Is({Reason::TagAdded}));
    CHECK(AddTag(scene, "State.Waiting"));
    CHECK(events.Is({Reason::TagAdded, Reason::TagAdded, Reason::Event}));
    CHECK(events.seen[2].tag == scene.Tag("Event.Go"));

    // 알리기만 했다. 자기 tree는 상대를 기다린다.
    CHECK(user.Tick() == Status::Running);
    CHECK(AddTag(scene, "State.Sitting.Cross") && events.Count(Reason::Event) == 1);
    CHECK(user.Tick() == Status::Succeeded);
}

TEST(InteractionSyncSlotTagTransition_StartsFromWhereThePartnerIs) {
    for (const bool moved : {true, false}) {
        EventLog events;
        TransitionSyncScene scene;
        REQUIRE(scene.ready && scene.Open());
        REQUIRE(scene.Objects().Subscribe(scene.object, events.Listener()));
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()) && AddTag(scene, moved ? "State.Sitting" : "State.Waiting"));
        events.count = 0;
        REQUIRE(user.Start() == Status::Running);

        // 이미 넘어간 상대에게는 알릴 것이 없다.
        CHECK(events.count == (moved ? 0u : 1u));
        CHECK(user.Tick() == (moved ? Status::Succeeded : Status::Running));
        if (!moved) {
            CHECK(user.Stop());
        }
    }
}

// 상대가 event를 받는 그 자리에서 넘어가도 놓치지 않는다.
TEST(InteractionSyncSlotTagTransition_SeesAnAnswerInsideTheEvent) {
    for (const bool waitsAtStart : {true, false}) {
        EventLog events;
        TransitionSyncScene scene;
        REQUIRE(scene.ready && scene.Open());
        const auto answers = scene.Objects().Subscribe(
            scene.object, SmartObjectSubsystem::EventDelegate::CreateLambda(
                              [&scene, &events](const SmartObjectEvent& event) noexcept {
                                  events.Add(event);
                                  if (event.reason == Reason::Event) {
                                      CHECK(AddTag(scene, "State.Sitting"));
                                  }
                              }));
        InteractionUser user(scene);
        REQUIRE(answers && user.Sit(scene.Slot()));
        REQUIRE(!waitsAtStart || AddTag(scene, "State.Waiting"));
        REQUIRE(user.Start() == Status::Running);
        CHECK(waitsAtStart || AddTag(scene, "State.Waiting"));
        CHECK(events.Count(Reason::Event) == 1 && user.Tick() == Status::Succeeded);
        CHECK(events.Count(Reason::Event) == 1);
    }
}

// 같은 tree를 돌리는 둘이 함께 넘어간다. 먼저 온 쪽은 기다린다.
TEST(InteractionSyncSlotTagTransition_TwoUsersMoveTogether) {
    HandshakeScene scene;
    REQUIRE(scene.ready && scene.Open());
    const tags::Tag waiting = scene.Tag("State.Waiting");
    const tags::Tag shaking = scene.Tag("State.Shaking");
    InteractionUser first(scene);
    InteractionUser second(scene);
    REQUIRE(first.Sit(scene.Slot(0)) && second.Sit(scene.Slot(1)));
    REQUIRE(first.Start() == Status::Running);
    CHECK(first.Tick() == Status::Running && scene.Objects().HasSlotTag(scene.Slot(0), waiting));
    CHECK(!scene.Objects().HasSlotTag(scene.Slot(0), shaking));

    REQUIRE(second.Start() == Status::Running);
    CHECK(first.Tick() == Status::Running && second.Tick() == Status::Running);
    CHECK(scene.tree.log.Count("S", TestCall::EnterState) == 2);
    for (const uint16 slot : {uint16{0}, uint16{1}}) {
        CHECK(!scene.Objects().HasSlotTag(scene.Slot(slot), waiting));
        CHECK(scene.Objects().HasSlotTag(scene.Slot(slot), shaking));
    }

    CHECK(first.Stop() && second.Stop());
    CHECK(!scene.Objects().HasSlotTag(scene.Slot(0), shaking) &&
          !scene.Objects().HasSlotTag(scene.Slot(1), shaking));
}

} // namespace interaction_slot_event_tests_file

} // namespace rocks::test
