# StateTree — 10. utility·무작위 선택, property function, 연결 상태

[목차](README.ko.md)

## 10. utility·무작위 선택, property function, 연결 상태

### 10.1 나눔

SR4를 다섯으로 나눈다. 단계마다 세부 설계 → 구현 → 리뷰다.

| 단계 | 내용 | 절 |
|---|---|---|
| SR4a | consideration 노드와 점수 식, 상태 `weight`·`considerations`, 선택 방식 셋(무작위·가장 높은 utility·utility 비례 무작위) | 10.2–10.6 |
| SR4b | property function과 그 평가 범위 data(SR4b1), 실행 runtime data(SR4b2) | 10.7–10.8 |
| SR4c | 여러 frame, Subtree·Linked 상태, 연결 상태의 매개변수(`SubtreeParameterData`), 부모 frame으로 건너가는 property ref | 10.9 |
| SR4d | LinkedAsset 상태, 연결 에셋 override, frame마다 전역 노드·외부 data | 10.10·10.11 |
| SR4e | 스키마의 선택 규칙(`GetStateSelectionRules` — SRD23이 고정한 값을 스키마가 정한다) | 10.12 |

### 10.2 SR4a — UE 근거와 대응

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeConsiderationBase`(편집 몫) | `StateTreeConsideration`(에셋 노드, `StateTree/StateTreeConsideration.h`) |
| 같은 것(실행 몫 — `GetScore`·`GetNormalizedScore`·`Operand`·`DeltaIndent`) | `StateTreeRuntimeConsideration`(`StateTree/Runtime/StateTreeRuntimeConsideration.h`) |
| `UStateTreeState::Weight`·`Considerations` | `StateTreeState::weight`·`considerations` |
| `FCompactStateTreeState::UtilityConsiderationsBegin`·`Num`·`Weight`·`ConsiderationEvaluationScopeMemoryRequirement` | `StateTreeCompactState::considerationsBegin`·`considerationsNum`·`weight`·`considerationScopeSize`·`considerationScopeAlignment` |
| `EvaluateUtilityWithValidation` | `StateTreeExecutionCore::EvaluateUtility` |
| `SelectStateInternal_TrySelectChildrenAtRandom`·`…WithHighestUtility`·`…AtRandomWeightedByUtility` | `SelectChildrenAtRandom`·`SelectChildrenWithHighestUtility`·`SelectChildrenWeightedByUtility` |

예: 자식 셋 가운데 점수가 가장 높은 상태로 들어간다.

```cpp
combat->selectionBehavior = StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
flee->weight = 2.0f;                 // 정규화한 점수에 곱한다
// flee->considerations = [체력 낮음, (그리고) 적 가까움]
```

### 10.3 점수

- 노드 점수: 파생이 `protected virtual float Score(StateTreeExecutionContext&) const noexcept`(기본 0)를 구현하고, 실행기는 `NormalizedScore`(결과를 [0, 1]로 자른다)만 부른다.
- 식은 condition과 같은 모양이다(첫 항 Copy·들여쓰기 0, 그 뒤 `expressionOperand`·`expressionIndent`를 [0, 4]로 자름). 연산은 And = min, Or = max, Multiply = 곱이다. Copy는 첫 항 밖에서 Error다(SRD20과 같다).
- 상태 점수 = `weight × 식 결과`. consideration이 없으면 0이다(`weight`를 보지 않는다 — UE 그대로).
- binding 소스를 읽지 못하면 식 전체가 0이고 남은 consideration은 부르지 않는다(UE). 로그는 condition의 Warning과 짝이 되는 `State Tree ({Asset}) state ({State}): utility score is 0 because source data cannot be accessed`다.
- `Score`가 NaN이면 Error `State Tree ({Asset}) consideration ({Node}) returned a score that is not a number`를 내고 식 전체가 0이다(SRD74). 남은 consideration은 부르지 않는다. 무한대는 자르기가 처리한다.
- 평가 범위 instance는 상태 하나의 목록을 평가하는 동안만 산다(SRD27과 같은 버퍼). 자식을 고르는 걷기는 모든 자식의 점수를 얻은 뒤에 하므로 버퍼 사용이 겹치지 않는다. instance를 만들지 못하면 condition과 같이 tree를 Failed로 끝낸다(SRD26).
- 콜백의 규칙(전환 요청·`Stop`·약한 문맥)은 condition과 같다(SRD37, 9.13절). "지금 상태"는 점수를 매기는 자식 상태다. 다른 점 하나: 그 자식은 아직 고른 상태가 아니라 실행 id가 없으므로, 이미 활성일 때가 아니면 약한 문맥은 빈 것이고 나중에 그 상태로 들어가도 유효해지지 않는다(UE도 이때 상태 id를 찾지 못한다).
- 평가하다 tree를 Failed로 끝내도 이미 시작한 선택은 끝까지 걷는다. 멈춤은 그 갱신의 끝에서 처리한다(condition과 같다 — SRD26).
- 조상 상태의 task를 소스로 하면 그 조상에 새로 들어가는 동안은 값이 없으므로 0점이고 위 Warning이 난다. UE는 0점만 주고 알리지 않는다

### 10.4 선택

세 방식 모두 자식이 없으면 이 상태를 고른다. 후보는 자식 전부다. 꺼진 자식도 후보에 들고 걷기에서 떨어진다(UE 그대로).

| 방식 | 순서 |
|---|---|
| `TrySelectChildrenAtRandom` | 남은 후보에서 고르게 하나를 뽑아 걷는다. 실패하면 후보에서 빼고 다시 뽑는다 |
| `TrySelectChildrenWithHighestUtility` | 점수가 높은 것부터 걷는다. 같은 점수는 자식 순서다(SRD75). 0점 후보도 걷는다 |
| `TrySelectChildrenAtRandomWeightedByUtility` | 점수가 0보다 큰 자식만 후보다. 점수 합에 `[0, 1)` 난수를 곱한 값이 드는 후보를 걷는다. 실패하면 그 점수를 합에서 빼고 다시 뽑는다. 후보가 없으면 실패다 |

- 난수는 9.11절의 실행 난수 stream이다. 같은 seed와 같은 입력은 같은 선택을 낸다. 선택이 실패로 끝나도 쓴 난수는 되돌리지 않는다(UE와 같다).
- 비례 뽑기에서 반올림 때문에 어느 구간에도 들지 않으면 마지막 후보다(UE). 합은 뺄셈으로 줄이지 않고 남은 후보에서 다시 더한다 — 뺄셈은 오차가 쌓여 합이 0 아래로 갈 수 있다.
- 점수는 그 부모에 들어갈 때 한 번 매긴다. 후보를 걷다가 실패해도 다시 매기지 않는다(UE).
- 부모의 필요 event가 여럿이면 event마다 자식 걷기를 다시 하므로(9.7절) 점수와 뽑기도 다시 한다.
- 후보 목록은 instance data의 임시 배열에 쌓고 걷기가 끝나면 쌓기 전 길이로 되돌린다. 선택이 깊어지면 그 위에 이어 쌓는다. 용량은 남으므로 익숙해진 tree는 선택 때 할당하지 않는다. 늘리지 못하면 tree를 Failed로 끝낸다(SRD26).

### 10.5 컴파일

- 노드 순서: 모든 상태의 전환 뒤에, 상태 번호 순으로 consideration을 만든다(UE `CreateStateConsiderations`).
- `weight`가 유한하지 않거나 음수면 Error `State Tree ({Asset}) state ({State}): weight {Value} has to be finite and not negative`다(UE는 편집기가 0 아래를 막는다).
- 부모가 utility를 쓰지 않는 상태(맨 위 상태 포함)에 consideration이 있으면 Warning `State Tree ({Asset}) state ({State}): considerations have no effect because the parent does not select children by utility`다. 노드는 그대로 컴파일한다(UE).
- 빈 목록 항목은 Error, 목록 상한은 다른 목록과 같다(condition과 같은 규칙과 문구에서 이름만 consideration).
- binding: 대상으로만 쓴다. 볼 수 있는 소스는 같은 상태의 enter condition과 같고(문맥·전역 매개변수·전역 노드·조상 상태의 task·상태 매개변수·필요 event), 출력 binding과 dispatcher·listener의 규칙도 condition과 같다. consideration은 소스가 되지 않는다.
- 자기 상태의 매개변수와 필요 event는 점수를 매길 때 아직 고르지 않은 상태의 값이라 그 상태가 활성일 때만 읽힌다. 이렇게 묶으면 Warning `State Tree ({Asset}) state ({State}) consideration ({Node}) reads {Source} of its own state, which is available only while the state is active`를 낸다(SRD76).

### 10.6 시험과 결정

시험(StateTree 모듈 `Tests/`):

| 시험 | 내용 |
|---|---|
| `StateTreeUtilityCompile_*` | 노드 순서·칸, `weight` 오류, 효과 없는 consideration Warning, Copy·빈 항목·상한, binding 볼 수 있는 소스와 자기 상태 Warning, 스키마가 막는 노드 |
| `StateTreeUtility_Score*` | 연산 셋, 들여쓰기 식, 자르기, NaN, consideration 없음, 소스 없음, `weight`, 평가 범위 instance의 수명, 할당 실패 |
| `StateTreeUtility_Highest*` | 순서, 같은 점수, 실패한 후보 다음, 0점, 꺼진 자식, 자식 없음, 중첩 |
| `StateTreeUtility_Random*` | 같은 seed 재현, 모든 자식이 뽑힘, 실패한 후보 제외, 모두 실패 |
| `StateTreeUtility_Weighted*` | 0점 제외, 비율(고정 seed 1–96에서 정확한 횟수), 실패 뒤 다시 뽑기, 모두 0점 |
| `StateTreeUtility_MixedNested`·`EventCandidates`·`ReselectWithoutAllocation` | 방식이 다른 선택의 중첩, event 후보마다 다시 매기기, 다시 고를 때 할당 없음과 난수 이어 가기 |
| `StateTreeAsset_*` | 새 칸과 노드의 저장 왕복 |

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD74 | NaN 점수는 Error 뒤 식 전체를 0으로 한다 | UE는 `FMath::Clamp`의 비교 방식 때문에 NaN이 1점이 될 수 있어(컴파일러의 부동소수 옵션에 따라 다르다) 고장 난 노드가 가장 잘 뽑힌다. 결과를 하나로 정하고 원인을 로그로 알린다 |
| SRD75 | 같은 점수는 후보가 실패한 뒤에도 자식 순서를 지킨다 | UE 문서 주석은 "같으면 순서대로"지만 구현은 실패한 후보 자리에 마지막 후보를 옮겨 순서가 섞인다. 주석이 말하는 뜻을 따른다 |
| SRD76 | 자기 상태의 값을 읽는 consideration은 컴파일하되 Warning을 낸다 | UE는 아무 말 없이 0점을 준다. 활성 상태를 다시 고를 때는 읽히므로 Error로 막지 않는다 |

### 10.7 SR4b1 — property function

SR4b를 둘로 나눈다. SR4b1은 property function, SR4b2(10.8절)는 실행 runtime data다.

property function은 binding 하나의 소스를 계산하는 노드다. 주인(binding 대상 — 노드 instance나 상태 매개변수)의 입력 binding을 복사하기 바로 앞에 불린다.

| UE 5.8 | Rocks |
|---|---|
| `FStateTreePropertyFunctionBase`(편집 몫) | `StateTreePropertyFunction`(에셋 노드, `StateTree/StateTreePropertyFunction.h`) |
| 같은 것(실행 몫 — `Execute`) | `StateTreeRuntimePropertyFunction`(`StateTree/Runtime/StateTreeRuntimePropertyFunction.h`) |
| `FPropertyBindingBinding::PropertyFunctionNode` | `StateTree::propertyFunctions`(에셋의 함수 목록) + binding의 소스 id(SRD80) |
| `FPropertyBindingCopyInfoBatch::PropertyFunctionsBegin`·`End`, `PropertyFunctionEvaluationScopeMemoryRequirements` | `StateTreeCopyBatch::functionsBegin`·`functionsEnd`·`functionScopeSize`·`functionScopeAlignment` |
| `CreatePropertyFunctionsForStruct`·`CreatePropertyFunction` | `StateTreeCompiler::CreatePropertyFunctions` |
| `EvaluatePropertyFunctions…` | `StateTreeExecutionCore::ExecuteFunctions` |

예: task의 `distance`를 두 값의 곱으로 채운다.

```cpp
StateTreePropertyBinding binding(allocator);
// tree.propertyFunctions = [multiply]          // instance: left·right 입력, result 출력
binding.source = {multiply.id, "result"};       // 소스가 함수이므로 복사 앞에 부른다
binding.target = {moveTask.id, "distance"};
// multiply의 left·right는 대상이 multiply.id인 다른 binding이 채운다.
```

**편집 데이터**

- 함수 노드는 다른 노드처럼 에셋의 하위 객체이고 `propertyFunctions`에 둔다. 배열의 순서는 뜻이 없다. 어느 binding이 쓰는지는 binding의 소스 id가 정한다.
- 함수 하나는 **대상 하나**만 쓴다. 대상이 둘이면 Error `State Tree ({Asset}) property function ({Name}) is used by more than one binding target`이다. 같은 대상의 binding 여럿은 결과를 나눠 읽고, 함수는 한 번만 부른다.
- 쓰이지 않는 함수는 Warning `State Tree ({Asset}) property function ({Name}) is not used`이고 컴파일하지 않는다. 그 함수의 입력 binding과, 그 입력만 채우는 함수도 컴파일하지 않는다.
- 빈 항목은 Error `State Tree ({Asset}) has a missing property function`이다. 빈 id와 겹친 id는 다른 노드와 같은 문구다. 쓰이지 않는 함수의 id도 다른 종류의 id와 겹치면 Error다(그 id가 대상인 binding이 함수의 것으로 보여 조용히 빠지지 않게).
- 함수의 입력은 대상이 함수 id인 binding이다. 그 소스가 다시 함수여도 된다.

**컴파일**

- 새 단계는 consideration 뒤다. 대상을 노드 번호 순, 그 뒤 상태 매개변수를 상태 번호 순으로 돌며, 그 대상의 binding을 에셋 순으로 본다. 함수의 입력에 달린 함수를 먼저 만들고 자신을 만든다. 그래서 대상 하나의 함수들은 노드 표에서 이어지고, 쓰는 함수보다 쓰이는 함수가 앞이다(UE와 같다).
- UE는 함수를 노드 묶음마다 그 뒤에 넣는다. Rocks는 모두 마지막에 넣는다. 번호는 밖에서 뜻을 갖지 않고, 다른 노드 목록의 번호 규칙(3.7절)을 건드리지 않는다.
- 대상 하나의 함수는 64개까지다(SRD78). 넘으면 Error `State Tree ({Asset}) property function ({Name}) exceeds the limit of {Limit} functions for one binding target`을 대상마다 한 번 알린다. 자기 결과로 되돌아오는 함수는 저마다 Error `State Tree ({Asset}) property function ({Name}) uses its own result`다.
- 볼 수 있는 소스: 함수의 입력은 **뿌리 주인**(함수를 거슬러 올라간 처음 대상)이 보는 것과 같은 것을 본다. 함수 자신은 직접 주인에게만 보인다. SRD76 Warning도 뿌리 주인으로 판단한다.
- 함수의 결과는 복사하는 입력에만 묶는다. 출력 멤버와 property ref에 묶으면 Error `State Tree ({Asset}) {Owner}: property function ({Function}) can only be bound to a copied input`이다(UE는 조용히 부르거나 버린다). delegate listener·task 완료·전환은 원래의 delegate Error다.
- 함수 instance의 출력 binding은 condition처럼 Error다(`output binding on {Kind} is not supported`).
- 함수의 dispatcher는 소스가 되지 않는다(condition과 같은 규칙).
- 스키마의 노드 형식 제한은 다른 노드와 같이 적용한다.

**실행**

1. 입력 복사 묶음에 함수가 있으면 함수 범위 버퍼에 그 묶음의 함수 instance를 기본값으로 만든다. 만들지 못하면 평가 범위 instance와 같이 tree를 Failed로 끝낸다(SRD26).
2. 함수를 번호 순으로: 자기 입력을 복사하고 `Execute`를 부른다. "지금 상태"는 뿌리 주인의 상태다.
3. 묶음의 복사를 한다. 함수가 소스인 복사는 그 instance에서 읽는다.
4. instance를 역순으로 소멸한다.

- 함수의 입력 소스를 읽지 못하면 그 함수를 부르지 않는다. 그 함수를 소스로 하는 복사와, 그 결과를 입력으로 쓰는 함수도 건너뛴다(SRD77). 나머지 복사는 계속한다. 주인이 condition이면 거짓, consideration이면 0, task면 앞 값이 남는다(7.9절과 같은 결과).
- 콜백의 규칙은 condition과 같다. 판정 중에 전환을 요청하면 SRD37 Error다. 문구는 `… can't request a transition while conditions, considerations or property functions are evaluated`로 넓힌다.
- 함수 범위 버퍼는 평가 범위 버퍼와 따로다(condition을 평가하는 동안 그 입력의 함수를 부른다). 함수의 `Execute`가 delegate를 알리고 그 콜백이 함수가 달린 입력을 다시 복사하면 버퍼가 이미 쓰이는 중이다. 이때만 그 묶음 크기의 블록을 따로 할당한다(SRD79).
- 약한 문맥의 `Run` 안에서도 실행 문맥을 빌리므로 함수가 돈다. UE의 비동기 문맥은 함수를 부를 문맥이 없어 복사 전체가 실패한다.
- 함수에서 만든 약한 문맥은 condition의 것과 같다: 상태가 살아 있으면 유효하지만 함수 instance는 이미 없다(`InstanceDataOf`가 nullptr).

