# 능력 체계 — 7. 능력 task와 조준

[목차](README.ko.md)

AB5의 범위다. 대상 자료의 타입(7.3절)은 이벤트가 싣고 다니므로 AB4에서 먼저 만든다. UE 원본은 `GA/Public/Abilities/Tasks/`와 `GA/Public/Abilities/GameplayAbilityTargetTypes.h`, `GameplayAbilityTargetActor*.h`다.

## 7.1 `AbilityTask`

`GameplayTask`의 파생이다([AI 런타임](../AiRuntime/07-GameplayTasks.ko.md) 7장). 주인은 `Ability`이고, 능력이 끝나면 함께 끝난다. 능력이 끝난 뒤에는 통지를 부르지 않는다. 결과를 넘기기 전에 `ShouldNotify()`를 본다.

C++에서는 `auto wait = AbilityTasks::WaitDelay(*this, 0.5f); wait->finished = …; wait->Start();`다. Sparks는 task를 직접 만지지 않고 9장의 기다리기를 쓴다. 둘은 같은 코드를 부른다.

task의 자식 task(`GameplayTask` 7장이 CR45로 미룬 것)를 여기서 더한다. 자식은 부모가 끝나면 끝난다.

## 7.2 목록

| Rocks | UE | 기다리는 것 |
|---|---|---|
| `WaitDelay`·`Repeat` | `WaitDelay`·`Repeat` | 시간, 간격마다 몇 번 |
| `WaitEvent` | `WaitGameplayEvent` | 태그 이벤트. 한 번이나 계속, 정확히나 조상까지, 다른 대상 |
| `WaitTag`·`WaitTagCount`·`WaitTagQuery` | `WaitGameplayTagAdded`·`…Removed`·`…CountChanged`·`…Query` | 태그 |
| `WaitAttribute`·`WaitAttributeRatio` | `WaitAttributeChange`·`…Threshold`·`…RatioThreshold` | 수치가 바뀜, 문턱을 넘음, 두 수치의 비 |
| `WaitEffectApplied`·`WaitEffectBlocked`·`WaitEffectRemoved`·`WaitEffectStacks` | `WaitGameplayEffectApplied_Self/_Target`·`…BlockedImmunity`·`…Removed`·`…StackChange` | 효과 |
| `WaitAbilityActivated`·`WaitAbilityCommitted` | 같은 이름 | 소유자의 다른 능력 |
| `WaitInputPressed`·`WaitInputReleased` | `WaitInputPress`·`WaitInputRelease` | 이 능력의 입력. 누르고 있던 시간을 준다 |
| `WaitConfirm`·`WaitCancel` | `WaitConfirmCancel`·`WaitCancel` | 확인과 취소. 컴포넌트의 `Confirm()`·`CancelTargeting()`이나 능력 이벤트 |
| `WaitTargets` | `WaitTargetData` | 조준 결과(7.4절) |
| `WaitOverlap` | `WaitOverlap` | 몸 Actor의 겹침·부딪침 |
| `WaitMovementMode`·`WaitVelocity` | `WaitMovementModeChange`·`WaitVelocityChange` | 캐릭터 이동 |
| `SpawnActorTask` | `SpawnActor` | 권한이 있는 쪽에서 Actor를 만들고 준비한 뒤 시작시킨다 |
| `MoveToLocation` | `MoveToLocation` | 정한 시간에 옮김(커브 가능) |
| `AbilityStateTask` | `StartAbilityState` | 이름 붙은 상태. 능력이 끝나거나 상태를 끝내면 알린다 |
| `NetSync` | `NetworkSyncPoint` | 네트워크. 10장에서 만든다 |

- 조건이 이미 맞으면 바로 알린다. `WaitTag(Added)`는 태그가 이미 있으면 시작하자마자 끝난다. UE도 같다.
- 시간은 게임 시간이다.
- `VisualizeTargeting`은 `WaitTargets`에서 확인만 뺀 것이라 따로 두지 않고 옵션으로 한다.

## 7.3 대상 자료 — `AbilityTargetData`

여러 항목의 목록이고, 항목은 `InstancedStruct`다. 엔진이 주는 항목은 셋이다.

