# 능력 체계 — 9. 스크립트

[목차](README.ko.md)

AB7의 범위다. C++에서 되는 것은 대부분 Sparks에서도 된다. 안 되는 것은 9.8절에 있다.

| 단계 | 내용 | 절 |
|---|---|---|
| AB7a | Sparks로 만드는 능력, 적용 값과 대상 목록 객체, `AbilityWorldSystem` | 9.1–9.3 |
| AB7b | 컴포넌트를 부르는 쪽과 event, 수치와 태그 감시 객체 | 9.4 |
| AB7c1 | 기다리기 | 9.5 |
| AB7c2 | 조준 기다리기와 조준 Actor의 필드 | 9.5 |
| AB7d | Sparks로 만드는 수치 묶음 | 9.6 |
| AB7e | 조건과 계산 | 9.7 |
| AB7f | Sparks로 만드는 `AbilityCueActor` | 9.7 |

## 9.1 능력

`Ability`가 그대로 스크립트의 기반이다(ABD16). UE처럼 게임의 C++ 능력 클래스를 Sparks가 파생할 수 있어야 하기 때문이다. 그 C++ 클래스에는 `ScriptExtensible`이 물려진다.

```
class Fireball : Ability {
    // 정의의 parameters에 같은 이름이 있으면 그 값이다.
    var Speed: float = 1800.0;

    override fn ReceiveActivate() {
        Launch(Cast());
    }

    async fn Cast() {
        let aim = WaitTargets<BoltAim>(TargetConfirm.Ask, 0.0, true);
        await aim.Finished;
        let targets = aim?.Targets();
        if (targets == null || !Commit()) {
            Cancel();
            return;
        }

        // 어느 길로 나가든 End나 Cancel을 부른다. 그냥 return하면 능력이 켜진 채 남는다.
        if (!ThrowBolt(targets)) {
            Cancel();
            return;
        }

        End();
    }

    override fn ReceiveEnd(cancelled: bool) { }
}
```

**재정의 함수.** 6.2절의 함수마다 하나다. 바로 돌아와야 하므로 기다리는 일은 `Launch`로 시작한다. Actor나 컴포넌트가 아닌 Sparks 객체에는 `on` 수명 hook이 없다.

| Sparks | C++ | 재정의하지 않았을 때 |
|---|---|---|
| `ReceiveActivate()` | `OnActivate` | 아래 |
| `ReceiveActivateFromEvent(eventData: AbilityScriptEvent)` | `OnActivate`(이벤트로 시작) | `ReceiveActivate` |
| `ReceiveEnd(cancelled: bool)` | `OnEnd` | 없음 |
| `ReceiveCanActivate(): Result<bool>` | `CanActivate` | 참 |
| `ReceiveCanActivateFromEvent(eventData): Result<bool>` | `CanActivate`(이벤트로 시작) | 참 |
| `ReceiveGranted()`·`ReceiveRemoved()` | `OnGranted`·`OnRemoved` | 없음 |
| `ReceiveAvatarSet()` | `OnAvatarSet` | 없음 |
| `ReceiveInputPressed()`·`ReceiveInputReleased()` | 같은 이름의 `On` 함수 | 없음 |
| `ReceivePrepareCost(spec: AbilityEffectSpecObject?): Result<void>`·`ReceivePrepareCooldown(spec)` | `PrepareCost`·`PrepareCooldown` | 그대로 |
| `ReceiveCanPayExtraCost(): Result<bool>`·`ReceivePayExtraCost()` | `CanPayExtraCost`·`PayExtraCost` | 참, 없음 |

- `Receive` 함수를 부르는 것은 C++ `On` 함수의 기본 본문이다. C++ 파생이 `OnActivate`를 재정의하고 기반을 부르지 않으면 그 클래스를 파생한 Sparks의 `ReceiveActivate`는 불리지 않는다. UE의 `ActivateAbility`와 같다.
- `OnActivate`는 순수 가상이 아니다. 시작을 받을 함수가 하나도 없으면 Warning을 남기고 능력을 취소한다. 이벤트로만 시작하는 능력(`ReceiveActivateFromEvent`만 있음)을 이벤트 없이 시작해도 같다. UE는 두 함수가 모두 있으면 이벤트로 시작해도 `ActivateAbility`만 부른다. Rocks는 이벤트 쪽을 부른다.
- `ReceiveCanActivateFromEvent`는 `ReceiveCanActivate`가 참일 때 이어서 묻는다(UE `ShouldAbilityRespondToEvent`). 거절하는 까닭은 `AddFailureReason(tag)`로 더한다. 묻는 동안에만 듣는다.
- 답을 돌려주는 함수가 오류로 끝나거나 `Error`를 돌려주면 거짓이나 실패다. 까닭을 능력 객체마다 한 번 Warning으로 남긴다. `CanActivate`는 `Rejected`, `CanPayExtraCost`는 `Cost`다.
- 스크립트 오류로 `ReceiveActivate`가 끝나면 능력을 취소한다. `SetCancelable(false)`였어도 그렇다. 오류 난 능력이 켜진 채 남아 다른 능력을 막지 않는다. 기다리다 깨어난 조각의 오류는 능력을 끝내지 않는다. 그 조각이 능력의 전부인지 알 수 없기 때문이다. 6.4절의 "끝나지 않는 능력" 알림이 그것을 말한다.

**만들기와 없애기.** Sparks 클래스면 `World::CreateScriptObject`로 만든다. `parameters`는 필드의 초기값을 정한 뒤, 첫 hook 앞에 쓴다. 컴포넌트의 강한 참조 배열에 넣는 것은 C++ 능력과 같다. 놓을 때는 `DestroyScriptObject`다. 스크립트 host가 없는 World(편집 World)에서는 만들지 못하고 능력을 뺀다.

- 스크립트를 다시 읽으면 도는 능력은 끝까지 가고, 필드는 Sparks 다시 읽기의 규칙으로 옮긴다. `parameters`를 쓰는 길은 클래스의 revision이 바뀌면 다음 객체를 만들 때 다시 잇는다. 이을 수 없으면 그 시작이 오류로 실패한다.

**끝낸 뒤.** 6.8절의 규칙을 이렇게 지킨다.

- `OnEnd`를 부르기 앞과 뒤에 그 객체를 `this`로 기다리던 실행을 모두 취소한다. `ReceiveEnd`가 시작한 것도 남지 않는다. `ReceiveGranted`에서 시작한 오래 도는 실행도 첫 끝에 취소된다. 그런 일은 몸 Actor나 컴포넌트에서 한다.
- 스크립트 안에서 끝났으면 그 스크립트 진입이 끝날 때 한 번 더 취소한다. 그때까지 같은 객체는 새로 시작하지 않고 `Deferred`다. 스크립트 안에서 `retrigger`로 다시 시작시킬 때도 그렇다. 자기 조각이 부른 것인지 가리지 않으므로 다른 객체의 스크립트가 시켜도 `Deferred`이고, 진입이 끝나면 바로 시작한다. 기다리는 시작 뒤에 온 `RemoveAbilityWhenEnded`는 그 시작을 앞지르지 않는다.
- 스크립트가 돌아올 때마다 다시 시작하는 능력은 한 프레임에 256번까지다. 넘으면 능력을 말하는 Error를 남기고 그 시작을 버린다. 6.3절의 한도는 스크립트가 돌아올 때마다 새로 세므로 이것을 막지 못한다.
- World에 `RunAfterScriptCall(run, context) → Result<bool>`과 `CancelAfterScriptCall(context)`를 더한다. 스크립트가 도는 중이면 가장 바깥 진입이 끝난 뒤 한 번 부르기로 하고 참이다. 돌고 있지 않으면 거짓이고 부르지 않는다.
- 끝난 뒤 남은 줄이 부르는 것은 C++와 같다. `PerActor`는 객체가 컴포넌트에 남아 있으므로 `ApplyEffect`가 듣는다. `PerExecution`은 객체를 놓은 뒤라 Warning 뒤 빈 값이다. `Commit()`은 둘 다 거짓이다. `End()`와 `Cancel()`은 조용하다.
- `ReceiveCanActivate`에서 기다리기를 시작하지 않는다. 답에 쓰이지 못하고, 시작을 거절해도 남아 있다가 그 객체가 다음에 끝날 때 취소된다.

