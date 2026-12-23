# 능력 체계 — 2. 수치와 합산

[목차](README.ko.md)

AB1의 범위다. UE 원본은 `GA/Public/AttributeSet.h`, `GA/Private/GameplayEffectAggregator.cpp`, `GA/Private/GameplayEffectTypes.cpp`의 태그 횟수다.

## 2.1 `AttributeSet`

수치의 묶음이다. C++나 Sparks에서 클래스로 만들고, 필드 하나가 수치 하나다.

```cpp
ROCKS_CLASS()
class HealthSet : public AttributeSet {
    ROCKS_GENERATED_BODY()
public:
    ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue health{100.0f};
    ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue maxHealth{100.0f};
    ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue damage;   // 결과만 받는 수치

    float ClampBase(const AttributeKey& attribute, float value) const noexcept override;
    void OnEffectExecuted(const AttributeExecution& execution) noexcept override;
};
```

- `AttributeValue`는 `{float base, float current}`다. 코드와 스크립트는 읽기만 한다. 바꾸는 것은 컴포넌트다(ABD5).
- 한 컴포넌트에 같은 클래스의 묶음은 하나다. 파생 클래스도 같은 것으로 본다. UE는 먼저 찾은 것을 쓰므로 둘이 붙으면 하나가 조용히 묻힌다. Rocks는 `AlreadyExists`다.
- 수치의 이름은 (묶음 클래스, 필드)다. 에셋에는 `AttributeRef{ClassRef<AttributeSet> set, Name attribute}`로 적고, 실행 사본을 만들 때 `AttributeKey{TypeId owner, FieldId field}`로 푼다. `owner`는 필드를 선언한 클래스라 파생 묶음에서도 같은 수치다.

**hook**은 UE와 같은 자리에 둔다.

| hook | UE | 부르는 때 |
|---|---|---|
| `float ClampBase(attribute, value)` | `PreAttributeBaseChange` | 바탕값을 쓰기 직전. 돌려준 값을 쓴다 |
| `float ClampCurrent(attribute, value)` | `PreAttributeChange` | 지금 값을 쓰기 직전 |
| `void OnBaseChanged(attribute, old, now)`·`OnCurrentChanged(…)` | `PostAttributeBaseChange`·`PostAttributeChange` | 쓴 뒤 |
| `bool CanExecute(AttributeExecution&)` | `PreGameplayEffectExecute` | 즉시·주기 효과가 바탕값을 바꾸기 전. 거짓이면 그 변경만 건너뛴다. 크기를 고칠 수 있다 |
| `void OnEffectExecuted(const AttributeExecution&)` | `PostGameplayEffectExecute` | 바꾼 뒤. 받은 피해를 체력으로 옮기는 자리다 |
| `AttributeStackRule StackRule(attribute)` | `OnAttributeAggregatorCreated` | 합산을 처음 만들 때 한 번(2.4절) |

`ClampCurrent`가 자른 값은 보이는 값일 뿐이다. 합산은 자르지 않은 값에서 다시 센다. UE와 같다. 체력처럼 영구히 줄고 느는 수치는 `ClampBase`로 자른다.

NaN이나 무한대를 돌려주면 Error 뒤 앞의 값을 지킨다.

## 2.2 컴포넌트에 붙이기

- `AbilitySystemComponent`는 `GameplayTasksComponent`의 파생이다. UE와 같다.
- `attributeSets`(Edit): `Array<AttributeSetEntry>`. 항목은 `{ClassRef<AttributeSet> set, Array<AttributeInitial> initial}`이고 `AttributeInitial`은 `{Name attribute, float base}`다. 컴포넌트가 등록될 때 묶음을 만들고 처음 값을 쓴다. 없는 이름은 Error다.
- 실행 중에는 `AddAttributeSet(type) → Result<ObjectHandle>`과 `RemoveAttributeSet(type)`이다.
- 묶음을 떼면 그 수치의 합산을 버린다. 그 수치를 바꾸던 효과는 남고, 나머지 변경은 계속 돈다. 다시 붙이면 살아 있는 효과의 변경을 다시 넣는다. UE는 다시 붙인 묶음에 옛 효과가 걸리지 않는다. Game Feature가 묶음을 껐다 켤 때 버프가 사라지는 일을 막는다.
- 커브 테이블에서 처음 값을 읽는 길(UE `FAttributeMetaData`·`InitStats`)은 즉시 효과로 한다. 레벨에 따른 값은 `LeveledValue`가 이미 읽는다(3.2절). 길을 둘 두지 않는다.

## 2.3 읽기와 쓰기

| 함수 | 하는 일 |
|---|---|
| `Attribute(key) → Optional<AttributeValue>` | 묶음이 없으면 비었다. 0을 주지 않는다 |
| `SetAttributeBase(key, value) → Result<void>` | 바탕값을 쓴다. 합산이 있으면 지금 값을 다시 센다 |
| `ApplyToAttribute(key, op, magnitude) → Result<void>` | 효과 없이 즉시 변경 하나를 한다 |
| `WatchAttribute(key, function) → Result<AttributeWatch>` | 지금 값이 바뀌면 부른다. 지우는 순간 끊기는 handle이다 |