**시험**: `StateTreeFunctionCompile_*`(순서·범위, 중첩, 볼 수 있는 소스, 오류마다), `StateTreeFunction_*`(대상 종류마다 값, 중첩 순서, 호출 횟수, 기본값으로 시작, 소스 없음 전파, 할당 실패, 요청 거부, 콜백 안 다시 복사, 약한 문맥, delegate로 겹친 범위, event 소스, Tick 복사, instance 누수), 저장 왕복.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD77 | 함수의 입력을 읽지 못하면 함수를 부르지 않고 그 결과에 기대는 복사를 건너뛴다 | UE는 복사 실패를 버리고 기본값으로 `Execute`를 부른다. 그러면 condition이 읽을 수 없는 값 대신 엉뚱한 값으로 통과할 수 있다. 직접 묶었을 때와 같은 결과를 낸다 |
| SRD78 | 대상 하나의 함수는 64개까지다 | 건너뛴 함수를 64 bit 하나로 적고, 컴파일의 재귀 깊이도 막는다 |
| SRD79 | 함수 범위 버퍼를 미리 하나 두고, 겹칠 때만 할당한다 | UE는 `alloca`를 쓴다. 크기가 데이터로 정해지는 stack 할당을 두지 않고, 흔한 경로는 할당이 없다 |
| SRD80 | 함수를 binding 안이 아니라 에셋의 목록에 두고 id로 가리킨다 | 하위 객체 참조를 담은 struct는 배열 원소가 될 수 없다(리플렉션 규칙). UE의 "함수가 있는데 binding의 소스가 아님" 같은 어긋난 자료도 생기지 않는다. 대신 쓰이지 않는 함수가 생길 수 있어 Warning으로 알린다 |