**능력이 부르는 함수.** 6.2절의 것이다. Sparks 이름은 같고 다음이 다르다.

- `End()`와 `Cancel()`은 값이 없다. `SetCancelable(false)`여서 듣지 않은 `Cancel()`은 Warning이다.
- `Commit()`·`CommitCost()`·`CommitCooldown()`은 참과 거짓만 준다.
- 효과의 이름은 문자열이다: `ApplyEffect("Burn")`, `ApplyEffectTo(target, "Burn")`은 `AbilityEffectApplied?`이고 `ApplyEffectToTargets(targets, "Burn")`은 적용한 수다. 능력 체계가 없는 대상이면 로그 없이 빈 값이다. 벽에 맞은 것은 잘못이 아니기 때문이다. 다른 오류면 Warning 뒤 빈 값이나 0이다. 거절은 오류가 아니라 결과의 `Outcome`과 `Refusal`이다.
- `MakeEffectSpec("Burn")`은 `AbilityEffectSpecObject?`, `MakeTargets()`와 `FilterTargets(targets, filter)`는 `AbilityTargets?`다(9.2절).
- `SpawnActor<T>(at)`은 만든 Actor다. Sparks에서 클래스 이름은 값이 아니라 타입 인자다. 필드나 `parameters`에 담은 `Class<Actor>?`는 `SpawnActorOf(at, type)`으로 준다. `EndState(name)`과 `EndAllStates()`는 끝낸 수다.
- `AbilitySystem()`, `OwnerActor()`, `AvatarActor()`, `SourceObject()`는 없으면 null이다.
- 스크립트는 World의 객체만 받는다. C++이 에셋처럼 World 밖의 객체를 원본 객체(`SourceObject`)나 이벤트의 `OptionalObject`로 주면 스크립트에는 null로 보인다. 나머지 값은 그대로 받는다. 능력, 효과 문맥, 수치 hook, 연출 신호가 모두 같다.

**handle.** `AbilityHandle`, `AbilityEffectHandle`, `AbilityKitHandle`은 스크립트에 보이는 struct가 된다. 멤버는 보이지 않는다. 같은지는 `AbilityWorldSystem`의 `IsSameAbility(a, b)`, `IsSameEffect(a, b)`, `IsSameKit(a, b)`로 본다(Sparks에 엔진 struct의 `==`가 없다). 컴포넌트를 가리키는 멤버는 `ObjectHandle`이 아니라 `WeakObjectRef<Object>`다. 리플렉션이 옮길 수 있는 형식이어야 스크립트를 지나도 값이 남는다.

## 9.2 객체로 주는 값

적용 값과 대상 목록은 크고, 복사에 규칙이 있거나 어떤 struct든 담는다. 그래서 스크립트에는 객체로 준다(ABD17). 둘 다 추상 클래스 `AbilityScriptObject`의 파생이다.

- **수명.** 스크립트의 참조는 객체를 붙잡지 않는다. 능력이 도는 동안 그 능력의 함수가 만든 것은 그 시작이 끝날 때까지 산다. 그 밖의 것은 다음 프레임의 스크립트 단계까지 산다. World가 멈춘 동안에는 나이를 먹지 않는다. `Copy()`로 만든 것도 원본을 만든 능력을 따른다. 놓은 객체는 비어 있다. 비어 있는 객체의 함수는 Warning을 남기고 거짓이나 빈 값을 준다. 비었는지는 `IsUsable()`로 본다. 더 오래 쓰려면 `KeepWith(owner)`를 부른다. `owner`가 World에 있는 동안 산다. 투사체가 맞을 때 쓸 피해를 들고 가는 경우다: `spec.KeepWith(bolt)`. 여러 번 부르면 부른 것마다 붙잡는다. 같은 `owner`면 한 번이다. 자신에게는 맡기지 못한다.
- 붙잡는 곳은 `AbilityWorldSystem`이다. 프레임마다 사라진 `owner`의 것을 놓는다. World를 놓으면 모두 놓는다.

**`AbilityEffectSpecObject`.** `AbilityEffectSpec`(3.5절) 하나를 쥔다.

- `Level()`·`SetLevel(level)`, `SetCallerValue(tag, value)`·`SetCallerValueByName(name, value)`·`CallerValue(tag)`·`CallerValueByName(name)`, `SetDuration(seconds)`, `StackCount()`·`SetStackCount(count)`, `AddGrantedTag(tag)`·`AddAssetTag(tag)`. 고치는 것은 되면 참이다. 안 되면 Warning 뒤 거짓이다.
- 문맥: `Instigator()`·`Causer()`·`SourceObject()`, `SetCauser(actor)`·`SetSourceObject(object)`, `Hit()`·`SetHit(hit)`, `Origin()`·`SetOrigin(location)`. 맞은 곳은 `World.Physics`와 같은 `TraceHit`다. 일으킨 쪽(`Instigator`)은 고칠 수 없다. 원본 수치를 잡은 컴포넌트와 어긋나기 때문이다.
- `ApplyTo(target)`은 `AbilityEffectApplied?`, `ApplyToTargets(targets)`는 적용한 수다. 베껴 쓰므로 여러 번 부를 수 있다. `Copy()`는 따로 고칠 사본이다.
- `ReceivePrepareCost`와 `ReceivePrepareCooldown`이 받는 것은 엔진의 적용 값을 빌린 것이다. 그 함수가 돌아가면 비고, 비어 있는 객체의 함수는 Warning 뒤 아무 일도 하지 않는다. 빌린 것에는 `ApplyTo`와 `KeepWith`가 듣지 않는다.

**`AbilityTargets`.** `AbilityTargetData`(7.3절) 하나를 쥔다.

- `Count()`, `ActorsAt(index)`, `AllActors()`(겹치지 않게), `HasActor(actor)`, `LocationAt(index)`, `OriginAt(index)`, `HitAt(index)`. 범위 밖이면 빈 값이다.
- `AddActor(actor)`, `AddHit(hit)`, `AddLocation(origin, location)`, `Append(targets)`.
- 게임이 따로 만든 항목 형식(`Add<T>`)은 개수에 들고 자리와 Actor만 읽힌다. 그 형식의 필드는 C++만 읽는다.

**`AbilityScriptEvent`.** `AbilityEventData`(6.6절)의 스크립트 모양인 struct다. 필드는 `EventTag`, `Magnitude`, `Instigator`, `Target`, `OptionalObject`, `OptionalObject2`, `InstigatorTags`, `TargetTags`, `Targets`(`AbilityTargets?`)다. 태그 집합 둘은 비었으면 넣지 않은 것으로 본다. 받는 쪽이 보는 것도 보낸 쪽이 넣은 것이다. 이벤트의 효과 문맥은 스크립트에 주지 않는다.

## 9.3 `AbilityWorldSystem`

`World.System<AbilityWorldSystem>()`으로 얻는 `ScriptWorldSystem`이다. 컴포넌트를 아직 모르는 스크립트가 쓴다(UE `UAbilitySystemBlueprintLibrary`).

| 함수 | 내용 |
|---|---|
| `Find(object: Object?): AbilitySystemComponent?` | Actor나 컴포넌트에서 능력 컴포넌트를 찾는다(2.7절) |
| `SendEvent(target: Object?, eventData: AbilityScriptEvent): int32` | `SendAbilityEvent`. 시작한 능력의 수 |
| `MakeTargets(): AbilityTargets?` | 빈 대상 목록 |
| `IsSameAbility(a, b)`·`IsSameEffect(a, b)`·`IsSameKit(a, b)` | handle 비교 |
| `IsAbilitySet(ability)`·`IsEffectSet(effect)`·`IsKitSet(kit)` | 정해진 handle인지 |

`Abilities` 모듈은 `ScriptWorld`에 기댄다. `ModularGameplay`와 같다.

## 9.4 부르는 쪽

AB7b다. 컴포넌트의 함수가 스크립트에 그대로 보인다. UE가 Blueprint에 여는 것은 모두 있다.

```
class DashButton : ScriptableComponent {
    @edit var Health: AttributeRef;
    @edit var Dash: Soft<AbilityDefinition>;
    var System: AbilitySystemComponent?;
    var HealthWatch: AttributeWatch?;

    on Start() {
        System = World.System<AbilityWorldSystem>().Find(Owner);
        HealthWatch = System?.WatchAttribute(Health);
    }

    on HealthWatch.ValueChanged(old: float32, now: float32) { }

    on System.AbilityFailed(ability: AbilityHandle, definition: Soft<AbilityDefinition>?,
                            failure: AbilityFailure, reasons: TagSet) { }

    fn Press() {
        _ = System?.ActivateAbilityByDefinition(Dash);
    }
}
```

