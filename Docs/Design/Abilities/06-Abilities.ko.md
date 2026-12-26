# 능력 체계 — 6. 능력

[목차](README.ko.md)

AB4의 범위다. UE 원본은 `GA/Public/Abilities/GameplayAbility.h`, `GA/Private/Abilities/GameplayAbility.cpp`, `GA/Private/AbilitySystemComponent_Abilities.cpp`다.

## 6.1 `AbilityDefinition`

능력의 데이터다. 효과처럼 `Asset`의 파생이다(ABD2).

| 묶음 | 칸 |
|---|---|
| 행동 | `ability`(`ClassRef<Ability>`), `parameters`(값 묶음 — 같은 이름의 필드에 옮긴다), `effects`(이름 붙은 효과 목록 — 능력이 이름으로 적용한다) |
| 태그 | `abilityTags`, `cancelAbilities`, `blockAbilities`, `ownedTags`(도는 동안 소유자에 거는 태그) |
| 시작 조건 | `activation`(소유자의 `TagRequirements`), `source`·`target`(이벤트로 시작할 때 양쪽) |
| 값 | `cost`·`cooldown`(효과 에셋), `cooldownTags`(대기 효과에 이번만 더하는 태그 — 대기 효과 하나를 여러 능력이 나눠 쓴다. 능력마다 다른 기간은 `PrepareCooldown`이 넣는다) |
| 시작 | `triggers`(6.6절), `inputStart`(6.7절), `retrigger`(돌고 있을 때 다시 시작하면 끝내고 새로) |
| 방식 | `instancing`(`PerActor` 기본, `PerExecution`), `network`(10장), `passive`(받자마자 시작하고 끝나지 않는 능력), `extraCues`(코드로 보내는 연출 태그 — 8.5절) |

칸은 듣는 단계에서 넣는다. AB4a는 `ability`, `parameters`, 태그 넷, `activation`, `instancing`, `retrigger`, `passive`다. AB4b는 `effects`, `cost`, `cooldown`, `cooldownTags`, AB4c1은 `source`, `target`, `triggers`, AB4d는 `inputStart`다. `extraCues`는 AB6f다. `network`는 AB9에 넣는다.

**실행 사본.** 효과와 같은 저장소(3.4절)가 `AbilityTemplateSet` 하나로 만들고 나눈다. 능력의 값은 `Ability()`에, 가리키는 효과는 `Effects()`에 있다. 도는 능력은 자기가 시작한 사본을 끝까지 쓴다.

**데이터 오류.** 클래스가 비었거나 `Ability` 자신이거나 추상이거나 `Ability`의 파생이 아니다. 클래스가 등록되지 않았다(빠진 모듈이나 스크립트). `parameters`의 이름이 그 클래스의 필드에 없거나 종류가 다르다. `parameters`가 객체를 가리킨다(에셋 객체와 World 객체는 Registry가 달라 서로 가리키지 못한다. 에셋은 soft 참조로 준다). 태그가 사전에 없다. `PerExecution`인데 `retrigger`가 켜졌다(시작마다 새 객체라 끝낼 것이 없다).

효과에 대한 데이터 오류도 있다. `effects`·`cost`·`cooldown`이 가리키는 효과를 읽지 못하거나 그것이 패키지의 대표 에셋이 아니다. `effects` 항목의 이름이 비었거나 겹치거나 효과가 비었다. 비용이 즉시 효과가 아니다. 비용의 변경이 더하기(`Add`)가 아니거나 비용에 실행 계산이 있다. 낼 수 있는지를 미리 셈할 수 없기 때문이다. 재사용 대기가 즉시 효과다. 대기 효과도 `cooldownTags`도 태그를 주지 않는다(ABD10). 대기 효과 없이 `cooldownTags`만 있다. 쌓는 대기 효과가 스스로 주지 않는 태그를 `cooldownTags`에 적었다. 같은 대기를 쓰는 다른 능력이 쌓으면 적용 값이 바뀌어(4.3절) 앞 능력의 태그가 사라지기 때문이다. 비용이나 대기에 확률 규칙이 있다. 효과 자신의 잘못은 그 효과를 쿠킹할 때 알린다. 사본을 만들 때는 함께 알린다. 효과만 고치면 정의의 쿠킹 키는 그대로라 정의를 다시 검사하지 않는다. 그때는 게임이 사본을 만들 때 Error를 남긴다.

쿠킹 처리기 `AbilityDefinitionCookProcessor`와 실행 사본 만들기가 같은 함수로 본다. 쿠킹 진단은 `InvalidAbilityDefinition`이다.

`effects`의 값은 뿌리 에셋의 실행 사본에 함께 들어간다. 그래서 능력이 시작할 때 에셋을 읽느라 기다리지 않는다. 능력 코드가 에셋을 직접 가리켜 적용할 수도 있지만, 그 에셋은 `Preload`로 미리 읽어 두어야 한다(3.4절).

## 6.2 `Ability`

행동이다. C++나 Sparks에서 파생한다. 컴포넌트가 만들고 갖는 World 객체다. Sparks로 만드는 법은 9.1절에 있다.

| 재정의 | 때 |
|---|---|
| `PrepareCost(spec)`·`PrepareCooldown(spec)` | 비용과 대기의 적용 값을 만들 때마다. 비용은 검사할 때도 부른다. 레벨이나 `CallerMagnitude`의 값을 넣는다. 상태를 바꾸면 안 된다 |
| `CanPayExtraCost() → bool` | 비용을 볼 때마다. 효과로 적을 수 없는 비용(탄약, 물건)을 낼 수 있는지 답한다. 상태를 바꾸면 안 된다 |
| `PayExtraCost()` | 비용을 낼 때. 위에서 답한 것을 낸다 |
| `CanActivate(context, reasons) → bool` | 다른 조건이 모두 맞은 뒤 마지막으로. 상태를 바꾸면 안 된다. 거절할 때 게임의 태그를 `reasons`에 더한다 |
| `OnActivate(context)` | 시작 |
| `OnEnd(cancelled)` | 끝. 어떻게 끝나든 한 번 온다 |
| `OnGranted()`·`OnRemoved()` | 받을 때와 뺄 때 |
| `OnAvatarSet()` | 몸 Actor가 바뀔 때 |
| `OnInputPressed()`·`OnInputReleased()` | 도는 동안 자기 입력을 누르고 뗄 때(6.7절) |