### 10.8 SR4b2 — 실행 runtime data

노드가 상태에 드나들어도 남는 실행별 값이다. 예: "이 실행에서 이 task가 몇 번 돌았는가", 마지막으로 쓴 시각. instance data는 상태를 나가면 없어지지만 이 값은 Start에서 Stop까지 산다.

| UE 5.8 | Rocks |
|---|---|
| `GetExecutionRuntimeDataType`·편집 노드의 `ExecutionRuntimeData` | `StateTreeNode::ExecutionRuntimeDefaults()`(`InstanceDefaults()`와 같은 모양 — SRD17) |
| `ExecutionRuntimeTemplateIndex` | `StateTreeRuntimeNode::ExecutionRuntimeIndex()` |
| `UStateTree::DefaultExecutionRuntimeData` | `StateTreeTemplate::ExecutionRuntimeTemplates()` |
| `FStateTreeInstanceStorage::ExecutionRuntimeData` | `StateTreeInstanceData::runtimes_`(template마다 하나 — 10.10절) |
| `Context.GetExecutionRuntimeData<T>` | `StateTreeExecutionContext::ExecutionRuntimeDataAs<T>(node)`·`ExecutionRuntimeDataOf(node)`, 콜백 밖은 `StateTreeInstanceData::GetMutableExecutionRuntime(index)` |

- 모든 노드 종류가 가질 수 있다(condition·consideration·함수도 — 평가 범위 instance와 달리 평가 사이에 남는다).
- 번호는 노드 번호 순으로 이어진다. 기본값은 형식 lease와 값의 사본으로 template이 가진다.
- Start가 frame을 만들 때 전역 instance보다 먼저 기본값에서 만든다(할당 실패는 Start 실패). 소멸은 전역 instance 뒤라 전역 노드의 `TreeStop`에서도 읽힌다. frame이 아니라 실행의 것이므로 tree가 스스로 끝나도 남아 가진 쪽이 읽을 수 있고, 다음 Start나 Stop이 없앤다(UE의 storage와 같다).
- binding의 소스나 대상이 아니다(UE도 같다). 그래서 property ref나 delegate 멤버(안쪽 struct·컨테이너의 값 포함)는 이어질 수 없고, 있으면 Error `State Tree ({Asset}) node ({Node}) execution runtime data type {Type} can't have a property reference or a delegate`다. 형식은 struct만 받고 강한 참조는 받지 않는다(SRD17).
- instance data가 없는 노드도 가질 수 있다(UE는 instance가 있는 노드에서만 읽는다).
- 형식이 다르거나 없는 노드의 읽기, 지금 콜백 중이 아닌 노드의 읽기는 instance data 읽기와 같은 규칙으로 실패한다(`As`는 Fatal, 없는 노드의 `Of`는 nullptr).
- 약한 문맥은 유효할 때(그 노드의 상태가 활성일 때 — UE와 같다) 읽는다. 평가 노드에서 만든 약한 문맥은 instance를 읽지 못하지만 이 값은 읽는다.
- 컴파일 오류는 instance data와 같은 문구이고 이름 자리(`{Data}`)만 `execution runtime data`다.
- 연결 에셋(SR4d)의 frame은 template마다 한 벌을 가진다. 같은 template을 다시 연결하면 같은 값을 쓴다(UE).

**시험**: `StateTreeRuntimeData_*`(상태를 다시 들어가도 남음, Stop 뒤 새 Start는 기본값, 노드 종류마다, 없는 노드의 읽기, 스스로 끝난 뒤와 다시 시작, 같은 template의 실행 둘, 약한 문맥, 할당 실패, 누수, 쓸 수 없는 형식), 저장 왕복.

### 10.9 SR4c — 여러 frame, Subtree·Linked 상태

Subtree는 다른 상태가 함수처럼 부르는 상태 묶음이고, Linked는 그것을 부르는 상태다. 부르는 쪽은 매개변수를 넘기고, 묶음이 Succeeded나 Failed로 끝나면 그 결과로 완료된다.

예: "문 열기"를 순찰과 추격이 함께 쓴다.

```cpp
openDoor->type = StateTreeStateType::Subtree;    // 매개변수: Door(기본값 비어 있음), Speed(1)
patrolOpen->type = StateTreeStateType::Linked;
patrolOpen->linkedSubtree = openDoor->id;
patrolOpen->parameters = /* Door, Speed의 사본 */;
patrolOpen->parameterOverrides = {speedId};      // Speed만 바꾼다. Door는 binding이 채운다
```

나눔: SR4c1은 컴파일과 실행(여러 frame), SR4c2a는 매개변수(override·`SubtreeParameterData`), SR4c2b는 부모 frame으로 이어지는 property ref다.

| UE 5.8 | Rocks |
|---|---|
| `UStateTreeState::LinkedSubtree` | `StateTreeState::linkedSubtree`(대상 상태 id) |
| `FCompactStateTreeState::LinkedState` | `StateTreeCompactState::linkedState` |
| `FStateTreeStateParameters::PropertyOverrides` | `StateTreeState::parameterOverrides`(바꾼 매개변수의 id 배열) |
| `FStateTreeExecutionState::ActiveFrames` | `StateTreeInstanceData::frames_`(예약한 배열) + 경로의 frame 경계 |
| `FStateTreeExecutionFrame::ActiveStates`(frame마다) | `StateTreeExecutionState::activeStates`(모든 frame을 이은 경로 하나) |
| `EStateTreeDataSourceType::SubtreeParameterData` | `StateTreeDataSourceType::SubtreeParameterData` |
| `SelectStateInternal_Linked` | `StateTreeExecutionCore::SelectLinked` |
| `TriggerTransitions({ .CompletedSubtreeParentFrameIndex })` | `TriggerTransitions` 안의 반복 |

**활성 경로**