| 항목 | 내용 |
|---|---|
| `TargetActors` | 시작 위치와 Actor들 |
| `TargetHit` | `HitResult` 하나 |
| `TargetLocation` | 시작 위치와 목표 위치 |

- `ApplyEffectToTargets(spec, data) → Result<uint32>`: 대상마다 적용 값을 복사해 맞은 자리와 시작점을 문맥에 쓰고 적용한다. 반환은 적용된 수다. 받지 않은 대상, 사라진 Actor, 능력 체계가 없는 Actor는 세지 않고 넘어간다. 하나가 오류여도 나머지에 적용하고, 처음 오류를 돌려준다. 같은 Actor가 두 번 있으면 두 번 적용한다. 샷건의 탄환이 그렇다. 한 번만 적용하려면 `FilterTargets`의 `unique`를 켠다.
- 능력은 이름으로 쓰는 `ApplyEffectToTargets(data, name)`을 부른다. 크기는 대상마다 다시 셈하고, 원본의 snapshot은 하나를 나눠 쓴다.
- 대상은 적용하기 전에 모두 고른다. 적용이 Actor를 없애거나 만들어도 목록은 그대로다.
- `TargetLocation`은 위치만 있어 효과를 적용할 대상이 아니다. 게임이 만든 항목도 엔진은 대상을 모르므로 건너뛴다. 게임은 `Find<T>(index)`로 자기 항목을 읽는다.
- `FilterTargets(data, filter)`: `AbilityTargetFilter{self, requiredClass, reversed, unique}`로 거른다. `self`는 `Any`, `OnlySelf`, `ExceptSelf`이고 자신은 능력의 몸 Actor다. `reversed`는 앞의 둘의 결과를 뒤집는다. `unique`는 그 뒤에 되풀이된 Actor를 뺀다. 사라진 Actor는 늘 뺀다. Actor가 없는 `TargetHit`은 `unique`에 걸리지 않고, `self`와 `requiredClass`를 정했으면 맞지 않는 것이다. `TargetLocation`과 게임의 항목은 그대로 둔다. 비게 된 `TargetActors`는 항목째 뺀다. 직접 짠 필터(`TargetFilter` 하위 객체)는 조준과 함께 AB5a에서 넣는다.

## 7.4 조준 — `AbilityTargetActor`

조준하는 동안 World에 있는 Actor다. 그 쪽 플레이어에게만 있고 복제하지 않는다.

- `StartTargeting(ability)`, `ConfirmTargeting()`, `CancelTargeting()`, event `targetReady`·`cancelled`.
- 확인 방식은 `Instant`(바로), `UserConfirmed`(확인을 기다림), `Custom`(Actor가 정함), `CustomMulti`(여러 번)다.
- 엔진이 주는 것: `TargetTraceActor`(선·구 추적, 조준점에서 시작점으로 다시 추적하는 UE의 두 단계), `TargetGroundActor`(바닥에 놓기. 기울기와 겹침 검사), `TargetRadiusActor`(반지름 안의 모든 Actor), `TargetPlacementActor`(놓을 물체의 미리보기). UE의 여섯 파생 클래스 가운데 중간 기반(`_Trace`, `_ActorPlacement`의 기반 등)을 합친 것이다.
- 추적은 물리 질의와 콜리전 프로필을 쓴다. 가늠쇠(`TargetReticle`)는 조준 Actor에 붙는 Actor로, 유효한지와 대상을 받는다.
- `WaitTargets`는 클래스로 새로 만들거나 이미 만든 조준 Actor를 받는다. 새로 만든 것은 task가 끝날 때 없앤다. 받은 것은 부른 쪽의 것이다.

## 7.5 막힌 것(AB5b)

- 컴포지션 재생(`PlayMontageAndWait`): 끝남·블렌드 아웃·끊김·취소를 따로 알린다. 능력이 끝나면 멈출지 옵션이다. [AnimationComposition](../AnimationComposition/README.ko.md) 재생이 선행이다.
- 밀기·당기기·점프·이동 힘·상수 힘: 캐릭터 이동의 root motion 소스가 선행이다.