- 부르는 함수: `Commit()`, `CommitCost()`, `CommitCooldown()`, `End()`, `Cancel()`, `ApplyEffect(name)`(자신에게), `ApplyEffectTo(target, name)`(Actor나 컴포넌트), `MakeEffectSpec(name)`, `CooldownRemaining()`, `RunAbility(tags)`, `OwnerActor()`·`AvatarActor()`, `Level()`, `SourceObject()`, `SetCancelable(bool)`, `SetBlocking(bool)`, `IsInputHeld()`.
- `PerActor`는 받을 때 하나를 만들어 계속 쓴다. 필드가 다음 시작에도 남는다. `PerExecution`은 시작마다 새로 만들고 끝나면 없앤다. 조건을 묻는 데 쓸 객체 하나는 받을 때 만들어 둔다. UE는 이 자리에 클래스 기본값을 쓴다.
- 객체는 컴포넌트가 강한 참조로 갖는다. World가 끝나면 컴포넌트와 함께 끝난다.
- 만드는 차례는 생성자, `parameters` 쓰기, `OnGranted()`다. `PerExecution`의 `OnGranted`와 `OnRemoved`는 조건을 묻는 객체가 받고, 시작마다 만든 객체는 `OnActivate`와 `OnEnd`만 받는다. UE도 클래스 기본값이 받는다.
- 부르는 함수는 객체가 살아 있는 부여에 이어져 있을 때만 듣는다. 끝난 `PerExecution` 객체나 뺀 능력에서 부르면 아무 일도 하지 않고 `NotReady`를 준다. 돌지 않는 능력의 `End`와 `Cancel`도 같다. `SetCancelable(false)`인 능력의 `Cancel`은 `Unsupported`다. 객체의 메모리는 부르던 함수가 돌아온 뒤에 없앤다.
- `CanActivate`는 상태를 바꾸면 안 된다. 이 안에서 능력, 효과, 수치를 바꾸려 하면 `Busy`다. 막기, `SetActivationInhibited`, `SetActors`도 그렇다. 계산 안(5.5절)과 같은 장치다.

## 6.3 부여

- `GiveAbility(definition, level, options) → Result<AbilityHandle>`. `options`는 `sourceObject`, `dynamicTags`, `removeAfterActivation`, `inputTag`(6.7절)다. 권한이 있어야 한다. 이미 만든 실행 사본으로도 줄 수 있다.
- 처음 목록 `startingAbilities`(Edit): `{SoftObjectRef<AbilityDefinition> ability, float level, Tag inputTag}`. 등록될 때 읽기 시작하고 컴포넌트의 `OnStart`에서 준다. 처음 효과 `startingEffects`(Edit, `{SoftObjectRef<AbilityEffect> effect, float level}` — AB2d)도 같다. 권한이 없는 쪽은 주지 않는다. 서버의 것이 복제된다.
- 아직 읽지 않은 정의도 줄 수 있다. handle을 바로 주고 읽기를 시작한다. 그동안 시작하려 하면 `NotReady`로 실패한다. 준비되면 `Granted`를 알린다. 읽거나 만들지 못하면 Error를 남기고 능력을 빼며 `Removed`로 알린다. `Granted` 없이 `Removed`만 온다. 무기를 바로 집은 순간을 게임이 따로 다루지 않게 한다.
- `RemoveAbility(handle, how)`: `Cancel`은 바로, `WhenEnded`는 돌고 있으면 끝난 뒤다.
- 능력을 시작·끝내는 가운데의 부여와 회수는 바깥 처리가 끝난 뒤에 한다. handle은 바로 준다. 그 사이 `HasAbility(handle)`은 거짓이지만 `RemoveAbility`는 듣는다. 한 번에 하는 미룬 일이 1024개에 이르면 능력들이 서로를 끝없이 부르는 것으로 보고 Error를 남긴다. 그 일이 끝날 때까지 새 부여와 미루는 시작을 `CapacityExceeded`로 거절한다.
- `AbilityHandle`은 `{컴포넌트, serial}`이다. serial은 다시 쓰지 않는다. 뺀 능력의 handle은 `NotFound`다.
- `passive`는 받아서 준비되었을 때와 몸 Actor가 정해지거나 바뀌었을 때 시작을 시도한다. 조건이 맞지 않으면 다른 시작처럼 `Failed`만 알린다. 컴포넌트가 시작하기 전에 받은 것과 처음 목록의 것은 처음 효과를 걸고 처음 능력을 모두 받은 뒤에 시도한다. 끝나도 저절로 다시 시작하지 않는다.
- 부여는 권한이 있는 쪽만 한다. 없는 쪽에서는 `Unsupported`다. 그래서 회수와 시작도 권한이 있는 쪽에만 있다. 네트워크는 10장이 넓힌다.
- `WhenEnded`로 빼기로 한 능력은 도는 것이 끝날 때까지 새로 시작하지 않는다. 다시 시작시켜(`retrigger`) 앞의 것이 끝나는 가운데 빼기로 정해졌으면 새 시작은 `NotFound`다. `Activated`를 알리기 전에 정해졌으면 `Cancelled`로 거절한다. 알린 뒤면 시작한 것이라 `WhenEnded`는 끝까지 돌고, `Cancel`은 `OnActivate`를 부르지 않고 끝낸다.
- `removeAfterActivation`인 능력은 도는 동안 또 시작하면 `AlreadyActive`다. `retrigger`나 `PerExecution`이어도 같다. 한 번만 쓰는 것이 두 번 나가지 않는다.
- 같은 정의를 두 번 줄 수 있다. 레벨과 원본 객체가 다른 무기 둘이 같은 능력을 줄 때다.

