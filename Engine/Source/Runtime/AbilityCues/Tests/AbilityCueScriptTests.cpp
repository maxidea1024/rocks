#include "CuePlayTestSupport.h"

#include <Abilities/Tests/AbilityScriptTestSupport.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/CueActorSettings.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ClassRef.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// Sparks로 만든 연출 Actor의 시험이다(Docs/Design/Abilities 9.7절).
namespace rocks::test {

namespace ability_cue_script_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::AbilityScripts;
using ability_test::CuePlayScene;
using ability_test::NamedProgram;

constexpr StringView ShieldText =
    R"spark(class Shield : AbilityCueActor {
    // 불린 함수를 한 자리씩 적는다. 1 Started, 2 Active, 3 Executed, 4 Removed, 5 모으기 직전,
    // 6 켬, 7 끔, 8 만듦, 9 시작이다.
    var Heard: int32 = 0;
    // 준 값이 모두 맞은 신호와, 대상 없이 빈 값을 받은 신호의 수다.
    var Right: int32 = 0;
    var Empty: int32 = 0;
    // 모을지에 대한 답이다. 0이 참, 1이 거짓, 2가 오류, 3이 멈춤이다.
    var Answer: int32 = 0;
    // Executed에서 멈추거나 스스로 끝낸다.
    var Breaks: bool = false;
    var Quits: bool = false;
    // Executed에서도 기다리기를 시작한다.
    var Naps: bool = false;
    // Started와 Executed가 시작한 기다리기가 끝난 수다.
    var Woke: int32 = 0;

    fn Note(mark: int32) {
        Heard = Heard * 10 + mark;
    }

    fn Take(target: Actor?, cue: AbilityScriptCue) {
        let raw = float(cue.RawMagnitude);
        if (target == null) {
            if (cue.Instigator == null && cue.SourceObject == null && cue.Location == null && Math.NearlyEqual(raw, 0.0, 0.001)) {
                Empty = Empty + 1;
            }

            return;
        }

        let sentBy = cue.Instigator == target && cue.Causer == target && cue.SourceObject != null && cue.AttachComponent != null;
        let numbers = Math.NearlyEqual(raw, 7.0, 0.001) && Math.NearlyEqual(float(cue.Level), 3.0, 0.001) && Math.NearlyEqual(float(cue.NormalizedMagnitude), 0.5, 0.001);
        let at = Math.NearlyEqual(cue.Location ?? vec3(0.0, 0.0, 0.0), vec3(1.0, 2.0, 3.0), 0.001);
        let facing = Math.NearlyEqual(cue.Normal ?? vec3(0.0, 0.0, 0.0), vec3(0.0, 0.0, 1.0), 0.001);
        if (sentBy && numbers && at && facing && cue.SurfaceType == 5) {
            Right = Right + 1;
        }
    }

    async fn Nap() {
        await Delay(0.05, Clock.Game);
        Woke = Woke + 1;
    }

    on Awake() {
        Note(8);
    }

    on Enable() {
        Note(6);
    }

    on Start() {
        Note(9);
    }

    on Disable() {
        Note(7);
    }

    override fn ReceiveCueStarted(target: Actor?, cue: AbilityScriptCue) {
        Note(1);
        Take(target, cue);
        Launch(Nap());
    }

    override fn ReceiveCueActive(target: Actor?, cue: AbilityScriptCue) {
        Note(2);
        Take(target, cue);
    }

    override fn ReceiveCueExecuted(target: Actor?, cue: AbilityScriptCue) {
        Note(3);
        Take(target, cue);
        if (Quits) {
            FinishCue();
        }

        if (Naps) {
            Launch(Nap());
        }

        Assert(!Breaks, "the shield is broken");
    }

    override fn ReceiveCueRemoved(target: Actor?, cue: AbilityScriptCue) {
        Note(4);
        Take(target, cue);
    }

    override fn ReceiveRecycle(): Result<bool> {
        Note(5);
        if (Answer == 2) {
            return Error.Failed;
        }

        Assert(Answer != 3, "the shield cannot be cleaned");
        return Answer == 0;
    }
}

// 아무것도 재정의하지 않는다.
class Plain : AbilityCueActor {
}
)spark";

constexpr StringView ShieldNames[] = {
    "Shield",        "Shield.Heard", "Shield.Right", "Shield.Empty", "Shield.Answer",
    "Shield.Breaks", "Shield.Quits", "Shield.Naps",  "Shield.Woke",  "Plain"};

constexpr StringView Heavy = "Ability.Attack.Heavy";

