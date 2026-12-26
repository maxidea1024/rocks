#include "InteractionAgentTestSupport.h"
#include "InteractionScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Shapes.h>
#include <GameplayInteractions/Script/SmartObjectSystem.generated.h>
#include <GameplayInteractions/Script/SmartObjectSystem.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <SmartObjects/SmartObjectRequestFilter.h>

// Sparks가 자리를 쓰는 SmartObjectUse와, 컴포넌트가 알리는 event의 시험이다(Docs/Design/SmartObject
// 7.2절).
namespace rocks::test {

namespace smart_object_use_tests_file {

namespace {

using namespace interaction_test;
using Status = StateTreeRunStatus;
using Slots = SmartObjectSlotState;

constexpr StringView Text =
    R"spark(class Sitter : Actor {
    var Controller: AiController? = null;
    var InPlace: int32 = 0;
    // 0이 아니면 멈춘다.
    var Stop: int32 = 0;
    // 1은 쓰는 중, 2는 성공, 3은 실패, 4는 시작하지 못함이다.
    var State: int32 = 0;
    // 1은 External, 2는 SlotInvalidated다.
    var Why: int32 = 0;
    var Waits: int32 = 0;

    async fn Sit() {
        let objects = World.System<SmartObjectSystem>();
        let claim = objects.ClaimNearest(SmartObjectSearch(), vec3(0.0, 0.0, 0.0), vec3(1000.0, 1000.0, 9000.0), Controller) ?? return;
        var started: SmartObjectUse? = null;
        if (InPlace == 0) {
            started = objects.Use(Controller, claim);
        } else {
            started = objects.UseAt(Controller, claim);
        }

        State = 4;
        if (let use = started) {
            State = 1;
            Launch(Watch(use));
            await use.Finished;
            State = 3;
            if (let done = use) {
                if (done.IsFinished() && done.Succeeded()) {
                    State = 2;
                }

                if (done.AbortReason() == InteractionAbortReason.External) {
                    Why = 1;
                } else if (done.AbortReason() == InteractionAbortReason.SlotInvalidated) {
                    Why = 2;
                }
            }
        }
    }

    async fn Watch(use: SmartObjectUse) {
        while (Stop == 0) {
            await NextTick();
            Waits = Waits + 1;
        }

        use?.Abort();
    }

    on Start() {
        Launch(Sit());
    }
}

class Listener : Actor {
    var Source: SmartObjectComponent? = null;
    var User: Actor? = null;
    var Claims: int32 = 0;
    var Sent: int32 = 0;
    var Others: int32 = 0;

    on Source.OnSmartObjectEvent(change: SmartObjectEvent, interactor: Actor?) {
        let objects = World.System<SmartObjectSystem>();
        if (change.Reason == SmartObjectChangeReason.SlotClaimed && interactor == User &&
            objects.IsSlotValid(change.Slot)) {
            Claims = Claims + 1;
        } else if (change.Reason == SmartObjectChangeReason.Event && change.EventTag == Tag("Event.Go") &&
                   objects.IsSameObject(change.SmartObject, change.Slot.SmartObject)) {
            Sent = Sent + 1;
        } else {
            Others = Others + 1;
        }
    }
}
)spark";

constexpr StringView Names[] = {
    "Sitter",          "Sitter.Controller", "Sitter.InPlace", "Sitter.Stop",     "Sitter.State",
    "Sitter.Why",      "Sitter.Waits",      "Listener",       "Listener.Source", "Listener.User",
    "Listener.Claims", "Listener.Sent",     "Listener.Others"};

constexpr test::script_runtime::NamedProgram Program{Text, Names};

// Sitter.State의 값이다.
enum class Sitting : uint8 {
    Waiting,
    Using,
    Succeeded,
    Failed,
    NotStarted
};

// Sitter.Why의 값이다.
enum class Stopped : uint8 {
    Normally,
    External,
    SlotInvalidated
};

uint32 Entered(const InteractionScene& scene) noexcept {
    return scene.tree.log.Count("T", TestCall::EnterState);
}

// Sitter 하나가 자리를 쓰는 World다.
struct UseScene : Scripted<AgentScene> {
    UseScene() noexcept : Scripted(Program) {
    }

    // agent의 Controller로 쓰기 시작한다. inPlace면 걷지 않는다.
    bool Sit(bool inPlace) noexcept {
        return OpenWithAgent() && SitWith(agent.ai, inPlace);
    }

