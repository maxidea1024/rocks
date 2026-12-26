#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityFailure.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Base/InitializerList.h>

// Sparks로 만든 능력의 시작, 끝, 묻기, 비용의 시험이다(Docs/Design/Abilities 9.1절).
namespace rocks::test {

namespace ability_script_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptAbilityScene;
using ability_test::TestVitalsSet;
using ability_test::VitalKeys;

constexpr StringView StunnedTag = "State.Stunned";
constexpr StringView EventTag = "Event.Hit";
constexpr StringView InputTag = "Input.Dash";
// 기다리던 조각이 남았으면 몇 번이고 깨어날 만큼의 프레임이다.
constexpr int32 SettleFrames = 4;

constexpr StringView Text =
    R"spark(// 받은 것을 한 자리씩 이어 적는다: 1 시작, 2 끝, 3 취소로 끝, 4 받음, 5 뺌, 6 몸이 바뀜, 7 누름, 8 뗌,
// 9 이벤트로 시작
class Recorder : Actor {
    var Trace: int = 0;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
    }
}

// 능력을 준 물건이 Recorder다.
class Steps : Ability {
    // 1이면 시작하자마자 끝낸다. 2이면 취소한다.
    var Leaves: int32 = 0;

    fn Note(step: int) {
        if (let to = SourceObject() as? Recorder) {
            to.Note(step);
        }
    }

    override fn ReceiveActivate() {
        Note(1);
        if (Leaves == 1) {
            End();
            End();
            Cancel();
        }

        if (Leaves == 2) {
            Cancel();
        }
    }

    override fn ReceiveActivateFromEvent(_: AbilityScriptEvent) {
        Note(9);
    }

    override fn ReceiveEnd(cancelled: bool) {
        if (cancelled) {
            Note(3);
        } else {
            Note(2);
        }
    }

    override fn ReceiveGranted() { Note(4); }
    override fn ReceiveRemoved() { Note(5); }
    override fn ReceiveAvatarSet() { Note(6); }
    override fn ReceiveInputPressed() { Note(7); }
    override fn ReceiveInputReleased() { Note(8); }
}

class Silent : Ability {
}

class OnlyByEvent : Ability {
    var Heard: int32 = 0;

    override fn ReceiveActivateFromEvent(eventData: AbilityScriptEvent) {
        if (eventData.EventTag == Tag("Event.Hit") && eventData.Magnitude > 2.0) {
            Heard = Heard + 1;
        }
    }
}

// 0은 거짓, 1은 참, 2는 오류, 3은 실행 오류다.
class Gate : Ability {
    var Answer: int32 = 1;
    var EventAnswer: int32 = 1;
    var Asked: int32 = 0;
    var EventAsked: int32 = 0;

    fn Say(how: int32): Result<bool> {
        if (how == 2) {
            return Error.Failed;
        }

        Assert(how != 3, "the gate is broken");
        if (how == 0) {
            _ = AddFailureReason(Tag("State.Rooted"));
        }

        return how == 1;
    }

    override fn ReceiveCanActivate(): Result<bool> {
        Asked = Asked + 1;
        let said = try Say(Answer);
        return said;
    }

    override fn ReceiveCanActivateFromEvent(_: AbilityScriptEvent): Result<bool> {
        EventAsked = EventAsked + 1;
        let said = try Say(EventAnswer);
        return said;
    }

    override fn ReceiveActivate() {
        // 묻는 동안에만 듣는다.
        if (AddFailureReason(Tag("State.Rooted"))) {
            Asked = 100;
        }
    }
}

class Faulty : Ability {
    var Ended: int32 = 0;

    override fn ReceiveActivate() {
        SetCancelable(false);
        Assert(false, "the ability is broken");
    }

    override fn ReceiveEnd(cancelled: bool) {
        if (cancelled) {
            Ended = Ended + 1;
        }
    }
}

// 기다리는 실행을 여기저기서 시작한다.
class Beater : Ability {
    // 0은 켜 둔다. 1은 시작하자마자 끝낸 뒤 또 시작한다. 2는 두 프레임 뒤에 스스로 끝낸다.
    var Plan: int32 = 0;
    var Beats: int32 = 0;
    var GrantBeats: int32 = 0;
    var Late: int32 = 0;

    async fn Beat() {
        while (true) {
            await NextTick();
            Beats = Beats + 1;
        }
    }

    async fn BeatFromGrant() {
        while (true) {
            await NextTick();
            GrantBeats = GrantBeats + 1;
        }
    }

    async fn Finish() {
        await NextTick();
        await NextTick();
        End();
        // 이 조각은 끝까지 가지만 다시 깨어나지 않는다.
        Late = Late + 1;
        Launch(Beat());
        await NextTick();
        Late = Late + 10;
    }

    override fn ReceiveGranted() {
        Launch(BeatFromGrant());
    }

    override fn ReceiveActivate() {
        Launch(Beat());
        if (Plan == 1) {
            End();
            Launch(Beat());
        }

        if (Plan == 2) {
            Launch(Finish());
        }
    }

    override fn ReceiveEnd(_: bool) {
        Launch(Beat());
    }
}

// 자기를 다시 시작시키는 이벤트를 보낸다.
class Restarter : Ability {
    var Runs: int32 = 0;
    var Ends: int32 = 0;
    var Started: int32 = 0;
    var EndsFirst: bool = false;
    var Forever: bool = false;

