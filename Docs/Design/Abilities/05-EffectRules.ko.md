# 능력 체계 — 5. 효과 규칙

[목차](README.ko.md)

AB3의 범위다. AB3a부터 AB3d까지 넷으로 나눈다(1.4절). 능력을 다루는 규칙 셋(`EffectGrantAbilities`·`EffectBlockAbilities`·`EffectCancelAbilities`)은 능력이 생기는 AB4에서 만든다. UE 원본은 `GA/Public/GameplayEffectComponents/`의 열한 클래스와 `GA/Private/GameplayEffect.cpp`의 `FGameplayEffectQuery`다.

## 5.1 `EffectRule`

효과 에셋의 `rules`에 넣는 하위 객체다. 게임이 C++로 새 종류를 더할 수 있다. 엔진이 주는 규칙(5.2절)은 값만 있고, 실행 사본의 칸으로 옮겨 엔진이 직접 본다. 게임이 만든 규칙은 `CreateRuntimeRule(EffectDataReader&)`로 실행 사본에 넣을 객체 `EffectRuntimeRule`을 만든다. `EffectDataReader`는 에셋의 태그, 태그 조건, 레벨 값, 수치를 실행 값으로 바꾸고, 틀린 것은 효과의 잘못(3.6절)으로 모은다. 쿠킹 검사도 같은 함수를 불러 게임 규칙의 잘못까지 찾는다.

실행 객체는 바뀌지 않는다. 사본을 쓰는 모든 대상이 함께 쓴다. 대상마다 다른 값이 필요하면 `CreateState`로 만든 `EffectRuleState`에 둔다. 붙은 효과 하나마다 하나이고, 효과가 떨어질 때 없어진다. StateTree 노드와 같은 나눔이다. 즉시 효과는 붙지 않으므로 상태가 없다.

| 함수 | 때 |
|---|---|
| `CanApply(context)` | 적용 전. 거짓이면 거절 |
| `OnApplied(context)` | 적용이 끝난 뒤(즉시 효과도) |
| `OnExecuted(context)` | 즉시·주기 실행 뒤 |
| `OnAttached(context) → bool` | 붙인 직후. 거짓이면 억제된 채 시작한다 |
| `OnInhibitionChanged(context, inhibited)` | 억제가 걸리거나 풀린 뒤. 붙을 때 처음 풀리는 것도 알린다 |
| `OnRemoved(context, reason)` | 지운 뒤. `OnAttached`를 부른 규칙만 |

`EffectRuleContext`는 대상 컴포넌트, 효과의 handle, 사본, 적용 문맥, 레벨, 쌓인 수, 원본의 태그, 쓰는 쪽이 넣은 값, 상태, 난수를 준다. 함수를 부르는 동안만 쓴다. `IsInhibited`로 지금 억제되어 있는지 보고, `SetInhibited`로 그 효과를 억제하거나 풀 수 있다. `OnAttached` 안에서 정한 것은 그 반환값이 덮는다. 억제의 까닭은 둘이다: 태그 조건과 규칙. 하나라도 있으면 억제다. 규칙이 풀어도 태그 조건이 맞지 않으면 억제된 채다. UE는 마지막에 부른 쪽이 이긴다.

- 게임 규칙이 있는 효과는 억제된 채 붙는다. `OnAttached`를 모두 부른 뒤, 모두 참이고 태그 조건도 맞으면 그때 태그와 변경을 준다. 그 뒤 `OnInhibitionChanged(false)`, `OnApplied`의 순서로 부른다. UE와 같다. 억제된 채 시작하면 `OnInhibitionChanged`는 처음 풀릴 때 부른다. 주다가 할당에 실패하면 효과를 지우고(`OnRemoved`가 간다) 오류다.
- 쌓을 때는 `CanApply`와 `OnApplied`만 다시 부른다. UE와 같다. `CanApply`는 새 적용 값의 규칙에 묻고, 나머지는 모두 붙을 때의 규칙에 간다. 붙은 효과는 붙을 때의 규칙과 상태를 떨어질 때까지 쓴다. 에셋을 고쳐 다시 읽은 효과가 쌓여도 같다. 고친 게임 규칙은 새로 붙는 효과부터 듣는다. 태그, 변경, 태그 조건, 기간은 쌓을 때 새 사본의 것으로 바뀐다. 넘침 효과로 받은 같은 에셋은 사본 묶음이 달라도 같은 규칙과 상태에 쌓인다.
- 억제를 알릴 때는 규칙마다, 그리고 감시자에게 마지막으로 알린 값을 기억하고 다를 때만 알린다. 앞의 규칙이 알림 안에서 억제를 되돌리면 뒤의 규칙과 감시자는 아무것도 듣지 않는다.
- `CreateState`는 상태를 만드는 일만 한다. 나머지 함수에서는 효과를 적용하고 지워도 된다. `OnAttached`를 부르기 전에 효과가 떨어진 규칙은 `OnRemoved`도 받지 않는다. 그래서 둘은 늘 짝이 맞는다.
- `OnApplied`는 처음 실행(`executeOnApply`)보다 먼저다(4.1절).

