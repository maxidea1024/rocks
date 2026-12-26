#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/Script/AbilityScriptObject.generated.h>
#include <Abilities/Script/AbilityScriptObject.h>
#include <Abilities/SendAbilityEvent.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/HitResult.h>

// 능력이 Sparks에 객체와 struct로 주는 값의 시험이다(Docs/Design/Abilities 9.2절, 9.3절).
namespace rocks::test {

namespace ability_script_value_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptAbilityScene;
using ability_test::TestVitalsSet;
using ability_test::VitalKeys;

constexpr StringView EventTag = "Event.Hit";
constexpr float BurnSeconds = 5.0f;
constexpr float TimeTolerance = 0.05f;

constexpr StringView Text =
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

    fn Near(value: float32?, expected: float): bool {
        return Math.NearlyEqual(float(value ?? -1000.0), expected, 0.001);
    }
}

class SpecValues : Checker {
    override fn ReceiveActivate() {
        let spec = MakeEffectSpec("Hurt") ?? return;
        Expect(spec.IsUsable() && Near(spec.Level(), 3.0));
        Expect(spec.SetLevel(2.0) && Near(spec.Level(), 2.0));
        Expect(spec.CallerValue(Tag("Team")) == null && spec.CallerValueByName("Damage") == null);
        Expect(spec.CallerValueByName("NobodyWroteThisName") == null);
        Expect(spec.SetCallerValue(Tag("Team"), 6.0) && Near(spec.CallerValue(Tag("Team")), 6.0));
        Expect(spec.SetCallerValueByName("Damage", -7.0) && Near(spec.CallerValueByName("Damage"), -7.0));
        // 즉시 효과다.
        Expect(!spec.SetDuration(3.0));
        Expect(spec.StackCount() == 1 && !spec.SetStackCount(0) && !spec.SetStackCount(-2));
        Expect(spec.SetStackCount(2) && spec.StackCount() == 2);
        Expect(!spec.SetCallerValue(null, 1.0));

        // 사본은 따로 고친다.
        let copy = spec.Copy() ?? return;
        Expect(Near(copy.Level(), 2.0) && Near(copy.CallerValueByName("Damage"), -7.0));
        Expect(copy.SetLevel(5.0) && Near(spec.Level(), 2.0) && Near(copy.Level(), 5.0));
        Expect(MakeEffectSpec("Nowhere") == null);
        Expect(MakeEffectSpec("") == null);
    }
}

class SpecContext : Checker {
    var Victim: Actor? = null;

    override fn ReceiveActivate() {
        let spec = MakeEffectSpec("Hurt") ?? return;
        Expect(spec.Instigator() == OwnerActor() && spec.Causer() == AvatarActor());
        Expect(spec.SetCauser(Victim) && spec.Causer() == Victim && spec.Instigator() == OwnerActor());
        Expect(spec.SourceObject() == null);
        Expect(spec.SetSourceObject(Victim) && spec.SourceObject() == Victim);
        Expect(spec.Hit() == null && spec.Origin() == null);
        Expect(spec.SetOrigin(vec3(1.0, 2.0, 3.0)));
        Expect(Math.NearlyEqual(spec.Origin() ?? vec3(0.0, 0.0, 0.0), vec3(1.0, 2.0, 3.0), 0.001));
        _ = spec.SetCallerValueByName("Damage", -10.0);
        _ = spec.ApplyTo(Victim);
        let burn = MakeEffectSpec("Burn") ?? return;
        Expect(burn.SetCauser(Victim) && burn.SetSourceObject(Victim) && burn.SetOrigin(vec3(1.0, 2.0, 3.0)));
        Expect(burn.ApplyTo(Victim) != null);
        // 자신을 붙잡지는 못한다.
        spec.KeepWith(spec);
    }
}

class Applies : Checker {
    var Victim: Actor? = null;
    var Bare: Actor? = null;