## 6.4 시작

`TryActivate(handle)`, `TryActivateByTags(tags)`, `TryActivateDefinition(definition)`이다. 결과는 `Result<AbilityActivation{outcome, failure}>`이고 `outcome`은 `Started`, `Refused`, `Deferred`다. 게임의 사정으로 시작하지 않은 것은 오류가 아니라 `Refused`다. 태그로 부르면 태그를 모두 가진 능력을 받은 순서로 시작하고 시작한 수를 준다. 빈 집합이면 0이다. 데이터에서 태그가 빠졌다고 모든 능력이 나가지 않는다. 정의로 부르면 먼저 받은 하나다. 순서는 UE와 같다.

1. 사본이 준비됐고 몸 Actor가 있고 이 쪽이 시작할 수 있는가(`Network`·`NotReady`). `SetActivationInhibited(true)`면 `Inhibited`다. 컷신이나 메뉴에서 게임이 모든 시작을 막는 스위치다. 도는 능력은 두고 새 시작만 막는다.
2. 재사용 대기(`Cooldown`): 대기 효과가 주는 태그를 소유자가 하나라도 갖고 있으면 막힌다.
3. 비용(`Cost`): 비용 효과의 변경을 지금 값에 더해 0보다 작아지면 막힌다. 같은 수치의 변경이 여럿이면 합쳐서 본다. 합이 줄이는 것이 아니면 막지 않는다. 변경의 태그 조건에 맞지 않는 것은 세지 않는다. 이어서 능력의 `CanPayExtraCost`에 묻는다. 비용의 수치가 없거나 크기를 셈하지 못해도 막힌다. 마나가 없는 캐릭터가 공짜로 쓰지 않는다. 더하기 변경만 비용이 될 수 있다. UE는 다른 셈을 조용히 건너뛴다. Rocks는 데이터 오류다.
4. 태그(`TagsBlocked`·`TagsMissing`): 도는 능력이나 효과가 막은 태그, 소유자의 조건, 이벤트의 원본·대상 조건. 이어서 게임이 막은 입력(`InputBlocked` — 6.7절)을 본다.
5. `CanActivate`(`Rejected`).

화면의 버튼과 AI는 시작하지 않고 `CanActivate(handle) → Result<AbilityFailure>`로 묻는다(UE `CanActivateAbility`). 같은 조건을 같은 순서로 보고, 맞으면 `None`이다. 아무것도 알리지 않는다. 화면은 프레임마다 물으므로 비용의 크기를 셈하지 못한 까닭도 로그에 남기지 않는다. 시작할 때 남는다.

알림은 `WatchAbilities(function)` 하나다. `AbilityEvent{kind, ability, definition, failure, reasons, cancelled}`를 받고, `kind`는 `Granted`, `Removed`, `Activated`, `Committed`, `Failed`, `Ended`다. 효과의 `WatchEffects`(4.7절)와 같은 모양이고 바로 부른다.

실패는 이유 태그를 단 `Failed`로 알린다. 태그는 `Ability.ActivateFail.*`이고 엔진이 정한다(ABD13). C++는 열거형 `AbilityFailure`를 돌려받는다. `NotReady`, `NoAvatar`, `Network`, `Inhibited`, `AlreadyActive`, `Cooldown`, `Cost`, `TagsBlocked`, `TagsMissing`, `InputBlocked`, `Rejected`, `Cancelled`이고 태그의 끝 마디도 같은 이름이다. `Network`는 AB9에서 들어온다. 게임은 `CanActivate`에서 자기 태그를 더할 수 있다. 화면이 "마나가 부족합니다"를 고르는 자리다.

시작하면 이 순서다.

1. `PerActor`가 돌고 있으면 `retrigger`일 때만 끝내고(취소가 아니다) 이어 간다. `retrigger`가 아니면 위의 1번 조건 바로 뒤에 `AlreadyActive`로 막힌다. 까닭이 태그에 가려지지 않게 한다. `retrigger`여도 다른 조건은 앞의 것이 도는 채로 본다. 그래서 자신의 태그를 `blockAbilities`로 막는 능력은 `SetBlocking(false)`를 부른 뒤에만 다시 시작한다. 콤보가 다음 입력을 받는 때를 이렇게 정한다.
2. `ownedTags`를 건다. `blockAbilities`를 막고, `cancelAbilities`에 맞는 능력을 취소한다. 자기 자신은 취소하지 않는다.
3. `Activated`를 알리고 `OnActivate`를 부른다. 그 전에 다른 능력이나 효과가 이 능력을 끝냈으면 `OnActivate`도 `OnEnd`도 부르지 않는다. 건 태그와 막기를 풀고 결과는 실패 `Cancelled`다.

`OnActivate`와 `OnEnd`는 언제나 짝이다. `Activated`와 `Ended`도 짝이다. 그래서 2에서 끝났으면 `Failed`를, `Activated`를 받은 쪽이 끝냈으면 `Ended`를 알린다.

### 6.4a 막기와 취소

- 막기는 태그의 수를 센다. 능력 둘이 같은 태그를 막으면 둘 다 끝나야 풀린다. 막힌 태그가 `Ability.Attack`이면 `Ability.Attack.Heavy`인 능력도 막힌다. 막는 것은 시작뿐이고 도는 능력은 그대로다. 게임도 `BlockAbilities(tags)`와 `UnblockAbilities(tags)`로 막는다.
- `cancelAbilities`는 시작할 때 한 번 듣는다. 그 뒤에 시작한 능력은 취소하지 않는다.
- 조건은 `abilityTags`와 부여할 때 준 `dynamicTags`를 합친 것에 묻는다.
- `SetCancelable(false)`인 능력은 태그로도 취소되지 않는다. `SetBlocking(false)`는 도는 동안 자신의 `blockAbilities`를 푼다. 마무리 동작 가운데 다음 공격을 받아 주는 자리다.

### 6.4b 시작한 뒤