- 감시자는 `AttributeChange{key, old, now, const AttributeExecution* cause}`를 받는다. `cause`는 즉시·주기 효과의 결과일 때만 있다.
- 값이 같으면 알리지 않는다. UE는 값이 같아도 알린다. 다시 센 횟수는 게임이 알 일이 아니다.

## 2.4 합산

수치마다 `AttributeAggregate` 하나가 살아 있는 효과의 변경을 갖는다. 변경이 하나도 없으면 두지 않는다. 그때 지금 값은 바탕값이다.

식은 UE와 같다. 단계(channel) 0부터 차례로, 앞 단계의 결과가 다음 단계의 바탕값이다. 단계는 열 개다.

1. 조건이 맞는 `Override`가 있으면 처음 붙은 것의 크기가 결과다.
2. 아니면 `결과 = ((바탕값 + Σ Add) × 곱 ÷ 나눔 × Π MultiplyCompound) + Σ AddFinal`
   - `곱 = 1 + Σ (Multiply − 1)`, `나눔 = 1 + Σ (Divide − 1)`. +10%와 +20%는 1.32가 아니라 1.3배다.
   - 나눔이 0이면 Warning 뒤 1로 본다.

- 변경마다 원본·대상 태그 조건이 있다. 지금 값을 셀 때는 태그 인자가 없으므로 조건이 있는 변경은 대상 태그를 컴포넌트의 지금 태그로, 원본 태그를 적용할 때 잡아 둔 태그로 본다. UE는 이때 조건이 있는 변경을 모두 맞지 않는 것으로 본다. 그러면 "빙결 중에만 느려짐"이 화면의 이동 속도에 나타나지 않는다. 태그가 바뀌면 그 태그를 조건으로 쓰는 수치만 다시 센다.
- `AttributeStackRule::MostNegativeAndAllPositive`(UE `MostNegativeMod_AllPositiveMods`): 더하기는 가장 큰 감소 하나와 모든 증가만 센다. 느려짐이 여러 개 겹쳐도 가장 센 것만 듣는다.
- 결과가 유한하지 않으면 Error 뒤 앞의 값을 지킨다.

**다시 세기.** 변경이 붙거나 떨어지거나 크기가 바뀌면 그 수치를 더럽다고 적는다. 적용 하나가 여러 수치를 바꾸면 끝에서 한 번만 센다. 다른 컴포넌트의 효과가 이 수치를 잡아 쓰고 있으면(4.5절) 그 효과의 크기를 다시 계산한다. 이 번짐은 고리를 이룰 수 있다. 한 번의 번짐에서 같은 수치를 두 번째로 세게 되면 Error를 남기고 그 자리에서 멈춘다. Error에는 고리에 든 수치와 효과의 이름을 적는다.

**즉시 변경**은 합산을 거치지 않고 바탕값에 바로 셈한다. `Add`·`AddFinal`은 더하고, `Multiply`·`MultiplyCompound`는 곱하고, `Divide`는 0이 아니면 나누고, `Override`는 바꾼다.

## 2.5 태그 횟수

`TagCountMap`은 태그마다 몇 번 받았는지 센다. 버프 둘이 같은 태그를 주면 하나가 끝나도 태그는 남는다. 컴포넌트가 하나를 갖고 `ITagOwner`를 구현한다.

- 한 태그를 더하면 그 조상의 수도 오른다. 수가 0에서 오르거나 0이 되면 "생김·사라짐"이다.
- `AddLooseTag(tag, count = 1)`·`RemoveLooseTag(tag, count = 1)`: 효과 없이 코드가 거는 태그다. 건 것보다 많이 빼면 Warning 뒤 0에서 멈춘다. 효과가 준 몫은 줄이지 않는다. 그래서 두 몫을 따로 센다. UE는 합쳐 세어 코드가 효과의 태그를 지울 수 있다.
- `WatchTag(tag, TagWatchKind::{Presence, Count}, function)`: 생김·사라짐만, 또는 모든 변화.
- 감시자를 부르는 동안의 변경은 모두 적용한 뒤 순서대로 알린다. UE도 부모 태그의 통지를 미룬다. 감시자는 바뀌는 도중의 값을 보지 않는다.
- 감시자 안에서 또 바꾸면 같은 처리의 뒤에 붙는다. 한 처리에서 1024번을 넘으면 Error 뒤 남은 알림을 버린다. 태그 상태 자체는 맞다.

## 2.6 수명

- 컴포넌트가 World를 떠날 때 능력을 모두 취소하고, 효과를 모두 떼고(끝남 효과는 부르지 않는다), 묶음을 놓는다.
- `SetActors(owner, avatar)`: UE `InitAbilityActorInfo`다. 부르지 않으면 둘 다 컴포넌트의 Actor다. 몸 Actor가 사라지면 몸이 비고, 몸이 필요한 능력은 시작하지 못한다.
- 저장되지 않는 상태다. 레벨에 저장되는 것은 `attributeSets`와 처음 부여 목록(6.3절)이다.