    override fn ReceiveActivate() {
        Runs = Runs + 1;
        if (Runs == 3 && !Forever) {
            return;
        }

        if (EndsFirst) {
            End();
        }

        var again = AbilityScriptEvent();
        again.EventTag = Tag("Event.Hit");
        Started = Started + World.System<AbilityWorldSystem>().SendEvent(OwnerActor(), again);
        // 이 함수가 끝난 뒤에 시작한다.
        if (Runs > 2) {
            Started = 100;
        }
    }

    override fn ReceiveEnd(_: bool) {
        Ends = Ends + 1;
    }
}

class Loaded : Ability {
    var Power: int32 = 1;
    var Seen: int32 = 0;

    override fn ReceiveGranted() {
        Seen = Power;
    }

    override fn ReceiveActivate() {
        if (let to = SourceObject() as? Recorder) {
            to.Note(int(Power));
        }

        Power = Power + 1;
    }
}

// 마나를 쓴다. 비용과 대기의 크기는 스크립트가 정한다.
class Priced : Ability {
    var Price: float32 = -20.0;
    var Seconds: float32 = 3.0;
    // 0이 아니면 그 함수가 오류를 돌려준다.
    var CostFails: int32 = 0;
    var CooldownFails: int32 = 0;
    // 0은 거짓, 1은 참, 2는 오류다.
    var Affords: int32 = 1;
    var Paid: int32 = 0;
    var CostAsked: int32 = 0;
    var Committed: int32 = 0;
    var Misused: int32 = 0;
    var Kept: AbilityEffectSpecObject? = null;
    var Endless: int32 = 0;
    var Remaining: int32 = 0;

    override fn ReceivePrepareCost(spec: AbilityEffectSpecObject?): Result<void> {
        CostAsked = CostAsked + 1;
        if (CostFails != 0) {
            return Error.Failed;
        }

        _ = spec?.SetCallerValueByName("Cost", Price);
        Kept = spec;
        return;
    }

    override fn ReceivePrepareCooldown(spec: AbilityEffectSpecObject?): Result<void> {
        if (CooldownFails != 0) {
            return Error.Failed;
        }

        if (let cooldown = spec) {
            _ = cooldown.SetDuration(Seconds);
            // 엔진이 적용할 값이라 붙잡거나 적용하지 못한다.
            cooldown.KeepWith(this);
            if (cooldown.ApplyTo(OwnerActor()) == null) {
                Misused = Misused + 1;
            }
        }

        return;
    }

    override fn ReceiveCanPayExtraCost(): Result<bool> {
        if (Affords == 2) {
            return Error.Failed;
        }

        return Affords == 1;
    }

    override fn ReceivePayExtraCost() {
        Paid = Paid + 1;
    }

    override fn ReceiveActivate() {
        if (Commit()) {
            Committed = Committed + 1;
        }

        if (let spec = Kept) {
            // 돌려준 것이다.
            if (!spec.IsUsable()) {
                Misused = Misused + 10;
            }
        }

        if (let left = CooldownRemaining()) {
            Remaining = int32(Math.RoundToInt(float(left.Remaining)));
            if (left.Endless) {
                Endless = 1;
            }
        }
    }
}

class SplitPrice : Ability {
    var Cost: int32 = 0;
    var Cooldown: int32 = 0;

    override fn ReceivePrepareCost(spec: AbilityEffectSpecObject?): Result<void> {
        _ = spec?.SetCallerValueByName("Cost", -5.0);
        return;
    }

    override fn ReceiveActivate() {
        if (CommitCost()) {
            Cost = 1;
        }
    }

    override fn ReceiveEnd(_: bool) {
        if (CommitCooldown()) {
            Cooldown = 1;
        }
    }
}

// 도는 동안 막기와 취소를 바꾼다.
class Stubborn : Ability {
    var Blocks: bool = true;

    override fn ReceiveActivate() {
        SetCancelable(false);
        SetBlocking(Blocks);
    }

    override fn ReceiveInputPressed() {
        // SetCancelable(false)라 Warning이고 그대로 돈다.
        Cancel();
    }
}

class Looks : Ability {
    var Right: int32 = 0;

    fn Expect(ok: bool) {
        if (ok) {
            Right = Right + 1;
        }
    }

    override fn ReceiveActivate() {
        let abilities = World.System<AbilityWorldSystem>();
        Expect(IsActive());
        Expect(!IsInputHeld());
        Expect(Math.NearlyEqual(float(Level()), 3.0, 0.001));
        Expect(CooldownRemaining() == null);
        Expect(OwnerActor() != null && OwnerActor() == AvatarActor());
        Expect(AbilitySystem() != null && AbilitySystem() == abilities.Find(OwnerActor()));
        Expect(abilities.Find(AbilitySystem()) == AbilitySystem());
        Expect(abilities.Find(null) == null);
        Expect(SourceObject() != null && abilities.Find(SourceObject()) == null);
        Expect(abilities.IsAbilitySet(GrantHandle()));
        Expect(abilities.IsSameAbility(GrantHandle(), GrantHandle()));
        Expect(EndState("Aim") == 0);
        Expect(EndAllStates() == 0);
    }

    override fn ReceiveEnd(_: bool) {
        Expect(!IsActive());
        Expect(OwnerActor() != null);
    }
}

// 자기 함수 안에서 끝나거나 빠진 뒤에도 하던 일을 마저 한다.
class Leaver : Ability {
    var Removes: bool = false;

    // 기다렸다가 뺀다. 능력을 부르던 C++가 없는 때다.
    var Waits: bool = false;

