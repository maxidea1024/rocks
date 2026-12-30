#include "InteractionAgentTestSupport.h"
#include "InteractionBlackboardTestSupport.h"
#include "InteractionScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <SmartObjectsTestFixtures/SmartObjectsTestFixtures.module.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.h>

// Sparks가 부르는 SmartObjectSystem 함수의 시험이다(Docs/Design/SmartObject 7.2절). 확인은 Sparks가
// 하고, 여기서는 모두 했고 모두 맞았는지 본다.
namespace rocks::test {

namespace smart_object_system_tests_file {

namespace {

using namespace interaction_test;

// World에 시험 행동의 형식을 더한다. 스크립트가 클래스로 가리킨다.
Result<void> RegisterTestBehaviors(ModuleRegistration& modules) noexcept {
    return generated::SmartObjectsTestFixtures::RegisterModuleTypes(modules);
}

struct SystemScene : Scripted<InteractionScene> {
    explicit SystemScene(const NamedProgram& used) noexcept : Scripted(used) {
        world.config.registerModuleTypes = &RegisterTestBehaviors;
    }
};

// 가까운 자리와 먼 자리의 X다.
constexpr double NearPlace = 100.0;
constexpr double FarPlace = 300.0;

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }
}

class Searcher : Checker {
    var Seat: Actor? = null;
    var Kind: Class<SmartObjectBehaviorDefinition>? = null;
    var OtherKind: Class<SmartObjectBehaviorDefinition>? = null;

    fn Count(search: SmartObjectSearch): int {
        let found = World.System<SmartObjectSystem>().Find(search, vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), null);
        return found.Count;
    }

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        var both = TagSet();
        both.Add(Tag("Activity.Sit"));
        both.Add(Tag("Activity.Sleep"));
        var sleep = TagSet();
        sleep.Add(Tag("Activity.Sleep"));

        // 자리는 Sit, Sleep, 둘 다다.
        var search = SmartObjectSearch();
        Expect(Count(search) == 3);
        search.AnyActivityTags = both;
        Expect(Count(search) == 3);
        search.AllActivityTags = both;
        Expect(Count(search) == 1);
        search = SmartObjectSearch();
        search.NoActivityTags = sleep;
        Expect(Count(search) == 1);
        search.AnyActivityTags = sleep;
        Expect(Count(search) == 0);

        search = SmartObjectSearch();
        search.Behavior = Kind;
        Expect(Count(search) == 3);
        search.Behavior = OtherKind;
        Expect(Count(search) == 0);

        search = SmartObjectSearch();
        let far = objects.Find(search, vec3(9000.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), null);
        Expect(far.Count == 0);
        Expect(objects.FindInActor(search, Seat, null).Count == 3);
        Expect(objects.FindInActor(search, this, null).Count == 0);
    }
}

class Reader : Checker {
    var Seat: Actor? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let found = objects.Find(SmartObjectSearch(), vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), null);
        let first = found[0] ?? return;
        let second = found[1] ?? return;
        let object = first.SmartObject;
        let slots = objects.Slots(object);
        Expect(slots.Count == 2);
        let again = slots[0] ?? return;
        Expect(objects.IsSameSlot(again, first) && !objects.IsSameSlot(first, second));
        Expect(objects.IsSameObject(object, second.SmartObject));
        Expect(objects.IsObjectValid(object) && objects.IsSlotValid(first));
        Expect(objects.OwnerActor(object) == Seat);
        Expect(objects.SlotState(first) == SmartObjectSlotState.Free);
        if (let place = objects.SlotTransform(second)) {
            Expect(place.Location.X > 299.0 && place.Location.X < 301.0);
        }
    }
}

class Claimer : Checker {
    var Kind: Class<SmartObjectBehaviorDefinition>? = null;
    var OtherKind: Class<SmartObjectBehaviorDefinition>? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let center = vec3(0.0, 0.0, 0.0);
        let extent = vec3(500.0, 500.0, 500.0);
        let normal = SmartObjectClaimPriority.Normal;
        let high = SmartObjectClaimPriority.High;
        var search = SmartObjectSearch();

