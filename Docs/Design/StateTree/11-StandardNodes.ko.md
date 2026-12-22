# StateTree — 11. 표준 노드

[목차](README.ko.md)

## 11. SR5 — 표준 노드

코드를 쓰지 않고 에셋만으로 조건·점수·계산을 만들 때 쓰는 노드다. 예: "체력 비율이 0.3보다 작으면 도망 상태로", "거리가 가까울수록 근접 공격의 점수를 높게".

### 11.1 나눔과 범위

| 단계 | 내용 | 절 |
|---|---|---|
| SR5a | 비교 condition(Int·Float·Bool·Name·Distance)과 Random, Constant·FloatInput consideration, 논리·정수·실수·구간·Transform property function | 11.2–11.5 |
| SR5b | 아무 enum이나 받는 값(UE `FStateTreeAnyEnum`), Enum 비교 condition, EnumInput consideration, 태그 condition 넷, 객체 condition 셋 | 11.8–11.13 |
| SR5c | Delay task, RunParallelStateTree task와 `StateTreeReference`·`StateTreeReferenceOverrides`, 여러 tree가 나누는 event 대기열과 "다음 판정까지 남기기" 범위 | SR5c 설계 |

이 장에서 하지 않는 것:

| 항목 | 단계 |
|---|---|
| Actor property function, DebugText task(World가 필요하다) | SR6 |
| 노드 설명 글(UE `GetDescription`)과 노드 표시 이름 | Rocks Strata |
| 노드가 남기는 debugger 글(UE `SET_NODE_CUSTOM_TRACE_TEXT`) | SR8 |

### 11.2 자리와 모양

- 에셋 노드는 `Public/StateTree/Conditions`·`Considerations`·`PropertyFunctions`에 클래스마다 파일 하나다. 실행 노드는 `Private/Nodes`에 두고 밖에 열지 않는다.
- binding이 닿는 값은 instance data struct의 필드다. UE처럼 연산자·뒤집기·응답 곡선은 에셋 노드의 필드이고 binding이 닿지 않는다.
- 이름은 UE에서 `F`만 뗀다(`FStateTreeCompareIntCondition` → `StateTreeCompareIntCondition`). instance data도 같다. UE의 오타 `Combinaison`만 `Combination`으로 고친다.
- UE에서 `Category = "Input"`인 필드는 `BindInput`이다. 묶지 않으면 컴파일 Error다(7.3절). 아래 표에서 굵게 적는다. 나머지 필드는 묶지 않으면 기본값이다.
- 구간 값은 Core `Interval<float>`다. binding과 저장이 다루도록 `CoreTypeBindings`에 미러 `FloatIntervalBinding`을 더한다(SRD99).
- 모듈 의존이 는다: public `CoreTypeBindings`(`Vec3d`·`Transform`·구간)와 `CurveAssets`(응답 곡선).

### 11.3 condition

| UE 5.8 | instance data | 노드 필드 | 값 |
|---|---|---|---|
| `FStateTreeCompareIntCondition` | `int32` **`left`**`, right` | `invert`, `comparison` | `left (연산자) right` |
| `FStateTreeCompareFloatCondition` | `double` **`left`**`, right` | `invert`, `comparison` | 같다. 허용 오차가 없다 |
| `FStateTreeCompareBoolCondition` | `bool` **`left`**`, right` | `invert` | `left == right` |
| `FStateTreeCompareNameCondition` | `Name` **`left`**`, right` | `invert` | 이름이 같다(ASCII 대소문자는 가리지 않는다) |
| `FStateTreeCompareDistanceCondition` | `Vec3d` **`source`**`, target`, `double distance` | `invert`, `comparison` | 두 점의 거리와 `distance`(cm) |
| `FStateTreeRandomCondition` | `float threshold = 0.5` | 없음 | `[0, 1)`에서 뽑은 수가 `threshold`보다 작다 |

