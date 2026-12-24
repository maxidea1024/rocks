# 능력 체계 — 7. 능력 task와 조준

[목차](README.ko.md)

AB5의 범위다. 대상 자료의 타입(7.3절)은 이벤트가 싣고 다니므로 AB4에서 먼저 만든다. UE 원본은 `GA/Public/Abilities/Tasks/`와 `GA/Public/Abilities/GameplayAbilityTargetTypes.h`, `GameplayAbilityTargetActor*.h`다.

## 7.1 `AbilityTask`

`GameplayTask`의 파생이다([AI 런타임](../AiRuntime/07-GameplayTasks.ko.md) 7장). 주인은 `Ability` 객체이고, 컴포넌트(`GameplayTasksComponent`의 파생)가 돌린다. UE는 만들고, event에 함수를 걸고, `ReadyForActivation`을 부르는 세 걸음이다. 하나를 빠뜨리면 조용히 아무 일도 없다. Rocks는 한 걸음이다.

```cpp
void ChargeAbility::OnActivate(const AbilityActivationContext&) noexcept {
    // 0.5초 뒤에 쏜다. 그 전에 맞으면 끝난다.
    (void)WaitDelayTask::Start(*this, 0.5f, [this]() noexcept { Fire(); });
    (void)WaitEventTask::Start(*this, {.tag = hitTag.Id()},
                               [this](const AbilityEventData&) noexcept { (void)Cancel(); });
}
```

- `Start(ability, 값들, 함수) → Result<SharedPtr<그 task>>`다. 돌려받은 것은 먼저 그만두려고 `EndTask()`를 부를 때만 쓴다. 능력이 task를 쥐므로 버려도 된다.
- 조건이 이미 맞으면 `Start` 안에서 함수를 부른다. 그때 돌려받는 task는 이미 끝났거나, 여러 번 듣는 것이면 계속 돈다.
- 오류: 능력이 돌고 있지 않으면 `NotReady`(`OnEnd` 안도), 크기 계산과 `CanActivate` 안이면 `Busy`, 값이 틀리면 `InvalidArgument`, 할당 실패. 오류면 함수를 부르지 않고 아무것도 남지 않는다.
- 함수는 능력의 함수와 같은 자리다. 능력을 끝내고, 비용을 내고, 다른 task를 시작하고, 컴포넌트를 World에서 빼도 된다. 자신을 다시 시작시키면 그 함수가 끝난 뒤에 시작한다(6.8절의 `Deferred`).
- 능력이 끝나면 나중에 시작한 것부터 함께 끝난다. 그때부터는 함수를 부르지 않는다. 앞의 시작에 건 함수가 다음 시작에 불리는 일도 없다. `OnEnd`를 부를 때는 이미 모두 끝났다(6.8절).
- 듣는 대상(`target`)은 Actor나 능력 컴포넌트다. 비우면 자신이다. 능력 체계가 없는 대상이면 `NotFound`다. UE는 조용히 영원히 기다린다. 기다리는 동안 대상이 World를 떠나면 더 올 것이 없고, task는 능력이 끝날 때 끝난다.
- 능력이 아닌 곳에서 만든 `GameplayTask`도 능력을 주인으로 삼을 수 있다. 똑같이 능력과 함께 끝난다. 돌고 있지 않은 능력이면 바로 끝나고 Error를 남긴다.

**직접 만드는 task.** `AbilityTask`를 상속하고 `StartNew<그 task>(ability, 함수, 값들)`로 `Start`를 만든다. 값을 확인하고 필요한 것을 얻는 일은 `Prepare()`에서 한다. 여기서 실패하면 시작하지 않은 것이고 `Start`가 그 오류를 돌려준다. `Activate()`와 `OnDestroy(ownerFinished)`를 재정의하고, 게임의 함수는 `Notify(...)`로 감싸 부른다. `Notify`는 능력이 아직 그 시작으로 도는지 보고, 도는 동안만 부른다. UE의 `ShouldBroadcastAbilityTaskDelegates`다. 시간이 필요하면 `SetTimer(seconds)`를 부르고 `OnTimer()`를 재정의한다. timer는 task마다 하나다.

**시각.** timer는 효과와 같은 World의 일정(4.4절)이 센다. 한 프레임에 여럿이 겹쳐도 시각 순서대로 하고, 그동안의 지금은 그 일의 시각이다. 그래서 0.1초마다 쏘는 능력은 프레임이 느려도 같은 수를 쏜다. 같은 시각이면 효과의 주기와 끝남이 먼저이고 timer가 뒤다. 5초짜리 효과와 5초를 기다리는 능력이면 능력은 효과가 끝난 상태를 본다. 0초는 게임 시간이 흐르는 다음 프레임이다. 0보다 크고 1ms보다 짧으면 1ms로 한다. 한 프레임 안에서 끝없이 되풀이되지 않게 하는 한도다(4.3절과 같다).