// Nap이 기다리는 시간만 다른 Shield다.
String SleepingFor(Allocator& allocator, StringView seconds) noexcept {
    constexpr StringView Before = "Delay(0.05";
    const usize at = ShieldText.Find(Before);
    const usize rest = at + Before.ByteCount();
    StringBuilder<> made(allocator);
    made.Append(ShieldText.SliceBytes(0, at)).Append("Delay(").Append(seconds);
    made.Append(ShieldText.SliceBytes(rest, ShieldText.ByteCount() - rest));
    String text(allocator);
    if (!made.Status() || !text.TryAssign(made.View())) {
        platform::Fatal("Test program could not be written");
    }

    return text;
}

// Shield가 아는 신호의 값이다. body가 스스로에게 보냈다.
AbilityCueParameters Sent(AbilityScene& world, ObjectHandle body, ObjectHandle component) noexcept {
    AbilityCueParameters made;
    made.normalizedMagnitude = 0.5f;
    made.rawMagnitude = 7.0f;
    made.level = 3.0f;
    made.instigator = body;
    made.causer = body;
    made.sourceObject = component;
    made.attachComponent = world.Get<Actor>(body).RootComponent();
    made.location = Vec3d(1.0, 2.0, 3.0);
    made.normal = Vec3d(0.0, 0.0, 1.0);
    made.surfaceType = 5;
    return made;
}

// Heavy의 연출 Actor가 className인 장면이다.
struct ScriptCueScene : AbilityScripts, CuePlayScene {
    explicit ScriptCueScene(const NamedProgram& used, StringView className) noexcept
        : AbilityScripts(used), CuePlayScene(WorldKind::Game, Subsystems(), Outer()),
          type(program.ClassId(className)) {
        cue = Cue(Heavy);
        Settings().type = ClassRef<AbilityCueActor>(type);
        ready = Attach();
    }

    explicit ScriptCueScene(StringView className = "Shield") noexcept
        : ScriptCueScene(NamedProgram{ShieldText, ShieldNames}, className) {
    }

    // World, 에셋을 읽는 곳, 에셋을 만든 곳의 순서로 끝낸다. Registry가 비어야 스크립트 클래스를
    // 등록에서 뺄 수 있다.
    ~ScriptCueScene() {
        world.End();
        cooked.manager.Reset();
        if (assetSession.BoundRegistry() == nullptr) {
            return;
        }

        cooked.ReleasePackages();
        assets.packages.Clear();
        CHECK(assets.assets.Shutdown(assets.access));
        CHECK(assetSession.ReleaseRegistry(assets.assets));
    }

    bool Attach() noexcept {
        StringBuilder<256> reason(allocator);
        return AttachTo(world) && assetSession.AddModule(*loaded, reason) &&
               assetSession.BindRegistry(assets.assets, assets.access,
                                         ScriptRegistryContext{nullptr, &world.dictionary}, reason);
    }

    CueActorSettings& Settings() noexcept {
        return assets.EditCue(cue).actor;
    }

    void Begin() noexcept {
        Open();
        body = SpawnAt(Vec3d(100.0, 200.0, 300.0));
        component = world.Give(body);
    }

    AbilityCueHandle StartIt() noexcept {
        return Start(component, Heavy, Sent(world, body, component));
    }

    void ExecuteIt() noexcept {
        Execute(component, Heavy, Sent(world, body, component));
    }

    // 살아 있는 연출 Actor 가운데 켜진 것이나 모아 둔 것의 수다. 마지막에 본 것을 last에 둔다.
    uint32 Count(bool enabled) noexcept {
        uint32 count = 0;
        const ObjectAccessContext access = world.world->Access();
        world.world->ForEachActor([&](ObjectHandle actor) noexcept {
            const auto made = world.world->Objects().AcquireType(access, actor);
            if (made && made.Value().Id() == type &&
                world.Get<Actor>(actor).IsEnabled() == enabled) {
                last = actor;
                ++count;
            }
        });
        return count;
    }

    // 켜진 연출 Actor와 모아 둔 연출 Actor의 수가 이만큼인지다.
    bool Has(uint32 used, uint32 resting) noexcept {
        return Count(false) == resting && Count(true) == used;
    }

    // 지난 확인 뒤 actor가 적은 것이 정확히 expected인지다. 본 것은 비운다.
    bool Heard(ObjectHandle actor, int32 expected) noexcept {
        const bool matched = IntIs(actor, "Shield.Heard", expected);
        SetInt(actor, "Shield.Heard", 0);
        return matched;
    }

    bool FrameHeard(ObjectHandle actor, int32 expected) noexcept {
        return world.Frame() && Heard(actor, expected);
    }