    fn Note(step: int) {
        if (let to = SourceObject() as? Recorder) {
            to.Note(step);
        }
    }

    async fn LeaveLater() {
        await NextTick();
        Leave();
    }

    override fn ReceiveActivate() {
        Note(1);
        if (Waits) {
            Launch(LeaveLater());
        } else {
            Leave();
        }
    }

    fn Leave() {
        // PerExecution이면 끝나는 대로 비므로 적을 곳을 먼저 얻는다.
        let to = SourceObject() as? Recorder ?? return;
        if (Removes) {
            if (AbilitySystem()?.RemoveAbility(GrantHandle()) ?? false) {
                to.Note(6);
            }
        } else {
            End();
        }

        if (!IsActive()) {
            if (OwnerActor() != null) {
                to.Note(7);
            } else {
                to.Note(9);
            }
        }

        End();
        to.Note(8);
    }

    override fn ReceiveEnd(cancelled: bool) {
        if (cancelled) {
            Note(3);
        } else {
            Note(2);
        }
    }

    override fn ReceiveRemoved() { Note(5); }
}

// 다른 스크립트가 능력을 시작시킨다.
class Poker : Actor {
    var Target: Actor? = null;
    var Started: int32 = 0;
    var Deferred: int32 = 0;

    on Start() {
        let abilities = World.System<AbilityWorldSystem>();
        var poke = AbilityScriptEvent();
        poke.EventTag = Tag("Event.Hit");
        Started = abilities.SendEvent(Target, poke);
        let system = abilities.Find(Target) ?? return;
        for (ability in system.GivenAbilities()) {
            if (system.ActivateAbility(ability) == AbilityActivationOutcome.Deferred) {
                Deferred = Deferred + 1;
            }
        }
    }
}

class Spawner : Ability {
    var Kind: Class<Actor>? = null;
    var Made: int32 = 0;

    override fn ReceiveActivate() {
        let actor = SpawnActorOf(Transform(Location: vec3(10.0, 20.0, 30.0)), Kind);
        if (let recorder = actor as? Recorder) {
            recorder.Note(1);
            Made = Made + 1;
        }
    }
}
)spark";

constexpr StringView Names[] = {"Recorder",
                                "Recorder.Trace",
                                "Steps",
                                "Steps.Leaves",
                                "Silent",
                                "OnlyByEvent",
                                "OnlyByEvent.Heard",
                                "Gate",
                                "Gate.Answer",
                                "Gate.EventAnswer",
                                "Gate.Asked",
                                "Gate.EventAsked",
                                "Faulty",
                                "Faulty.Ended",
                                "Beater",
                                "Beater.Plan",
                                "Beater.Beats",
                                "Beater.GrantBeats",
                                "Beater.Late",
                                "Restarter",
                                "Restarter.Runs",
                                "Restarter.Ends",
                                "Restarter.Started",
                                "Restarter.EndsFirst",
                                "Restarter.Forever",
                                "Loaded",
                                "Loaded.Power",
                                "Loaded.Seen",
                                "Priced",
                                "Priced.Price",
                                "Priced.Seconds",
                                "Priced.CostFails",
                                "Priced.CooldownFails",
                                "Priced.Affords",
                                "Priced.Paid",
                                "Priced.CostAsked",
                                "Priced.Committed",
                                "Priced.Misused",
                                "Priced.Kept",
                                "Priced.Endless",
                                "Priced.Remaining",
                                "SplitPrice",
                                "SplitPrice.Cost",
                                "SplitPrice.Cooldown",
                                "Stubborn",
                                "Stubborn.Blocks",
                                "Looks",
                                "Looks.Right",
                                "Leaver",
                                "Leaver.Removes",
                                "Leaver.Waits",
                                "Poker",
                                "Poker.Target",
                                "Poker.Started",
                                "Poker.Deferred",
                                "Spawner",
                                "Spawner.Kind",
                                "Spawner.Made"};

constexpr NamedProgram Program{Text, Names};

struct AbilityFlowScene : ScriptAbilityScene {
    AbilityFlowScene() noexcept : ScriptAbilityScene(Program) {
    }

    // className의 능력을 recorder가 준 것으로 준다.
    AbilityHandle GiveRecorded(ObjectHandle definition) noexcept {
        recorder = SpawnScript("Recorder");
        return Give(definition, 1.0f, {.sourceObject = recorder, .inputTag = world.Tag(InputTag)});
    }

    // 지난 확인 뒤 recorder가 적은 것이 정확히 expected인지다. 본 것은 비운다.
    bool Traced(int64 expected) noexcept {
        const bool matched = IntIs(recorder, "Recorder.Trace", expected);
        FieldValue zero(allocator);
        zero.kind = ValueKind::Int64;
        return test::script_runtime::SetFieldValue(world.world->Objects(), world.world->Access(),
                                                   recorder, program.IdOf("Recorder.Trace"),
                                                   zero) &&
               matched;
    }

    void Frames(int32 count) noexcept {
        for (int32 frame = 0; frame < count; ++frame) {
            (void)world.Frame();
        }
    }

    // 이벤트로 시작하는 정의로 바꾼다.
    void TriggerByEvent(ObjectHandle definition) noexcept {
        AbilityTrigger trigger;
        trigger.kind = AbilityTriggerKind::Event;
        trigger.tag = assets.Tag(EventTag);
        if (!Edit(definition).triggers.TryPushBack(trigger)) {
            platform::Fatal("Test trigger could not be added");
        }
    }