    override fn ReceiveActivate() {
        let abilities = World.System<AbilityWorldSystem>();
        let hurt = MakeEffectSpec("Hurt") ?? return;
        _ = hurt.SetCallerValueByName("Damage", -10.0);
        // 같은 값을 여러 번 쓴다. 컴포넌트도 받는다.
        for (level in [1.0, 2.0]) {
            _ = hurt.SetLevel(float32(level));
            if (let applied = hurt.ApplyTo(Victim)) {
                Expect(applied.Outcome == AbilityEffectOutcome.Executed && applied.Refusal == AbilityEffectRefusal.None);
                Expect(!abilities.IsEffectSet(applied.Effect));
            }
        }

        Expect(hurt.ApplyTo(abilities.Find(Victim)) != null);
        // 능력 체계가 없는 대상은 조용하다.
        Expect(hurt.ApplyTo(Bare) == null && hurt.ApplyTo(null) == null);
        Expect(ApplyEffectTo(Bare, "Hurt") == null && ApplyEffectTo(null, "Hurt") == null);

        let burn = MakeEffectSpec("Burn") ?? return;
        Expect(burn.SetDuration(9.0) && burn.AddGrantedTag(Tag("Team")) && burn.AddAssetTag(Tag("Ability.Dash")));
        Expect(!burn.AddGrantedTag(null) && !burn.AddAssetTag(null));
        if (let first = burn.ApplyTo(Victim)) {
            Expect(first.Outcome == AbilityEffectOutcome.Attached && abilities.IsEffectSet(first.Effect));
            Expect(first.AddedStacks == 1 && first.SkippedModifiers == 0 && first.FailedModifiers == 0);
            if (let second = ApplyEffect("Burn")) {
                Expect(!abilities.IsSameEffect(first.Effect, second.Effect));
                Expect(abilities.IsSameEffect(second.Effect, second.Effect));
            }
        }

        Expect(ApplyEffectTo(Victim, "Burn") != null);
        Expect(ApplyEffect("Nowhere") == null);
        Expect(ApplyEffectTo(Victim, "Nowhere") == null);
    }
}

class Aims : Checker {
    var Victim: Actor? = null;
    var Bare: Actor? = null;

    override fn ReceiveActivate() {
        let targets = MakeTargets() ?? return;
        Expect(targets.IsUsable() && targets.Count() == 0 && targets.AllActors().AliveCount() == 0);
        Expect(targets.AddActor(Victim) && targets.AddActor(Victim) && targets.AddActor(OwnerActor()) && targets.AddActor(Bare));
        Expect(targets.AddLocation(vec3(1.0, 0.0, 0.0), vec3(0.0, 5.0, 0.0)));
        Expect(targets.Count() == 5 && targets.AllActors().AliveCount() == 3);
        Expect(targets.ActorsAt(0).AliveCount() == 1 && targets.ActorsAt(0)[0] == Victim && targets.ActorsAt(3)[0] == Bare);
        Expect(targets.ActorsAt(4).AliveCount() == 0 && targets.ActorsAt(5).AliveCount() == 0 && targets.ActorsAt(-1).AliveCount() == 0);
        Expect(targets.HasActor(Victim) && targets.HasActor(Bare) && !targets.HasActor(null));
        Expect(Math.NearlyEqual(targets.LocationAt(4) ?? vec3(0.0, 0.0, 0.0), vec3(0.0, 5.0, 0.0), 0.001));
        Expect(Math.NearlyEqual(targets.OriginAt(4) ?? vec3(0.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), 0.001));
        Expect(targets.LocationAt(0) == null && targets.OriginAt(0) == null && targets.HitAt(0) == null && targets.HitAt(9) == null);
        Expect(!targets.AddActor(null) && !targets.Append(null));

        // 거른 것은 새 목록이다.
        var filter = AbilityTargetFilter();
        filter.Self = AbilityTargetSelf.ExceptSelf;
        filter.Unique = true;
        let others = FilterTargets(targets, filter) ?? return;
        Expect(others.AllActors().AliveCount() == 2 && !others.HasActor(OwnerActor()) && targets.AllActors().AliveCount() == 3);
        filter = AbilityTargetFilter();
        filter.Self = AbilityTargetSelf.OnlySelf;
        let me = FilterTargets(targets, filter) ?? return;
        Expect(me.AllActors().AliveCount() == 1 && me.HasActor(OwnerActor()));
        Expect(FilterTargets(null, filter) == null);

        // 자신도 붙일 수 있다.
        Expect(targets.Append(targets) && targets.Count() == 10 && targets.AllActors().AliveCount() == 3);

        // 능력 체계가 있는 것만 센다.
        let hurt = MakeEffectSpec("Hurt") ?? return;
        _ = hurt.SetCallerValueByName("Damage", -1.0);
        Expect(hurt.ApplyToTargets(others) == 1 && hurt.ApplyToTargets(me) == 1);
        Expect(ApplyEffectToTargets(others, "Burn") == 1);
        Expect(hurt.ApplyToTargets(null) == 0 && ApplyEffectToTargets(null, "Hurt") == 0 && ApplyEffectToTargets(others, "Nowhere") == 0);
    }
}

