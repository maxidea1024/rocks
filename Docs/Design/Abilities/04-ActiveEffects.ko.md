# 능력 체계 — 4. 효과의 적용과 수명

[목차](README.ko.md)

AB2의 뒤 절반이다. UE 원본은 `GA/Private/AbilitySystemComponent.cpp`의 `ApplyGameplayEffectSpecToSelf`와 `GA/Private/GameplayEffect.cpp`의 `FActiveGameplayEffectsContainer`다.

## 4.1 적용

```cpp
auto spec = source.MakeEffectSpec(burn, level);
spec.Value().SetCallerValue(tags::DamageAmount, 25.0f);
Result<AbilityEffectApplied> applied = source.ApplyEffectTo(target, spec.Value());
```

돌려주는 것은 `Result<AbilityEffectApplied>`이고, `AbilityEffectApplied{outcome, refusal, skippedModifiers, failedModifiers, addedStacks, effect}`다. `outcome`은 `Executed`(즉시)·`Attached`(시간 효과)·`Refused`다. UE는 즉시 효과가 성공했는지 handle로 알 수 없다.

효과의 원본은 `ApplyEffectTo`를 부른 컴포넌트가 아니라 적용 값을 만든 컴포넌트다(`context.sourceComponent`). 적용은 적용 값을 베껴 쓰므로 하나로 여러 대상에 적용해도 된다.

순서는 UE와 같다.

1. 권한 검사. 서버이거나 예측 스텝이어야 한다(10장).
2. 면역. 붙어 있는 효과의 `Immunity` 규칙이 막으면 `Immune`이다. 억제된 효과의 면역은 듣지 않는다. 막은 효과의 handle과 막힌 적용의 값을 `Blocked`로 알린다(4.7절).
3. 규칙마다 `CanApply`. 확률·태그 조건·직접 짠 조건이다.
4. 즉시 효과면 4.2절, 아니면 4.3절.
5. 규칙마다 `OnApplied`. 이어지는 효과와 `RemoveOther`가 여기서 간다.
6. `executeOnApply`인 주기 효과를 처음 한 번 실행한다. 새로 붙은 것과, 쌓으면서 주기를 다시 센 것(`stackPeriod`가 `Restart`)이다. 주기를 그대로 두고 쌓았으면 하지 않는다. 고른 것은 UE와 같다. UE는 다음 Tick에 한다. 같은 순서로 두되 프레임을 넘기지 않는다. 다른 효과를 지우는 규칙이 첫 피해보다 먼저인 것은 같다.
7. 양쪽에 알린다: 대상의 `Applied`, 원본의 `AppliedToTarget`. 6의 실행이 부른 게임 코드가 효과를 이미 지웠으면 둘 다 하지 않는다. `Removed`가 앞에 갔기 때문이다.

**대상에 없는 수치.** 변경의 수치가 대상에 없으면 그 변경만 건너뛴다(ABD14). 나머지 변경, 태그, 규칙, 연출은 그대로다. `skippedModifiers`가 몇 개인지 말하고, 이름은 Verbose 로그와 진단(11장)에 있다. 붙어 있는 동안 그 수치의 묶음이 생기면 그때부터 듣는다(2.2절). 변경이 모두 건너뛰어도 효과는 붙는다. 태그만 주는 효과와 같다.

**쓰지 못한 변경.** 즉시 효과의 변경을 바탕값에 쓰지 못했으면(할당 실패, 유한하지 않은 값) Error를 남기고 나머지를 이어 한다. `failedModifiers`가 몇 개인지 말한다. 직접 짠 계산이 낸 변경도 센다. 묶음의 `CanExecute`가 막은 것은 게임이 정한 일이라 세지 않는다.

적용 중 또 적용하는 깊이는 16까지다. 컴포넌트를 건너가며 불러도 이어 센다. 넘으면 Error 뒤 거절한다. 붙은 효과를 고치는 함수(4.4절)도 함께 센다. 알림을 받을 때마다 값을 또 바꾸는 게임 코드가 끝없이 돌지 않게 한다. 이때는 Error 뒤 `CapacityExceeded`다.