`OnActivate`가 끝나도 능력은 끝나지 않는다. `End()`나 `Cancel()`을 불러야 끝난다. 끝내기를 잊은 능력은 다시 쓸 수 없게 되는데 까닭을 찾기 어렵다. 엔진은 잊은 것과 일부러 켜 둔 것을 가를 수 없다. 스크립트가 `Launch`로 시작한 일은 `ReceiveActivate`가 돌아온 뒤에야 돌기 시작하고, 게임 자신의 event를 기다리는 능력은 task도 없다. 그래서 자동 경고는 두지 않는다. 대신 `AlreadyActive` 실패와 `game.abilities.dump`가 켜진 지 얼마나 됐고 무엇을 기다리는지(task의 목록) 말한다.

## 6.5 비용과 재사용 대기

`Commit()`은 대기와 비용을 다시 검사하고 대기 효과, 비용 효과의 순서로 자신에게 적용한다. 시작할 때 검사한 뒤 조준하는 동안 마나가 줄 수 있기 때문이다. 실패하면 거짓이고 아무것도 적용하지 않은 것과 같다. 능력은 스스로 끝내야 한다. 까닭은 `Commit(&failure)`로 받는다.

- 결과가 `Result`가 아니라 `bool`인 까닭: `if (!Commit())`만 쓰면 공짜로 나가지 않는다. 거절을 성공한 `Result`에 담으면 그 모양이 거절을 지나친다. 할당 실패 같은 오류는 Error를 남기고 거짓이다. 그때의 까닭은 `Rejected`다.
- `Commit()`이 되면 `Committed`를 알린다. `CommitCost()`와 `CommitCooldown()`은 하나만 검사하고 적용하며 알리지 않는다. 쏠 때 비용을 내고 끝날 때 대기를 거는 능력이 쓴다.
- `OnActivate`를 부른 뒤부터 `OnEnd`가 돌아올 때까지만 듣는다. 그 밖에서는 거짓이다. `OnEnd` 뒤에 태그가 풀리는 것을 들은 쪽이 불러도 거짓이다. `CanActivate`와 크기 계산 안에서도 거짓이다. 능력과 효과가 서로를 부르는 깊이의 한도(6.8절)에 이르러도 Error 뒤 거짓이다. `Committed`를 듣고 또 `Commit`하는 게임 코드가 끝없이 돌지 않게 한다.
- 대기가 있는 능력이 한 번 시작해 두 번 `Commit()`하면 둘째는 `Cooldown`으로 거짓이다. 비용만 있으면 부를 때마다 낸다.
- 둘 다 되거나 둘 다 안 된다. 먼저 두 적용 값을 만들고 크기와 기간을 셈하고, 면역과 규칙의 `CanApply`까지 둘 다 물어본 뒤에 적용한다. 물을 때마다 답이 바뀌는 확률 규칙은 비용과 대기에 둘 수 없다(3.6절).
- 그래도 비용이 거절될 수 있다. 대기 효과가 준 태그가 비용의 조건을 깨거나, 대기가 붙은 것을 들은 쪽이 마나를 쓴 경우다. 그래서 비용은 내기 바로 앞에 한 번 더 셈한다. 대기도 걸기 바로 앞에 한 번 더 본다. 낼 수 없으면 방금 붙인 대기를 떼고 Error로 두 에셋의 이름을 말한다. UE는 대기만 걸린 채 둔다.
- 대기가 붙은 것을 들은 쪽이 능력을 끝내도 비용까지 낸다. 그래서 `Committed`가 `Ended`보다 뒤에 올 수 있다. `PerExecution`의 객체는 끝나면서 놓으므로 나머지 비용을 물을 곳이 없다. 그때는 대기를 떼고 `Cancelled`로 거짓이다. 컴포넌트가 World를 떠났으면 거짓이다.
- 낼 수 있는지는 지금 값으로 보고, 내는 것은 바탕값에서 뺀다. UE와 같다. 잠깐 얹은 마나도 쓸 수 있다.
- 묶음의 `CanExecute`가 비용의 변경을 막으면 낸 것이다. "이 상태에서는 마나를 쓰지 않는다"를 게임이 이렇게 정한다. 막지 않았는데 쓰지 못한 것(할당 실패, 유한하지 않은 값)은 내지 못한 것이다. 대기를 떼고 거짓이다. 수치 둘을 쓰는 비용에서 하나만 쓰지 못했으면 다른 하나는 줄어든 채다. 앞의 변경을 되돌리면 hook이 받은 것과 어긋나기 때문이다.
- **효과로 적을 수 없는 비용.** 탄약이나 소모품처럼 수치가 아닌 비용은 `CanPayExtraCost`와 `PayExtraCost`를 재정의한다. 시작할 때와 낼 때 비용 효과를 본 바로 뒤에 묻고, 거짓이면 `Cost`다. 비용 효과를 낸 바로 뒤에 낸다. 비용 효과가 없어도 묻고 낸다. `CommitCost`도 그렇다. UE는 이 자리에 `CheckCost`와 `ApplyCost`를 재정의한다.
- 이미 걸린 대기를 줄이거나 늘리려면 그 효과의 기간을 고친다(4.4절). UE의 `ForceCooldown`에 해당하는 스위치는 두지 않는다.
- `cooldownTags`는 적용 값에 더하는 태그다. 검사도 같은 태그를 본다.
- 비용이 실패로 거절되는 일(크기 계산 실패)도 `Commit`의 실패다. 공짜로 나가지 않는다(ABD8).
- 남은 대기 시간은 `CooldownRemaining(handle) → Optional<AbilityCooldownTime{remaining, duration, endless}>`다. 대기가 아니면 비었다. 능력의 대기 태그를 준 효과 가운데 가장 늦게 끝나는 것이다. 끝이 없는 효과, 코드로 건 태그, 도는 능력의 `ownedTags`가 막고 있으면 `endless`다. 끝나는 효과가 함께 막고 있어도 그렇다.
- 능력이 만드는 적용 값은 모두 같은 문맥을 갖는다. 원본 객체는 능력을 준 물건이고, 문맥의 `ability`·`abilityDefinition`·`abilityLevel`이 능력을 가리킨다. 능력의 태그는 원본의 태그로 더한다(UE `ApplyAbilityTagsToGameplayEffectSpec`). 그래서 "화염 능력이 준 피해"를 변경의 태그 조건과 질의의 원본 태그가 고른다. 효과 자신의 태그는 아니다.
- `PrepareCost`·`PrepareCooldown`이 실패를 돌려주면 시작과 `CanActivate(handle)`은 그 오류로 실패하고, `Commit`은 Error를 남기고 거짓이다. `PrepareCooldown`은 낼 때만 부른다. 시작할 때는 태그만 보기 때문이다. UE는 이 자리에 `ApplyCost`·`ApplyCooldown`을 재정의한다. 그러면 검사와 적용이 서로 다른 값을 쓰기 쉽다.

