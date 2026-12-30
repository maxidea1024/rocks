# StateTree — 11. 표준 노드

[목차](README.ko.md)

## 11. SR5 — 표준 노드

코드를 쓰지 않고 에셋만으로 조건·점수·계산을 만들 때 쓰는 노드다. 예: "체력 비율이 0.3보다 작으면 도망 상태로", "거리가 가까울수록 근접 공격의 점수를 높게".

### 11.1 나눔과 범위

| 단계 | 내용 | 절 |
|---|---|---|
| SR5a | 비교 condition(Int·Float·Bool·Name·Distance)과 Random, Constant·FloatInput consideration, 논리·정수·실수·구간·Transform property function | 11.2–11.5 |
| SR5b | 아무 enum이나 받는 값(UE `FStateTreeAnyEnum`), Enum 비교 condition, EnumInput consideration, 태그 condition 넷, 객체 condition 셋 | 11.8–11.13 |
| SR5c | Delay task, RunParallelStateTree task와 `StateTreeReference`, 다른 실행을 host로 두는 instance data와 "다음 판정까지 남기기" 범위 | 11.14–11.18 |

이 장에서 하지 않는 것:

| 항목 | 단계 |
|---|---|
| Actor property function, DebugText task(World가 필요하다) | SR6(12.5절), 12.12절 |
| 노드 설명 글(UE `GetDescription`)과 노드 표시 이름 | Rocks Strata |
| 노드가 남기는 debugger 글(UE `SET_NODE_CUSTOM_TRACE_TEXT`) | 두지 않는다. 노드 사건에 instance의 값이 실린다(14.5절). 글은 `LogStateTree`에 남긴다(SRD139) |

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
- 노드가 `StateTreeBuildContext::RequireObjectAccess()`를 부르면 template의 `NeedsObjectAccess()`가 참이 된다. 없이 Start·Tick·Stop하거나 그런 에셋을 부르거나 약한 문맥으로 `Run`하면 Error `State Tree ({Asset}) needs object access ({Code})` 뒤 실패한다(NotReady).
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


### 11.14 SR5c — Delay와 다른 tree를 나란히 돌리는 task

나눔:

| 단계 | 내용 |
|---|---|
| SR5c1 | Delay task |
| SR5c2 | 다른 실행을 host로 두는 instance data(event 대기열·template·override 표를 함께 쓴다), RunParallel task와 `StateTreeReference` |
| SR5c3 | `StateTreeReference::parameters`의 멤버에 거는 binding과 Tick·나가기 복사 |

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeDelayTask` | `StateTreeDelayTask`·`StateTreeDelayTaskInstanceData` |
| `FStateTreeRunParallelStateTreeTask` | `StateTreeRunParallelStateTreeTask`·`…InstanceData` |
| `FStateTreeReference` | `StateTreeReference{asset, parameters, parameterOverrides}`(저장하는 형식) |
| `FStateTreeReferenceOverrides` | 컴포넌트와 함께 SR6. 실행에 넘기는 값은 `StateTreeLinkedOverride` 그대로다 |
| `FStartParameters::SharedEventQueue`, `SetSharedEventQueue` | `StateTreeInstanceData::Initialize(templ, parentContext)` |
| `FEventsPendingForNextTransitionProcessingScope` | host가 있는 실행의 전환 판정이 스스로 한다(SRD106) |
| `FStateTreeRunParallelStateTreeExecutionExtension` | task 안의 `StateTreeTickScheduler` |
| `ICompileNodeContext::GetInstanceDataView` | `StateTreeNode::CompileInstance` |

### 11.15 Delay task(SR5c1)

`duration`(기본 1초)만큼 기다렸다가 성공한다. `randomDeviation`을 주면 [max(0, duration − 편차), duration + 편차]에서 뽑는다. `runForever`면 전환이 나갈 때까지 돈다.

- 시간은 들어갈 때 한 번 정한다. Tick과 나가기에서 binding을 다시 복사하지 않는다(UE와 같다). 편차가 0이어도 난수를 한 번 뽑는다(9.11절과 같은 규칙).
- Tick마다 `deltaTime`을 빼고 0 이하가 되면 성공이다. 뽑은 시간이 0이어도 끝나는 것은 다음 Tick이다.
- 남은 시간을 일정 tick 요청으로 넣는다. 그래서 다른 할 일이 없는 tree는 그동안 잔다. 요청은 끝날 때와 나갈 때 지운다. 일정 tick 판단에는 요청만 들고 task 자체는 들지 않는다.
- 두 값이나 그 합이 유한하지 않으면 Error `State Tree ({Asset}) node ({Node}) needs a finite duration, but got {Duration} with deviation {Deviation}` 뒤 Failed다. UE는 확인하지 않아 NaN이면 끝나지 않는다. 편차가 음수면 두 끝이 바뀔 뿐이다.

### 11.16 다른 실행을 host로 두기(SR5c2)

```cpp
StateTreeInstanceData child(allocator);
child.Initialize(templ, parentContext);          // parentContext의 실행이 host다
StateTreeExecutionContext context(parentContext, child);
context.Start();
```

- host가 있는 실행은 host의 event 대기열, `AddLinkedTemplate`로 넣은 template, `SetLinkedOverrides`의 표를 함께 쓴다. host가 다시 host를 두면 맨 위의 것이다. host는 이 data보다 오래 살아야 한다(SRD105). `Reset`은 host도 놓는다.
- host는 문맥으로 받는다. 같은 에셋을 다시 부르는지 볼 때 부른 노드가 어느 tree의 것인지 알아야 한다(SRD107). 준비하지 않은 문맥은 NotReady, 자기 자신이나 자기 위의 실행을 host 아래에 두려 하면 InvalidArgument이고 돌던 실행은 그대로다.
- `Events()`는 함께 쓰는 대기열이다. 이 실행의 Start·Stop·Reset·판정 끝은 그 대기열을 비우지 않는다. 비우는 것은 맨 위 실행뿐이다. 이 실행에 `AddLinkedTemplate`·`SetLinkedOverrides`를 부르면 InvalidArgument다. 맨 위 실행에 넣는다. 이 실행의 문맥으로 보낸 event는 맨 위 실행을 깨운다.
- 병렬 tree의 전환 판정은 부모의 전환 판정 안에서 돈다. 그 안에서 들어가거나 나간 상태가 보낸 event는 부모의 이번 판정 끝에 지워지면 안 된다. 그래서 host가 있는 실행의 Tick 전환 절반(판정, 나가기, 들어가기, 미룬 Stop) 동안 넣은 event에는 "다음 판정까지 남김" 마커를 단다. 판정 끝은 마커 없는 것을 지우고 남은 것의 마커를 뗀다. 남은 것의 순서는 그대로다.
- 대기열에 event가 있다는 이유로 다음 Tick을 바라는 것은 맨 위 실행뿐이다. 병렬 tree도 바라면 아무도 쓰지 않은 event가 지워진 뒤에도 그 요청이 부모에 남아 tree가 한 번 더 깬다.
- 약한 문맥의 `Run`이 도는 동안에는 이 실행과 그 위의 host가 모두 "갱신 중"이다(9.13절). 그 안에서 host를 Stop하면 다음 Tick으로 미루고, Start·Tick은 Error 뒤 Failed다. 막지 않으면 host의 나가기가 지금 도는 실행을 없앤다.
- 판정 안에서 넣은 event도 바로 뒤에 도는 다른 병렬 tree와 부모의 전환이 이번 판정에서 볼 수 있다(UE와 같다).

### 11.17 RunParallel task(SR5c2)

상태가 도는 동안 다른 StateTree 에셋을 나란히 돌린다. LinkedAsset 상태와 달리 이 상태의 자식도 함께 돈다. 예: "전투" 상태가 자식으로 이동을 고르는 동안 "조준" 에셋을 나란히 돌린다.

```cpp
task->stateTree.asset = aimTree;
task->stateTree.parameters = /* aimTree의 전역 매개변수 사본 */;
task->stateTree.parameterOverrides = {rangeId};  // 이 task만 Range를 바꾼다
task->transitionHandlingPriority = StateTreeTransitionPriority::Low;  // 부모 전환이 먼저다
data.AddLinkedTemplate(aimTemplate);             // LinkedAssets()에 들어 있다
```

**컴파일**

- 에셋을 `LinkedAssets()`에 넣는다. 순서는 상태가 부르는 것, 노드가 부르는 것이고 같은 에셋은 한 번이다. 자기 에셋, 스키마 없는 에셋, 스키마 클래스가 다른 에셋은 LinkedAsset 상태와 같은 오류다(10.10절 — 문구의 자리는 `state (…)`나 `node (…)`이고 로그 template의 칸은 `{Where}`다). 에셋과 `stateTreeOverrideTag`가 모두 비면 Warning `State Tree ({Asset}) node ({Node}) has no state tree and no tag to override it, it always fails`다.
- `stateTree`는 노드 필드다. instance data는 강한 참조를 담지 못하므로(SRD17) 매개변수 묶음 `parameters`만 가진다. `StateTreeNode::CompileInstance`가 template에 복사한 instance를 받아(실패하면 Error `State Tree ({Asset}) node ({Node}) instance data can't be compiled ({Code})`, 안에서 태그·객체 연결이 실패했는데 노드가 알리지 않으면 link와 같은 Error), `stateTree.parameters`에서 `parameterOverrides`가 가리킨 서술만 남긴 묶음을 넣는다. 나머지는 부른 에셋의 기본값이다. 규칙과 Warning은 SRD84와 같다. 여기서 더한 태그 사전·객체 접근 요구도 template에 든다. property ref 서술은 노드가 정할 수 없으므로 Warning `State Tree ({Asset}) {Where} parameter override {Id} is a property reference, which a node can't set. The default value of {Kind} '{Target}' is used` 뒤 뺀다.
- UE `EventHandlingPriority`는 두지 않는다. 노드가 이미 `transitionHandlingPriority`를 가진다. UE의 컴파일은 앞의 값을 뒤의 값에 옮긴다.

**실행**

| 때 | 하는 일 |
|---|---|
| EnterState | 부를 template을 정한다. `stateTreeOverrideTag`에 맞는 override가 있으면 그것(10.11절 표의 규칙), 없으면 `stateTree.asset`이다. 새 instance data를 이 실행을 host로 만들고 Start한다. 결과가 그대로 task의 결과다. Running이면 일정 tick 요청을 넣는다 |
| Tick | `TickUpdateTasks`의 결과를 돌려준다 |
| TriggerTransitions | `TickTriggerTransitions`를 부른다. 병렬 tree가 여기서 끝나면 `FinishTask`로 이 task를 끝낸다(Succeeded만 성공) |
| ExitState | 요청을 지우고 Stop한 뒤 instance data를 없앤다. 외부 data를 모으지 못해 Stop이 안 되면 Error `State Tree ({Asset}) node ({Node}) can't stop parallel tree '{Target}'. It is removed without exiting its states` 뒤 없앤다 |