**자식 task.** task가 다른 task를 써서 일을 나눌 때 `GameplayTask::AddChildTask(child)`로 맡는다. 부모가 끝나면 자식도 끝난다. 자식의 주인은 그대로 능력이다. UE의 `ChildTask`는 하나뿐이고 부모가 끝나도 자식을 끝내지 않는다.

## 7.2 목록

| 단계 | Rocks | UE | 기다리는 것 |
|---|---|---|---|
| AB5a1 | `WaitDelayTask`·`RepeatTask` | `WaitDelay`·`Repeat` | 시간, 간격마다 몇 번 |
| AB5a1 | `WaitEventTask` | `WaitGameplayEvent` | 태그 이벤트. 한 번이나 계속, 정확히나 하위까지, 다른 대상 |
| AB5a1 | `WaitTagTask`·`WaitTagCountTask`·`WaitTagQueryTask` | `WaitGameplayTagAdded`·`…Removed`·`…CountChanged`·`…Query` | 태그 |
| AB5a2 | `WaitAttributeTask`·`WaitAttributeRatioTask` | `WaitAttributeChange`·`…Threshold`·`…RatioThreshold` | 수치가 바뀜, 문턱을 넘음, 두 수치의 비 |
| AB5a2 | `WaitEffectAppliedTask`·`WaitEffectBlockedTask`·`WaitEffectRemovedTask`·`WaitEffectStacksTask` | `WaitGameplayEffectApplied_Self/_Target`·`…BlockedImmunity`·`…Removed`·`…StackChange` | 효과 |
| AB5a2 | `WaitAbilityTask` | `WaitAbilityActivate`·`WaitAbilityCommit` | 소유자의 다른 능력이 시작함, 비용을 냄 |
| AB5a2 | `WaitInputTask` | `WaitInputPress`·`WaitInputRelease` | 이 능력의 입력. 기다린 시간을 준다 |
| AB5a2 | `WaitConfirmTask` | `WaitConfirmCancel`·`WaitCancel` | 확인과 취소. 컴포넌트의 `Confirm()`·`CancelTargeting()`이나 능력 이벤트 |
| AB5a2 | `AbilityStateTask` | `StartAbilityState` | 이름 붙은 상태. 능력이 끝나거나 상태를 끝내면 알린다 |
| AB5a3 | `WaitHitTask` | `WaitOverlap` | 몸 Actor의 겹침·부딪침 |
| AB5a3 | `WaitMovementModeTask`·`WaitVelocityTask` | `WaitMovementModeChange`·`WaitVelocityChange` | 캐릭터 이동 |
| AB5a3 | `SpawnActorTask` | `SpawnActor` | 권한이 있는 쪽에서 Actor를 만들고 준비한 뒤 시작시킨다 |
| AB5a3 | `MoveToLocationTask` | `MoveToLocation` | 정한 시간에 옮김(커브 가능) |
| AB5a4 | `WaitTargetsTask` | `WaitTargetData`·`VisualizeTargeting` | 조준 결과(7.4절). 확인 없이 보기만 하는 것은 옵션이다 |
| AB9 | `NetSyncTask` | `NetworkSyncPoint` | 네트워크. 10장에서 만든다 |

UE의 `WaitConfirm`은 서버가 예측을 확인하기를 기다리는 것이라 AB9에서 본다.

**AB5a1의 세부.**