- `invert`가 참이면 결과를 뒤집는다. 기본 연산자는 Equal이다.
- 연산자는 `StateTreeComparisonOperator`(UE `EComparisonOperator` — Less·LessOrEqual·Equal·NotEqual·GreaterOrEqual·Greater)다. 저장된 값이 목록에 없으면 노드가 Error `State Tree ({Asset}) node ({Node}) has an unknown comparison operator`를 남기고, 컴파일은 노드를 만들지 못했다는 Error를 더한 뒤 실패한다. UE는 실행할 때마다 ensure 뒤 거짓이다.
- 비교는 C++ 비교를 그대로 쓴다. NaN은 NotEqual만 참이다.
- 거리는 제곱끼리 비교한다(UE와 같다). `distance`가 음수여도 제곱하므로 양수와 같다.
- Random은 실행 난수를 쓴다(SRD96). 노드는 `StateTreeExecutionContext::Random()`으로 뽑는다. `threshold`가 0 이하면 늘 거짓, 1 이상이면 늘 참이다(UE 난수는 1.0도 나와 1이어도 드물게 거짓이다). seed를 주지 않고 시작하면 모든 instance가 같은 순서로 뽑는다(SRD66).

### 11.4 consideration

| UE 5.8 | instance data | 노드 필드 | 점수 |
|---|---|---|---|
| `FStateTreeConstantConsideration` | `float constant = 0` | 없음 | `constant` |
| `FStateTreeFloatInputConsideration` | `float` **`input`**, `Interval<float> interval = [0, 1]` | `FloatCurveSource responseCurve` | 아래 |

`FloatInput`의 점수:

1. `input`이 구간의 어디쯤인지 비율로 바꾸고 [0, 1]로 자른다. 구간의 두 끝이 뒤집혀 있으면(시작 100, 끝 0) 비율은 늘 0이다(UE `TInterval::GetRangePct`). "작을수록 높게"는 내려가는 응답 곡선으로 만든다. 폭이 `SmallNumber` 이하면 `input`이 끝 이상일 때 1, 아니면 0이다.
2. 응답 곡선에 넣는다. 키가 없는 곡선이면 비율이 그대로 점수다.
3. 실행기가 [0, 1]로 자른다(10.3절). `input`이 NaN이면 점수도 NaN이라 실행기가 Error를 남기고 0으로 본다(SRD74 — UE는 1로 자른다).

- 응답 곡선은 인라인 곡선이나 곡선 에셋이다(UE `FRuntimeFloatCurve`). 컴파일이 쓰일 곡선을 실행 노드에 복사한다(SRD98). 곡선 에셋이 풀리지 않으면 그 오류로 컴파일이 실패한다.

### 11.5 property function

모두 결과 필드 하나 이상이 `BindOutput`이다. 묶지 않은 입력은 기본값이다.

| UE 5.8 | 입력 | 결과 |
|---|---|---|
| `FStateTreeBoolean{And,Or,XOr}PropertyFunction` | `bool left, right` | `bool result` |
| `FStateTreeBooleanNotPropertyFunction` | `bool input` | `bool result` |
| `FStateTree{Add,Subtract,Multiply,Divide}IntPropertyFunction` | `int32 left, right` | `int32 result` |
| `FStateTree{Invert,Absolute}IntPropertyFunction` | `int32 input` | `int32 result` |
| `FStateTree{Add,Subtract,Multiply,Divide}FloatPropertyFunction` | `float left, right` | `float result` |
| `FStateTree{Invert,Absolute}FloatPropertyFunction` | `float input` | `float result` |
| `FStateTreeMakeIntervalPropertyFunction` | `float min = 0, max = 1` | `Interval<float> result` |
| `FStateTreeMakeTransformPropertyFunction` | `Vec3d translation`, `Quatd rotation` | `Transform transform`(scale 1) |
| `FStateTreeBreakTransformPropertyFunction` | `Transform transform` | `Vec3d translation`, `Quatd rotation` |

- 0으로 나누면 0이다(정수·실수 모두 UE와 같다).
- 정수 계산이 int32 범위를 넘으면 2의 보수로 돈다(SRD97).
- `Invert`는 부호를 바꾼다(UE 이름 — 역수가 아니다).
- `MakeInterval`은 두 끝의 순서를 바꾸거나 검사하지 않는다.