- 연결 상태는 늘 자기 frame의 잎이고 그 아래에 다음 frame이 온다. 그래서 모든 frame의 활성 상태는 경로 하나로 이어진다. Rocks는 상태와 event를 이 경로 하나에 두고, frame은 경로의 어디서 시작하는지만 적는다(SRD81). UE의 frame별 배열을 이은 것과 순서가 같다.
- 상태 실행 id는 frame을 통틀어 하나뿐이다. 재귀는 막으므로(아래) 상태 handle도 경로에 한 번만 나온다. 그래서 지연 전환·delegate·약한 문맥·전환 요청은 지금처럼 id로 찾는다.
- frame마다 따로인 것: 뿌리, 활성 자리의 시작 번호, 완료 bit, 들어간 마지막 노드 번호. 활성 자리는 경로 순으로 이어지고, 컴파일이 준 자리 번호는 frame의 시작에서 센다.
- 상한: frame 하나의 깊이는 8(그대로), 경로 전체는 32, frame은 8이다(SRD82). 넘는 선택은 Error 뒤 실패다. `frames_`는 Start가 template이 쓸 수 있는 수만큼(연결 상태가 없으면 1) 예약하므로 실행 중 할당이 없다.

**컴파일**

- 첫 차례는 맨 위 상태와 그 자손이다(지금과 같다). 둘째 차례는 위계 전체를 stack으로 돌며 Subtree를 만나면 부모 없는 상태로 번호를 주고 frame을 연다. 일반 상태 아래의 Subtree도, Subtree 아래의 Subtree도 같다. 편집 부모는 그대로 적어 binding의 볼 수 있는 범위와 "다른 subtree" 판정에 쓴다.
- 연결 상태의 선택 방식은 `TryEnterState`로 고정하고 스키마에 묻지 않는다. 자식이 있으면 Warning `State Tree ({Asset}) state ({State}) is linked and can't have child states, they are ignored`이고 자식은 번호를 받지 않는다. 그 자식 아래의 Subtree는 둘째 차례가 찾는다.
- 연결 대상 오류: 빈 id나 없는 상태는 Error `State Tree ({Asset}) state ({State}): Failed to resolve linked subtree '{Target}'`, Subtree가 아니면 Error `State Tree ({Asset}) state ({State}) is linked to '{Target}', which is not a subtree`, 자기나 편집 조상이면 Error `State Tree ({Asset}) state ({State}) is linked to its parent subtree '{Target}', which would create an infinite loop`이다. 순환은 Subtree인지보다 먼저 본다(UE). 연결 상태의 무시된 자식 아래에 있는 Subtree의 편집 부모는 그 연결 상태로 본다. 그래서 그 안에서 바깥 Subtree를 불러도 순환으로 알린다.
- 전환의 대상이 Subtree면 Warning `State Tree ({Asset}) {Where}: Transitioning directly to a Subtree State '{Target}' is not recommended, as it may have unexpected results. Subtree States should be used with Linked States instead.`다. 막지는 않는다. `NextState` 계열도 Subtree 형제를 건너뛰지 않으므로 같은 Warning을 낸다(UE `GetNextSelectableSiblingState`).
- 깊이는 frame 뿌리에서 센다.

**선택**

1. 대상의 뿌리를 뿌리로 하는 frame을 소스의 frame에서 위로 찾는다. 찾으면 그 앞 frame들의 상태를 그대로 선택에 넣고 그 frame부터 걷는다. 찾지 못하면 첫 frame의 뿌리를 바꾼다(SRD22). 더 깊은 frame은 찾지 않는다.
2. 연결 상태가 enter condition을 지나면 자식 대신 연결 대상을 걷는다. 연결 상태가 유지되면(실행 id가 같으면) 아래 frame의 상태도 유지할 수 있고, 새로 들어가면 모두 새로 고른다.
3. 연결 대상이 이미 선택한 frame의 뿌리면 Error `State Tree ({Asset}) state '{State}' can't recursively enter subtree '{Target}'` 뒤 그 연결 상태는 실패다. frame 수를 넘어도 Error `State Tree ({Asset}) state '{State}' can't enter subtree '{Target}': more than {Limit} subtrees would be active` 뒤 실패다. 부모는 다음 자식을 시도한다.

- 새로 여는 frame의 상태는 옛 frame의 instance를 읽지 않는다. 같은 Subtree가 활성이어도 연결 상태를 새로 들어가면 그 안의 condition은 소스가 없는 것으로 본다(UE와 같다). 고르기 전에 점수를 매기는 자식의 매개변수·필요 event도 같다. 유지되는 frame에서는 활성 값을 읽는다.
- `NextSelectableSibling` fallback은 1에서 frame을 찾았으면 쓴다(SRD83).

**들어가기·나가기·Tick**

- 순서는 경로 순(들어가기·Tick)과 그 역순(나가기·상태 완료)이다. frame의 첫 상태에 들어갈 때 frame을 열고, 그 상태에서 나온 뒤 frame을 없앤다. 전역 노드는 첫 frame에만 있다(SR4d 전까지).
- 연결 상태는 들어갈 때(유지 포함) 매개변수 묶음을 다시 복사한다. 앞 상태의 task가 바꾼 값을 아래 frame이 보게 하기 위해서다. 나가기 처음의 전체 복사에도 든다.
- task가 하나도 없는 활성 경로는 경로의 마지막 상태가 끝난다. Tick에서 한 상태가 실패하면 그 뒤 상태의 매개변수 복사도 하지 않는다. UE는 다음 frame의 것은 복사하지만, 그 값을 읽는 노드는 그 Tick에 불리지 않는다.
- `StateCompleted`와 `ActiveStates()`는 이은 경로 전체를 준다. UE는 그 노드의 frame 것만 준다.

**전환**

- 판정 순서는 경로의 잎에서 뿌리로, 끝에 전역 task다. 완료 전환은 뿌리에서 처음 만난 완료된 상태에서 시작해 위로 올라가며, 부모 frame도 이어서 본다.
- 대상이 Succeeded·Failed·Stopped인 전환이 둘째 frame부터 나오면 tree를 끝내지 않는다. 그 frame을 부른 연결 상태를 그 결과로 끝내고, 부모 frame까지만 놓고 판정을 다시 한다. 이때 연결 상태의 완료 전환이 돈다. 이 반복 동안 event와 알림은 비우지 않는다. 뿌리 선택이 실패해 tree를 끝낼 때는 하지 않는다.
- 다시 판정할 때 부모 frame의 전환 task와 전역 task는 한 번 더 불린다(UE와 같다). 판정 밖에서 넣은 요청(5.4절)은 첫 판정에서만 꺼낸다.
- 상태가 완료됐는지는 지금 활성인 실행 id로만 본다. 선택 안에서 새로 만든 id는 완료되지 않은 것으로 본다. UE는 같은 자리의 옛 상태 bit를 읽는다.

**매개변수(SR4c2a)**

- Subtree의 매개변수는 부르는 쪽이 채우므로 binding의 대상이 될 수 없다. Error `State Tree ({Asset}) {Owner}: subtree parameters can't be bound, the linked state provides them`이다.
- 연결 상태의 매개변수는 컴파일이 Subtree의 서술과 기본값에서 만들고, `parameterOverrides`에 든 id의 값만 `parameters`에서 가져온다. 편집기가 `parameters`의 서술을 늦게 고쳐도 결과의 배치는 늘 Subtree와 같다. override의 id가 Subtree에 없거나 값을 옮길 수 없으면 Warning `State Tree ({Asset}) state ({State}) parameter override {Id} does not match {Kind} '{Target}'. The default value is used`다(SRD84). `{Kind}`는 `subtree`이고 LinkedAsset 상태에서는 `linked asset`이다.
- 연결 상태의 매개변수에는 binding을 걸 수 있다(`parametersId`가 대상). binding은 override보다 나중이므로 override한 값도 덮는다.
- Subtree의 매개변수 handle은 종류가 `SubtreeParameterData`이고, Subtree 안의 노드는 이것을 소스로 읽는다. frame이 연결 상태 아래면 그 연결 상태의 묶음(고르는 중이면 선택의 것 먼저)이고, 아니면(태그로 시작했거나 전환이 바로 골랐다) Subtree 자신의 기본값 자리다. 연결 상태 아래의 Subtree는 자기 값을 만들지 않고 자리만 비워 둔다(자리 번호는 부르는 방법과 상관없이 같다). 그래서 Subtree 안에서 property ref로 쓴 값은 연결 상태의 묶음에 남는다.
- 연결 상태의 `parameters`에 있지만 `parameterOverrides`에 없는 값은 쓰지 않는다. 다른 종류의 상태에 있는 `parameterOverrides`도 쓰지 않는다. 연결 상태의 `parametersId`는 `parameters`가 비어 있지 않거나 id를 준 때만 id 검사에 든다(8.3절과 같은 규칙).
- 실행 복사는 세 번이다. 고를 때는 다른 상태와 같고(8.6절), 들어갈 때 `StateChangeCondition` 콜백과 task보다 먼저, 나가기 처음에 그 상태의 task 입력보다 먼저 한다. 뒤의 둘은 연결 상태만 한다. `copyParameterBindingsOnTick`은 그대로 쓴다.