거절은 흔한 일이라 오류가 아니다. `refusal`은 `NotReady`·`Immune`·`Rule`·`StackOverflow`·`InvalidMagnitude`·`InvalidDuration`·`NoAuthority`·`TooDeep`이다. `Invalid…`와 `TooDeep`만 Error, `NotReady`만 Warning 로그가 있다. 이유는 그것을 만드는 단계에서 더한다. AB2c에는 `StackOverflow`·`InvalidMagnitude`·`InvalidDuration`·`TooDeep`이 있고, `Rule`은 AB3a, `Immune`은 AB3b에서 더한다.

잘못 부른 것과 할당 실패는 거절이 아니라 오류다: 등록되기 전이거나 `AbilityWorldSubsystem`이 없는 World(편집 World)면 `NotReady`, `ClampCurrent` 안이면 `Busy`, 태그 사전이 다르면 `InvalidArgument`, 태그 사전이 없는 World에 태그나 능력을 주거나 능력을 막으면 `Unsupported`. 그때는 이 효과가 한 일이 없다. 쌓으려다 실패해도 앞의 것이 그대로다. 단 넘침 효과는 이미 적용되었을 수 있다.

## 4.2 실행

즉시 효과와 주기마다 한다.

1. 대상의 태그와 `snapshot`이 아닌 대상 수치를 잡고, 변경의 크기를 셈한다.
2. 변경마다 태그 조건을 보고 `CanExecute` → `ClampBase` → 바탕값 쓰기 → `OnEffectExecuted`다.
   - 두 hook은 `AttributeExecution{attribute, op, magnitude, old, now, effect, data, context, level, stacks}`를 받는다. `CanExecute`가 거짓이면 그 변경만 하지 않는다. `magnitude`는 고쳐도 되고, 유한하지 않으면 Error 뒤 건너뛴다. 다른 칸을 고친 것은 보지 않는다.
   - `OnEffectExecuted`의 `old`와 `now`는 자르기까지 끝난 바탕값이다. 잘려서 그대로여도 부른다.
   - 다음 변경의 hook은 앞 변경의 결과를 본다. 수치의 알림은 모든 변경이 끝난 뒤에 한 번 간다.
3. 직접 짠 계산(5.6절)을 적은 차례대로 하고, 낸 변경도 같은 길로 간다.
4. 연출 신호 `Executed`를 보낸다. 신호의 크기에는 계산이 낸 변경도 든다. `cueNeedsModifier`가 켜져 있고, 변경이나 직접 짠 계산이 있는데 바꾼 것이 하나도 없으면 보내지 않는다. 둘 다 없는 효과는 늘 보낸다. UE와 같다.
5. 수치의 알림이 간 뒤 계산이 고른 이어지는 효과를 적용한다.
6. 규칙마다 `OnExecuted`다.

hook이 실행 중인 효과의 레벨이나 쓰는 쪽이 넣은 크기를 바꾸면 남은 변경부터 새 크기다. UE와 같다. hook이 그 효과에 쌓으면 이번 실행은 앞의 적용 값으로 끝낸다. hook이 그 효과를 지워도 남은 변경은 끝까지 한다.

## 4.3 쌓기와 붙이기

대상에 같은 에셋의 효과가 이미 있고 쌓기가 켜져 있으면 새로 붙이지 않고 쌓는다. `BySource`는 원본 컴포넌트도 같아야 한다. 원본이 없는 효과끼리는 쌓이지 않는다.

- 새 수 = 옛 수 + 새 수. 한도를 넘으면 한도까지다.
- 옛 수와 새 수의 합이 한도를 넘으면 넘침이다. 한도 5에 3개가 있고 4개가 오면 넘친 것이다. 처음 붙을 때부터 한도를 넘어도 같다. 쌓을 때는 UE 5.8의 지금 기본 동작과 같다(옛 동작은 이미 한도에 있을 때만이다). 처음 붙을 때는 다르다. UE는 쌓는 효과가 새로 붙을 때마다 한도를 보지 않고 `OverflowEffects`를 적용하고, 막기와 지우기를 켠 효과는 처음부터 붙지 못한다. Rocks는 한도를 넘었을 때만 한다.
  - `overflowEffects`를 한 번 적용한다. 레벨, 문맥, 쓰는 쪽이 넣은 크기, 처음 쏜 때의 원본 태그를 잇는다. 원본의 수치는 지금 잡는다. 원본이 사라졌으면 잡지 못한다. 이번만 더한 효과의 태그는 이어지는 효과에서 원본의 태그로 친다. 이 효과 자신의 태그(`EffectAssetTags`)는 잇지 않는다. UE와 같다. 이 효과가 붙어 있던 것을 지우거나 쌓을 수 있으므로 그 뒤의 수로 이어 간다.
  - `denyOverflow`가 아니면 한도까지 채우고 기간과 적용 값을 새로 한다.
  - `denyOverflow`이고 이미 한도였으면 거절이다. 기간도 새로 하지 않는다. 한도 아래였으면 한도까지 채운다.
  - `denyOverflow`와 `clearOnOverflow`가 모두 켜져 있으면 붙어 있던 것까지 지우고 거절이다.