// 이벤트로 받은 것을 읽고, 받은 자리를 다시 쓴다.
class Hears : Checker {
    var Victim: Actor? = null;

    override fn ReceiveActivateFromEvent(eventData: AbilityScriptEvent) {
        Expect(eventData.EventTag == Tag("Event.Hit.Critical") && Near(eventData.Magnitude, 4.5));
        Expect(eventData.Instigator == Victim && eventData.Target == OwnerActor());
        Expect(eventData.OptionalObject == Victim && eventData.OptionalObject2 == null);
        // 에셋이 준 능력이다. 스크립트는 World의 객체만 받는다.
        Expect(SourceObject() == null);
        Expect(eventData.InstigatorTags.Has(Tag("State.Rooted")) && !eventData.InstigatorTags.Has(Tag("Team")));
        Expect(!eventData.TargetTags.Has(Tag("State.Rooted")));
        let targets = eventData.Targets ?? return;
        Expect(targets.Count() == 2 && targets.ActorsAt(0).AliveCount() == 1 && targets.HasActor(Victim));
        let struck = targets.HitAt(0) ?? return;
        Expect(struck.HitActor == Victim && Near(float32(struck.Hit.Distance), 12.0));
        Expect(Math.NearlyEqual(targets.LocationAt(0) ?? vec3(0.0, 0.0, 0.0), vec3(7.0, 8.0, 9.0), 0.001));
        Expect(Math.NearlyEqual(targets.OriginAt(0) ?? vec3(0.0, 0.0, 0.0), vec3(1.0, 1.0, 1.0), 0.001));

        // 맞은 자리는 스크립트를 지나도 맞은 Actor를 안다.
        let mine = MakeTargets() ?? return;
        Expect(mine.AddHit(struck) && mine.HasActor(Victim) && mine.HitAt(0) != null);
        let spec = MakeEffectSpec("Hurt") ?? return;
        Expect(spec.SetHit(struck));
        let kept = spec.Hit() ?? return;
        Expect(kept.HitActor == Victim);
    }
}

class Sends : Checker {
    var Victim: Actor? = null;
    var Bare: Actor? = null;

    override fn ReceiveActivate() {
        let abilities = World.System<AbilityWorldSystem>();
        var eventData = AbilityScriptEvent();
        eventData.EventTag = Tag("Event.Hit");
        eventData.Magnitude = 2.5;
        eventData.Instigator = OwnerActor();
        eventData.Target = Victim;
        eventData.OptionalObject = Bare;
        eventData.InstigatorTags.Add(Tag("Team"));
        let targets = MakeTargets();
        _ = targets?.AddActor(Bare);
        eventData.Targets = targets;
        // 듣고 시작하는 능력은 없다.
        Expect(abilities.SendEvent(Victim, eventData) == 0);
        Expect(abilities.SendEvent(Bare, eventData) == 0 && abilities.SendEvent(null, eventData) == 0);
        eventData.EventTag = null;
        Expect(abilities.SendEvent(Victim, eventData) == 0);
    }
}

