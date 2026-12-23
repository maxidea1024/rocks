# 능력 체계 — 5. 효과 규칙

[목차](README.ko.md)

AB3의 범위다. UE 원본은 `GA/Public/GameplayEffectComponents/`의 열한 클래스와 `GA/Private/GameplayEffect.cpp`의 `FGameplayEffectQuery`다.

## 5.1 `EffectRule`

효과 에셋 안의 하위 객체다. 게임이 C++로 새 종류를 더할 수 있다. 에셋 쪽은 `CreateRuntimeRule`로 실행 사본에 넣을 객체를 만들고, 실행 객체는 상태가 없다. 상태가 필요하면 효과 칸이 규칙마다 주는 자리(`EffectRuleState`)에 둔다. StateTree 노드와 같은 나눔이다.

| 함수 | 때 |
|---|---|
| `CanApply(context)` | 적용 전. 거짓이면 거절 |
| `OnApplied(context)` | 적용이 끝난 뒤(즉시 효과도) |
| `OnExecuted(context)` | 즉시·주기 실행 뒤 |
| `OnAttached(context) → bool` | 붙인 직후. 거짓이면 억제된 채 시작한다 |
| `OnInhibitionChanged(context, inhibited)` | 억제가 걸리거나 풀린 뒤 |
| `OnRemoved(context, reason)` | 지운 뒤 |

## 5.2 규칙 열하나

| Rocks | UE | 하는 일 |
|---|---|---|
| `EffectAssetTags` | `AssetTags` | 효과 자신의 태그. 대상에 주지 않는다. 질의와 면역이 본다 |
| `EffectGrantedTags` | `TargetTags` | 붙어 있는 동안 대상에 태그를 준다 |
| `EffectTagConditions` | `TargetTagRequirements` | `application`(적용 조건), `ongoing`(맞지 않으면 억제), `removal`(맞으면 지움). 셋 모두 `TagRequirements`다 |
| `EffectChance` | `ChanceToApply` | `LeveledValue` 확률. 1 이상이면 늘, 0 이하면 결코 |
| `EffectCustomCondition` | `CustomCanApply` | 직접 짠 `EffectCondition` 하위 객체들. 모두 참이어야 한다 |
| `EffectImmunity` | `Immunity` | 질의 여럿. 붙어 있는 동안 맞는 효과의 적용을 막는다 |
| `EffectRemoveOther` | `RemoveOther` | 적용할 때 질의에 맞는 다른 효과를 지운다. 같은 에셋의 효과는 지우지 않는다 |
| `EffectAdditional` | `AdditionalEffects` | `onApplied`(원본 태그 조건이 있다), `onCompleteAlways`·`onExpired`·`onRemovedEarly` |
| `EffectGrantAbilities` | `Abilities` | 붙어 있는 동안 능력을 준다. 레벨은 `LeveledValue`, 빼는 방법은 `Cancel`·`WhenEnded`·`Keep`이다 |
| `EffectBlockAbilities` | `BlockAbilityTags` | 붙어 있는 동안 이 태그의 능력을 막는다 |
| `EffectCancelAbilities` | `CancelAbilityTags` | 맞는 능력을 취소한다. 적용할 때나 실행할 때마다 |

- 확률은 컴포넌트의 난수 흐름을 쓴다. 씨앗은 World가 준다. 예측 스텝에서는 네트워킹의 스텝 난수를 써서 다시 돌려도 같은 결과다.
- `removal` 조건은 적용할 때도 본다. 이미 맞으면 적용을 거절한다. UE와 같다.
- `EffectGrantAbilities`는 억제되면 능력도 빼고 풀리면 다시 준다. 다시 준 능력의 handle은 새것이다.
- `Instant`인 효과의 `ongoing`·`removal`·`EffectGrantedTags`·`EffectGrantAbilities`·`EffectBlockAbilities`·`EffectImmunity`는 데이터 오류다. 붙어 있지 않아 아무 일도 하지 않는다.

## 5.3 억제와 태그

`ongoing`·`removal`이 보는 태그만 컴포넌트가 감시한다. 태그가 바뀌면 그 효과만 다시 본다. 처리 순서는 태그 알림의 순서(2.5절)다.

한 효과가 준 태그가 자기 `ongoing`을 깨면 켜짐과 꺼짐이 되풀이된다. 데이터 검사가 자기 태그와의 충돌을 잡고, 둘 이상이 엮인 고리는 2.5절의 한도가 끊는다. Error는 되풀이한 효과의 이름을 적는다.

## 5.4 질의

`AbilityEffectQuery`의 칸은 모두 그리고(AND)로 잇는다. 빈 질의는 아무것도 고르지 않는다. 모두를 고르려면 `AbilityEffectQuery::All()`이다. UE의 빈 질의는 부르는 자리마다 뜻이 다르다.

| 칸 | 보는 것 |
|---|---|
| `owningTags` | 효과 자신의 태그와 준 태그 |
| `assetTags` | 효과 자신의 태그 |
| `sourceTags`·`sourceSpecTags` | 원본의 태그, 적용 값에만 더한 태그 |
| `attribute` | 이 수치를 바꾸는 효과 |
| `effect` | 이 에셋 |
| `sourceObject`·`instigator` | 문맥의 객체 |
| `ignored` | 뺄 handle들 |
| `custom` | C++ 함수(에셋에는 없다) |

## 5.5 크기 계산 — `MagnitudeCalculation`

에셋 안의 하위 객체다(ABD11). `Captures()`로 쓸 수치를 말하고 `Calculate(context) → Result<float>`로 답한다. `context`는 잡은 수치, 원본·대상 태그, 레벨, 적용 문맥, 넣은 값을 준다. 실패는 적용의 거절이다.

같은 적용에서 두 번 부를 수 있다. 붙은 뒤에도 크기를 다시 셀 때마다 부른다. 그래서 상태를 바꾸면 안 된다.

## 5.6 실행 계산 — `EffectExecution`

피해 공식처럼 여러 수치를 읽고 여러 수치를 바꾸는 계산이다. `EffectExecutionEntry`는 계산 하나, 항목만의 변경(잡은 수치를 고치는 것), 이어지는 효과를 갖는다.

- `Execute(context, output) → Result<void>`. `output.Add(key, op, magnitude)`로 결과를 낸다. 결과에는 쌓인 수를 자동으로 곱하고, `output.StacksHandled()`면 곱하지 않는다.
- `output.TriggerConditionalEffects()`를 부르면 항목의 이어지는 효과가 간다. `output.CueHandled()`면 자동 연출 신호를 보내지 않는다.
- 실패하면 낸 결과를 모두 버린다. 피해만 들어가고 흡혈이 빠지는 반쪽 결과를 두지 않는다.
- 항목만의 변경은 잡은 수치의 합산 사본에 더해 센다. 대상에 붙지 않는다.
- 즉시와 주기 효과에만 있다.