- `WaitDelayTask::Start(ability, seconds, 함수())`. 시간은 게임 시간이다. 음수나 유한하지 않은 값이면 `InvalidArgument`다.
- `RepeatTask::Start(ability, {.interval, .count}, 함수(const RepeatStep&))`. 처음 한 번은 바로 하고, 그 뒤로 간격마다 해서 모두 `count`번이다. `RepeatStep`은 `{index, isLast}`다. `n`번째의 시각은 시작에 `n × interval`을 더한 것이라 오차가 쌓이지 않는다. `count`가 0이거나 `interval`이 1ms보다 짧으면 `InvalidArgument`다. UE는 간격이 0이면 한 번만 하고 영원히 기다린다.
- `WaitEventTask::Start(ability, {.tag, .exact, .target, .once}, 함수(const AbilityEventData&))`. `exact`가 거짓이면 하위 태그의 이벤트도 듣는다. `once`는 기본이 참이다. UE의 기본도 한 번이다. 이벤트는 부르는 동안만 유효하다. 뒤에 쓰려면 `TryClone`으로 베낀다.
- 이벤트를 받으면 `triggers`로 시작하는 능력이 먼저이고, 기다리던 함수가 그다음이다. UE와 같다. 다만 그 이벤트로 막 시작한 능력이 같은 태그를 기다리기 시작했으면, 이번 이벤트는 듣지 않는다. UE는 듣는다. 콤보의 첫 이벤트가 두 번째 단계까지 넘기는 일이 생긴다.
- 능력 밖에서 이벤트를 들으려면 컴포넌트의 `WatchEvents(tag, 함수, exact)`를 쓴다. task도 이것을 쓴다.
- `WaitTagTask::Start(ability, {.tag, .until, .target, .once}, 함수())`. `until`은 `Present`나 `Absent`다. 하위 태그도 가진 것으로 본다. 이미 그러면 바로 부른다. `once`가 거짓이면 그 뒤로도 그렇게 될 때마다 부른다.
- `WaitTagCountTask::Start(ability, {.tag, .target}, 함수(uint32))`. 수가 바뀔 때마다 새 수를 준다. 시작할 때는 부르지 않는다. 끝낼 때까지 듣는다.
- `WaitTagQueryTask::Start(ability, query, {.until, .target, .once}, 함수())`. `until`은 `Matches`나 `Fails`다. 이미 그러면 바로 부르고, `once`가 거짓이면 어긋났다가 다시 그렇게 될 때마다 부른다. 빈 질의나 사전에 없는 태그가 있는 질의면 `InvalidArgument`다. UE는 조용히 영원히 기다린다.
- 상태를 기다리는 task는 `AbilityConditionTask`를 상속한다. 지금 그런지를 `Holds()`로 답하고, 바뀌었을 만한 때마다 `Review()`를 부르면 된다. 태그의 둘이 이것을 쓴다. 게임도 쓸 수 있다.
- 받은 이벤트나 이미 이루어진 상태로 서로를 끝없이 시작시키면 4.1절의 깊이 한도에서 끊고 Error를 남긴다.
- 태그의 알림은 2.5절을 따른다. 같은 처리 안에서 생겼다 사라진 태그는 알리지 않으므로 기다리던 것도 깨우지 않는다.

## 7.3 대상 자료 — `AbilityTargetData`

조준이 고른 것의 목록이다. 항목은 `InstancedStruct`이고, 엔진이 주는 항목은 셋이다.

| 항목 | 내용 | UE |
|---|---|---|
| `AbilityTargetActors` | Actor들과 시작점(없어도 됨) | `FGameplayAbilityTargetData_ActorArray` |
| `HitResult` | 맞은 자리 하나 | `…_SingleTargetHit` |
| `AbilityTargetLocation` | 시작점과 목표 위치 | `…_LocationInfo` |

- World로 만든다(`AbilityTargetData data(world)`). 타입 등록과 메모리를 World의 것으로 써서, 쓰는 쪽이 allocator를 넘기지 않는다. 그 World보다 오래 두지 못한다. 옮길 수 있고, 베끼려면 `TryClone`을 부른다.
- 넣기: `AddActors(actors, origin)`, `AddHit(hit)`, `AddLocation(origin, location)`, 게임의 구조체는 `Add(item)`이다. 읽기: `Size()`, `Find<T>(index)`. 다른 형식이거나 없는 번호면 null이다.
- 이벤트는 `AbilityEventData::targetData`로 싣는다.

**적용.** `ApplyEffectToTargets(data, spec, attached) → Result<uint32>`는 대상마다 적용한다. 반환은 적용된 수다. `attached`를 주면 붙은 효과의 handle을 뒤에 더한다. 능력이 끝날 때 떼려면 필요하다.

