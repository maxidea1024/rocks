#include "AbilityScriptWaitTestSupport.h"

#include <Base/InitializerList.h>

// ScriptWaitScene의 정의와 그 프로그램이다.
namespace rocks::ability_test {

namespace {

constexpr StringView WaitText =
    R"spark(open class Checker : Ability {
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;
    // 기다리기마다 십진수 자리 하나를 쓴다. 들은 수와, 끝난 까닭(1은 이룬 것, 2는 취소)이다.
    var Heard: int32 = 0;
    var Ended: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    fn Near(value: float32?, expected: float): bool {
        return Math.NearlyEqual(float(value ?? -1000.0), expected, 0.001);
    }

    async fn Follow(wait: AbilityWait?, place: int32) {
        while (!(wait?.IsFinished() ?? true)) {
            let used = wait ?? return;
            await used.Next;
            Heard = Heard + (wait?.TakeCount() ?? 0) * place;
        }

        Heard = Heard + (wait?.TakeCount() ?? 0) * place;
        Ended = Ended + place;
        if (wait?.WasCancelled() ?? true) {
            Ended = Ended + place;
        }
    }
}

// --- 때 ---

class Times : Checker {
    override fn ReceiveActivate() {
        Launch(Follow(WaitDelay(0.5), 1));
        Launch(Follow(WaitDelay(0.0), 10));
        Launch(Follow(Repeat(0.25, 3), 100));
        Launch(Follow(Repeat(0.25, 0), 1000));
        Launch(Follow(WaitDelay(-1.0), 10000));
    }
}

class Bursts : Checker {
    override fn ReceiveActivate() {
        Launch(Burst());
        Launch(Pause());
    }

    async fn Burst() {
        let shots = Repeat(0.25, 3);
        // 첫 번은 바로다.
        Expect(!shots.IsFinished() && shots.Index() == 0 && !shots.IsLast());
        await shots.Finished;
        let still = shots ?? return;
        Expect(still.IsFinished() && !still.WasCancelled() && still.IsLast() && still.Index() == 2);
        Expect(still.TakeCount() == 3 && still.TakeCount() == 0);
        let steps = still.TakeSteps();
        Expect(steps.Count == 3 && steps[0]?.Index == 0 && steps[1]?.IsLast == false && steps[2]?.Index == 2 && steps[2]?.IsLast == true);
        // 꺼낸 뒤에는 비었다.
        Expect(still.TakeSteps().Count == 0 && still.Index() == 0 && !still.IsLast());
    }

    async fn Pause() {
        await WaitDelay(0.1).Finished;
        Expect(IsActive());
    }
}

// 만들 때 이미 끝난 것도 기다릴 수 있다.
class Instants : Checker {
    override fn ReceiveActivate() {
        Launch(Read());
        Launch(Burst(Repeat(0.1, 1), 1));
        Launch(Burst(Repeat(0.1, 3), 10));
    }

    async fn Read() {
        await WaitDelay(-1.0).Finished;
        let release = WaitInputRelease();
        Expect(release.IsFinished() && !release.WasCancelled());
        await release.Finished;
        Expect(!(release?.WasCancelled() ?? true));
    }

    async fn Burst(shots: AbilityRepeatWait, place: int32) {
        while (true) {
            let wait = shots ?? return;
            for (step in wait.TakeSteps()) {
                Heard = Heard + int32(step.Index + 1) * place;
            }

            if (wait.IsFinished()) {
                Ended = Ended + place;
                return;
            }

            await wait.Next;
        }
    }
}

// --- 이벤트 ---

class Hears : Checker {
    var Victim: Actor? = null;

    override fn ReceiveActivate() {
        let hit = Tag("Event.Hit");
        Launch(Follow(WaitEvent(hit, false, null, true), 1));
        Launch(Follow(WaitEvent(hit, true, null, false), 10));
        Launch(Follow(WaitEvent(hit, false, Victim, false), 100));
        Launch(Follow(WaitEvent(null, false, null, true), 1000));
        Launch(Read());
        Launch(Collect());
    }