## 5.2 규칙 열하나

| Rocks | UE | 하는 일 |
|---|---|---|
| `EffectAssetTags` | `AssetTags` | 효과 자신의 태그. 대상에 주지 않는다. 질의와 면역이 본다. 태그 조건에서는 원본의 태그와 함께 본다 |
| `EffectGrantedTags` | `TargetTags` | 붙어 있는 동안 대상에 태그를 준다 |
| `EffectTagConditions` | `TargetTagRequirements` | `application`(적용 조건), `ongoing`(맞지 않으면 억제), `removal`(맞으면 지움). 셋 모두 `TagRequirements`다 |
| `EffectChance` | `ChanceToApply` | `LeveledValue` 확률. 1 이상이면 늘, 0 이하면 결코 |
| `EffectCustomCondition` | `CustomCanApply` | 직접 짠 `EffectCondition` 하위 객체들. 모두 참이어야 한다 |
| `EffectImmunity` | `Immunity` | `queries`. 붙어 있고 억제되지 않은 동안, 하나라도 맞는 효과의 적용을 막는다 |
| `EffectRemoveOther` | `RemoveOther` | `queries`. 적용할 때마다 하나라도 맞는 다른 효과를 지운다. 같은 에셋의 효과는 지우지 않는다 |
| `EffectAdditional` | `AdditionalEffects` | 이어서 대상에 적용할 효과. 적용할 때의 `onApplied`, 떨어질 때의 `onCompleteAlways`·`onExpired`·`onRemovedEarly`, `copyCallerData`(5.8절) |
| `EffectGrantAbilities` | `Abilities` | 붙어 있는 동안 능력을 준다. 항목은 하위 객체다(정의, 입력 태그, 레벨). 레벨은 `LeveledValue`, 빼는 방법은 `Cancel`·`WhenEnded`·`Keep`이다 |
| `EffectBlockAbilities` | `BlockAbilityTags` | 붙어 있는 동안 이 태그의 능력을 막는다 |
| `EffectCancelAbilities` | `CancelAbilityTags` | 맞는 능력을 취소한다. 적용할 때나 실행할 때마다 |

- 적용 전에 보는 순서는 면역, 태그 조건, 확률, 직접 짠 조건, 게임 규칙의 `CanApply`다. 하나라도 거절하면 나머지는 보지 않는다. 거절의 이유는 면역이면 `Immune`, 나머지는 `Rule`이다. 규칙을 적은 순서는 결과를 바꾸지 않는다. UE는 적은 순서대로 본다.
- 직접 짠 조건 `EffectCondition`도 `CreateRuntimeCondition`으로 실행 객체 `EffectRuntimeCondition`을 만든다. 규칙보다 작다. 적용할지만 정하는 조건을 여러 효과가 나눠 쓰는 데 쓴다.
- 태그 사전이 없는 World의 대상은 태그가 없는 것으로 본다. 태그를 주는 효과는 적용하지 못한다(`Unsupported`).
- 확률은 컴포넌트의 난수 흐름을 쓴다. 씨앗은 `World::RandomSeedOf(컴포넌트)`라, World의 seed가 같고 같은 순서로 실행하면 같은 결과다. 게임 규칙의 `RandomFloat()`도 같은 흐름이다. 예측 스텝에서는 네트워킹의 스텝 난수를 써서 다시 돌려도 같은 결과다.
- `removal` 조건은 적용할 때도 본다. 이미 맞으면 적용을 거절한다. UE와 같다. 넘침 효과나 규칙이 부른 게임 코드가 태그를 바꿀 수 있어 붙이기 바로 앞에 한 번 더 본다.
- `EffectGrantAbilities`는 억제되면 능력도 빼고 풀리면 다시 준다. 다시 준 능력의 handle은 새것이다.
- `Instant`인 효과의 `ongoing`·`removal`·`EffectGrantedTags`·`EffectGrantAbilities`·`EffectBlockAbilities`·`EffectImmunity`는 데이터 오류다. 붙어 있지 않아 아무 일도 하지 않는다. 빈 칸이면 오류가 아니다.
- 같은 종류의 규칙이 둘이면 데이터 오류다. 게임 규칙도 같다.

