#include "CuePlayTestSupport.h"

#include <AbilitiesTestFixtures/TestCueActor.generated.h>
#include <AbilitiesTestFixtures/TestCueActor.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/CueActorSettings.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Object/ClassRef.h>

// 연출 Actor를 만들고, 신호를 건네고, 다시 쓰는 시험이다(Docs/Design/Abilities 8.7절).
namespace rocks::test {

namespace ability_cue_actor_tests_file {

namespace {

using abilities_fixture::TestCueActor;
using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using Call = abilities_fixture::TestCueActorCall;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView Light = "Ability.Attack.Light";
constexpr StringView Attack = "Ability.Attack";
const Vec3d Here(100.0, 200.0, 300.0);
const Vec3d There(-50.0, 0.0, 10.0);

// 연출 Actor가 불린 함수를 한 글자씩 적는다: w 만듦, e 켬, d 끔, S·A·X·R 신호 넷, r 모으기 직전,
// D 없어짐.
char LetterOf(Call call) noexcept {
    switch (call) {
    case Call::Awake:
        return 'w';
    case Call::Enable:
        return 'e';
    case Call::Disable:
        return 'd';
    case Call::Started:
        return 'S';
    case Call::Active:
        return 'A';
    case Call::Executed:
        return 'X';
    case Call::Removed:
        return 'R';
    case Call::Recycle:
        return 'r';
    case Call::Destroy:
        break;
    }

    return 'D';
}

// 다시 만든 Actor가 이어받게 한다.
struct CueHandlePair {
    ObjectHandle from;
    ObjectHandle to;

    static ObjectHandle Find(void* user, ObjectHandle handle) noexcept {
        const CueHandlePair& pair = *static_cast<const CueHandlePair*>(user);
        return handle == pair.from ? pair.to : handle;
    }
};

struct CueActorScene : CuePlayScene {
    static constexpr usize TextBytes = 128;

    CueActorScene() noexcept {
        Connect(probe.onActor, [this](TestCueActor& actor, Call call, ObjectHandle target,
                                      const AbilityCueParameters& parameters) noexcept {
            Hear(actor, call, target, parameters);
        });
        cue = MakeCue(Heavy);
    }

    // World가 끝나며 없애는 Actor는 듣지 않는다.
    ~CueActorScene() {
        probe.onActor = {};
    }

    ObjectHandle MakeCue(StringView tag) noexcept {
        const ObjectHandle made = Cue(tag);
        assets.EditCue(made).actor.type = ClassRef<AbilityCueActor>::Of<TestCueActor>();
        return made;
    }

    CueActorSettings& Settings() noexcept {
        return assets.EditCue(cue).actor;
    }

    void Begin() noexcept {
        Open();
        body = SpawnAt(Here);
        component = world.Give(body);
    }

    void Hear(TestCueActor& actor, Call call, ObjectHandle target,
              const AbilityCueParameters& parameters) noexcept {
        if (length == TextBytes) {
            platform::Fatal("Test record is full");
        }

        text[length++] = LetterOf(call);
        if (call == Call::Awake && livesFor > 0.0 && !actor.SetLifeSpan(livesFor)) {
            platform::Fatal("Test actor could not be given a life span");
        }

        if (call == Call::Started || call == Call::Active || call == Call::Executed ||
            call == Call::Removed) {
            last = actor.Handle();
            lastTarget = target;
            lastMagnitude = parameters.rawMagnitude;
            if (call == finishAt) {
                actor.FinishCue();
            }
        }
    }

    // 지난 확인 뒤 적힌 것이 정확히 expected인지다. 본 것은 비운다.
    bool Heard(StringView expected) noexcept {
        const bool matched = StringView(text, length) == expected;
        if (!matched) {
            printf("  heard '%.*s'\n", static_cast<int>(length), text);
        }

        length = 0;
        return matched;
    }

    bool FrameHeard(StringView expected,
                    double seconds = ability_test::AbilityScene::FrameSeconds) noexcept {
        return world.Frame(seconds) && Heard(expected);
    }

    Actor& ActorOf(ObjectHandle actor) noexcept {
        return world.Get<Actor>(actor);
    }

    SceneComponent& RootOf(ObjectHandle actor) noexcept {
        return world.Get<SceneComponent>(ActorOf(actor).RootComponent());
    }

    // 모아 둔 Actor인지다.
    bool IsResting(ObjectHandle actor) noexcept {
        const Actor& value = ActorOf(actor);
        return !value.IsEnabled() && value.IsHidden() && !value.GetActorEnableCollision() &&
               value.Owner().IsNull() && value.Instigator().IsNull() &&
               RootOf(actor).Parent().IsNull();
    }