**매개변수에 든 property ref(SR4c2b)**

- 연결 상태의 매개변수에 든 property ref는 부르는 쪽의 값을 가리킨다. Subtree 안의 노드 ref가 그 ref에 묶이면 부르는 frame에서 푼다.
- `StateTreePropertyRef`의 기대 형식은 C++ 선언이 주고 저장하지 않으므로 묶음의 서술로는 쓸 수 없다. 묶음에는 형식을 저장하는 다른 struct(UE `FStateTreeBlueprintPropertyRef`에 해당)를 둔다. 이름은 `StateTreeParameterRef`이고 세부는 8.7절에 있다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD81 | 모든 frame의 활성 상태를 경로 하나에 이어 두고 frame은 시작 번호만 가진다 | 연결 상태는 늘 잎이라 잃는 것이 없다. 선택·나가기·전환이 frame 하나일 때와 같은 loop로 돈다 |
| SRD82 | 활성 경로는 32개, frame은 8개까지다 | UE는 frame 수를 막지 않고 배열을 늘린다. 실행 중 할당을 없애고 agent 하나의 크기를 묶는다. 넘으면 Error로 알린다 |
| SRD83 | fallback은 대상의 frame을 찾았으면 늘 쓴다 | UE는 찾은 frame이 첫 frame이고 소스가 더 깊으면 fallback을 건너뛴다. `TargetFrameID`를 한 frame 늦게 정하는 구현의 결과이고, 주석이 말하는 뜻(새 frame을 고를 때만 뺀다)과 다르다 |
| SRD84 | 맞지 않는 override는 Warning 뒤 기본값이다 | UE는 편집기가 조용히 지운다. Subtree의 매개변수를 고친 뒤 부르는 쪽을 열지 않아도 컴파일은 되고, 빠진 값은 보인다 |
| SRD85 | 매개변수에 든 ref는 별도 struct이고, 그것을 소스로 하는 참조는 늘 간접이다 | 노드 ref의 기대 형식은 C++ 선언의 정적 표라 에셋에 남지 않는다. 간접으로 통일하면 노드를 매개변수보다 먼저 푸는 순서와 상관없고 frame마다 다른 규칙이 없다. 값 하나를 더 읽을 뿐이다 |

**시험**

- 컴파일(`StateTreeLinkedCompile_*`): 번호 순서(둘째 차례의 stack 순), 일반 상태 아래와 Subtree 아래의 Subtree, frame 표, 자식 있는 연결 상태, 연결 오류 셋, Subtree로 가는 전환(`NextState` 포함), 볼 수 있는 소스, 스키마 제한. 저장 왕복은 `StateTreeAsset_PackageRoundTrip`.
- 실행(`StateTreeLinked_*`): 들어가기·나가기 순서와 변화 종류, 연결 상태 유지와 새로 들어가기, 같은 Subtree를 두 상태가 차례로 부름, 세 frame, 재귀, frame·경로 상한, 부모 frame으로 가는 전환과 fallback, 완료 전파(성공·실패·중첩·부모에 완료 전환 없음), 전환 우선순위, 지연·delegate·event·약한 문맥, 태그로 Subtree에서 시작, 새 frame의 condition이 옛 값을 읽지 않음, 할당 실패, 누수.
- 매개변수(`StateTreeLinkedParameter_*`): 기본값·override·binding·property function, Tick 복사, 고르는 중의 값(condition과 자식의 점수), 상태 변경 condition이 읽는 값, Subtree 안 노드의 출력, 연결 없이 시작, 맞지 않는 override, 복사와 그 밖의 할당 실패, property ref 연쇄.

### 10.10 SR4d — LinkedAsset 상태

LinkedAsset 상태는 다른 StateTree 에셋을 통째로 부른다. Linked와 달리 부른 에셋의 evaluator와 전역 task도 함께 돌고, 이 상태의 매개변수가 부른 에셋의 전역 매개변수가 된다.

예: 여러 캐릭터가 "전투" 에셋 하나를 함께 쓴다.

```cpp
combat->type = StateTreeStateType::LinkedAsset;
combat->linkedAsset = combatTree;                // 전역 매개변수: Aggression(0.5)
combat->parameters = /* combatTree의 전역 매개변수 사본 */;
combat->parameterOverrides = {aggressionId};     // 이 캐릭터만 Aggression을 바꾼다

// 실행하는 쪽: 쓸 수 있는 에셋의 template을 미리 넣는다.
data.Initialize(rootTemplate);
data.AddLinkedTemplate(combatTemplate);
```

나눔:

| 단계 | 내용 |
|---|---|
| SR4d1a | 실행기가 template 하나를 전제하지 않게 고친다(실행 tree). 동작은 그대로다 |
| SR4d1b | LinkedAsset 상태의 컴파일·선택·실행 |
| SR4d2 | 상태 태그로 에셋을 바꾸는 override(`StateTreeReference`·`StateTreeReferenceOverrides`), 전역 매개변수에 든 property ref(10.11절) |

| UE 5.8 | Rocks |
|---|---|
| `UStateTreeState::LinkedAsset` | `StateTreeState::linkedAsset`(Hard 참조) |
| `FCompactStateTreeState::LinkedAsset` | `StateTreeCompactState::linkedAssetIndex` → `StateTreeTemplate::LinkedAssets()`(에셋 handle) |
| `FStateTreeExecutionFrame`의 `bIsGlobalFrame`·전역 자리·`ExternalDataBaseIndex` | `StateTreeInstanceTree`(실행 tree) |
| `SelectStateInternal_LinkedAsset` | `StateTreeExecutionCore::SelectLinkedAsset` |
| `StartTemporaryEvaluatorsAndGlobalTasks`·`StopTemporary…` | `OpenTree`·`CloseTree` |
| `FCollectedExternalDataCache` | 문맥의 외부 data 묶음 표(template마다 한 칸) |

**실행 tree(SR4d1a)**

- 실행 tree는 지금 도는 에셋 하나의 몫이다: template, 전역 자리, 전역 task의 완료 bit, 전역 노드를 어디까지 시작했는지, 전역 매개변수를 넘긴 연결 상태의 실행 id. 첫 tree는 Start가 만들고, LinkedAsset 상태를 고를 때마다 하나씩 는다.
- frame은 자기 tree의 번호(실행 안에서 겹치지 않는 id)를 가진다. Linked 상태가 연 frame은 부모 frame과 같은 tree다. handle(상태·노드·자리·복사 묶음 번호)은 tree 안에서만 뜻이 있으므로, 실행기는 "지금 tree"를 정하고 읽는다. 경로를 도는 loop는 상태마다 그 frame의 tree로 바꾼다(SRD86).
- 같은 에셋의 tree가 둘일 수 있다. 연결 상태를 새로 들어가면 고르는 동안 옛 tree와 새 tree가 함께 있다. 그래서 template이 아니라 tree id로 구별한다.
- tree id가 새로 붙는 곳: 약한 문맥, delegate listener와 알림(dispatcher 번호는 tree 안의 번호다), 판정 밖 전환 요청. 상태 실행 id를 가진 것은 그 상태의 frame에서 tree를 찾는다. 아직 활성 상태가 없는 tree의 전역 노드가 낸 요청은 소스를 비워 두고, 소비할 때 그 tree의 첫 상태를 소스로 쓴다. 그때 tree가 없으면 버린다. Start가 첫 상태를 고르는 동안의 요청은 5.4절 3대로 Warning 뒤 버린다(UE와 같다).
- 실행 runtime data(10.8절)는 template마다 한 벌이고 tree가 없어져도 남는다. 같은 에셋을 다시 부르면 이어 쓴다.
- 밖에서 읽는 `StateTreeInstanceData::GetMutable(handle)`과 `GetMutableExecutionRuntime(index)`는 첫 tree를 읽는다. 부른 에셋의 것은 template을 함께 주는 overload로 읽는다. 그 template의 활성 tree가 없으면 nullptr이다(실행 runtime data는 있으면 준다). 활성 상태의 번호를 읽을 template은 `TemplateOf(frame.tree)`로 찾는다.