## 6.6 스스로 시작 — `triggers`

항목은 `{AbilityTriggerKind kind, 태그}`다. 하나라도 맞으면 시작을 해 본다. 6.4절의 조건을 그대로 보고, 막히면 `Failed`를 알린다. 알림의 `cause`(`AbilityStartCause`)가 `Code`, `Passive`, `Event`, `TagAdded`, `TagPresent`, `Input` 가운데 무엇이 시작시켰는지 말한다. 플레이어가 누른 것이 아닌 실패를 화면에 띄우지 않으려면 이것을 본다.

| 종류 | 하는 일 |
|---|---|
| `Event` | 컴포넌트가 그 태그나 하위 태그의 이벤트를 받으면 시작한다 |
| `TagAdded` | 소유자가 없던 태그를 얻으면 시작한다 |
| `TagPresent` | 얻으면 시작하고, 잃으면 취소한다 |

**이벤트.** `AbilityEventData`는 `{tag, magnitude, instigator, target, object, object2, context, instigatorTags, targetTags, targetData}`다.

- `SendEvent(event) → Result<uint32>`는 이 컴포넌트에 보낸다. 반환은 시작한 능력의 수다. Actor에 보내려면 `SendAbilityEvent(world, actor, event)`를 쓴다. 능력 체계가 없는 Actor면 `NotFound`다. 태그가 없으면 `InvalidArgument`, 계산과 `CanActivate` 안이면 `Busy`다.
- 받는 능력을 먼저 고른 뒤 받은 순서로 시작한다. 맞는 항목이 여럿이어도 한 번이다. UE는 태그마다 찾아 이벤트 하나에 같은 능력을 두 번 시작시키기도 한다.
- 이벤트는 부르는 동안만 유효하다. 능력은 `AbilityActivationContext::event`로 `CanActivate`와 `OnActivate`에서 읽는다. 뒤에 쓰려면 `TryClone`으로 베낀다. 미룬 시작(6.8절)은 엔진이 베껴 둔다. 기다리는 동안 이벤트가 더 와도 첫 이벤트로 한 번 시작한다. 아직 읽고 있는 능력은 이벤트를 듣지 않는다. 문맥의 `custom`을 베낄 수 없으면 시작이 그 오류로 실패한다.
- 코드가 고른 능력 하나를 이벤트로 시작하려면 `TryActivate(handle, event)`를 부른다. `triggers`와 상관없다.
- 도는 능력은 7장의 `WaitEventTask`로 같은 이벤트를 기다린다. 이벤트로 시작하는 능력을 모두 시작한 뒤에 부른다.

**양쪽의 태그.** 정의의 `source`와 `target`은 이벤트를 받은 시작에서만 본다. 태그로 시작할 때는 상대가 없으므로 보지 않는다. `instigatorTags`를 주면 그것을, 주지 않으면 `instigator`의 지금 태그를 본다(2.7절의 길). `targetTags`도 같고, `target`이 비었으면 받는 컴포넌트의 태그를 본다. `instigator`가 비었으면 태그가 없는 것이다. UE는 보내는 쪽이 채우지 않으면 빈 태그로 본다. 그러면 채우는 것을 잊은 이벤트가 조용히 막히거나 통과한다. 막힌 까닭은 소유자의 조건과 같은 `TagsBlocked`와 `TagsMissing`이다.

**태그.** 소유자의 태그가 생기고 사라질 때만 본다. 수가 바뀌는 것은 상관없다. 효과의 태그 조건을 정리한 뒤, 태그의 감시자보다 먼저 처리한다. 능력이 시작하거나 끝나며 태그를 바꿨으면 효과를 한 번 더 정리한 뒤에 감시자를 부른다. 그래서 감시자는 능력과 효과가 모두 정리된 상태를 본다.