### 11.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD96 | Random condition은 tree의 실행 난수에서 뽑고, 노드가 쓰는 `StateTreeExecutionContext::Random()`을 연다 | UE는 전역 `FMath::FRandRange`라 seed를 줘도 재현되지 않는다. 같은 seed와 입력이면 같은 결과라는 9.11절의 약속을 지킨다 |
| SRD97 | 정수 property function은 넘치면 돈다. `INT32_MIN / -1`과 그 부호 바꾸기·절댓값은 `INT32_MIN`이다 | UE는 정의되지 않은 동작이고 `INT32_MIN / -1`은 멈춘다. 에셋의 값 하나로 게임이 멈추면 안 된다 |
| SRD98 | 응답 곡선은 컴파일 때 복사한다. 곡선 에셋을 고치면 tree를 다시 컴파일해야 보인다 | template은 에셋 객체를 가리키지 않는다(1.3절). 여러 스레드가 나눠 써도 된다 |
| SRD99 | 구간 미러는 끝의 순서를 검사하지 않는다 | UE `FFloatInterval`도 뒤집힌 값을 저장하고 쓰는 쪽이 정한다. 읽기에서 거부하면 데이터 전체가 읽히지 않는다 |

### 11.7 시험

- condition(`StateTreeNodeCondition_*`): 연산자 여섯 × 작음·같음·큼, 뒤집기, NaN, 거리의 경계와 음수, 이름의 대소문자와 번호, 난수의 경계값과 같은 seed의 재현, 평가마다 새로 뽑기, 모르는 연산자 값과 묶지 않은 입력의 컴파일 Error.
- consideration(`StateTreeNodeConsideration_*`): 구간의 안·밖·끝, 뒤집힌 구간, 폭 0과 아주 작은 폭, NaN, 인라인 곡선·곡선 에셋·빈 곡선·키 없는 에셋, 풀리지 않는 곡선 에셋의 컴파일 Error, 컴파일 뒤 곡선을 고쳐도 점수가 그대로임, 구간·곡선·에셋 참조·연산자의 패키지 왕복.
- property function(`StateTreeNodeFunction_*`): 함수마다 값, 0으로 나누기, 넘침, 뒤집힌 구간, Transform 만들고 풀기. 결과는 비교 condition의 입력(float → double 승격 포함)이나 상태의 struct 매개변수로 이어 읽는다.

### 11.8 아무 enum이나 받는 값(SR5b)

`StateTreeAnyEnum`(UE `FStateTreeAnyEnum`)은 게임이 등록한 enum 하나의 값이다. 노드가 enum 형식을 몰라도 비교하고 점수를 줄 수 있다.

| 필드 | 뜻 |
|---|---|
| `Guid enumType` | 어느 enum인지다. 비면 정하지 않았다 |
| `int64 value` | 열거자 값이다(UE는 uint32 — SRD101) |

둘이 모두 같아야 같은 값이다.

binding 규칙(7.6·7.7절에 더한다):

- enum 소스 → `StateTreeAnyEnum` 대상: 대상 기본값의 `enumType`이 소스 enum과 같아야 한다. 다르거나 비었으면 Error `State Tree ({Asset}) {Owner}: {Target} takes enum ({TargetEnum}), but {Source} is enum ({SourceEnum})`다(TypeMismatch). 대상 배열 원소가 기본값에 없으면 `enumType`이 빈 것으로 본다. `enumType`은 Rocks Strata가 binding을 이을 때 채운다(UE `OnBindingChanged`).
- 컴파일이 대상 경로 끝에 `value`를 붙이고, enum의 underlying에서 int64로 넓히는 `Promote` 복사를 만든다(UE도 `.Value`를 붙인다). 붙인 경로는 단계 상한을 넘지 않는다 — struct 깊이 상한(16)이 `StateTreeAnyEnum`까지 센다. underlying 여덟 종류를 모두 받는다. uint64는 bit를 그대로 옮긴다 — 리플렉션 열거자 값과 같은 표현이다.
- `StateTreeAnyEnum` → `StateTreeAnyEnum`: struct 통째 복사다. 소스가 든 enum은 실행 때에야 안다.
- `StateTreeAnyEnum` → enum과, `StateTreeAnyEnum`이 대상인 출력 binding의 enum 소스는 받지 않는다(호환 아님).

### 11.9 enum condition·consideration(SR5b)

| UE 5.8 | instance data | 노드 필드 | 결과 |
|---|---|---|---|
| `FStateTreeCompareEnumCondition` | `StateTreeAnyEnum` **`left`**`, right` | `invert` | `left == right` |
| `FStateTreeEnumInputConsideration` | `StateTreeAnyEnum` **`input`** | `StateTreeEnumValueScorePairs enumValueScorePairs` | 처음 맞는 짝의 점수, 없으면 0 |