**template 찾기**

- template끼리는 서로 쥐지 않는다(1.3절). `LinkedAssets()`는 그 에셋이 부를 수 있는 에셋의 handle 목록이다. 쓰는 쪽(SR6 컴포넌트)은 이것을 따라가며 template을 모아 `AddLinkedTemplate`로 넣는다. 같은 에셋을 다시 넣으면 바꾼다. 이미 도는 tree는 옛 template을 계속 쥐고, 다음 선택부터 새것을 쓴다.
- 표는 `Initialize`와 `Reset`이 비운다. Stop은 건드리지 않는다.
- 표에 없는 에셋이면 그 상태를 고르지 못한다. Error `State Tree ({Asset}) state '{State}' can't enter its linked asset: no template was added for it`을 실행 한 번에 에셋마다 한 번 알린다.

**컴파일(SR4d1b)**

- 선택 방식 고정과 무시되는 자식은 Linked와 같다(10.9절).
- 자기 에셋을 부르면 Error `State Tree ({Asset}) state ({State}) is linked to its own asset, which would create an infinite loop`이다. 스키마가 없는 에셋은 Error `State Tree ({Asset}) state ({State}): linked asset '{Target}' has no schema`, 스키마 클래스가 다르면 Error `State Tree ({Asset}) state ({State}): linked asset '{Target}' has schema {TargetSchema}, expected {Schema}`다.
- 에셋이 비어 있으면 그 상태는 늘 선택에 실패한다. override로 채울 수 있으므로 Error가 아니다. 상태 태그까지 비어 있으면 채울 길이 없으므로 Warning `State Tree ({Asset}) state ({State}) has no linked asset and no tag to override it, it can never be entered`다(UE는 조용하다).
- 이 상태의 매개변수는 부른 에셋의 전역 매개변수 서술과 기본값에 `parameterOverrides`를 얹은 것이다(SRD84와 같은 규칙·같은 Warning). 에셋이 비어 있으면 자기 `parameters`를 그대로 쓴다.
- `MaxActiveFrames()`는 LinkedAsset 상태가 하나라도 있으면 상한(8)이다. 부른 에셋이 무엇을 더 부르는지 컴파일은 모른다.

**선택**

1. 연결 상태가 enter condition을 지나면 부를 tree를 정한다. 연결 상태가 유지되고 그 아래 frame이 활성이면 그 tree를 그대로 쓴다. 아니면 표에서 template을 찾아 새 tree를 연다.
2. 새 tree를 열기 전에 본다. 하나라도 어긋나면 Error 뒤 이 상태는 실패이고 부모는 다음 자식을 시도한다.
   - 같은 에셋이 이미 고른 경로에 있다: `State Tree ({Asset}) state '{State}' can't recursively enter linked asset '{Target}'`(SRD87)
   - frame 수를 넘는다: 10.9절 문구의 subtree 자리에 에셋 이름
   - 스키마 클래스나 문맥 data 서술이 첫 tree와 다르다: `… linked asset '{Target}' does not have a compatible schema`
   - 전역 매개변수의 배치가 이 상태의 매개변수와 다르다: `… parameters don't match linked asset '{Target}'. Compile the calling asset again`(SRD89)
   - 태그 사전이 필요한데 문맥에 없다
3. 외부 data를 모은다. 실패는 Debug 로그 뒤 이 상태의 실패다(UE VeryVerbose). 선택 data가 없는 것은 tree의 오류가 아니다.
4. 전역 자리를 만들고 evaluator와 전역 task를 바로 시작한다(변화 종류 Changed). 부른 에셋의 condition이 고르는 동안 evaluator의 값을 읽기 때문이다. 이때와 외부 data를 모으는 동안 낸 전환 요청은 다음 판정으로 미룬다. 결과가 Running이 아니면 바로 멈추고 이 상태는 실패다.
5. 부른 에셋의 뿌리 상태를 걷는다. 실패하면 4에서 시작한 것을 Stopped로 멈추고 tree를 없앤다.

- 고르다 만 tree는 남기지 않는다. 실패한 걷기는 자기가 연 tree를 역순으로 닫는다. 다른 전환이 앞선 선택을 밀어내면 앞선 선택만 쓰던 tree를 닫는다. TryFollowTransitions로 버린 tree는 그 선택이 끝날 때 닫는다.
- 대상의 frame 찾기(10.9절 선택 1)는 전환이 속한 tree의 frame 안에서만 한다. 따라가던 전환이 다른 에셋까지 들어간 뒤 같은 상태의 다른 전환을 보면 소스가 더 깊은 tree에 있으므로, 전환이 속한 tree의 frame까지 먼저 올라간다. 부른 에셋 안의 전환은 그 에셋의 상태만 가리킨다. 뿌리를 찾지 못하면 그 tree의 첫 frame의 뿌리를 바꾸고 tree는 그대로 둔다(SRD22를 tree마다로 넓힌 것 — SRD90).

**들어가기·나가기**

- 들어갈 때는 4에서 시작한 전역을 다시 시작하지 않는다. tree를 활성으로 옮기기만 한다.
- frame의 마지막 상태가 나간 뒤, 그 frame이 새 선택에 없으면 tree의 전역을 Changed로 멈추고 tree를 없앤다. frame의 뿌리 상태까지 Sustained로 나갔으면 전역도 Sustained로 멈추고, 들어가기가 Sustained로 다시 시작한다. 그 앞에서 들어가기가 실패하면 시작하지 않은 채로 남고, 시작하지 않은 evaluator와 전역 task는 Tick을 받지 않는다(UE는 evaluator의 Tick을 부른다). 첫 tree의 지금 규칙(4.9절 2)과 같다.
- 나가기 처음의 전체 복사는 frame 순서로 그 tree의 전역 노드를 상태보다 먼저 한다.
- Tree의 Stop도 같은 길이다: 상태와 전역이 가장 깊은 frame부터 나간다.

**Tick·완료**

- frame 순서로, tree의 첫 frame이면 그 상태들 앞에 evaluator와 전역 task를 돈다. 전역 task가 끝났으면 그 frame의 상태와 더 깊은 frame은 이번 Tick에 돌지 않는다. 앞 상태의 task가 실패해 그 frame이 멈춰도 더 깊은 frame은 매개변수 복사와 부른 tree의 전역까지 하고 상태 task만 돌지 않는다(UE와 같다).
- 첫 tree의 전역 task가 끝나면 전체가 끝난다(지금과 같다). 부른 tree의 전역 task가 끝나면 부른 연결 상태가 그 결과로 끝나고, 그 상태의 완료 전환이 돈다. 옮기는 때는 전환 판정이라 그 Tick의 결과는 Running이고 `StateCompleted`를 부르지 않는다(UE와 같다). 연결 상태의 task가 먼저 끝냈으면 그 결과를 둔다. 갱신 밖에서 끝난 것(약한 문맥의 `FinishTask`)은 다음 갱신의 판정이 옮긴다. 완료 판정은 뿌리 쪽부터 보며 frame마다 전역을 상태보다 먼저 본다.
- 전환 판정 순서는 가장 깊은 frame부터이고, frame마다 상태(잎부터) 뒤에 그 tree의 전역 전환 task다.
- 일정 tick은 도는 모든 tree의 전역 노드가 요구하는 것을 합친다. 재워도 되는지는 첫 tree의 스키마가 정한다.
- event 대기열·난수·상태 실행 id는 모든 tree가 함께 쓴다.

**외부 data**

- 문맥 data는 첫 tree의 것을 함께 쓴다(서술이 같아야 부를 수 있다).
- 외부 data는 문맥 하나가 template마다 한 번 모은다. 문맥의 자리는 128개이고 문맥 data와 모든 template의 외부 data가 나눠 쓴다. 넘으면 그 tree를 열지 못한다(Error `State Tree ({Tree}) can't collect external data: more than {Views} context and external data values or {Trees} trees would share one execution context`, SRD88). 묶음은 문맥 하나에 16개이고, 첫 tree의 template이 늘 하나를 쓴다. 그 밖에는 외부 data가 있는 template만 쓴다. template 하나의 컴파일 상한은 64 그대로다. Tick의 처음에는 도는 모든 tree의 것을 모은다. 실패하면 지금처럼 그 호출이 실패한다.

**전역 매개변수**

