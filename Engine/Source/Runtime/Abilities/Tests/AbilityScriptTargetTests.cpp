#include "AbilityAimTestSupport.h"
#include "AbilityScriptTestSupport.h"

#include <Abilities/TargetReticle.generated.h>
#include <Abilities/TargetReticle.h>
#include <Base/InitializerList.h>
#include <Platform/Fatal.h>

// Sparks로 조준하고 고르는 시험이다(Docs/Design/Abilities 9.5절).
namespace rocks::test {

namespace ability_script_target_tests_file {

namespace {

using ability_test::AbilityBodies;
using ability_test::AbilityLogs;
using ability_test::Ahead;
using ability_test::NamedProgram;
using ability_test::ScriptAbilityScene;

constexpr StringView TargetText =
    R"spark(open class Checker : Ability {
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

// Enemy를 겨누는 능력이다.
open class Aims : Checker {
    var Enemy: Actor? = null;
}

// --- 조준 Actor ---

// 겨누는 능력의 Enemy만 고른다.
class FarAim : TargetTraceActor {
    on Awake() {
        MaxRange = 1000.0;
        NeedsHit = true;
        SetSource(null, "", vec3(0.0, 0.0, 0.0));
        SetCollisionProfile("");
    }

    override fn ReceiveAcceptsTarget(actor: Actor?): Result<bool> {
        if (let aims = TargetingAbility() as? Aims) {
            return actor != null && actor == aims.Enemy;
        }

        return false;
    }
}

// 스스로 찾는다. 답은 0이 참, 1이 거짓, 2가 오류, 3이 멈춤이다.
class Points : AbilityTargetActor {
    var Goal: Actor? = null;
    var Accepts: int32 = 0;
    var Confirms: int32 = 0;
    var Aimed: int32 = 0;
    var Quits: bool = false;

    fn Say(how: int32): Result<bool> {
        if (how == 2) {
            return Error.Failed;
        }

        Assert(how != 3, "the aim is broken");
        return how == 0;
    }

    override fn ReceiveAim(): Actor? {
        Aimed = Aimed + 1;
        if (Quits) {
            CancelTargets();
        }

        return Goal;
    }

    override fn ReceiveAcceptsTarget(_: Actor?): Result<bool> {
        let said = try Say(Accepts);
        return said;
    }

    override fn ReceiveCanConfirm(): Result<bool> {
        let said = try Say(Confirms);
        return said;
    }
}

class Around : TargetRadiusActor {
    on Awake() {
        Radius = 1000.0;
        PawnsOnly = false;
        var others = AbilityTargetFilter();
        others.Self = AbilityTargetSelf.ExceptSelf;
        Filter = others;
    }
}

class Marker : TargetReticle {
    // 바뀐 것을 들은 수다. 겨누는 Actor가 있었으면 10, 고를 수 있었으면 100을 더한다.
    var Changes: int32 = 0;

    on Awake() {
        SnapToActor = true;
        Facing = TargetReticleFacing.SourceLevel;
    }

    override fn ReceiveAimChanged() {
        Changes = Changes + 1;
        if (TargetActor() != null) {
            Changes = Changes + 10;
        }

        if (CanChoose()) {
            Changes = Changes + 100;
        }
    }
}

class Marked : TargetTraceActor {
    on Awake() {
        MaxRange = 1000.0;
        NeedsHit = true;
        UseReticleClass<Marker>();
        ReticleScale = vec3(2.0, 2.0, 2.0);
    }
}

class Placed : TargetPlacementActor {
    on Awake() {
        MaxRange = 1000.0;
        Radius = 1.0;
        TraceAffectsAimPitch = true;
        CollisionRadius = 5.0;
        CollisionHeight = 10.0;
        MaxSlope = 40.0;
        UsePlacedClass<Statue>();
        DebugDraw = false;
    }
}

class Statue : Actor {
}

// 정한 때부터 고를 수 있다.
class Careful : TargetTraceActor {
    var Ready: bool = false;

    on Awake() {
        MaxRange = 1000.0;
        NeedsHit = true;
    }