**공통 규칙.** 오류면 Warning을 남기고 거짓, 0, 빈 값을 준다. 게임의 사정으로 거절된 것은 오류가 아니다. 스크립트에 기본 인자가 없으므로 레벨은 늘 적는다. 개수와 쌓인 수는 `int32`이고, 0보다 작으면 `InvalidArgument`다.

| 묶음 | 함수 |
|---|---|
| Actor | `OwnerActor()`, `AvatarActor()`, `SetActors(owner, avatar): bool` |
| 수치 | `Attribute(attribute): AttributeValue?`, `AttributeWithTags(attribute, sourceTags, targetTags): float32?`, `SetAttributeBase(attribute, value): bool`, `ApplyToAttribute(attribute, op, magnitude): bool` |
| 수치 묶음 | `AddAttributeSet<T>(): T?`, `FindAttributeSet<T>(): T?`, `RemoveAttributeSet<T>(): bool` |
| 태그 | `HasTag(tag): bool`, `TagCount(tag): int32`, `OwnedTags(): TagSet`, `AddLooseTag(tag): bool`, `RemoveLooseTag(tag): bool` |
| 효과를 쓰기 | `Preload(effect): AbilityPreload?`, `MakeEffectSpec(effect, level): AbilityEffectSpecObject?`, `ApplyEffect(effect, level): AbilityEffectApplied?` |
| 효과를 지우기 | `RemoveEffect(effect): bool`, `RemoveEffectStacks(effect, stacks): bool`, `RemoveEffects(query): int32`, `RemoveEffectsWithTags(tags): int32` |
| 효과를 보기 | `ActiveEffects()`, `ActiveEffectsMatching(query)`: `Array<AbilityEffectHandle>`, `HasEffect(effect)`, `EffectAsset(effect)`, `EffectStackCount(effect)`, `EffectLevel(effect)`, `EffectRemaining(effect)`, `EffectDuration(effect)`, `EffectStart(effect)`, `IsEffectInhibited(effect)`, `EffectMagnitude(effect, attribute)`, `EffectInstigator(effect)`, `EffectCauser(effect)`, `EffectSourceObject(effect)` |
| 효과를 고치기 | `SetEffectDuration(effect, seconds)`, `AddEffectDuration(effect, seconds)`, `SetEffectLevel(effect, level)`, `SetEffectCallerValue(effect, tag, value)`, `SetEffectCallerValueByName(effect, name, value)`: `bool` |
| 능력을 주고 빼기 | `GiveAbility(definition, level): AbilityHandle?`, `GiveAbilityWith(definition, level, grant): AbilityHandle?`, `RemoveAbility(ability): bool`, `RemoveAbilityWhenEnded(ability): bool` |
| 한꺼번에 주고 빼기(11.2.1절) | `GiveKit(kit): AbilityKitHandle?`, `GiveKitFrom(kit, sourceObject): AbilityKitHandle?`, `RemoveKit(kit): bool`, `RemoveKitWhenEnded(kit): bool` |
| 받은 `AbilityKit` | `HasKit(kit): bool`, `IsKitReady(kit): bool`, `GivenKits(): Array<AbilityKitHandle>`, `FindKit(asset): AbilityKitHandle?`, `KitAsset(kit): Soft<AbilityKit>?` |
| 능력을 보기 | `GivenAbilities()`, `AbilitiesWithTags(tags)`: `Array<AbilityHandle>`, `FindAbility(definition): AbilityHandle?`, `HasAbility(ability)`, `IsAbilityActive(ability)`, `AbilityLevel(ability)`, `AbilityAsset(ability)`, `AbilityTags(ability)`, `AbilityObject(ability): Ability?`, `CooldownRemaining(ability): AbilityCooldownTime?` |
| 능력을 시작하기 | `ActivateAbility(ability)`, `ActivateAbilityFromEvent(ability, eventData)`, `ActivateAbilityByDefinition(definition)`: `AbilityActivationOutcome`, `ActivateAbilitiesByTags(tags): int32`, `SendEvent(eventData): int32`, `CanActivate(ability): AbilityFailure` |
| 능력을 막고 취소하기 | `CancelAbility(ability): int32`, `CancelAbilities(with, without): int32`, `BlockAbilities(tags)`, `UnblockAbilities(tags)`, `AreAbilitiesBlocked(tags)`, `SetActivationInhibited(inhibited)`, `IsActivationInhibited()`: `bool` |
| 입력과 확인 | `PressInput(tag)`, `ReleaseInput(tag)`, `BlockInput(tag)`, `UnblockInput(tag)`, `IsInputBlocked(tag)`, `SetAbilityInputTag(ability, tag)`, `BindPlayerInput(pawn)`, `UnbindInput()`: `bool`, `AbilityInputTag(ability): Tag?`, `Confirm(): int32`, `CancelTargeting(): int32` |
| 연출 | `MakeCue(): AbilityScriptCue`, `ExecuteCue(tag): bool`, `ExecuteCueWith(tag, cue): bool`, `AddCue(tag): AbilityCueHandle?`, `AddCueWith(tag, cue): AbilityCueHandle?`, `RemoveCue(cue): bool` |
| 저장(10.3절) | `SaveState(): AbilityStateData`, `RestoreState(state): AbilityRestore?`, `SavesWithWorld` |

- `AttributeWithTags`는 태그 조건이 있는 변경까지 넣어 센 값이다(UE `EvaluateAttributeValueWithTags`). 예: 언데드를 때릴 때의 공격력. `EffectDuration`은 처음부터 끝까지의 시간, `EffectMagnitude`는 효과가 그 수치를 바꾸는 크기다(UE `GetActiveGameplayEffectTotalDuration`, `GetGameplayEffectMagnitude`). 셋은 C++ 컴포넌트에도 더한다.
- 스크립트 안에서 시작시킨 능력이 그 진입이 끝난 뒤로 미뤄지면 `Deferred`다(9.1절). 그래서 `ActivateAbility`는 참과 거짓이 아니라 `AbilityActivationOutcome`을 준다. 거절된 까닭은 `AbilityFailed`로 오고, 묻기만 하려면 `CanActivate`다. 막는 것이 없으면 `None`이다. 물어보지 못한 오류면 Warning 뒤 `Rejected`다.
- `CancelAbilities`의 두 태그 집합은 비었으면 보지 않는다. 둘 다 비었으면 도는 능력을 모두 취소한다.
- `BindPlayerInput(pawn)`은 Actor를 받는다. Pawn이 아니면 Warning 뒤 거짓이다. `pawn`이 지금 플레이어의 입력을 받는 컴포넌트에 `inputMap`을 잇는다. 플레이어가 조종하기 전이면 받을 컴포넌트가 없어 Warning 뒤 거짓이다. 빙의할 때마다 부른다.
- 쓰는 값: `AbilityScriptGrant`(주는 물건, 더하는 태그, 입력 태그, 한 번 돌고 뺄지), `AbilityScriptEffectQuery`(효과, 수치, 태그 집합 셋, 일으킨 Actor, 준 객체, 모두 고를지), `AbilityScriptCue`(8.2절의 값). 각각 C++의 `AbilityGrantOptions`, `AbilityEffectQuery`, `AbilityCueParameters`에 해당하는 struct다. 질의의 태그 집합은 하나라도 가졌으면 맞는다. 고르는 칸이 모두 비면 아무것도 고르지 않는다. 모든 효과는 `MatchAll`을 켠다. `AbilityScriptCue`에는 물리 머티리얼이 없다. 표면은 `SurfaceType`으로 준다. UE의 태그 질의 식은 C++만이다.

**event.** 컴포넌트의 것이다. 알림(4.7절, 6.4절)이 일어난 순서로 온다. C++의 감시자가 그 자리에서 능력을 끝내거나 효과를 지워도 순서가 뒤집히지 않는다. 엔진의 일 가운데 일어난 것은 다음 스크립트 단계에 듣는다. 그때는 능력이나 효과가 이미 없을 수 있으므로 필요한 것을 인자로 준다.

