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
- 오류: 능력이 돌고 있지 않으면 `NotReady`(`OnEnd` 안도), 크기 계산과 `CanActivate` 안이면 `Busy`, 값이 틀리면 `InvalidArgument`, 함수 안에서 또 시작하기를 4.1절의 깊이보다 많이 겹치면 `CapacityExceeded`, 할당 실패. 오류면 함수를 부르지 않고 아무것도 남지 않는다.
- 함수는 능력의 함수와 같은 자리다. 능력을 끝내고, 비용을 내고, 다른 task를 시작하고, 컴포넌트를 World에서 빼도 된다. 자신을 다시 시작시키면 그 함수가 끝난 뒤에 시작한다(6.8절의 `Deferred`).
- 능력이 끝나면 나중에 시작한 것부터 함께 끝난다. 그때부터는 함수를 부르지 않는다. `AbilityStateTask`만 다르다(7.2절). 앞의 시작에 건 함수가 다음 시작에 불리는 일도 없다. `OnEnd`를 부를 때는 이미 모두 끝났다(6.8절). task가 끝나면서 컴포넌트를 World에서 빼도 `OnEnd`는 한 번 부른다.
- 듣는 대상(`target`)은 Actor나 능력 컴포넌트다. 비우면 자신이다. 능력 체계가 없는 대상이면 `NotFound`다. UE는 조용히 영원히 기다린다. 기다리는 동안 대상이 World를 떠나면 더 올 것이 없고, task는 능력이 끝날 때 끝난다. 다만 떠나면서 끝나는 능력과 효과가 태그를 돌려놓는 것은 떠나기 전의 일이라 알릴 수 있다.
- 능력이 아닌 곳에서 만든 `GameplayTask`도 능력을 주인으로 삼을 수 있다. 똑같이 능력과 함께 끝난다. 돌고 있지 않은 능력이면 바로 끝나고 Error를 남긴다.

**직접 만드는 task.** `AbilityTask`를 상속하고 `StartNew<그 task>(ability, 함수, 값들)`로 `Start`를 만든다. 값을 확인하고 필요한 것을 얻는 일은 `Prepare()`에서 한다. 여기서 실패하면 시작하지 않은 것이고 `Start`가 그 오류를 돌려준다. Actor를 만드는 것처럼 게임 코드를 부르는 일도 여기서 할 수 있다. 그 코드가 능력을 끝냈으면 `Start`는 `NotReady`다. `Activate()`와 `OnDestroy(ownerFinished)`를 재정의하고, 게임의 함수는 `Notify(...)`로 감싸 부른다. `Notify`는 능력이 아직 그 시작으로 도는지 보고, 도는 동안만 부른다. UE의 `ShouldBroadcastAbilityTaskDelegates`다. 감시 함수에서 부르고 그 뒤에도 자신을 쓰려면 먼저 `SharedFromThis()`로 쥔다. 함수가 능력을 끝내면 task가 사라질 수 있다. 시간이 필요하면 `SetTimer(seconds)`를 부르고 `OnTimer()`를 재정의한다. timer는 task마다 하나다. 되풀이하는 일은 `SetTimerAt(time)`으로 때를 정하면 오차가 쌓이지 않는다. `OnTimer()` 안에서 이미 지난 때를 정하면 1ms 뒤가 된다. 1ms 뒤가 이번 프레임을 넘으면 다음 프레임이다. 우선순위 때문에 멈춘(`Pause`) task의 timer는 계속 흐른다. UE와 같다.

**시각.** timer는 효과와 같은 World의 일정(4.4절)이 센다. 한 프레임에 여럿이 겹쳐도 시각 순서대로 하고, 그동안의 지금은 그 일의 시각이다. 그래서 0.1초마다 쏘는 능력은 프레임이 느려도 같은 수를 쏜다. 같은 시각이면 효과의 주기와 끝남이 먼저이고 timer가 뒤다. 5초짜리 효과와 5초를 기다리는 능력이면 능력은 효과가 끝난 상태를 본다. 0초는 게임 시간이 흐르는 다음 프레임이다. 프레임이 1ms보다 짧아도 그렇다. 0보다 크고 1ms보다 짧으면 1ms로 한다. 한 프레임 안에서 끝없이 되풀이되지 않게 하는 한도다(4.3절과 같다).

**자식 task.** task가 다른 task를 써서 일을 나눌 때 `GameplayTask::AddChildTask(child)`로 맡는다. 부모가 끝나면 자식도 끝난다. 자식의 주인은 그대로 능력이다. 다른 능력의 task를 맡아도 되고, 그때는 부모와 함께 끝난 것을 그 능력에 알린다. UE의 `ChildTask`는 하나뿐이고 부모가 끝나도 자식을 끝내지 않는다.

## 7.2 목록

| 단계 | Rocks | UE | 기다리는 것 |
|---|---|---|---|
| AB5a1 | `WaitDelayTask`·`RepeatTask` | `WaitDelay`·`Repeat` | 시간, 간격마다 몇 번 |
| AB5a1 | `WaitEventTask` | `WaitGameplayEvent` | 태그 이벤트. 한 번이나 계속, 정확히나 하위까지, 다른 대상 |
| AB5a1 | `WaitTagTask`·`WaitTagCountTask`·`WaitTagQueryTask` | `WaitGameplayTagAdded`·`…Removed`·`…CountChanged`·`…Query` | 태그 |
| AB5a2 | `WaitAttributeChangeTask`·`WaitAttributeTask`·`WaitAttributeRatioTask` | `WaitAttributeChange`·`…Threshold`·`…RatioThreshold` | 수치가 바뀜, 문턱을 넘음, 두 수치의 비 |
| AB5a2 | `WaitEffectTask` | `WaitGameplayEffectApplied_Self/_Target`·`…BlockedImmunity` | 효과를 받음, 걺, 면역이 막음 |
| AB5a2 | `WaitEffectRemovedTask`·`WaitEffectStacksTask` | `WaitGameplayEffectRemoved`·`…StackChange` | 붙은 효과 하나 |
| AB5a2 | `WaitAbilityTask` | `WaitAbilityActivate`·`WaitAbilityCommit` | 능력이 시작함, 비용을 냄, 끝남 |
| AB5a2 | `WaitInputTask` | `WaitInputPress`·`WaitInputRelease` | 이 능력의 입력. 기다린 시간을 준다 |
| AB5a2 | `WaitConfirmTask` | `WaitConfirmCancel`·`WaitCancel` | 확인과 취소. 컴포넌트의 `Confirm()`·`CancelTargeting()` |
| AB5a2 | `AbilityStateTask` | `StartAbilityState` | 이름 붙은 상태. 능력이 끝나거나 상태를 끝내면 알린다 |
| AB5a3 | `WaitTouchTask` | `WaitOverlap` | 몸 Actor의 겹침·부딪침 |
| AB5a3 | `WaitMovementModeTask`·`WaitVelocityTask` | `WaitMovementModeChange`·`WaitVelocityChange` | 캐릭터 이동 |
| AB5a3 | `Ability::SpawnActor`(task가 아님) | `SpawnActor` | 권한이 있는 쪽에서 Actor를 만들고 준비한 뒤 시작시킨다 |
| AB5a3 | `MoveToLocationTask` | `MoveToLocation` | 정한 시간에 옮김(커브 가능) |
| AB5a4a | `WaitTargetsTask` | `WaitTargetData`·`VisualizeTargeting` | 조준 결과(7.4절). 확인 없이 보기만 하는 것은 옵션이다 |
| AB9 | `NetSyncTask` | `NetworkSyncPoint` | 네트워크. 10장에서 만든다 |