    override fn ReceiveCanConfirm(): Result<bool> {
        return Ready;
    }
}

class Unknown : TargetTraceActor {
    on Awake() {
        SetCollisionProfile("NobodyMadeThisProfile");
    }
}

class Ground : TargetGroundActor {
    on Awake() {
        MaxRange = 1000.0;
        MaxSlope = 40.0;
    }
}

// --- 능력 ---

class Snipes : Aims {
    override fn ReceiveActivate() {
        Launch(Snipe());
    }

    async fn Snipe() {
        let aim = WaitTargets<FarAim>(TargetConfirm.Ask, 0.0, true);
        Expect(!aim.IsFinished() && aim.Answer() == TargetAnswer.Cancelled && aim.Targets() == null && aim.TakeTargets().Count == 0);
        let actor = aim.TargetActor() as? FarAim ?? return;
        Expect(actor.IsTargeting() && Math.NearlyEqual(actor.MaxRange, 1000.0, 0.001) && actor.Reticle() == null);
        Expect(actor.Avatar() == AvatarActor() && actor.TargetingAbility() == this && actor.TargetingSystem() == AbilitySystem());
        Expect(actor.HasHit() && actor.Aim().HitActor == Enemy);
        await aim.Finished;
        let still = aim ?? return;
        Expect(still.Answer() == TargetAnswer.Chosen && !still.WasCancelled() && still.TargetActor() == null);
        let targets = still.Targets() ?? return;
        Expect(targets.HasActor(Enemy) && still.Targets() != targets);
        let taken = still.TakeTargets();
        Expect(taken.Count == 1 && taken[0]?.Answer == TargetAnswer.Chosen && (taken[0]?.Targets?.HasActor(Enemy) ?? false));
        Expect(still.Answer() == TargetAnswer.Cancelled && still.Targets() == null);
        await NextTick();
        await NextTick();
        await NextTick();
        // 한 번 고르는 기다리기의 것은 능력의 이번 시작이 끝날 때까지 산다.
        Expect(targets?.HasActor(Enemy) ?? false);
    }
}

// 정한 대로 기다리고 답을 센다.
class Follows : Aims {
    var Kind: Class<AbilityTargetActor>? = null;
    var Pointer: AbilityTargetActor? = null;
    var Mode: int32 = 1;
    var Quarters: int32 = 0;
    var Repeats: bool = false;
    // 고른 것은 1, 취소는 100, 시간이 지난 것은 10000이다.
    var Heard: int32 = 0;
    // Enemy가 든 답과 항목의 수다.
    var Enemies: int32 = 0;
    var Items: int32 = 0;
    // 끝난 것이 답이면 1, 취소면 2다.
    var Ended: int32 = 0;

    fn Confirm(): TargetConfirm {
        if (Mode == 0) {
            return TargetConfirm.Instant;
        }

        if (Mode == 1) {
            return TargetConfirm.Ask;
        }

        return TargetConfirm.Never;
    }

    override fn ReceiveActivate() {
        let seconds = float(Quarters) * 0.25;
        if (Pointer != null) {
            Launch(Follow(WaitTargetsWith(Pointer, Confirm(), seconds, !Repeats)));
        } else {
            Launch(Follow(WaitTargetsOf(Confirm(), Kind, seconds, !Repeats)));
        }
    }

    async fn Follow(wait: AbilityTargetsWait?) {
        while (!(wait?.IsFinished() ?? true)) {
            let used = wait ?? return;
            await used.Next;
            Tally(wait);
        }

        Tally(wait);
        Ended = Ended + 1;
        if (wait?.WasCancelled() ?? true) {
            Ended = Ended + 1;
        }
    }

    fn Tally(wait: AbilityTargetsWait?) {
        let still = wait ?? return;
        for (choice in still.TakeTargets()) {
            if (choice.Answer == TargetAnswer.Chosen) {
                Heard = Heard + 1;
                Items = Items + (choice.Targets?.Count() ?? -1000);
                if (choice.Targets?.HasActor(Enemy) ?? false) {
                    Enemies = Enemies + 1;
                }
            }

            if (choice.Answer == TargetAnswer.Cancelled) {
                Heard = Heard + 100;
            }

            if (choice.Answer == TargetAnswer.TimedOut) {
                Heard = Heard + 10000;
            }
        }
    }
}

class Wrong : Aims {
    override fn ReceiveActivate() {
        let none = WaitTargetsOf(TargetConfirm.Ask, null, 0.0, true);
        Expect(none.IsFinished() && none.WasCancelled() && none.TargetActor() == null);
        let gone = WaitTargetsWith(null, TargetConfirm.Ask, 0.0, true);
        Expect(gone.IsFinished() && gone.WasCancelled() && gone.Answer() == TargetAnswer.Cancelled);
        // 바로 고르는 것은 되풀이하지 못한다.
        let repeated = WaitTargets<FarAim>(TargetConfirm.Instant, 0.0, false);
        Expect(repeated.IsFinished() && repeated.WasCancelled());
        let past = WaitTargets<FarAim>(TargetConfirm.Ask, -1.0, true);
        Expect(past.IsFinished() && past.WasCancelled());
    }
}

class Places : Aims {
    override fn ReceiveActivate() {
        Launch(Place());
    }

