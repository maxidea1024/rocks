#include "AbilitySystemScriptTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilityCueParameters.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/IAbilityCueSink.h>
#include <Abilities/Script/AbilityPreload.generated.h>
#include <Abilities/Script/AbilityPreload.h>
#include <Abilities/Script/AttributeWatch.generated.h>
#include <Abilities/Script/AttributeWatch.h>
#include <Abilities/Script/TagWatch.generated.h>
#include <Abilities/Script/TagWatch.h>
#include <Base/InitializerList.h>
#include <Tags/TagValues.h>

// Sparks가 능력 컴포넌트를 쓰는 일의 시험이다(Docs/Design/Abilities 9.4절).
namespace rocks::test {

namespace ability_system_script_tests_file {

namespace {

using abilities_fixture::TestAbility;
using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptSystemScene;
using ability_test::TestVitalsSet;

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var System: AbilitySystemComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    on Start() {
        Run();
    }

    open fn Run() {
    }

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

class Numbers : Checker {
    var Vitals: Class<AttributeSet>? = null;
    var Power: Class<AttributeSet>? = null;

    override fn Run() {
        let abilities = World.System<AbilityWorldSystem>();
        let system = System ?? return;
        // 이름은 대소문자를 가리지 않고, 필드에 적힌 대로 돌려준다.
        let health = abilities.MakeAttribute(Vitals, "HEALTH");
        let mana = abilities.MakeAttribute(Vitals, "mana");
        Expect(abilities.IsAttributeSet(health) && abilities.AttributeName(health) == "health");
        Expect(abilities.IsSameAttribute(health, abilities.MakeAttribute(Vitals, "health")));
        Expect(!abilities.IsSameAttribute(health, mana));

        // 수치가 아닌 필드와 빈 묶음이다.
        let none = abilities.MakeAttribute(Vitals, "regeneration");
        Expect(!abilities.IsAttributeSet(none) && abilities.AttributeName(none) == "");
        Expect(!abilities.IsSameAttribute(none, none));
        Expect(!abilities.IsAttributeSet(abilities.MakeAttribute(null, "health")));

        if (let value = system.Attribute(health)) {
            Expect(Near(value.BaseValue, 100.0) && Near(value.CurrentValue, 100.0));
        }

        Expect(system.SetAttributeBase(health, 80.0) && Near(system.Attribute(health)?.CurrentValue, 80.0));
        Expect(system.ApplyToAttribute(mana, AttributeOp.Add, -10.0));
        Expect(Near(system.AttributeWithTags(mana, TagSet(), TagSet()), 40.0));
        Expect(system.Attribute(none) == null && !system.SetAttributeBase(none, 1.0));

        // 묶음을 붙이고 뗀다.
        let strength = abilities.MakeAttribute(Power, "strength");
        Expect(system.FindAttributeSet(Power) == null && system.Attribute(strength) == null);
        let added = system.AddAttributeSet(Power);
        Expect(added != null && system.FindAttributeSet(Power) == added);
        Expect(Near(system.Attribute(strength)?.BaseValue, 10.0));
        Expect(system.AddAttributeSet(Power) == null);
        Expect(system.RemoveAttributeSet(Power) && system.Attribute(strength) == null);
        Expect(!system.RemoveAttributeSet(Power));
        Expect(system.OwnerActor() == system.Owner && system.AvatarActor() == system.Owner);
        Expect(system.SetActors(null, this) && system.AvatarActor() == this);
    }
}

class Tagging : Checker {
    override fn Run() {
        let system = System ?? return;
        let team = Tag("Team");
        Expect(!system.HasTag(team) && system.TagCount(team) == 0);
        Expect(system.AddLooseTag(team) && system.AddLooseTag(team) && system.TagCount(team) == 2);
        Expect(system.OwnedTags().Has(team));
        Expect(system.RemoveLooseTag(team) && system.TagCount(team) == 1 && system.RemoveLooseTag(team));
        Expect(!system.HasTag(team) && !system.OwnedTags().Has(team));
        // 상위 태그도 가진 것이다.
        Expect(system.AddLooseTag(Tag("State.Stunned.Long")) && system.HasTag(Tag("State.Stunned")));
        // 빈 태그는 묻기만 하면 조용하다.
        Expect(!system.HasTag(null) && system.TagCount(null) == 0);
        Expect(!system.AddLooseTag(null) && !system.RemoveLooseTag(null));
        Expect(system.WatchTag(null) == null && system.WatchEvent(null, false) == null);
    }
}

class Watches : Checker {
    var Vitals: Class<AttributeSet>? = null;
    var Power: Class<AttributeSet>? = null;
    var Health: AttributeWatch? = null;
    var Strength: AttributeWatch? = null;
    var State: TagWatch? = null;
    var Hits: AbilityEventWatch? = null;
    var ExactHits: AbilityEventWatch? = null;
    var Changes: int32 = 0;
    var HealthOld: int32 = 0;
    var HealthNow: int32 = 0;
    var HealthRead: int32 = 0;
    var Counts: int32 = 0;
    var Heard: int32 = 0;
    var HeardExactly: int32 = 0;
    var Magnitude: int32 = 0;