- 적용 값은 새 것으로 바뀐다. 레벨이 다른 효과가 와도 새 레벨로 센다. UE와 같다. 규칙이 이미 준 능력은 그대로 잇는다.
- 바꾸는 방법: 옛 적용 값이 준 것(태그, 막기, 변경)을 모두 빼고 새 적용 값의 것을 넣은 뒤, 태그와 수치의 알림을 한꺼번에 한다. 둘 다 준 태그는 사라졌다 생기지 않는다. 변경은 앞의 것이 있던 자리에 넣는다. `Override`는 먼저 붙은 것을 쓰므로, 끝에 넣으면 쌓는 것만으로 이기던 `Override`가 진다. 실제로는 새 것을 먼저 넣고 앞의 것을 뺀다. 할당에 실패하면 앞의 것이 그대로다. 그래서 이번만 더한 태그(`grantedTags`)가 다르거나 에셋을 고쳐 사본이 바뀌었어도 빼는 것과 넣은 것이 짝이 맞는다. UE는 이 경우를 아직 처리하지 못한다고 적고 `ensure`로 알린다.
- 기간: `Refresh`는 처음부터, `Keep`은 그대로, `Extend`는 남은 시간에 더한다. `maxDuration`이 있으면 그것을 넘지 않는다. 주기: `Restart`는 처음부터, `Keep`은 그대로다. `Keep`인데 새 레벨의 주기가 다르면 다음 실행까지는 앞의 박자, 그 뒤부터 새 주기다.
- `scaleByStacks`면 크기는 쌓인 수를 곱한다. 더하기는 `크기 × 수`, 곱하기와 나누기는 `1 + (크기 − 1) × 수`, `MultiplyCompound`는 `크기^수`, `Override`는 그대로다. 결과가 유한하지 않으면 크기를 셈하지 못한 것과 같다.

붙이는 순서는 이렇다.

1. 대상 태그와 수치를 잡고 크기를 셈한다. 실패하면 거절이다. 붙은 것이 없다.
2. 기간을 셈한다. 대상의 `IncomingDuration`과 원본의 `OutgoingDuration` 수치가 있으면 곱한다. 두 수치는 `EffectDurationSet`에 있다. UE는 컴포넌트 자신에 숨은 수치 둘을 둔다. 묶음으로 두면 필요한 게임만 붙이고 화면과 저장도 다른 수치와 같다. 두 수치도 효과가 잡은 수치처럼 읽으므로 변경의 태그 조건이 듣는다. "기절의 기간만 30% 준다"가 된다. 그 뒤에 최대 기간으로 자른다. 1ms보다 짧으면 거절이다(ABD9). UE와 다른 점은 아래에 있다.
3. 칸에 넣고 억제된 상태로 시작한다. `serial`을 준다.
4. `ongoing` 태그 조건이 맞으면 억제를 푼다. 그때 변경을 합산에 넣고(주기 효과의 변경은 넣지 않는다 — 실행 때 바탕값을 바꾼다), 태그와 능력 막기를 걸고, 연출 신호를 켠다.

**기간의 셈과 UE.**

