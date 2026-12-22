# StateTree — 11. 표준 노드

[목차](README.ko.md)

## 11. SR5 — 표준 노드

코드를 쓰지 않고 에셋만으로 조건·점수·계산을 만들 때 쓰는 노드다. 예: "체력 비율이 0.3보다 작으면 도망 상태로", "거리가 가까울수록 근접 공격의 점수를 높게".

### 11.1 나눔과 범위

| 단계 | 내용 | 절 |
|---|---|---|
| SR5a | 비교 condition(Int·Float·Bool·Name·Distance)과 Random, Constant·FloatInput consideration, 논리·정수·실수·구간·Transform property function | 11.2–11.5 |
| SR5b | 아무 enum이나 받는 값(UE `FStateTreeAnyEnum`), Enum 비교 condition, EnumInput consideration, gameplay tag condition 넷, 객체 condition | SR5b 설계 |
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