- 이벤트로 시작한 것과 같은 값을 받는다. `tag`는 항목의 태그, `magnitude`는 태그의 수, `instigator`와 `target`은 소유 Actor다.
- `TagPresent`인 능력은 받을 때 태그가 이미 있으면 바로 시작한다. 스스로 시작하는 능력(`passive`)과 같은 때다. UE는 시작하지 않아, 태그와 능력 가운데 무엇이 먼저 왔는지로 결과가 갈린다. `TagAdded`는 바뀌는 순간을 듣는 것이라 시작하지 않는다.
- `TagPresent`인 능력이 이미 돌고 있으면 태그를 얻어도 그대로 둔다. `Failed`도 없다. `TagPresent` 항목이 여럿이면 하나라도 가진 동안 돌고, 모두 잃어야 취소한다. 미룬 시작은 할 때가 되어 다시 본다. 가진 태그가 하나도 없거나 그사이 다른 길로 이미 돌고 있으면 시작하지 않는다. 태그를 기다리는 시작에 코드나 이벤트의 시작이 겹치면 뒤의 것으로 바꾼다. 태그를 잃었다고 부른 쪽이 시킨 시작이 사라지지 않는다.
- 컴포넌트가 시작하기 전에 생긴 태그는 처음부터 있던 태그와 같다. `TagAdded`는 듣지 않고, `TagPresent`는 컴포넌트가 시작할 때 시작한다.
- 잃을 때의 취소는 `SetCancelable(false)`인 능력에는 듣지 않는다. 막혀서 시작하지 못했거나 스스로 끝난 능력은 태그를 다시 얻을 때까지 시작하지 않는다. 다만 몸 Actor가 바뀌면 `passive`처럼 한 번 더 해 본다. `SetActivationInhibited`에 막혔던 것은 풀릴 때 다시 해 본다. `passive`도 같다. 컷신에서 걸린 독의 능력이 컷신이 끝나면 시작한다.
- 감시자들의 고리 때문에 남은 알림을 버릴 때도(2.5절) `TagPresent`는 버리지 않는다. 버린 태그를 듣는 능력을 지금 태그에 맞춘다. 얻은 것을 버렸을 때만 시작하고, 잃은 것만 버렸으면 취소할지만 본다. 다른 태그가 남아 있어도 스스로 끝난 능력을 다시 시작하지 않는다. 그 일로 바뀐 태그까지 16번 되풀이한다. 그래도 남으면 능력들이 서로의 태그를 끝없이 바꾸는 것이다. Error를 남기고 멈춘다. 그 능력은 그 태그가 다음에 바뀔 때까지 태그와 어긋날 수 있다. 버린 알림은 이때 모두 잊는다. `TagAdded`의 순간은 알림과 함께 버린다.
- 알림을 기다리는 태그는 아직 얻지 않은 것이다. 감시자 안에서 태그를 걸고 `TagAdded` 능력을 주면, 뒤에 그 알림이 와서 시작한다.
- 같은 처리 안에서 생겼다 사라진 태그는 알리지 않으므로(2.5절) 시작하지도 않는다.

**데이터 오류.** 항목의 태그가 비었거나 사전에 없다. 같은 태그를 두 번 적었다. `TagAdded`와 `TagPresent`에 한 태그와 그 조상을 함께 적었다. 태그 하나를 얻고 두 번 시작하기 때문이다. `TagAdded`나 `TagPresent`의 태그나 그 하위 태그가 자신의 `ownedTags`에 있다. 스스로 태그를 쥐어 끝나지 않거나, 시작이 또 시작을 부른다. 그 태그나 조상이 `activation.ignored`에 있다. 얻은 순간 스스로 막힌다. `passive`이면서 `TagPresent`다. 태그가 없을 때 도는지가 서로 어긋난다.

## 6.7 입력

부여할 때 준 `inputTag`(예: `Input.Ability.Primary`)로 잇는다. UE의 입력 번호는 프로젝트마다 열거형을 만들어야 하고, UE 예제 Lyra도 태그로 바꿔 쓴다.

예: 왼쪽 클릭 액션을 `Input.Ability.Primary`에 잇는다. 총을 들면 연사 능력을 이 태그로 받고, 활을 들면 당기기 능력을 같은 태그로 받는다. 입력 쪽은 바뀌지 않는다.

**누름과 뗌.** `PressInput(tag)`와 `ReleaseInput(tag)`을 짝으로 부른다. 부르는 자리에서 바로 처리한다. UE와 같다. 태그마다 누른 수를 세므로 버튼 둘을 한 태그에 이으면 하나라도 눌린 동안 눌린 것이다. 0에서 1이 될 때와 1에서 0이 될 때만 능력에 간다. 누르지 않은 것을 떼면 아무 일도 없다. 플레이어의 입력은 아래의 이음이 부르고, AI나 화면의 버튼은 직접 부른다.

- 누르면 `inputTag`가 그 태그인 능력을 받은 순서로 본다. 하위 태그는 같은 입력이 아니다. 이미 도는 능력에는 `OnInputPressed`가 가고, 돌지 않는 능력은 정의의 `inputStart`대로 시작한다. 도는 능력을 `retrigger`로 다시 시작하지는 않는다. 콤보는 `OnInputPressed`에서 스스로 `TryActivate`를 부른다(6.8절의 `Deferred`). UE와 같다.
- 떼면 누를 때 있던 능력 가운데 도는 것에 `OnInputReleased`가 간다. 입력으로 시작했는지는 상관없다. 도는 능력은 `IsInputHeld()`로 지금 눌려 있는지 본다.
- 누르고 있는 동안 받은 능력은 누른 것이 아니다. 다시 눌러야 시작한다. 무기를 바꾸자마자 새 무기가 나가지 않는다. UE와 같다.
- `OnActivate`를 부르기 전이거나 `OnEnd`를 부른 뒤인 능력에는 가지 않는다.
- 신호는 언제나 짝이다. 도는 능력마다 마지막에 들은 것이 누름인지 뗌인지 적어 두고, 지금과 다를 때만 부른다. 능력이 시작할 때 눌려 있으면 누름을 들은 것으로 친다. 앞의 능력이 신호를 받고 입력을 또 바꾸면, 아직 듣지 못한 능력은 바뀐 결과만 듣는다. 누름을 듣지 못한 능력에 뗌이 가서 "모았다가 떼면 쏘는" 능력이 헛나가는 일이 없다.
- 아직 읽고 있는 능력은 시작하지 못하고 `NotReady`를 알린다. 정의를 모르므로 `Never`인 능력도 그렇다. 다 읽은 뒤에도 누르고 있으면 `WhileHeld`는 그때 시작한다.
- 계산과 `CanActivate` 안에서 부르면 `Busy`, 사전에 없는 태그면 `InvalidArgument`다.

**`inputStart`.** `AbilityInputStart` 열거형이다.

| 값 | 하는 일 |
|---|---|
| `OnPressed`(기본) | 누를 때 한 번 시작해 본다. 막히면 `Failed`를 알린다 |
| `WhileHeld` | 누를 때 시작해 보고, 누르고 있는 동안 돌고 있지 않으면 프레임마다 다시 해 본다. 연사 무기다 |
| `Never` | 입력으로 시작하지 않는다. 도는 동안 신호만 받는다 |