    override fn Run() {
        let abilities = World.System<AbilityWorldSystem>();
        let system = System ?? return;
        let health = abilities.MakeAttribute(Vitals, "health");
        Health = system.WatchAttribute(health);
        Expect(Health != null && system.WatchAttribute(health) == Health);
        Expect(Near(Health?.Value(), 100.0) && Near(Health?.BaseValue(), 100.0));
        // 아직 없는 수치도 듣는다.
        Strength = system.WatchAttribute(abilities.MakeAttribute(Power, "strength"));
        Expect(Strength != null && Strength != Health && !(Strength?.HasAttribute() ?? true));
        Expect(Near(Strength?.Value(), 0.0));

        State = system.WatchTag(Tag("State"));
        Expect(State != null && system.WatchTag(Tag("State")) == State && !(State?.IsPresent() ?? true));
        Hits = system.WatchEvent(Tag("Event.Hit"), false);
        ExactHits = system.WatchEvent(Tag("Event.Hit"), true);
        Expect(Hits != null && ExactHits != Hits && system.WatchEvent(Tag("Event.Hit"), true) == ExactHits);
    }

    on Health.ValueChanged(old: float32, now: float32) {
        Changes = Changes + 1;
        HealthOld = int32(old);
        HealthNow = int32(now);
        HealthRead = int32(Health?.Value() ?? 0.0);
    }

    on State.CountChanged(old: int32, now: int32) {
        Counts = Counts * 100 + old * 10 + now;
    }

    on Hits.Received(eventData: AbilityScriptEvent) {
        Heard = Heard + 1;
        Magnitude = int32(eventData.Magnitude);
    }

    on ExactHits.Received(_: AbilityScriptEvent) {
        HeardExactly = HeardExactly + 1;
    }
}

class Effects : Checker {
    var Vitals: Class<AttributeSet>? = null;
    var Boost: Soft<AbilityEffect>? = null;
    var Burn: Soft<AbilityEffect>? = null;
    var Hurt: Soft<AbilityEffect>? = null;

    fn Tagged(asset: Tag): AbilityScriptEffectQuery {
        var query = AbilityScriptEffectQuery();
        query.AssetTags.Add(asset);
        return query;
    }

    fn Look(system: AbilitySystemComponent) {
        let abilities = World.System<AbilityWorldSystem>();
        let maxHealth = abilities.MakeAttribute(Vitals, "maxHealth");
        let mana = abilities.MakeAttribute(Vitals, "mana");
        let applied = system.ApplyEffect(Boost, 2.0) ?? return;
        let effect = applied.Effect;
        Expect(applied.Outcome == AbilityEffectOutcome.Attached && system.HasEffect(effect));
        Expect(system.EffectAsset(effect) == Boost && system.EffectStackCount(effect) == 1);
        Expect(Near(system.EffectLevel(effect), 2.0) && !system.IsEffectInhibited(effect));
        Expect(system.EffectRemaining(effect) == null && system.EffectDuration(effect) == null);
        Expect(system.EffectStart(effect) != null);
        Expect(Near(system.EffectMagnitude(effect, maxHealth), 20.0) && system.EffectMagnitude(effect, mana) == null);
        Expect(system.EffectInstigator(effect) == system.OwnerActor() && system.EffectCauser(effect) == system.AvatarActor());
        Expect(system.EffectSourceObject(effect) == null);
        Expect(system.SetEffectLevel(effect, 3.0) && Near(system.EffectLevel(effect), 3.0));
        // 끝이 없는 효과다.
        Expect(!system.SetEffectDuration(effect, 3.0));

        // 질의의 칸이 모두 비면 아무것도 고르지 않는다.
        var query = AbilityScriptEffectQuery();
        Expect(system.ActiveEffectsMatching(query).Count == 0 && system.RemoveEffects(query) == 0);
        query.OwningTags.Add(Tag("Ability"));
        query.OwningTags.Add(Tag("Team"));
        Expect(system.ActiveEffectsMatching(query).Count == 1);
        query.EffectAsset = Burn;
        Expect(system.ActiveEffectsMatching(query).Count == 0);
        Expect(abilities.IsEffectSet(effect) && abilities.IsSameEffect(effect, system.ActiveEffectsMatching(Tagged(Tag("Ability.Dash")))[0]));
        Expect(system.ActiveEffectsMatching(Tagged(Tag("Team"))).Count == 0);
        var source = AbilityScriptEffectQuery();
        source.SourceTags.Add(Tag("Team"));
        Expect(system.ActiveEffectsMatching(source).Count == 0);
        var giver = AbilityScriptEffectQuery();
        giver.Instigator = system.OwnerActor();
        Expect(system.ActiveEffectsMatching(giver).Count == 1);
        giver.Instigator = this;
        Expect(system.ActiveEffectsMatching(giver).Count == 0);
        var thing = AbilityScriptEffectQuery();
        thing.SourceObject = this;
        Expect(system.ActiveEffectsMatching(thing).Count == 0);
        Expect(system.RemoveEffectsWithTags(TagSet()) == 0 && system.HasEffect(effect));
    }