// 만든 것을 필드에 적어 둔다. 참조는 객체를 붙잡지 않는다.
class Holds : Ability {
    var Keeper: Actor? = null;
    var Another: Actor? = null;
    var Spec: AbilityEffectSpecObject? = null;
    var Loose: AbilityTargets? = null;
    var Kept: AbilityTargets? = null;
    var Refused: int32 = 0;

    override fn ReceiveActivate() {
        // 지난 시작의 것은 비었다.
        if (let old = Spec) {
            if (!old.SetLevel(4.0)) {
                Refused = Refused + 1;
            }
        }

        Spec = MakeEffectSpec("Hurt");
        Loose = World.System<AbilityWorldSystem>().MakeTargets();
        Kept = MakeTargets();
        // 같은 주인에게 여러 번 맡겨도 한 번이다.
        Kept?.KeepWith(Keeper);
        Kept?.KeepWith(Keeper);
        if (Another != null) {
            Kept?.KeepWith(Another);
        }
    }
}
)spark";

constexpr StringView Names[] = {"Checker",      "Checker.Checks", "Checker.Failed",
                                "SpecValues",   "SpecContext",    "SpecContext.Victim",
                                "Applies",      "Applies.Victim", "Applies.Bare",
                                "Aims",         "Aims.Victim",    "Aims.Bare",
                                "Hears",        "Hears.Victim",   "Sends",
                                "Sends.Victim", "Sends.Bare",     "Holds",
                                "Holds.Keeper", "Holds.Spec",     "Holds.Loose",
                                "Holds.Kept",   "Holds.Refused",  "Holds.Another"};

constexpr NamedProgram Program{Text, Names};

struct AbilityValueScene : ScriptAbilityScene {
    AbilityValueScene() noexcept
        : ScriptAbilityScene(Program), victimAbilities(world.MakeWith<TestVitalsSet>()),
          victim(world.Abilities(victimAbilities).GetOwner()), bare(world.Spawn()) {
        (void)world.Frame();
        hurt = assets.Effect();
        const ObjectHandle amount = assets.Sub<CallerMagnitude>(hurt);
        assets.Get<CallerMagnitude>(amount).name = assets.Text("Damage");
        (void)assets.Modifier(hurt, "health", AttributeOp::Add, amount);
        burn = assets.Effect();
        assets.SetDuration(burn, BurnSeconds);
        assets.AddTag(assets.AddRule<EffectGrantedTags>(burn).tags, "State.Rooted");
    }

    // Hurt와 Burn을 쓰는 레벨 3의 능력이다. World 밖의 객체인 에셋이 주었다.
    AbilityHandle GiveUser(StringView className) noexcept {
        const ObjectHandle made = ScriptDefinition(className);
        AbilityTrigger trigger;
        trigger.kind = AbilityTriggerKind::Event;
        trigger.tag = assets.Tag("Event.Hit.Critical");
        assets.AddEffect(made, "Hurt", hurt);
        assets.AddEffect(made, "Burn", burn);
        if (!Edit(made).triggers.TryPushBack(trigger)) {
            platform::Fatal("Test trigger could not be added");
        }

        return Give(made, 3.0f, {.sourceObject = hurt});
    }

    ObjectHandle ObjectOf(const AbilityHandle& ability) noexcept {
        return Abilities().AbilityObject(ability);
    }

    float Health(ObjectHandle system) noexcept {
        return world.Current(system, keys.health);
    }