    async fn Place() {
        let aim = WaitTargets<Placed>(TargetConfirm.Ask, 0.0, true);
        let actor = aim.TargetActor() as? Placed ?? return;
        Expect(actor.HasHit() && actor.Preview() != null && actor.PlacedClass != null);
        await aim.Finished;
        let targets = aim?.Targets() ?? return;
        Expect(targets.Count() == 1 && targets.LocationAt(0) != null);
    }
}

// 시작점을 옮겨 보고, 확인을 받지 않고 스스로 고른다.
class Shifts : Aims {
    override fn ReceiveActivate() {
        Launch(Shift());
    }

    async fn Shift() {
        let aim = WaitTargets<FarAim>(TargetConfirm.Never, 0.0, true);
        let actor = aim.TargetActor() as? FarAim ?? return;
        // 없는 소켓은 알리고 몸의 자리를 쓴다.
        actor.SetSource(null, "NobodyMadeThisSocket", vec3(0.0, 5000.0, 0.0));
        await NextTick();
        await NextTick();
        let moved = actor ?? return;
        Expect(!moved.HasHit());
        moved.SetSource(null, "", vec3(0.0, 0.0, 0.0));
        // 유한하지 않은 거리는 쓰지 못한다.
        let zero = moved.MaxRange - moved.MaxRange;
        moved.SetSource(null, "", vec3(1.0 / zero, 0.0, 0.0));
        await NextTick();
        await NextTick();
        let back = actor ?? return;
        Expect(back.HasHit());
        back.SubmitTargets();
        let still = aim ?? return;
        Expect(still.IsFinished() && still.Answer() == TargetAnswer.Chosen);
        Expect(still.Targets()?.HasActor(Enemy) ?? false);
    }
}

// 능력이 만든 조준 Actor가 다시 스크립트 가늠쇠를 만든다.
class Shows : Aims {
    override fn ReceiveActivate() {
        let aim = WaitTargets<Marked>(TargetConfirm.Ask, 0.0, true);
        let actor = aim.TargetActor() ?? return;
        let mark = actor.Reticle() as? Marker ?? return;
        Expect(mark.Changes == 111 && mark.TargetActor() == Enemy);
    }
}

// 바닥을 고른다.
class Stands : Aims {
    override fn ReceiveActivate() {
        let aim = WaitTargets<Ground>(TargetConfirm.Instant, 0.0, true);
        let targets = aim.Targets() ?? return;
        Expect(targets.Count() == 1 && targets.LocationAt(0) != null && !targets.HasActor(Enemy));
    }
}

// 조준의 시작점과 프로필을 바꾼다.
class Sources : Aims {
    var Spot: Object? = null;

    override fn ReceiveActivate() {
        Launch(Try());
    }

