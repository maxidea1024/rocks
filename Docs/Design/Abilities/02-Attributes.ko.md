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

- `AttributeValue`는 `{float baseValue, float currentValue}`다. 코드와 스크립트는 읽기만 한다. 바꾸는 것은 컴포넌트다(ABD5). 클래스에는 바탕값만 적으면 된다. 붙일 때 지금 값을 바탕값에서 센다.
- 한 컴포넌트에 같은 클래스의 묶음은 하나다. 파생 클래스도, 기반이 같아 수치가 겹치는 묶음도 같은 것으로 본다. UE는 먼저 찾은 것을 쓰므로 둘이 붙으면 하나가 조용히 묻힌다. Rocks는 `AlreadyExists`다.
- 수치의 이름은 (묶음 클래스, 필드)다. 에셋에는 `AttributeRef{ClassRef<AttributeSet> set, Name attribute}`로 적고, 실행 사본을 만들 때 `AttributeKey`로 푼다. `AttributeKey`는 필드의 안정 id 하나다. 상속한 필드의 id는 기반의 것과 같아 파생 묶음에서도 같은 수치다. 코드에서는 `AttributeKey::Of<HealthSet>("health")`로 한 번 찾아 둔다.

**hook**은 UE와 같은 자리에 둔다.

| hook | UE | 부르는 때 |
|---|---|---|
| `float ClampBase(attribute, value)` | `PreAttributeBaseChange` | 바탕값을 쓰기 직전. 돌려준 값을 쓴다 |
| `float ClampCurrent(attribute, value)` | `PreAttributeChange` | 지금 값을 쓰기 직전 |
| `void OnBaseChanged(attribute, old, now)`·`OnCurrentChanged(…)` | `PostAttributeBaseChange`·`PostAttributeChange` | 쓴 뒤. `OnBaseChanged`를 부를 때 지금 값도 이미 새 값이다 |
| `bool CanExecute(AttributeExecution&)` | `PreGameplayEffectExecute` | 즉시·주기 효과가 바탕값을 바꾸기 전. 거짓이면 그 변경만 건너뛴다. 크기를 고칠 수 있다 |
| `void OnEffectExecuted(const AttributeExecution&)` | `PostGameplayEffectExecute` | 바꾼 뒤. 받은 피해를 체력으로 옮기는 자리다 |
| `AttributeStackRule StackRule(attribute)` | `OnAttributeAggregatorCreated` | 묶음을 붙일 때 수치마다 한 번(2.4절) |

`ClampCurrent`가 자른 값은 보이는 값일 뿐이다. 합산은 자르지 않은 값에서 다시 센다. UE와 같다. 체력처럼 영구히 줄고 느는 수치는 `ClampBase`로 자른다.

NaN이나 무한대를 돌려주면 Error 뒤 앞의 값을 지킨다. 묶음을 붙일 때의 `ClampBase`면 자르지 않은 값을 쓴다.

수치 필드에는 `ReadOnly`를 붙이지 않는다. 컴포넌트가 리플렉션으로 적으므로, 붙이면 묶음을 만들 때 `Unsupported`다.

## 2.2 컴포넌트에 붙이기