| event | 때 |
|---|---|
| `AbilityGranted(ability, definition)`, `AbilityRemoved(ability, definition)` | 받아서 준비됨, 뺌 |
| `AbilityActivated(ability, definition)`, `AbilityCommitted(ability, definition)` | 시작, 비용을 냄 |
| `AbilityEnded(ability, definition, cancelled)` | 끝 |
| `AbilityFailed(ability, definition, failure, reasons)` | 시작하지 못함. `reasons`는 까닭의 태그 |
| `EffectApplied(notice)` | 이 컴포넌트에 붙거나 쌓였거나, 즉시 효과를 실행함 |
| `EffectAppliedToTarget(notice)` | 이 컴포넌트가 쓴 효과가 어딘가에 적용됨 |
| `EffectUpdated(notice)` | 쌓인 수, 시간, 억제가 바뀜. 주기 효과의 실행, 면역이 막은 것, 저장에서 복구한 것도 온다. `Kind`로 가른다 |
| `EffectRemoved(notice)` | 떨어짐. 까닭은 `Removal` |

- `AbilityEffectNotice`는 `Kind`, `Effect`, `EffectAsset`, `Target`, `Instigator`, `Causer`, `Level`, `OldStacks`, `Stacks`, `Inhibited`, `Removal`이다.
- 듣는 쪽이 없는 event는 값을 만들지 않는다.
- 컴포넌트가 World를 떠나며 끝나는 능력과 떨어지는 효과는 스크립트에 오지 않을 수 있다. 엔진이 파괴되는 객체의 event를 보내지 않는다.

**감시 객체.** 특정한 수치, 태그, 이벤트만 듣는다. 같은 것을 부르면 같은 객체이고, 컴포넌트가 World를 떠날 때까지 산다. 그래서 수명을 신경 쓰지 않고 HUD가 듣는다. 객체는 컴포넌트마다 감시하는 종류만큼만 있다.

| 만드는 함수 | 객체 | event | 함수 |
|---|---|---|---|
| `WatchAttribute(attribute)` | `AttributeWatch` | `ValueChanged(old, now)` | `Value()`, `BaseValue()`, `HasAttribute()` |
| `WatchTag(tag)` | `TagWatch` | `CountChanged(old, now)` | `Count()`, `IsPresent()` |
| `WatchEvent(tag, exact)` | `AbilityEventWatch` | `Received(eventData)` | |
| `Preload(effect)` | `AbilityPreload` | `Finished()` | `IsFinished()`, `IsReady()`, `Release()` |

- event 이름 `Changed`는 Sparks가 필드의 변화에 쓰는 이름이라 쓰지 못한다.
- `Finished`는 읽기가 끝날 때 한 번 온다. 이미 끝난 것을 다시 받았으면 오지 않는다. 기다리기 전에 `IsFinished()`를 본다. 읽지 못한 효과를 `Preload`에 또 넘기면 같은 객체로 다시 읽고, 끝나면 `Finished`가 또 온다. `Release()`는 읽어 둔 것을 놓는다. 다음 `Preload`는 새 객체다.

**수치를 글로 가리키기.** `AbilityWorldSystem`에 `MakeAttribute<T>(name: string): AttributeRef`를 더한다. T는 수치 묶음 클래스다(`MakeAttribute<WarriorSet>("Rage")`). 그런 수치가 없으면 Warning 뒤 빈 값이다. `IsAttributeSet(attribute)`, `IsSameAttribute(a, b)`, `AttributeName(attribute): string`도 둔다. 되풀이해 쓰는 수치는 `@edit var Health: AttributeRef`로 두고 에디터에서 고른다.

- `AttributeValue`의 `BaseValue`와 `CurrentValue`는 스크립트가 읽기만 한다. 수치는 `SetAttributeBase`와 `ApplyToAttribute`로 바꾼다.
- `AttributeRef`의 이름은 엔진 `Name`이다. 스크립트에는 보이지 않지만 값과 함께 옮긴다([ScriptRuntime](../ScriptRuntime/52-StructNames.ko.md) 39절).

## 9.5 기다리기

AB7c다. 조준(`WaitTargets`, `WaitTargetsWith`와 조준 Actor의 필드)은 AB7c2이고 나머지는 AB7c1이다. 7.2절의 task마다 `Ability`의 함수가 있고 `AbilityWait`나 그 파생을 준다. `Receive` 함수에서는 기다릴 수 없으므로 `Launch`로 시작한 `async fn`에서 쓴다.

```
class ChargedShot : Ability {
    override fn ReceiveActivate() { Launch(Charge()); }

    async fn Charge() {
        let release = WaitInputRelease();
        await release.Finished;
        let held = release?.Seconds() ?? 0.0;
        ...
        End();
    }
}

class Thorns : Ability {
    override fn ReceiveActivate() { Launch(Listen()); }

    async fn Listen() {
        var hits: AbilityEventWait? = WaitEvent(Tag("Event.Hit"), false, null, false);
        while (true) {
            let wait = hits ?? return;
            await wait.Next;
            let heard = hits ?? return;
            for (hit in heard.TakeEvents()) { ... }
        }
    }
}
```

**공통 규칙.**

- `Finished`는 언제나 한 번 온다. 기다리던 것이 이루어졌거나, 그만두었거나(`Cancel()`), 능력이 끝났거나, 시작하지 못한 것이다. 뒤의 셋은 `WasCancelled()`가 참이다. 자세한 것은 아래에 있다. 능력 자신이 기다리던 실행은 능력과 함께 취소되므로 보지 못하고, 다른 객체는 볼 수 있다.
- `Next`는 새 결과가 있거나 끝난 프레임에 한 번 온다. 계속 듣는 기다리기의 것이다. 결과가 한 프레임에 여럿이면 `Take…`가 모두 준다. 한 번 듣는 것도 `Next` 뒤에 `Finished`가 온다.
- 둘 다 다음 스크립트 단계에 보낸다. 이미 이루어진 것도 그렇다. 그래서 만들자마자 `await`하면 놓치지 않는다. 다른 것을 먼저 기다렸으면 `IsFinished()`를 본다. World가 멈춘 동안에는 보내지 않는다. 디버그 단일 스텝 프레임에는 보낸다.
- 만드는 함수는 null이 아닌 객체를 준다(`ScriptNonNull`). 부르는 쪽이 `?? return`으로 빠져나가며 능력을 끝내지 않는 실수를 만들지 않는다. 시작하지 못했으면 Warning을 남기고 취소로 끝난 객체를 준다. 도는 능력이 아닌 때, 없는 대상, 잘못된 값이 그렇다. 객체를 만들 메모리도 없거나 World가 끝나는 중이면 스크립트의 실행 오류다.
- 결과는 `Finished`를 기다린 직후에 읽는다. 끝난 객체는 다음 스크립트 단계까지 산다. 끝나지 않은 것은 능력이 끝날 때까지 산다. 다른 것을 기다리고 온 사이에 객체가 null이 되었으면 이미 끝난 것이다.
- 결과를 읽는 함수는 두 가지다. `Event()`처럼 하나를 주는 것은 아직 꺼내지 않은 결과 가운데 마지막 것이다. 없으면 빈 값이다. `TakeEvents()`처럼 목록을 주는 것은 지난번에 꺼낸 뒤의 모든 결과이고, 꺼내면 비운다. 꺼내지 않고 `AbilityWait::MaxResults`(256)개를 넘기면 오래된 것부터 버리고 기다리기마다 한 번 Warning을 남긴다.
- 값이 없는 기다리기는 `TakeCount()`가 지난번 뒤에 이루어진 수를 준다. 모든 기다리기에 있다.
- 이벤트의 대상 목록은 읽을 때 만든다. 한 번 듣는 기다리기의 것은 능력의 이번 시작이 끝날 때까지, 계속 듣는 것은 다음 스크립트 단계까지 산다. 능력의 이번 시작이 끝난 뒤에 읽은 것도 다음 단계까지다. 더 오래 쓰려면 `KeepWith`를 부른다.
- `WasCancelled()`는 기다리던 것을 얻지 못했다는 뜻이다.
  - 한 번 듣는 것은 결과를 하나도 얻지 못하고 끝났으면 참이다. 능력이 끝나며 함께 끝난 `StartState`는 끝난 까닭을 얻었으므로 거짓이고, `Reason()`이 `Interrupted`일 수 있다. `MoveToLocation`이 갈 곳에 놓지 못하고 끝난 것도 거짓이고, `HasArrived()`로 안다.
  - 계속 듣는 것은 스스로 끝나지 않고 `Cancel()`이나 능력의 끝이 끝냈으면 참이다. 그때까지 얻은 결과는 그대로 꺼낸다. 들을 것이 없어져 스스로 끝난 것은 거짓이다. `Repeat`가 수를 채웠거나, `WaitEffectStacks`의 효과가 사라졌거나, `WaitVelocity`가 재던 이동 컴포넌트가 사라진 것이다.