UE의 `WaitConfirm`은 서버가 예측을 확인하기를 기다리는 것이라 AB9에서 본다.

**AB5a1의 세부.**

- `WaitDelayTask::Start(ability, seconds, 함수())`. 시간은 게임 시간이다. 음수나 유한하지 않은 값이면 `InvalidArgument`다.
- `RepeatTask::Start(ability, {.interval, .count}, 함수(const RepeatStep&))`. 처음 한 번은 바로 하고, 그 뒤로 간격마다 해서 모두 `count`번이다. `RepeatStep`은 `{index, isLast}`다. `n`번째의 시각은 시작에 `n × interval`을 더한 것이라 오차가 쌓이지 않는다. `count`가 0이거나 `interval`이 1ms보다 짧으면 `InvalidArgument`다. UE는 간격이 0이면 한 번만 하고 영원히 기다린다.
- `WaitEventTask::Start(ability, {.tag, .exact, .target, .once}, 함수(const AbilityEventData&))`. `exact`가 거짓이면 하위 태그의 이벤트도 듣는다. `once`는 기본이 참이다. UE의 기본도 한 번이다. 이벤트는 부르는 동안만 유효하다. 뒤에 쓰려면 `TryClone`으로 베낀다.
- 이벤트를 받으면 `triggers`로 시작하는 능력이 먼저이고, 기다리던 함수가 그다음이다. UE와 같다. 다만 그 이벤트로 막 시작한 능력이 같은 태그를 기다리기 시작했으면, 이번 이벤트는 듣지 않는다. UE는 듣는다. 콤보의 첫 이벤트가 두 번째 단계까지 넘기는 일이 생긴다.
- 능력 밖에서 이벤트를 들으려면 컴포넌트의 `WatchEvents(tag, 함수, exact)`를 쓴다. task도 이것을 쓴다.
- `WaitTagTask::Start(ability, {.tag, .until, .target, .once}, 함수())`. `until`은 `Present`나 `Absent`다. 하위 태그도 가진 것으로 본다. 이미 그러면 바로 부른다. `once`가 거짓이면 그 뒤로도 그렇게 될 때마다 부른다.
- `WaitTagCountTask::Start(ability, {.tag, .target}, 함수(uint32))`. 수가 바뀔 때마다 그때의 수를 준다. 시작할 때는 부르지 않는다. 마지막으로 준 수(처음에는 시작할 때의 수)와 같으면 부르지 않는다. 끝낼 때까지 듣는다.
- `WaitTagQueryTask::Start(ability, query, {.until, .target, .once}, 함수())`. `until`은 `Matches`나 `Fails`다. 이미 그러면 바로 부르고, `once`가 거짓이면 어긋났다가 다시 그렇게 될 때마다 부른다. 빈 질의나 사전에 없는 태그가 있는 질의면 `InvalidArgument`다. UE는 조용히 영원히 기다린다.
- 상태를 기다리는 task는 `AbilityConditionTask`를 상속한다. 지금 그런지를 `Holds()`로 답하고, 바뀌었을 만한 때마다 `Review()`를 부르면 된다. 태그의 둘이 이것을 쓴다. 게임도 쓸 수 있다.
- 받은 이벤트나 이미 이루어진 상태로 서로를 끝없이 시작시키면 4.1절의 깊이 한도에서 끊고 Error를 남긴다.
- 태그의 알림은 2.5절을 따른다. 같은 처리 안에서 생겼다 사라진 태그는 알리지 않으므로 기다리던 것도 깨우지 않는다.
- 감시자 안에서 태그나 수치를 바꾸고, 기다리기 시작하고, 도로 바꾸면 알리지 않는다. 밖에서 보면 바뀐 적이 없기 때문이다. 그 사이에 시작한 task는 다음 변화 때 따라잡는다. 효과를 잠시 뗐다가 다시 붙이는 코드는 task를 그 뒤에 시작한다.
- 알림이 온 변화는 앞의 감시자가 도로 바꿨어도 `WaitTagTask`가 듣는다. 뒤의 `WaitAttributeTask`도 같다. 질의와 수는 알림이 온 때의 태그를 본다.
- 한 번에 밀린 알림이 2.5절의 한도를 넘어 버려지면, 기다리던 task는 다음 변화 때 따라잡는다.

**AB5a2의 세부 — 수치.**