    // object의 참조 필드 name이 가리키는 값 객체가 아직 값을 갖고 있는지다.
    bool IsUsable(ObjectHandle object, StringView name) noexcept {
        FieldValue value(allocator);
        const PathStep step{program.IdOf(name)};
        if (!PathRead(world.world->Objects(), world.world->Access(), object,
                      PropertyPath{Span<const PathStep>(&step, 1)}, value)) {
            platform::Fatal("Test script field could not be read");
        }

        bool usable = false;
        (void)world.world->With<AbilityScriptObject>(
            value.reference,
            [&](AbilityScriptObject& found) noexcept { usable = found.IsUsable(); });
        return usable;
    }

    VitalKeys keys;
    ObjectHandle victimAbilities;
    ObjectHandle victim;
    // 능력 체계가 없는 Actor다.
    ObjectHandle bare;
    ObjectHandle hurt;
    ObjectHandle burn;
};

} // namespace

TEST(AbilityScriptValue_SpecHoldsItsNumbers) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    CHECK(scene.Passes(scene.GiveUser("SpecValues"), 14));
    CHECK(logs.Took(0, 6, "Ability.MakeEffectSpec"));
}

// 문맥은 적용한 효과까지 간다.
TEST(AbilityScriptValue_SpecKnowsWhereItCameFrom) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("SpecContext");
    scene.SetObject(scene.ObjectOf(ability), "SpecContext.Victim", scene.victim);
    CHECK(scene.Passes(ability, 9) && scene.Health(scene.victimAbilities) == 90.0f);
    CHECK(logs.Took(0, 1, "AbilityScriptObject.KeepWith"));

    AbilitySystemComponent& victim = scene.world.Abilities(scene.victimAbilities);
    Array<AbilityEffectHandle> effects(scene.allocator);
    REQUIRE(victim.ActiveEffects(effects) && effects.Size() == 1);
    const AbilityEffectContext* const context = victim.EffectContext(effects[0]);
    REQUIRE(context != nullptr);
    CHECK(context->instigator == scene.Abilities().GetOwner() && context->causer == scene.victim);
    CHECK(context->sourceObject == scene.victim && context->sourceComponent == scene.component);
    CHECK(context->origin.HasValue() && context->origin.Value() == Vec3d(1.0, 2.0, 3.0));
}

TEST(AbilityScriptValue_AppliesEffects) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("Applies");
    scene.SetObject(scene.ObjectOf(ability), "Applies.Victim", scene.victim);
    scene.SetObject(scene.ObjectOf(ability), "Applies.Bare", scene.bare);
    CHECK(scene.Passes(ability, 16));
    CHECK(logs.Took(0, 4, "Ability.ApplyEffectTo"));

    // 이번 적용에만 준 기간과 태그다.
    CHECK(scene.Health(scene.victimAbilities) == 70.0f);
    AbilitySystemComponent& victim = scene.world.Abilities(scene.victimAbilities);
    CHECK(victim.TagCount(scene.world.Tag("Team")) == 1);
    CHECK(victim.TagCount(scene.world.Tag("State.Rooted")) == 2);
    Array<AbilityEffectHandle> effects(scene.allocator);
    REQUIRE(victim.ActiveEffects(effects) && effects.Size() == 2);
    CHECK(math::Abs(victim.EffectRemaining(effects[0]).ValueOr(0.0f) - 9.0f) < TimeTolerance);
    CHECK(math::Abs(victim.EffectRemaining(effects[1]).ValueOr(0.0f) - BurnSeconds) <
          TimeTolerance);
    CHECK(victim.EffectLevel(effects[0]).ValueOr(0.0f) == 3.0f);
    CHECK(scene.Abilities().TagCount(scene.world.Tag("State.Rooted")) == 1);
}