## 5.3 억제와 태그

컴포넌트의 태그가 바뀔 때마다 알림을 보내기 전에 `ongoing`·`removal`이 있는 효과를 모두 지금 태그로 다시 본다. 그 일로 태그가 또 바뀌거나 조건이 있는 효과가 새로 붙으면 바뀌지 않을 때까지 되풀이한다. 새로 붙은 효과는 다음 되풀이에서 본다. `removal`이 맞으면 지우고(이유 `TagConditions`), `ongoing`이 맞지 않으면 억제한다. 풀다가 할당에 실패하면 Error를 한 번 남기고 억제된 채 둔다. 다음에 태그가 바뀔 때 다시 푼다. 감시자가 태그의 알림을 받을 때는 효과가 이미 정리되어 있다. 감시자나 hook 안에서 태그를 바꾸면 바깥의 알림이 이어질 때 본다. UE는 효과마다 태그의 감시자를 걸어 게임의 감시자와 섞인 순서로 부른다.

한 효과가 준 태그가 자기 `ongoing`을 깨면 켜짐과 꺼짐이 되풀이된다. 데이터 검사가 자기 태그와의 충돌을 잡는다: 주는 태그가 자기 `ongoing`의 `ignored`에 있거나, `required`만 있는 자기 `removal`을 채운다. 질의가 얽힌 것과 둘 이상이 엮인 고리는 실행할 때 끊는다. 한 처리에서 같은 효과가 16번 넘게 뒤집히면 고리다. 그 효과는 억제된 채 남고, 컴포넌트의 태그가 다음에 바뀔 때 다시 본다. Error는 되풀이한 효과의 이름을 적는다. 지운 효과가 새 효과를 부르며 도는 고리는 한 처리의 한도(2.5절의 1024번)가 끊는다.

## 5.4 질의

에셋에는 구조체 `EffectQuery`로 적는다. 칸은 `owningTags`·`assetTags`·`sourceTags`(모두 `TagRequirements`), `attribute`, `effect`다. 사본을 만들 때 `AbilityEffectQuery`로 푼다. 게임 규칙은 `EffectDataReader::ReadQuery`로 푼다. 코드는 `AbilityEffectQuery`를 바로 만들어 칸을 채운다.

`AbilityEffectQuery`의 칸은 모두 그리고(AND)로 잇는다. 빈 질의는 아무것도 고르지 않는다. 모두를 고르려면 `AbilityEffectQuery::All()`이다. UE의 빈 질의는 부르는 자리마다 뜻이 다르다.

| 칸 | 보는 것 |
|---|---|
| `owningTags` | 효과 자신의 태그와 준 태그 |
| `assetTags` | 효과 자신의 태그 |
| `sourceTags` | 태그 조건이 보는 원본의 태그(원본 Actor의 태그와 효과 자신의 태그) |
| `attribute` | 이 수치의 변경이 있는 효과 |
| `effect` | 이 에셋. 에셋을 읽지 않고 id만 견준다 |
| `sourceObject`·`instigator` | 문맥의 객체 |
| `ignored` | 뺄 handle들 |

- 적용 값에만 더한 태그(`AddAssetTag`·`AddGrantedTag`)도 본다. UE와 같다.
- UE의 `SourceTagQuery`는 적용 값의 원본 태그만 본다. 그것은 효과 자신의 태그라 `assetTags`로 갈음한다. UE의 `CustomMatchDelegate`에 해당하는 칸은 없다. `ActiveEffects(query, out)`로 고르고 `EffectData`·`EffectContext`로 마저 가른 뒤 `RemoveEffect`를 부른다.
- 에셋의 빈 질의는 데이터 오류다(`EmptyQuery`). UE는 말없이 넘긴다.
- 태그 조건이 있는 질의의 사전이 World의 사전과 다르거나 World에 사전이 없으면 `InvalidArgument`다. 붙은 효과가 없어도 같다.

## 5.5 크기 계산 — `MagnitudeCalculation`

데이터만으로 적지 못하는 크기를 게임이 짠다. 하위 객체 `CalculatedMagnitude{calculation, coefficient, preAdd, postAdd, finalCurve}`가 계산 하나를 갖는다.

  크기 = 계수 × (계산한 값 + 앞 더하기) + 뒤 더하기. `finalCurve`가 있으면 그 결과를 행에서 찾은 값으로 바꾼다.