- `WaitAttributeChangeTask::Start(ability, {.attribute, .target, .once}, 함수(const AttributeChange&))`. 바뀔 때마다 부른다. 시작할 때는 부르지 않는다. 시작하기 전에 바뀌었는데 아직 알리지 않은 것도 부르지 않는다. 맞아서 시작한 능력이 자신을 시작시킨 피해를 다음 피해로 듣지 않게 한다. `old`는 마지막으로 준 값이고, 처음에는 시작할 때의 값이다. UE의 `WithTag`·`WithoutTag`(바꾼 효과의 원본이 가진 태그)는 두지 않는다. 수치의 알림은 효과의 처리가 끝난 뒤에 와서 그 태그가 남아 있지 않다. 그렇게 고르려면 `WaitEffectTask`의 질의를 쓴다.
- `WaitAttributeTask::Start(ability, {.attribute, .until, .value, .target, .once}, 함수())`. `until`은 `AttributeComparison`(`Less`, `LessOrEqual`, `Greater`, `GreaterOrEqual`, `Equal`, `NotEqual`)이다. 이미 그러면 바로 부르고, `once`가 거짓이면 어긋났다가 다시 그렇게 될 때마다 부른다. UE의 문턱 task는 넘을 때와 돌아올 때를 한 함수로 알린다. Rocks에서는 반대 조건의 task를 하나 더 시작한다.
- `WaitAttributeRatioTask::Start(ability, {.numerator, .denominator, .until, .ratio, .target, .once}, 함수())`. 체력이 최대 체력의 20% 아래가 되는 때다. 시작할 때는 바로 보고, 그 뒤로는 둘 가운데 하나가 바뀐 다음 프레임에 본다. 최대 체력과 체력을 잇달아 올리는 동안의 비에 깨지 않게 한다. UE도 1ms 뒤에 본다. 프레임마다 바뀌어도 미루고 또 미루지 않는다. 분모가 0이면 비를 셀 수 없으므로 앞의 답을 그대로 둔다.
- 셋 모두 대상에 그 수치의 묶음이 없으면 `NotFound`다. UE는 0으로 본다. 기다리는 동안 묶음이 떨어지면 조건에 맞지 않는 것이다. 붙고 떨어지는 것은 알리지 않으므로(2.3절), 다시 붙은 뒤에는 수치가 바뀔 때 본다. `once`가 거짓이면 그때 맞는 것은 새로 맞은 것이라, 떨어지기 전에 이미 불렀어도 또 부른다. `WaitAttributeChangeTask`의 `old`는 새 묶음의 값이다.

**AB5a2의 세부 — 효과.**

- `WaitEffectTask::Start(ability, {.when, .query, .periodic, .target, .once}, 함수(const AbilityEffectEvent&))`. `when`은 `Received`(대상이 받음), `Given`(대상이 원본인 효과가 어딘가에 적용됨), `Blocked`(대상의 면역이 막음)다. `periodic`을 켜면 `Received`와 `Given`은 붙은 효과의 주기 실행도 듣는다. `Blocked`와 함께 켜면 `InvalidArgument`다.
- `query`는 `const AbilityEffectQuery*`이고 `Start` 안에서 베낀다. null이면 모두 듣는다. 빈 질의는 아무것도 고르지 않으므로 `InvalidArgument`다. UE는 원본·대상·효과·주는 태그의 조건 여덟 칸을 받는다. 대상이 그때 가졌던 태그는 질의에 없으므로 함수가 알림의 `TargetTags()`를 본다.
- 이 거르기는 `WatchEffects`의 함수도 쓸 수 있게 알림에 둔다. `AbilityEffectEvent::Matches(query) → Result<bool>`, `SourceTags()`, `TargetTags()`다.
- 효과가 준 태그로 시작한 능력이 `Received`를 기다리기 시작하면 그 효과도 듣는다. 적용의 알림은 효과가 다 붙은 뒤에 오기 때문이다. UE와 같다. 자신을 시작시킨 효과를 빼려면 `query`로 고른다.
- 함수가 같은 효과를 또 적용해 끝없이 도는 것은 4.1절의 한도가 끊는다. UE는 같은 효과가 겹치는 것을 막는다.
- `WaitEffectRemovedTask::Start(ability, effect, 함수(AbilityEffectRemoval))`. 이미 없으면 `None`으로 바로 부른다. 대상이 World를 떠나 사라진 것은 `ComponentLeft`다. 지우는 가운데 부른 게임 코드가 대상을 World에서 뺐으면 처음 지운 까닭이 온다. 빈 handle이면 `InvalidArgument`다. 즉시 효과의 결과를 그대로 넘긴 것이다.
- `WaitEffectStacksTask::Start(ability, effect, 함수(const AbilityEffectEvent&))`. 쌓인 수가 바뀔 때마다 부른다. 효과가 사라지면 부르지 않고 끝난다. 없는 효과면 `NotFound`다.

**AB5a2의 세부 — 능력, 입력, 확인.**

- `WaitAbilityTask::Start(ability, {.when, .with, .without, .query, .includeTriggered, .target, .once}, 함수(const AbilityEvent&))`. `when`은 `Started`, `Committed`, `Ended`다. `with`와 `without`은 능력의 태그(부여할 때 더한 것도 든다)에 묻고, `query`는 `const tags::TagQuery*`이고 베낀다. 정한 것은 모두 맞아야 한다. 모두 비면 모든 능력이다. 기다리는 능력 자신이 비용을 내거나 같은 능력이 또 시작한 것도 듣는다. UE와 같다.
- 이벤트나 태그로 시작한 능력은 `includeTriggered`를 켰을 때만 `Started`로 듣는다. 다른 `when`에는 뜻이 없어 함께 켜면 `InvalidArgument`다.
- 능력의 알림 `AbilityEvent`에 `tags`를 더한다. 아직 읽고 있거나 읽지 못한 능력이면 null이다. 읽은 능력이면 `Removed`에도 있다.
- `WaitInputTask::Start(ability, until, 함수(double 기다린 초))`. `until`은 `Pressed`(새로 누름), `Held`(누르고 있음), `Released`(누르고 있지 않음)다. 뒤의 둘은 이미 그러면 바로 부르고 0초를 준다. 한 번 부르고 끝난다. UE의 `WaitInputRelease`는 이미 뗐으면 다시 누르고 뗄 때까지 기다리는 것이 기본이다. 짧게 누른 플레이어의 능력이 멈춰 있는 흔한 버그다.
- 능력의 `OnInputPressed`와 `OnInputReleased`가 먼저이고 task가 그다음이다. 그 함수 안에서 시작한 `Pressed`는 이번 누름을 듣지 않는다. 누름을 들은 함수가 떼고 또 누르기를 되풀이하면 4.1절의 깊이 한도에서 `PressInput`과 `ReleaseInput`이 `CapacityExceeded`로 거절한다. 거절한 것은 누른 수에 세지 않는다. 입력 태그가 없는 능력은 누르고 있지 않은 것이다.
- `WaitConfirmTask::Start(ability, {.cancelOnly}, 함수(ConfirmAnswer))`. 컴포넌트의 `Confirm()`과 `CancelTargeting()`이 답한다. 둘은 답을 들은 수를 돌려준다. 0이면 Esc를 메뉴에 넘기는 식으로 쓴다. 답하는 동안 새로 기다리기 시작한 것은 그 답을 듣지 않는다. 답을 들은 함수가 또 답하기를 되풀이하면 깊이 한도에서 끊는다. 입력 액션과 잇는 것은 AB5a4c에서 `AbilityInputMap`에 넣는다.