    // 스스로를 다시 시작시키는 능력을 준다.
    AbilityHandle GiveRestarter() noexcept {
        const ObjectHandle definition = ScriptDefinition("Restarter");
        TriggerByEvent(definition);
        Edit(definition).retrigger = true;
        return Give(definition);
    }

    // 시작한 능력의 수다. 오류면 Fatal이다.
    uint32 Send(float magnitude = 3.0f) noexcept {
        AbilityEventData event;
        event.tag = world.Tag(EventTag);
        event.magnitude = magnitude;
        const auto started = Abilities().SendEvent(event);
        if (!started) {
            platform::Fatal("Test event could not be sent");
        }

        return started.Value();
    }

    // 마나를 스크립트가 준 만큼 바꾸고, 시간이 있는 대기를 거는 능력이다.
    AbilityHandle GivePriced(StringView className) noexcept {
        const ObjectHandle made = ScriptDefinition(className);
        const ObjectHandle cost = assets.Effect();
        const ObjectHandle amount = assets.Sub<CallerMagnitude>(cost);
        assets.Get<CallerMagnitude>(amount).name = assets.Text("Cost");
        (void)assets.Modifier(cost, "mana", AttributeOp::Add, amount);
        assets.SetCost(made, cost);
        const ObjectHandle cooldown = assets.Effect();
        assets.SetDuration(cooldown, 1.0f);
        assets.AddTag(assets.AddRule<EffectGrantedTags>(cooldown).tags, StunnedTag);
        assets.SetCooldown(made, cooldown);
        return Give(made);
    }

    float Mana() noexcept {
        return world.Current(component, keys.mana);
    }

    VitalKeys keys;
    ObjectHandle recorder;
};

} // namespace

// 받고, 시작하고, 끝나고, 빠질 때마다 한 번씩 부른다.
TEST(AbilityScript_CallsEveryStep) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveRecorded(scene.ScriptDefinition("Steps"));
    const ObjectHandle object = scene.Abilities().AbilityObject(ability);
    CHECK(scene.Traced(4));
    CHECK(scene.Started(ability) && scene.Traced(1));
    CHECK(scene.Abilities().PressInput(scene.world.Tag(InputTag)).IsOk() && scene.Traced(7));
    CHECK(scene.Abilities().ReleaseInput(scene.world.Tag(InputTag)).IsOk() && scene.Traced(8));
    CHECK(scene.Abilities().CancelAbility(ability).IsOk() && scene.Traced(3));

    // 스스로 끝낸다. 끝난 뒤의 End와 Cancel은 조용하다.
    scene.SetInt(object, "Steps.Leaves", 1);
    CHECK(scene.Started(ability) && scene.Traced(12));
    scene.SetInt(object, "Steps.Leaves", 2);
    CHECK(scene.Started(ability) && scene.Traced(13));

    const ObjectHandle body = scene.world.Spawn();
    REQUIRE(scene.Abilities().SetActors({}, body));
    CHECK(scene.Traced(6));
    scene.SetInt(object, "Steps.Leaves", 0);
    CHECK(scene.Started(ability));
    CHECK(scene.Abilities().RemoveAbility(ability).IsOk() && scene.Traced(135));
    CHECK(scene.world.Frame() && !scene.world.world->Resolve<Object>(object).IsOk());
    CHECK(logs.Took(0));
}

// 컴포넌트가 떠날 때도 끝과 뺌을 듣는다.
TEST(AbilityScript_HearsTheComponentLeave) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveRecorded(scene.ScriptDefinition("Steps"));
    CHECK(scene.Started(ability) && scene.Traced(41));
    scene.LeaveNow();
    CHECK(scene.Traced(35) && logs.Took(0));
}

// 시작마다 객체가 따로인 능력이다. 받음과 뺌은 묻는 데만 쓰는 객체가 듣는다.
TEST(AbilityScript_RunsOnePerExecution) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle definition = scene.ScriptDefinition("Steps");
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.GiveRecorded(definition);
    CHECK(scene.Traced(4));
    CHECK(scene.Started(ability) && scene.Started(ability) && scene.Traced(11));
    CHECK(scene.Abilities().CancelAbility(ability).IsOk() && scene.Traced(33));
    CHECK(scene.Abilities().RemoveAbility(ability).IsOk() && scene.Traced(5));
    CHECK(logs.Took(0));
}

// 받을 함수가 없으면 능력이 켜진 채 남지 않는다.
TEST(AbilityScript_WithoutAFunctionIsCancelled) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle silent = scene.GiveScript("Silent");
    const AbilityHandle byEvent = scene.GiveScript("OnlyByEvent");
    scene.journal.Clear();
    AbilityLogs logs;
    CHECK(scene.Started(silent) && scene.journal.Took("Activated1 Ended1!"));
    CHECK(logs.Took(0, 1, "has no function for it"));
    CHECK(scene.Started(byEvent) && scene.journal.Took("Activated2 Ended2!"));
    CHECK(logs.Took(0, 1, "ReceiveActivateFromEvent"));
}

// 이벤트로 시작하면 이벤트를 받는 함수만 부른다.
TEST(AbilityScript_StartsFromAnEvent) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle both = scene.ScriptDefinition("Steps");
    scene.TriggerByEvent(both);
    (void)scene.GiveRecorded(both);
    const ObjectHandle only = scene.ScriptDefinition("OnlyByEvent");
    scene.TriggerByEvent(only);
    const AbilityHandle heard = scene.Give(only);
    CHECK(scene.Send() == 2 && scene.Traced(49));
    CHECK(scene.IntIs(heard, "OnlyByEvent.Heard", 1));
    CHECK(scene.Abilities().IsAbilityActive(heard) && logs.Took(0));
}