`AttributeMagnitude`의 `curve`는 읽은 수치를 바꾸고 `finalCurve`는 끝난 값을 바꾼다. UE와 같다.

`MagnitudeCalculation`은 에셋 안의 하위 객체다(ABD11). 규칙(5.1절)처럼 `CreateRuntimeCalculation(reader)`로 실행 객체 `MagnitudeRuntimeCalculation`을 만든다.

- 쓸 수치는 실행 객체를 만들 때 `reader.Capture(attribute, side, snapshot, out)`으로 말한다. `out`은 `EffectCaptureIndex`이고, 계산할 때 `context.Read(index)`로 읽는다. 말하지 않은 수치는 읽을 길이 없다. UE는 `RelevantAttributesToCapture`를 따로 채우고, 빠뜨리면 실행할 때 0을 쓴다.
- `Calculate(context) → Result<float>`. 실패하거나 유한하지 않으면 크기를 셈하지 못한 것이다. 다른 크기와 같이 적용은 `InvalidMagnitude`로 거절하고, 붙은 뒤에는 앞의 크기를 지킨다(4.5절).
- 같은 적용에서 두 번 부를 수 있다. 붙은 뒤에도 크기를 다시 셀 때마다 부른다. 수치를 세는 가운데 부르기도 하므로 아무것도 바꾸면 안 된다. 계산이나 `DependsOn` 안에서 수치나 효과를 바꾸려 하면 어느 컴포넌트든 `Busy`다. 부른 쪽이 쥔 효과가 사라지지 않게 하려는 것이다. 난수도 주지 않는다.
- 효과 밖의 것(낮과 밤, 게임 규칙)에 기대는 계산은 `DependsOn(context) → EffectDependency*`를 고쳐 쓴다. 게임은 `EffectDependency`를 자기 객체에 두고, 바뀌면 `Notify()`를 부른다. 그러면 붙은 효과의 크기를 다시 센다. 효과와 `EffectDependency`는 어느 쪽이 먼저 사라져도 된다. 붙을 때, 또 적용되어 쌓일 때, 억제가 풀릴 때 한 번 묻는다. 붙은 효과의 레벨이나 넣은 크기만 고칠 때는 다시 묻지 않는다. UE와 같다. 수치를 세는 가운데(`ClampCurrent`)나 계산 안에서 부른 `Notify`는 Error를 남기고 앞의 크기를 지킨다. UE의 `GetExternalModifierDependencyMulticast`다. 기간과 주기는 다시 세지 않는다.

`EffectCalculationContext`는 두 계산이 함께 쓴다. 대상과 원본의 컴포넌트(읽기 전용. 원본은 사라졌으면 null), 사본, 적용 문맥, 레벨, 쌓인 수, 원본·대상의 태그, 넣은 값을 준다. `Read(index, options) → Optional<float>`는 그 수치가 없으면 비었다. `options`는 읽을 것(지금 값·바탕값·더해진 몫·한 단계까지), 태그 필터 둘, 바탕값 갈음 `base`다. UE의 `AttemptCalculateCapturedAttributeMagnitude`·`…WithBase`·`…BaseValue`·`…BonusMagnitude`를 하나로 묶은 것이다.

## 5.6 실행 계산 — `EffectExecution`

피해 공식처럼 여러 수치를 읽고 여러 수치를 바꾸는 계산이다. 즉시와 주기 효과가 실행할 때 한다(4.2절). `AbilityEffect::executions`의 항목은 하위 객체 `EffectExecutionEntry{execution, captureModifiers, links}`다.

`EffectExecution`도 `CreateRuntimeExecution(reader)`로 실행 객체 `EffectRuntimeExecution`을 만든다. 쓸 수치를 말하는 법은 5.5절과 같다. `Execute(context, output) → Result<void>`가 계산이다. `context`는 5.5절의 것에 `RandomFloat()`(대상 컴포넌트의 난수 흐름)와 붙은 효과의 handle을 더한 `EffectExecutionContext`다.

| `output`의 함수 | 뜻 |
|---|---|
| `Add(attribute, op, magnitude)` | 바탕값에 할 변경 하나를 낸다. 변경과 같은 길(4.2절의 2번)로 간다. 틀린 수치나 유한하지 않은 크기를 내면 계산이 실패한 것이 된다 |
| `HandleStacks()` | 낸 크기에 쌓인 수가 이미 들어 있다. 부르지 않으면 `scaleByStacks`에 따라 곱한다 |
| `HandleCues()` | 이번 실행의 `Executed` 신호를 보내지 않는다. 계산이 하나라도 부르면 그 실행 전체에 듣는다 |
| `ApplyLinks()` | 항목의 `links`를 건다 |