    async fn Read() {
        let hit = WaitEvent(Tag("Event.Hit.Critical"), false, null, true);
        Expect(hit.Event().EventTag == null && hit.Event().Targets == null);
        await hit.Finished;
        let still = hit ?? return;
        let eventData = still.Event();
        Expect(eventData.EventTag == Tag("Event.Hit.Critical") && Near(eventData.Magnitude, 4.5) && eventData.Instigator == Victim);
        let targets = eventData.Targets ?? return;
        // 대상 목록은 부를 때마다 새것이다.
        Expect(targets.HasActor(Victim) && still.Event().Targets != targets);
        Expect(still.TakeEvents().Count == 1 && still.Event().EventTag == null);
        await NextTick();
        await NextTick();
        await NextTick();
        // 한 번 듣는 기다리기의 것은 능력의 이번 시작이 끝날 때까지 산다.
        Expect(targets?.IsUsable() ?? false);
    }

    async fn Collect() {
        let hits = WaitEvent(Tag("Event.Hit"), true, null, false);
        await hits.Next;
        let still = hits ?? return;
        let events = still.TakeEvents();
        Expect(events.Count == 2 && Near(events[0]?.Magnitude, 1.0) && Near(events[1]?.Magnitude, 2.0));
        Expect(!still.IsFinished() && still.TakeEvents().Count == 0);
    }
}

// 계속 듣는 기다리기의 대상 목록은 다음 단계까지만 산다.
class Samples : Checker {
    override fn ReceiveActivate() {
        Launch(Read());
    }

    async fn Read() {
        let hits = WaitEvent(Tag("Event.Hit"), false, null, false);
        await hits.Next;
        let still = hits ?? return;
        let loose = still.Event().Targets ?? return;
        let held = still.Event().Targets ?? return;
        held.KeepWith(this);
        Expect(loose.IsUsable() && held.IsUsable());
        await NextTick();
        await NextTick();
        await NextTick();
        Expect(!(loose?.IsUsable() ?? false) && (held?.IsUsable() ?? false));
    }
}

class Counts : Checker {
    override fn ReceiveActivate() {
        Launch(Follow(WaitEvent(Tag("Event.Hit"), false, null, false), 1));
    }
}

// 너무 드물게 꺼낸다.
class Hoards : Checker {
    override fn ReceiveActivate() {
        Launch(Collect());
        Launch(Collect());
    }

    async fn Collect() {
        let counts = WaitTagCount(Tag("Team"), null);
        await counts.Next;
        let still = counts ?? return;
        // 결과는 마지막 256개이고 센 수는 그대로다.
        Expect(still.TakeCount() == 300 && still.Count() == 300);
        let taken = still.TakeCounts();
        Expect(taken.Count == 256 && taken[0] == 45 && taken[255] == 300);
    }
}

// --- 태그 ---

class Tagged : Checker {
    override fn ReceiveActivate() {
        let team = Tag("Team");
        let rooted = Tag("State.Rooted");
        var teams = TagSet();
        teams.Add(team);
        var roots = TagSet();
        roots.Add(rooted);
        Launch(Follow(WaitTagAdded(team, null, true), 1));
        Launch(Follow(WaitTagAdded(team, null, false), 10));
        Launch(Follow(WaitTagRemoved(team, null, false), 100));
        Launch(Follow(WaitTagsMatch(teams, roots, null, true), 1000));
        Launch(Follow(WaitTagsFail(teams, TagSet(), null, true), 10000));
        Launch(Follow(WaitTagAdded(rooted, null, true), 100000));
        Launch(Follow(WaitTagsMatch(TagSet(), TagSet(), null, true), 1000000));
        Launch(Follow(WaitTagAdded(null, null, true), 10000000));
        Launch(Collect());
    }