    fn Change(system: AbilitySystemComponent) {
        let abilities = World.System<AbilityWorldSystem>();
        let mana = abilities.MakeAttribute(Vitals, "mana");
        let spec = system.MakeEffectSpec(Burn, 1.0) ?? return;
        Expect(spec.SetCallerValueByName("Drain", -5.0));
        let applied = spec.ApplyTo(system) ?? return;
        let effect = applied.Effect;
        Expect(Near(system.Attribute(mana)?.CurrentValue, 45.0) && Near(system.EffectDuration(effect), 5.0));
        Expect(system.SetEffectDuration(effect, 8.0) && system.AddEffectDuration(effect, 2.0));
        Expect(Near(system.EffectDuration(effect), 10.0) && Near(system.EffectRemaining(effect), 10.0));
        Expect(system.SetEffectCallerValueByName(effect, "Drain", -20.0) && Near(system.Attribute(mana)?.CurrentValue, 30.0));
        Expect(!system.SetEffectCallerValueByName(effect, "NobodyWroteThisName", 1.0));
        Expect(system.SetEffectCallerValue(effect, Tag("Team"), 1.0) && !system.SetEffectCallerValue(effect, null, 1.0));

        Expect(system.ActiveEffects().Count == 2);
        var query = AbilityScriptEffectQuery();
        query.MatchAll = true;
        Expect(system.ActiveEffectsMatching(query).Count == 2);
        query.Attribute = mana;
        Expect(system.ActiveEffectsMatching(query).Count == 1);
        Expect(!system.RemoveEffectStacks(effect, 0) && !system.RemoveEffectStacks(effect, -1));
        Expect(system.RemoveEffectStacks(effect, 1) && !system.HasEffect(effect));
        // 이미 지운 효과다.
        Expect(!system.RemoveEffect(effect) && system.EffectLevel(effect) == null && system.EffectAsset(effect) == null);
    }

    override fn Run() {
        let system = System ?? return;
        Look(system);
        Change(system);
        var rooted = TagSet();
        rooted.Add(Tag("State.Rooted"));
        Expect(system.HasTag(Tag("State.Rooted")) && system.RemoveEffectsWithTags(rooted) == 1);
        _ = system.ApplyEffect(Boost, 1.0);
        Expect(system.RemoveEffects(Tagged(Tag("Ability"))) == 1);
        let hurt = system.ApplyEffect(Hurt, 1.0) ?? return;
        Expect(hurt.Outcome == AbilityEffectOutcome.Executed && system.ActiveEffects().Count == 0);
        Expect(system.ApplyEffect(null, 1.0) == null && system.MakeEffectSpec(null, 1.0) == null);
    }
}

class Loads : Checker {
    var Boost: Soft<AbilityEffect>? = null;
    var Lease: AbilityPreload? = null;
    var Finishes: int32 = 0;
    var Applied: int32 = 0;

    override fn Run() {
        let system = System ?? return;
        Lease = system.Preload(Boost);
        Expect(Lease != null && system.Preload(Boost) == Lease);
        Expect(!(Lease?.IsFinished() ?? true) && !(Lease?.IsReady() ?? true));
        Expect(system.ApplyEffect(Boost, 1.0) == null);
        Expect(system.Preload(null) == null);
    }

    on Lease.Finished() {
        Finishes = Finishes + 1;
        if (System?.ApplyEffect(Boost, 1.0) != null && (Lease?.IsReady() ?? false)) {
            Applied = Applied + 1;
        }

        Lease?.Release();
        Expect(!(Lease?.IsReady() ?? true) && System?.Preload(Boost) != Lease);
    }
}

class Retries : Checker {
    var Boost: Soft<AbilityEffect>? = null;
    var Lease: AbilityPreload? = null;
    var Finishes: int32 = 0;
    var Reads: int32 = 0;

    override fn Run() {
        Lease = System?.Preload(Boost);
    }

    on Lease.Finished() {
        Finishes = Finishes + 1;
        if (Lease?.IsReady() ?? false) {
            Reads = Reads + 1;
        } else {
            Expect(System?.Preload(Boost) == Lease && !(Lease?.IsFinished() ?? true));
        }
    }
}

class Wrecker : Checker {
    var Teams: TagWatch? = null;

    override fn Run() {
        Teams = System?.WatchTag(Tag("Team"));
    }

    on Teams.CountChanged(_: int32, now: int32) {
        System?.Owner?.RequestDestroy();
        Expect(now == 1 && (Teams?.IsPresent() ?? false));
    }
}

class Abilities : Checker {
    var Dash: Soft<AbilityDefinition>? = null;
    var Slash: Soft<AbilityDefinition>? = null;

    fn Give(system: AbilitySystemComponent) {
        let abilities = World.System<AbilityWorldSystem>();
        let dash = system.GiveAbility(Dash, 2.0) ?? return;
        Expect(system.HasAbility(dash) && Near(system.AbilityLevel(dash), 2.0) && system.AbilityAsset(dash) == Dash);
        Expect(system.AbilityTags(dash).Has(Tag("Ability.Dash")) && system.FindAbility(Slash) == null);
        let found = system.FindAbility(Dash) ?? return;
        Expect(abilities.IsSameAbility(found, dash));

        var grant = AbilityScriptGrant();
        grant.SourceObject = this;
        grant.DynamicTags.Add(Tag("Team"));
        grant.InputTag = Tag("Input.Dash");
        let slash = system.GiveAbilityWith(Slash, 1.0, grant) ?? return;
        Expect(system.AbilityInputTag(slash) == Tag("Input.Dash") && system.AbilityInputTag(dash) == null);
        Expect(system.AbilityObject(slash)?.SourceObject() == this);
        var team = TagSet();
        team.Add(Tag("Team"));
        Expect(system.AbilitiesWithTags(team).Count == 1 && system.AbilitiesWithTags(TagSet()).Count == 0);
        Expect(system.GivenAbilities().Count == 2);
        Expect(system.GiveAbility(null, 1.0) == null);
    }