- `StateTreeEnumValueScorePairs`는 `Guid enumType`과 `Array<StateTreeEnumValueScorePair {int64 value; float score}> pairs`다.
- 노드를 만들 때 검사한다. 실패하면 Error를 남기고 컴파일이 실패한다.
  - 두 쪽의 enum이 다르다: `... node ({Node}) mixes two enums ({First}) and ({Second})`.
  - enum이 비었거나 등록되지 않았다: `... node ({Node}) enum ({Id}) is not a registered enum`.
  - 같은 값의 짝이 둘이다: `... node ({Node}) scores enum value {Value} twice`.
- 실행 때 `input`의 enum이 짝의 enum과 다르면 점수는 0이다(SRD102).

### 11.10 태그 condition(SR5b)

| UE 5.8 | Rocks | instance data | 노드 필드 | 결과 |
|---|---|---|---|---|
| `FGameplayTagSingleMatchCondition` | `StateTreeTagSingleMatchCondition` | `Tag` **`left`**`, right` | `exactMatch`, `invert` | `left`가 `right`이거나 그 하위다 |
| `FGameplayTagMatchCondition` | `StateTreeTagMatchCondition` | `TagSet tags`, `Tag tag` | `exactMatch`, `invert` | `tags`에 `tag`나 그 하위가 있다 |
| `FGameplayTagContainerMatchCondition` | `StateTreeTagSetMatchCondition` | `TagSet` **`tags`**`, otherTags` | `matchType`, `exactMatch`, `invert` | `otherTags`의 하나라도(Any)·모두(All) `tags`에 있다 |
| `FGameplayTagQueryCondition` | `StateTreeTagQueryCondition` | `TagSet` **`tags`** | `TagQuery query`, `invert` | `tags`가 질의에 맞는다 |

- `exactMatch`가 참이면 하위 태그를 세지 않는다. `matchType`은 Tags 모듈의 `TagMatchType`이고 기본은 Any다. 모르는 값은 노드가 Error `... node ({Node}) has an unknown tag match type`을 남긴다.
- `otherTags`가 비면 Any는 거짓, All은 참이다(UE와 같다). 빈 질의는 거짓이다. 모양이 깨진 질의는 컴파일 Error `... node ({Node}) has a broken tag query`다.
- 태그 사전으로 판정한다. 노드가 만들 때 `StateTreeBuildContext::RequireTagDictionary()`를 부르면 template의 `NeedsTagDictionary()`가 참이 되고, 사전 없는 문맥은 Start·Tick·Stop·에셋 부르기에서 실패하고 약한 문맥의 `Run`은 거짓이다(9.3절과 같다). 노드 콜백을 부르는 길이 모두 검사하므로 `ExitState`·`TreeStop`에서도 확인 없이 쓴다. 실행 중인 tree를 다시 Start할 때는 멈추기 전에 검사해, 실패하면 돌던 tree가 그대로다. 노드는 `StateTreeExecutionContext::Tags()`로 읽는다. 사전에 없는 태그는 `exactMatch`여도 아무도 갖지 않은 것이다(SRD103).
- 그 Error의 문구는 event만의 것이 아니게 `State Tree ({Asset}) needs a tag dictionary to match tags ({Code})`로 바꾼다.

### 11.11 객체 condition(SR5b)

| UE 5.8 | instance data | 노드 필드 | 결과 |
|---|---|---|---|
| `FStateTreeObjectIsValidCondition` | `WeakObjectRef<Object>` **`object`** | `invert` | 객체가 살아 있다 |
| `FStateTreeObjectEqualsCondition` | `WeakObjectRef<Object>` **`left`**`, right` | `invert` | 같은 객체이거나, 둘 다 없다 |
| `FStateTreeObjectIsChildOfClassCondition` | `WeakObjectRef<Object>` **`object`**, `Guid classType` | `invert` | 객체가 살아 있고 클래스가 `classType`이거나 그 파생이다 |