- `WhileHeld`가 프레임마다 해 보는 것은 먼저 조용히 묻는다(6.4절 `CanActivate(handle)`). 될 때만 시작하므로 재사용 대기 동안 `Failed`가 프레임마다 쏟아지지 않는다. 막힌 까닭은 처음 누를 때 한 번 알린다. 묻는 일이 오류로 끝나면(메모리 부족 같은 것) Error를 한 번 남기고, 시작할 때까지 조용히 다시 해 본다. 자리는 World의 능력 처리(`AbilityWorldSubsystem`) 끝이다. 끝난 재사용 대기가 이미 풀린 뒤다. 한 프레임에 한 번이라 프레임보다 짧은 간격으로는 나가지 않는다.
- 미룬 시작(6.8절)을 할 때 이미 뗐으면 `WhileHeld`는 시작하지 않는다. 그래서 미룬 시작이 하나 기다리는 동안 더 확실한 까닭이 오면 그것으로 바꾼다. `WhileHeld`의 입력, `TagPresent`, 나머지 순으로 확실하다.
- 입력으로 시작한 알림의 `cause`는 `Input`이다.

**입력 막기.** `BlockInput(tag)`은 `inputTag`가 그 태그나 하위 태그인 능력의 새 시작을 모두 막는다. 코드나 태그로 시작하는 것도 그렇다. 까닭은 `InputBlocked`다. 수를 세므로 `UnblockInput`을 같은 수만큼 부른다. 도는 능력과 그 신호는 그대로다. UE `BlockAbilityByInputID`다.

**입력 태그.** `inputTag`는 줄 때 `options`로, 처음 목록과 효과가 주는 능력(5.9절)에서는 그 항목으로 정한다. `SetAbilityInputTag(handle, tag)`으로 바꾼다. 눌린 채 바꾸면 도는 능력은 뗀 신호를 받고, 새 태그는 다시 눌러야 듣는다. 빈 태그면 입력을 듣지 않는다. 데이터에 적은 태그가 사전에 없으면 처음 목록은 Error를 남기고 그 능력을 입력 없이 주고, 효과는 데이터 오류다.

**플레이어의 입력에 잇기.** `AbilityInputMap` 에셋은 입력 액션과 태그의 표다. `StructRefArray<AbilityInputEntry>`이고 항목은 `{ObjectRef<InputAction> action, Tag inputTag}`다. 컴포넌트의 `inputMap`(Edit)으로 고르고, Pawn이 `OnSetupPlayerInput`에서 `BindInput(inputComponent)`을 부른다.

- 표는 `BindInput`을 부를 때 읽는다. AI와 전용 서버는 읽지 않는다. 다 읽으면 잇는다. 그사이 누른 것은 듣지 않는다. 기다림을 없애려면 `Preload(map)`으로 미리 읽어 둔다.
- 액션이 시작된(`Started`) 뒤 `Triggered`가 처음 오면 누른 것이고 `Completed`나 `Canceled`가 오면 뗀 것이다. 그래서 액션에 `Hold` trigger를 걸면 그만큼 누른 뒤에 능력이 나간다.
- 위의 입력 층이 막거나, 다른 바인딩이 액션을 소비하거나, 입력 컴포넌트가 스택에서 빠지면 `Completed`가 오지 않는다. 그러면 연사가 멈추지 않는다. 그래서 이은 액션이 눌린 동안에는 프레임마다 이벤트가 오는지 보고, 한 프레임 동안 오지 않았으면 뗀 것으로 한다. 메뉴를 열면 연사가 멈춘다. UE에서는 이때 눌린 채로 남는다. 메뉴를 닫을 때 아직 누르고 있어도 다시 눌러야 듣는다. 메뉴를 닫은 클릭으로 총이 나가지 않는다. 잇기 전부터 누르고 있던 액션도 그렇다.
- 그래서 입력은 World의 프레임마다 전달해야 한다. `PlayerController`는 그렇게 한다. Tick 간격을 늘린 쪽이 전달하면 그 사이의 프레임에 뗀 것이 된다.
- World가 멈춘(pause) 동안에도 끊긴 액션은 뗀다. 멈춘 프레임과 다시 움직이는 첫 프레임에 시작된(`Started`) 액션은 듣지 않는다. 멈춘 동안 평가하지 않은 액션은, 키를 계속 누르고 있으면 다시 움직일 때 `Started`를 또 내기 때문이다. 누른 채 멈춤을 풀면 다시 눌러야 듣는다. 멈춘 동안에도 이벤트가 이어지는 액션(`triggerWhenPaused`)은 눌린 채 이어진다.
- 눌린 액션에 `Started`가 또 오면 그 사이의 뗌을 놓친 것이다. 떼고 새로 누른다.
- 한 액션이 항목 여럿에 있으면 표의 순서로 누르고 뗀다. 바인딩은 액션마다 하나다. 입력 컴포넌트는 시작된 액션의 바인딩을 건 순서의 거꾸로 부르기 때문이다.
- 한 번에 입력 컴포넌트 하나다. 다시 부르면 앞의 이음을 풀고 새로 잇는다. `UnbindInput()`은 풀고 눌린 것을 모두 뗀다. 입력 컴포넌트가 사라져도 뗀다. 직접 `PressInput`한 것은 그대로다.
- Pawn이 다시 만들어지면(재생성) 새 입력 컴포넌트에 바인딩을 다시 건다(ERD137). 바인딩은 저장되지 않아 새 컴포넌트에는 없다. 누르고 있던 것은 새 컴포넌트에 이벤트가 이어지는 한 눌린 채다. 능력 컴포넌트 자신이 다시 만들어지면 받은 능력과 함께 이음도 사라지므로 게임이 다시 `BindInput`한다.

**확인과 취소.** 표의 `confirmAction`과 `cancelAction`(`ObjectRef<InputAction>`)을 정하면 누를 때 컴포넌트의 `Confirm()`과 `CancelTargeting()`을 부른다. 비면 쓰지 않는다. 누른 것으로 보는 규칙은 항목과 같다. 누름마다 한 번 답한다.