- 원본의 `outgoing`은 적용 값을 만들 때의 수로 굳고, 대상의 `incoming`은 적용할 때 읽는다. UE와 같다. 기간이 두 배인 동안 쏜 화살은 버프가 끝난 뒤에 맞아도 두 배다.
- 두 수치는 배수다. 따로 세어 곱한다. UE는 두 쪽의 변경을 합산 하나에 모으고 기간을 바탕값으로 센다. 그래서 10초 효과에 두 쪽이 ×1.5씩이면 UE는 20초, Rocks는 22.5초이고, `Add 5`는 UE에서 5초를, Rocks에서 배수 5를 더한다. 배수로 두면 값 하나만 보아도 뜻이 있어 화면과 저장에 다른 수치처럼 쓰고, 즉시 효과로 바탕값을 영구히 바꿀 수도 있다. 두 쪽이 서로의 변경을 몰라도 셈이 정해진다.
- 최대 기간을 셈한 값이 0 이하면 UE는 한도가 없는 것으로 본다. Rocks는 자른 기간이 1ms보다 짧아 거절한다. 한도가 없는 효과는 최대 기간을 비운다.
- 굳힌 수치는 수치의 합산 규칙(`StackRule`)도 함께 굳힌다. UE는 규칙을 베끼지 않아 굳힌 값에는 가장 센 감소 규칙이 듣지 않는다.

처음 억제를 푸는 것은 붙이기의 일부다. `periodInhibition`(4.4절)은 그 뒤에 다시 억제됐다 풀릴 때부터 듣는다. 그래서 `executeOnApply`와 `ExecuteAndRestart`를 함께 켜도 처음에 두 번 실행하지 않는다. 억제된 채 붙은 `executeOnApply` 효과는 처음 풀릴 때 한 번 실행한다.

**붙은 뒤의 계산 실패.** 살아 있는 값이 바뀌어 크기를 다시 셈하다 실패하면 앞의 크기를 그대로 쓰고 Error를 남긴다. 효과마다 실패가 이어지는 동안 한 번이다. 떼지 않는다. 붙은 뒤에 묶음이 생긴 수치의 변경은 앞의 크기가 없다. 그 변경은 넣지 않고 두었다가, 셈할 수 있게 되면 그때 넣는다. 주기 실행에서 실패하면 그 실행만 건너뛴다.

`AbilityEffectHandle{ObjectHandle component, uint64 serial}`이다. 세대가 있어 지난 handle은 아무것도 가리키지 않는다.

## 4.4 시간

World의 일정(`AbilityWorldSubsystem`)이 `(시각, 종류, 넣은 순서, 컴포넌트, serial)`을 시각 순으로 갖는다(ABD6). 매 프레임 지난 시각까지의 일을 차례로 한다. 자리는 World timer 다음이다(LateUpdate의 `TickableSubsystems`, [엔진 런타임](../EngineRuntime/15-TickDependencies.ko.md) 15장).

- 같은 시각이면 주기가 끝남보다 먼저다. 5초짜리 1초 주기 효과는 다섯 번(적용할 때 실행하면 여섯 번) 돈다. 화면이 멈췄다 한꺼번에 돌아도 같다.
- 주기의 시각은 앞의 시각에 더해 가지 않고 시작에서 `n × 주기`로 센다. 오래 돌아도 밀리지 않는다. 그래도 0.1초처럼 실수로 정확히 적지 못하는 주기는 마지막 실행이 끝남을 아주 조금 넘을 수 있다. 효과가 끝나며 사라질 때 다음 실행이 0.1ms 안이면 먼저 실행한다. UE도 끝날 때 남은 주기를 이렇게 본다. 그 실행이 부른 게임 코드가 기간을 늘렸으면 끝내지 않는다.
- 일을 하는 동안 능력 체계의 지금은 프레임의 시각이 아니라 그 일의 시각이다. 1.0초의 끝남이 건 3초짜리 효과는 프레임이 1.2초에 돌았어도 4.0초에 끝난다. 다른 컴포넌트에 건 것도 같다. 처리 밖에서 부른 적용은 World 시간을 쓴다.
- 일을 하는 동안 새로 생긴 일도 지난 시각이면 이번에 한다. 따라잡는 횟수에 한도를 두지 않는다. 대신 시간이 언제나 앞으로 가게 한다. 주기와 기간의 하한은 1ms다. 데이터의 값이 짧으면 데이터 오류, 계산한 값이나 호출자가 준 값이 짧으면 `InvalidDuration`이나 `InvalidArgument`로 거절한다.
- 시각은 World 게임 시간이다. pause와 시간 배율을 따른다.
- 일정이 비면 하는 일이 없다.
- 억제된 동안 기간은 흐르고 주기는 실행하지 않는다. 풀릴 때 `periodInhibition`이 정한다: `Continue`는 원래 박자, `Restart`는 풀린 때부터 다시, `ExecuteAndRestart`는 바로 한 번 하고 다시다. 억제된 동안 쌓여서 미룬 실행이 있으면 풀릴 때 한 번 하고, 박자는 그대로 이 규칙이 정한다.
- 일정은 프레임에 한 번 처리한다. 같은 프레임에서 먼저 돈 게임 코드에는 끝날 때가 지난 효과가 아직 보이고, 거기에 쌓거나 기간을 새로 할 수도 있다. UE도 같다.