    async fn Collect() {
        let counts = WaitTagCount(Tag("State"), null);
        await counts.Next;
        let still = counts ?? return;
        Expect(still.Count() == 2 && still.TakeCount() == 3);
        let taken = still.TakeCounts();
        Expect(taken.Count == 3 && taken[0] == 0 && taken[1] == 1 && taken[2] == 2 && still.Count() == 0);
    }
}

// --- 수치 ---

class Numbers : Checker {
    var Bare: Actor? = null;

    override fn ReceiveActivate() {
        let abilities = World.System<AbilityWorldSystem>();
        let mana = abilities.MakeAttribute<TestVitalsSet>("mana");
        let health = abilities.MakeAttribute<TestVitalsSet>("health");
        let maxHealth = abilities.MakeAttribute<TestVitalsSet>("maxHealth");
        let less = AttributeComparison.Less;
        Launch(Follow(WaitAttributeChange(mana, null, false), 1));
        Launch(Follow(WaitAttribute(mana, less, 20.0, null, true), 10));
        Launch(Follow(WaitAttribute(mana, AttributeComparison.GreaterOrEqual, 50.0, null, false), 100));
        Launch(Follow(WaitAttributeRatio(health, maxHealth, AttributeComparison.LessOrEqual, 0.5, null, true), 1000));
        Launch(Follow(WaitAttributeChange(abilities.MakeAttribute<TestVitalsSet>("nobody"), null, true), 10000));
        // 능력 체계가 없는 대상이다.
        Launch(Follow(WaitAttribute(mana, less, 1.0, Bare, true), 100000));
        Launch(Read());
    }

    async fn Read() {
        let change = WaitAttributeChange(World.System<AbilityWorldSystem>().MakeAttribute<TestVitalsSet>("mana"), null, true);
        Expect(Near(change.Old(), 0.0) && Near(change.Now(), 0.0));
        await change.Finished;
        let still = change ?? return;
        Expect(Near(still.Old(), 50.0) && Near(still.Now(), 40.0));
        let changes = still.TakeChanges();
        Expect(changes.Count == 1 && Near(changes[0]?.Old, 50.0) && Near(changes[0]?.Now, 40.0) && Near(still.Now(), 0.0));
    }
}

// --- 효과 ---

class Affected : Checker {
    var Other: Actor? = null;

    fn Everything(): AbilityScriptEffectQuery {
        var query = AbilityScriptEffectQuery();
        query.MatchAll = true;
        return query;
    }

    override fn ReceiveActivate() {
        var fire = AbilityScriptEffectQuery();
        fire.AssetTags.Add(Tag("Team"));
        Launch(Follow(WaitEffectReceived(Everything(), false, null, false), 1));
        Launch(Follow(WaitEffectGiven(Everything(), false, null, false), 10));
        Launch(Follow(WaitEffectReceived(Everything(), false, Other, true), 100));
        Launch(Follow(WaitEffectBlocked(fire, null, false), 1000));
        // 빈 질의는 아무것도 고르지 않으므로 잘못이다.
        Launch(Follow(WaitEffectReceived(AbilityScriptEffectQuery(), false, null, false), 10000));
        Launch(Read());
    }

    async fn Read() {
        let got = WaitEffectReceived(Everything(), false, null, true);
        await got.Finished;
        let still = got ?? return;
        let notice = still.Notice();
        Expect(notice.Kind == AbilityEffectEventKind.Applied && notice.Target == AbilitySystem());
        Expect(notice.Instigator == OwnerActor() && notice.Stacks == 1);
        Expect(AbilitySystem()?.HasEffect(notice.Effect) ?? false);
    }
}

class Carries : Checker {
    override fn ReceiveActivate() {
        Launch(Burn());
        Launch(Mark());
    }