- 객체가 살아 있는지는 Registry만 안다. 실행 문맥에 `StateTreeObjectAccess`를 준다(`SetObjectAccess`, SRD104).
  - `StateTreeObjectAccess(ObjectRegistry&, const ObjectAccessContext&)`. `Inspect(handle)`은 상태(`StateTreeObjectState` — Alive·Missing·Denied)다. virtual이다 — SR6의 World 구현이 파괴를 기다리는 Actor를 빼도록(UE `IsValid`). `IsValid`(Alive인지)·`IsA`(살아 있고 클래스가 그 파생인지)·`AreSame`은 그 답으로 정한다.
  - 접근이 거부되면(다른 스레드·다른 문맥·Registry 종료·GC 중) Denied이고 세 판정이 모두 거짓이며 Error `State Tree object access failed ({Code})`를 남긴다. 죽은 객체는 오류가 아니다.
  - 부모 문맥에서 만드는 문맥과 약한 문맥도 이어받는다. 문맥보다 오래 살아야 한다.
- 노드가 `StateTreeBuildContext::RequireObjectAccess()`를 부르면 template의 `NeedsObjectAccess()`가 참이 된다. 없이 Start·Tick·Stop하거나 그런 에셋을 부르거나 약한 문맥으로 `Run`하면 Error `State Tree ({Asset}) needs object access to test objects ({Code})` 뒤 실패한다(NotReady).
- `Equals`에서 "없다"는 null이거나 살아 있지 않은 것이다. UE의 객체 참조는 객체가 사라지면 null이 되기 때문이다. 같은 handle이면 죽었어도 같다. 거부된 쪽은 있는지 모르므로 다른 handle과 같지 않다.
- `classType`은 클래스 id다. `ClassRef<Object>`는 리플렉션이 받지 않는다. 비면 늘 거짓이다(UE). 비지 않았는데 등록된 클래스가 아니면 컴파일 Error `... node ({Node}) class ({Id}) is not a registered class`다. `ClassRef<T>` 소스를 `Guid` 대상에 이을 수 있게 `Plain` 복사를 더한다(7.7절).

### 11.12 결정(SR5b)

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD101 | `StateTreeAnyEnum`의 값은 int64다 | UE는 uint32라 음수와 32 bit를 넘는 열거자가 잘린다. Rocks enum은 underlying 여덟 종류를 받는다 |
| SRD102 | EnumInput은 실행 때도 enum 형식을 견준다 | UE는 값만 본다. `StateTreeAnyEnum` 소스가 다른 enum을 들고 오면 우연히 같은 수가 점수를 받는다 |
| SRD103 | 태그 condition은 `exactMatch`여도 사전을 요구한다 | 사전에 없는 태그의 뜻을 Tags 모듈과 같게 한다(TagDictionary 6절). binding과 노드 필드에 따라 필요가 바뀌지 않는다 |
| SRD104 | 객체를 보는 길은 실행 문맥에 준다. 없으면 노드 콜백을 부르는 모든 호출(Stop 포함)이 실패한다 | instance data는 handle만 든다. StateTree 모듈은 World를 모르므로 파괴를 기다리는 객체의 판정은 World 쪽이 바꾼다 |

### 11.13 시험(SR5b)

- 값과 binding(`StateTreeAnyEnum_*`): underlying 여덟 종류의 음수·상한, 묶음 매개변수의 enum 소스, struct 통째 복사, enum이 다르거나 빈 대상·기본값에 없는 배열 원소·enum 대상·출력 binding의 컴파일 Error.
- enum 노드(`StateTreeNodeCondition_CompareEnum*`, `StateTreeNodeConsideration_EnumInput*`): 같음·다름·뒤집기, 형식이 다른 두 값, 점수 짝의 순서·없음, 노드 검사 Error 셋, 실행 때 다른 enum.
- 태그(`StateTreeNodeCondition_Tag*`): 하위·상위·정확히·빈 값·모르는 태그, Any·All과 빈 집합, 질의의 맞음·안 맞음·빈 질의·깨진 질의, 사전 없는 Start 실패, 패키지 왕복.
- 객체(`StateTreeNodeCondition_Object*`): 살아 있음·파괴 요청·회수·null, 같은 객체·다른 객체·둘 다 없음, 파생·다른 클래스·빈 클래스·모르는 클래스, `ClassRef` 소스, 객체 접근 없는 Start·Tick·Stop·약한 문맥 실패, 부른 에셋만 접근이 필요한 tree, 거부된 접근, 약한 문맥·부모 문맥이 이어받음, 가짜 `StateTreeObjectAccess`로 바꾼 판정.