    fn Use(system: AbilitySystemComponent, dash: AbilityHandle) {
        var dashing = TagSet();
        dashing.Add(Tag("Ability.Dash"));
        Expect(system.CanActivate(dash) == AbilityFailure.None && system.CooldownRemaining(dash) == null);
        Expect(system.ActivateAbility(dash) == AbilityActivationOutcome.Started && system.IsAbilityActive(dash));
        Expect(system.ActivateAbility(dash) == AbilityActivationOutcome.Refused);
        Expect(system.CanActivate(dash) == AbilityFailure.AlreadyActive);
        Expect(system.CancelAbility(dash) == 1 && system.CancelAbility(dash) == 0);
        Expect(system.ActivateAbilityByDefinition(Dash) == AbilityActivationOutcome.Started);
        Expect(system.ActivateAbilityByDefinition(null) == AbilityActivationOutcome.Refused);
        // with의 태그가 없거나 without의 태그가 있으면 그대로다.
        Expect(system.CancelAbilities(dashing, dashing) == 0 && system.CancelAbilities(dashing, TagSet()) == 1);
        Expect(system.BlockAbilities(dashing) && system.AreAbilitiesBlocked(dashing) && system.ActivateAbilitiesByTags(dashing) == 0);
        Expect(system.UnblockAbilities(dashing) && !system.AreAbilitiesBlocked(dashing) && system.ActivateAbilitiesByTags(dashing) == 1);
        // 두 집합이 모두 비면 도는 것을 모두 취소한다.
        Expect(system.CancelAbilities(TagSet(), TagSet()) == 1);
        Expect(system.SetActivationInhibited(true) && system.IsActivationInhibited());
        Expect(system.CanActivate(dash) == AbilityFailure.Inhibited && system.SetActivationInhibited(false));

        var eventData = AbilityScriptEvent();
        Expect(system.ActivateAbilityFromEvent(dash, eventData) == AbilityActivationOutcome.Refused && system.SendEvent(eventData) == 0);
        eventData.EventTag = Tag("Event.Hit");
        Expect(system.SendEvent(eventData) == 0);
        Expect(system.ActivateAbilityFromEvent(dash, eventData) == AbilityActivationOutcome.Started);
        // 도는 동안은 남는다.
        Expect(system.RemoveAbilityWhenEnded(dash) && system.HasAbility(dash) && system.FindAbility(Dash) == null);
        Expect(system.CancelAbility(dash) == 1 && !system.HasAbility(dash));
        Expect(system.ActivateAbility(dash) == AbilityActivationOutcome.Refused && system.CanActivate(dash) == AbilityFailure.Rejected);
    }

    fn Press(system: AbilitySystemComponent, slash: AbilityHandle) {
        let input = Tag("Input.Dash");
        Expect(system.PressInput(input) && system.IsAbilityActive(slash) && system.ReleaseInput(input));
        Expect(system.CancelAbility(slash) == 1 && system.BlockInput(Tag("Input")) && system.IsInputBlocked(input));
        Expect(system.PressInput(input) && !system.IsAbilityActive(slash) && system.ReleaseInput(input));
        Expect(system.UnblockInput(Tag("Input")) && !system.IsInputBlocked(input));
        Expect(system.SetAbilityInputTag(slash, null) && system.AbilityInputTag(slash) == null);
        Expect(system.PressInput(input) && !system.IsAbilityActive(slash) && system.ReleaseInput(input));
        Expect(system.Confirm() == 0 && system.CancelTargeting() == 0 && system.UnbindInput());
        Expect(!system.PressInput(null) && !system.IsInputBlocked(null) && !system.BindPlayerInput(this));
        Expect(system.RemoveAbility(slash) && !system.RemoveAbility(slash));

        var once = AbilityScriptGrant();
        once.RemoveAfterActivation = true;
        let single = system.GiveAbilityWith(Slash, 1.0, once) ?? return;
        Expect(system.ActivateAbility(single) == AbilityActivationOutcome.Started && system.HasAbility(single));
        Expect(system.CancelAbility(single) == 1 && !system.HasAbility(single));
    }

    override fn Run() {
        let system = System ?? return;
        Give(system);
        let dash = system.FindAbility(Dash) ?? return;
        let slash = system.FindAbility(Slash) ?? return;
        Use(system, dash);
        Press(system, slash);
    }
}

class Cues : Checker {
    override fn Run() {
        let system = System ?? return;
        let burst = Tag("State.Rooted");
        Expect(system.ExecuteCue(burst));
        var cue = system.MakeCue();
        Expect(cue.Instigator == system.OwnerActor() && cue.Causer == system.AvatarActor());
        cue.NormalizedMagnitude = 0.5;
        cue.RawMagnitude = 7.0;
        cue.Level = 3.0;
        cue.Causer = this;
        cue.SourceObject = this;
        cue.Location = vec3(1.0, 2.0, 3.0);
        cue.Normal = vec3(0.0, 0.0, 1.0);
        cue.SurfaceType = 4;
        Expect(system.ExecuteCueWith(burst, cue));
        let plain = system.AddCue(burst) ?? return;
        let detailed = system.AddCueWith(burst, cue) ?? return;
        Expect(system.TagCount(burst) == 2 && system.RemoveCue(plain) && system.RemoveCue(detailed));
        Expect(!system.RemoveCue(plain) && !system.ExecuteCue(null) && system.AddCue(null) == null);
    }
}

// 온 순서를 적는다.
class Listener : Checker {
    var Boost: Soft<AbilityEffect>? = null;
    var Hurt: Soft<AbilityEffect>? = null;
    var Dash: Soft<AbilityDefinition>? = null;
    var Trace: int = 0;
    var EffectTrace: int = 0;
    var Right: int32 = 0;

    fn Note(step: int, ability: AbilityHandle, definition: Soft<AbilityDefinition>?) {
        Trace = Trace * 10 + step;
        if (definition == Dash && World.System<AbilityWorldSystem>().IsAbilitySet(ability)) {
            Right = Right + 1;
        }
    }