- 크기 계산과 `ReceiveCanActivate` 안에서는 `Cancel()`이 듣지 않고 Warning을 남긴다. 이 함수들은 게임의 상태를 바꾸지 않는다(9.1절).
- `target`이 null이면 능력을 가진 쪽이다. `once`가 거짓이면 능력이 끝나거나, `Cancel()`하거나, 들을 것이 없어질 때까지 듣는다.

| 함수(`Ability`) | 객체와 결과 |
|---|---|
| `WaitDelay(seconds)` | `AbilityWait` |
| `Repeat(interval, count)` | `AbilityRepeatWait`: `Index()`, `IsLast()`, `TakeSteps(): Array<RepeatStep>` |
| `WaitEvent(tag, exact, target, once)` | `AbilityEventWait`: `Event()`, `TakeEvents(): Array<AbilityScriptEvent>` |
| `WaitTagAdded(tag, target, once)`, `WaitTagRemoved(tag, target, once)` | `AbilityWait` |
| `WaitTagCount(tag, target)` | `AbilityTagCountWait`: `Count()`, `TakeCounts(): Array<int32>` |
| `WaitTagsMatch(required, ignored, target, once)`, `WaitTagsFail(…)` | `AbilityWait`. `required`를 모두 가졌고 `ignored`를 하나도 갖지 않은 것이 맞는 것이다 |
| `WaitAttributeChange(attribute, target, once)` | `AbilityAttributeWait`: `Old()`, `Now()`, `TakeChanges(): Array<AttributeChange>` |
| `WaitAttribute(attribute, until, value, target, once)`, `WaitAttributeRatio(numerator, denominator, until, ratio, target, once)` | `AbilityWait`. `until`은 `AttributeComparison` |
| `WaitEffectReceived(query, periodic, target, once)`, `WaitEffectGiven(…)`, `WaitEffectBlocked(query, target, once)` | `AbilityEffectWait`: `Notice()`, `TakeNotices(): Array<AbilityEffectNotice>` |
| `WaitEffectStacks(effect)` | `AbilityEffectWait`. 효과가 사라지면 끝난다 |
| `WaitEffectRemoved(effect)` | `AbilityEffectRemovedWait`: `Removal()` |
| `WaitAbilityStarted(with, without, includeTriggered, target, once)`, `WaitAbilityCommitted(with, without, target, once)`, `WaitAbilityEnded(…)` | `AbilityUseWait`: `Use()`, `TakeUses(): Array<AbilityUse>`. `AbilityUse`는 `Ability`, `Definition`, `Cancelled` |
| `WaitInputPress()`, `WaitInputHeld()`, `WaitInputRelease()` | `AbilityInputWait`: `Seconds()` |
| `WaitConfirm()`, `WaitCancel()` | `AbilityConfirmWait`: `Answer(): ConfirmAnswer` |
| `StartState(state, endCurrent)` | `AbilityStateWait`: `Reason(): AbilityStateEnd` |
| `WaitOverlapBegin(component, filter, once)`, `WaitOverlapEnd(…)`, `WaitHit(…)` | `AbilityTouchWait`: `Hit(): TraceHit?`, `TakeHits(): Array<TraceHit>` |
| `WaitMovementMode(mode, once)`, `WaitMovementModeChange(once)` | `AbilityMovementWait`: `Change()`, `TakeChanges(): Array<MovementModeChange>` |
| `WaitVelocity(direction, minimumSpeed, once)` | `AbilityWait` |
| `MoveToLocation(location, seconds, curve)` | `AbilityMoveWait`: `HasArrived()` |
| `WaitTargets<T>(confirm, seconds, once)`, `WaitTargetsOf(confirm, type, seconds, once)`, `WaitTargetsWith(actor, confirm, seconds, once)` | `AbilityTargetsWait`: `Answer(): TargetAnswer`, `Targets(): AbilityTargets?`, `TakeTargets(): Array<AbilityTargetChoice>`, `TargetActor(): AbilityTargetActor?` |

- `WaitEffect…`의 `query`가 비었으면 `InvalidArgument`로 취소된다. 모든 효과를 들으려면 `MatchAll`을 켠다. `RemoveEffects`와 같은 규칙이다(9.4절).
- `MoveToLocation`의 `curve`는 `Soft<CurveAsset>?`다. 실수 커브면 세 축에 같이, 벡터 커브면 축마다 쓴다. 미리 읽어 두어야 한다. 읽지 않았으면 `NotReady`로 취소된다. null이면 고르게 옮긴다.
- `AbilityWait`의 다른 함수: `IsFinished()`, `WasCancelled()`, `Cancel()`.

**조준(AB7c2).** 겨누고 고르는 규칙은 7.4절이다.

```
class FarAim : TargetTraceActor {
    on Awake() {
        MaxRange = 3000.0;
        NeedsHit = true;
        SetSource(null, "muzzle", vec3(0.0, 0.0, 0.0));
    }

    override fn ReceiveAcceptsTarget(actor: Actor?): Result<bool> {
        return actor != null && IsEnemy(actor);
    }
}

class Snipe : Ability {
    override fn ReceiveActivate() { Launch(Shoot()); }

    async fn Shoot() {
        let aim = WaitTargets<FarAim>(TargetConfirm.Ask, 5.0, true);
        await aim.Finished;
        if (let targets = aim?.Targets()) { _ = ApplyEffectToTargets(targets, "Damage"); }
        End();
    }
}
```

- 값을 채우는 길은 둘이다. Sparks 파생 클래스가 `on Awake`에서 필드를 정하고 `WaitTargets`에 넘기거나, `SpawnActor`로 만든 Actor에 값을 쓰고 `WaitTargetsWith`에 넘긴다. 앞의 것은 기다리기가 만들고 없앤다. 뒤의 것은 없애지 않으므로 여러 번 쓸 수 있고, 능력이 `RequestDestroy`로 없앤다.
- `type`은 `Class<AbilityTargetActor>?` 값이다. 필드에 담아 두고 상황마다 바꿔 넘길 수 있다. C++ 함수의 첫 인자가 클래스면 Sparks에서 타입 인자가 되어([SparksBinding](../SparksBinding.ko.md) B14) 값을 받지 못한다. 그래서 `confirm`이 앞이다.
- 답(`TargetAnswer`)은 `Cancelled`와 `TimedOut`도 결과다. 그래서 그때의 `WasCancelled()`는 거짓이고 `Answer()`로 안다. `WaitConfirm`과 같다. 답을 듣지 못하고 끝났으면 `WasCancelled()`가 참이고 `Answer()`는 `Cancelled`다. `once`가 거짓이면 취소나 시간이 끝낸 것도 마지막 답으로 들어온다.
- `Targets()`는 마지막 답이 `Chosen`일 때만 있다. 아무도 없는 빈 목록일 수 있다. 메모리가 모자라 대상을 담지 못했으면 Error를 남기고 null이다. 답은 그대로 `Chosen`이다. 부를 때마다 새 객체다. `AbilityTargetChoice`는 `Answer`와 `Targets`다.
- `TargetActor()`는 조준하는 동안의 조준 Actor다. 끝났으면 null이다.
- 조준 Actor의 필드를 연다. 이름은 C++ 필드의 첫 글자를 크게 쓴 것이다. `source`와 `collisionProfile`은 `SetSource(object, socket, offset)`과 `SetCollisionProfile(name)`으로 쓴다. `object`는 Actor나 `SceneComponent`이고 null이면 몸 Actor다. 다른 객체면 Warning을 남기고 그대로 둔다. 없는 프로필은 조준을 시작할 때 `NotFound`다.
- Sparks에는 클래스 이름으로 `Class` 값을 만드는 식이 없다. 그래서 `ReticleClass`와 `PlacedClass`는 `UseReticleClass<T>()`와 `UsePlacedClass<T>()`로 정한다. 필드에 담은 클래스는 그대로 넣는다.
- `previewMaterial`과 `blockedMaterial`은 열지 않는다. 스크립트가 쓰는 머티리얼 에셋 형식이 아직 없다. 에디터에서 정한 prefab을 만들어 `WaitTargetsWith`에 넘긴다.
- 읽는 함수: `IsTargeting()`, `Avatar()`, `TargetingAbility()`, `TargetingSystem()`, `Reticle()`, `TargetTraceActor`의 `Aim(): TraceHit`와 `HasHit()`, `TargetPlacementActor`의 `Preview()`. 부르는 함수: `SubmitTargets()`, `CancelTargets()`.
- 재정의하는 함수는 셋이다. C++ 가상 함수의 기본 본문이 부른다.
  - `ReceiveAim(): Actor?`는 겨눌 Actor를 찾는다. `AbilityTargetActor`를 바로 파생한 조준만 부른다. 돌려준 것이 거르기를 지나면 그것을 고르고, 가늠쇠도 거기에 놓는다. 엔진의 넷은 스스로 찾으므로 부르지 않는다.
  - `ReceiveAcceptsTarget(actor): Result<bool>`은 `AcceptsTarget`이다. 능력의 편, 체력 같은 조건을 넣는다. Actor가 없는 맞은 자리면 `actor`가 null이다.
  - `ReceiveCanConfirm(): Result<bool>`은 `CanConfirm`이다. 엔진 조준의 조건(`needsHit`, 설 자리)을 지난 다음에 묻는다. 프레임마다 여러 번 물을 수 있다.
  - 뒤의 둘이 오류로 끝나면 거짓으로 보고 조준마다 한 번 Warning을 남긴다.