    async fn Burn() {
        let applied = ApplyEffect("Burn") ?? return;
        let effect = applied.Effect;
        let gone = WaitEffectRemoved(effect);
        Expect(!gone.IsFinished() && gone.Removal() == AbilityEffectRemoval.None);
        await gone.Finished;
        let still = gone ?? return;
        Expect(still.Removal() == AbilityEffectRemoval.Expired && !still.WasCancelled());
        // 이미 없는 효과다.
        let late = WaitEffectRemoved(effect);
        Expect(late.IsFinished() && !late.WasCancelled() && late.Removal() == AbilityEffectRemoval.None);
    }

    async fn Mark() {
        let applied = ApplyEffect("Mark") ?? return;
        let effect = applied.Effect;
        let stacks = WaitEffectStacks(effect);
        _ = ApplyEffect("Mark");
        _ = ApplyEffect("Mark");
        Expect(stacks.Notice().OldStacks == 2 && stacks.Notice().Stacks == 3);
        await stacks.Next;
        let still = stacks ?? return;
        let notices = still.TakeNotices();
        Expect(notices.Count == 2 && notices[0]?.Kind == AbilityEffectEventKind.StacksChanged && notices[0]?.Stacks == 2);
        Expect(!still.IsFinished() && (AbilitySystem()?.RemoveEffect(effect) ?? false));
        // 효과가 사라지면 이룬 것으로 끝난다.
        Expect(still.IsFinished() && !still.WasCancelled() && still.TakeNotices().Count == 0);
    }
}

// --- 능력 ---

class Uses : Checker {
    override fn ReceiveActivate() {
        let dash = Tag("Ability.Dash");
        Launch(Follow(WaitAbilityStarted(dash, null, false, null, false), 1));
        Launch(Follow(WaitAbilityCommitted(null, null, null, false), 10));
        Launch(Follow(WaitAbilityEnded(Tag("Ability"), Tag("Ability.Attack.Heavy"), null, false), 100));
        Launch(Follow(WaitAbilityStarted(null, dash, false, null, true), 1000));
        Launch(Read());
    }

    async fn Read() {
        let dash = WaitAbilityEnded(Tag("Ability.Dash"), null, null, true);
        await dash.Finished;
        let still = dash ?? return;
        let use = still.Use();
        Expect(use.Cancelled && (AbilitySystem()?.HasAbility(use.Ability) ?? false));
        Expect(still.TakeUses().Count == 1 && !still.Use().Cancelled);
    }
}

// --- 입력과 상태 ---

class Buttons : Checker {
    override fn ReceiveActivate() {
        Launch(Follow(WaitInputPress(), 1));
        Launch(Follow(WaitInputHeld(), 10));
        Launch(Follow(WaitInputRelease(), 100));
        Launch(Follow(WaitConfirm(), 1000));
        Launch(Follow(WaitCancel(), 10000));
        Launch(Hold());
        Launch(Ask());
    }

    async fn Hold() {
        let press = WaitInputPress();
        await press.Finished;
        let release = WaitInputRelease();
        Expect(!release.IsFinished() && release.Seconds() < 0.001);
        await release.Finished;
        Expect((release?.Seconds() ?? 0.0) > 0.4);
    }

    async fn Ask() {
        let answer = WaitConfirm();
        Expect(answer.Answer() == ConfirmAnswer.Cancelled);
        await answer.Finished;
        Expect((answer?.Answer() ?? ConfirmAnswer.Cancelled) == ConfirmAnswer.Confirmed);
    }
}

class States : Checker {
    override fn ReceiveActivate() {
        Launch(Change());
    }