- 부른 tree의 전역 매개변수 자리는 연결 상태의 매개변수 묶음이다. 고르는 동안은 임시 값, 들어간 뒤는 활성 자리다. 값은 연결 상태가 정하므로 부른 tree의 노드가 쓰면 그 상태의 묶음에 남는다.
- `SetGlobalParameters`와 `GlobalParameters()`는 첫 tree의 것만 다룬다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD86 | 에셋마다의 실행 몫을 frame에서 떼어 실행 tree로 둔다 | UE는 frame이 전역 자리의 번호를 저마다 베껴 가진다. 한곳에 두면 같은 에셋의 frame 여럿이 어긋나지 않고, 첫 tree와 부른 tree가 같은 코드로 돈다 |
| SRD87 | 고른 경로에 같은 에셋은 한 번만 온다 | UE는 (에셋, 뿌리)로 비교해, 뿌리가 바뀐 에셋을 다시 부를 수 있다. 그 경우는 서로 부르는 순환이고, 번호만으로 상태를 말하는 로그·조회가 모호해진다 |
| SRD88 | 외부 data 자리는 문맥에 128개이고 모든 template이 나눠 쓴다(SRD44를 다시 본 결과) | 문맥은 호출마다 만들므로 할당하지 않는다. 묶음 표까지 약 3 KB의 stack이다. 넘으면 Error로 알린다 |
| SRD89 | 매개변수 배치가 다르면 부르지 않는다 | 부른 에셋만 고치고 부르는 에셋을 다시 컴파일하지 않으면 생긴다. UE는 `check`이고 출시 빌드에서는 잘못된 메모리를 읽는다 |
| SRD90 | 부른 tree 안에서 다른 맨 위 상태로 가도 전역은 계속 돈다 | UE는 새 frame을 만들고 시작 여부만 넘긴다. 결과(전역이 멈추지 않음)는 같고, 전역 instance가 기본값으로 돌아가는 부작용이 없다(SRD22와 같은 까닭) |

**시험**

- SR4d1a: 지금 있는 StateTree 시험이 모두 그대로 통과한다. 새 시험은 두지 않는다.
- 컴파일(`StateTreeLinkedAssetCompile_*`): 오류 셋과 Warning 둘, `LinkedAssets()`의 순서와 겹침, 매개변수 서술·override, 저장 왕복.
- 선택(`StateTreeLinkedAsset_Select*`): 표에 없음(한 번만 알림), 재귀, frame 상한, 스키마·문맥·배치 어긋남, 외부 data 실패, 전역 시작 실패, 뿌리 실패 때 멈춤, 밀려난 선택과 follow로 버린 선택의 정리, 고르는 동안 evaluator 값 읽기, 유지와 새로 들어가기(옛 tree와 새 tree가 함께 있는 동안).
- 실행(`StateTreeLinkedAsset_*`): 콜백 순서(들어가기·Tick·나가기·Stop), 전역 완료 전파, 세 겹, 부른 에셋 안의 Linked, 뿌리 바꾸기, delegate(두 tree의 같은 번호), 지연 전환, 약한 문맥, 전환 task, event 나눔, 일정 tick, 실행 runtime data 이어 쓰기, 전역 매개변수(기본값·override·binding·Tick 복사·쓰기), 할당 실패마다, 누수.

### 10.11 SR4d2 — 연결 에셋 바꾸기와 전역 매개변수의 ref

에셋을 고치지 않고 LinkedAsset 상태가 부를 에셋을 실행 쪽이 바꾼다. 예: 모든 캐릭터가 같은 뿌리 에셋을 쓰고, 궁수만 "전투" 상태가 궁수용 에셋을 부른다.

```cpp
combat->type = StateTreeStateType::LinkedAsset;
combat->tag = combatTag;                         // 이 태그로 바꾼다. linkedAsset은 비워도 된다

// range: archerTree의 전역 매개변수 사본에서 Range를 20으로 바꾼 묶음
StateTreeLinkedOverride item;
item.stateTag = combatTag;
item.asset = archerTree;
item.parameters = &range;
item.parameterOverrides = rangeIds;              // {Range의 id}
data.AddLinkedTemplate(archerTemplate);
data.SetLinkedOverrides(types, {&item, 1});
```

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeReferenceOverrideItem` | `StateTreeLinkedOverride{stateTag, asset, parameters, parameterOverrides}`(실행에 넘기는 값) |
| `FStateTreeReference`·`FStateTreeReferenceOverrides`(저장하는 형식) | 저장하는 쪽과 함께 만든다: task는 SR5, 컴포넌트는 SR6 |
| `FStateTreeExecutionContext::SetLinkedStateTreeOverrides` | `StateTreeInstanceData::SetLinkedOverrides` |
| `GetLinkedStateTreeOverrideForTag` | 두지 않는다(안에서만 찾는다). 밖에서 쓰는 곳이 생기면 연다 |
| `FCompactStateTreeState::bCanOverrideLinkedAssetAtRuntime` | `StateTreeCompactState::canOverrideLinkedAsset` |
| `FStateTreeReference::SyncParameters` | 처음 부를 때 만드는 매개변수(아래) |
| `FStateTreeExecutionExtension::OnLinkedStateTreeOverridesSet` | 두지 않는다. 표를 넣은 쪽이 이미 안다 |

**표**

- `SetLinkedOverrides`는 표 전체를 사본으로 바꾼다. 묶음에서 `parameterOverrides`가 가리킨 값만 남긴다. 실패하면 앞의 표가 남는다. `Initialize`와 `Reset`이 비우고 Stop은 그대로 둔다. 실행 중에 바꾸면 다음에 새로 들어가는 연결 상태부터 쓴다. 유지되는 상태는 부르던 에셋을 계속 쓴다.
- 상태 태그가 항목의 태그와 같거나 그 하위면 맞는다. 목록에서 처음 맞는 항목을 쓴다. 태그가 빈 상태와 태그가 빈 항목은 맞지 않는다. 판정에는 태그 사전이 든다. 표가 비어 있지 않고 상태에 태그가 있는데 사전이 없으면 Error `State Tree ({Asset}) needs a tag dictionary to match linked asset overrides ({Code})` 뒤 이 상태는 실패다.
- 에셋이 빈 항목에 맞으면 그 상태는 선택에 실패한다(UE와 같다 — 상태를 끄는 데 쓸 수 있다).
- 에셋의 template은 `AddLinkedTemplate`로 넣은 것을 쓴다. 스키마·문맥 data·재귀·frame 수의 검사와 문구는 10.10절 선택 2와 같다(SRD91).

**매개변수**

- 바꾼 에셋의 전역 매개변수는 그 template의 기본값에 항목의 `parameterOverrides`를 얹은 것이다. 상태의 `parameters`와 `parameterOverrides`는 쓰지 않는다.
- 규칙은 SRD84와 같다. 부를 에셋에 없거나 형식이 맞지 않는 id는 Warning `State Tree ({Asset}) override for tag '{Tag}': parameter {Id} does not match linked asset '{Target}'. The default value is used`, 묶음에 서술이 없는 id는 Warning `… parameter {Id} is not in the given parameters`, ref를 담은 struct는 Warning `… parameter {Id} holds a property reference and can't be overridden`다. ref 멤버는 조용히 건너뛴다.
- 서술이 없는 id와 ref를 담은 struct는 표를 넣을 때 알린다. 나머지는 그 template으로 처음 부를 때 알린다. 값도 그때 한 번 만들어 표에 두고 부를 때마다 사본을 쓴다. template을 바꿔 넣으면 다시 만든다.
- 필요한 event의 후보마다 다시 고르는 동안 노드가 표를 바꿀 수 있다. 상태의 매개변수는 그대로 두고 바꾼 값은 임시 자리를 하나 더 넣으므로, 실패한 후보를 되돌리면 다음 후보가 원래 값을 본다.

**바꿀 수 없는 상태**

- 상태의 매개변수에 binding이 있으면(대상이든 소스든) 바꿀 수 없다. binding은 원래 에셋의 배치로 컴파일되어 있다(UE `:7142`). 컴파일이 `canOverrideLinkedAsset`을 끈다.
- 표에 맞는 항목이 있는데 바꿀 수 없으면 Warning `State Tree ({Asset}) state '{State}' can't be overridden: its parameters have bindings` 뒤 원래 에셋을 부른다. 표의 항목마다 한 번 알린다(UE는 조용하다 — SRD92).
- 에셋이 비어 있고 태그는 있지만 매개변수에 binding이 있으면 채울 길이 없다. 컴파일이 Warning `State Tree ({Asset}) state ({State}) has no linked asset and can't be overridden because its parameters have bindings, it can never be entered`를 낸다.