- 가늠쇠(`TargetReticle`)도 파생할 수 있다. `SnapToActor`, `Facing`, `CanChoose()`, `TargetActor()`가 있고, `ReceiveAimChanged()`가 `OnAimChanged()`다.

**구현.**

- 기다리기 하나에 task 하나와 `detail::AbilityWaitRecord` 하나다. record는 객체를 붙잡고 능력의 `AbilityInstance`가 쥔다. task의 함수는 결과를 객체에 넣고 `detail::AbilityWaitBoard`에 올린다. task가 스스로 끝나거나 그만둔 것은 능력이 `OnGameplayTaskDeactivated`로 안다. 능력이 끝나며 끝낸 task는 이 함수가 오지 않으므로(UE와 같다) 끝내는 쪽(`AbilityList::EndTasks`)이 알린다.
- `AbilityWaitBoard`는 World마다 하나고 `AbilityWorldSystem`이 갖는다. `OnFrame`에서 올라온 것의 `Next`와 `Finished`를 보내고, 끝난 것은 다음 `OnFrame`까지 붙잡는다. 올릴 자리는 기다리기를 만들 때 잡아 두므로 알릴 때 할당이 실패하지 않는다. 결과를 넣다가 메모리가 모자라면 그 결과를 버리고 Warning을 남긴다. 끝나는 것은 그대로 알린다.
- 기다리지 않는 프레임에는 비용이 없다. 올라온 것만 본다.

## 9.6 수치

AB7d다. Sparks 클래스가 `AttributeSet`을 파생한다. UE에는 없다. UE의 묶음은 C++만 만든다.

```
class WarriorSet : AttributeSet {
    var Rage: AttributeValue = AttributeValue(BaseValue: 0.0);
    var MaxRage: AttributeValue = AttributeValue(BaseValue: 100.0);
    // 피해가 잠시 들르는 수치다.
    var Hurt: AttributeValue = AttributeValue();

    override fn ReceiveClampBase(attribute: AttributeRef, value: float32): Result<float32> {
        if (IsAttribute(attribute, "Rage")) {
            return Math.Clamp(value, 0.0, MaxRage.CurrentValue);
        }

        return value;
    }

    // 받은 피해만큼 분노가 찬다.
    override fn ReceiveEffectExecuted(execution: AttributeScriptExecution) {
        if (IsAttribute(execution.Attribute, "Hurt")) {
            let system = AbilitySystem() ?? return;
            _ = system.SetAttributeBase(Attribute("Hurt"), 0.0);
            _ = system.SetAttributeBase(Attribute("Rage"), Rage.BaseValue + execution.Now);
        }
    }
}
```

**필드.** `AttributeValue` 필드가 수치다. C++ 묶음을 파생하면 그 수치도 갖는다. 에셋과 컴포넌트에서 고르는 이름은 필드 이름이다. `AttributeValue(BaseValue: …)`로 처음 값을 적는다. `@edit`를 붙이면 에디터에 보인다. `let`으로 적으면 컴포넌트가 값을 쓸 수 없어 묶음을 붙이지 못하고 Error가 까닭을 말한다.

- 컴포넌트가 정본을 갖고 필드에 사본을 써 준다(ABD5). 스크립트는 읽기만 한다. 바꿀 때는 컴포넌트를 부른다. 컴파일러가 필드에 쓰는 것을 막지는 못한다. 그 수치가 다음에 바뀌어 컴포넌트가 필드에 쓸 때 정본과 다른 값을 보면 Error로 수치를 말하고 정본으로 덮는다. 그때까지는 스크립트가 쓴 틀린 값이 필드에 보인다.
- C++ 묶음의 수치도 필드에 `ScriptReadOnly`를 붙이면 `set.Health.CurrentValue`로 읽힌다.

**hook.** C++의 hook과 짝이다(2.3절). C++ 함수의 기본 본문이 부른다. C++ 파생이 재정의하고 기반을 부르지 않으면 Sparks의 것은 불리지 않는다. 9.1절과 같다. 재정의한 것만 부르므로 재정의하지 않은 묶음을 셈하는 데는 스크립트가 끼지 않는다.

| Sparks | C++ | 답하지 못하면 |
|---|---|---|
| `ReceiveClampBase(attribute: AttributeRef, value: float32): Result<float32>` | `ClampBase` | 자르지 않은 값 |
| `ReceiveClampCurrent(attribute, value): Result<float32>` | `ClampCurrent` | 자르지 않은 값 |
| `ReceiveBaseChanged(attribute, old: float32, now: float32)` | `OnBaseChanged` | 없음 |
| `ReceiveCurrentChanged(attribute, old, now)` | `OnCurrentChanged` | 없음 |
| `ReceiveCanExecute(execution: AttributeScriptExecution): Result<bool>` | `CanExecute` | 그 변경을 하지 않는다 |
| `ReceiveExecutionMagnitude(execution): Result<float32>` | `CanExecute`가 고친 `magnitude` | 그 변경을 하지 않는다 |
| `ReceiveEffectExecuted(execution)` | `OnEffectExecuted` | 없음 |
| `ReceiveStackRule(attribute): AttributeStackRule` | `StackRule` | `All` |

- 답하지 못한 까닭은 묶음의 함수마다 한 번 Warning으로 남긴다. 스크립트를 다시 읽으면 다시 알린다. 유한하지 않은 값을 돌려주면 C++ hook과 같이 Error다.
- 두 자르기와 `ReceiveStackRule`은 `const`다. 자기 필드에 쓰거나 무엇을 바꾸는 엔진 함수를 부르면 컴파일 오류다. 그래서 값을 세는 가운데 능력 체계를 바꾸려는 일은 생기지 않는다.
- `ReceiveCanExecute`가 참이면 이어서 `ReceiveExecutionMagnitude`를 묻는다. `AttributeScriptExecution`은 `Attribute`, `Op`, `Magnitude`, `Old`, `Now`, `Effect`, `EffectAsset`, `Instigator`, `Causer`, `SourceObject`, `Level`, `Stacks`다. `Old`와 `Now`는 바꾼 뒤의 `ReceiveEffectExecuted`에서만 뜻이 있다.

**묶음의 함수.**

- `Attribute(name): AttributeRef`는 이 묶음의 수치를 가리키는 값이다. `IsAttribute(attribute, name): bool`은 그 수치인지다. 이름은 ASCII 대소문자를 가리지 않는다. 이 묶음에 그 이름이 없으면 Warning을 남기고 비었거나 거짓이다.
- `AbilitySystem(): AbilitySystemComponent?`. 셋 다 묶음이 붙어 있는 동안만 듣는다. 묶음에는 `on Awake` 같은 수명 hook이 없다. 처음 값은 필드와 컴포넌트에 적는다.