    async fn Change() {
        let aim = StartState("Aim", true);
        let hold = StartState("Hold", false);
        Expect(!aim.IsFinished() && !hold.IsFinished());
        Expect(EndState("Aim") == 1 && aim.IsFinished() && aim.Reason() == AbilityStateEnd.Ended && !hold.IsFinished());
        // 다음 상태가 앞의 것을 끝낸다.
        let fire = StartState("Fire", true);
        Expect(hold.IsFinished() && hold.Reason() == AbilityStateEnd.Ended && !hold.WasCancelled());
        await hold.Finished;
        Expect(!(fire?.IsFinished() ?? true) && (fire?.Reason() ?? AbilityStateEnd.Ended) == AbilityStateEnd.Interrupted);
    }
}

// --- 끝 ---

class Stops : Checker {
    override fn ReceiveActivate() {
        let delay = WaitDelay(10.0);
        Expect(!delay.IsFinished() && !delay.WasCancelled());
        delay.Cancel();
        Expect(delay.IsFinished() && delay.WasCancelled());
        delay.Cancel();

        // 얻은 것이 있어도 그만둔 것이다. 얻은 것은 그대로 꺼낸다.
        let steps = Repeat(0.25, 3);
        steps.Cancel();
        Expect(steps.WasCancelled() && steps.TakeCount() == 1 && steps.TakeSteps().Count == 1);

        let state = StartState("Aim", true);
        state.Cancel();
        Expect(state.WasCancelled() && state.Reason() == AbilityStateEnd.Interrupted && EndState("Aim") == 0);

        End();
        let late = WaitDelay(0.25);
        Expect(late.IsFinished() && late.WasCancelled());
    }
}

// 시작하기 전이다.
class Early : Checker {
    override fn ReceiveGranted() {
        let early = WaitDelay(0.25);
        Expect(early.IsFinished() && early.WasCancelled());
    }
}

// 능력이 끝나도 듣는 쪽이다.
class Listener : Actor {
    var Wait: AbilityWait? = null;
    var State: AbilityStateWait? = null;
    var Nexts: int32 = 0;
    var Ends: int32 = 0;
    var Cancels: int32 = 0;
    var StateEnds: int32 = 0;
    var Quits: bool = false;

    on Wait.Next() {
        Nexts = Nexts + 1;
        if (Quits) {
            Wait?.Cancel();
        }
    }

    fn Take(waiting: AbilityWait, aiming: AbilityStateWait) {
        Wait = waiting;
        State = aiming;
    }

    on Wait.Finished() {
        Ends = Ends + 1;
        if (Wait?.WasCancelled() ?? false) {
            Cancels = Cancels + 1;
        }
    }

    on State.Finished() {
        // 능력이 끝나며 함께 끝난 상태는 이룬 것이고, 까닭도 안다.
        if (!(State?.WasCancelled() ?? true)) {
            StateEnds = StateEnds + 1;
            if (State?.Reason() == AbilityStateEnd.Interrupted) {
                StateEnds = StateEnds + 10;
            }
        }
    }
}

class Shares : Checker {
    var Other: Listener? = null;

    override fn ReceiveActivate() {
        if (let listener = Other) {
            listener.Take(WaitTagAdded(Tag("Team"), null, false), StartState("Aim", true));
        }
    }
}

class Keeps : Checker {
    var Kept: AbilityWait? = null;

    override fn ReceiveActivate() {
        Kept = WaitTagAdded(Tag("Team"), null, false);
    }
}

// --- 몸 ---

class Touches : Checker {
    var Enemy: Actor? = null;

    override fn ReceiveActivate() {
        let anyone = AbilityTargetFilter();
        Launch(Follow(WaitOverlapBegin(null, anyone, false), 1));
        Launch(Follow(WaitOverlapEnd(null, anyone, false), 10));
        Launch(Follow(WaitHit(null, anyone, false), 100));
        var enemies = AbilityTargetFilter();
        enemies.Reversed = true;
        // 거꾸로 거르면 아무도 맞지 않는다.
        Launch(Follow(WaitOverlapBegin(null, enemies, false), 1000));
        Launch(Read(WaitOverlapBegin(null, anyone, true)));
        Launch(Read(WaitHit(null, anyone, true)));
    }