        // 자리 0은 300, 자리 1은 100에 있다. 가까운 것부터 잡는다.
        let near = objects.ClaimNearest(search, center, extent, this) ?? return;
        let far = objects.ClaimNearest(search, center, extent, this) ?? return;
        let slots = objects.Slots(near.Slot.SmartObject);
        let first = slots[0] ?? return;
        let second = slots[1] ?? return;
        Expect(objects.IsSameSlot(near.Slot, second) && objects.IsSameSlot(far.Slot, first));
        Expect(objects.ClaimNearest(search, center, extent, this) == null);
        Expect(objects.SlotState(first) == SmartObjectSlotState.Claimed);

        // 예약한 자리는 찾을 때 빠진다.
        Expect(objects.Find(search, center, extent, null).Count == 0);
        search.IncludeClaimedSlots = true;
        Expect(objects.Find(search, center, extent, null).Count == 2);

        // 같은 우선순위는 지고, 높은 우선순위는 빼앗는다.
        Expect(!objects.CanClaim(first, normal) && objects.Claim(first, this, normal) == null);
        Expect(objects.CanClaim(first, high) && objects.IsClaimValid(far));
        let taken = objects.Claim(first, this, high) ?? return;
        Expect(objects.IsClaimValid(taken) && !objects.IsClaimValid(far));

        // 없는 행동으로는 쓰지 못한다.
        Expect(!objects.Occupy(taken, OtherKind) && !objects.Occupy(taken, null));
        Expect(objects.Occupy(taken, Kind) && objects.SlotState(first) == SmartObjectSlotState.Occupied);
        Expect(objects.Release(taken) && objects.SlotState(first) == SmartObjectSlotState.Free);
        Expect(!objects.Release(taken) && !objects.Occupy(far, Kind));
    }
}

class Changer : Checker {
    var Seat: Actor? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let center = vec3(0.0, 0.0, 0.0);
        let extent = vec3(500.0, 500.0, 500.0);
        let waiting = Tag("State.Waiting");
        var search = SmartObjectSearch();
        let slot = objects.Find(search, center, extent, null)[0] ?? return;
        let object = slot.SmartObject;

        Expect(objects.SetObjectEnabled(object, false) && !objects.IsObjectEnabled(object));
        Expect(objects.Find(search, center, extent, null).Count == 0);
        Expect(objects.SetObjectEnabledForReason(object, waiting, false));
        Expect(objects.SetObjectEnabled(object, true) && !objects.IsObjectEnabled(object));
        Expect(objects.SetObjectEnabledForReason(object, waiting, true) && objects.IsObjectEnabled(object));

        Expect(objects.SetSlotEnabled(slot, false) && !objects.IsSlotEnabled(slot));
        Expect(objects.Find(search, center, extent, null).Count == 0);
        search.IncludeDisabledSlots = true;
        Expect(objects.Find(search, center, extent, null).Count == 1);
        Expect(objects.SetSlotEnabled(slot, true) && objects.IsSlotEnabled(slot));

        Expect(objects.SetActorEnabled(Seat, false) == 1 && !objects.IsObjectEnabled(object));
        Expect(objects.SetActorEnabled(Seat, true) == 1 && objects.SetActorEnabled(this, true) == 0);

        Expect(objects.AddTag(object, waiting) && !objects.AddTag(object, waiting));
        Expect(objects.HasTag(object, waiting) && !objects.HasSlotTag(slot, Tag("State.Shaking")));
        Expect(objects.RemoveTag(object, waiting) && !objects.RemoveTag(object, waiting));
        Expect(objects.AddSlotTag(slot, waiting) && objects.HasSlotTag(slot, waiting));
        Expect(objects.RemoveSlotTag(slot, waiting) && !objects.HasSlotTag(slot, waiting));
        Expect(objects.SendSlotEvent(slot, Tag("Event.Go")));
    }
}

class Keeper : Checker {
    var Gone: int32 = 0;