**AB5a2의 세부 — 이름 붙은 상태.** `AbilityStateTask::Start(ability, {.name, .endCurrent}, 함수(AbilityStateEnd))`는 조준하는 동안, 모으는 동안처럼 능력 안의 한 구간을 만든다. 구간이 어떻게 끝나든 함수를 한 번 부르므로 그 구간에 한 일을 되돌리는 자리다.

- `Ability::EndState(name)`이 그 이름의 상태를, `EndAllStates()`가 모두를 끝낸다. 끝낸 수를 준다. `endCurrent`는 기본이 참이고, 시작할 때 앞의 상태를 모두 끝낸다. 상태의 함수가 다른 상태를 끝내기를 되풀이하면 깊이 한도에서 `CapacityExceeded`다. 앞의 상태의 함수가 또 새 상태를 시작했으면 가장 나중에 시작한 것이 남는다.
- 함수에는 `Ended`나 `Interrupted`가 온다. 능력이 취소되어 끝나면 `Interrupted`다.
- 능력이 끝날 때 함수를 부르는 task는 이것뿐이다. `OnEnd`보다 먼저 부르고, 그 안은 `OnEnd` 안과 같다. 새 task는 시작하지 못한다. UE도 같다. task의 `EndTask()`를 직접 부르면 다른 task처럼 조용히 그만둔다.
- 게임이 만드는 task도 능력이 끝날 때 할 일이 있으면 `OnDestroy(true)`에서 기반을 부르기 전에 `NotifyEnding(...)`으로 감싸 부른다.

**AB5a3의 세부 — 기다리기.**

- `WaitTouchTask::Start(ability, {.when, .component, .filter, .once}, 함수(const HitResult&))`. `when`은 `OverlapBegan`(기본), `OverlapEnded`, `Hit`다. `component`는 들을 `PrimitiveComponent`다. null이면 몸 Actor의 루트이고, 루트가 `PrimitiveComponent`가 아니면 몸 Actor의 첫 `PrimitiveComponent`다. 하나도 없으면 `NotFound`다. UE의 `WaitOverlap`은 이름과 달리 부딪침만 듣고, 들을 것이 없으면 조용히 영원히 기다린다.
- `filter`는 `AbilityTargetFilter`(7.3절)다. 자신은 시작할 때의 몸 Actor다. `unique`를 켜면 같은 Actor를 한 번만 알린다. 오류는 `FilterAbilityTargets`와 같다.
- 새로 닿은 것만 듣는다. 시작할 때 이미 겹쳐 있던 것은 알리지 않는다. 겹침은 Actor가 `Playing`이 된 때부터 세므로, 만든 프레임에 이미 겹쳐 있던 것은 다음 프레임에 새로 닿은 것으로 온다. 그것까지 다루려면 `OverlappingComponents()`를 먼저 본다. `Hit`는 시뮬레이션하는 몸이면 닿아 있는 동안 스텝마다 온다(PhysicsModule 5.4절).
- 함수가 받는 `HitResult`의 `actor`와 `component`는 늘 상대다. sweep한 쪽이 상대일 때 물리의 hit는 자신을 가리키므로 task가 뼈와 body 번호까지 바꿔 준다. 이때 상대의 삼각형 번호와 물리 재질은 모른다. 쓸고 가다 닿은 것이 아니면(순간 이동, `OverlapEnded`) `actor`와 `component`, 상대 컴포넌트의 자리인 `location`과 `impactPoint`만 채운다. UE는 이때 원점을 준다. 그대로 `AbilityTargetData::AddHit`에 넣을 수 있다.
- 떠나기로 한 Actor와 닿은 것은 알리지 않는다. 다만 `OverlapEnded`는 상대가 사라져서 끝난 것도 알린다. 그러지 않으면 "대상이 나갈 때까지"를 기다리는 능력이 대상이 죽었을 때 멈춘다. 몸이 사라져서 끝난 겹침은 상대가 나간 것이 아니므로 알리지 않는다.
- 듣던 컴포넌트가 사라지면 더 들을 것이 없지만 task는 능력이 끝날 때까지 남는다. 몸이 바뀌어도 옮겨 듣지 않는다. 그럴 능력은 `OnAvatarSet`에서 다시 시작한다. 이동 모드도 같다.
- `WaitMovementModeTask::Start(ability, {.mode, .once}, 함수(const MovementModeChange&))`. `mode`는 `Optional<MovementMode>`이고 비면 모든 변화다. `MovementModeChange`는 `{previous, previousCustom, now, nowCustom}`이다. 바뀔 때만 듣고, 이미 그 모드여도 시작할 때는 부르지 않는다. UE와 같다. 바꾸는 가운데 들은 쪽이 또 바꿨으면 마지막 모드를 한 번 알린다. 몸이 `Character`가 아니면 `NotFound`다.
- `WaitVelocityTask::Start(ability, {.direction, .minimumSpeed, .once}, 함수())`. 속도의 `direction` 쪽 성분이 `minimumSpeed`(cm/s)보다 커지는 때다. 떨어지기 시작함은 `{0, 0, -1}`과 작은 값이다. `direction`은 길이를 보지 않는다. 이미 그러면 바로 부르고, 그 뒤로는 프레임마다 이동이 끝난 다음에 본다. `once`가 거짓이면 어긋났다가 다시 그렇게 될 때마다 부른다. 0이거나 유한하지 않은 값이면 `InvalidArgument`, 몸에 `MovementComponent`가 없으면 `NotFound`다. 그 컴포넌트가 사라지면 부르지 않고 끝난다.

