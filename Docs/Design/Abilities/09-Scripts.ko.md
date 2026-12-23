# 능력 체계 — 9. 스크립트

[목차](README.ko.md)

AB7의 범위다. C++에서 되는 것은 대부분 Sparks에서도 된다. 안 되는 것은 9.6절에 있다.

## 9.1 능력

`Ability`는 `ScriptExtensible`이고 `ScriptWorldAccess`다. 재정의 함수는 6.2절의 것에 `Receive`를 붙인 이름이다.

```
class Fireball : Ability {
    // 정의의 parameters에 같은 이름이 있으면 그 값이다.
    var Speed: float = 1800.0;

    override fn ReceiveActivate(event: AbilityEvent?) {
        Launch(Cast());
    }

    async fn Cast() {
        let aim = WaitTargets(AimActor);
        await aim.Finished;
        if (!(aim?.IsConfirmed() ?? false) || !Commit()) {
            Cancel();
            return;
        }

        // 어느 길로 나가든 End나 Cancel을 부른다. 그냥 return하면 능력이 켜진 채 남는다.
        if (!ThrowBolt(aim)) {
            Cancel();
            return;
        }

        End();
    }

    override fn ReceiveEnd(cancelled: bool) { }
}
```

- Actor나 컴포넌트가 아닌 Sparks 객체에는 `on` 수명 hook이 없다. 그래서 재정의 함수를 쓴다. 재정의 함수는 바로 돌아와야 하므로 기다리는 일은 `Launch`로 시작한다.
- 능력이 끝나면 그 객체를 `this`로 기다리던 실행을 모두 취소한다(`CancelPendingScriptCalls`). `End()`를 부른 조각은 끝까지 돌고, 그 뒤에 또 기다리면 그것도 취소한다(6.8절). 끝난 뒤 남은 줄이 `ApplyEffect` 같은 것을 부르면 Warning 뒤 아무 일도 하지 않는다.
- 스크립트 안의 오류로 `ReceiveActivate`가 끝나면 능력을 취소한다. 오류 난 능력이 켜진 채 남아 다른 능력을 막지 않는다.
- 클래스를 다시 읽으면 도는 능력은 끝까지 가고, 필드는 Sparks 다시 읽기의 규칙으로 옮긴다. 조건을 묻는 객체는 새 본문을 쓴다.

## 9.2 기다리기

7.2절의 task마다 능력 함수 하나가 있고 `AbilityWait`(또는 결과를 가진 파생)을 준다. `InitStateWait`와 같은 모양이다.

- `Finished` event가 언제나 한 번 온다. 능력이 먼저 끝났으면 `WasCancelled()`가 참이다. 능력 자신이 기다리던 실행은 이미 취소돼 보지 못하지만, 다른 객체가 기다릴 수 있다. `InitStateWait`의 약속과 같다.
- 기다리기를 만드는 함수는 언제나 객체를 준다. 시작하지 못했으면(대상이 없음 등) Warning 뒤 다음 단계에 취소로 끝난다. 부르는 쪽이 `?? return`으로 빠져나가며 능력을 끝내지 않는 실수를 만들지 않는다.
- 바로 끝나는 기다리기도 다음 스크립트 단계에 알린다. `await` 앞에 끝나 놓치는 일이 없다.
- 여러 번 오는 것(`Repeat`, 계속 듣는 `WaitEvent`)은 `Next` event와 결과 함수를 쓴다.
- 결과는 `await` 직후에 읽는다. 그 뒤에는 객체가 사라졌을 수 있다. Sparks가 `T?`로 바꿔 이것을 강제한다.

## 9.3 수치

Sparks 클래스가 `AttributeSet`을 파생한다.

```
class WarriorSet : AttributeSet {
    var Rage: AttributeValue = AttributeValue(0.0);

    override fn ReceiveClampBase(attribute: AttributeId, value: float): float {
        return attribute == AttributeId.Of("Rage") ? Clamp(value, 0.0, 100.0) : value;
    }
}
```

- `AttributeValue` 필드가 수치다. 컴포넌트가 정본을 갖고 필드에 사본을 써 준다(ABD5). 스크립트에서 필드를 쓰면 다음에 덮인다. 컴파일러가 막을 길이 아직 없어, 개발 빌드에서는 정본과 다른 것을 보면 Error로 수치 이름을 말한다.
- hook은 재정의한 것만 부른다. 묶음을 만들 때 무엇을 재정의했는지 보아 두므로, 재정의하지 않은 수치의 합산은 스크립트를 부르지 않는다.
- `AttributeId`는 비교할 수 있는 작은 값이다. `Of("Rage")`는 상수로 접히지 않으므로 묶음의 `static let`에 두고 쓴다.

## 9.4 규칙과 계산

`ScriptEffectCondition`·`ScriptMagnitudeCalculation`·`ScriptEffectExecution`은 하위 객체이고 스크립트 클래스와 값 묶음을 고른다. StateTree의 스크립트 노드와 같다. 실행 객체는 컴포넌트마다 클래스별로 하나를 만들어 계속 쓴다. 상태를 남기지 않는 것이 규칙이다.

- `ReceiveCalculate(context): float`, `ReceiveCanApply(context): bool`, `ReceiveExecute(context, output)`.
- 스크립트 오류는 실패다. 크기면 적용이 거절되고, 실행이면 결과를 모두 버린다.
- 기다릴 수 없다. 기다리기를 시작하면 돌아온 뒤 취소한다.

## 9.5 부르는 쪽

- 컴포넌트의 함수와 event가 모두 스크립트에 보인다: `GiveAbility`, `TryActivateByTags`, `Preload(effect)`, `ApplyEffect(effect, level)`, `MakeSpec(effect, level)` → `AbilityEffectSpecBox`, `Attribute(...)`, `HasTag(...)`, `on Abilities.EffectApplied(...)`.
- 적용 값은 크고 복사 규칙이 있어(3.5절) 객체로 감싼다. `SetCallerValue(tag, value)`를 부르고 `ApplyTo(target)`한다. `ApplyTo`는 복사해 쓰므로 여러 번 부를 수 있다.
- 수치 감시는 `WatchAttribute(name)`이 주는 `AttributeWatchObject`의 `Changed(old, now)` event다.

## 9.6 안 되는 것

- 새 `EffectRule` 종류, `IAbilityCueSink`, 커스텀 질의 함수는 C++만이다.
- 예측(`@deterministic`)하는 능력은 AB9 뒤다.