끝날 때 `stackExpiration`이 `RemoveOneAndRefresh`면 하나를 빼고 기간을 새로 한다. 새 기간은 적용 값의 기간이고, `Extend`로 늘어난 전체가 아니다. `Refresh`면 빼지 않고 기간만 새로 한다. 둘 다 기간이 끝났다고 `DurationEnded`로 알린다. 게임이 그 알림에서 스스로 지울 때 `Refresh`를 쓴다. 쌓지 않는 효과는 이 칸을 보지 않고 사라진다.

`SetEffectDuration(handle, seconds)`·`AddEffectDuration(handle, seconds)`·`SetEffectLevel(handle, level)`·`SetEffectCallerValue(handle, tag, value)`로 붙은 효과를 고친다. 앞의 둘은 시작부터의 기간을 바꾸고 끝나는 때를 옮긴다. 이미 지난 때가 되면 다음 처리에서 끝난다. 쌓기나 끝남이 기간을 다시 셀 때는 효과의 원래 기간이다. 값이 그대로면 알리지 않는다. 일정을 처리하는 동안에는 가장 이른 끝이 지금 + 1ms다. 끝나는 알림에서 기간을 줄여도 시간이 앞으로 간다. 뒤의 둘은 크기를 다시 세고, 셈하지 못하면 `InvalidArgument`이고 앞의 값 그대로다. 기간과 주기는 다시 세지 않는다. UE와 같다.

## 4.5 잡아 둔 값

`snapshot`이면 만들 때의 수로 굳는다. 아니면 살아 있다. 원본의 공격력이 오르면 이미 건 버프의 크기도 오른다.

- 끈은 변경의 크기가 읽는 수치에만 건다. 기간만 읽는 수치에 걸면 자기 기간의 수치를 바꾸는 효과가 고리로 잡힌다. 주기 효과는 실행마다 크기를 새로 셈하므로 끈이 없다.
- 대상에 묶음이 없어 잡지 못한 대상의 수치는 묶음이 생길 때 다시 잡는다. 그 묶음의 바탕값을 자르기 전이다(2.2절). 직접 짠 계산이 없는 수치를 다른 값으로 갈음해 이미 듣고 있던 변경도 다시 센다.
- 수치의 합산마다 "나를 쓰는 효과"의 목록이 있다. 바뀌면 그 효과의 크기를 다시 세고, 그것이 바꾸는 수치를 다시 센다(2.4절).
- 원본 컴포넌트가 사라지면 그때의 값으로 굳는다. 0이 되지 않는다. UE는 합산을 공유 참조로 들고 있어 같은 결과다. 컴포넌트가 떠날 때 붙어 있던 효과를 모두 지우지만(2.6절), 그 변경을 합산에서 빼지는 않는다. 빼면 마지막 값에서 원본의 버프가 사라진다.
- 꺼진 변경(태그 조건이 맞지 않음)의 크기가 바뀌어도 읽는 쪽을 다시 센다. 자기에게 듣지 않는 변경이 다른 태그를 가진 효과에는 들을 수 있다.
- 다른 컴포넌트에 걸린 끈은 양쪽이 handle로 안다. 어느 쪽이 먼저 사라져도 남지 않는다.

## 4.6 지우기

`RemoveEffect(handle, stacks = 전부)`, `RemoveEffects(query, stacks = 전부)`, `RemoveEffectsWithTags(tags)`다. 뒤의 둘은 지우거나 줄인 효과의 수를 돌려준다. `RemoveEffectsWithTags`는 자신의 태그나 주는 태그 가운데 하나라도 `tags`에 들면 지운다. UE의 `RemoveActiveEffectsWithAppliedTags`다. 자신의 태그만 보는 `RemoveActiveEffectsWithTags`는 질의의 `assetTags`로 한다. 맞는 효과를 모두 고른 뒤에 지운다. 그래서 고르다가 할당에 실패하면 아무것도 지우지 않고, 지우는 동안 새로 붙은 효과는 남는다.