**AB5a3의 세부 — Actor 만들기.** UE의 `SpawnActor` task는 아무것도 기다리지 않는다. 블루프린트가 만들기와 끝내기 사이에 값을 채우는 문법일 뿐이라 Rocks에서는 함수로 둔다.

- `Ability::SpawnActor(type, transform, prepare) → Result<ObjectHandle>`. 만들고, `prepare(ObjectHandle) → Result<void>`를 부르고, 시작시킨다. `prepare` 안에서는 아직 `OnAwake` 전이라 투사체의 속도나 피해 효과를 채우는 자리다. 실패를 돌려주면 그 Actor를 없애고 그 오류를 돌려준다. `prepare`는 뺄 수 있다.
- 소유자는 능력을 가진 Actor이고 원인(instigator)은 몸 Actor다. UE는 둘 다 비워 두어서 투사체가 누구의 것인지 따로 적어야 한다. 없애기로 한 Actor는 넣지 않는다. 죽으며 끝나는 능력이 `OnEnd`에서 폭발을 만들 수 있어야 한다.
- 권한이 없는 쪽이면 `WrongContext`다. 도는 능력이 아니면 `NotReady`이고, `OnEnd` 안에서는 부를 수 있다. `type`이 비었거나 Actor가 아니면 `InvalidArgument`, 등록되지 않은 클래스면 `NotFound`다. 클라이언트에는 AB9 전까지 능력이 없으므로 권한의 갈래는 그때 시험한다.
- 만든 Actor는 능력이 끝나도 남는다. 능력과 함께 없앨 것은 `OnEnd`에서 없앤다.
- 조준한 자리는 `AbilityTargetData::TargetLocation(index) → Optional<Vec3d>`로 읽는다. 맞은 자리면 `HitResult::location`, 고른 자리면 `AbilityTargetLocation::location`이다. Actor의 목록이나 게임이 만든 항목이면 비었다. UE의 `HasEndPoint`·`GetEndPoint`와 같다.

**AB5a3의 세부 — 옮기기.** `MoveToLocationTask::Start(ability, {.location, .seconds, .curves}, 함수(bool arrived))`는 몸 Actor를 정한 시간에 `location`(cm)으로 옮긴다. 뛰어들기, 끌려가기처럼 물리에 맡기지 않는 이동이다.

- `curves`는 `Span<const TangentCurve>`이고 `Start` 안에서 베낀다. 시간의 비(0–1)를 옮긴 비로 바꾼다. 없으면 고르게, 하나면 세 축에 같이, 셋이면 X·Y·Z에 하나씩 쓴다. 다른 수면 `InvalidArgument`다. 커브의 값은 0과 1 밖이어도 되므로 지나쳤다가 돌아올 수 있다. 다만 시작과 끝의 높이가 같으면 Z 커브로도 솟지 않는다. UE도 같다.
- 옮기는 동안 벽을 보지 않는다. 끝에서는 `Actor::TeleportTo`(PhysicsModule 5.6절)로 놓으므로, 그 자리가 막혔으면 가까운 빈자리에 선다. 회전은 바꾸지 않는다.
- 몸이 `Character`면 옮기는 동안 이동 모드를 `Custom`으로 둔다. 중력과 입력이 끼어들지 않는다. task가 어떻게 끝나든 그때도 `Custom`이면 `Falling`으로 돌려놓는다. 다음 이동이 바닥을 찾아 걷기로 바꾼다. UE와 같다. 다만 돌려놓은 다음에 함수를 부른다. UE는 함수가 정한 모드(매달리기 등)를 덮어쓰고, 함수가 이어서 시작한 이동의 모드도 푼다. 한 몸을 둘이 함께 옮기면 자리를 서로 덮어쓰므로, 이어서 옮기려면 함수 안에서 시작한다.
- `arrived`는 끝에 놓았는지다. 빈자리가 없어서 놓지 못했거나, 옮기는 동안 몸이 사라지거나 바뀌었거나, 그 Actor를 옮길 수 없으면 거짓이다. UE는 몸이 사라지면 조용히 끝나고, 놓지 못했어도 도착했다고 알린다.
- `seconds`는 게임 시간이다. 1ms보다 짧으면 1ms로 한다. 음수나 유한하지 않은 값이면 `InvalidArgument`, 몸이 없으면 `NotFound`다.
- 네트워크에서 다른 쪽에 보이는 것은 AB9에서 본다.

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
- 사라진 Actor와 `AbilityTargetActors`의 빈 handle은 늘 뺀다. 비게 된 `AbilityTargetActors`는 항목째 뺀다.
- Actor가 없는 `HitResult`(벽)는 `self`나 `requiredClass`를 정했으면 맞지 않는 것이고, `unique`에는 걸리지 않는다. UE는 거르기만 하면 늘 뺀다.
- `AbilityTargetLocation`과 게임의 항목은 그대로 둔다.
- 직접 짠 조건은 조준 Actor의 `AcceptsTarget`(7.4절)으로 넣는다. 능력은 받은 목록을 스스로 거를 수 있어 따로 객체를 두지 않는다.

## 7.4 조준

조준하는 동안 World에 `AbilityTargetActor`를 하나 두고, `WaitTargetsTask`가 그것이 고른 대상을 능력에 넘긴다. 조준 Actor는 그 쪽 플레이어에게만 있고 복제하지 않는다. AB5a4를 셋으로 나눈다.

| 단계 | 내용 |
|---|---|
| AB5a4a | `WaitTargetsTask`, `AbilityTargetActor`, `AbilityTargetSource`, `TargetTraceActor`, `TargetRadiusActor` |
| AB5a4b | `TargetReticle`, `TargetGroundActor`, `TargetPlacementActor` |
| AB5a4c | 확인과 취소의 입력 액션(`AbilityInputMap`, 쿠킹) |

**기다리기.** `WaitTargetsTask::Start(ability, {.type, .actor, .confirm, .seconds, .once}, 준비, 함수(TargetAnswer, const AbilityTargetData&))`.