    bool SitWith(ObjectHandle controller, bool inPlace) noexcept {
        sitter = SpawnScript("Sitter", [&](ObjectHandle actor) noexcept {
            return SetObject(actor, "Sitter.Controller", controller) &&
                   SetInt(actor, "Sitter.InPlace", inPlace ? 1 : 0);
        });
        return !sitter.IsNull() && world.Frames(ScriptStartFrames);
    }

    bool RunsTheTree() noexcept {
        return world.RunUntil([&]() noexcept { return Entered(*this) != 0; }, MoveFrameLimit);
    }

    bool Is(Sitting state, Stopped why = Stopped::Normally) noexcept {
        return IntIs(sitter, "Sitter.State", static_cast<int64>(state)) &&
               IntIs(sitter, "Sitter.Why", static_cast<int64>(why));
    }

    ObjectHandle sitter;
};

} // namespace

// 걸어가서 tree를 돌리고, 끝나면 기다리던 스크립트가 결과를 본다.
TEST(SmartObjectUse_WaitsForTheTree) {
    for (const bool inPlace : {false, true}) {
        for (const bool succeeds : {true, false}) {
            UseScene scene;
            REQUIRE(scene.Sit(inPlace) && scene.RunsTheTree());
            // World를 여는 동안에는 시험 World에 없는 충돌 profile의 Warning이 있다.
            Logs logs;
            CHECK(scene.IsAgentAt(inPlace ? AgentStart : EntrancePlace));
            CHECK(scene.StateOf(scene.Slot()) == Slots::Occupied && scene.Is(Sitting::Using));

            scene.hook.FinishWith(succeeds ? StateTreeFinishTaskType::Succeeded
                                           : StateTreeFinishTaskType::Failed);
            REQUIRE(scene.world.Frames(UseTask::EndFrames));
            CHECK(scene.Is(succeeds ? Sitting::Succeeded : Sitting::Failed));
            CHECK(scene.StateOf(scene.Slot()) == Slots::Free && logs.Warnings() == 0);
        }
    }
}

// Abort는 걷는 동안에도 tree를 돌리는 동안에도 멈춘다.
TEST(SmartObjectUse_AbortStopsIt) {
    for (const bool moving : {true, false}) {
        UseScene scene;
        REQUIRE(scene.Sit(!moving) && (moving || scene.RunsTheTree()));
        CHECK(scene.Is(Sitting::Using));
        REQUIRE(scene.SetInt(scene.sitter, "Sitter.Stop", 1));
        REQUIRE(scene.world.Frames(UseTask::EndFrames));
        CHECK(scene.Is(Sitting::Failed, Stopped::External));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
    }
}

TEST(SmartObjectUse_TellsWhenTheSlotIsGone) {
    UseScene scene;
    REQUIRE(scene.Sit(true) && scene.RunsTheTree());
    REQUIRE(scene.world.Current().DestroyActor(scene.actor));
    REQUIRE(scene.world.Frames(UseTask::EndFrames));
    CHECK(scene.Is(Sitting::Failed, Stopped::SlotInvalidated));
}

// 시작하면서 끝난 쓰기도 기다리기를 건 뒤에 알린다.
TEST(SmartObjectUse_TreeCanEndAtOnce) {
    for (const bool succeeds : {true, false}) {
        UseScene scene;
        REQUIRE(scene.ready);
        scene.probe->enterResult = succeeds ? Status::Succeeded : Status::Failed;
        REQUIRE(scene.Sit(true) && scene.world.Frames(UseTask::EndFrames));
        CHECK(scene.Is(succeeds ? Sitting::Succeeded : Sitting::Failed));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
    }
}

// 갈 수 없는 자리의 쓰기는 중단이 아니라 실패다.
TEST(SmartObjectUse_FailsWhenItCantWalkThere) {
    UseScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.definition.AddSlot(Vec3d(0.0, 0.0, MoveOffNavmeshHeight)));
    REQUIRE(scene.Sit(false));
    REQUIRE(scene.world.RunUntil(
        [&]() noexcept { return scene.StateOf(scene.Slot()) == Slots::Free; }, MoveFrameLimit));
    REQUIRE(scene.world.Frames(UseTask::EndFrames));
    CHECK(scene.Is(Sitting::Failed) && Entered(scene) == 0);
}

// 시작하지 못하면 null이고 예약을 푼다.
TEST(SmartObjectUse_NeedsAController) {
    UseScene scene;
    REQUIRE(scene.OpenWithAgent());
    Logs logs;
    REQUIRE(scene.SitWith(ObjectHandle{}, true));
    CHECK(scene.Is(Sitting::NotStarted) && scene.StateOf(scene.Slot()) == Slots::Free);
    CHECK(logs.Warnings() == 1 && logs.Contains("SmartObjectSystem.UseAt' could not use the slot"));
}