- 다음은 Error 뒤 Failed다. 부르는 template은 지금 노드의 것이다.
  - 부를 에셋이 비었다: `State Tree ({Asset}) node ({Node}) can't run a parallel tree: no state tree is set`
  - template이 없다: `… can't run its parallel tree: no template was added for it`(실행 한 번에 에셋마다 한 번)
  - 같은 에셋이 이미 돈다: `… can't run parallel tree '{Target}': it is already running`(SRD107)
  - 스키마나 문맥 data 서술이 다르다: `… can't run parallel tree '{Target}': it does not have a compatible schema`
  - 할당 실패: `… can't run parallel tree '{Target}': {Code}`
- 전역 매개변수는 부른 template의 기본값에 남긴 override를 얹은 것이다. 부른 에셋만 다시 컴파일했어도 id로 맞춘다. 맞지 않는 id는 Warning `… parameter {Id} does not match parallel tree '{Target}'. The default value is used` 뒤 기본값이다.
- 난수 seed는 부모 실행의 난수에서 뽑는다(SRD108).
- 병렬 tree의 다음 tick 때를 Start·Tick·전환 판정 뒤마다 부모의 요청에 옮긴다. 병렬 tree가 갱신 밖에서 깨면(약한 문맥의 event·`FinishTask` 등) scheduler가 같은 일을 하고, 그래서 부모도 깬다. 대기열의 event는 이 요청에 넣지 않는다. 대기열의 주인인 부모가 스스로 깨고, 넣으면 아무도 쓰지 않은 event로 한 번 더 깬다.
- 병렬 tree는 부모 instance의 자리 안에 산다. 부모를 Stop 없이 Reset하면 병렬 tree의 노드도 ExitState를 받지 않고 사라진다. 부모 자신의 노드와 같다.
- 문맥 data·태그 사전·객체 접근·외부 data 수집기는 부모 문맥에서 받는다(6.5절). 외부 data는 병렬 tree의 문맥이 따로 모은다.

### 11.18 병렬 tree의 매개변수 binding(SR5c3)