TEST(AbilityScriptValue_CollectsTargets) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("Aims");
    scene.SetObject(scene.ObjectOf(ability), "Aims.Victim", scene.victim);
    scene.SetObject(scene.ObjectOf(ability), "Aims.Bare", scene.bare);
    CHECK(scene.Passes(ability, 18));
    CHECK(logs.Took(0, 6, "Ability.ApplyEffectToTargets"));
    CHECK(scene.Health(scene.victimAbilities) == 99.0f && scene.Health(scene.component) == 99.0f);
}

TEST(AbilityScriptValue_ReadsTheEvent) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("Hears");
    scene.SetObject(scene.ObjectOf(ability), "Hears.Victim", scene.victim);

    AbilityEventData event;
    event.tag = scene.world.Tag("Event.Hit.Critical");
    event.magnitude = 4.5f;
    event.instigator = scene.victim;
    event.target = scene.Abilities().GetOwner();
    event.object = scene.victim;
    event.object2 = scene.hurt;
    event.instigatorTags.Emplace(scene.Tags({"State.Rooted"}));
    AbilityTargetData targets(*scene.world.world);
    HitResult hit;
    hit.actor = scene.victim;
    hit.distance = 12.0;
    hit.traceStart = Vec3d(1.0, 1.0, 1.0);
    hit.impactPoint = Vec3d(7.0, 8.0, 9.0);
    hit.location = hit.impactPoint;
    const ObjectHandle self = scene.Abilities().GetOwner();
    REQUIRE(targets.AddHit(hit) && targets.AddActors(Span<const ObjectHandle>(&self, 1)));
    event.targetData.Emplace(Move(targets));
    CHECK(scene.Abilities().SendEvent(event).Value() == 1);
    CHECK(scene.Checked(ability, 13) && logs.Took(0));
}

TEST(AbilityScriptValue_SendsAnEvent) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GiveUser("Sends");
    scene.SetObject(scene.ObjectOf(ability), "Sends.Victim", scene.victim);
    scene.SetObject(scene.ObjectOf(ability), "Sends.Bare", scene.bare);
    uint32 heard = 0;
    bool right = false;
    auto hear = AbilitySystemComponent::EventWatcher::TryCreate(
        scene.allocator, [&](const AbilityEventData& event) noexcept {
            ++heard;
            right = event.magnitude == 2.5f && event.instigator == scene.Abilities().GetOwner() &&
                    event.target == scene.victim && event.object == scene.bare &&
                    event.object2.IsNull() && event.instigatorTags.HasValue() &&
                    event.instigatorTags.Value().HasExact(scene.world.Tag("Team")) &&
                    !event.targetTags.HasValue() && event.targetData.HasValue() &&
                    event.targetData.Value().Size() == 1;
        });
    REQUIRE(hear);
    const auto watch = scene.world.Abilities(scene.victimAbilities)
                           .WatchEvents(scene.world.Tag(EventTag), Move(hear.Value()));
    REQUIRE(watch);
    AbilityLogs logs;
    CHECK(scene.Passes(ability, 3) && heard == 1 && right);
    // 이름이 없는 이벤트다.
    CHECK(logs.Took(0, 1, "AbilityWorldSystem.SendEvent"));
}

// 능력의 것은 그 시작이 끝날 때까지, 밖의 것은 다음 단계까지, 붙잡은 것은 주인이 있는 동안 산다.
TEST(AbilityScriptValue_LivesAsLongAsItsMaker) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("Holds");
    const ObjectHandle object = scene.ObjectOf(ability);
    const ObjectHandle keeper = scene.world.Spawn();
    scene.SetObject(object, "Holds.Keeper", keeper);
    REQUIRE(scene.Started(ability) && logs.Took(0));

    CHECK(scene.IsUsable(object, "Holds.Loose") && scene.world.Frame());
    CHECK(scene.IsUsable(object, "Holds.Loose"));
    // 멈춘 동안에는 나이를 먹지 않는다.
    scene.world.world->SetPaused(true);
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.IsUsable(object, "Holds.Loose"));
    scene.world.world->SetPaused(false);
    CHECK(scene.world.Frame() && !scene.IsUsable(object, "Holds.Loose"));
    CHECK(scene.world.Frame() && scene.IsUsable(object, "Holds.Spec"));

    REQUIRE(scene.Abilities().CancelAbility(ability));
    CHECK(!scene.IsUsable(object, "Holds.Spec") && scene.IsUsable(object, "Holds.Kept"));
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.IsUsable(object, "Holds.Kept"));
    REQUIRE(scene.world.world->DestroyActor(keeper));
    CHECK(scene.world.Frame() && scene.world.Frame() && !scene.IsUsable(object, "Holds.Kept"));
    CHECK(logs.Took(0));

    // 사라진 주인에게는 맡기지 못한다. 지난 것이 언제 회수되는지에 기대지 않게 비워 둔다.
    scene.SetObject(object, "Holds.Spec", {});
    CHECK(scene.Started(ability) && logs.Took(0, 2, "AbilityScriptObject.KeepWith"));
}