    // 스크립트 클래스다.
    TypeId type;
    ObjectHandle cue;
    ObjectHandle body;
    ObjectHandle component;
    ObjectHandle last;
    // 컴파일해 붙였는지다.
    bool ready = false;
};

} // namespace

TEST(AbilityCueScript_HearsEverySignal) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin();
    const AbilityCueHandle cue = scene.StartIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    const ObjectHandle shield = scene.last;
    CHECK(scene.Heard(shield, 8612));
    CHECK(scene.FrameHeard(shield, 9));
    scene.ExecuteIt();
    CHECK(scene.FrameHeard(shield, 3) && scene.IntIs(shield, "Shield.Right", 3));

    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard(shield, 457) && scene.Has(0, 1));
    // 꺼짐도 대상과 함께 온다.
    CHECK(scene.IntIs(shield, "Shield.Empty", 0) && logs.Took(0));

    // 켜진 채 대상이 사라지면 빈 값이다.
    (void)scene.StartIt();
    CHECK(scene.FrameHeard(shield, 612));
    REQUIRE(scene.world.world->DestroyActor(scene.body));
    CHECK(scene.FrameHeard(shield, 457) && scene.IntIs(shield, "Shield.Empty", 1));
    CHECK(logs.Took(0));
}

// 스크립트는 World의 객체만 받는다. 에셋을 원본으로 준 신호도 나머지 값과 함께 받는다.
TEST(AbilityCueScript_HearsACueSentByAnAsset) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin();
    AbilityCueParameters sent = Sent(scene.world, scene.body, scene.component);
    sent.sourceObject = scene.cue;
    scene.Execute(scene.component, Heavy, sent);
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    // 원본이 비었으므로 준 값이 모두 맞지는 않는다.
    CHECK(scene.Heard(scene.last, 863) && scene.IntIs(scene.last, "Shield.Right", 0));
    CHECK(logs.Took(0));
}

// 다시 쓰면 필드가 그대로고, 끄면서 기다리던 것은 취소된다.
TEST(AbilityCueScript_IsUsedAgain) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Begin();
    const AbilityCueHandle first = scene.StartIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    const ObjectHandle shield = scene.last;
    scene.Remove(scene.component, first);
    REQUIRE(scene.world.Frame() && scene.Has(0, 1));
    CHECK(scene.Heard(shield, 86129457));
    CHECK(scene.world.Frame(1.0) && scene.world.Frame());
    // 켤 때 둘, 끌 때 하나를 받았다.
    CHECK(scene.IntIs(shield, "Shield.Woke", 0) && scene.IntIs(shield, "Shield.Right", 3));

    (void)scene.StartIt();
    CHECK(scene.world.Frame() && scene.Has(1, 0) && scene.last == shield);
    CHECK(scene.Heard(shield, 612) && scene.IntIs(shield, "Shield.Right", 5));
    CHECK(scene.world.Frame(1.0) && scene.world.Frame() && scene.IntIs(shield, "Shield.Woke", 1));
}

// 이미 꺼진 Actor는 끄면서 취소되지 않는다. 모을 때 따로 취소한다.
TEST(AbilityCueScript_StopsWaitingWhenAlreadyDisabled) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Begin();
    const AbilityCueHandle cue = scene.StartIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    const ObjectHandle shield = scene.last;
    REQUIRE(scene.world.world->With<Actor>(
        shield, [](Actor& actor) noexcept { return actor.SetEnabled(false); }));
    scene.SetBool(shield, "Shield.Naps", true);
    scene.ExecuteIt();
    REQUIRE(scene.world.Frame());
    scene.Remove(scene.component, cue);
    CHECK(scene.world.Frame() && scene.world.Frame(1.0) && scene.world.Frame());
    CHECK(scene.Has(0, 1) && scene.IntIs(shield, "Shield.Woke", 0));
}

TEST(AbilityCueScript_CanFinishItself) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Settings().finishesItself = true;
    scene.Begin();
    scene.ExecuteIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    CHECK(scene.world.Frame(20.0) && scene.Has(1, 0));
    const ObjectHandle waiting = scene.last;
    // 끝나 가는 것은 새 신호를 받지 않는다. 새것을 만든다.
    scene.SetBool(waiting, "Shield.Quits", true);
    scene.ExecuteIt();
    CHECK(scene.world.Frame() && scene.Has(2, 0));

    const AbilityCueHandle cue = scene.StartIt();
    CHECK(scene.world.Frame() && scene.Has(3, 0));
    const ObjectHandle held = scene.last;
    scene.SetBool(held, "Shield.Quits", true);
    CHECK(scene.Heard(held, 8612));
    scene.ExecuteIt();
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(scene.Has(2, 1) && scene.last != held);
    // 시작, 실행, 대상 없는 꺼짐, 모으기, 끔이다.
    CHECK(scene.Heard(held, 93457) && scene.IntIs(held, "Shield.Empty", 1));
    scene.Remove(scene.component, cue);
    CHECK(scene.world.Frame() && scene.Has(2, 1));
}