- 항목과 같은 액션이어도 된다. 왼쪽 클릭이 능력을 시작하고, 조준하는 동안에는 대상을 고르는 것이다. 확인이나 취소를 들은 조준이 하나라도 있으면 그 누름은 항목의 태그를 누르지 않는다. `CanConfirm`이 거절해도 들은 것이다. 놓을 수 없는 자리에서 누른 클릭이 다른 능력을 내지 않는다. UE도 확인을 기다리는 것이 있으면 그 입력을 능력에 보내지 않는다.
- 확인을 먼저 묻고 항목을 누른다. 그래서 능력을 시작시킨 누름이 그 능력의 조준을 바로 확인하지 않는다. 답으로 쓴 누름은 떼도 능력에 알리지 않는다. 누름과 뗌이 짝이기 때문이다. UE는 뗌만 보낸다.
- 키만 같고 액션이 다르면 둘 다 간다. 이때는 능력을 시작시킨 누름이 그 조준을 바로 확인할 수 있다. 같은 액션을 쓰거나 입력 컨텍스트로 나눈다.

**데이터 오류.** `AbilityInputMap`의 항목에 액션이 없거나 읽지 못한다. 액션의 실효 id가 0이다. 태그가 비었거나 사전에 없다. 앞의 항목과 액션과 태그가 모두 같다. 확인이나 취소의 액션을 읽지 못한다. 취소가 확인과 같은 액션이다. 쿠킹 처리기 `AbilityInputMapCookProcessor`와 실행 사본 만들기가 같은 함수로 본다. 쿠킹 진단은 `InvalidAbilityInputMap`이다.

확인과 취소는 UE의 `LocalInputConfirm`과 `LocalInputCancel`이다(AB5a4c). 네트워크의 예측은 AB9다.

## 6.8 끝내기

`End()`와 `Cancel()`은 같은 길이다. `cancelled`만 다르다. `SetCancelable(false)`면 취소가 듣지 않는다. 다만 능력을 빼거나 컴포넌트가 떠날 때는 듣는다.

능력을 부르는 동안에는 부여의 목록이 잠긴다. 잠긴 동안 온 부여와 회수는 가장 바깥의 부르기가 끝난 뒤 온 순서대로 한다. 빼기로 한 능력도 그때까지는 이벤트를 듣고 시작할 수 있다. 시작과 끝은 미루지 않는다. 능력이 서로를 16단계보다 깊이 시작하면 Error를 남기고 `Rejected`다. 이 거절만은 `Failed`로 알리지 않는다. 실패를 듣고 또 시작시키는 감시자가 고리라면 알림이 고리를 잇기 때문이다. 효과의 깊이 한도와 같다(4.1절).

컴포넌트가 World를 떠날 때는 도는 능력을 모두 취소로 끝내고(`SetCancelable(false)`도), `OnRemoved`를 부른 뒤 객체를 놓는다. 그동안 온 부여와 시작은 `NotReady`이고, 몸 Actor가 바뀌어도 스스로 시작하는 능력이 새로 돌지 않는다. 능력의 알림은 가고 효과보다 먼저 끝난다. 능력이 붙인 태그와 효과를 능력이 아직 볼 수 있다.

끝내는 차례다.

1. 다시 불러도 한 번만 한다.
2. 도는 task를 끝내고(`OwnerEnded`), 스크립트가 기다리던 것을 취소한다.
3. `OnEnd(cancelled)`를 부른다.
4. `ownedTags`와 막기를 풀고, 능력이 켠 연출 신호를 끈다. 태그의 알림과 효과의 조건을 여기서 처리한다.
5. `Ended`를 알린다. 받는 쪽은 태그가 풀린 뒤의 수치를 읽는다. `PerExecution` 객체를 없앤다. `removeAfterActivation`이나 `WhenEnded`로 미룬 회수를 한다.

UE는 `K2_OnEndAbility`를 task보다 먼저 부른다. 순서를 바꾼 까닭: `OnEnd`가 정리한 것을 뒤이어 끝나는 task의 통지가 다시 건드릴 수 있다.

**끝낸 뒤에 도는 스크립트.** `End()`를 부른 조각은 끝까지 돈다(ScriptRuntime 46장 so-D9). 그 조각이 `End()` 뒤에 또 `await`하면 앞의 취소에 들지 않는다. `PerActor`는 객체를 다시 쓰므로, 그 조각이 나중에 깨어나 `Cancel()`을 부르면 다음 시작을 취소하게 된다. 그래서 두 가지를 지킨다.

- 끝난 능력이 아직 스크립트 안이면, 그 진입이 끝날 때 `CancelPendingScriptCalls`를 한 번 더 부른다. 끝난 시작에서 이어지는 조각은 남지 않는다.
- 그때까지 같은 객체는 새로 시작하지 않는다. 자기 함수 안에서 자신을 다시 시작시키면(`retrigger` 포함) `Deferred`이고, 미룬 부여와 함께 가장 바깥의 부르기가 끝난 뒤에 시작한다. 여러 번 불러도 한 번이다. C++ 능력과 task의 통지 안에서도 같다. 밖에서 다시 시작시켜 앞의 것이 끝나는 가운데 스스로를 다시 시작시키면 밖에서 시킨 시작으로 채운 것이다. 미룬 사이에 능력을 빼면 시작하지 않고 `Removed`만 온다.
- `OnGranted` 안에서 자신을 시작시키면 `PerExecution`도 미룬다. `Granted`가 언제나 `Activated`보다 먼저다.

`CancelAbilities(with, without, ignore)`는 태그로 여럿을 취소한다. 취소할 능력을 먼저 모은 뒤 끝낸다. 하나의 끝이 다른 능력을 시작해도 이번 취소에 들지 않는다.

## 6.9 진단

- 능력이 왜 시작하지 않았는지가 가장 흔한 물음이다. `ExplainActivation(handle, out)`이 조건마다 통과와 실패를 태그·수치 이름과 함께 한 줄씩 쓴다([11.1.1절](11-ToolsTests.ko.md)). 콘솔 명령이 이것을 쓴다.
- 실패는 `LogAbilities` Debug다. 게임에서 흔한 일이라 Warning이 아니다.