// 여럿에게 맡기면 마지막 주인이 사라질 때까지다.
TEST(AbilityScriptValue_LivesWithTheLastKeeper) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const AbilityHandle ability = scene.GiveUser("Holds");
    const ObjectHandle object = scene.ObjectOf(ability);
    const ObjectHandle keepers[] = {scene.world.Spawn(), scene.world.Spawn()};
    scene.SetObject(object, "Holds.Keeper", keepers[0]);
    scene.SetObject(object, "Holds.Another", keepers[1]);
    REQUIRE(scene.Started(ability) && scene.Abilities().CancelAbility(ability));
    REQUIRE(scene.world.world->DestroyActor(keepers[0]));
    CHECK(scene.world.Frame() && scene.world.Frame() && scene.IsUsable(object, "Holds.Kept"));
    REQUIRE(scene.world.world->DestroyActor(keepers[1]));
    CHECK(scene.world.Frame() && scene.world.Frame() && !scene.IsUsable(object, "Holds.Kept"));
    CHECK(logs.Took(0));
}

// 지난 시작의 것이 객체로는 아직 남았으면 비어 있다고 알린다.
TEST(AbilityScriptValue_WarnsAboutAnEmptyObject) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GiveUser("Holds");
    const ObjectHandle object = scene.ObjectOf(ability);
    scene.SetObject(object, "Holds.Keeper", scene.bare);
    AbilityLogs logs;
    CHECK(scene.Started(ability) && scene.Abilities().CancelAbility(ability).IsOk());
    CHECK(scene.Started(ability) && scene.IntIs(ability, "Holds.Refused", 1));
    CHECK(logs.Took(0, 1, "AbilityScriptObject.SetLevel"));
    // 도는 능력과 붙잡은 것이 남은 채로 World가 끝나도 조용하다.
    scene.recording.Reset();
    scene.world.End();
    CHECK(logs.Took(0));
}

// 메모리가 모자라면 빈 값이고, 만들다 만 것이 남지 않는다.
TEST(AbilityScriptValue_SurvivesOutOfMemory) {
    AbilityValueScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle ability = scene.GiveUser("Holds");
    const ObjectHandle object = scene.ObjectOf(ability);
    scene.SetObject(object, "Holds.Keeper", scene.bare);
    uint32 missing = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto started = scene.Abilities().TryActivate(ability);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const bool whole = started.IsOk() && scene.Abilities().IsAbilityActive(ability) &&
                           scene.IsUsable(object, "Holds.Spec") &&
                           scene.IsUsable(object, "Holds.Loose") &&
                           scene.IsUsable(object, "Holds.Kept");
        missing += whole ? 0u : 1u;
        CHECK(!finished || whole);
        REQUIRE(scene.Abilities().CancelAbility(ability));
        CHECK(!scene.IsUsable(object, "Holds.Spec") && scene.world.Frame());
    }

    CHECK(missing > 0);
}

} // namespace ability_script_value_tests_file

} // namespace rocks::test