- 실패하면 그 계산이 낸 것을 모두 버리고 Error를 남긴다. 피해만 들어가고 흡혈이 빠지는 반쪽 결과를 두지 않는다. `links`도 걸지 않는다. 앞서 한 변경과 다른 항목은 그대로 간다.
- 차례는 변경, 항목마다 (계산 → 낸 변경), 신호, 수치 알림, 고른 `links`, 규칙의 `OnExecuted`다. 뒤의 계산은 앞에서 바꾼 바탕값을 본다. UE와 같다.
- `Execute` 안에서는 수치도 효과도 바꾸지 못한다(`Busy`). 효과를 걸려면 `links`나 규칙의 `OnExecuted`를 쓴다.
- `captureModifiers`의 항목은 하위 객체 `EffectCaptureModifier{attribute, side, op, channel, magnitude, sourceTags, targetTags}`다. 계산이 읽는 수치에 이 효과에서만 더하는 변경이다. 예: 같은 피해 계산을 쓰되 이 화살만 방어력을 절반으로 본다. 잡은 수치의 합산 사본에 넣어 세고 대상에는 붙지 않는다. 계산이 그 쪽(`side`)의 그 수치를 말하지 않았으면 데이터 오류다. UE는 `snapshot`까지 같아야 하지만 여기서는 보지 않는다. 크기를 셈하지 못하면 그 계산이 실패한 것이다. UE는 Warning 뒤 그 변경 없이 간다. 쌓인 수는 곱하지 않고, 크기는 고치기 전의 수치로 셈한다. 둘 다 UE와 같다. 더한 변경은 원본의 태그가 없으므로 태그 필터로 읽을 때는 들지 않는다.
- `links`는 `EffectLink`(5.8절)의 목록이다. 레벨과 문맥만 잇는다(`copyCallerData`가 꺼진 것과 같다). 주기 효과면 `endWithOwner`도 듣는다. 자기 자신에 이을 수 있다. 예: 실행할 때마다 저절로 하나씩 쌓인다. 계산 없이 `links`만 있는 항목은 늘 걸린다. 그래서 걸리는 순간 실행하는 효과가 자기 자신을 가리키면 끝없이 돌고, 데이터 오류다(`LinkIntoItself`). 즉시 효과와, `executeOnApply`가 켜져 있고 쌓지 않거나 쌓을 때 주기를 다시 세는 주기 효과가 그렇다. 저절로 쌓이게 하려면 `stackPeriod`를 `Keep`으로 하거나 `executeOnApply`를 끈다. UE는 첫 실행을 다음 프레임으로 미루어 프레임마다 되풀이한다.
- 신호는 변경이나 실행 계산이 수치를 하나라도 바꿨을 때 보낸다. 둘 다 없는 효과는 늘 보낸다. `links`만 있는 항목은 계산으로 치지 않는다(UE는 친다). `cueNeedsModifier`를 끄면 바꾸지 못해도 보낸다. 신호가 보내는 크기에는 계산이 바꾼 몫도 든다.
- `execution`이 비고 `links`만 있으면 실행할 때마다 `links`를 건다. 예: 1초마다 주위에 불을 붙이는 효과를 건다. 둘 다 비었으면 데이터 오류다.
- 즉시도 주기도 아닌 효과에 `executions`가 있으면 데이터 오류다(`ExecutionNeverRuns`). UE는 말없이 넘긴다.
- UE의 `InvalidScopedModifierAttributes`(고치지 못하게 할 수치)는 편집기의 목록을 줄일 뿐이라 두지 않는다. 실행 계산에 넘기는 태그와 임시 변수도 없다(1.2절).

## 5.7 태그가 거는 효과 — `TagEffectTable`

UE `UGameplayTagReponseTable`이다. 에셋의 항목은 하위 객체 `TagEffectEntry{tag, effects, countLimit, opposingTag, opposingEffects, opposingCountLimit}`다. 컴포넌트의 `tagEffects`(Edit, `SoftObjectRef`)로 고른다. UE는 프로젝트 전역 설정 하나다.