    async fn Keep() {
        let center = vec3(0.0, 0.0, 0.0);
        let extent = vec3(500.0, 500.0, 500.0);
        let normal = SmartObjectClaimPriority.Normal;
        let claim = World.System<SmartObjectSystem>().ClaimNearest(SmartObjectSearch(), center, extent, this) ?? return;
        let slot = claim.Slot;
        let object = slot.SmartObject;
        let waiting = Tag("State.Waiting");
        while (Gone == 0) {
            await NextTick();
        }

        let objects = World.System<SmartObjectSystem>();
        Expect(!objects.IsObjectValid(object) && !objects.IsSlotValid(slot));
        Expect(!objects.IsClaimValid(claim) && !objects.Release(claim));
        Expect(objects.Slots(object).Count == 0 && objects.OwnerActor(object) == null);
        Expect(objects.Claim(slot, this, normal) == null && !objects.CanClaim(slot, normal));
        Expect(objects.SlotState(slot) == null && objects.SlotTransform(slot) == null);
        Expect(!objects.SetObjectEnabled(object, true) && !objects.IsObjectEnabled(object));
        Expect(!objects.SetSlotEnabled(slot, true) && !objects.IsSlotEnabled(slot));
        Expect(!objects.AddTag(object, waiting) && !objects.HasTag(object, waiting));
        Expect(!objects.AddSlotTag(slot, waiting) && !objects.SendSlotEvent(slot, waiting));
        Expect(objects.FindEntrance(slot, this, SmartObjectLocationType.Entry,
                                    SmartObjectEntranceSelection.First, center) == null);
    }

    on Start() {
        Launch(Keep());
    }
}

// 잘못된 인자다. 하나마다 Warning이 하나다.
class Mistaker : Checker {
    var Board: BlackboardComponent? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let search = SmartObjectSearch();
        let center = vec3(0.0, 0.0, 0.0);
        let slot = objects.Find(search, center, vec3(500.0, 500.0, 500.0), null)[0] ?? return;
        Expect(objects.Find(search, center, vec3(-1.0, -1.0, -1.0), null).Count == 0);
        Expect(!objects.SetObjectEnabledForReason(slot.SmartObject, null, false));
        Expect(!objects.AddSlotTag(slot, null));
    }
}

class Lonely : Checker {
    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let search = SmartObjectSearch();
        let center = vec3(0.0, 0.0, 0.0);
        Expect(objects.Find(search, center, center, null).Count == 0);
        Expect(objects.ClaimNearest(search, center, center, this) == null);
        Expect(objects.SetActorEnabled(this, false) == 0);
    }
}

// 자리 0의 입구는 차례로 X 500과 200이고, 자리 1은 navmesh 밖에 있다.
class Guest : Checker {
    var User: Actor? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let center = vec3(0.0, 0.0, 0.0);
        let found = objects.Find(SmartObjectSearch(), center, vec3(1000.0, 1000.0, 9000.0), null);
        let seat = found[0] ?? return;
        let high = found[1] ?? return;
        let entry = SmartObjectLocationType.Entry;
        let nearest = SmartObjectEntranceSelection.NearestToSearchLocation;
        let first = objects.FindEntrance(seat, User, entry, SmartObjectEntranceSelection.First, center) ?? return;
        let near = objects.FindEntrance(seat, User, entry, nearest, center) ?? return;
        Expect(first.Location.X > 460.0 && first.Location.X < 540.0);
        Expect(near.Location.X > 160.0 && near.Location.X < 240.0);
        Expect(first.Tags.Has(Tag("Entrance.Left")) && !near.Tags.Has(Tag("Entrance.Left")));
        Expect(objects.FindEntrance(high, User, entry, nearest, center) == null);
    }
}

class Scribe : Checker {
    var Board: BlackboardComponent? = null;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let claim = objects.ClaimNearest(SmartObjectSearch(), vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), this) ?? return;
        Expect(objects.BlackboardClaim(Board, "Claim") == null);
        Expect(objects.SetBlackboardClaim(Board, "Claim", claim));
        let read = objects.BlackboardClaim(Board, "Claim") ?? return;
        Expect(objects.IsSameSlot(read.Slot, claim.Slot) && objects.IsClaimValid(read));
        // 다른 종류의 key만 Warning이다.
        Expect(!objects.SetBlackboardClaim(Board, "Place", claim) && objects.BlackboardClaim(Board, "Place") == null);
        Expect(!objects.SetBlackboardClaim(Board, "Nowhere", claim) && objects.BlackboardClaim(Board, "Nowhere") == null);
        Expect(!objects.SetBlackboardClaim(null, "Claim", claim) && objects.BlackboardClaim(null, "Claim") == null);
    }
}
)spark";