**전역 매개변수의 ref**

- 8.7절은 전역 매개변수에 든 `StateTreeParameterRef`를 소스로 쓰지 못하게 했다. 이제 상태 매개변수처럼 간접 참조로 받는다. 연결 상태가 그 매개변수 ref를 묶으면 부른 에셋의 노드가 부르는 쪽의 자리를 읽고 쓴다.
- 참조 번호는 번호를 쓴 template의 것이다. 부른 tree의 전역 매개변수에서 읽은 번호는 부른 상태가 속한 tree의 것이므로, 이어 갈 때 tree를 그쪽으로 바꾼다. 순환 상한은 도는 모든 tree의 참조 표 줄 수의 합이다.
- 첫 tree의 전역 매개변수에는 채울 부모가 없다. 거기 든 ref는 늘 `NotReady`다. 바꾼 에셋의 매개변수도 같다(묶는 상태는 바꿀 수 없다).
- 전역 노드는 고르는 동안 시작하고, 선택이 밀려나면 그 자리에서 멈춘다. 멈추는 동안의 ref는 밀려난 선택의 임시 자리에 닿는다(UE `CurrentlyProcessedTemporaryStorage`). 같은 상태가 활성으로 유지되고 있어도 그 값은 바뀌지 않는다. TryFollowTransitions가 이어 가며 버린 tree는 예외로, 버린 선택이 남지 않아 활성 자리를 본다.
- ref를 담은 struct(노드의 `StateTreePropertyRef`를 담은 것도)를 전역 매개변수에서 통째로 복사하면 번호가 다른 template의 것으로 읽힌다. 그런 binding은 Error `State Tree ({Asset}) {Owner}: global parameter {Source} holds a property reference and can't be copied`다(SRD93).

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD91 | 표를 넣을 때는 에셋을 검사하지 않고 부를 때 검사한다 | UE는 넣을 때 검사하고 하나라도 어긋나면 표를 비운다. Rocks는 template을 따로 넣으므로 순서를 강제하게 되고, 부를 때의 검사가 같은 것을 다시 본다. 오류는 그 상태의 실패로 드러난다 |
| SRD92 | 바꿀 수 없는 상태에 맞는 항목이 있으면 Warning을 낸다 | 조용히 원래 에셋이 돌면 까닭을 찾기 어렵다 |
| SRD93 | 전역 매개변수의 ref를 담은 struct는 통째로 복사하지 못한다 | ref 값에 tree를 더하면 저장하지 않는 칸이 늘고 모든 복사가 고쳐야 한다. 멤버를 하나씩 묶으면 된다 |

**시험**

- 바꾸기(`StateTreeLinkedOverride_*`): 빈 에셋을 채움, 있는 에셋을 바꿈, 하위 태그와 목록 순서, 사전 없음, 빈 항목, template 없음, 스키마 어긋남, 재귀, 매개변수(기본값·override·맞지 않는 id·부를 에셋에 없는 id·ref를 담은 struct), template을 바꿔 넣은 뒤, 유지 중 표 바꾸기, event 후보 사이에 표 비우기, 상태가 준 매개변수를 쓰지 않음, binding이 있는 상태, 할당 실패마다.
- ref(`StateTreeLinkedAssetReference_*`): 부른 에셋의 노드가 부르는 쪽 노드 출력·상태 매개변수를 읽고 씀, 세 겹의 연쇄, 부른 에셋 안의 Linked까지 넘김, 전역 task가 고르는 동안 읽음(부모가 활성일 때와 아닐 때), 밀려난 선택의 tree가 멈출 때, 첫 tree와 바꾼 에셋에서 `NotReady`, struct 안의 ref, struct 복사 Error.

### 10.12 SR4e — 스키마의 선택 규칙

완료된 상태를 다시 고를 때 새로 들어갈지, 이어 쓸지를 스키마가 정한다. 지금까지는 UE의 기본값으로 고정했다(SRD23). 예: 이미 활성인 상태로 가는 전환이 늘 처음부터 다시 시작하는 AI.

```cpp
StateTreeStateSelectionRules StateSelectionRules() const noexcept override {
    return StateTreeStateSelectionRules::Default |
           StateTreeStateSelectionRules::ReselectedStateCreatesNewStates;
}
```

| UE 5.8 | Rocks |
|---|---|
| `EStateTreeStateSelectionRules` | `StateTreeStateSelectionRules`(이름과 bit 값이 같다) |
| `UStateTreeSchema::GetStateSelectionRules` | `StateTreeSchema::StateSelectionRules`(기본 `Default`) |
| `UStateTree::StateSelectionRules` | `StateTreeTemplate::StateSelectionRules`(컴파일이 한 번 읽는다) |
| `FCompactStateTransition::GetStateSelectionRulesForTransition` | `StateTreeRulesForTransition` |
| CVar `StateTree.SelectState.*` 둘 | 두지 않는다. 기본값이 `Default`이고 바꾸려면 스키마가 정한다 |

**규칙마다**

| 규칙 | 있으면 | 없으면 |
|---|---|---|
| `CompletedTransitionStatesCreateNewStates` | 전환의 소스나 대상(과 그 자손)이 완료됐으면 새 상태로 다시 들어간다 | 그대로 이어 쓴다(Sustained). 이어 쓰는 상태에서 나갈 때 그 완료를 지운다. 대상 위의 상태는 완료된 채 남는다 |
| `CompletedStateBeforeTransitionSourceFailsTransition` | 소스보다 위의 완료된 상태가 선택에 그대로 남으면 전환이 실패한다. 위 규칙과 함께일 때만 뜻이 있다 | 전환이 성공한다. 남은 완료는 다음 Tick에 판정한다 |
| `ReselectedStateCreatesNewStates` | 이미 활성인 대상도 새 상태다 | 대상은 이어 쓴다 |

**누구의 규칙인가**

- 전환은 그 전환을 가진 에셋의 규칙으로 고른다. Start는 시작하는 에셋의 것이다. 전환의 `ForceChanged`는 재선택 규칙을 더하고 `ForceSustained`는 뺀다(SRD94).
- 다른 에셋을 부르는 상태(LinkedAsset) 아래로 내려가면 그 에셋의 규칙으로 바꾼다. 전환의 변화 규칙은 거기까지 미치지 않는다(UE `SelectStateInternal_LinkedAsset`). 같은 에셋의 Subtree(Linked)는 전환의 규칙을 그대로 쓴다.
- 따라가는 전환(TryFollowTransitions)은 완료를 실행 id로 본다. 방금 새로 고른 상태는 완료되지 않은 것이다(UE는 상태 handle로 보아 옛 완료를 읽는다).
- 연결 상태가 유지되는데 부른 에셋의 전역 task가 이미 끝났고, 부른 에셋의 규칙에 `CompletedTransitionStatesCreateNewStates`가 있으면 같은 에셋을 새 실행 tree로 다시 연다. 매개변수는 연결 상태의 것을 그대로 쓰고 바꾸기 표(10.11절)는 다시 보지 않는다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD94 | `ForceSustained`는 스키마의 재선택 규칙도 끈다 | UE는 따라가는 전환에서는 끄지만 보통 전환에서는 `RequestTransitionInternal`이 에셋의 규칙을 다시 더해 듣지 않는다. 같은 설정이 길마다 다르면 안 된다 |
| SRD95 | `CompletedTransitionStatesCreateNewStates`만 켜는 것도 받는다. 소스 위의 완료는 전환을 막지 않는다 | UE는 이 조합에서 `check`로 멈춘다. 규칙 이름대로의 뜻이 분명하다 |
| SRD100 | 실행 tree를 이어 쓸 때 `CompletedTransitionStatesCreateNewStates`가 없으면 전역의 완료도 지운다 | UE는 상태의 완료만 지운다. 전역의 완료가 남으면 부른 상태가 곧바로 다시 끝나 같은 전환을 Tick마다 한도까지 되풀이한다 |

**시험**(`StateTreeSelectionRules_*`): 값의 셈과 template의 값, 완료된 소스·대상, 완료를 지움, 소스 위의 완료와 규칙 넷의 조합, 재선택과 전환의 변화 규칙, 따라가는 전환과 fallback, 부른 에셋의 다른 규칙, 전역의 완료를 지움. `StateTreeReopenedAsset_*`: 전역이 끝난 에셋을 다시 열다 실패·밀림·부른 상태의 실패, 옛 값을 읽지 않음, 바꾼 에셋·매개변수·ref 유지.

