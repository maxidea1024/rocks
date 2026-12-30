#include "CuePlayTestSupport.h"

#include <AbilitiesTestFixtures/TestCueActor.generated.h>
#include <AbilitiesTestFixtures/TestCueActor.h>
#include <AbilitiesTestFixtures/TestCueReceiverActor.generated.h>
#include <AbilitiesTestFixtures/TestCueReceiverActor.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/CueActorSettings.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/ClassRef.h>

// 연출 Actor를 만들고, 신호를 건네고, 다시 쓰는 시험이다(Docs/Design/Abilities 8.7절).
namespace rocks::test {

namespace ability_cue_actor_tests_file {

namespace {

using abilities_fixture::TestCueActor;
using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using ability_test::CueVersion;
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

    // waits가 참이면 연출이 읽어야 할 에셋을 가진 Started 항목(번호 1)을 둔다. Settle 뒤에 낸다.
    explicit CueActorScene(bool waits = false) noexcept {
        Connect(probe.onActor, [this](TestCueActor& actor, Call call, ObjectHandle target,
                                      const AbilityCueParameters& parameters) noexcept {
            Hear(actor, call, target, parameters);
        });
        if (!waits) {
            cue = MakeCue(Heavy);
            return;
        }

        (void)assets.Effect();
        const uint64 needed[] = {LastPackage()};
        cue = MakeCue(Heavy, Span<const uint64>(needed));
        if (!Add(cue, List::Started, 1)
                 .asset.TryAssign(asset_test::FixedId(needed[0]), StringView())) {
            platform::Fatal("Test cue could not refer to its asset");
        }
    }

    // World가 끝나며 없애는 Actor는 듣지 않는다.
    ~CueActorScene() {
        probe.onActor = {};
    }

    ObjectHandle MakeCue(StringView tag, Span<const uint64> members = {}) noexcept {
        const ObjectHandle made = Cue(tag, members);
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
        }

        if (react) {
            react(actor, call);
        }
    }

    // 연출 Actor가 불릴 때마다 할 일을 정한다. callable이 쓰는 것은 다음 React나 시험의 끝까지
    // 산다.
    template <class Callable>
    void React(Callable callable) noexcept {
        Connect(react, Move(callable));
    }

    // call을 받은 Actor가 스스로 끝낸다.
    void FinishAt(Call at) noexcept {
        React([at](TestCueActor& actor, Call call) noexcept {
            if (call == at) {
                actor.FinishCue();
            }
        });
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
    Function<void(TestCueActor&, Call)> react;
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
    scene.FinishAt(Call::Active);
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("eSARrd") && scene.lastTarget.IsNull());
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard(""));

    scene.FinishAt(Call::Removed);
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

// 다시 저장하며 수를 늘리면 그만큼 더 만들고, 새 신호는 새 클래스 설정을 따른다(3.7절).
TEST(AbilityCueActor_MakesAheadWhatASavedCueAsks) {
    CueVersion next;
    CueActorSettings& settings = next.assets.EditCue(next.Cue(Heavy)).actor;
    settings.type = ClassRef<AbilityCueActor>::Of<TestCueActor>();
    settings.preallocated = 2;
    CueActorScene scene;
    scene.cooked.refreshable = true;
    scene.Begin();
    CHECK(scene.FrameHeard(""));
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle used = scene.last;

    next.Refresh(scene, 1);
    CHECK(scene.Heard(""));
    // 쓰는 것까지 세어 하나를 더 만든다. 켜 둔 것은 그대로다.
    CHECK(scene.FrameHeard("w") && scene.FrameHeard("") && scene.IsInUse(used));
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd") && scene.last == used);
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

// 에셋을 기다리는 동안 꺼진 신호는 늦게 읽혀도 Actor를 켜지 않는다. 끝낼 신호가 다시 오지 않는다.
TEST(AbilityCueActor_IsNotMadeWhenItEndedWhileLoading) {
    CueActorScene scene(true);
    scene.Begin();
    const AbilityCueHandle first = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard(""));
    scene.Remove(scene.component, first);
    CHECK(scene.FrameHeard("") && scene.Took({}));
    scene.Settle();
    CHECK(scene.FrameHeard("") && scene.Took({1}));
    // 다음 신호는 켠다.
    const AbilityCueHandle second = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA") && scene.Took({1}));
    scene.Remove(scene.component, second);
    CHECK(scene.FrameHeard("Rrd"));
}

TEST(AbilityCueActor_IsNotMadeWhenTheEndIsLost) {
    CueActorScene scene(true);
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard(""));
    AbilityLogs logs;
    scene.world.memory.FailOnAttempt(1);
    while (scene.world.memory.Attempts() == 0) {
        scene.Execute(scene.component, Light);
    }

    scene.world.memory.FailOnAttempt(1);
    scene.Remove(scene.component, cue);
    scene.world.memory.DisableFailure();
    CHECK(logs.Took(2, 0, "An ability cue was dropped"));
    scene.Settle();
    CHECK(scene.FrameHeard("") && scene.Took({1}));
}

