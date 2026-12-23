# 능력 체계 — 6. 능력

[목차](README.ko.md)

AB4의 범위다. UE 원본은 `GA/Public/Abilities/GameplayAbility.h`, `GA/Private/Abilities/GameplayAbility.cpp`, `GA/Private/AbilitySystemComponent_Abilities.cpp`다.

## 6.1 `AbilityDefinition`

능력의 데이터다. `PrimaryDataAsset`이다(ABD2).

| 묶음 | 칸 |
|---|---|
| 행동 | `ability`(`ClassRef<Ability>`), `parameters`(값 묶음 — 같은 이름의 필드에 옮긴다), `effects`(이름 붙은 효과 목록 — 능력이 이름으로 적용한다) |
| 태그 | `abilityTags`, `cancelAbilities`, `blockAbilities`, `ownedTags`(도는 동안 소유자에 거는 태그) |
| 시작 조건 | `activation`(소유자의 `TagRequirements`), `source`·`target`(이벤트로 시작할 때 양쪽) |
| 값 | `cost`·`cooldown`(효과 에셋), `cooldownTags`(이번만 더하는 태그 — 대기 효과 하나를 여러 능력이 나눠 쓴다) |
| 시작 | `triggers`(6.6절), `input`(6.7절), `retrigger`(돌고 있을 때 다시 시작하면 끝내고 새로) |
| 방식 | `instancing`(`PerActor` 기본, `PerExecution`), `network`(10장) |

`effects`의 값은 뿌리 에셋의 실행 사본에 함께 들어간다. 그래서 능력이 시작할 때 에셋을 읽느라 기다리지 않는다. 능력 코드가 에셋을 직접 가리켜 적용할 수도 있지만, 그 에셋은 미리 읽어 두어야 한다.

## 6.2 `Ability`

행동이다. C++나 Sparks에서 파생한다. 컴포넌트를 바깥 객체로 갖는 World 객체다.

| 재정의 | 때 |
|---|---|
| `CanActivate(context) → bool` | 다른 조건이 모두 맞은 뒤 마지막으로. 상태를 바꾸면 안 된다 |
| `OnActivate(context)` | 시작 |
| `OnEnd(cancelled)` | 끝. 어떻게 끝나든 한 번 온다 |
| `OnGranted()`·`OnRemoved()` | 받을 때와 뺄 때 |
| `OnAvatarSet()` | 몸 Actor가 바뀔 때 |
| `OnInputPressed()`·`OnInputReleased()` | 도는 동안 입력(6.7절) |

- 부르는 함수: `Commit()`, `CommitCost()`, `CommitCooldown()`, `End()`, `Cancel()`, `ApplyEffect(name, target)`, `MakeEffectSpec(name)`, `RunAbility(tags)`, `OwnerActor()`·`AvatarActor()`, `Level()`, `SourceObject()`, `SetCancelable(bool)`, `SetBlocking(bool)`.
- `PerActor`는 받을 때 하나를 만들어 계속 쓴다. 필드가 다음 시작에도 남는다. `PerExecution`은 시작마다 새로 만들고 끝나면 없앤다. 조건을 묻는 데 쓸 객체 하나는 받을 때 만들어 둔다. UE는 이 자리에 클래스 기본값을 쓴다.
- 객체는 컴포넌트가 강한 참조로 갖는다. World가 끝나면 컴포넌트와 함께 끝난다.

## 6.3 부여

- `GiveAbility(definition, level, options) → Result<AbilityHandle>`. `options`는 `inputTag`, `sourceObject`, `dynamicTags`, `removeAfterActivation`이다. 권한이 있어야 한다.
- 처음 목록 `abilities`(Edit): `{ObjectRef<AbilityDefinition> ability, float level, Name inputTag}`. 컴포넌트의 `OnStart`에서 준다. 권한이 없는 쪽은 주지 않는다. 서버의 것이 복제된다.
- `RemoveAbility(handle, how)`: `Cancel`은 바로, `WhenEnded`는 돌고 있으면 끝난 뒤다.
- 능력을 시작·끝내는 가운데의 부여와 회수는 바깥 처리가 끝난 뒤에 한다. handle은 바로 준다. 그 사이 `FindAbility(handle)`은 비었다.
- 같은 정의를 두 번 줄 수 있다. 레벨과 원본 객체가 다른 무기 둘이 같은 능력을 줄 때다.

## 6.4 시작

`TryActivate(handle)`, `TryActivateByTags(tags)`, `TryActivateDefinition(definition)`이다. 순서는 UE와 같다.

1. 몸 Actor가 있고 이 쪽이 시작할 수 있는가(`Network`·`NotReady`).
2. 재사용 대기(`Cooldown`): 대기 효과가 주는 태그를 소유자가 하나라도 갖고 있으면 막힌다.
3. 비용(`Cost`): 비용 효과의 변경을 지금 값에 더해 0보다 작아지면 막힌다. 더하기 변경만 비용이 될 수 있다. UE는 다른 셈을 조용히 건너뛴다. Rocks는 데이터 오류다.
4. 태그(`TagsBlocked`·`TagsMissing`): 도는 능력이나 효과가 막은 태그, 소유자의 조건, 이벤트의 원본·대상 조건.
5. `CanActivate`(`Rejected`).