    async fn Try() {
        let aim = WaitTargets<FarAim>(TargetConfirm.Ask, 0.0, true);
        let actor = aim.TargetActor() as? FarAim ?? return;
        Expect(actor.HasHit());
        actor.SetSource(Spot, "", vec3(0.0, 0.0, 0.0));
        actor.SetCollisionProfile("BlockAll");
        await NextTick();
        await NextTick();
        // Spot은 다른 곳에 있어 아무것도 맞지 않는다.
        let moved = actor ?? return;
        Expect(!moved.HasHit());
        moved.SetCollisionProfile("");
        moved.SetSource(null, "", vec3(0.0, 0.0, 0.0));
        // 자리가 없는 것은 쓰지 못한다. 앞의 것을 그대로 쓴다.
        moved.SetSource(this, "", vec3(0.0, 0.0, 0.0));
        await NextTick();
        await NextTick();
        Expect(actor?.HasHit() ?? false);
    }
}
)spark";

constexpr StringView TargetNames[] = {
    "Checker",         "Checker.Checks", "Checker.Failed",  "Aims",           "Aims.Enemy",
    "FarAim",          "Points",         "Points.Goal",     "Points.Accepts", "Points.Confirms",
    "Points.Aimed",    "Points.Quits",   "Around",          "Marker",         "Marker.Changes",
    "Placed",          "Statue",         "Places",          "Marked",         "Snipes",
    "Follows",         "Follows.Kind",   "Follows.Pointer", "Follows.Mode",   "Follows.Quarters",
    "Follows.Repeats", "Follows.Heard",  "Follows.Enemies", "Follows.Items",  "Follows.Ended",
    "Wrong",           "Sources",        "Sources.Spot",    "Careful",        "Careful.Ready",
    "Unknown",         "Ground",         "Shifts",          "Shows",          "Stands"};

constexpr NamedProgram TargetProgram{TargetText, TargetNames};

constexpr int32 Instant = 0;
constexpr int32 Never = 2;

// 원점에 몸이 있고 그 앞에 적이 있다.
struct ScriptTargetScene : ScriptAbilityScene, AbilityBodies {
    ScriptTargetScene() noexcept
        : ScriptAbilityScene(TargetProgram, true),
          AbilityBodies(static_cast<ability_test::AbilityListScene&>(*this)) {
        if (!ready) {
            return;
        }

        (void)EmbodyBox();
        enemy = OwnerOf(Box(Ahead, CollisionResponse::Block));
        Frame();
    }

    // className의 능력을 주고 적을 알려 준다. 능력의 객체를 돌려준다.
    ObjectHandle Prepare(StringView className) noexcept {
        ability = GiveScript(className);
        const ObjectHandle object = Abilities().AbilityObject(ability);
        SetObject(object, "Aims.Enemy", enemy);
        return object;
    }

    // Kind로 조준할 Follows를 준다.
    ObjectHandle PrepareKind(StringView kind) noexcept {
        const ObjectHandle object = Prepare("Follows");
        SetClass(object, "Follows.Kind", program.ClassId(kind));
        return object;
    }

    // 스스로 찾는 조준 Actor로 조준할 Follows를 준다.
    ObjectHandle PreparePoints(ObjectHandle goal) noexcept {
        points = SpawnScript("Points");
        SetObject(points, "Points.Goal", goal);
        const ObjectHandle object = Prepare("Follows");
        SetObject(object, "Follows.Pointer", points);
        Frame();
        return object;
    }

    void Begin() noexcept {
        if (!Started(ability)) {
            platform::Fatal("Test ability did not start");
        }
    }

    void Frame(double seconds = ability_test::AbilityScene::FrameSeconds) noexcept {
        if (!world.Frame(seconds)) {
            platform::Fatal("Test world did not tick");
        }
    }

    // 확인을 보내고 스크립트가 들을 때까지 돈다.
    void Confirm() noexcept {
        if (!Abilities().Confirm()) {
            platform::Fatal("Test confirmation could not be sent");
        }

        Frame();
    }

    void Cancel() noexcept {
        if (!Abilities().CancelTargeting()) {
            platform::Fatal("Test cancellation could not be sent");
        }

        Frame();
    }

    // Follows가 들은 답, 적이 든 답, 끝난 까닭이다. 다르면 값을 출력한다.
    bool Has(int64 heard, int64 enemies, int64 ended) noexcept {
        const bool sameHeard = IntIs(ability, "Follows.Heard", heard);
        const bool sameEnemies = IntIs(ability, "Follows.Enemies", enemies);
        return IntIs(ability, "Follows.Ended", ended) && sameHeard && sameEnemies;
    }

    // 적은 겨눌 자리를 가린다.
    void ReplaceEnemyWithFloor() noexcept {
        constexpr double Thickness = 10.0;
        if (!TheWorld().DestroyActor(enemy)) {
            platform::Fatal("Test enemy could not be destroyed");
        }

        (void)Box(Vec3d(0.0, 0.0, -100.0), CollisionResponse::Block,
                  Vec3d(5000.0, 5000.0, Thickness));
        Frame();
    }