- `AbilitySystemComponent`는 `GameplayTasksComponent`의 파생이다. UE와 같다.
- `attributeSets`(Edit): `Array<AttributeSetEntry>`. 항목은 `{ClassRef<AttributeSet> set, Array<AttributeInitial> initial}`이고 `AttributeInitial`은 `{Name attribute, float value}`다. 컴포넌트가 깨어날 때(`OnAwake`) 묶음을 만들고 처음 값을 쓴다. 편집 World에서는 만들지 않는다. 값을 모두 적은 뒤에 `ClampBase`로 더 잘리는 것이 없을 때까지 자른다. 그래서 체력 150을 최대 체력 200보다 먼저 적어도 150이다. 없는 이름이나 유한하지 않은 값은 Error 뒤 건너뛴다. 묶음 하나를 만들지 못하면 Error를 남기고 나머지는 만든다.
- 실행 중에는 `AddAttributeSet(type) → Result<ObjectHandle>`과 `RemoveAttributeSet(type)`이다.
- 묶음을 떼면 그 수치의 값이 없어진다. 살아 있는 효과의 변경은 합산에 그대로 남고, 묶음이 없는 동안에도 붙고 떨어진다. 다시 붙이면 바로 듣는다. 이때 지금 값을 먼저 세고 나서 바탕값을 자른다. 효과가 최대 체력을 올리고 있으면 체력은 오른 최대에서 잘린다. `ClampCurrent`가 다른 수치를 읽을 수 있으므로 지금 값은 더 바뀌지 않을 때까지 센다. 그래서 필드의 순서와 상관없다. 하나라도 실패하면 묶음은 붙지 않는다. UE는 다시 붙인 묶음에 옛 효과가 걸리지 않는다. Game Feature가 묶음을 껐다 켤 때 버프가 사라지는 일을 막는다.
- 커브 테이블에서 처음 값을 읽는 길(UE `FAttributeMetaData`·`InitStats`)은 즉시 효과로 한다. 레벨에 따른 값은 `LeveledValue`가 이미 읽는다(3.2절). 길을 둘 두지 않는다.
- `AbilityWorldSubsystem::AddAttributeDefaults(entries)`는 클래스에 적힌 처음 값을 World 전체에서 바꾼다. 컴포넌트에 적은 처음 값보다는 앞선다. 게임 기능이 쓴다(11.2.2절).

## 2.3 읽기와 쓰기

| 함수 | 하는 일 |
|---|---|
| `Attribute(key) → Optional<AttributeValue>` | 묶음이 없으면 비었다. 0을 주지 않는다 |
| `SetAttributeBase(key, value) → Result<void>` | 바탕값을 쓴다. 합산이 있으면 지금 값을 다시 센다 |
| `ApplyToAttribute(key, op, magnitude) → Result<void>` | 효과 없이 즉시 변경 하나를 한다 |
| `WatchAttribute(key, function) → Result<AbilityWatchHandle>` | 지금 값이 바뀌면 부른다. 지우는 순간 끊기는 handle이다. 묶음이 없어도 걸 수 있다 |

- 감시자는 `AttributeChange{attribute, old, now, cause}`를 받는다. `cause`는 앞의 알림 뒤로 바탕값을 마지막에 바꾼 즉시·주기 효과다(`AttributeCause{asset, effect, instigator, causer, sourceComponent}`). 코드가 바꿨거나 살아 있는 변경만 바뀌었으면 비었다. UE는 실행 중의 데이터를 그대로 가리키지만, Rocks의 알림은 실행이 끝난 뒤에 가므로 값만 담는다.
- 묶음의 `OnBaseChanged`, `OnCurrentChanged`, 감시자 순이다. UE는 `PostAttributeBaseChange`가 지금 값의 알림보다 뒤다. Rocks는 지금 값의 알림을 모두 센 뒤로 미루므로 바탕값의 hook이 먼저다. 묶음이 붙고 떨어지는 것은 알리지 않는다.
- 묶음의 hook과 감시자 안에서 바탕값을 바꿔도 된다. 알림은 지금 하던 변경이 끝난 뒤에 차례로 간다. hook이 hook을 부르는 깊이는 16까지다. 넘으면 Error 뒤 `CapacityExceeded`다.
- 묶음의 hook 안에서 묶음을 붙이거나 떼면 `Busy`다. 값을 세는 `ClampCurrent` 안에서는 바탕값도 바꿀 수 없다(`Busy`). 세는 순서가 여러 컴포넌트에 걸치므로 다른 컴포넌트의 것도 마찬가지다. 그 안에서 건 태그의 알림은 다 센 뒤에 간다.
- 값이 같으면 알리지 않는다. UE는 값이 같아도 알린다. 다시 센 횟수는 게임이 알 일이 아니다.

## 2.4 합산

수치마다 `AttributeAggregate` 하나가 살아 있는 효과의 변경을 갖는다. 변경이 하나도 없으면 지금 값은 바탕값이다.

식은 UE와 같다. 단계(channel) 0부터 차례로, 앞 단계의 결과가 다음 단계의 바탕값이다. 단계는 열 개다.