TEST(AbilityScript_AnswersWhetherItCanStart) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle definition = scene.ScriptDefinition("Gate");
    scene.TriggerByEvent(definition);
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle object = scene.Abilities().AbilityObject(ability);
    AbilityLogs logs;

    // 거절한 까닭이 알림에 실린다.
    usize reasons = 0;
    bool rooted = false;
    const auto watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Failed) {
            reasons = event.reasons.Size();
            for (const tags::TagId tag : event.reasons) {
                rooted = rooted || tag == scene.world.Tag("State.Rooted");
            }
        }
    });
    scene.SetInt(object, "Gate.Answer", 0);
    CHECK(scene.Refused(ability, AbilityFailure::Rejected) && reasons == 2 && rooted);
    CHECK(scene.IntIs(ability, "Gate.Asked", 1) && logs.Took(0));

    // 오류는 거절이고 객체마다 한 번 알린다.
    scene.SetInt(object, "Gate.Answer", 2);
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
    CHECK(logs.Took(0, 1, "'ReceiveCanActivate' of ability"));
    CHECK(scene.Refused(ability, AbilityFailure::Rejected) && logs.Took(0));

    // 이벤트로 시작하면 둘을 차례로 묻고, 앞이 거절하면 뒤는 묻지 않는다.
    scene.SetInt(object, "Gate.Answer", 0);
    CHECK(scene.Send() == 0 && scene.IntIs(ability, "Gate.EventAsked", 0));
    scene.SetInt(object, "Gate.Answer", 1);
    scene.SetInt(object, "Gate.EventAnswer", 0);
    CHECK(scene.Send() == 0 && scene.IntIs(ability, "Gate.EventAsked", 1));
    CHECK(logs.Took(0));

    // 시작한 뒤에는 까닭을 더하지 못한다.
    scene.SetInt(object, "Gate.EventAnswer", 1);
    CHECK(scene.Send() == 1 && scene.IntIs(ability, "Gate.EventAsked", 2));
    CHECK(scene.IntIs(ability, "Gate.Asked", 6));
    CHECK(logs.Took(0, 1, "AddFailureReason"));
}

// 묻는 함수가 실행 오류로 멈추면 거절이다.
TEST(AbilityScript_AFaultWhileAskedIsARefusal) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GiveScript("Gate");
    scene.SetInt(scene.Abilities().AbilityObject(ability), "Gate.Answer", 3);
    AbilityLogs logs;
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
    // Assert의 메시지와 멈춘 위치가 따로 남는다.
    CHECK(logs.Took(2, 1, "did not answer"));
}

// 시작하다 멈춘 능력은 취소를 막아 두었어도 끝난다.
TEST(AbilityScript_AFaultWhileStartingCancels) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GiveScript("Faulty");
    scene.journal.Clear();
    AbilityLogs logs;
    CHECK(scene.Started(ability) && scene.journal.Took("Activated1 Ended1!"));
    CHECK(scene.IntIs(ability, "Faulty.Ended", 1));
    CHECK(logs.Took(2, 1, "it is cancelled"));
}

// 능력이 끝나면 그 객체를 기다리던 것이 모두 멈춘다.
TEST(AbilityScript_EndStopsWhatItWaitsFor) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveScript("Beater");
    const ObjectHandle object = scene.Abilities().AbilityObject(ability);
    REQUIRE(scene.Started(ability));
    scene.Frames(3);
    CHECK(scene.IntIs(ability, "Beater.Beats", 3) && scene.IntIs(ability, "Beater.GrantBeats", 3));

    // ReceiveEnd가 시작한 것과 ReceiveGranted가 시작한 것도 멈춘다.
    REQUIRE(scene.Abilities().CancelAbility(ability));
    scene.Frames(SettleFrames);
    CHECK(scene.IntIs(ability, "Beater.Beats", 3) && scene.IntIs(ability, "Beater.GrantBeats", 3));

    // 끝낸 스크립트가 그 뒤에 시작한 것도 멈춘다.
    scene.SetInt(object, "Beater.Plan", 1);
    CHECK(scene.Started(ability));
    scene.Frames(SettleFrames);
    CHECK(scene.IntIs(ability, "Beater.Beats", 3));

    // 기다리던 조각이 스스로 끝낸다.
    scene.SetInt(object, "Beater.Plan", 2);
    CHECK(scene.Started(ability));
    scene.Frames(2 + SettleFrames);
    CHECK(!scene.Abilities().IsAbilityActive(ability) && scene.IntIs(ability, "Beater.Late", 1));
    CHECK(logs.Took(0));

    // 다시 시작하면 새로 기다린다.
    scene.SetInt(object, "Beater.Plan", 0);
    scene.SetInt(object, "Beater.Beats", 0);
    CHECK(scene.Started(ability));
    scene.Frames(2);
    CHECK(scene.IntIs(ability, "Beater.Beats", 2));
}