// Started만 에셋을 기다려도 Active가 앞지르지 않는다.
TEST(AbilityCueActor_HearsSignalsInOrder) {
    CueActorScene scene(true);
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("") && scene.FrameHeard(""));
    scene.Settle();
    CHECK(scene.FrameHeard("weSAX") && scene.Took({1}));
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd"));
}

// 클래스가 OnAwake에서 정한 숨김과 충돌은 새로 만든 것, 미리 만든 것, 다시 쓰는 것이 모두 같다.
TEST(AbilityCueActor_KeepsWhatItDecidedWhenMade) {
    CueActorScene scene;
    scene.Settings().preallocated = 1;
    scene.React([](TestCueActor& actor, Call call) noexcept {
        if (call == Call::Awake) {
            CHECK(!actor.IsEnabled());
            CHECK(actor.SetActorHiddenInGame(true));
            CHECK(actor.SetActorEnableCollision(false));
        }
    });
    const auto isGhost = [&](ObjectHandle actor) noexcept {
        const Actor& value = scene.ActorOf(actor);
        return value.IsEnabled() && value.IsHidden() && !value.GetActorEnableCollision();
    };
    scene.Begin();
    CHECK(scene.FrameHeard("w"));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("eX") && isGhost(scene.last));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX") && isGhost(scene.last));
    CHECK(scene.FrameHeard("rdrd", 6.0) && scene.IsResting(scene.last));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("eX") && isGhost(scene.last));
}

// 자리를 잡고 붙은 뒤에 켜고, 끈 뒤에 있던 자리에서 뗀다.
TEST(AbilityCueActor_MovesOnlyWhileItIsOff) {
    CueActorScene scene;
    scene.assets.EditCue(scene.cue).placement.attach = CueAttach::Target;
    scene.Begin();
    ObjectHandle target = scene.body;
    Vec3d expected = Here;
    uint32 switched = 0;
    scene.React([&](TestCueActor& actor, Call call) noexcept {
        if (call != Call::Enable && call != Call::Disable) {
            return;
        }

        const SceneComponent& root = scene.RootOf(actor.Handle());
        CHECK((root.WorldLocation() - expected).Length() < CuePlayScene::Tolerance);
        CHECK(root.Parent() == scene.ActorOf(target).RootComponent());
        CHECK(actor.Owner() == target);
        ++switched;
    });
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX") && scene.FrameHeard("rd", 6.0) && switched == 2);
    const ObjectHandle actor = scene.last;
    CHECK(scene.IsResting(actor));
    CHECK((scene.RootOf(actor).WorldLocation() - Here).Length() < CuePlayScene::Tolerance);

    target = scene.SpawnAt(There);
    expected = There;
    scene.Execute(scene.world.Give(target), Heavy);
    CHECK(scene.FrameHeard("eX") && scene.last == actor);
    CHECK(scene.FrameHeard("rd", 6.0) && switched == 4);
}

// 켜진 동안 컴포넌트의 몸이 바뀌어도 끌 때는 연출이 있던 몸을 준다.
TEST(AbilityCueActor_LeavesTheBodyItWasOn) {
    CueActorScene scene;
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    const ObjectHandle other = scene.SpawnAt(There);
    REQUIRE(scene.world.Abilities(scene.component).SetActors(other, other));
    CHECK(scene.FrameHeard(""));
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget == scene.body);
}

TEST(AbilityCueActor_MayEndTheCueItself) {
    CueActorScene scene;
    scene.Begin();
    AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    scene.React([&](TestCueActor&, Call call) noexcept {
        if (call == Call::Started) {
            scene.Remove(scene.component, cue);
            scene.Execute(scene.component, Light);
        }
    });
    // 부른 자리에서 온 신호는 다음 프레임에 낸다. 곧 꺼질 Active는 건네지 않는다.
    CHECK(scene.FrameHeard("weS") && scene.FrameHeard("Rrd"));

    // 만들거나 켜는 동안 끝내면 신호를 받지 않는다.
    scene.FinishAt(Call::Enable);
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("erd"));
    scene.React([](TestCueActor& actor, Call call) noexcept {
        if (call == Call::Enable) {
            CHECK(actor.GetWorld().DestroyActor(actor.Handle()));
        }
    });
    scene.last = {};
    scene.Execute(scene.component, Heavy);
    REQUIRE(scene.world.Frame());
    CHECK(scene.last.IsNull());
}

TEST(AbilityCueActor_CanFinishWhileItIsMade) {
    CueActorScene scene;
    scene.Begin();
    scene.FinishAt(Call::Awake);
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("werd"));
}