    AbilityTargetActor& Aim(ObjectHandle actor) noexcept {
        return world.Get<AbilityTargetActor>(actor);
    }

    ObjectHandle enemy{};
    ObjectHandle points{};
    AbilityHandle ability;
};

} // namespace

// --- 답 ---

TEST(AbilityScriptTarget_ChoosesWhatThePlayerConfirms) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Prepare("Snipes");
    scene.Begin();
    CHECK(scene.Checked(scene.ability, 4));
    scene.Confirm();
    for (uint32 frame = 0; frame < 4; ++frame) {
        scene.Frame();
    }

    CHECK(scene.Checked(scene.ability, 9) && logs.Took(0));
}

// 겨눌 것이 없으면 확인해도 조준을 이어 간다.
TEST(AbilityScriptTarget_KeepsAimingUntilItCanChoose) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PrepareKind("FarAim");
    scene.SetObject(object, "Aims.Enemy", {});
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(0, 0, 0));
    scene.SetObject(object, "Aims.Enemy", scene.enemy);
    scene.Confirm();
    CHECK(scene.Has(1, 1, 1) && scene.IntIs(object, "Follows.Items", 1) && logs.Took(0));
}

TEST(AbilityScriptTarget_ChoosesAtOnce) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PrepareKind("Around");
    scene.SetInt(object, "Follows.Mode", Instant);
    scene.Begin();
    scene.Frame();
    CHECK(scene.Has(1, 1, 1) && logs.Took(0));
    // 바로 고르지 못하면 취소다.
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.SetClass(object, "Follows.Kind", scene.program.ClassId("FarAim"));
    scene.SetObject(object, "Aims.Enemy", {});
    scene.Begin();
    scene.Frame();
    CHECK(scene.Has(101, 1, 2) && logs.Took(0));
}

// 취소와 시간이 지난 것도 답이다.
TEST(AbilityScriptTarget_HearsWhyItEnded) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PrepareKind("FarAim");
    scene.Begin();
    scene.Cancel();
    CHECK(scene.Has(100, 0, 1));
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.SetInt(object, "Follows.Quarters", 1);
    scene.Begin();
    scene.Frame();
    CHECK(scene.Has(100, 0, 1));
    scene.Frame(0.3);
    scene.Frame();
    CHECK(scene.Has(10100, 0, 2) && logs.Took(0));
}

TEST(AbilityScriptTarget_ChoosesAgainAndAgain) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PrepareKind("FarAim");
    scene.SetBool(object, "Follows.Repeats", true);
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(1, 1, 0));
    // 한 프레임에 고른 둘을 한 번에 듣는다.
    REQUIRE(scene.Abilities().Confirm());
    scene.Confirm();
    CHECK(scene.Has(3, 3, 0));
    scene.Cancel();
    CHECK(scene.Has(103, 3, 1) && logs.Took(0));
}

TEST(AbilityScriptTarget_RefusesBadRequests) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Prepare("Wrong");
    scene.Begin();
    CHECK(scene.Checked(scene.ability, 4) && logs.Took(0, 4, "Ability.WaitTargets"));
}

// 없는 충돌 프로필이면 시작하지 못한다.
TEST(AbilityScriptTarget_NeedsAKnownProfile) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.PrepareKind("Unknown");
    scene.Begin();
    scene.Frame();
    CHECK(scene.IntIs(scene.ability, "Follows.Ended", 2));
    CHECK(logs.Took(0, 1, "Ability.WaitTargets"));
}

// 고르다 메모리가 모자라도 다음 조준은 멀쩡하다.
TEST(AbilityScriptTarget_SurvivesOutOfMemory) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle object = scene.PrepareKind("FarAim");
    uint32 missed = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        for (const StringView name : {"Follows.Heard", "Follows.Enemies", "Follows.Ended"}) {
            scene.SetInt(object, name, 0);
        }

        scene.Begin();
        scene.world.memory.FailOnAttempt(attempt);
        const auto confirmed = scene.Abilities().Confirm();
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        scene.Frame();
        const bool heard = scene.IntIs(object, "Follows.Enemies", 1);
        missed += heard ? 0u : 1u;
        CHECK(!finished || (confirmed && scene.Has(1, 1, 1)));
        REQUIRE(scene.Abilities().CancelAbility(scene.ability));
        scene.Frame();
    }

    CHECK(missed > 0);
}