- 두 태그의 수를 뺀 값이 양이면 `effects`를, 음이면 `opposingEffects`를 그 차이만큼의 레벨로 자신에게 붙인다. 0이면 뗀다. "빨라짐 3, 느려짐 2면 빨라짐 1"이 데이터로 된다. UE는 음일 때 레벨도 음수로 넘기지만 여기서는 언제나 양수다.
- 수는 태그를 받은 수(2.5절. 하위 태그 포함)이고, 효과가 준 태그는 그 효과가 쌓인 수만큼 센다. 억제된 효과는 태그를 거두었으므로 세지 않는다. 효과가 붙어 있는 동안의 연출 신호도 대상이 그 태그를 갖게 하지만, 쌓인 수와 상관없이 하나다. UE는 태그를 가진 효과의 쌓인 수만 세어, 코드가 준 태그는 알림만 부르고 수에는 들지 않는다. `countLimit`은 셀 때의 한도다. 0이면 없다. 두 태그 가운데 하나는 비워도 된다.
- 테이블은 권한 쪽에서만 읽는다. 등록될 때 읽기 시작하고, 다 읽을 때까지 컴포넌트의 시작을 미룬다. 시작할 때 `startingEffects`를 건 뒤에 처음 센다. 읽지 못하면 Error를 남기고 테이블 없이 시작한다. `startingEffects`와 같다(3.4절). 시작한 뒤에 `tagEffects`를 바꾸면 다음에 등록될 때부터 듣는다.
- 태그의 수나 효과의 쌓인 수가 바뀌면 다시 센다. 태그 알림을 받는 쪽보다 먼저라, 감시자가 볼 때는 효과가 이미 맞춰져 있다. UE는 쌓인 수만 바뀌면 다시 세지 않는다.
- 이미 붙은 효과는 레벨만 바꾼다. 거절되어 붙지 못한 효과는 다음에 태그나 쌓인 수가 바뀔 때 다시 건다. 한 번 바뀐 것을 처리하는 동안에는 레벨이 달라졌거나, 규칙이 거절한 뒤 가진 태그가 달라졌을 때만 다시 건다. 다른 효과가 붙을 때마다 다시 걸면 확률을 여러 번 굴리고 넘침 효과를 거듭 부른다. 메모리가 모자라거나 너무 깊어서 걸거나 떼지 못한 것은 바뀐 것이 없어도 다음 처리에서 다시 한다. 다른 쪽이 지운 효과는 차이가 0이 되거나 부호가 바뀐 뒤에야 다시 건다. 그렇지 않으면 해제가 듣지 않는다. UE와 같다. 두 항목이 쌓이는 효과(`ByTarget`) 하나를 함께 쓰면 붙은 효과도 하나다. 한 항목이 떼면 다른 항목은 남이 지운 것으로 본다.
- 데이터 오류는 여섯이다. 항목에 태그가 하나도 없다. 두 태그가 같거나 하나가 다른 하나의 하위다. 사전에 없는 태그다. 태그가 있는데 효과가 두 쪽 모두 없거나, 태그가 없는 쪽에 효과가 있다. 효과가 비었거나 대표 에셋이 아니거나 즉시 효과다(뗄 수 없다). 효과가 주는 태그나 연출 신호의 태그가 그 항목의 태그에 든다(자기 수를 올려 떨어지지 않는다). 여러 효과를 거쳐 도는 것은 데이터로 알 수 없다. 한 번에 1024번 넘게 다시 맞추면 Error를 남기고 다음에 태그나 쌓인 수가 바뀔 때까지 멈춘다.
- 실행 사본은 효과와 같은 저장소가 만들고 나눈다(3.4절). 테이블 하나가 가리키는 효과를 모두 담은 `AbilityTemplateSet`이고, 항목은 `TagEffects()`에 있다. 쿠킹 처리기는 `TagEffectTableCookProcessor`다. 검사는 `ValidateTagEffectTable`이고 효과 하나하나의 잘못은 그 효과의 쿠킹에서 본다.

## 5.8 이어지는 효과 — `EffectAdditional`

효과 하나가 다른 효과를 부른다. 모두 같은 대상에 건다.

예: 얼음 화살은 맞을 때 느려짐을 함께 걸고(`onApplied`, `endWithOwner`), 다 녹으면 5초 동안 다시 얼지 않게 하고(`onExpired`), 해제 주문으로 일찍 풀리면 피해를 조금 준다(`onRemovedEarly`).