**만들기와 없애기.** 능력의 객체와 같다(9.1절). `World::CreateScriptObject`로 만들고, 떼면 기다리던 실행을 취소한 뒤 `DestroyScriptObject`다. 스크립트 host가 없는 World에서는 `Unsupported`이고, 능력의 World 상태가 아직 없으면 `NotReady`다.

- 묶음 클래스에서도 `World`를 쓴다(`ScriptWorldAccess`). 시간과 시스템을 능력 클래스와 같이 읽는다.
- 스크립트를 다시 읽어도 붙은 묶음은 남고 값은 지킨다. 고친 hook은 바로 듣는다. `@formerly`로 이름만 바꾼 수치는 다음 hook부터 새 이름으로 찾는다. 더한 수치는 묶음을 다시 붙일 때 듣고, 그 전에 이름으로 찾으면 한 번 Warning이다. 없앴거나 다른 형식이 된 수치는 다음에 셀 때 Error를 남기고 앞의 값에 멈춘다. 다른 형식이 된 필드에는 쓰지 않는다.
- `AttributeValue`의 두 필드는 스크립트가 쓸 수 있는 값이 된다. 그래야 `AttributeValue(BaseValue: …)`로 만들 수 있다. 사본이라 고쳐도 컴포넌트에는 영향이 없다. `currentValue`의 `ReadOnly`는 뺀다. `Edit`가 아니므로 에디터에 보이지 않는 것은 같다.

**코드.** `Private/Script/AttributeScript.h`가 묻고 알리는 함수이고, `AttributeScriptFunctions`가 함수 id다. World마다 한 번 찾는다. `AttributeSetRecord`가 Sparks 클래스인지와 이미 알렸는지를 갖는다.

**시험.**

- 처음 값, `@edit` 필드의 `initial`, C++ 묶음을 파생한 Sparks 묶음, 겹치는 묶음의 거절, `let` 수치의 Error.
- hook마다: 부른 차례와 받은 값, 재정의하지 않은 것은 부르지 않음, 오류와 `Error`의 결과와 한 번뿐인 Warning, NaN.
- hook 안의 `SetAttributeBase`와 깊이 한도, 묶음을 붙이고 떼는 일의 거절.
- 스크립트가 필드에 쓴 것을 Error로 말하고 덮는다. 다음 셈부터는 조용하다.
- `Attribute`·`IsAttribute`: 대소문자, 없는 이름, 떨어진 묶음.
- 떼면 기다리던 실행이 취소된다. 다시 읽은 뒤의 값과 hook. 할당 실패.

## 9.7 조건, 계산, 연출 Actor

**조건과 계산(AB7e).** 효과 에셋의 직접 짠 조건(5.2절), 크기 계산(5.5절), 실행 계산(5.6절)을 Sparks로 쓴다. UE에서 블루프린트로 `UGameplayEffectCustomApplicationRequirement`, `UGameplayModMagnitudeCalculation`, `UGameplayEffectExecutionCalculation`을 파생하는 것과 같다.

| 에셋의 하위 객체 | 고르는 Sparks 클래스의 기반 | 재정의하는 함수 |
|---|---|---|
| `ScriptEffectCondition` | `EffectConditionScript` | `ReceiveCanApply(): Result<bool>` |
| `ScriptMagnitudeCalculation` | `EffectMagnitudeScript` | `ReceiveCalculate(): Result<float32>`(`const`) |
| `ScriptEffectExecution` | `EffectExecutionScript` | `ReceiveExecute(): Result<void>` |

```
// 공격력에서 방어력을 뺀 피해다. 에셋의 captures에 Power, Armor, Health가 있다.
class Strike : EffectExecutionScript {
    var Pierce: float32 = 0.0;

    override fn ReceiveExecute(): Result<void> {
        let power = Read("Power") ?? 0.0;
        let armor = (Read("Armor") ?? 0.0) * (1.0 - Pierce);
        AddCaptured("Health", AttributeOp.Add, -Math.Max(power - armor, 1.0));
        return;
    }
}
```

**에셋.** 하위 객체는 `scriptClass`와 `values`를 갖는다. `values`는 같은 이름의 필드에 쓰는 값 묶음이다. 능력 정의의 `parameters`(6.1절)와 같은 규칙이고 객체 참조는 담지 못한다. 계산 둘은 `captures`도 갖는다. 항목은 `EffectScriptCapture{name, attribute, side, snapshot}`이다. UE는 읽을 수치를 클래스의 기본값에 적지만, 여기서는 에셋을 읽을 때 스크립트를 돌리지 않으므로 에셋에 적는다. 같은 클래스를 여러 수치에 쓸 수도 있다.

- 데이터 오류(`RuleRejected`): 빈 클래스, 등록되지 않은 클래스, 다른 기반의 클래스, 추상 클래스, 클래스에 없는 이름의 값, 형식이 다른 값, 객체 참조, 이름이 비거나 겹치는 `captures`. 이름은 ASCII 대소문자를 가리지 않는다.
- 클래스의 필드만 고치면 이미 쿠킹한 효과를 다시 검사하지 않는다(3.6절의 스크립트 묶음과 같다). 게임이 사본을 만들 때 다시 검사하고 Error를 남긴다.

**부르는 동안의 함수.** 함수가 도는 동안만 듣는다. 밖에서 부르면 Warning 뒤 비었거나 0이다.

| 기반 | 함수 |
|---|---|
| 모두(`EffectScript`) | `Level`, `StackCount`, `CallerValue(tag)`, `CallerValueByName(name)`, `Target`, `Source`, `Instigator`, `Causer`, `SourceObject`, `Hit`, `Origin`, `SourceTags`, `TargetTags`, `SourceHasTag(tag)`, `TargetHasTag(tag)` |
| 조건 | `RandomFloat` |
| 계산(`EffectCalculationScript`) | `Read(name): float32?`, `ReadAs(name, value)`, `ReadUpTo(name, channel)`, `ReadTagged(name, value, sourceTag, targetTag)`, `CapturedAttribute(name): AttributeRef` |
| 실행 | `AddChange(attribute, op, magnitude)`, `AddCaptured(name, op, magnitude)`, `HandleStacks`, `HandleCues`, `ApplyLinks`, `Effect`, `RandomFloat` |

- `Read`는 지금 값이다. `ReadAs`의 `value`는 `AttributeCaptureValue`이고 `UpToChannel`은 `ReadUpTo`로 읽는다. 원본이나 대상에 그 수치가 없으면 null이다. `captures`에 없는 이름이면 Warning을 남기고 null이다. C++에서는 말하지 않은 수치를 읽으면 Fatal이지만 스크립트의 실수로 프로그램을 멈추지는 않는다.
- `ReadTagged`는 그 태그를 가진 효과가 준 변경만 더한다. 두 태그 가운데 null인 것은 보지 않는다.
- `AddChange`의 수치는 `AbilityWorldSystem.MakeAttribute<Set>("name")`이나 `AttributeRef` 필드에서 얻는다. 틀린 수치나 유한하지 않은 크기를 내면 5.6절처럼 실행 전체가 실패다.

**답하지 못하면.** 오류를 돌려주거나 함수가 중간에 멈추거나 재정의하지 않았으면 실패다. 조건이면 적용하지 않고, 크기면 적용을 `InvalidMagnitude`로 거절하고(붙은 뒤에는 앞의 크기), 실행이면 낸 것을 모두 버린다. 까닭은 규칙마다 한 번 Warning으로 남긴다. 스크립트를 다시 읽으면 다시 알린다.

Sparks는 짧은 동안 세 번 멈춘 객체를 격리해 더는 부르지 않는다. 규칙 객체는 모든 대상이 함께 쓰므로 그대로 두면 멀쩡한 대상까지 거절한다. 그래서 격리된 객체는 다음 부름에 새로 만든다. UE의 블루프린트에는 격리가 없어 오류가 나도 계속 부른다.

**객체.** World마다 규칙 하나에 객체 하나다. 처음 부를 때 `World::CreateScriptObject`로 만들고 `values`를 첫 함수 전에 쓴다. 같은 효과를 받는 모든 대상이 함께 쓴다. UE도 클래스 기본 객체 하나로 부른다.