// --- 이미 있는 조준 Actor ---

// 이미 겨누는 Actor로는 시작하지 못한다. 앞의 조준은 그대로다.
TEST(AbilityScriptTarget_AnActorAimsForOne) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle first = scene.PreparePoints(scene.enemy);
    scene.Begin();
    const ObjectHandle second = scene.Prepare("Follows");
    scene.SetObject(second, "Follows.Pointer", scene.points);
    scene.Begin();
    scene.Frame();
    CHECK(scene.IntIs(second, "Follows.Ended", 2));
    CHECK(logs.Took(0, 1, "Ability.WaitTargetsWith"));
    scene.Confirm();
    CHECK(scene.IntIs(first, "Follows.Enemies", 1) && scene.IntIs(second, "Follows.Enemies", 0));
    CHECK(logs.Took(0));
}

// 끝나도 남아 있어 다시 쓴다.
TEST(AbilityScriptTarget_ReusesAnActor) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PreparePoints(scene.enemy);
    scene.Begin();
    CHECK(scene.Aim(scene.points).IsTargeting());
    scene.Confirm();
    CHECK(scene.Has(1, 1, 1) && !scene.Aim(scene.points).IsTargeting());
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));

    // 확인을 듣지 않는 조준은 조준 Actor가 고른다.
    scene.SetInt(object, "Follows.Mode", Never);
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(1, 1, 1));
    scene.Aim(scene.points).SubmitTargets();
    scene.Frame();
    CHECK(scene.Has(2, 2, 2));
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));

    // 조준하는 가운데 사라지면 취소다.
    scene.Begin();
    REQUIRE(scene.TheWorld().DestroyActor(scene.points));
    scene.Frame();
    scene.Frame();
    scene.Frame();
    CHECK(scene.Has(102, 2, 3) && logs.Took(0));
}

// 능력이 끝나면 조준도 끝난다.
TEST(AbilityScriptTarget_StopsWithTheAbility) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.PreparePoints(scene.enemy);
    scene.Begin();
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    CHECK(!scene.Aim(scene.points).IsTargeting());
    scene.Frame();
    CHECK(scene.Has(0, 0, 0) && logs.Took(0));
}

// --- 재정의 ---

// 거르기를 지나지 못한 것은 겨누지 않은 것과 같다.
TEST(AbilityScriptTarget_AsksTheScriptWhatToAimAt) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.PreparePoints(scene.enemy);
    scene.SetBool(object, "Follows.Repeats", true);
    scene.SetInt(scene.points, "Points.Accepts", 1);
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(1, 0, 0) && scene.IntIs(object, "Follows.Items", 0));
    scene.SetInt(scene.points, "Points.Accepts", 0);
    scene.Confirm();
    CHECK(scene.Has(2, 1, 0) && scene.IntIs(object, "Follows.Items", 1));
    scene.SetInt(scene.points, "Points.Confirms", 1);
    scene.Confirm();
    CHECK(scene.Has(2, 1, 0));
    // 거르기는 스크립트보다 먼저다.
    scene.SetInt(scene.points, "Points.Confirms", 0);
    scene.Aim(scene.points).filter.self = AbilityTargetSelf::OnlySelf;
    scene.Confirm();
    CHECK(scene.Has(3, 1, 0) && logs.Took(0));
}

// 엔진의 조준 Actor를 파생한 것에도 묻는다.
TEST(AbilityScriptTarget_AsksWhenItMayChoose) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle careful = scene.SpawnScript("Careful");
    const ObjectHandle object = scene.Prepare("Follows");
    scene.SetObject(object, "Follows.Pointer", careful);
    scene.Frame();
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(0, 0, 0));
    scene.SetBool(careful, "Careful.Ready", true);
    scene.Confirm();
    CHECK(scene.Has(1, 1, 1) && logs.Took(0));
}