    on System.AbilityGranted(ability: AbilityHandle, definition: Soft<AbilityDefinition>?) { Note(1, ability, definition); }
    on System.AbilityActivated(ability: AbilityHandle, definition: Soft<AbilityDefinition>?) { Note(2, ability, definition); }
    on System.AbilityCommitted(ability: AbilityHandle, definition: Soft<AbilityDefinition>?) { Note(3, ability, definition); }
    on System.AbilityFailed(ability: AbilityHandle, definition: Soft<AbilityDefinition>?, failure: AbilityFailure, reasons: TagSet) {
        Note(4, ability, definition);
        Expect(failure == AbilityFailure.AlreadyActive && reasons.Has(Tag("Ability.ActivateFail.AlreadyActive")));
    }
    on System.AbilityEnded(ability: AbilityHandle, definition: Soft<AbilityDefinition>?, cancelled: bool) {
        Note(5, ability, definition);
        Expect(cancelled);
    }
    on System.AbilityRemoved(ability: AbilityHandle, definition: Soft<AbilityDefinition>?) { Note(6, ability, definition); }

    on System.EffectApplied(notice: AbilityEffectNotice) {
        EffectTrace = EffectTrace * 10 + 1;
        Expect(notice.Kind == AbilityEffectEventKind.Applied && notice.Target == System && Near(notice.Level, 2.0));
        Expect(notice.EffectAsset == Boost || notice.EffectAsset == Hurt);
        Expect(notice.Instigator == System?.OwnerActor() && notice.Causer == System?.AvatarActor());
    }
    on System.EffectAppliedToTarget(notice: AbilityEffectNotice) {
        EffectTrace = EffectTrace * 10 + 2;
        Expect(notice.Kind == AbilityEffectEventKind.AppliedToTarget);
    }
    on System.EffectUpdated(notice: AbilityEffectNotice) {
        EffectTrace = EffectTrace * 10 + 3;
        Expect(notice.Kind == AbilityEffectEventKind.Executed && notice.EffectAsset == Hurt);
    }
    on System.EffectRemoved(notice: AbilityEffectNotice) {
        EffectTrace = EffectTrace * 10 + 4;
        // 이미 떨어졌지만 무엇이었는지는 안다.
        Expect(notice.EffectAsset == Boost && notice.Removal == AbilityEffectRemoval.Removed && !(System?.HasEffect(notice.Effect) ?? true));
    }
}
)spark";

constexpr StringView Names[] = {"Checker",
                                "Checker.System",
                                "Checker.Checks",
                                "Checker.Failed",
                                "Numbers",
                                "Numbers.Vitals",
                                "Numbers.Power",
                                "Tagging",
                                "Watches",
                                "Watches.Vitals",
                                "Watches.Power",
                                "Watches.Health",
                                "Watches.Strength",
                                "Watches.State",
                                "Watches.Hits",
                                "Watches.ExactHits",
                                "Watches.Changes",
                                "Watches.HealthOld",
                                "Watches.HealthNow",
                                "Watches.HealthRead",
                                "Watches.Counts",
                                "Watches.Heard",
                                "Watches.HeardExactly",
                                "Watches.Magnitude",
                                "Effects",
                                "Effects.Vitals",
                                "Effects.Boost",
                                "Effects.Burn",
                                "Effects.Hurt",
                                "Loads",
                                "Loads.Boost",
                                "Loads.Lease",
                                "Loads.Finishes",
                                "Loads.Applied",
                                "Retries",
                                "Retries.Boost",
                                "Retries.Finishes",
                                "Retries.Reads",
                                "Wrecker",
                                "Abilities",
                                "Abilities.Dash",
                                "Abilities.Slash",
                                "Cues",
                                "Listener",
                                "Listener.Boost",
                                "Listener.Hurt",
                                "Listener.Dash",
                                "Listener.Trace",
                                "Listener.EffectTrace",
                                "Listener.Right"};

constexpr NamedProgram Program{Text, Names};

// 받은 신호와 그 값을 적는다.
struct CueNotes final : IAbilityCueSink {
    static constexpr usize Capacity = 16;

    void HandleCue(World&, const AbilityCueNotice& notice) noexcept override {
        if (count < Capacity) {
            events[count] = notice.event;
            values[count++] = notice.parameters;
        }
    }

    void PreloadCues(const tags::TagIdSet&) noexcept override {
    }

    AbilityCueEvent events[Capacity]{};
    AbilityCueParameters values[Capacity]{};
    usize count = 0;
};

} // namespace

TEST(AbilitySystemScript_ReadsAndWritesNumbers) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    const ObjectHandle checker = scene.SpawnChecker("Numbers");
    scene.SetClass(checker, "Numbers.Vitals", TypeIdOf<TestVitalsSet>());
    scene.SetClass(checker, "Numbers.Power", TypeIdOf<TestPowerSet>());
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 19));
    CHECK(logs.Took(0, 6, "AbilitySystemComponent.RemoveAttributeSet"));
    CHECK(scene.world.Current(scene.component, scene.keys.health) == 80.0f);
    CHECK(scene.Abilities().AvatarActor() == checker);
}

TEST(AbilitySystemScript_CountsTags) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    const ObjectHandle checker = scene.SpawnChecker("Tagging");
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 9));
    CHECK(logs.Took(0, 4, "AbilitySystemComponent.WatchEvent"));
}