// 자기 함수 안에서 시킨 시작은 그 스크립트가 돌아온 뒤에 한다.
TEST(AbilityScript_RestartsAfterTheScriptReturns) {
    for (const bool endsFirst : {false, true}) {
        AbilityFlowScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        const AbilityHandle ability = scene.GiveRestarter();
        scene.SetBool(scene.Abilities().AbilityObject(ability), "Restarter.EndsFirst", endsFirst);
        scene.journal.Clear();
        CHECK(scene.Started(ability));
        CHECK(scene.IntIs(ability, "Restarter.Runs", 3) &&
              scene.IntIs(ability, "Restarter.Ends", 2));
        // 미룬 시작은 시작한 수에 들지 않는다.
        CHECK(scene.IntIs(ability, "Restarter.Started", 0));
        CHECK(scene.journal.Took("Activated1 Ended1 Activated1 Ended1 Activated1"));
        CHECK(scene.Abilities().IsAbilityActive(ability) && logs.Took(0));
    }
}

// 다른 객체의 스크립트가 다시 시킨 시작도 그 스크립트가 돌아온 뒤에 한 번 한다.
TEST(AbilityScript_RestartsLaterForOthers) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle definition = scene.ScriptDefinition("Steps");
    scene.TriggerByEvent(definition);
    scene.Edit(definition).retrigger = true;
    const AbilityHandle ability = scene.GiveRecorded(definition);
    REQUIRE(scene.Started(ability) && scene.Traced(41));
    const ObjectHandle poker = scene.SpawnScript("Poker");
    scene.SetObject(poker, "Poker.Target", scene.Abilities().GetOwner());
    REQUIRE(scene.world.Frame());
    CHECK(scene.Traced(29) && scene.IntIs(poker, "Poker.Started", 0));
    CHECK(scene.IntIs(poker, "Poker.Deferred", 1));
    CHECK(scene.Abilities().IsAbilityActive(ability) && logs.Took(0));
}

// 끝나거나 빠져도 부르던 함수는 마저 돈다.
TEST(AbilityScript_MayLeaveInsideItsOwnFunction) {
    struct Case {
        AbilityInstancing instancing = AbilityInstancing::PerActor;
        bool removes = false;
        bool waits = false;
        int64 expected = 0;
    };

    // C++가 능력을 부르는 동안의 빼기는 그것이 돌아온 뒤다. 그 밖에서는 바로 취소하고 뺀다.
    constexpr Case Cases[] = {{AbilityInstancing::PerActor, false, false, 1278},
                              {AbilityInstancing::PerActor, false, true, 1278},
                              {AbilityInstancing::PerActor, true, false, 16285},
                              {AbilityInstancing::PerActor, true, true, 135698},
                              {AbilityInstancing::PerExecution, false, false, 1298},
                              {AbilityInstancing::PerExecution, true, false, 16285},
                              {AbilityInstancing::PerExecution, true, true, 135698}};
    for (const Case& now : Cases) {
        AbilityFlowScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        const ObjectHandle definition = scene.ScriptDefinition("Leaver");
        scene.Edit(definition).instancing = now.instancing;
        for (const StringView name : {StringView("Removes"), StringView("Waits")}) {
            auto& parameters =
                scene.assets.AddParameter(definition, name, PropertyBagPropertyType::Bool);
            REQUIRE(parameters.SetBool(name, name == "Removes" ? now.removes : now.waits));
        }

        const AbilityHandle ability = scene.GiveRecorded(definition);
        CHECK(scene.Started(ability));
        scene.Frames(2);
        CHECK(scene.Traced(now.expected));
        CHECK(scene.Abilities().HasAbility(ability) != now.removes && logs.Took(0));
    }
}

// 끝없이 자기를 다시 시작시키면 능력의 이름을 말하고 멈춘다. 스스로를 끝내고 시작시키면 스크립트가
// 돌아올 때마다 한 번씩이고, 도는 채로 시작시키면 한 번 돌아온 뒤에 잇달아 한다.
TEST(AbilityScript_StopsRestartingForever) {
    // AbilityList의 MaxScriptRestarts와 MaxChanges다.
    constexpr int64 ReturnLimit = 256;
    constexpr int64 ChangeLimit = 1024;
    for (const bool endsFirst : {false, true}) {
        AbilityFlowScene scene;
        REQUIRE(scene.ready);
        const AbilityHandle ability = scene.GiveRestarter();
        const ObjectHandle object = scene.Abilities().AbilityObject(ability);
        scene.SetBool(object, "Restarter.EndsFirst", endsFirst);
        scene.SetBool(object, "Restarter.Forever", true);
        AbilityLogs logs;
        const int64 runs = (endsFirst ? ReturnLimit : ChangeLimit) + 1;
        CHECK(scene.Started(ability) && scene.IntIs(ability, "Restarter.Runs", runs));
        // 잇달아 하는 것은 한도를 알리고 거절한 시작도 알린다.
        CHECK(endsFirst ? logs.Took(1, 0, "restarts itself") : logs.Took(2, 0, "CapacityExceeded"));
        CHECK(scene.Abilities().IsAbilityActive(ability) != endsFirst);

        // 다음 프레임에 스스로 이어지지 않고, 게임이 시키면 다시 한다.
        scene.Frames(2);
        CHECK(scene.IntIs(ability, "Restarter.Runs", runs) && logs.Took(0));
        scene.SetBool(object, "Restarter.Forever", false);
        scene.SetInt(object, "Restarter.Runs", 0);
        CHECK(scene.Started(ability) && scene.IntIs(ability, "Restarter.Runs", 3));
        CHECK(logs.Took(0));
    }
}