- `type`(`ClassRef<AbilityTargetActor>`)이면 task가 몸 Actor의 자리에 만들고, 끝날 때 없앤다. `준비(ObjectHandle) → Result<void>`는 만든 뒤 `OnAwake` 전에 부른다. 반지름이나 거리를 채우는 자리다. 뺄 수 있다. `actor`(이미 있는 `AbilityTargetActor`)를 주면 그것을 쓰고 없애지 않는다. UE는 받은 것도 없앤다. 여러 번 조준하는 능력이 하나를 계속 쓰지 못한다. 둘 가운데 정확히 하나를 정하지 않으면 `InvalidArgument`다. 다른 task가 쓰는 조준 Actor면 `Busy`다. 만드는 동안 그 Actor가 스스로 다른 조준에 쓰였으면 Error를 남기고 `Cancelled`다. 만드는 동안 그 Actor가 능력을 끝냈으면 `NotReady`이고 Actor도 없앤다.
- 만든 Actor의 소유자는 능력을 가진 Actor, 원인은 몸 Actor다. 떠나기로 한 소유자는 비운다. 몸이 없거나 떠나기로 했으면 `NotFound`다. 조준은 보여 주는 일이므로 권한을 보지 않는다.
- `confirm`은 셋이다. `Instant`는 시작하자마자 고른다. `Ask`(기본)는 컴포넌트의 `Confirm()`을 기다린다. `Never`는 확인을 듣지 않는다. 조준 Actor가 스스로 `SubmitTargets()`를 부르거나, 보기만 할 때 쓴다. UE의 `Instant`, `UserConfirmed`, `Custom`이다.
- `once`가 거짓이면 고를 때마다 부르고 계속 조준한다. 포격 지점 셋을 찍는 능력이다. UE의 `CustomMulti`다. `Instant`와 함께 끄면 `InvalidArgument`다.
- `seconds`는 조준할 수 있는 게임 시간이다. 0이면 정하지 않는다. 다 되면 `TimedOut`이다. UE의 `VisualizeTargeting`은 `Never`와 `seconds`다.
- `TargetAnswer`는 `Chosen`, `Cancelled`, `TimedOut`이다. 대상은 `Chosen`일 때만 있다. 마지막 답이면 조준을 끝낸 다음에 함수를 부른다. 그래서 함수 안에서 같은 조준 Actor로 또 시작해도 된다. 수치의 계산 안에서는 함수를 부르지 못하므로 그때의 `SubmitTargets()`와 `CancelTargets()`는 아무 일도 하지 않는다. 고르는 데 실패했으면(할당 실패 등) Error를 남기고 `Cancelled`다. 빈 목록도 고른 것이다. 반지름 안에 아무도 없으면 그렇다.
- `CancelTargeting()`은 `confirm`과 상관없이 듣는다. `Instant`는 끝난 뒤라 들을 일이 없다. 조준 Actor가 스스로 그만두려면 `CancelTargets()`를 부른다. UE는 `Custom`이면 취소를 직접 걸어야 한다.
- 조준 Actor가 `CanConfirm()`으로 거절하면 확인을 들었지만 아무 일도 없다. 조준은 이어진다. 놓을 수 없는 자리에서 버튼을 누른 것이다. `Instant`면 기다릴 것이 없으므로 `Cancelled`다. UE는 영원히 기다린다.
- 고르는 가운데와 고른 것을 넘기는 가운데에 또 고르려는 것은 듣지 않는다.
- 조준하는 동안 조준 Actor가 사라지면 다음 프레임에 `Cancelled`다. UE는 영원히 기다린다.
- 몸이 바뀌면 `Cancelled`다. 프레임마다, 그리고 고르기 직전에 본다. 남의 자리에서 고른 대상이 되기 때문이다.

**`AbilityTargetActor`.** `Actor`를 상속하는 추상 클래스다. 파생은 겨누는 것을 찾는 `OnAim()`과 그것을 넣는 `CollectTargets(AbilityTargetData&) → Result<void>`를 재정의한다. `CollectTargets`의 기본은 `AimActor()`를 넣는 것이다. 그래서 Actor 하나를 고르는 조준은 `OnAim()`과 `AimActor()`만 재정의하면 된다. 칸을 더한 파생은 `CheckSettings() const → Result<void>`에서 값을 검사하고 기반을 부른다. 그 오류를 `Start`가 돌려준다. 고르는 순간에 `OnAim`, `CanConfirm`, `CollectTargets`의 순서로 부르므로 앞 프레임에 찾은 것을 고르지 않는다.

- 조준하는 동안 프레임마다 카메라를 움직인 뒤 `OnAim()`을 부른다. 가늠쇠와 미리보기를 옮기는 자리다. 조준을 시작할 때도 한 번 부른다. 화면보다 한 프레임 늦지 않는다. 게임이 멈추면 부르지 않는다.
- `OnStartTargeting()`과 `OnStopTargeting()`은 조준이 시작하고 끝난 것이다. 받은 Actor는 여러 번 올 수 있다. `OnStopTargeting`은 Actor가 사라질 때도 온다.
- `CanConfirm() const`는 기본이 참이다.
- 루트는 만들 때 몸 Actor의 자리에 놓인 `SceneComponent` `base`이고 움직이지 않는다. 파생이 보여 줄 것을 붙인다.
- `filter`(`AbilityTargetFilter`)와 `AcceptsTarget(ObjectHandle) const`를 모두 지나야 대상이다. 직접 짠 조건(팀, 체력)은 `AcceptsTarget`을 재정의한다. UE의 필터 하위 클래스 자리다. 파생은 `Passes(actor)`로 둘을 함께 묻는다. 엔진의 조준 Actor는 한 Actor를 한 번만 고르므로 `unique`를 보지 않는다. `requiredClass`가 잘못되었으면 시작할 때 `FilterAbilityTargets`의 오류로 거절한다.
- `source`(`AbilityTargetSource`)는 시작점이다. `{object, socket, offset}`이다. `object`는 Actor나 `SceneComponent`이고, null이면 몸 Actor다. `socket`이 있으면 `object`의 그 socket이다. Actor면 그 socket을 가진 첫 컴포넌트를 찾는다. `offset`(cm)은 그 자리의 방향으로 더한다. 찾지 못한 socket은 Warning을 한 번 남기고 `object`의 자리를 쓴다. UE의 `LiteralTransform`은 위치가 고정된 Actor를 `object`로 준다.
- `TargetingAbility()`, `Avatar()`, `TargetingSystem()`으로 누구의 조준인지 본다. 조준하지 않을 때는 null이다.
- `debugDraw`를 켜면 찾은 것을 그린다. `TargetRadiusActor`는 범위만 그린다.