// 밖에서 바뀐 것은 다음 프레임에 듣는다.
TEST(AbilitySystemScript_HearsWhatItWatches) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    const ObjectHandle checker = scene.SpawnChecker("Watches");
    scene.SetClass(checker, "Watches.Vitals", TypeIdOf<TestVitalsSet>());
    scene.SetClass(checker, "Watches.Power", TypeIdOf<TestPowerSet>());
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 6));

    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, 70.0f));
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, 60.0f));
    REQUIRE(abilities.AddLooseTag(rooted) && abilities.AddLooseTag(rooted, 2));
    AbilityEventData event;
    event.magnitude = 3.0f;
    event.tag = scene.world.Tag("Event.Hit.Critical");
    REQUIRE(abilities.SendEvent(event));
    event.magnitude = 5.0f;
    event.tag = scene.world.Tag("Event.Hit");
    REQUIRE(abilities.SendEvent(event));
    CHECK(scene.IntIs(checker, "Watches.Changes", 0) && scene.world.Frame());
    CHECK(scene.IntIs(checker, "Watches.Changes", 2));
    CHECK(scene.IntIs(checker, "Watches.HealthOld", 70) &&
          scene.IntIs(checker, "Watches.HealthNow", 60));
    CHECK(scene.IntIs(checker, "Watches.HealthRead", 60));
    // 0에서 1, 1에서 3이다.
    CHECK(scene.IntIs(checker, "Watches.Counts", 113));
    CHECK(scene.IntIs(checker, "Watches.Heard", 2) &&
          scene.IntIs(checker, "Watches.HeardExactly", 1));
    CHECK(scene.IntIs(checker, "Watches.Magnitude", 5) && logs.Took(0));
}

// 컴포넌트가 떠난 뒤에는 0이고 더 만들지 못한다.
TEST(AbilitySystemScript_WatchesEndWithTheComponent) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    AbilitySystemComponent& abilities = scene.Abilities();
    AttributeRef health;
    health.set = ClassRef<AttributeSet>(TypeIdOf<TestVitalsSet>());
    health.attribute = scene.world.names.TryIntern("health").Value();
    const tags::Tag team = tags::FromTagId(scene.world.dictionary, scene.world.Tag("Team"));
    REQUIRE(abilities.AddLooseTag(scene.world.Tag("Team")));
    ObjectRegistry& objects = scene.world.world->Objects();
    const auto numbers = objects.Resolve<AttributeWatch>(
        scene.world.world->Access(), abilities.ScriptWatchAttribute(health).Handle());
    const auto counts = objects.Resolve<TagWatch>(scene.world.world->Access(),
                                                  abilities.ScriptWatchTag(team).Handle());
    const auto lease = objects.Resolve<AbilityPreload>(
        scene.world.world->Access(),
        abilities.ScriptPreload(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost)))
            .Handle());
    REQUIRE(numbers && counts && lease);
    const AttributeWatch& watch = *numbers.Value().Get().Value();
    const TagWatch& tags = *counts.Value().Get().Value();
    const AbilityPreload& preload = *lease.Value().Get().Value();
    CHECK(watch.HasAttribute() && watch.Value() == 100.0f && tags.Count() == 1);
    CHECK(preload.IsFinished() && preload.IsReady());

    AbilityLogs logs;
    REQUIRE(scene.world.world->DestroyComponent(scene.component) && scene.world.world->Settle());
    CHECK(!watch.HasAttribute() && watch.Value() == 0.0f && watch.BaseValue() == 0.0f);
    CHECK(tags.Count() == 0 && !tags.IsPresent());
    CHECK(!preload.IsReady() && logs.Took(0));
}

// 메모리가 모자라면 빈 것을 돌려주고 반쯤 만든 것을 남기지 않는다.
TEST(AbilitySystemScript_SurvivesOutOfMemory) {
    enum class Way : uint8 {
        Attribute,
        Tag,
        Event,
        Preload,
    };

    for (const Way way : {Way::Attribute, Way::Tag, Way::Event, Way::Preload}) {
        ScriptSystemScene scene(Program);
        REQUIRE(scene.ready);
        scene.Load();
        AbilitySystemComponent& abilities = scene.Abilities();
        AttributeRef health;
        health.set = ClassRef<AttributeSet>(TypeIdOf<TestVitalsSet>());
        health.attribute = scene.world.names.TryIntern("health").Value();
        const tags::Tag team = tags::FromTagId(scene.world.dictionary, scene.world.Tag("Team"));
        const auto make = [&]() noexcept {
            switch (way) {
            case Way::Attribute:
                return abilities.ScriptWatchAttribute(health).Handle();
            case Way::Tag:
                return abilities.ScriptWatchTag(team).Handle();
            case Way::Event:
                return abilities.ScriptWatchEvent(team, false).Handle();
            case Way::Preload:
                break;
            }

            return abilities
                .ScriptPreload(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost)))
                .Handle();
        };
        ObjectHandle made;
        uint32 failures = 0;
        bool finished = false;
        for (uint32 attempt = 1; !finished; ++attempt) {
            scene.world.memory.FailOnAttempt(attempt);
            made = make();
            finished = scene.world.memory.Attempts() < attempt;
            scene.world.memory.DisableFailure();
            failures += made.IsNull() ? 1u : 0u;
            if (!finished && !made.IsNull()) {
                // 없어도 되는 메모리였다. 이미 있으면 같은 것을 돌려주므로 그만 본다.
                finished = true;
            }
        }

        CHECK(failures > 0 && !made.IsNull());
        CHECK(make() == made);
    }
}

