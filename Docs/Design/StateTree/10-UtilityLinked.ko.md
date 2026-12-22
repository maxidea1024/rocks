# StateTree — 10. utility·무작위 선택, property function, 연결 상태

[목차](README.ko.md)

## 10. utility·무작위 선택, property function, 연결 상태

### 10.1 나눔

SR4를 다섯으로 나눈다. 단계마다 세부 설계 → 구현 → 리뷰다.

| 단계 | 내용 | 절 |
|---|---|---|
| SR4a | consideration 노드와 점수 식, 상태 `weight`·`considerations`, 선택 방식 셋(무작위·가장 높은 utility·utility 비례 무작위) | 10.2–10.6 |
| SR4b | property function과 그 평가 범위 data, 실행 runtime data | 착수 때 |
| SR4c | 여러 frame, Subtree·Linked 상태, 연결 상태의 매개변수(`SubtreeParameterData`), 부모 frame으로 건너가는 property ref | 착수 때 |
| SR4d | LinkedAsset 상태, 연결 에셋 override, frame마다 전역 노드·외부 data | 착수 때 |
| SR4e | 스키마의 선택 규칙(`GetStateSelectionRules` — SRD23이 고정한 값을 스키마가 정한다) | 착수 때 |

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