- 지운 알림을 받는 쪽이 다시 걸고 지우기를 되풀이할 수 있다. 적용과 같은 깊이(16)까지만 받고, 넘으면 Error를 남기고 `CapacityExceeded`다.
- 일부만 빼면 수와 크기만 바뀐다. 주기와 기간은 그대로다.
- 모두 빼면 연출 신호를 끄고, 태그와 막기를 풀고, 변경을 빼고, 일정에서 빼고, 규칙의 `OnRemoved`(이유: `Expired`·`Removed`·`Overflow`·`TagConditions`·`ComponentLeft`)와 알림을 부른다.
- 떨어질 때의 순서는 규칙의 `OnRemoved`, 끝나면 적용하는 효과(5.2절 `EffectAdditional`), `endWithOwner`로 함께 끝나는 효과, 알림 `Removed`다. UE와 같다.
- 목록을 도는 가운데면 표시만 하고 실제 칸은 바깥 순회가 끝날 때 비운다(ABD7). 표시한 효과는 어떤 조회에도 나오지 않는다.

## 4.7 조회와 알림

- `ActiveEffects(out)`, `ActiveEffects(query, out)`, `EffectData(handle)`(실행 사본), `EffectContext(handle)`, `EffectLevel(handle)`, `IsEffectInhibited(handle)`, `EffectStackCount(handle)`, `EffectRemaining(handle) → Optional<float>`(무기한이면 비었다), `EffectStart(handle) → Optional<double>`.
- 알림은 `AbilityEffectEvent{kind, effect, target, data, context, level, oldStacks, stacks, inhibited, removal}` 하나다. `kind`는 `Applied`·`AppliedToTarget`·`Executed`·`ExecutedOnTarget`·`StacksChanged`·`TimeChanged`·`DurationEnded`·`InhibitionChanged`·`Blocked`·`Removed`다. `Blocked`는 붙어 있는 효과의 면역이 적용 하나를 막았다는 뜻이다(5.2절). `effect`는 막은 효과의 handle이고, 나머지 칸은 막힌 적용의 값이다. 그래서 `WatchEffects`만 듣는다. UE의 면역 알림도 컴포넌트에만 있다. 그 효과가 바꾼 수치와 태그의 알림이 간 뒤에 보낸다. `InhibitionChanged`는 `Applied` 뒤부터, 마지막으로 알린 억제와 다를 때만 간다. 억제된 채 붙은 효과는 `Applied`의 `inhibited`가 참이다. 다른 알림이나 hook 안에서 적용했으면 바깥의 알림이 끝날 때까지 수치와 태그의 알림이 밀리므로 효과의 알림이 먼저다. 참조는 부르는 동안만 유효하다. `stacks`는 부르는 때의 수다. 알림 안에서 또 쌓으면 안쪽의 알림이 먼저 가고, 바깥의 알림도 마지막 수를 말한다.
- UE와 다른 점: `StacksChanged`는 수가 바뀌었을 때만, `TimeChanged`는 기간을 다시 세었거나 고쳤을 때만 간다. UE는 쌓을 때마다 둘 다 부른다. `stackDuration`이 `Keep`이면 끝나는 때가 그대로다(UE의 `NeverRefresh`는 끝을 옮기지 않으면서 적용 값의 기간은 새 것으로 바꾼다).
- 효과마다: `WatchEffect(handle, function)`. `Blocked`를 뺀 그 효과의 알림만 받고, `Removed`를 마지막으로 스스로 풀린다. UE는 구조체에 대리자 넷이다.
- 컴포넌트 전체: `WatchEffects(function)`. 받은 효과의 알림 모두와, 자기가 원본인 효과의 `AppliedToTarget`과 `ExecutedOnTarget`(주기 실행마다 — UE `OnPeriodicGameplayEffectExecuteDelegateOnTarget`)이다. Sparks가 `on`으로 받는 event는 AB7에서 더한다.