- 대상은 적용하기 전에 모두 고르고 필요한 값을 베낀다. 적용이 부른 게임 코드가 Actor를 만들고 없애거나 `data`를 버려도 목록은 그대로다. 고르다가 할당에 실패하면 아무에게도 적용하지 않는다.
- 받지 않은 대상, 사라진 Actor, 능력 체계가 없는 Actor는 세지 않고 넘어간다. 적용하는 도중에 World를 떠난 대상도 그렇다. 하나가 오류여도 나머지에 적용하고, 처음 오류를 돌려준다. 그때 적용된 수는 알 수 없다. 붙은 것은 `attached`로 본다.
- 능력이 적용하다가 그 시작이 끝나면(대상의 반격에 취소되는 등) 남은 대상에는 적용하지 않는다. 능력이 끝날 때 `attached`의 효과를 떼므로, 그 뒤에 붙은 것은 뗄 사람이 없다. 이미 적용된 수를 돌려준다. `attached`를 주었으면 끝나게 한 대상에 방금 붙은 것도 떼고 세지 않는다. `OnEnd`가 돌 때는 아직 `attached`에 없었기 때문이다. 쌓였으면 이번에 늘린 만큼만 뺀다. `attached`를 주지 않았으면 능력이 끝나도 남길 효과로 보고 그대로 둔다. 끝나고 다시 시작했어도 앞의 시작이 부른 적용은 멈춘다. 돌지 않는 능력이나 `OnEnd`에서 부른 적용은 모두에게 간다.
- `attached`에는 대상 하나를 적용할 때마다 적는다. 적용이 부른 게임 코드가 그 배열을 돌거나 비워도 된다. 능력의 `OnEnd`가 그렇게 한다. 배열을 없애면 안 된다.
- `ClampCurrent`나 계산 안에서 부르면 대상이 없어도 `Busy`다. 효과를 쓰지 못하는 World(편집 World)면 `NotReady`다.
- 대상 하나에 쓰는 `ApplyEffectTo`는 handle을 바로 돌려주므로 떼어 주지 않는다. `OnEnd`에서 뗄 효과면 돌아온 뒤 `IsActive()`를 보고 스스로 뗀다.
- 맞은 자리와 시작점을 문맥에 쓴다. `HitResult`의 시작점은 `traceStart`다. 게임이 `spec`의 문맥에 미리 넣은 것은 바꾸지 않는다. UE는 맞은 자리는 지키고 시작점은 덮어쓴다.
- 같은 Actor가 두 번 있으면 두 번 적용한다. 샷건의 탄환이 그렇다. 한 번만 적용하려면 거르기의 `unique`를 켠다.
- 능력은 이름으로 쓰는 `ApplyEffectToTargets(data, name, attached)`를 부른다. 원본의 snapshot은 하나를 나눠 쓰고, 나머지 크기는 대상마다 다시 셈한다.
- `AbilityTargetLocation`은 위치만 있어 적용할 대상이 아니다. 게임이 만든 항목도 엔진은 대상을 모르므로 건너뛴다.

**거르기.** `Ability::FilterTargets(data, filter) → Result<AbilityTargetData>`가 걸러 낸 새 목록을 준다. 능력 밖에서는 `FilterAbilityTargets(world, data, filter, self)`를 부른다. `AbilityTargetFilter`는 `{self, requiredClass, reversed, unique}`다.

- `self`는 `Any`, `OnlySelf`, `ExceptSelf`이고 자신은 능력의 몸 Actor다. `requiredClass`가 등록되지 않은 클래스면 `NotFound`다.
- `reversed`는 앞의 둘의 결과를 뒤집는다. `unique`는 그 뒤에 되풀이된 Actor를 뺀다. 먼저 나온 것이 남는다.
- 사라진 Actor는 늘 뺀다. 비게 된 `AbilityTargetActors`는 항목째 뺀다.
- Actor가 없는 `HitResult`(벽)는 `self`나 `requiredClass`를 정했으면 맞지 않는 것이고, `unique`에는 걸리지 않는다. UE는 거르기만 하면 늘 뺀다.
- `AbilityTargetLocation`과 게임의 항목은 그대로 둔다.
- 직접 짠 필터(`TargetFilter` 하위 객체)는 조준과 함께 AB5a4에서 넣는다.

## 7.4 조준 — `AbilityTargetActor`

조준하는 동안 World에 있는 Actor다. 그 쪽 플레이어에게만 있고 복제하지 않는다.

- `StartTargeting(ability)`, `ConfirmTargeting()`, `CancelTargeting()`, event `targetReady`·`cancelled`.
- 확인 방식은 `Instant`(바로), `UserConfirmed`(확인을 기다림), `Custom`(Actor가 정함), `CustomMulti`(여러 번)다.
- 엔진이 주는 것: `TargetTraceActor`(선·구 추적, 조준점에서 시작점으로 다시 추적하는 UE의 두 단계), `TargetGroundActor`(바닥에 놓기. 기울기와 겹침 검사), `TargetRadiusActor`(반지름 안의 모든 Actor), `TargetPlacementActor`(놓을 물체의 미리보기). UE의 여섯 파생 클래스 가운데 중간 기반(`_Trace`, `_ActorPlacement`의 기반 등)을 합친 것이다.
- 추적은 물리 질의와 콜리전 프로필을 쓴다. 가늠쇠(`TargetReticle`)는 조준 Actor에 붙는 Actor로, 유효한지와 대상을 받는다.
- `WaitTargetsTask`는 클래스로 새로 만들거나 이미 만든 조준 Actor를 받는다. 새로 만든 것은 task가 끝날 때 없앤다. 받은 것은 부른 쪽의 것이다.

## 7.5 막힌 것(AB5b)

- 컴포지션 재생(`PlayMontageAndWait`): 끝남·블렌드 아웃·끊김·취소를 따로 알린다. 능력이 끝나면 멈출지 옵션이다. [AnimationComposition](../AnimationComposition/README.ko.md) 재생이 선행이다.
- 밀기·당기기·점프·이동 힘·상수 힘: 캐릭터 이동의 root motion 소스가 선행이다.