// 신호를 받는 함수가 대상이나 자신을 없앤다.
TEST(AbilityCueActor_MayDestroyThings) {
    CueActorScene scene;
    scene.Begin();
    scene.React([&](TestCueActor&, Call call) noexcept {
        if (call == Call::Started) {
            CHECK(scene.world.world->DestroyActor(scene.body));
        }
    });
    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSRrd") && scene.lastTarget.IsNull());
    const ObjectHandle kept = scene.last;

    scene.React([&](TestCueActor& actor, Call call) noexcept {
        if (call == Call::Started) {
            CHECK(scene.world.world->DestroyActor(actor.Handle()));
        }
    });
    scene.body = scene.SpawnAt(There);
    (void)scene.Start(scene.world.Give(scene.body), Heavy);
    REQUIRE(scene.world.Frame());
    // Active는 새 Actor가 받는다.
    CHECK(scene.last != kept && scene.IsInUse(scene.last));
    CHECK(!scene.world.world->GetActorState(kept));
}

// 모아 둔 것을 게임이 없애거나 스크립트가 다시 만들어도 된다.
TEST(AbilityCueActor_SparesMayChange) {
    CueActorScene scene;
    scene.Settings().executedLifeMs = 0.0f;
    AbilityLogs logs;
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weXrd"));
    REQUIRE(scene.world.world->DestroyActor(scene.last));
    REQUIRE(scene.world.Frame());
    scene.length = 0;
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weXrd"));

    const auto remade = scene.world.world->SpawnActor<TestCueActor>();
    REQUIRE(remade);
    CueHandlePair moved{scene.last, remade.Value()};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(&CueHandlePair::Find, &moved));
    REQUIRE(scene.world.world->DestroyActor(moved.from));
    scene.Execute(scene.component, Heavy);
    REQUIRE(scene.world.Frame());
    CHECK(scene.last == remade.Value() && scene.IsResting(scene.last) && logs.Took(0));
}

// 다시 만들어진 컴포넌트가 끈 것은 게임이 끝낸 것이 아니다. 대상 없이 끈다.
TEST(AbilityCueActor_OnlyStopsForARemadeComponent) {
    CueActorScene scene;
    scene.Begin();
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    scene.Remove(scene.component, cue);
    CueHandlePair moved{scene.component, scene.world.Give(scene.SpawnAt(There))};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(&CueHandlePair::Find, &moved));
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget.IsNull());
}

TEST(AbilityCueActor_StopsWithTheWorld) {
    CueActorScene scene;
    scene.Settings().preallocated = 2;
    AbilityLogs logs;
    scene.Begin();
    CHECK(scene.FrameHeard("w") && scene.FrameHeard("w"));
    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("eSA"));
    // 하나는 켜져 있고 하나는 모아 둔 채 끝난다.
    scene.world.End();
    CHECK(logs.Took(0));
}

TEST(AbilityCueActor_WaitsWhilePaused) {
    CueActorScene scene;
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("weX"));
    scene.world.world->SetPaused(true);
    CHECK(scene.FrameHeard("", 20.0));
    scene.world.world->SetPaused(false);
    CHECK(scene.FrameHeard("") && scene.FrameHeard("rd", 6.0));
}

// 몸이 신호를 스스로 다뤄도 이미 켠 것은 끈다.
TEST(AbilityCueActor_EndsEvenWhenTheBodyHandlesIt) {
    using abilities_fixture::TestCueReceiverActor;
    CueActorScene scene;
    scene.Begin();
    const auto spawned = scene.world.world->SpawnActor<TestCueReceiverActor>();
    REQUIRE(spawned);
    scene.body = spawned.Value();
    (void)scene.PlaceAt(scene.body, There);
    scene.component = scene.world.Give(scene.body);
    CueReceiverAnswer answer = CueReceiverAnswer::PassOn;
    TestCueReceiverActor& receiver = scene.world.Get<TestCueReceiverActor>(scene.body);
    scene.Connect(receiver.onReceive, [&](const AbilityCueNotice&) noexcept { return answer; });
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    answer = CueReceiverAnswer::Handled;
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd") && scene.lastTarget == scene.body);
    receiver.onReceive.Reset();
}

// createsOnExecuted를 끄면 Executed는 켜진 Actor만 받는다. 항목은 낸다.
TEST(AbilityCueActor_CanIgnoreLoneExecutions) {
    CueActorScene scene;
    scene.Settings().createsOnExecuted = false;
    (void)scene.Add(scene.cue, List::Executed, 3);
    scene.Begin();
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("") && scene.Took({3}));
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameHeard("weSA"));
    // Instigator()는 마지막에 받은 신호의 것이다.
    AbilityCueParameters parameters;
    parameters.instigator = scene.SpawnAt(There);
    scene.Execute(scene.component, Heavy, parameters);
    CHECK(scene.FrameHeard("X") && scene.Took({3}));
    CHECK(scene.ActorOf(scene.last).Instigator() == parameters.instigator);
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameHeard("Rrd"));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameHeard("") && scene.Took({3}));
}

} // namespace ability_cue_actor_tests_file

} // namespace rocks::test