    bool IsInUse(ObjectHandle actor) noexcept {
        const Actor& value = ActorOf(actor);
        return value.IsEnabled() && !value.IsHidden() && value.GetActorEnableCollision() &&
               value.Owner() == body;
    }

    ObjectHandle cue;
    ObjectHandle body;
    ObjectHandle component;
    char text[TextBytes] = {};
    usize length = 0;
    // 마지막에 신호를 받은 Actor와 그 값이다.
    ObjectHandle last;
    ObjectHandle lastTarget;
    float lastMagnitude = 0.0f;
    // 이 신호를 받으면 스스로 끝낸다. Awake면 끝내지 않는다.
    Call finishAt = Call::Awake;
    // 0보다 크면 만들 때 수명(초)을 준다.
    double livesFor = 0.0;
};

} // namespace

TEST(AbilityCueActor_TakesEverySignal) {
    CueActorScene scene;
    (void)scene.Add(scene.cue, List::Started, 1);
    scene.Begin();
    AbilityCueParameters parameters;
    parameters.rawMagnitude = 7.0f;
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy, parameters);
    CHECK(scene.FrameHeard("weSA") && scene.Took({1}));
    const ObjectHandle first = scene.last;
    CHECK(scene.IsInUse(first) && scene.lastTarget == scene.body && scene.lastMagnitude == 7.0f);
    CHECK((scene.RootOf(first).WorldLocation() - Here).Length() < CuePlayScene::Tolerance);

    // 켜진 동안의 실행은 같은 Actor가 받고, 그 뒤에도 켜져 있다.
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("X") && scene.last == first);
    CHECK(scene.FrameHeard("", 20.0));
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget == scene.body);
    CHECK(scene.IsResting(first));
}

TEST(AbilityCueActor_IsUsedAgain) {
    CueActorScene scene;
    scene.Settings().executedLifeMs = 1000.0f;
    AbilityCue& asset = scene.assets.EditCue(scene.cue);
    asset.placement.attach = CueAttach::Target;
    asset.placement.scale = Vec3d(2.0, 2.0, 2.0);
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX"));
    const ObjectHandle actor = scene.last;
    CHECK(scene.RootOf(actor).Parent() == scene.ActorOf(scene.body).RootComponent());
    CHECK(scene.FrameHeard("", 0.9));
    CHECK(scene.FrameHeard("rd", 0.2) && scene.IsResting(actor));

    // 다른 자리에 다시 놓인다.
    const ObjectHandle other = scene.SpawnAt(There);
    const ObjectHandle component = scene.world.Give(other);
    AbilityCueParameters parameters;
    parameters.instigator = scene.body;
    scene.Execute(component, Heavy, parameters);
    CHECK(scene.FrameHeard("eX") && scene.last == actor);
    const SceneComponent& root = scene.RootOf(actor);
    CHECK((root.WorldLocation() - There).Length() < CuePlayScene::Tolerance);
    CHECK((root.WorldScale3D() - Vec3d(2.0, 2.0, 2.0)).Length() < CuePlayScene::Tolerance);
    CHECK(root.Parent() == scene.ActorOf(other).RootComponent());
    CHECK(scene.ActorOf(actor).Owner() == other && scene.ActorOf(actor).Instigator() == scene.body);
    CHECK(scene.ActorOf(actor).IsEnabled() && !scene.ActorOf(actor).IsHidden());
}

// 끝나 가는 Actor는 새 신호를 받지 않는다. 폭발이 겹쳐도 앞의 것이 끊기지 않는다.
TEST(AbilityCueActor_LetsTheLastOneFinish) {
    CueActorScene scene;
    scene.Settings().finishDelayMs = 1000.0f;
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX"));
    const ObjectHandle burst = scene.last;
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle held = scene.last;
    CHECK(held != burst);
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("R") && scene.IsInUse(held));

    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA") && scene.last != held && scene.last != burst);
    CHECK(scene.FrameHeard("rd", 1.0) && scene.IsResting(held) && scene.IsInUse(burst));
    CHECK(scene.FrameHeard("rd", 5.0) && scene.IsResting(burst) && scene.IsInUse(scene.last));
}