constexpr StringView Names[] = {"Checker",
                                "Checker.Checks",
                                "Checker.Failed",
                                "Searcher",
                                "Searcher.Seat",
                                "Searcher.Kind",
                                "Searcher.OtherKind",
                                "Reader",
                                "Reader.Seat",
                                "Claimer",
                                "Claimer.Kind",
                                "Claimer.OtherKind",
                                "Changer",
                                "Changer.Seat",
                                "Keeper",
                                "Keeper.Gone",
                                "Mistaker",
                                "Mistaker.Board",
                                "Lonely",
                                "Guest",
                                "Guest.User",
                                "Scribe",
                                "Scribe.Board"};

constexpr test::script_runtime::NamedProgram Program{Text, Names};

// 활동 태그가 tags인 자리를 더한다.
bool AddSlot(InteractionScene& scene, std::initializer_list<StringView> tags) noexcept {
    SmartObjectSlotDefinition& slot = scene.definition.AddSlot();
    for (const StringView tag : tags) {
        if (!slot.activityTags.tags.TryPushBack(scene.Tag(tag))) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(SmartObjectSystem_FindsWhatTheSearchAsks) {
    SystemScene scene(Program);
    REQUIRE(scene.ready && AddSlot(scene, {"Activity.Sit"}) && AddSlot(scene, {"Activity.Sleep"}) &&
            AddSlot(scene, {"Activity.Sit", "Activity.Sleep"}));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Passes("Searcher", 10, [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Searcher.Seat", scene.actor) &&
               scene.SetClass(actor, "Searcher.Kind", TypeIdOf<StateTreeInteractionBehavior>()) &&
               scene.SetClass(actor, "Searcher.OtherKind",
                              TypeIdOf<smart_object_fixture::TestOtherBehavior>());
    }));
    CHECK(logs.Warnings() == 0);
}

TEST(SmartObjectSystem_ReadsTheObjectAndItsSlots) {
    SystemScene scene(Program);
    REQUIRE(scene.ready);
    static_cast<void>(scene.definition.AddSlot());
    static_cast<void>(scene.definition.AddSlot(Vec3d(FarPlace, 0.0, 0.0)));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Passes("Reader", 7, [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Reader.Seat", scene.actor);
    }));
    CHECK(logs.Warnings() == 0);
}

// 예약, 빼앗기, 점유, 놓기다. 못 하는 것은 거짓이나 null이고 로그가 없다.
TEST(SmartObjectSystem_ClaimsOccupiesAndReleases) {
    SystemScene scene(Program);
    REQUIRE(scene.ready);
    static_cast<void>(scene.definition.AddSlot(Vec3d(FarPlace, 0.0, 0.0)));
    static_cast<void>(scene.definition.AddSlot(Vec3d(NearPlace, 0.0, 0.0)));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Passes("Claimer", 12, [&](ObjectHandle actor) noexcept {
        return scene.SetClass(actor, "Claimer.Kind", TypeIdOf<StateTreeInteractionBehavior>()) &&
               scene.SetClass(actor, "Claimer.OtherKind",
                              TypeIdOf<smart_object_fixture::TestOtherBehavior>());
    }));
    CHECK(scene.StateOf(scene.Slot(0)) == SmartObjectSlotState::Free);
    CHECK(scene.StateOf(scene.Slot(1)) == SmartObjectSlotState::Claimed);
    CHECK(logs.Warnings() == 0);
}

TEST(SmartObjectSystem_ChangesTheState) {
    SystemScene scene(Program);
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Passes("Changer", 17, [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Changer.Seat", scene.actor);
    }));
    CHECK(logs.Warnings() == 0);
}