// 되돌리지 못한 Actor는 모으지 않고 없앤다.
TEST(AbilityCueScript_IsNotKeptWithoutAnAnswer) {
    struct Case {
        int32 answer = 0;
        uint32 errors = 0;
        uint32 warnings = 0;
        StringView text{};
    };

    // 3은 스크립트가 멈춘다. Assert의 메시지와 멈춘 위치가 따로 남는다.
    constexpr Case Cases[] = {{0}, {1}, {2, 0, 1, "ReceiveRecycle"}, {3, 2, 1, "ReceiveRecycle"}};
    for (const Case& item : Cases) {
        ScriptCueScene scene;
        REQUIRE(scene.ready);
        scene.Begin();
        const AbilityCueHandle cue = scene.StartIt();
        REQUIRE(scene.world.Frame() && scene.Has(1, 0));
        scene.SetInt(scene.last, "Shield.Answer", item.answer);
        scene.Remove(scene.component, cue);
        AbilityLogs logs;
        CHECK(scene.world.Frame() && scene.Has(0, item.answer == 0 ? 1 : 0));
        CHECK(logs.Took(item.errors, item.warnings, item.text));
    }
}

// 거듭 멈춘 Actor는 아무 함수도 받지 않는다. 다시 쓰지 않고, 스스로 끝내기를 기다리지도 않는다.
TEST(AbilityCueScript_DropsAnIsolatedActor) {
    constexpr uint32 FaultsToIsolate = 3;
    for (const bool finishesItself : {false, true}) {
        ScriptCueScene scene;
        REQUIRE(scene.ready);
        scene.Settings().finishesItself = finishesItself;
        scene.Begin();
        const AbilityCueHandle cue = scene.StartIt();
        REQUIRE(scene.world.Frame() && scene.Has(1, 0));
        const ObjectHandle broken = scene.last;
        const World& world = *scene.world.world;
        scene.SetBool(broken, "Shield.Breaks", true);
        for (uint32 fault = 0; fault < FaultsToIsolate; ++fault) {
            CHECK(!world.IsScriptObjectIsolated(broken));
            scene.ExecuteIt();
            REQUIRE(scene.world.Frame());
        }

        // 켜져 있는 동안에는 신호가 꺼질 때까지 둔다.
        CHECK(world.IsScriptObjectIsolated(broken) && scene.world.Frame() && scene.Has(1, 0));
        scene.Remove(scene.component, cue);
        REQUIRE(scene.world.Frame() && scene.world.Frame());
        CHECK(scene.Has(0, 0));

        (void)scene.StartIt();
        CHECK(scene.world.Frame() && scene.Has(1, 0) && scene.Heard(scene.last, 8612));
    }
}

// 모아 둔 동안 격리된 것은 꺼내지 않고 없앤다.
TEST(AbilityCueScript_DropsAnIsolatedSpare) {
    constexpr uint32 FaultsToIsolate = 3;
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Settings().preallocated = 1;
    scene.Begin();
    REQUIRE(scene.world.Frame() && scene.Has(0, 1));
    const ObjectHandle broken = scene.last;
    scene.SetBool(broken, "Shield.Breaks", true);
    for (uint32 fault = 0; fault < FaultsToIsolate; ++fault) {
        REQUIRE(scene.world.world->With<AbilityCueActor>(
            broken, [](AbilityCueActor& actor) noexcept { actor.ReceiveCueExecuted({}, {}); }));
    }

    REQUIRE(scene.world.world->IsScriptObjectIsolated(broken));
    (void)scene.StartIt();
    CHECK(scene.world.Frame() && scene.Has(1, 0) && scene.last != broken);
    CHECK(scene.Heard(scene.last, 8612));
}