실패는 이유 태그를 단 `AbilityFailed{ability, reasons}`로 알린다. 태그는 `Ability.ActivateFail.*`이고 엔진이 정한다(ABD13). 게임은 `CanActivate`에서 자기 태그를 더할 수 있다. 화면이 "마나가 부족합니다"를 고르는 자리다.

시작하면 이 순서다.

1. `PerActor`가 돌고 있으면 `retrigger`일 때만 끝내고 이어 간다. 아니면 `AlreadyActive`다.
2. `ownedTags`를 건다. `blockAbilities`를 막고, `cancelAbilities`에 맞는 능력을 취소한다. 자기 자신은 취소하지 않는다.
3. `AbilityActivated`를 알리고 `OnActivate`를 부른다.

`OnActivate`가 끝나도 능력은 끝나지 않는다. `End()`나 `Cancel()`을 불러야 끝난다. `OnActivate`가 기다리는 것 하나 없이 돌아왔고 끝내지도 않았으면 개발 빌드에서 Warning을 한 번 남긴다. 끝내기를 잊은 능력은 다시 쓸 수 없게 되는데 까닭을 찾기 어렵다. C++의 task나 스크립트의 기다리기, 다른 능력을 막는 상시 능력(`passive` 칸)이 있으면 경고하지 않는다.

## 6.5 비용과 재사용 대기

`Commit()`은 대기와 비용을 다시 검사하고 대기 효과, 비용 효과의 순서로 자신에게 적용한다. 시작할 때 검사한 뒤 조준하는 동안 마나가 줄 수 있기 때문이다. 실패하면 거짓이고 아무것도 적용하지 않는다. 능력은 스스로 끝내야 한다.

- `cooldownTags`는 적용 값에 더하는 태그다. 검사도 같은 태그를 본다.
- 비용이 실패로 거절되는 일(크기 계산 실패)도 `Commit`의 실패다. 공짜로 나가지 않는다(ABD8).
- 남은 대기 시간은 `CooldownRemaining(handle) → {남은 시간, 전체}`다. 여러 효과가 걸렸으면 가장 늦게 끝나는 것이다.

## 6.6 스스로 시작 — `triggers`

항목은 `{AbilityTriggerKind kind, 태그}`다.

| 종류 | 하는 일 |
|---|---|
| `Event` | `SendEvent(target, tag, data)`가 오면 시작한다. 태그의 조상으로 적은 능력도 시작한다 |
| `TagAdded` | 소유자가 태그를 얻으면 시작한다 |
| `TagPresent` | 얻으면 시작하고, 잃으면 취소한다 |

`AbilityEventData`는 `{tag, magnitude, instigator, target, object, object2, context, instigatorTags, targetTags, targetData}`다. 도는 능력은 7장의 `WaitEvent`로 같은 이벤트를 기다린다.

## 6.7 입력

부여할 때 준 `inputTag`(예: `Input.Ability.Primary`)로 잇는다. UE의 입력 번호는 프로젝트마다 열거형을 만들어야 하고, UE 예제 Lyra도 태그로 바꿔 쓴다.

- `AbilityInputMap` 에셋: `{ObjectRef<InputAction> action, Name inputTag}`의 목록이다. 플레이어의 입력 컴포넌트에 `BindAbilityInput(map)`으로 잇는다.
- 정의의 `input.when`: `OnPressed`(누르면 시작), `WhileHeld`(누르는 동안 되풀이 시작), `None`(스스로 시작하지 않고 신호만 받음).
- 눌림과 뗌은 도는 능력의 `OnInputPressed`·`OnInputReleased`에 간다. 뗀 것은 시작 때 눌려 있던 능력에만 간다.
- 입력 처리는 프레임에 한 번, 입력 단계 뒤에 모아서 한다. 같은 프레임에 누르고 뗀 것도 둘 다 간다.
- `BlockInput(tag)`로 태그의 능력을 막는다. UE `BlockAbilityByInputID`다.

## 6.8 끝내기

`End()`와 `Cancel()`은 같은 길이다. `cancelled`만 다르다. `SetCancelable(false)`면 취소가 듣지 않는다. 다만 능력을 빼거나 컴포넌트가 떠날 때는 듣는다.

1. 다시 불러도 한 번만 한다.
2. 도는 task를 끝내고(`OwnerEnded`), 스크립트가 기다리던 것을 취소한다.
3. `OnEnd(cancelled)`를 부른다.
4. `ownedTags`와 막기를 풀고, 능력이 켠 연출 신호를 끈다.
5. `AbilityEnded{ability, cancelled}`를 알린다. `PerExecution` 객체를 없앤다. `removeAfterActivation`이나 `WhenEnded`로 미룬 회수를 한다.

UE는 `K2_OnEndAbility`를 task보다 먼저 부른다. 순서를 바꾼 까닭: `OnEnd`가 정리한 것을 뒤이어 끝나는 task의 통지가 다시 건드릴 수 있다.

`CancelAbilities(with, without, ignore)`는 태그로 여럿을 취소한다. 취소할 능력을 먼저 모은 뒤 끝낸다. 하나의 끝이 다른 능력을 시작해도 이번 취소에 들지 않는다.

## 6.9 진단

- 능력이 왜 시작하지 않았는지가 가장 흔한 물음이다. `ExplainActivation(handle, out)`이 조건마다 통과와 실패를 태그·수치 이름과 함께 한 줄씩 쓴다. 콘솔 명령(11장)이 이것을 쓴다.
- 실패는 `LogAbilities` Verbose다. 게임에서 흔한 일이라 Warning이 아니다.