// 없어진 객체의 handle은 모든 함수가 조용히 거절한다.
TEST(SmartObjectSystem_StaleHandlesAreOrdinary) {
    SystemScene scene(Program);
    REQUIRE(scene.Open());
    Logs logs;
    const ObjectHandle keeper =
        scene.SpawnScript("Keeper", [](ObjectHandle) noexcept { return true; });
    REQUIRE(!keeper.IsNull() && scene.world.Frames(ScriptStartFrames));
    REQUIRE(scene.StateOf(scene.Slot()) == SmartObjectSlotState::Claimed);
    REQUIRE(scene.world.Current().DestroyActor(scene.actor) && scene.world.Frames(1));
    REQUIRE(scene.SetInt(keeper, "Keeper.Gone", 1) && scene.world.Frames(ScriptStartFrames));
    CHECK(scene.IntIs(keeper, "Checker.Failed", 0) && scene.IntIs(keeper, "Checker.Checks", 10));
    CHECK(logs.Warnings() == 0);
}

TEST(SmartObjectSystem_WarnsAboutWrongArguments) {
    SystemScene scene(Program);
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Passes("Mistaker", 3));
    CHECK(logs.Warnings() == 3 && logs.Errors() == 0);
    CHECK(logs.Contains("SmartObjectSystem.Find' failed"));
    CHECK(logs.Contains("SmartObjectSystem.SetObjectEnabledForReason' failed"));
    CHECK(logs.Contains("SmartObjectSystem.AddSlotTag' failed"));
}

// 저장소가 없는 World에서는 한 번만 알리고 모두 빈 값이다.
TEST(SmartObjectSystem_WorldWithoutSmartObjects) {
    SystemScene scene(Program);
    REQUIRE(scene.ready);
    const WorldSubsystemType scriptsOnly[] = {ScriptWorldSubsystem::Type()};
    scene.world.game.worldSubsystems = scriptsOnly;
    REQUIRE(scene.world.Start() && scene.OnWorldStarted());
    Logs logs;
    CHECK(scene.Passes("Lonely", 3));
    CHECK(logs.Warnings() == 1 && logs.Contains("its world has no smart objects"));
}

// 사용자가 갈 수 있는 입구만, 고른 순서대로 준다. 사용자는 Controller로 주어도 된다.
TEST(SmartObjectSystem_FindsAnEntrance) {
    constexpr double FirstEntrance = 500.0;
    Scripted<AgentScene> scene(Program);
    REQUIRE(scene.ready);
    SmartObjectSlotDefinition& seat = scene.definition.AddSlot(SlotPlace);
    SmartObjectSlotEntrance& first = scene.definition.AddData<SmartObjectSlotEntrance>(seat);
    first.offset = Vec3d(FirstEntrance, MoveLineY, 0.0) - SlotPlace;
    REQUIRE(first.tags.tags.TryPushBack(scene.Tag("Entrance.Left")));
    scene.definition.AddData<SmartObjectSlotEntrance>(seat).offset = EntrancePlace - SlotPlace;
    SmartObjectSlotDefinition& high =
        scene.definition.AddSlot(Vec3d(0.0, 0.0, MoveOffNavmeshHeight));
    static_cast<void>(scene.definition.AddData<SmartObjectSlotEntrance>(high));
    REQUIRE(scene.OpenWithAgent());
    Logs logs;
    for (const ObjectHandle user : {scene.agent.ai, scene.agent.pawn}) {
        CHECK(scene.Passes("Guest", 4, [&](ObjectHandle actor) noexcept {
            return scene.SetObject(actor, "Guest.User", user);
        }));
    }

    CHECK(logs.Warnings() == 0);
}

// 예약을 blackboard에 두고 다시 읽는다. 종류가 다른 key에 쓸 때만 알린다.
TEST(SmartObjectSystem_KeepsAClaimInTheBlackboard) {
    SystemScene scene(Program);
    REQUIRE(scene.Open());
    const SharedPtr<const BlackboardLayout> layout = MakeSlotBoardLayout(scene.tree);
    World& world = scene.world.Current();
    const auto board = world.AddComponent<BlackboardComponent>(scene.world.Spawn<Actor>());
    REQUIRE(layout && board);
    const auto prepared =
        world.With<BlackboardComponent>(board.Value(), [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(layout).IsOk();
        });
    REQUIRE(prepared && prepared.Value());
    Logs logs;
    CHECK(scene.Passes("Scribe", 6, [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Scribe.Board", board.Value());
    }));
    CHECK(logs.Warnings() == 1 && logs.Contains("SmartObjectSystem.SetBlackboardClaim' failed"));
}

} // namespace smart_object_system_tests_file

} // namespace rocks::test