// 답하지 못하면 거절이고, 조준마다 한 번 알린다.
TEST(AbilityScriptTarget_RefusesWhatTheScriptCannotAnswer) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.PreparePoints(scene.enemy);
    scene.SetInt(scene.points, "Points.Confirms", 2);
    scene.Begin();
    scene.Confirm();
    CHECK(scene.Has(0, 0, 0) && logs.Took(0, 1, "'ReceiveCanConfirm' of the target actor"));
    scene.SetInt(scene.points, "Points.Accepts", 2);
    scene.Confirm();
    CHECK(scene.Has(0, 0, 0) && logs.Took(0));
    scene.Cancel();

    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.Begin();
    scene.Frame();
    CHECK(logs.Took(0, 1, "'ReceiveAcceptsTarget' of the target actor"));
    // 멈춘 스크립트도 답하지 못한 것이다.
    scene.SetInt(scene.points, "Points.Confirms", 3);
    scene.Confirm();
    scene.Confirm();
    CHECK(scene.Has(100, 0, 1));
}

// 겨누는 가운데 조준을 끝내도 된다.
TEST(AbilityScriptTarget_MayStopWhileAiming) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.PreparePoints(scene.enemy);
    scene.Begin();
    scene.SetBool(scene.points, "Points.Quits", true);
    scene.Frame();
    scene.Frame();
    CHECK(scene.Has(100, 0, 1) && !scene.Aim(scene.points).IsTargeting());
    // 시작하자마자 끝낸 것도 답이 있다.
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.Begin();
    scene.Frame();
    CHECK(scene.Has(200, 0, 2) && logs.Took(0));
}

TEST(AbilityScriptTarget_MovesTheSource) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle object = scene.Prepare("Sources");
    scene.SetObject(object, "Sources.Spot",
                    scene.Box(Vec3d(0.0, 5000.0, 0.0), CollisionResponse::Ignore));
    scene.Begin();
    for (uint32 frame = 0; frame < 6; ++frame) {
        scene.Frame();
    }

    CHECK(scene.Checked(scene.ability, 3));
    CHECK(logs.Took(0, 1, "AbilityTargetActor.SetSource"));
}

TEST(AbilityScriptTarget_ShiftsTheSourceAndChooses) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Prepare("Shifts");
    scene.Begin();
    for (uint32 frame = 0; frame < 6; ++frame) {
        scene.Frame();
    }

    CHECK(scene.Checked(scene.ability, 4));
    CHECK(logs.Took(0, 2, "AbilityTargetActor.SetSource"));
}

// --- 가늠쇠 ---

TEST(AbilityScriptTarget_ScriptsShowAReticle) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Prepare("Shows");
    scene.Begin();
    CHECK(scene.Checked(scene.ability, 1) && logs.Took(0));
}

TEST(AbilityScriptTarget_ShowsAScriptReticle) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle actor = scene.SpawnScript("Marked");
    const ObjectHandle object = scene.Prepare("Follows");
    scene.SetObject(object, "Follows.Pointer", actor);
    scene.Frame();
    scene.Begin();
    const ObjectHandle reticle = scene.Aim(actor).Reticle();
    REQUIRE(!reticle.IsNull());
    TargetReticle& shown = scene.world.Get<TargetReticle>(reticle);
    CHECK(shown.snapToActor && shown.facing == TargetReticleFacing::SourceLevel);
    CHECK(shown.TargetActor() == scene.enemy && scene.IntIs(reticle, "Marker.Changes", 111));
    // 겨누던 적이 사라지면 바뀐 것을 듣는다.
    REQUIRE(scene.TheWorld().DestroyActor(scene.enemy));
    scene.Frame();
    scene.Frame();
    CHECK(shown.TargetActor().IsNull() && scene.IntIs(reticle, "Marker.Changes", 112));
    scene.Cancel();
    CHECK(scene.Has(100, 0, 1) && logs.Took(0));
}

TEST(AbilityScriptTarget_ShowsWhatItPlaces) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    scene.ReplaceEnemyWithFloor();
    AbilityLogs logs;
    (void)scene.Prepare("Places");
    scene.Begin();
    CHECK(scene.Checked(scene.ability, 1));
    scene.Confirm();
    CHECK(scene.Checked(scene.ability, 2) && logs.Took(0));
}

TEST(AbilityScriptTarget_ChoosesTheGround) {
    ScriptTargetScene scene;
    REQUIRE(scene.ready);
    scene.ReplaceEnemyWithFloor();
    AbilityLogs logs;
    (void)scene.Prepare("Stands");
    scene.Begin();
    CHECK(scene.Checked(scene.ability, 1) && logs.Took(0));
}

} // namespace ability_script_target_tests_file

} // namespace rocks::test