TEST(AbilitySystemScript_UsesEffects) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle checker = scene.SpawnChecker("Effects");
    scene.SetClass(checker, "Effects.Vitals", TypeIdOf<TestVitalsSet>());
    scene.SetAsset(checker, "Effects.Boost", ScriptSystemScene::Id(ScriptSystemScene::Boost));
    scene.SetAsset(checker, "Effects.Burn", ScriptSystemScene::Id(ScriptSystemScene::Burn));
    scene.SetAsset(checker, "Effects.Hurt", ScriptSystemScene::Id(ScriptSystemScene::Hurt));
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 36));
    CHECK(logs.Took(0, 8, "AbilitySystemComponent.MakeEffectSpec"));
    CHECK(scene.world.Current(scene.component, scene.keys.health) == 90.0f);
    CHECK(scene.world.Current(scene.component, scene.keys.maxHealth) == 100.0f);
}

TEST(AbilitySystemScript_PreloadsEffects) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    const ObjectHandle checker = scene.SpawnChecker("Loads");
    scene.SetAsset(checker, "Loads.Boost", ScriptSystemScene::Id(ScriptSystemScene::Boost));
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 4));
    // 읽지 않은 효과는 C++가 한 줄 더 남긴다.
    CHECK(logs.Took(0, 3, "AbilitySystemComponent.Preload"));
    scene.Settle();
    REQUIRE(scene.world.Frame());
    CHECK(scene.IntIs(checker, "Loads.Finishes", 1) && scene.IntIs(checker, "Loads.Applied", 1));
    CHECK(scene.Checked(checker, 5) && logs.Took(0));
    // 받을 때 이미 읽었으면 Finished가 오지 않는다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.IntIs(checker, "Loads.Finishes", 1));
}

TEST(AbilitySystemScript_UsesAbilities) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle checker = scene.SpawnChecker("Abilities");
    scene.SetAsset(checker, "Abilities.Dash", ScriptSystemScene::Id(ScriptSystemScene::Dash));
    scene.SetAsset(checker, "Abilities.Slash", ScriptSystemScene::Id(ScriptSystemScene::Slash));
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 38));
    CHECK(logs.Took(0, 10, "AbilitySystemComponent.RemoveAbility"));
}

TEST(AbilitySystemScript_SendsCues) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    CueNotes notes;
    REQUIRE(scene.Subsystem().SetCueSink(notes));
    const ObjectHandle checker = scene.SpawnChecker("Cues");
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(checker, 5));
    CHECK(logs.Took(0, 3, "AbilitySystemComponent.AddCue"));
    scene.Subsystem().ClearCueSink(notes);

    REQUIRE(notes.count >= 2);
    const ObjectHandle owner = scene.Abilities().GetOwner();
    CHECK(notes.events[0] == AbilityCueEvent::Executed &&
          notes.events[1] == AbilityCueEvent::Executed);
    CHECK(notes.values[0].instigator == owner && notes.values[0].causer == owner);
    CHECK(notes.values[0].normalizedMagnitude == 1.0f && !notes.values[0].location.HasValue());
    const AbilityCueParameters& sent = notes.values[1];
    CHECK(sent.normalizedMagnitude == 0.5f && sent.rawMagnitude == 7.0f && sent.level == 3.0f);
    CHECK(sent.instigator == owner && sent.causer == checker && sent.sourceObject == checker);
    CHECK(sent.location.HasValue() && sent.location.Value() == Vec3d(1.0, 2.0, 3.0));
    CHECK(sent.normal.HasValue() && sent.normal.Value() == Vec3d(0.0, 0.0, 1.0));
    CHECK(sent.surfaceType == 4 && sent.attachComponent.IsNull());
}

// C++가 한 일도 듣는다. 듣기 전에 끝난 것은 인자로 안다.
TEST(AbilitySystemScript_HearsAbilitiesAndEffects) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle listener = scene.SpawnChecker("Listener");
    scene.SetAsset(listener, "Listener.Boost", ScriptSystemScene::Id(ScriptSystemScene::Boost));
    scene.SetAsset(listener, "Listener.Hurt", ScriptSystemScene::Id(ScriptSystemScene::Hurt));
    scene.SetAsset(listener, "Listener.Dash", ScriptSystemScene::Id(ScriptSystemScene::Dash));
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());

    AbilitySystemComponent& abilities = scene.Abilities();
    const auto given =
        abilities.GiveAbility(scene.Ability(ScriptSystemScene::Id(ScriptSystemScene::Dash)));
    REQUIRE(given);
    const AbilityHandle dash = given.Value();
    REQUIRE(abilities.TryActivate(dash));
    REQUIRE(scene.world.Get<TestAbility>(abilities.AbilityObject(dash)).Commit());
    REQUIRE(abilities.TryActivate(dash) && abilities.CancelAbility(dash));
    REQUIRE(abilities.RemoveAbility(dash));
    CHECK(scene.IntIs(listener, "Listener.Trace", 0) && scene.world.Frame());
    CHECK(scene.IntIs(listener, "Listener.Trace", 123456));
    CHECK(scene.IntIs(listener, "Listener.Right", 6) && scene.Checked(listener, 2));

    const auto boosted =
        abilities.ApplyEffect(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost)), 2.0f);
    REQUIRE(boosted && abilities.RemoveEffect(boosted.Value().effect));
    CHECK(scene.world.Frame() && scene.IntIs(listener, "Listener.EffectTrace", 124));
    REQUIRE(abilities.ApplyEffect(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Hurt)), 2.0f));
    CHECK(scene.world.Frame() && scene.IntIs(listener, "Listener.EffectTrace", 124312));
    CHECK(scene.Checked(listener, 12) && logs.Took(0));
}