// 저장소를 읽는 동안에는 시작하지 않고 예약도 그대로다.
TEST(SmartObjectUse_CantStartInsideASearch) {
    struct Attempt {
        World& world;
        ObjectHandle system;
        ObjectHandle controller;
        SmartObjectClaimHandle claim;
        uint32 started = 0;
    };

    UseScene scene;
    REQUIRE(scene.OpenWithAgent());
    World& world = scene.world.Current();
    auto* const scripts = world.GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(scripts != nullptr);
    Attempt attempt{world, scripts->FindOrCreateSystem(TypeIdOf<SmartObjectSystem>()),
                    scene.agent.ai, scene.Claim(scene.Slot())};
    REQUIRE(!attempt.system.IsNull() && attempt.claim.IsSet());
    SmartObjectRequestFilter filter(scene.world.allocator);
    filter.includeClaimedSlots = true;
    filter.predicateData = &attempt;
    filter.predicate = [](void* data, SmartObjectHandle) noexcept {
        Attempt& mine = *static_cast<Attempt*>(data);
        const auto used = mine.world.With<SmartObjectSystem>(
            mine.system, [&](const SmartObjectSystem& objects) noexcept {
                const WeakObjectRef<AiController> controller(mine.controller);
                return !objects.UseAt(controller, mine.claim).Handle().IsNull();
            });
        mine.started += used && used.Value() ? 1 : 0;
        return true;
    };
    Logs logs;
    Array<SmartObjectSlotHandle> found(scene.world.allocator);
    const Vec3d extent(1000.0, 1000.0, 1000.0);
    REQUIRE(
        scene.Objects().FindSmartObjects(Box<double>{Vec3d{} - extent, extent}, filter, {}, found));
    CHECK(found.Size() == 1 && attempt.started == 0);
    CHECK(scene.StateOf(scene.Slot()) == Slots::Claimed);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 1 && logs.Contains("the claim is kept"));
}

// 시작한 스크립트가 없어져도 쓰기는 이어진다.
TEST(SmartObjectUse_OutlivesTheScript) {
    UseScene scene;
    REQUIRE(scene.Sit(true) && scene.RunsTheTree());
    Logs logs;
    REQUIRE(scene.world.Current().DestroyActor(scene.sitter));
    REQUIRE(scene.world.Frames(UseTask::EndFrames));
    CHECK(scene.StateOf(scene.Slot()) == Slots::Occupied);
    scene.hook.FinishWith(StateTreeFinishTaskType::Succeeded);
    CHECK(scene.world.Frames(UseTask::EndFrames));
    CHECK(scene.StateOf(scene.Slot()) == Slots::Free && logs.Warnings() == 0);
}

// 쓰는 도중에 World가 끝나도 된다.
TEST(SmartObjectUse_WorldCanEndWhileItRuns) {
    Logs logs;
    uint32 before = 0;
    {
        UseScene scene;
        REQUIRE(scene.Sit(true) && scene.RunsTheTree());
        before = logs.Warnings();
    }

    CHECK(logs.Warnings() == before);
}

// 컴포넌트의 event를 받은 스크립트가 자리와 까닭과 태그와 사용자를 읽는다.
TEST(SmartObjectUse_ScriptHearsTheComponent) {
    UseScene scene;
    REQUIRE(scene.OpenWithAgent());
    Logs logs;
    const ObjectHandle listener = scene.SpawnScript("Listener", [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Listener.Source", scene.world.RootOf(scene.actor)) &&
               scene.SetObject(actor, "Listener.User", scene.agent.pawn);
    });
    REQUIRE(!listener.IsNull() && scene.world.Frames(ScriptStartFrames));
    InstancedStruct<> user;
    REQUIRE(MakeActorUser(scene.world, scene.agent.pawn, user));
    const auto claim =
        scene.Objects().ClaimSlot(scene.Slot(), SmartObjectClaimPriority::Normal, Move(user));
    REQUIRE(claim && scene.world.Frames(1));
    CHECK(scene.IntIs(listener, "Listener.Claims", 1));

    REQUIRE(scene.Objects().SendSlotEvent(scene.Slot(), scene.Tag("Event.Go"), {}));
    REQUIRE(scene.world.Frames(1));
    CHECK(scene.IntIs(listener, "Listener.Sent", 1) && scene.IntIs(listener, "Listener.Others", 0));

    REQUIRE(scene.Objects().ReleaseSlot(claim.Value()) && scene.world.Frames(1));
    CHECK(scene.IntIs(listener, "Listener.Others", 1) && logs.Warnings() == 0);
}

} // namespace smart_object_use_tests_file

} // namespace rocks::test