// 정의에 적은 값이 첫 함수보다 먼저 들어온다.
TEST(AbilityScript_TakesParameters) {
    for (const AbilityInstancing instancing :
         {AbilityInstancing::PerActor, AbilityInstancing::PerExecution}) {
        AbilityFlowScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        const ObjectHandle definition = scene.ScriptDefinition("Loaded");
        scene.Edit(definition).instancing = instancing;
        REQUIRE(scene.assets.AddParameter(definition, "Power", PropertyBagPropertyType::Int32)
                    .SetInt64("Power", 5));
        const AbilityHandle ability = scene.GiveRecorded(definition);
        CHECK(scene.IntIs(ability, "Loaded.Seen", 5));
        CHECK(scene.Started(ability) && scene.Abilities().CancelAbility(ability).IsOk());
        CHECK(scene.Started(ability));
        // PerActor는 필드가 남고, PerExecution은 처음부터다.
        CHECK(scene.Traced(instancing == AbilityInstancing::PerActor ? 56 : 55));
        CHECK(logs.Took(0));
    }
}

// 비용과 대기의 값을 스크립트가 채운다.
TEST(AbilityScript_PreparesItsPrice) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GivePriced("Priced");
    AbilityLogs logs;
    CHECK(scene.Started(ability) && scene.Mana() == 30.0f);
    CHECK(scene.IntIs(ability, "Priced.Committed", 1) && scene.IntIs(ability, "Priced.Paid", 1));
    // 시작할 때와 낼 때 한 번씩이다.
    CHECK(scene.IntIs(ability, "Priced.CostAsked", 2));
    CHECK(scene.IntIs(ability, "Priced.Remaining", 3) && scene.IntIs(ability, "Priced.Endless", 0));
    CHECK(scene.IntIs(ability, "Priced.Misused", 11));
    CHECK(logs.Took(0, 2, "AbilityScriptObject.ApplyTo"));

    REQUIRE(scene.Abilities().CancelAbility(ability));
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
    (void)scene.world.Frame(3.5);
    CHECK(scene.Started(ability) && scene.Mana() == 10.0f);
    REQUIRE(scene.Abilities().CancelAbility(ability));
    (void)scene.world.Frame(3.5);
    // 마나가 모자란다.
    CHECK(logs.Took(0, 2) && scene.Refused(ability, AbilityFailure::Cost) && logs.Took(0));
}

// 스크립트가 셈하지 못한 비용은 낼 수 없는 비용이다.
TEST(AbilityScript_PriceErrorsStopIt) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GivePriced("Priced");
    const ObjectHandle object = scene.Abilities().AbilityObject(ability);
    AbilityLogs logs;
    scene.SetInt(object, "Priced.Affords", 0);
    CHECK(scene.Refused(ability, AbilityFailure::Cost) && logs.Took(0));
    scene.SetInt(object, "Priced.Affords", 2);
    CHECK(scene.Refused(ability, AbilityFailure::Cost));
    CHECK(logs.Took(0, 1, "'ReceiveCanPayExtraCost' of ability"));
    CHECK(scene.Mana() == 50.0f && scene.IntIs(ability, "Priced.Paid", 0));

    scene.SetInt(object, "Priced.Affords", 1);
    scene.SetInt(object, "Priced.CostFails", 1);
    const auto failed = scene.Abilities().TryActivate(ability);
    CHECK(!failed.IsOk());
    scene.SetInt(object, "Priced.CostFails", 0);

    // 대기를 셈하지 못하면 비용도 내지 않는다.
    scene.SetInt(object, "Priced.CooldownFails", 1);
    CHECK(scene.Started(ability) && scene.IntIs(ability, "Priced.Committed", 0));
    CHECK(scene.Mana() == 50.0f && scene.IntIs(ability, "Priced.Paid", 0));
}

// 비용과 대기를 따로 낸다. 대기는 끝날 때 건다.
TEST(AbilityScript_PaysInParts) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GivePriced("SplitPrice");
    CHECK(scene.Started(ability) && scene.Mana() == 45.0f);
    CHECK(scene.IntIs(ability, "SplitPrice.Cost", 1) &&
          scene.IntIs(ability, "SplitPrice.Cooldown", 0));
    CHECK(scene.Abilities().CancelAbility(ability).IsOk());
    CHECK(scene.IntIs(ability, "SplitPrice.Cooldown", 1));
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown) && logs.Took(0));
}

TEST(AbilityScript_ChangesHowItStops) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle definition = scene.ScriptDefinition("Stubborn");
    scene.assets.AddTag(scene.Edit(definition).blockAbilities, "Ability.Attack");
    const AbilityHandle ability =
        scene.Give(definition, 1.0f, {.inputTag = scene.world.Tag(InputTag)});
    const ObjectHandle attack = scene.Definition();
    scene.assets.AddTag(scene.Edit(attack).abilityTags, "Ability.Attack.Heavy");
    const AbilityHandle blocked = scene.Give(attack);
    AbilityLogs logs;
    CHECK(scene.Started(ability) && scene.Refused(blocked, AbilityFailure::TagsBlocked));
    // 밖에서도 스스로도 취소하지 못한다.
    CHECK(scene.Abilities().CancelAbility(ability).Value() == 0 && logs.Took(0));
    CHECK(scene.Abilities().PressInput(scene.world.Tag(InputTag)).IsOk());
    CHECK(scene.Abilities().IsAbilityActive(ability) && logs.Took(0, 1, "Ability.Cancel"));

    const ObjectHandle open = scene.ScriptDefinition("Stubborn");
    scene.assets.AddTag(scene.Edit(open).blockAbilities, "Ability.Dash");
    const AbilityHandle lets = scene.Give(open);
    FieldValue no(scene.allocator);
    no.kind = ValueKind::Bool;
    REQUIRE(test::script_runtime::SetFieldValue(
        scene.world.world->Objects(), scene.world.world->Access(),
        scene.Abilities().AbilityObject(lets), Program.IdOf("Stubborn.Blocks"), no));
    const ObjectHandle dash = scene.Definition();
    scene.assets.AddTag(scene.Edit(dash).abilityTags, "Ability.Dash");
    const AbilityHandle allowed = scene.Give(dash);
    CHECK(scene.Started(lets) && scene.Started(allowed) && logs.Took(0));
}