- 그래서 필드에 남긴 것에 기대면 안 된다. 다음 부름은 다른 대상의 것일 수 있다. 크기 계산은 함수가 `const`라 컴파일러가 막는다.
- 효과의 사본을 아무도 쥐지 않으면 객체도 놓는다. 다음에 다른 객체를 만들 때와 World가 끝날 때 치운다.
- 스크립트를 다시 읽었으면 다음 부름에 새로 만든다. 함수 본문만 바뀌면 클래스의 revision은 그대로이므로 `World::ScriptRevision()`으로 알아챈다. 만들지 못하면 다시 읽을 때까지 시도하지 않는다. 메모리나 한 번에 만들 수 있는 수가 모자라서 못 만든 것은 다음에 다시 만들어 본다.
- 기다릴 수 없다. 기다리기를 시작하면 함수가 돌아온 뒤 취소한다.
- 실행 계산 안에서 능력 체계를 바꾸면 C++과 같이 `Busy`다.
- 효과 밖의 것에 기대는 크기(`DependsOn`)는 C++만 만든다. UE도 블루프린트에 열지 않았다.

**코드.** `Private/Script/EffectScriptSetup`이 에셋에서 읽은 것이고, `EffectScriptRunner`가 World의 객체 하나를 만들고 부른다. `EffectScriptStore`가 World마다 그것을 찾아 준다. `EffectScriptScope`가 부르는 동안 보이는 것이다.

**시험.**

- 데이터 오류마다 하나, 값 묶음이 첫 부름 전에 들어가는 것.
- 조건의 허락과 거절, 크기, 실행이 낸 변경과 쌓인 수, 신호, `links`.
- 읽기 다섯 함수, 없는 이름, 부르는 동안의 함수가 주는 값, 밖에서 부르는 함수.
- 오류·멈춤·재정의 없음의 결과와 한 번뿐인 Warning, NaN.
- 두 대상이 객체 하나를 쓰는 것, 사본을 놓은 뒤의 정리, 다시 읽기, World가 끝난 뒤, 할당 실패.

**연출 Actor(AB7f).** `AbilityCueActor`(8.7절)를 Sparks가 파생한다. UE에서 블루프린트로 `AGameplayCueNotify_Actor`를 파생하는 것과 같다. 만든 클래스는 연출 에셋의 `actor.type`에서 고른다.

| Sparks 함수 | 부르는 때 |
|---|---|
| `ReceiveCueStarted(target, cue)` | `OnCueStarted` |
| `ReceiveCueActive(target, cue)` | `OnCueActive` |
| `ReceiveCueExecuted(target, cue)` | `OnCueExecuted` |
| `ReceiveCueRemoved(target, cue)` | `OnCueRemoved` |
| `ReceiveRecycle(): Result<bool>` | `OnRecycle` |

```
// 맞을 때마다 깜박이는 방패다.
class ShieldCue : AbilityCueActor {
    var Strength: float32 = 0.0;

    override fn ReceiveCueActive(_: Actor?, cue: AbilityScriptCue) {
        Strength = cue.NormalizedMagnitude;
    }

    override fn ReceiveCueExecuted(_: Actor?, _: AbilityScriptCue) {
        Launch(Blink());
    }

    override fn ReceiveRecycle(): Result<bool> {
        Strength = 0.0;
        return true;
    }

    async fn Blink() {
        _ = SetActorHiddenInGame(true);
        await Delay(0.1, Clock.Game);
        _ = SetActorHiddenInGame(false);
    }
}
```

- `target`은 `Actor?`, `cue`는 신호를 보낼 때 쓰는 것과 같은 `AbilityScriptCue`다(9.4절). 물리 재질은 없고 표면 종류만 있다. `ReceiveCueRemoved`의 `target`이 null이면 `cue`도 비었다.
- `FinishCue()`를 부를 수 있다. 신호를 받는 함수는 기다릴 수 없으므로 시간이 걸리는 일은 `Launch`로 시작한다.
- C++ 가상 함수의 기본 본문이 부른다. `OnCueStarted`를 재정의한 C++ 클래스를 Sparks가 다시 파생하면 그 클래스가 부모의 본문을 불러야 한다.
- 다시 쓰는 것은 C++과 같다. `on Awake`와 `on Start`는 한 번, `on Enable`과 `on Disable`은 쓸 때마다다. 필드는 저절로 처음 값으로 돌아가지 않으므로 `ReceiveRecycle`에서 되돌린다. `on Disable`이 중간에 멈추면 기록만 남고 Actor는 그대로 모인다. 모을 때 기다리던 것은 모두 취소된다. 이미 꺼져 있던 Actor도 같다. 미리 만들어 둔 Actor가 `on Awake`에서 시작한 것도 취소된다.
- `on Start`가 기다리는 동안 모이면 그것도 취소되고, 다음에 쓸 때 처음부터 다시 돈다. 이때는 `ReceiveCueStarted`보다 먼저 온다. 그래서 `on Start`에서는 기다리지 않는 것이 좋다.
- `ReceiveRecycle`이 오류로 끝나거나 멈추면 되돌리지 못한 것이다. Warning을 남기고 모으지 않고 없앤다. 재정의하지 않으면 모은다.
- 격리된 Actor도 모으지 않는다. 다시 써도 아무 함수도 받지 않기 때문이다. 짧은 동안 세 번 멈추면 격리되고, `on Start`나 `on Enable`은 한 번만 멈춰도 격리된다. 모아 둔 동안 격리된 것은 꺼낼 때 없앤다. 켜져 있는 동안에는 신호가 꺼질 때까지 둔다.
- 스스로 끝내는 Actor(`finishesItself`)가 끝나 가는 동안 격리되거나 스크립트를 다시 읽으면 바로 끝낸다. 앞의 것은 아무 함수도 받지 못하고, 뒤의 것은 기다리던 것이 취소되어 `FinishCue()`를 부를 것이 없다. 격리되지 않고 한두 번 멈춰 `FinishCue()`를 놓친 것은 알아채지 못한다. 대상이 사라질 때까지 남는다. UE에서 `EndGameplayCue`를 부르지 않은 것과 같다. 시간이 정해진 연출은 `finishDelayMs`와 `executedLifeMs`로 끝내는 편이 안전하다.
- 스크립트를 다시 읽으면 쓰는 중인 것과 모아 둔 것 모두 World의 다른 Actor처럼 바뀐다. 기반 클래스가 바뀌어 새로 만든 Actor도 연출 체계가 이어서 쓴다(8.7절).
- 연출 에셋의 `type`은 에셋을 읽을 때 검사한다. 스크립트를 등록한 뒤에 읽으므로 Sparks 클래스도 찾는다. 스크립트를 돌리지 않는 World(편집 World)에서는 만들 수 없다.

**시험.**

- 신호 넷이 받은 대상과 값, `FinishCue`, 켠 채 대상이 사라졌을 때의 빈 값.
- 다시 쓸 때 필드가 남는 것과 되돌리는 것, 취소된 기다리기, 수명 함수의 횟수.
- `ReceiveRecycle`의 거짓·오류·멈춤, 격리된 Actor, 스스로 끝내는 Actor의 격리와 다시 읽기, 모아 둔 동안의 격리.
- 에셋을 원본으로 준 신호, 이미 꺼진 Actor의 기다리기.
- 미리 만든 Actor, 다시 읽기(본문만, 기반 바꿈).

## 9.8 안 되는 것

- 새 `EffectRule` 종류, `IAbilityCueSink`, 커스텀 질의 함수와 질의의 태그 식(`WaitTagsMatch`의 두 집합으로 쓸 수 없는 것), 게임이 만드는 task, 게임이 만든 대상 항목 형식의 필드, 이벤트의 효과 문맥은 C++만이다.
- 조준의 `CollectTargets`를 재정의해 Actor가 아닌 것을 고르는 일도 C++만이다. 능력이 스스로 찾은 것은 `MakeTargets()`로 담는다.
- Sparks가 `SpawnActor`로 만드는 Actor의 필드를 `Awake` 앞에 채우는 길은 없다. 만든 뒤에 채운다.
- 수치 hook이 받는 효과의 태그, 맞은 자리, 호출자가 정한 값은 C++만 읽는다. 스크립트는 `EffectAsset`과 `Instigator`로 가린다.
- 예측(`@deterministic`)하는 능력은 AB9 뒤다.