1. 조건이 맞는 `Override`가 있으면 처음 붙은 것의 크기가 결과다.
2. 아니면 `결과 = ((바탕값 + Σ Add) × 곱 ÷ 나눔 × Π MultiplyCompound) + Σ AddFinal`
   - `곱 = 1 + Σ (Multiply − 1)`, `나눔 = 1 + Σ (Divide − 1)`. +10%와 +20%는 1.32가 아니라 1.3배다.
   - 나눔이 0이면 1로 본다. Warning은 0이 될 때 한 번만 남긴다. 0.1과 0.9처럼 실수로 정확히 적지 못하는 몫의 합도 0으로 보게 10⁻⁶보다 작으면 0이다. UE는 10⁻⁸이다. Rocks는 배정도로 더하므로 반올림이 UE와 다른 자리에 남는다.

- 변경마다 원본·대상 태그 조건이 있다(AB2 — AB1의 변경은 켜짐과 꺼짐만 안다). 지금 값을 셀 때는 태그 인자가 없으므로 조건이 있는 변경은 대상 태그를 컴포넌트의 지금 태그로, 원본 태그를 적용할 때 잡아 둔 태그로 본다. UE는 이때 조건이 있는 변경을 모두 맞지 않는 것으로 본다. 그러면 "빙결 중에만 느려짐"이 화면의 이동 속도에 나타나지 않는다. 받은 태그의 집합이 바뀌면 붙은 효과의 대상 태그 조건을 다시 보고, 켜짐과 꺼짐이 달라진 수치만 다시 센다. 태그의 알림보다 먼저다. 그래서 태그의 감시자가 읽는 수치는 이미 새 값이다. 묶음의 hook 안에서 건 태그는 그 hook을 부른 변경이 끝날 때 본다.
- `AttributeStackRule::MostNegativeAndAllPositive`(UE `MostNegativeMod_AllPositiveMods`): 값을 줄이는 변경 가운데 가장 많이 줄이는 하나와, 늘리는 변경 전부만 센다. 느려짐이 여러 개 겹쳐도 가장 센 것만 듣는다. 줄이는지는 변경마다 바탕값에 혼자 셈해 본 차이로 정한다. 그래서 `×0.7` 둘도 하나만 센다. 더하기만 보는 것이 아니다. 값을 줄이는 `Override`도 같은 규칙이다.
- 결과가 유한하지 않으면 Error 뒤 앞의 값을 지킨다.

**다시 세기.** 변경이 붙거나 떨어지거나 크기가 바뀌면 그 수치를 더럽다고 적는다. 적용 하나가 여러 수치를 바꾸면 끝에서 한 번만 센다. 수치를 살아 있는 채로 잡아 쓰는 효과가 있으면(4.5절) 그 효과의 크기도, 그 효과가 바꾸는 수치도 다시 세야 한다. 다른 컴포넌트일 수 있다.

- 더러운 수치에서 이 끈을 따라가 닿는 것을 모두 모은 뒤, 기대는 것이 먼저 오도록 순서를 정해 하나씩 한 번만 센다. 힘이 피해와 공격력을 올리고 공격력이 다시 피해를 올리는 갈래는 흔하고 옳은 데이터다. 순서 없이 번지는 대로 세면 피해를 옛 공격력으로 한 번 세게 된다.
- 고리는 따라가는 길 위에서 같은 수치를 다시 만난 것이다(A가 B를, B가 A를 올린다). 고리를 닫는 끈은 앞의 크기를 그대로 쓰고 Error를 남긴다. Error에는 고리에 든 수치와 효과의 이름을 차례로 적는다. 같은 고리의 Error는 고리가 풀렸다 다시 생길 때만 되풀이한다. 이미 알린 고리와 의존 하나가 겹쳐도 다른 고리면 따로 알린다.
- 필드에 적지 못한 수치는 앞의 값을 지키고, 다음에 셀 때 다시 센다.
- 알림은 모두 센 뒤에 한 번씩 한다. 감시자는 반만 센 값을 보지 않는다.

**즉시 변경**은 합산을 거치지 않고 바탕값에 바로 셈한다. `Add`·`AddFinal`은 더하고, `Multiply`·`MultiplyCompound`는 곱하고, `Divide`는 0이 아니면 나누고, `Override`는 바꾼다.

## 2.5 태그 횟수

`TagCountMap`은 태그마다 몇 번 받았는지 센다. 버프 둘이 같은 태그를 주면 하나가 끝나도 태그는 남는다. 컴포넌트가 하나를 갖고 `ITagOwner`를 구현한다.