TEST(AbilityScript_LooksAround) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.recorder = scene.SpawnScript("Recorder");
    const AbilityHandle ability =
        scene.Give(scene.ScriptDefinition("Looks"), 3.0f, {.sourceObject = scene.recorder});
    CHECK(scene.Started(ability) && scene.IntIs(ability, "Looks.Right", 13));
    CHECK(scene.Abilities().CancelAbility(ability).IsOk());
    CHECK(scene.IntIs(ability, "Looks.Right", 15) && logs.Took(0));
}

TEST(AbilityScript_SpawnsActors) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveScript("Spawner");
    const ObjectHandle object = scene.Abilities().AbilityObject(ability);
    scene.SetClass(object, "Spawner.Kind", Program.ClassId("Recorder"));
    CHECK(scene.Started(ability) && scene.IntIs(ability, "Spawner.Made", 1) && logs.Took(0));

    REQUIRE(scene.Abilities().CancelAbility(ability));
    scene.SetClass(object, "Spawner.Kind", TypeId{});
    CHECK(scene.Started(ability) && scene.IntIs(ability, "Spawner.Made", 1));
    CHECK(logs.Took(0, 1, "Ability.SpawnActor"));
}

// 필드를 더한 프로그램으로 바꾼 뒤에도 정의의 값이 제자리에 들어간다.
TEST(AbilityScript_KeepsParametersAfterAReload) {
    static constexpr StringView Before =
        R"spark(class Recorder : Actor {
    var Trace: int = 0;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
    }
}

class Loaded : Ability {
    var Power: int32 = 1;

    override fn ReceiveActivate() {
        if (let to = SourceObject() as? Recorder) {
            to.Note(int(Power));
        }
    }
}
)spark";
    static constexpr StringView After =
        R"spark(class Recorder : Actor {
    var Trace: int = 0;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
    }
}

class Loaded : Ability {
    var First: string = "new";
    var Extra: int32 = 3;
    var Power: int32 = 1;

    override fn ReceiveActivate() {
        if (let to = SourceObject() as? Recorder) {
            to.Note(int(Power));
            to.Note(int(Extra));
        }
    }
}
)spark";
    static constexpr StringView BeforeNames[] = {"Recorder", "Recorder.Trace", "Loaded",
                                                 "Loaded.Power"};
    static constexpr StringView AfterNames[] = {"Recorder",     "Recorder.Trace", "Loaded",
                                                "Loaded.Power", "Loaded.First",   "Loaded.Extra"};
    for (const AbilityInstancing instancing :
         {AbilityInstancing::PerActor, AbilityInstancing::PerExecution}) {
        ScriptAbilityScene scene(NamedProgram{Before, BeforeNames});
        REQUIRE(scene.ready);
        const ObjectHandle definition = scene.ScriptDefinition("Loaded");
        scene.Edit(definition).instancing = instancing;
        REQUIRE(scene.assets.AddParameter(definition, "Power", PropertyBagPropertyType::Int32)
                    .SetInt64("Power", 5));
        const ObjectHandle recorder = scene.SpawnScript("Recorder");
        const AbilityHandle ability = scene.Give(definition, 1.0f, {.sourceObject = recorder});
        CHECK(scene.Started(ability) && scene.IntIs(recorder, "Recorder.Trace", 5));
        REQUIRE(scene.Reload(NamedProgram{After, AfterNames}) && scene.world.Frame());
        // 도는 능력은 그대로 돈다.
        CHECK(scene.Abilities().IsAbilityActive(ability));
        CHECK(scene.Abilities().CancelAbility(ability).IsOk());
        CHECK(scene.Started(ability) && scene.IntIs(recorder, "Recorder.Trace", 553));
    }
}

// 메모리가 모자라면 시작하지 않거나 끝난다. 반쯤 시작한 채로 남지 않는다.
TEST(AbilityScript_SurvivesOutOfMemory) {
    AbilityFlowScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle definition = scene.ScriptDefinition("Steps");
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.GiveRecorded(definition);
    CHECK(scene.Traced(4));
    uint32 failures = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto started = scene.Abilities().TryActivate(ability);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        failures += started.IsOk() ? 0u : 1u;
        CHECK(!finished || started.IsOk());
        // 시작했어도 스크립트가 메모리를 얻지 못했으면 이미 취소되었다.
        CHECK(started.IsOk() || !scene.Abilities().IsAbilityActive(ability));
        REQUIRE(scene.Abilities().CancelAbility(ability));
        CHECK(!scene.Abilities().IsAbilityActive(ability) && scene.world.Frame());
    }

    CHECK(failures > 0);
}

} // namespace ability_script_tests_file

} // namespace rocks::test