**`TargetTraceActor`.** 바라보는 곳에서 맞은 것 하나를 `HitResult`로 고른다.

- 두 번 추적한다. 먼저 카메라에서 바라보는 쪽으로 쏘아 화면 가운데의 점을 찾고, 다시 `source`에서 그 점을 지나 `maxRange`까지 쏜다. 3인칭에서 캐릭터 앞의 벽에 막힌 것을 바르게 안다. UE와 같다.
- 바라보는 곳은 몸을 조종하는 Controller의 `PlayerViewPoint`다. AI면 눈과 바라보는 방향이다. Controller가 없으면 `source`의 앞쪽이다. UE는 플레이어만 되고, AI면 죽는다.
- `radius`가 0보다 크면 두 번째는 구로 쓴다. 조준을 도와주는 자리다. UE에는 없다.
- 카메라의 추적은 `maxRange`의 구를 벗어나는 데서 끝난다. 3인칭의 카메라가 뒤에 있어도 사거리만큼 앞까지 본다. 카메라와 `source` 사이의 것은 지나친다. 몸 뒤에 선 사람을 겨누느라 뒤로 쏘는 일이 없다. UE는 카메라가 처음 본 것을 겨눈다. `traceAffectsAimPitch`를 끄면 첫 추적이 위아래 각을 바꾸지 않는다.
- `collisionProfile`이 비면 `Visibility` 채널을 막는 것과 Pawn을 맞는다. 엔진의 Pawn 프로필은 `Visibility`를 무시하므로 Pawn은 따로 찾는다. UE는 `Visibility`만 쏘므로 프로필을 정하기 전에는 캐릭터를 맞지 않는다. 프로필을 정하면 그 응답을 쓰고, 겹치기만 해도 맞은 것이다. 없는 프로필이면 `NotFound`로 시작하지 못한다.
- 맞은 순서대로 거르기를 지나는 첫 것이다. 겹친 것과, 기본 추적의 Pawn은 걸러지면 그 뒤를 본다. 막은 것이 걸러지면 거기서 끝난다. 벽 뒤의 적은 고르지 않는다. 게임이 `Visibility`를 막도록 바꾼 Pawn도 막은 것이다.
- 없애기로 한 Actor는 맞지 않는다. 그 body는 프레임의 끝까지 남아 있지만 조준은 그 뒤를 본다.
- 시작할 때 이미 겹친 것은 앞에 있을 때만 맞는다. 플레이어를 둘러싼 볼륨, 구가 닿아 있는 바닥, 등 뒤에 붙은 아군이 조준을 막지 않게 한다. UE는 겹친 것을 모두 맞은 것으로 본다.
    - 구가 닿아 있는 벽은 구의 가운데가 가는 선이 지나면 앞에 있는 것이다. 벽에 붙어 서도 벽 너머를 고르지 않는다. Pawn은 선이 비켜 가도 닿은 자리가 앞쪽이면 된다. 여럿이면 앞으로 먼저 만나는 것이다.
    - 선이 막는 것이나 Pawn 안에서 시작했으면 그것을 맞는다. 카메라의 추적은 겹친 것을 모두 뺀다.
- `maxRange`나 `radius`가 음수이거나 유한하지 않으면 `InvalidArgument`로 시작하지 못한다. `TargetRadiusActor`의 `radius`도 같다.
- 맞지 않으면 `actor`가 null이고 끝난 자리를 `location`에 채운 `HitResult`를 고른다. 막은 것이 걸러졌으면 막힌 자리다. UE는 이때도 벽 너머의 끝점을 준다. `needsHit`를 켜면 맞지 않았을 때 `CanConfirm`이 거짓이다.
- 몸 Actor와 `source`의 Actor, 조준 Actor는 맞지 않는다.
- `Aim()`과 `HasHit()`는 지금 겨누는 것이다. 화면과 가늠쇠가 쓴다.

**`TargetRadiusActor`.** `source`에서 `radius`(cm) 안에 있는 Actor를 모두 `AbilityTargetActors` 하나로 고른다. 형상이 구에 겹치면 안에 있는 것이다. 기본은 Pawn만 찾는다. `pawnsOnly`를 끄면 모든 물체를 찾는다. Actor마다 한 번이고 가까운 순서다. 그래서 앞의 셋만 쓰는 능력을 바로 만들 수 있다. UE의 순서는 물리가 찾은 순서다. 벽에 가린 것과 몸 Actor도 고른다. 몸은 `filter.self`로 뺀다. 아무도 없으면 빈 목록이다.

**가늠쇠 — `TargetReticle`.** 조준하는 동안 겨누는 자리에 두는 Actor다. 모양은 게임이 파생 클래스에 컴포넌트로 넣는다. 조준 Actor의 `reticleClass`(`ClassRef<TargetReticle>`)에 정하면 조준을 시작할 때 만들고 끝날 때 없앤다. 비면 두지 않는다. 등록되지 않은 클래스면 조준을 시작하지 못하고 그 오류를 돌려준다. 만들다가 실패하면 Error를 남기고 가늠쇠 없이 조준한다.

- 프레임마다 `OnAim` 다음에 조준 Actor의 `AimLocation() const`에 놓는다. 엔진의 셋은 이것을 정해 두었다. 기본은 `AimActor()`의 자리이고, 없으면 몸 Actor의 자리다. `AimActor() const`는 겨누는 Actor다. 기본은 Sparks의 `ReceiveAim`이 찾은 것이고(9.5절), 없으면 null이다. 게임의 조준 Actor는 둘을 재정의하면 된다.
- `CanChoose()`는 지금 고를 수 있는지(조준 Actor의 `CanConfirm`)이고 `TargetActor()`는 겨누는 Actor다. 처음 놓을 때와 둘 가운데 하나가 바뀔 때 `OnAimChanged()`를 부른다. 색을 바꾸는 자리다. UE의 `OnValidTargetChanged`와 `OnTargetingAnActor`다.
- `snapToActor`를 켜면 겨누는 Actor가 있을 때 그 Actor의 자리에 놓는다.
- `facing`(`TargetReticleFacing`)은 `World`(기본, 돌리지 않음), `SourceLevel`(시작점을 보되 눕지 않음), `Source`(시작점을 봄)다. 시작점과 같은 자리면 돌리지 않는다.
- 크기는 조준 Actor의 `reticleScale`이다. 폭발의 반지름을 바닥에 보이는 데 쓴다. UE는 값만 넘기고 게임이 적용한다.
- 가늠쇠의 충돌은 끈다. 겨누는 추적에 맞지 않는다.