    async fn Read(touch: AbilityTouchWait) {
        Expect(touch.Hit() == null);
        await touch.Finished;
        let still = touch ?? return;
        let struck = still.Hit() ?? return;
        Expect(struck.HitActor == Enemy && struck.HitComponent != null);
        Expect(still.TakeHits().Count == 1 && still.Hit() == null);
    }
}

class Moves : Checker {
    override fn ReceiveActivate() {
        Launch(Follow(WaitMovementMode(MovementMode.Flying, true), 1));
        Launch(Follow(WaitMovementModeChange(false), 10));
        Launch(Read());
    }

    async fn Read() {
        let change = WaitMovementModeChange(true);
        Expect(change.Change().Previous == MovementMode.None && change.Change().Now == MovementMode.None);
        await change.Finished;
        let still = change ?? return;
        let mode = still.Change();
        Expect(mode.Previous == MovementMode.Flying && mode.Now == MovementMode.Custom && mode.NowCustom == 3);
        Expect(still.TakeChanges().Count == 1 && still.Change().Now == MovementMode.None);
    }
}

class Speeds : Checker {
    override fn ReceiveActivate() {
        Launch(Follow(WaitVelocity(vec3(0.0, 0.0, 5.0), 10.0, false), 1));
        Launch(Follow(WaitVelocity(vec3(0.0, 0.0, 0.0), 10.0, false), 10));
    }
}

class Goes : Checker {
    var Curve: Soft<CurveAsset>? = null;

    override fn ReceiveActivate() {
        Launch(Follow(MoveToLocation(vec3(100.0, 0.0, 0.0), 1.0, Curve), 1));
        Launch(Arrive(MoveToLocation(vec3(100.0, 0.0, 0.0), 1.0, Curve)));
    }

    async fn Arrive(move: AbilityMoveWait) {
        Expect(!move.HasArrived());
        await move.Finished;
        Expect(move?.HasArrived() ?? false);
    }
}
)spark";

constexpr StringView WaitNames[] = {"Checker",
                                    "Checker.Checks",
                                    "Checker.Failed",
                                    "Checker.Heard",
                                    "Checker.Ended",
                                    "Times",
                                    "Bursts",
                                    "Hears",
                                    "Hears.Victim",
                                    "Instants",
                                    "Samples",
                                    "Counts",
                                    "Hoards",
                                    "Tagged",
                                    "Numbers",
                                    "Numbers.Bare",
                                    "Affected",
                                    "Affected.Other",
                                    "Carries",
                                    "Uses",
                                    "Buttons",
                                    "States",
                                    "Stops",
                                    "Early",
                                    "Listener",
                                    "Listener.Wait",
                                    "Listener.State",
                                    "Listener.Nexts",
                                    "Listener.Ends",
                                    "Listener.Cancels",
                                    "Listener.StateEnds",
                                    "Listener.Quits",
                                    "Shares",
                                    "Shares.Other",
                                    "Keeps",
                                    "Keeps.Kept",
                                    "Touches",
                                    "Touches.Enemy",
                                    "Moves",
                                    "Speeds",
                                    "Goes",
                                    "Goes.Curve"};

constexpr NamedProgram WaitProgram{WaitText, WaitNames};

} // namespace

ScriptWaitScene::ScriptWaitScene(bool withPhysics) noexcept
    : ScriptAbilityScene(WaitProgram, withPhysics),
      AbilityBodies(static_cast<AbilityListScene&>(*this)),
      otherSystem(world.MakeWith<TestVitalsSet>()), other(world.Abilities(otherSystem).GetOwner()) {
    Frame();
}

AbilityEffectApplied ScriptWaitScene::ApplyTo(ObjectHandle system, ObjectHandle effect) noexcept {
    const auto spec =
        Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
    if (!spec) {
        platform::Fatal("Test effect spec could not be made");
    }

    const auto applied = Abilities().ApplyEffectTo(system, spec.Value());
    if (!applied) {
        platform::Fatal("Test effect could not be applied");
    }

    return applied.Value();
}

} // namespace rocks::ability_test