- 한 태그를 더하면 그 조상의 수도 오른다. 수가 0에서 오르거나 0이 되면 "생김·사라짐"이다.
- `AddLooseTag(tag, count = 1)`·`RemoveLooseTag(tag, count = 1)`: 효과 없이 코드가 거는 태그다. 건 것보다 많이 빼면 Warning 뒤 0에서 멈춘다. 효과가 준 몫은 줄이지 않는다. 그래서 두 몫을 따로 센다. UE는 합쳐 세어 코드가 효과의 태그를 지울 수 있다.
- `WatchTag(tag, TagWatchKind::{Presence, Count}, function)`: 생김·사라짐만, 또는 모든 변화.
- 감시자를 부르는 동안의 변경은 모두 적용한 뒤 순서대로 알린다. UE도 부모 태그의 통지를 미룬다. 감시자는 바뀌는 도중의 값을 보지 않는다.
- 감시자 안에서 또 바꾸면 같은 처리의 뒤에 붙는다. 한 처리에서 1024번을 넘으면 감시자들이 서로를 끝없이 부르는 것이다. Error를 남기고 남은 알림(감시자와 묶음의 `OnCurrentChanged`)을 버린다.
- 엔진 안의 것(효과의 `ongoing`·`removal`, 조건이 있는 변경)은 감시자 알림을 쓰지 않는다. 태그가 바뀐 횟수를 견줘, 더 바뀌지 않을 때까지 지금 태그 상태로 다시 본다. `TagPresent`로 시작하는 능력은 알림의 차례에 맞춰 처리하되, 알림을 버릴 때 지금 태그에 맞춘다(6.6절). 맞추는 일이 서로를 끝없이 부르면 16번에서 멈추고 Error를 남긴다. 알림을 버려도 이것은 버리지 않으므로 효과와 태그가 어긋난 채 남지 않는다. 같은 효과가 한 처리에서 켜짐과 꺼짐을 16번 되풀이하면 고리다. Error를 남기고 그 효과를 억제된 채로 둔다(5.3절). 효과들이 서로를 지우고 거는 일은 알림 하나마다 1024번까지다. 감시자가 바꾼 것은 여기에 세지 않는다.

## 2.6 수명

- 컴포넌트가 World를 떠날 때 능력을 모두 취소하고, 효과를 모두 떼고(끝남 효과는 부르지 않는다), 묶음을 놓는다.
- `SetActors(owner, avatar)`: UE `InitAbilityActorInfo`다. 부르지 않으면 둘 다 컴포넌트의 Actor다. 몸 Actor가 사라지면 몸이 비고, 몸이 필요한 능력은 시작하지 못한다.
- 저장되지 않는 상태다. 레벨에 저장되는 것은 `attributeSets`와 처음 부여 목록(6.3절)이다.
- 컴포넌트의 Tick은 `GameplayTasksComponent`가 도는 task에 따라 켜고 끈다. 효과의 시간은 World의 일정이 세므로(4.4절) Tick에 기대지 않는다.

## 2.7 Actor에서 찾기

화염구가 맞힌 것은 Pawn이고, 능력 컴포넌트는 그 플레이어의 PlayerState에 있을 수 있다.

- `FindAbilitySystem(world, actor) → ObjectHandle`: Actor가 `IAbilitySystemOwner`를 구현하면 그 답(null이어도 답이다), 아니면 Actor에 붙은 `AbilitySystemComponent`, 그것도 없고 Pawn이면 그 PlayerState의 것이다. 없으면 null이다. 곧 파괴될 객체와 컴포넌트는 없는 것으로 본다. UE `GetAbilitySystemComponentFromActor`의 두 단계에 PlayerState를 더했다. 엔진이 뜻을 아는 관계라 게임이 Pawn마다 인터페이스를 구현하지 않아도 된다.
- 태그도 같다. 지금 behavior tree의 태그 decorator, Smart Object의 태그 조건, 상호 작용의 사용자 태그는 대상 객체 자신이 `ITagOwner`인지만 본다. 대상은 보통 Actor라 컴포넌트가 가진 태그를 보지 못한다. `Gameplay` 모듈에 `FindTagOwner(world, object)`를 두고 셋이 그것을 쓰게 바꾼다(AB1). 순서는 객체 자신, Actor의 컴포넌트, Pawn의 PlayerState와 그 컴포넌트다.
- Sparks의 `actor.HasTag(...)` 같은 길도 이 함수를 쓴다.