// 다시 읽으면 끝내려고 기다리던 것이 취소된다. 스스로 끝내기를 더 기다리지 않는다.
TEST(AbilityCueScript_FinishesAfterAReload) {
    // 바뀐 것이 없는 프로그램은 다시 읽지 않는다. 기다리는 시간만 바꾼다.
    SystemAllocator texts;
    const String once = SleepingFor(texts, "0.06");
    const String twice = SleepingFor(texts, "0.07");
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Settings().finishesItself = true;
    scene.Begin();
    const AbilityCueHandle cue = scene.StartIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    scene.ExecuteIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 0));
    // 켜져 있는 동안에는 다시 읽어도 둔다.
    REQUIRE(scene.Reload(NamedProgram{once.View(), ShieldNames}));
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.Has(1, 0));
    scene.Remove(scene.component, cue);
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.Has(1, 0));
    REQUIRE(scene.Reload(NamedProgram{twice.View(), ShieldNames}));
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.Has(0, 1));
}

TEST(AbilityCueScript_CanBeMadeAhead) {
    ScriptCueScene scene;
    REQUIRE(scene.ready);
    scene.Settings().preallocated = 2;
    scene.Begin();
    CHECK(scene.world.Frame() && scene.Has(0, 1) && scene.world.Frame() && scene.Has(0, 2));
    // 만들기만 했다. 켜지 않았다.
    CHECK(scene.IntIs(scene.last, "Shield.Heard", 8));
    (void)scene.StartIt();
    CHECK(scene.world.Frame() && scene.Has(1, 1) && scene.Heard(scene.last, 8612));
}

// 아무것도 재정의하지 않은 클래스도 모으고 다시 쓴다.
TEST(AbilityCueScript_NeedsNoOverrides) {
    ScriptCueScene scene("Plain");
    REQUIRE(scene.ready);
    scene.Settings().executedLifeMs = 0.0f;
    scene.Begin();
    AbilityLogs logs;
    for (uint32 round = 0; round < 2; ++round) {
        scene.ExecuteIt();
        CHECK(scene.world.Frame() && scene.world.Frame() && scene.Has(0, 1));
    }

    CHECK(logs.Took(0));
}

// 다시 읽으면 쓰는 중인 것과 모아 둔 것이 함께 바뀌고 그대로 이어서 쓴다.
TEST(AbilityCueScript_SurvivesAReload) {
    static constexpr StringView Texts[] = {R"spark(class Ember : AbilityCueActor {
    var Heat: int32 = 0;

    override fn ReceiveCueExecuted(_: Actor?, _: AbilityScriptCue) {
        Heat = Heat + 1;
    }
}
)spark",
                                           R"spark(class Ember : AbilityCueActor {
    var Heat: int32 = 0;

    override fn ReceiveCueExecuted(_: Actor?, _: AbilityScriptCue) {
        Heat = Heat + 10;
    }
}
)spark",
                                           R"spark(open class Glow : AbilityCueActor {
    var Bright: int32 = 5;
}

class Ember : Glow {
    var Heat: int32 = 0;

    override fn ReceiveCueExecuted(_: Actor?, _: AbilityScriptCue) {
        Heat = Heat + 100;
    }
}
)spark"};
    static constexpr StringView Names[] = {"Ember", "Ember.Heat", "Glow", "Glow.Bright"};
    // 기반이 그대로면 앞의 둘만 있다.
    const Span<const StringView> plain = Span<const StringView>(Names, 2);
    ScriptCueScene scene(NamedProgram{Texts[0], plain}, "Ember");
    REQUIRE(scene.ready);
    scene.Settings().preallocated = 2;
    scene.Begin();
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    const AbilityCueHandle cue = scene.StartIt();
    scene.ExecuteIt();
    REQUIRE(scene.world.Frame() && scene.Has(1, 1));
    const ObjectHandle first = scene.last;
    CHECK(scene.IntIs(first, "Ember.Heat", 1));

    REQUIRE(scene.Reload(NamedProgram{Texts[1], plain}) && scene.world.Frame());
    scene.ExecuteIt();
    CHECK(scene.world.Frame() && scene.Has(1, 1) && scene.last == first);
    CHECK(scene.IntIs(first, "Ember.Heat", 11));

    // 기반이 바뀌면 Actor를 새로 만들고 필드를 옮긴다.
    REQUIRE(scene.Reload(NamedProgram{Texts[2], Names}) && scene.world.Frame());
    scene.ExecuteIt();
    CHECK(scene.world.Frame() && scene.Has(1, 1) && scene.last != first);
    CHECK(scene.IntIs(scene.last, "Ember.Heat", 111));

    // 새 Actor도 끝나면 모이고 다시 쓰인다.
    scene.Remove(scene.component, cue);
    CHECK(scene.world.Frame() && scene.Has(0, 2));
    (void)scene.StartIt();
    scene.ExecuteIt();
    CHECK(scene.world.Frame() && scene.Has(1, 1));
}

} // namespace ability_cue_script_tests_file

} // namespace rocks::test