- `onApplied`의 항목은 하위 객체 `EffectLink{effect, requiredSourceTags, endWithOwner, stacksToRemove}`다. 적용할 때마다(쌓을 때와 즉시 효과도) 적은 순서대로 건다. 원본 Actor의 태그가 `requiredSourceTags`를 모두 가져야 한다. 처음 쏜 때 잡은 태그로 본다.
- 적용 뒤의 순서는 `EffectRemoveOther`, 게임 규칙의 `OnApplied`, `onApplied`, 주기 효과의 첫 실행, 알림이다. 도중에 이 효과가 떨어지면 남은 것은 걸지 않는다.
- `copyCallerData`가 켜져 있으면 넣은 값, 처음 쏜 때의 원본 태그, 이번만 더한 효과의 태그(원본의 태그로 친다)를 잇는다. 꺼져 있으면 원본의 태그를 지금 다시 잡고 넣은 값은 없다. 원본이 사라졌으면 처음 잡은 태그를 쓴다. 레벨과 문맥은 늘 잇고, 원본의 수치는 늘 지금 잡는다. UE와 같다.
- 떨어지면 `onExpired`(기간이 끝남)나 `onRemovedEarly`(그 밖) 다음에 `onCompleteAlways`를 건다. 넣은 값은 늘 잇는다. 쌓인 것이 하나씩 줄거나 기간을 다시 셀 때는 떨어진 것이 아니다. 컴포넌트가 World를 떠날 때는 걸지 않는다.
- `endWithOwner`인 항목이 붙인 효과는 이 효과가 떨어질 때 `stacksToRemove`개를 뺀다. 0이면 모두 뺀다. 이 효과가 붙인 handle만 본다. UE는 같은 클래스의 효과를 모두 찾아 빼므로, 다른 곳에서 건 같은 효과까지 떨어진다. 한 항목이 여러 번 걸어 한 효과에 쌓였으면 한 번만 뺀다. 같은 효과를 거는 항목이 둘이면 저마다 뺀다. 이 둘은 UE와 같다.
- 붙이다 할당에 실패해 되돌린 효과는 떨어질 때의 효과를 걸지 않는다. 붙은 적이 없는 것이다.
- 이어지는 효과가 거절되는 것은 흔한 일이라 알리지 않는다. 오류면 Error를 남기고 나머지를 이어 간다. 이 효과의 적용은 성공이다.
- 데이터 오류: 즉시 효과의 `onCompleteAlways`·`onExpired`·`onRemovedEarly`와 `EffectImmunity`(`InstantRule`), `endWithOwner`인데 이 효과나 이어지는 효과가 즉시(`InstantLink`), `onApplied`가 자기 자신(`LinkIntoItself`. 태그 조건을 적어도 같다. 거는 동안 원본의 태그는 거의 바뀌지 않아 고리가 끊기지 않는다), 주기 효과의 `EffectRemoveOther`(`PeriodicRemoveOther` — UE도 막는다. 태그 조건 `ongoing`을 쓴다).

## 5.9 능력을 다루는 규칙

**`EffectGrantAbilities`.** 붙어 있고 억제되지 않은 동안 대상에게 능력을 준다. `grants`의 항목 `EffectAbilityGrant`는 하위 객체이고 `{ability, level, removal, inputTag}`이다. `inputTag`는 준 능력이 듣는 입력이다(6.7절).