**`TargetGroundActor`.** `TargetTraceActor`를 상속한다. 바라보는 곳 아래의 바닥을 `HitResult`로 고른다. `location`은 물체의 밑을 둘 자리이고, `impactPoint`가 바닥에 닿는 자리다. 기울어진 바닥에서 크기가 있는 물체는 옆으로 닿으므로 `location`이 바닥보다 조금 높다.

- 먼저 `TargetTraceActor`처럼 겨눈다. 맞은 면에서 1cm 떨어진 자리(맞지 않았으면 끝난 자리)에서 곧게 아래로 1km까지 쏘아 바닥을 찾는다. 벽을 보면 그 벽 아래의 바닥이다.
- 바닥은 막는 것이고, Pawn이 아니고, 거르기를 지나고, 기울기가 `maxSlope`(도) 안이어야 한다. `maxSlope`의 기본은 90이라 기울기를 보지 않는다. 겹치기만 하는 것은 바닥이 아니므로 지나친다. Pawn을 위에서 보면 그 발밑을 고른다. UE는 머리 위를 고른다.
- `collisionRadius`(cm)가 0보다 크면 그만한 물체가 설 자리를 찾는다. `collisionHeight`가 지름보다 크면 캡슐이고 아니면 구다. 겨눈 자리에 들어가지 않으면 시작점 쪽으로 당기며 처음 맞는 자리를 고른다. 간격은 반지름의 절반(20–50cm)에서 시작하고, 멀어질수록 당긴 거리의 1/10로 넓힌다. UE는 늘 좁은 간격이라 먼 하늘을 보면 프레임마다 수만 번 쓴다. 트인 바닥이면 겨눈 바로 그 자리다. UE는 늘 반지름만큼 당겨진 자리다.
- 시작점에서 반지름의 두 배 안에는 놓지 않는다. 몸과 겹치기 때문이다. UE와 같다.
- 자리를 찾지 못하면 `CanConfirm`이 거짓이다. 그때의 `AimLocation()`은 겨눈 곳의 바닥이고, 바닥도 없으면 겨눈 자리다. UE는 크기를 주지 않았으면 바닥이 없어도 확인을 받고 원점을 고른다.
- `radius`는 바라보는 추적에만 쓴다. `needsHit`는 보지 않는다. 바닥이 있어야 고르기 때문이다.
- 크기나 기울기가 음수이거나 유한하지 않으면, 기울기가 90보다 크면 `InvalidArgument`로 시작하지 못한다.

**`TargetPlacementActor`.** `TargetGroundActor`를 상속한다. 거기에 놓을 물체(`placedClass`)를 미리 보여 준다. 함정, 포탑, 벽을 놓는 능력이 쓴다. 고르는 것은 같다. 만드는 일은 능력이 `SpawnActor`로 한다.

- 미리보기는 그 클래스의 메시를 본뜬 다른 Actor다. `placedClass`의 Actor를 시작시키지 않은 채로 만들어 컴포넌트의 값만 베끼고 곧 없앤다. 그래서 놓을 물체의 `OnAwake`도 `OnStart`도 돌지 않는다. UE는 진짜로 만들어 `BeginPlay`까지 돌린 다음 메시를 떼어 온다. 미리보기만으로 포탑이 쏘거나 소리가 난다.
- 정적 메시, 인스턴스 메시, 스킨 메시를 계층과 socket 그대로 본뜬다. 머티리얼, 보임, 그림자도 베낀다. 스킨 메시는 기본 자세다. 메시가 아닌 컴포넌트와 게임이 만든 메시 종류는 보이지 않는다. `OnAwake`에서 더하는 컴포넌트도 없다.
- 미리보기는 충돌, 겹침, 내비게이션에 끼지 않는다. 덧씌우는 머티리얼, 인스턴스마다의 값, 강제 LOD는 베끼지 않는다.
- `previewMaterial`이 있으면 모든 슬롯에 쓴다. UE는 첫 슬롯만 바꾼다. `blockedMaterial`이 있으면 놓을 수 없는 자리일 때 그것을 쓴다. `previewMaterial` 없이 `blockedMaterial`만 정하면 `InvalidArgument`다.
- `placedRotation`은 미리보기의 방향이다. 조준하는 동안 바꿀 수 있다. 고른 자리에는 방향이 없으므로 능력은 이 값을 읽어 같은 방향으로 만든다.
- `placedClass`가 비었거나 Actor가 아니면 `InvalidArgument`, 등록되지 않았으면 `NotFound`로 시작하지 못한다. 미리보기를 만들다가 실패하면 Error를 남기고 미리보기 없이 조준한다. 가늠쇠와 함께 쓸 수 있다.

**입력(AB5a4c).** `AbilityInputMap`의 `confirmAction`과 `cancelAction`이 컴포넌트의 `Confirm()`과 `CancelTargeting()`을 부른다(6.7절). UE의 `ConfirmTargetCommand`와 `CancelTargetCommand`다. 듣는 조준이 있는 누름은 능력에 가지 않으므로, 능력을 시작하는 버튼으로 확인도 할 수 있다.

## 7.5 막힌 것(AB5b)

- 컴포지션 재생(`PlayMontageAndWait`): 끝남·블렌드 아웃·끊김·취소를 따로 알린다. 능력이 끝나면 멈출지 옵션이다. [AnimationComposition](../AnimationComposition/README.ko.md) 재생이 선행이다.
- 밀기·당기기·점프·이동 힘·상수 힘: 캐릭터 이동의 root motion 소스가 선행이다.