TEST(AbilityCueActor_CanFinishItself) {
    CueActorScene scene;
    scene.Settings().finishesItself = true;
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX") && scene.FrameHeard("", 20.0));
    const ObjectHandle burst = scene.last;
    scene.world.Get<TestCueActor>(burst).FinishCue();
    // 부른 자리에서는 끝나지 않는다.
    CHECK(scene.Heard("") && scene.FrameHeard("rd") && scene.IsResting(burst));
    // 모아 둔 것은 끝낼 것이 없다.
    scene.world.Get<TestCueActor>(burst).FinishCue();
    CHECK(scene.FrameHeard(""));

    // 켜진 채 끝내면 대상 없이 끈다. 신호가 꺼질 때는 받을 Actor가 없다.
    scene.finishAt = Call::Active;
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("eSARrd") && scene.lastTarget.IsNull());
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard(""));

    scene.finishAt = Call::Removed;
    scene.Remove(scene.component, scene.Start(scene.component, Heavy));
    CHECK(scene.FrameHeard("eSRrd") && scene.lastTarget == scene.body);
}

TEST(AbilityCueActor_EndsWithItsTarget) {
    CueActorScene scene;
    scene.assets.EditCue(scene.cue).placement.attach = CueAttach::Target;
    scene.Begin();
    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle held = scene.last;
    REQUIRE(scene.world.world->DestroyActor(scene.body));
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget.IsNull() && scene.IsResting(held));

    // 없는 대상에는 만들지 않는다. 신호가 떠난 뒤 사라져도 그렇다.
    const ObjectHandle other = scene.SpawnAt(There);
    const ObjectHandle component = scene.world.Give(other);
    scene.Execute(component, Heavy);
    REQUIRE(scene.world.world->DestroyActor(other));
    CHECK(scene.FrameHeard("") && scene.FrameHeard(""));

    // 게임이 직접 없애도 된다.
    AbilityLogs logs;
    const ObjectHandle third = scene.world.Give(scene.SpawnAt(There));
    const AbilityCueHandle cue = scene.Start(third, Heavy);
    CHECK(scene.FrameHeard("eSA") && scene.last == held);
    REQUIRE(scene.world.world->DestroyActor(held));
    REQUIRE(scene.world.Frame());
    scene.length = 0;
    scene.Remove(third, cue);
    CHECK(scene.FrameHeard(""));
    scene.Execute(third, Heavy);
    CHECK(scene.FrameHeard("weX") && logs.Took(0));
}

TEST(AbilityCueActor_CanBeSplitByInstigator) {
    CueActorScene scene;
    scene.Settings().perInstigator = true;
    scene.Settings().repeatsStarted = false;
    scene.Begin();
    AbilityCueParameters mine;
    mine.instigator = scene.body;
    AbilityCueParameters theirs;
    theirs.instigator = scene.SpawnAt(There);
    const AbilityCueHandle first = scene.Start(scene.component, Heavy, mine);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle one = scene.last;
    const AbilityCueHandle second = scene.Start(scene.component, Heavy, theirs);
    CHECK(scene.FrameHeard("weSA") && scene.last != one);
    CHECK(scene.ActorOf(scene.last).Instigator() == theirs.instigator);
    // 이미 받은 Started는 다시 받지 않는다. Active는 받는다.
    const AbilityCueHandle third = scene.Start(scene.component, Heavy, mine);
    CHECK(scene.FrameHeard("A") && scene.last == one);
    scene.Remove(scene.component, third);
    scene.Remove(scene.component, first);
    CHECK(scene.FrameHeard(""));
    // 신호가 완전히 꺼지면 모두 끝난다.
    scene.Remove(scene.component, second);
    CHECK(scene.FrameHeard("RRrdrd"));
}

TEST(AbilityCueActor_CanBeSplitBySource) {
    CueActorScene scene;
    scene.Settings().perSourceObject = true;
    scene.Settings().repeatsActive = false;
    scene.Begin();
    AbilityCueParameters sword;
    sword.sourceObject = scene.SpawnAt(There);
    AbilityCueParameters bow;
    bow.sourceObject = scene.SpawnAt(There);
    (void)scene.Start(scene.component, Heavy, sword);
    CHECK(scene.FrameHeard("weSA"));
    (void)scene.Start(scene.component, Heavy, bow);
    CHECK(scene.FrameHeard("weSA"));
    (void)scene.Start(scene.component, Heavy, sword);
    CHECK(scene.FrameHeard("S"));
}

// 조건은 항목과 함께 한 번 정한다. 이미 켜진 것은 조건이 깨져도 꺼진다.
TEST(AbilityCueActor_AsksTheCondition) {
    CueActorScene scene;
    scene.assets.AddTag(scene.assets.EditCue(scene.cue).condition.targetTags.required, "Team");
    (void)scene.Add(scene.cue, List::Executed, 3);
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("") && scene.Took({}));
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.component);
    REQUIRE(abilities.AddLooseTag(scene.world.Tag("Team")));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX") && scene.Took({3}));
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    REQUIRE(abilities.RemoveLooseTag(scene.world.Tag("Team")));
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd"));
}