- instance의 `parameters` 안의 멤버는 binding의 대상이다. 컴파일이 남긴 서술, 곧 `parameterOverrides`에 든 것만 걸 수 있다. 없는 서술은 7장의 경로 오류다. UE도 override하지 않은 값은 기본값으로 되돌린다.
- 이를 위해 경로가 struct의 `PropertyBag` 멤버 안으로 내려간다(8.2절). 배치는 컴파일한 instance 기본값의 것이다. 병렬 tree에만 두는 규칙이 아니라 모든 노드 instance에 같다.
- 들어갈 때는 늘 반영한다. `copyParametersOnTick`·`copyParametersOnExitState`를 켜면 Tick 앞과 나가기 앞에도 binding을 복사해 병렬 tree의 전역 매개변수로 옮긴다. 값만 제자리에 쓰므로 배치 할당은 없다. 문자열 같은 값의 복사가 실패하면 Error `State Tree ({Asset}) node ({Node}) can't update the parameters of parallel tree '{Target}': {Code}` 뒤, Tick이면 task가 Failed이고 나가기면 그대로 멈춘다.
- `copyParametersOnTick`은 자는 부모를 깨우지 않는다(UE와 같다). 부모가 자는 동안 바뀐 값은 부모가 다음에 깰 때 옮긴다.
- override로 부른 tree에는 옮기지 않는다(SRD109).

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD105 | 병렬 실행은 부모 instance data를 가리키고, 대기열·template·override 표를 거기서 읽는다 | UE는 대기열을 참조 수로 나누고 override 표는 문맥을 만들 때마다 복사한다. 병렬 tree는 부모의 자리 안에서만 살므로 수명이 저절로 맞고, 표를 바꾸면 바로 보인다 |
| SRD106 | "다음 판정까지 남기기"는 host가 있는 실행의 Tick 전환 절반이 스스로 한다 | UE는 task가 scope를 연다. 병렬로 돌리는 다른 노드가 빠뜨리면 event가 조용히 사라진다 |
| SRD107 | 같은 에셋이 도는지는 지금 노드의 tree와 그것을 부른 tree들, 그리고 host마다 같은 사슬을 본다 | UE는 한 실행 안만 보아 서로를 병렬로 부르는 에셋을 찾지 못한다고 적었다. 그 경우 끝없이 할당한다. 부른 사슬에 없는 활성 tree(형제 LinkedAsset)는 되풀이가 아니므로 막지 않는다 |
| SRD108 | 병렬 tree의 seed는 부모의 난수에서 뽑는다 | 고정 기본 seed면 나란히 도는 tree들이 같은 값을 뽑는다. UE는 시각을 쓴다(SRD66) |
| SRD109 | override로 부른 병렬 tree에는 이 task의 매개변수를 옮기지 않는다 | UE 주석과 같다. UE 구현은 override가 같은 에셋을 가리키면 옮겨 override의 값을 덮는다 |
| SRD110 | 부를 에셋 자체에는 binding을 걸 수 없다. 실행 쪽이 바꾸려면 override 태그를 쓴다 | UE는 `FStateTreeReference`를 통째로 이을 수 있다. Rocks의 매개변수와 instance는 에셋을 붙잡지 못하고, template은 실행 전에 넣어야 한다. override 표가 그 둘을 이미 푼다 |

**시험**

- `StateTreeDelayTask_*`: 끝나는 Tick, 0초, 편차의 두 끝과 같은 seed의 되풀이, 편차가 시간보다 큼, runForever, 유한하지 않은 값, 다시 들어가면 새로 뽑음, 일정 tick 요청(남은 시간·끝난 뒤·나간 뒤), 저장 왕복.
- `StateTreeEventQueue_*`: 마커가 남기는 것과 순서, 마커를 떼면 다음에 지워짐, 겹친 범위, 상한.
- `StateTreeHost_*`: 대기열·template·표 나눔, Start·Stop·Reset이 비우지 않음, 세 겹, 넣기 거부.
- `StateTreeRunParallelCompile_*`: `LinkedAssets()`, 오류 셋과 Warning, 남긴 매개변수.
- `StateTreeRunParallel_*`: UE 시험 옮김(BasicExecution, InvalidReference, RecursionDetection, 전역 task의 자기 호출, ParallelTreeSendEvents, ParallelEventPriority 셋, Completion), 서로 부르는 두 에셋, override 태그(맞음·빈 에셋·사전 없음), 매개변수, seed, 부모를 깨우기, 쓰지 않은 event 뒤 다시 자기, 부모 Reset, 할당 실패마다(override로 부르는 길 포함), 누수.
- `StateTreeRunParallelNested_*`: 세 겹의 event와 깨우기, 나가기와 미룬 Stop에서 보낸 event, 전역 task·LinkedAsset 안의 task, 자기 위를 가리키는 override, 자식의 약한 `Run` 안에서 부모 Stop·Start·Tick, 자식이 자신을 Stop, 외부 data 수집 실패로 Stop하지 못함.
- `StateTreeCompileInstance_*`: 고치는 것은 template의 사본뿐임, 더한 요구, 실패와 알리지 않은 연결 실패.
- `StateTreeRunParallelBinding_*`(SR5c3): UE CopyInstanceDataOnTick·OnExitState, 끈 상태, override하지 않은 서술, 같은 대상 둘, override로 부른 tree.