- 정의는 효과 에셋이 직접 가리키고, 실행 사본은 효과의 `AbilityTemplateSet`에 함께 든다. 효과가 붙을 때 능력을 읽느라 기다리지 않는다. 효과와 능력이 서로를 가리켜도 된다. 번호를 먼저 주기 때문이다(3.4절).
- 준 물건(`SourceObject`)은 효과 문맥의 원본 객체다. 레벨은 줄 때의 효과 레벨로 셈한다. 이미 준 능력의 레벨은 효과의 레벨이나 쌓인 수가 바뀌어도 그대로다. UE와 같다. 레벨이 유한하지 않으면 Error를 남기고 그 능력만 주지 않는다.
- 쌓여도 다시 주지 않는다. 쌓기가 사본을 바꿔도(에셋을 고쳐 다시 읽은 경우) 준 능력은 그대로다.
- `removal`은 효과가 떨어지거나 억제될 때 할 일이다. `Cancel`은 취소하고 바로 뺀다. `WhenEnded`는 도는 것이 끝난 뒤에 뺀다. `Keep`은 그대로 둔다. 억제가 풀리면 다시 주되, 이 효과가 준 것이 `Keep`으로 남아 있으면 다시 주지 않는다. `WhenEnded`로 거둔 능력이 아직 돌고 있으면 그것을 남긴다. 빼기로 한 것을 되돌리는 것이라 `Granted`와 `Removed`를 알리지 않는다. UE는 되돌리지도 새로 주지도 않아 그 능력이 끝나면 사라진다. 게임이 `RemoveAbility`로 빼기로 한 것이면 되돌리지 않고 새로 준다.
- 쓰는 쪽이 효과에 넣은 크기(`SetCallerValue`)는 능력에도 베낀다. 그 능력이 만드는 적용 값에 처음부터 들어 있다. 물약의 세기를 물약이 준 능력의 피해에 쓰는 식이다. 태그로 넣은 것과 이름으로 넣은 것 모두다. UE는 태그로 넣은 것만 베낀다.
- 게임 규칙을 정하는 쪽만 준다. 다른 쪽은 아무것도 하지 않고 조용히 지나간다. 서버가 준 것이 복제된다(6.3절).
- 어느 효과가 준 능력인지는 컴포넌트의 `AbilityGrantingEffect(ability)`로 본다. 효과가 떨어진 뒤에도 `Keep`으로 남은 능력은 그 handle을 준다.
- 태그와 변경을 준 뒤, 게임 규칙이 억제를 듣기 전에 준다. 한 효과의 능력은 목록에 모두 넣은 뒤에 받은 순서대로 준비한다. 앞의 능력이 시작하며 효과를 떼어도 나머지가 남지 않는다. 다른 능력의 함수나 능력의 알림 안에서 적용한 효과는 예외다. 부여의 목록이 잠겨 있으므로(6.8절) 그 함수가 끝난 뒤에 준다. 게임 규칙이 먼저 듣는다.
- 능력을 주다 실패하면(할당 실패 등) Error를 남기고 효과는 붙는다. 능력이 받을 때 게임 코드를 부르므로 되돌릴 수 없다. 빼기는 실패하지 않는다.
- 태그 사전이 없는 World에서는 능력을 받을 수 없다. 능력을 주거나 막는 효과는 태그를 주는 효과처럼 `Unsupported`다.
- 받자마자 도는 능력이 태그를 걸어 자기를 준 효과를 억제하면, 능력이 빠지고 태그가 사라져 효과가 다시 능력을 주는 고리가 된다. 두 한도 가운데 먼저 닿는 것이 끊고 Error를 남긴다. 태그 조건을 다시 보는 가운데면 한 효과의 억제를 16번 바꾸는 한도(5.3절)이고 효과는 억제된 채 남는다. 능력을 주는 가운데면 미룬 일의 한도(6.3절)이고, 효과는 듣는데 능력이 없을 수 있다. 억제가 다음에 바뀔 때 다시 준다.
- UE 컴포넌트의 스위치 `bSuppressGrantAbility`(효과가 능력을 주지 않게 함)는 두지 않는다.
- 컴포넌트가 떠날 때는 능력이 먼저 모두 빠진다(6.8절).

**`EffectBlockAbilities`.** 붙어 있고 억제되지 않은 동안 `tags`의 능력이 시작하지 못한다. 도는 능력은 그대로다. 게임이 부르는 `BlockAbilities`와 따로 세므로 `UnblockAbilities`로 풀리지 않는다. 태그와 함께 주고 거둔다. 하나라도 실패하면 효과가 붙지 않는다.

**`EffectCancelAbilities`.** 태그가 `with` 가운데 하나에 맞고 `without`에는 하나도 맞지 않는 도는 능력을 취소한다. `when`이 `Applied`면 적용할 때마다(쌓을 때도), `Executed`면 즉시 효과나 주기 효과가 실행할 때마다다. 억제된 채 붙어도 `Applied`는 듣는다. 효과를 적용한 능력 자신도 맞으면 취소한다. 셋 모두 UE와 같다. `SetCancelable(false)`인 능력은 취소되지 않는다. 한 효과가 능력을 주기도 하면 준 뒤에 취소하므로, 받자마자 돈 능력도 맞으면 취소한다. 목록이 잠겨 아직 받지 못한 능력이 맞으면, 받아도 스스로 시작하지 않는다. 그래서 어디서 적용해도 결과가 같다. 게임이 부르는 `CancelAbilities`와 능력의 `cancelAbilities`도 그렇다. 실행하는 가운데 효과가 떨어졌어도 실행은 한 것이므로 `Executed`를 듣는다.

**데이터 오류.** `inputTag`가 사전에 없다. 즉시 효과의 `EffectGrantAbilities`와 `EffectBlockAbilities`(5.2절). 항목의 정의가 비었거나 읽지 못하거나 대표 에셋이 아니다. 한 규칙에 같은 정의가 둘이다. `EffectCancelAbilities`의 `with`와 `without`이 모두 비었다. UE는 이때 모든 능력을 취소하는데, 칸을 채우지 않은 실수와 가릴 수 없다. 모두 취소하려면 능력 태그의 뿌리를 `with`에 적는다. 주기도 없고 즉시도 아닌 효과에 `Executed`를 골랐다.