// 한 에셋의 Actor도 신호의 태그마다 따로다. 조상 에셋의 Actor는 부르면 함께 켜지고 꺼진다.
TEST(AbilityCueActor_FollowsTheTag) {
    CueActorScene scene;
    (void)scene.MakeCue(Attack);
    scene.assets.EditCue(scene.cue).callParent = true;
    scene.Begin();
    const AbilityCueHandle heavy = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSweSAA"));
    const AbilityCueHandle light = scene.Start(scene.component, Light);
    CHECK(scene.FrameHeard("weSA"));
    scene.Remove(scene.component, light);
    CHECK(scene.FrameHeard("Rrd"));
    scene.Remove(scene.component, heavy);
    CHECK(scene.FrameHeard("RRrdrd"));
}

TEST(AbilityCueActor_CanBeMadeAhead) {
    CueActorScene scene;
    scene.Settings().preallocated = 2;
    // 같은 클래스는 큰 수를 따른다.
    scene.assets.EditCue(scene.MakeCue(Light)).actor.preallocated = 1;
    scene.Begin();
    // 프레임마다 하나다. 켜지 않은 채 만든다.
    CHECK(scene.FrameHeard("w") && scene.FrameHeard("w") && scene.FrameHeard(""));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("eX") && scene.IsInUse(scene.last));
    scene.Execute(scene.component, Light);
    CHECK(scene.FrameHeard("eX") && scene.IsInUse(scene.last));
    scene.Execute(scene.component, Light);
    CHECK(scene.FrameHeard("weX"));
}

TEST(AbilityCueActor_IsNotKeptWhenItRefuses) {
    CueActorScene scene;
    scene.Settings().executedLifeMs = 0.0f;
    scene.probe.actorsRecycle = false;
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    REQUIRE(scene.world.Frame());
    const ObjectHandle refused = scene.last;
    REQUIRE(scene.world.Frame());
    CHECK(!scene.world.world->GetActorState(refused));

    // 수명이 있는 것도 모으지 않는다.
    scene.probe.actorsRecycle = true;
    scene.Execute(scene.component, Heavy);
    scene.livesFor = 60.0;
    REQUIRE(scene.world.Frame());
    const ObjectHandle mortal = scene.last;
    CHECK(mortal != refused);
    REQUIRE(scene.world.Frame());
    CHECK(!scene.world.world->GetActorState(mortal));
}

TEST(AbilityCueActor_LeavesNothingWhenItCannotBeMade) {
    CueActorScene scene;
    scene.Settings().preallocated = 3;
    scene.probe.actorsFail = true;
    AbilityLogs logs;
    scene.Begin();
    // 미리 만들기는 한 번 실패하면 그만둔다.
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(logs.Took(1, 0, "could not be made ahead: InvalidArgument"));
    scene.Execute(scene.component, Heavy);
    scene.Execute(scene.component, Heavy);
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(0, 1, "could not make its actor: InvalidArgument"));
    CHECK(scene.last.IsNull());

    scene.length = 0;
    scene.probe.actorsFail = false;
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX") && logs.Took(0));
}

// 스크립트를 다시 만들어 Actor가 바뀌면 새 Actor가 이어받는다.
TEST(AbilityCueActor_FollowsRemadeActors) {
    CueActorScene scene;
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle old = scene.last;
    const auto remade = scene.world.world->SpawnActor<TestCueActor>();
    REQUIRE(remade);
    CueHandlePair moved{old, remade.Value()};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(&CueHandlePair::Find, &moved));
    REQUIRE(scene.world.world->DestroyActor(old));
    scene.Remove(scene.component, cue);
    REQUIRE(scene.world.Frame());
    CHECK(scene.last == remade.Value() && scene.lastTarget == scene.body);
    CHECK(scene.IsResting(remade.Value()) && !scene.world.world->GetActorState(old));
}

// 끄는 신호를 잃어도 끝난다.
TEST(AbilityCueActor_EndsWithoutMemory) {
    CueActorScene scene;
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    AbilityLogs logs;
    scene.world.memory.FailOnAttempt(1);
    while (scene.world.memory.Attempts() == 0) {
        scene.Execute(scene.component, Light);
    }

    scene.world.memory.FailOnAttempt(1);
    scene.Remove(scene.component, cue);
    scene.world.memory.DisableFailure();
    CHECK(logs.Took(2, 0, "An ability cue was dropped"));
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget.IsNull());
}

} // namespace ability_cue_actor_tests_file

} // namespace rocks::test