// C++의 감시자가 그 자리에서 되돌려도 일어난 순서로 듣는다.
TEST(AbilitySystemScript_HearsInOrderWhatWatchersUndo) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle listener = scene.SpawnChecker("Listener");
    scene.SetAsset(listener, "Listener.Boost", ScriptSystemScene::Id(ScriptSystemScene::Boost));
    scene.SetAsset(listener, "Listener.Dash", ScriptSystemScene::Id(ScriptSystemScene::Dash));
    REQUIRE(scene.world.Frame());

    AbilitySystemComponent& abilities = scene.Abilities();
    auto cancel = AbilitySystemComponent::AbilityWatcher::TryCreate(
        scene.world.system, [&](const AbilityEvent& event) noexcept {
            if (event.kind == AbilityEventKind::Activated) {
                (void)abilities.CancelAbility(event.ability);
            }
        });
    auto remove = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Applied) {
                (void)abilities.RemoveEffect(event.effect);
            }
        });
    REQUIRE(cancel && remove);
    const auto abilityWatch = abilities.WatchAbilities(Move(cancel.Value()));
    const auto effectWatch = abilities.WatchEffects(Move(remove.Value()));
    REQUIRE(abilityWatch && effectWatch);
    const auto given =
        abilities.GiveAbility(scene.Ability(ScriptSystemScene::Id(ScriptSystemScene::Dash)));
    REQUIRE(given);
    (void)abilities.TryActivate(given.Value());
    (void)abilities.ApplyEffect(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost)), 2.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.IntIs(listener, "Listener.Trace", 125));
    // 원본의 알림은 받은 쪽의 알림이 모두 끝난 뒤다.
    CHECK(scene.IntIs(listener, "Listener.EffectTrace", 142));
}

// 읽지 못한 효과도 알리고, 또 부르면 같은 객체로 다시 읽는다.
TEST(AbilitySystemScript_ReadsAFailedEffectAgain) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    const ObjectHandle checker = scene.SpawnChecker("Retries");
    const AssetId boost = ScriptSystemScene::Id(ScriptSystemScene::Boost);
    scene.SetAsset(checker, "Retries.Boost", boost);
    ErrorCode& readError = scene.cooked.io.files[0].completeError;
    readError = ErrorCode::NotFound;
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    scene.Settle();
    readError = ErrorCode::None;
    REQUIRE(scene.world.Frame());
    CHECK(scene.IntIs(checker, "Retries.Finishes", 1) && scene.IntIs(checker, "Retries.Reads", 0));
    scene.Settle();
    REQUIRE(scene.world.Frame());
    CHECK(scene.IntIs(checker, "Retries.Finishes", 2) && scene.IntIs(checker, "Retries.Reads", 1));
    CHECK(scene.Checked(checker, 1));
}

// 스크립트가 쥐지 않아도 감시는 남고, 놓은 미리 읽기는 남지 않는다.
TEST(AbilitySystemScript_KeepsWatchesFromCollection) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    AbilitySystemComponent& abilities = scene.Abilities();
    ObjectRegistry& objects = scene.world.world->Objects();
    const ObjectAccessContext access = scene.world.world->Access();
    const tags::Tag team = tags::FromTagId(scene.world.dictionary, scene.world.Tag("Team"));
    const ObjectHandle watch = abilities.ScriptWatchTag(team).Handle();
    const ObjectHandle preload =
        abilities.ScriptPreload(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost)))
            .Handle();
    REQUIRE(objects.Collect(access));
    CHECK(objects.Resolve<TagWatch>(access, watch).IsOk());
    REQUIRE(scene.world.world->With<AbilityPreload>(
        preload, [](AbilityPreload& object) noexcept { object.Release(); }));
    REQUIRE(objects.Collect(access));
    CHECK(!objects.Resolve<AbilityPreload>(access, preload).IsOk());
    CHECK(abilities.ScriptWatchTag(team).Handle() == watch);
}

// 듣는 스크립트가 능력을 가진 Actor를 없애도 된다.
TEST(AbilitySystemScript_AListenerMayDestroyTheOwner) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle wrecker = scene.SpawnChecker("Wrecker");
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    const ObjectHandle owner = scene.Abilities().GetOwner();
    REQUIRE(scene.Abilities().AddLooseTag(scene.world.Tag("Team")));
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(!scene.world.world->GetActorState(owner));
    CHECK(scene.Checked(wrecker, 1) && logs.Took(0));
}

// 도는 능력과 감시가 남은 채로 World가 끝나도 조용하다.
TEST(AbilitySystemScript_WorldMayEndWhileItListens) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle watcher = scene.SpawnChecker("Watches");
    scene.SetClass(watcher, "Watches.Vitals", TypeIdOf<TestVitalsSet>());
    scene.SetClass(watcher, "Watches.Power", TypeIdOf<TestPowerSet>());
    (void)scene.SpawnChecker("Listener");
    AbilityLogs logs;
    REQUIRE(scene.world.Frame());
    AbilitySystemComponent& abilities = scene.Abilities();
    const auto given =
        abilities.GiveAbility(scene.Ability(ScriptSystemScene::Id(ScriptSystemScene::Dash)));
    REQUIRE(given && abilities.TryActivate(given.Value()));
    REQUIRE(abilities.ApplyEffect(scene.Ref(ScriptSystemScene::Id(ScriptSystemScene::Boost))));
    scene.EndWorld();
    CHECK(logs.Took(0));
}

} // namespace ability_system_script_tests_file

} // namespace rocks::test
