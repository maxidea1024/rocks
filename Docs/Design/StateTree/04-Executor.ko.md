# StateTree — 4. 실행기 핵심(SR1b)

[목차](README.ko.md)

## 4. 실행기 핵심(SR1b)

UE 원본(`ST/` 약어는 README):
- 실행기: `ST/Private/StateTreeExecutionContext.cpp` — `Start`(1461–1673)·`Stop`(1675–1752)·`Tick`과 prelude·postlude(1754–1831)·`TickUpdateTasksInternal`·`TickTriggerTransitionsInternal`(1833–2000)·`EnterState`(3634–3897)·`ExitState`(3904–4084)·`StateCompleted`(4091–4154)·전역 노드(4169–4745)·`TickTasks`(4747–5037)·`TestAllConditionsInternal`(5056–5181)·`RunAllConditionsInternal`(5184–5269)·`RequestTransitionInternal`(5501–5678)·`TriggerTransitions`(5734–6386)·`SelectState`(6600–6888)·`SelectStateInternal`(6904–7418)·`SelectStateFromSourceInternal`(7420–7506)·`TrySelectChildrenInOrder`(7917–7952)·`TryFollowTransitions`(8150–8285)·`GetPriorityRunStatus`(332).
- 자료: `ST/Public/StateTreeExecutionTypes.h`(`FStateTreeActiveStates`·`FStateTreeExecutionFrame`·`FStateTreeExecutionState`·`FStateTreeTransitionResult`), `StateTreeTasksStatus.h`(`TTasksCompletionStatus`), `StateTreeTypes.h`(`FCompactStateTreeState::ShouldTick*`), `ST/Private/StateTree.cpp`(`UpdateRuntimeFlags` 919).
- 노드 기반: `StateTreeTaskBase.h`·`StateTreeConditionBase.h`·`StateTreeEvaluatorBase.h`.
- 시험: `StateTreeTestSuite/Private/StateTreeTest.cpp`·`StateTreeTransitionTest.cpp`·`StateTreeTaskStateTest.cpp`(4.14절 대응 테이블).

### 4.1 범위

SR1b는 3.1절 테이블의 SR1b 줄이다. 1.1절 CVar 테이블의 5.8 기본값을 고정 동작으로 쓴다(`TickGlobalNodesFollowingTreeHierarchy` 참 — 전역 노드도 `TickTasks` 안에서 frame 순서로 tick, `GlobalTasksCompleteOwningFrame` 참 — 뿌리 frame 전역 task 완료가 tree를 멈춘다).

SR1b가 하지 않는 것과 그 단계:

| 빠지는 것 | 단계 |
|---|---|
| 시작 인자(태그 시작 상태), 나눠 부르는 Tick, `RequestTransition`·`FinishTask` | SR1c(5장) |
| `RandomSeed`(SRD35) | SR3 |
| 초기 전역 매개변수 | SR2c2(8.5절) |
| binding 복사(`CopyBatch`·출력 binding·`bShouldCopyBoundProperties*`의 효과), 문맥 data·외부 data 수집 | SR2 |
| event | SR3a(9장) |
| delegate, 약한 문맥과 일정 tick(`cachedRequestTick` 소비) | SR3c, SR3d(전환 지연은 SR3b — 9.11절) |
| 여러 frame(Linked·Subtree — 10.9절, LinkedAsset — 10.10절), 스키마의 선택 규칙(10.12절) | SR4c–SR4e |
| utility·무작위 선택 | SR4a(10장) |
| 기록 전환·debugger trace·실행 확장 | SR5·SR8 |

컴파일이 위 값을 `Unsupported`로 막으므로(SRD18) SR1b 실행기가 만나는 상태 종류는 State·Group, 선택 방식은 None·TryEnterState·TrySelectChildrenInOrder·TryFollowTransitions, trigger는 완료 계열·OnTick이다.

### 4.2 실행 문맥 API

`StateTree/Execution/StateTreeExecutionContext.h` — `StateTreeExecutionContext`(UE `FStateTreeExecutionContext`). 실행 상태를 가진 `StateTreeInstanceData`를 빌려 그 template으로 실행한다. 문맥 자신은 상태가 없다(호출 중 진행 마커만 — 4.3절). 쓰는 쪽(SR8 컴포넌트·시험)이 호출마다 만든다.

| 함수 | 뜻 |
|---|---|
| `explicit StateTreeExecutionContext(StateTreeInstanceData& data) noexcept` | data가 `Initialize`된 뒤 쓴다(4.3절) |
| `StateTreeRunStatus Start() noexcept` | 4.5절. 결과: Running·Succeeded·Failed·Stopped |
| `StateTreeRunStatus Stop(StateTreeRunStatus completion = StateTreeRunStatus::Stopped) noexcept` | 4.6절. 갱신 중(노드 콜백 안)이면 미루고 Running |
| `StateTreeRunStatus Tick(float deltaTime) noexcept` | 4.7절 |
| `StateTreeRunStatus RunStatus() const noexcept` | tree 실행 상태(UE `GetStateTreeRunStatus` — 시작 전·Stop 뒤 Unset) |
| `StateTreeRunStatus LastTickStatus() const noexcept` | 마지막 task 결과(UE `GetLastTickStatus` — 처음 Failed) |
| `const StateTreeActiveStates& ActiveStates() const noexcept` | 활성 상태 경로(frame 없으면 빈 값) |
| `const StateTreeTemplate* Template() const noexcept` | data의 template |

노드 콜백이 쓰는 함수(호출 중인 노드에 대해서만 뜻이 있다):

| 함수 | 뜻 |
|---|---|
| `void* InstanceDataOf(const StateTreeRuntimeNode& node) noexcept` | node instance 자리(전역·활성·평가 범위 — handle 종류로). instance가 없는 노드는 nullptr. node가 지금 콜백 중인 노드가 아니면 Fatal(UE `GetInstanceData`의 `check(CurrentNodeDataHandle == Node.InstanceDataHandle)` — `Public/StateTreeExecutionContext.h:723`) |
| `template <class T> T* InstanceDataAs(const StateTreeRuntimeNode& node) noexcept` | 위 값을 T로. 자리 형식이 `TypeIdOf<T>()`가 아니면 Fatal(계약 위반 — 노드가 자기 instance 형식을 안다) |
| `Stop(...)` | 콜백 안에서 부르면 미룬다(4.6절) |

**노드 함수 모양**(SR1a 자리 함수를 바꾼다 — UE 인자 그대로):

| 노드 | 함수 |
|---|---|
| task | `StateTreeRunStatus EnterState(StateTreeExecutionContext&, const StateTreeTransitionResult&)`(기본 Running), `void ExitState(ctx, transition)`, `void StateCompleted(ctx, StateTreeRunStatus completionStatus, const StateTreeActiveStates& completedActiveStates)`, `StateTreeRunStatus Tick(ctx, float deltaTime)`(기본 Running), `void TriggerTransitions(ctx)` |
| condition | `bool TestCondition(ctx)`(기본 거짓), `void EnterState(ctx, transition)`, `void ExitState(ctx, transition)`, `void StateCompleted(ctx, status, activeStates)` |
| evaluator | `void TreeStart(ctx)`, `void TreeStop(ctx)`, `void Tick(ctx, float deltaTime)` |

- 모두 `const noexcept` virtual이다(실행 노드는 template이 나눠 쓴다 — 바뀌는 값은 instance에만).
- condition에 UE `bShouldStateChangeOnReselect`(기본 참) 생성자 칸 `shouldStateChangeOnReselect_`를 더한다(protected — task와 같다).

**`StateTreeTransitionResult`**(`StateTree/Execution/StateTreeTransitionResult.h` — UE `FStateTreeTransitionResult`): `sourceStateId`(uint32 — 0은 없음), `targetState`, `currentState`(콜백 중인 상태 — 전역 노드는 무효), `currentRunStatus`(Unset), `changeType`(Changed), `priority`(None). UE의 frame id는 없다: 상태 실행 id가 모든 frame에서 하나뿐이라 `sourceStateId`로 frame을 찾는다(10.9절).

**`StateTreeActiveStates`**(`StateTree/Execution/StateTreeActiveStates.h` — UE `FStateTreeActiveStates`): 최대 8개의 `{ StateTreeStateHandle state; uint32 id; }`. `Num()`·`operator[]`·`Last()`·`Contains(id)`·`IndexOfReverse(id)`·`Push`(가득이면 거짓)·`Pop`. id는 실행 상태의 0 아닌 순번(UE `GenerateUniqueId` — 0을 건너뛴다)이다. 같은 handle을 새로 들어가면 새 id라 Changed·Sustained를 id로 가른다.

### 4.3 실행 상태와 instance 자리

`StateTreeInstanceData`(3.8절)에 실행 상태를 더한다(UE `FStateTreeExecutionState`·`FStateTreeExecutionFrame` 중 SR1b 칸):

| 칸 | 뜻 |
|---|---|
| `treeRunStatus` | Unset |
| `lastTickStatus` | Failed(UE 기본) |
| `requestedStop` | Unset(미룬 Stop) |
| `phase` | 갱신 단계(Unset·StartTree·StopTree·TickStateTree) — 0 아니면 갱신 중 |
| `hasPendingCompletedState` | 완료된 상태가 남음(UE `bHasPendingCompletedState`) |
| `stateChangeCount` | 들어가기 횟수(uint16, 로그용) |
| `uniqueIdGenerator` | 상태 id 순번 |
| `hasFrame`·`frameListed`·`rootState` | 실행 중인지, 들어가기가 시작됐는지(5.4절 3), 첫 frame의 뿌리 |
| `activeStates`·`stateEvents` | 모든 frame을 이은 활성 경로와 상태마다의 event(10.9절) |

frame(`StateTreeExecutionFrame` — UE `FStateTreeExecutionFrame`, `StateTreeInstanceData::frames_`의 원소): `slotsBegin`(활성 자리의 시작 번호), 상태 task의 완료 칸 두 버퍼 `uint32 firstCompletionBits[9]`·`secondCompletionBits[9]`(4.4절), `activeNodeIndex`(`StateTreeIndex16` — 들어가기를 부른 마지막 상태 task 번호). 전역 노드의 칸(전역 자리 `globals`, 전역 task의 완료 칸, `activeNodeIndex`, `haveEntered`)은 실행 tree(`StateTreeInstanceTree` — 10.10절)가 갖는다. 활성 자리(`slots_`)·평가 범위 버퍼는 `StateTreeInstanceData`가 갖는다(활성 자리는 모든 frame을 이어 두고 frame은 시작 번호만 가진다 — 10.9절).

- **frame 하나**(SRD22): SR1b는 frame을 하나만 둔다. 다른 맨 위 뿌리로 가는 전환은 첫 frame의 뿌리를 바꾸고 전역 노드·전역 자리·전역 완료 칸을 그대로 둔다(4.8절 6). SR4c1이 연결 상태 아래의 frame을 더했다(최대 8 — 10.9절).
- **`Initialize(templ)`**: template만 쥐고 실행 상태를 초기값으로 둔다(SRD25 — SR1a의 전역 자리 만들기는 Start로 옮긴다). `Reset`은 자리를 모두 소멸하고 template을 놓는다.
- **전역 매개변수**(`globalParameters_`, SR2c2): Start가 되돌린 뒤 채우고 실행 상태를 되돌릴 때 비운다(8.5절).
- **전역 자리**: Start가 template 기본값 `[0, GlobalInstanceDataNum)`을 복사해 만들고, frame이 사라질 때(Start 실패·완료 전환·Stop) 소멸한다.
- **활성 자리**: `slots[i]`가 활성 자리 번호 i다(3.8절 — 활성 경로 자리는 0부터 연속). 상태를 넣을 때 그 상태의 `instanceDataNum`개를 뒤에 더하고(매개변수 자리 = 선택이 만든 임시 자리를 옮긴 값, 없으면 `StateTreeCompactParameters` 기본값 — 8.6절, task 자리 = 기본값 복사, instance 없는 task 자리는 빈 값), 뺄 때 뒤에서 소멸한다. UE `UpdateInstanceData`(공통 앞부분을 두고 나머지를 새로)와 같은 결과다 — 나간 상태의 instance는 UE에서도 다시 읽히지 않는다.
- **평가 범위 자리**: condition instance는 한 condition 목록을 평가하는 동안만 산다(4.12절). 버퍼 하나를 Start가 template 최대 요구(4.12절)만큼 만든다(SRD27). 버퍼를 쓰는 동안(목록 하나의 평가나 상태 변화 event 묶음 하나) 사용 중 마커를 두고, 쓰는 중에 다시 쓰려 하면 Fatal `StateTree evaluation scope buffer is already in use`다 — 평가는 겹치지 않는다는 계약이다(UE는 평가마다 `alloca`라 겹쳐도 되지만, 콜백 안 요청 API가 생기는 SR1c·SR3에서 겹침이 생기면 instance가 조용히 덮어써지므로 막는다. SR1c는 condition 안 바로 처리 요청을 막아 겹치지 않는다 — 5장 SRD37).
- `GetMutable(handle)`·`TypeOf(handle)`(3.8절)는 `GlobalInstanceData`(frame 전역)·`ActiveInstanceData`·`StateParameterData`(활성 자리 — 범위 밖은 nullptr)를 읽는다. `EvaluationScopeInstanceData`는 평가 중 문맥 `InstanceDataOf`로만 읽는다.
- 노드 `InstanceDataOf`의 자리 종류 판정은 handle 종류다. 실행기는 노드를 부르기 전에 문맥에 "지금 노드"(노드·handle·평가 범위 offset — UE `FNodeInstanceDataScope`)를 두고 부른 뒤 되돌린다. 다른 노드의 자리를 읽으면 Fatal이다.

### 4.4 완료 칸

UE `TTasksCompletionStatus`를 그대로 옮긴다 — `StateTreeTasksCompletionStatus`(view: 두 버퍼 포인터·mask·첫 bit·완료 방식).

- task 하나 = 두 bit(첫 버퍼 bit·둘째 버퍼 bit): 00 Running, 01 Stopped(첫 버퍼만), 10 Succeeded(둘째만), 11 Failed. 값은 `StateTreeTaskStatus { Running, Stopped, Succeeded, Failed }`(UE `ETaskCompletionStatus`).
- 함수: `Status(i)`, `CompletionStatus()`(Failed 우선, All: 모두 Succeeded면 Succeeded·모두 Stopped면 Stopped·섞여 다 끝났으면 Succeeded·아니면 Running, Any: Succeeded 하나라도 → Succeeded·아니면 Stopped 하나라도 → Stopped·아니면 Running), `IsConsideredForCompletion(i)`, `IsRunning(i)`, `HasAnyFailed()`, `IsCompleted()`(All: 실패 있거나 모두 끝, Any: 하나라도 끝), `SetStatusWithPriority(i, s)`(높은 값만 덮어씀 — 결과는 남은 값), `SetCompletionStatus(s)`(mask 전체), `ResetStatus()`(task bit 전체와 mask — 아래).
- **ResetStatus 고침**(SRD31): UE `ResetStatus(TasksNum)`(`Private/StateTreeTasksStatus.cpp:177–181`)는 task 수만큼(0개면 첫 bit 하나) 지워, task가 있지만 완료에 드는 것이 없는 상태의 자기 bit(상대 위치 N — 3.7절 완료 mask)를 남긴다. "켜진 task 0개" 길(4.10절 3)이 세운 그 bit 때문에 다시 들어간 같은 상태가 완료된 것처럼 보인다. Rocks는 task bit 전체(`((1 << task 수) − 1) << 첫 bit`)와 상태 mask(완료 제외 묶음의 자기 bit 포함)를 함께 지운다. 시프트는 `uint32`로 한다.
- 상태 view = 상태의 `completionTasksMask`·`completionTasksMaskBufferIndex`·`completionTasksMaskBitsOffset`·`completionTasksControl`. 전역 view = template `CompletionGlobalTasksMask()`·실행 tree의 완료 칸·bit 0·`CompletionGlobalTasksControl()`.
- **버퍼 수 9**(SRD30): 전역 몫이 버퍼 0(번호는 컴파일 그대로고 실행 때는 실행 tree의 칸을 쓴다), 상태는 부모 끝 bit에서 시작해 넘치면 다음 버퍼로 가므로(3.7절 완료 mask) 깊이 한 단계가 버퍼를 많아야 하나 늘린다. 깊이 ≤ 7(3.7절 1 — 8 이상 Error)이라 버퍼 번호 ≤ 8이다. frame의 `numberOfTasksStatusMasks`가 9를 넘는 template은 만들어지지 않는다(컴파일이 `static_assert`와 검사로 보장 — 4.15절).
- run status ↔ task status: Running·Stopped·Succeeded·Failed는 같은 값, Unset → Running(UE `CastToTaskStatus`).
- **우선순위**(UE `GetPriorityRunStatus`): Unset < Running < Stopped < Succeeded < Failed, 높은 쪽을 고른다.

### 4.5 Start

UE 1461–1673 순서:

1. data에 template이 없으면 Warning `State Tree execution context has no template` 뒤 Failed.
2. `phase`가 Unset이 아니면(노드 콜백 안에서 부름) Error `State Tree ({Asset}) can't be started while it is updating` 뒤 Failed(UE `ensure`).
3. `treeRunStatus`가 Running이면 먼저 `Stop()`.
4. 실행 상태를 초기값으로 되돌리고 frame을 만든다: `rootState` = Root, 전역 자리 복사, 평가 범위 버퍼, 완료 칸 0. 할당·복사 실패는 Error `State Tree ({Asset}) can't be started: {Code}` 뒤 만든 것을 소멸하고 Failed(SRD26 — 그 자리 Failed는 이 단계뿐이다. 이 뒤 들어가기 중 실패는 4.9절 1의 길로 `requestedStop`이 되어 10의 `Stop(Failed)`가 들어간 상태와 전역을 나가게 한다).
5. `phase` = StartTree(이 뒤 Stop은 미룬다).
6. 전역 시작(4.10절) — 결과 `globalStatus`.
7. `globalStatus`가 Running이면:
   - evaluator만 `Tick(ctx, 0)`(UE 1570).
   - `treeRunStatus` = Running, `lastTickStatus` = Unset.
   - 선택(4.8절): 소스 없음(빈 소스 경로), 대상 Root, fallback None.
   - 성공: 전환 `{ targetState = Root, currentRunStatus = Unset }`으로 들어가기(4.9절) → `lastTickStatus`. Running이 아니면 상태 완료(4.9절 3). 그 뒤 활성 상태가 없으면 Error `State Tree ({Asset}) failed to enter the initial state. Check that the State Tree logic can always select a state at start.`, `globalStatus` = `treeRunStatus` = Failed.
   - 실패: Error `State Tree ({Asset}) failed to select the initial state. Check that the State Tree logic can always select a state at start.`, `globalStatus` = `treeRunStatus` = Failed.
8. `globalStatus`가 Running이 아니면 `treeRunStatus` = `globalStatus`.
9. `treeRunStatus`가 Running이 아니면 전역을 멈추고(4.10절 2 — 전환 `{ targetState = 완료 handle(globalStatus), currentRunStatus = globalStatus, changeType = Changed }`) frame을 없앤다. 이때 활성 상태는 없다: 전역이 Running이 아니면 선택하지 않았고, 선택 실패·활성 상태 없음만 7이 Failed로 바꾼다(들어가기가 Failed를 내도 상태는 활성에 남고 tree는 Running이다 — 다음 Tick의 완료 전환이 처리한다).
10. `phase` = Unset. 결과 = `treeRunStatus`. `requestedStop`이 있고 결과가 Running이면 결과 = `Stop(requestedStop)`.

UE는 처음 선택의 마지막이 완료 handle이면 Warning(`Tree succeeded/failed at StateTree start`)을 내지만 SR1b 선택은 완료 handle을 고르지 않는다(TryFollowTransitions가 완료 대상을 건너뜀 — 4.8절 5). 그 길은 SR4(연결 frame)가 다시 본다.

### 4.6 Stop과 미룬 Stop

UE 1675–1752:

1. template 없음 → Warning(4.5절 1) 뒤 Failed.
2. `completion`이 Unset·Running이면 Stopped.
3. `phase`가 Unset이 아니면 `requestedStop` = `completion`, 결과 Running(미룸 — Start·Tick 끝이 처리한다).
4. `phase` = StopTree. 결과 = `treeRunStatus`. Running이면 나가기(4.9절 2 — 선택 없음, 전환 `{ targetState = 완료 handle(completion), currentRunStatus = completion }`)로 모든 상태와 전역을 Changed로 멈추고 frame을 없앤 뒤 결과 = `completion`.
5. 실행 상태를 초기값으로 되돌린다(`treeRunStatus`도 Unset — UE `InstanceData.Reset`). template은 둔다. 결과를 돌려준다.

- 노드 콜백 안의 Stop(UE `DeferredStop_*` 시험): Start·Tick 안이면 끝에서 `Stop(requestedStop)`, Stop 안(나가기 콜백)이면 무시된다(5에서 지워짐).
- 완료 handle(status): Succeeded → `Succeeded`, Failed → `Failed`, 그 밖 → `Stopped`(UE `FromCompletionStatus`).

### 4.7 Tick

UE 1754–2000:

1. **prelude**: template 없음 → Warning 뒤 Failed. `treeRunStatus`가 Running이 아니면 그 값. `phase`가 Unset이 아니면 Error `State Tree ({Asset}) can't be ticked while it is updating` 뒤 Failed. `phase` = TickStateTree.
2. **task 갱신**(`TickUpdateTasksInternal`): `requestedStop`이 있으면 건너뛴다. `deltaTime` = max(0, deltaTime). 지연 전환의 남은 시간을 줄인다(9.11절). `previous` = `lastTickStatus`, `lastTickStatus` = task tick(4.10절 3). `lastTickStatus`가 Running이 아니고 `requestedStop`이 없고 `previous`가 Running이면 상태 완료(4.9절 3).
3. **전환**(`TickTriggerTransitionsInternal`): `requestedStop`이 있으면 건너뛴다. 최대 5번(`StateTreeMaxTransitionIterations` — SRD8):
   - 전환 판정(4.11절)이 참이면 나가기(선택·전환). 대상이 완료 handle이면 `treeRunStatus` = 그 결과(frame은 나가기가 없앴다) 뒤 반복을 끝낸다. 아니면 `lastTickStatus` = 들어가기(선택·전환), 요청을 지우고, Running이 아니면 상태 완료.
   - `lastTickStatus`가 Running이면 반복을 끝낸다. 전환이 없어도 `lastTickStatus`가 Running이 아니면 다시 판정한다(UE 2020–2024) — 그래서 뿌리 되돌림 실패 Warning과 task `TriggerTransitions` 호출이 한 Tick에 5번까지 날 수 있다.
4. **postlude**: `phase` = Unset. `requestedStop`이 있으면 `Stop(requestedStop)`의 결과, 아니면 `treeRunStatus`.

### 4.8 상태 선택

선택 결과는 `{ rootState, newRoot(뿌리를 바꿈), states: 경로(handle·id), target: 선택 대상(handle·id) }`이다. `target`은 걷기가 처음 대상에 닿을 때 한 번만 정한다(UE `SelectionResult.TargetState` 7294–7296). fallback이 대상을 형제로 바꾸면 그 형제, TryFollowTransitions가 따라간 곳은 바깥 대상(follow 상태 자신)이다. 실패한 걷기는 넣은 상태와 함께 그 걷기가 정한 `target`도 되돌린다(SRD32). 전환 결과의 `targetState`는 요청 대상 그대로다. 선택은 활성 상태를 바꾸지 않는다(UE `FSelectStateResult` 임시 결과). 적용은 나가기·들어가기가 한다.

1. **인자**: 소스 경로(활성 경로의 앞부분 — 전환을 낸 상태까지, 시작·뿌리 되돌림은 빈 경로 또는 뿌리까지), 대상 handle, fallback, 규칙(에셋의 것 — 10.12절, 전환의 `changeTypeTargetStateRule`이 ForceChanged면 `ReselectedStateCreatesNewStates`를 더하고 ForceSustained면 뺀다 — UE `GetStateSelectionRulesForTransition`).
2. **대상 경로**: 대상에서 부모를 따라 frame 뿌리까지 올라가 뒤집은 목록(UE `GetStatesListToState`). 경로 뿌리가 활성 frame 뿌리와 같으면 같은 뿌리, 다르면(또는 frame이 없으면) 새 뿌리다.
3. **경로 걷기**(UE `SelectStateInternal` — 남은 대상 경로 P, 남은 활성 A, 남은 소스 S):
   - 다음 상태 = P[0]. 꺼졌으면 Trace `Ignoring disabled state '{State}'` 뒤 실패. 선택 방식 None이면 Trace `Ignoring state '{State}' with selection behavior None` 뒤 실패.
   - **소스 공통 조상**(UE `SelectStateFromSourceInternal`): S가 있고 |P| > 1이고 같은 뿌리이고 다음 상태가 S[0](= A[0])이면:
     - S가 하나(다음 상태가 전환 소스 자신)이고 그 상태가 완료(`IsCompleted`)면 아래 보통 길로 간다(새 상태).
     - 아니면 활성 상태(같은 id)를 enter condition 없이 선택에 넣고 P·A·S를 하나씩 줄여 걷는다. S가 둘 이상이고 그 상태가 완료였으면, 걷기가 성공했는데 그 상태가 선택에 그대로 남았을 때 Trace `Selection fails because state '{State}' is completed` 뒤 실패(UE `CompletedStateBeforeTransitionSourceFailsTransition`).
   - **보통 길**: 대상 = |P| ≤ 1(대상이고 `target`이 아직 없으면 이 상태로 정한다). 새 상태인지 = 활성에 없음(A가 비었거나 A[0]이 다른 handle이거나 새 뿌리) 또는 그 활성 상태가 완료. `ReselectedStateCreatesNewStates`면 대상도 새 상태다. 새 상태면 새 id, 아니면 활성 id로 선택에 넣는다.
   - 매개변수(SR2c2): 상태를 선택에 넣은 뒤 그 매개변수 자리를 준비하고 binding을 복사한다(8.6절). 할당 실패만 이 걷기를 실패시킨다.
   - enter condition: 대상이거나 `checkPrerequisitesWhenActivatingChildDirectly`이면 평가(4.12절)하고 거짓이면 실패(넣은 것을 되돌린다).
   - 다음 단계: 새 상태면 A = 빈 값, 아니면 A[1:]. 대상이 아니면 P[1:]로 걷는다. 대상이면 선택 방식으로 내려간다 — TryEnterState: 성공. TrySelectChildrenInOrder: 자식이 없으면 성공(이 상태를 고름), 있으면 자식 순서대로(다음 형제 = 자식의 `childrenEnd`) P = [자식]으로 걸어 첫 성공. TryFollowTransitions: 5.
   - 실패하면 이 단계가 선택에 넣은 것과 정한 `target`, 만든 임시 매개변수 자리를 모두 되돌린다(UE `FCleanUpOnExit` — SRD32).
4. **fallback**(UE 6858–6885): 걷기가 실패하고 fallback이 NextSelectableSibling이고 대상 경로가 둘 이상이고 같은 뿌리면, 대상의 다음 형제들을 차례로 대상으로 바꿔 다시 걷는다(꺼진 형제도 후보 — 걷기가 거부한다).
5. **TryFollowTransitions**(UE 8150–8285): 상태 전환을 순서대로 본다. 꺼짐·완료 계열 trigger·우선순위 ≤ 지금 고른 우선순위(처음 None)·대상 무효·대상 완료 handle·지연 전환(9.11절)은 건너뛴다. 대상 handle이 이미 선택에 있거나 지금 펼치는 따라가기 사슬(바깥 TryFollowTransitions 상태들 — SRD33)에 있으면 Warning `State Tree ({Asset}) loop detected when trying to select state '{Target}' from '{State}'. Prior states: {Path}.` 뒤 건너뛴다. 사슬이 `StateTreeMaxFollowDepth`(16)만큼 차 있으면 Warning `State Tree ({Asset}) follow transitions from '{State}' are nested deeper than {Limit}.` 뒤 그 상태의 전환을 보지 않고 실패한다. 전환 condition(4.12절)이 참이면 지금 선택을 복사해 두고, 그 선택을 활성으로 보고 소스 = 마지막 선택 상태로 대상을 고른다(2–4, fallback은 전환 값). 성공하면 고른 우선순위를 그 전환 우선순위로 올리고 계속 본다(더 높은 우선순위가 그 결과 위에서 다시 고를 수 있다). 실패하면 복사본으로 되돌린다. 하나라도 성공하면 성공.
6. **새 뿌리**(SRD22): 대상 경로 뿌리가 활성 frame 뿌리와 다르면 선택은 새 뿌리 경로만 담는다(활성 상태는 모두 Changed로 나간다). 적용할 때 frame `rootState`를 바꾸고 전역은 그대로 둔다(UE 시험 `Transition.BetweenDifferentRoot.GlobalTasksShouldStay`).

### 4.9 들어가기·나가기·상태 완료

1. **들어가기**(UE `EnterState` 3634–3897) — 인자 선택·전환, 결과 run status:
   - 새 뿌리면 frame `rootState`를 바꾼다. Debug `Enter state '{Path}' ({Count})`, `stateChangeCount`를 늘린다.
   - 결과 = Running, 대상 도달 = 거짓.
   - `haveEntered`가 거짓이면(나가기가 전역을 Sustained로 멈춤 — 2) 첫 상태 전에 전역을 다시 시작한다(4.10절 1 — 전환 `changeType` = Sustained, `currentState` 무효, UE 3738–3748). 결과 = 우선순위(결과, 전역 결과), Failed면 상태에 들어가지 않고 끝낸다. 새 뿌리는 `haveEntered`를 그대로 둔다(SRD22).
   - 선택 경로를 뿌리부터:
     - 활성에서 같은 id를 찾으면 공통. 대상 도달 |= (id == 선택 `target` id — UE 3714). Sustained = 공통 && 대상 도달.
     - 공통이고 Sustained가 아니면 건너뛴다(대상 위의 공통 조상은 다시 들어가지 않는다 — "replan from this state").
     - Sustained가 아니면 활성에 넣고 그 상태 완료 칸을 `ResetStatus()`한다(SRD31). 자리 만들기가 실패하면 Error `State Tree ({Asset}) state ({State}) instance data can't be made: {Code}` 뒤 `requestedStop` = 우선순위(·, Failed), 결과 = Failed로 경로 반복을 끝낸다(SRD26 — 만들다 만 자리는 소멸하고 그 상태는 활성에 넣지 않는다).
     - 전환 `currentState` = 이 상태, `changeType` = Sustained·Changed. Debug `{Indent}State '{State}' ({ChangeType})`.
     - 상태 변화 condition(`hasStateChangeConditions`): enter condition 중 `ShouldCallStateChangeEvents()`인 것을 순서대로, Changed이거나 (Sustained이고 condition `shouldStateChangeOnReselect_`)면 `EnterState(ctx, 전환)` — 평가 범위 instance는 이 호출 묶음 동안만(4.12절). 이 묶음의 instance 만들기가 실패하면(4.12절 2의 Error·`requestedStop`) condition은 하나도 불리지 않는다. 새 상태(Changed)면 자리 실패와 같은 길로 그 상태 자리를 소멸하고 활성에서 빼고 결과 = Failed로 경로 반복을 끝낸다(SRD34 — 그 상태의 condition·task가 Enter 없이 Exit를 받지 않는다). Sustained면 그 event만 빠지고 task 들어가기는 이어 간다(task는 앞서 들어갔고 Sustained 나가기를 받았으므로 여기서 끊으면 task 짝이 깨진다).
     - task를 순서대로: 꺼진 task는 Trace `{Indent}Skipped 'EnterState' for disabled Task: '{Node}'`. `activeNodeIndex` = task 번호. Changed이거나 (Sustained이고 `ShouldStateChangeOnReselect()`)면 Debug `{Indent}Task '{Node}'.EnterState()` 뒤 `EnterState(ctx, 전환)` → 상태 완료 칸 `SetStatusWithPriority(i, 결과)`의 남은 값이 task 결과이고, 완료에 들면 결과 = 우선순위(결과, task 결과), Failed면 task 반복을 끝낸다. 부르지 않은 task는 결과에 넣지 않는다(UE 3842–3880 — 병합이 호출 블록 안에 있다. Sustained로 다시 들어간 reselect 거짓 task의 칸이 Succeeded여도 결과는 Running이다).
     - 결과가 Failed면 경로 반복을 끝낸다.
   - `hasPendingCompletedState` = 결과 ≠ Running. 결과를 돌려준다.
   - 실패한 상태는 활성에 남는다(UE 그대로 — 다음 판정의 완료 전환이 처리한다).
2. **나가기**(UE `ExitState` 3904–4084) — 인자 선택(없을 수 있음)·전환:
   - frame이 없으면 끝. Debug `Exit state '{Path}' ({Count})`.
   - 공통 = 활성과 선택의 앞쪽 공통 id 경로, 바뀜 = 활성[공통 수:], 대상 유지 = 공통에 전환 대상(선택의 대상 id)이 있음.
   - 활성 상태를 잎부터 뿌리로: 공통이고 대상 유지가 아니면 끝(그 위는 영향 없음). 공통이고 대상 유지이고 이 상태가 대상이면 이 상태까지 하고 끝.
     - Sustained = 공통. 전환 `currentState`·`changeType`. Debug.
     - task를 역순(끝 = min(`activeNodeIndex` + 1, 상태 task 끝) — 들어가기를 부른 것만): 꺼진 task Trace `Skipped 'ExitState'`, 켜진 task는 Changed이거나 (Sustained이고 `ShouldStateChangeOnReselect()`)면 Debug `{Indent}Task '{Node}'.ExitState()` 뒤 `ExitState(ctx, 전환)`. task마다 `activeNodeIndex` = 번호 − 1.
     - 상태 변화 condition을 역순으로 `ExitState`(들어가기와 같은 조건).
     - Sustained가 아니면 상태 자리를 소멸하고 활성에서 뺀다.
   - 반복이 끝까지 가서(멈춤 규칙에 걸리지 않고) 활성 상태를 모두 뺐으면 frame 마무리(UE `ExitPreviousFrame(0, bContinue)` 4082, 3946–3962):
     - 선택이 없으면(Stop·완료 handle 대상 전환): 전역을 Changed로 멈추고(4.10절 2) frame을 없앤다.
     - 같은 뿌리 선택이면(뿌리 상태 자신이 새 상태로 다시 골라짐 — 완료된 뿌리의 되돌림·ForceChanged Root 전환): 전역을 Sustained(`currentState` 무효)로 멈춘다 — evaluator `TreeStop`, 전역 task `ExitState`(reselect 마커를 보지 않는다), `haveEntered` = 거짓. 전역 자리는 둔다. 들어가기가 Sustained로 다시 시작한다(1).
     - 새 뿌리 선택이면 전역을 그대로 둔다(SRD22).
   - 멈춤 규칙으로 끝났으면(공통 상태가 남음) 전역은 영향이 없다.
3. **상태 완료**(UE `StateCompleted` 4091–4154): frame이 없으면 끝. Debug `State completed '{Path}' ({Count})`. 활성 상태를 잎부터 뿌리로, task를 역순(번호 ≤ `activeNodeIndex`, 꺼진 것 건너뜀)으로 `StateCompleted(ctx, lastTickStatus, 활성 상태)`, 그 뒤 상태 변화 condition을 역순으로 `StateCompleted`(늘 부른다).

### 4.10 전역 노드와 task tick

1. **전역 시작**(UE `StartGlobalsForFrameInternal`): `haveEntered` = 참, 결과 = Running. 전환 `{ changeType = Changed, currentRunStatus = Running }`.
   - evaluator 순서대로: `activeNodeIndex` = 번호, Debug `  Start: '{Node}'`, `TreeStart(ctx)`.
   - 전역 task 순서대로: 꺼진 것 Trace, `activeNodeIndex` = 번호, Debug `  Start: '{Node}'`, `EnterState(ctx, 전환)` → 전역 칸 `SetStatusWithPriority`의 남은 값. 완료에 들면 결과 = 우선순위(결과, ·), Failed면 끝.
2. **전역 멈춤**(UE `StopGlobalsForFrameInternal`): `haveEntered`가 아니면 끝. 전역 task 역순(끝 = min(`activeNodeIndex` + 1, 전역 task 끝)): 꺼진 것 Trace, 켜진 것 Debug `  Stop: '{Node}'` 뒤 `ExitState(ctx, 전환)`, 매번 `activeNodeIndex` = 번호 − 1. evaluator 역순(끝 = min(`activeNodeIndex` + 1, evaluator 끝)): `TreeStop(ctx)`, 같은 갱신. 끝에 `activeNodeIndex` = 무효, `haveEntered` = 거짓.
   - 노드 번호가 evaluator → 전역 task → 상태 task라(3.7절) `activeNodeIndex`로 "어디까지 시작했나"를 판정한다. 전역 노드는 실행 tree의 것, 상태 task는 그 frame의 것을 본다.
3. **task tick**(UE `TickTasks` 4747–4921): `hasPendingCompletedState` = 거짓. frame이 없으면 Failed.
   - evaluator를 순서대로 Trace `  Tick: '{Node}'` 뒤 `Tick(ctx, dt)`. 전역 칸에 Failed가 없고 template `hasGlobalTickTasks`이면 전역 task 범위를 tick한다(아래 범위 tick). 전역 칸 결과가 Running이 아니면 `requestedStop` = 우선순위(`requestedStop`, 결과)이고 상태 tick을 하지 않는다.
   - 아니면 tick 여부 = 참으로 활성 상태를 뿌리부터: task가 있으면 Trace `{Indent}State '{State}'`. `copyParameterBindingsOnTick`이면 그 상태의 매개변수 binding을 복사한다(tick할 task가 없어도 — 8.6절, SR2c2). 상태 `hasTickTasks`이면 범위 tick(tick 여부를 넘김) → tick 여부 = 범위 결과 && 상태 칸에 Failed 없음, 범위 결과가 거짓이면 이 상태의 켜진 task 수를 더한 뒤 상태 반복을 끝낸다. 켜진 task 수(`enabledTasksNum`)는 `hasTickTasks`와 상관없이 모은다.
   - **범위 tick**(UE 4923–5037): task를 순서대로 — 꺼진 것 Trace `Skipped 'Tick'`. 번호 > `activeNodeIndex`면 Trace `{Indent}  Skipped 'Tick' for task that didn't get the EnterState: '{Node}'`, tick 여부 거짓, 끝. 들어가기를 받은 켜진 task마다 Trace `{Indent}  Tick: '{Node}'`(tick하지 않으면 뒤에 ` [not ticked]` — UE 4966–4968). 칸이 Running이고 tick 여부이고 `ShouldCallTick()`이면 `Tick(ctx, dt)` → `SetStatusWithPriority`의 남은 값. 완료에 들고 Failed면 tick 여부 거짓, 끝. tick하지 않는 task는 칸이 Running이 아니고 tick 여부이고 칸에 Failed가 있으면 tick 여부 거짓(계속은 한다). 결과는 tick 여부.
   - 실행 중 frame의 활성 상태가 비어 있으면 Fatal `StateTree has no active states while running`이다. 들어가기 실패는 `requestedStop`으로 다음 task tick 전에 멈추므로 닿지 않는 내부 오류다(UE는 ensure 뒤 Succeeded로 끝낸다 — 4893–4913. 닿으면 조용히 다른 결과가 되므로 Rocks는 Fatal로 드러낸다).
   - **결과 모으기**(모든 tick 뒤): 전역 결과 = 전역 칸 `CompletionStatus`, 상태 결과 = 활성 상태 칸의 우선순위(Failed면 멈춤).
   - 전역 결과 ≠ Running이면 Debug `Global tasks completed ({Status}), stopping the tree`(UE 1897) 뒤 `requestedStop` = 우선순위(·, 전역 결과). 아니면 켜진 task 합이 0이고 상태·전역 결과가 Running이면 마지막 활성 상태 칸을 `SetCompletionStatus(Succeeded)`하고 상태 결과 = Succeeded(UE "No enabled tasks, done ticking").
   - `hasPendingCompletedState` = 상태 결과 ≠ Running || 전역 결과 ≠ Running. 상태 결과를 돌려준다.

### 4.11 전환 판정

UE `TriggerTransitions` 5734–6386(SR1b 몫 — 외부 요청은 SR1c(5장), event는 9.6절(SR3a), 지연은 9.11절(SR3b), delegate는 SR3c). SR1c는 이 판정 함수 전체(1–7) 동안 바로 처리 마커를 둔다(UE 5748 — 5.4절 2):

1. 요청을 지운다(요청 = `{ 소스 id, 대상, 우선순위, 선택 }`). SR1c는 이어서 요청 대기열을 소비한다(5.4절 4). 그 뒤 시간이 다 된 지연 칸에 만료 마커를 단다(9.11절).
2. **처리기 모으기**: 활성 상태를 잎부터 뿌리로 — `hasTransitionTasks`이면 task를 역순(들어가기를 부른 것)으로 켜졌고 `ShouldAffectTransitions()`인 것을 처리기(task, `TransitionHandlingPriority()`)로, 상태 `hasTickTriggerTransitions || hasTransitionTasks`이거나 만료된 지연 칸이 있으면(9.11절) 처리기(상태, Normal)로 넣는다. 끝으로 template `hasGlobalTransitionTasks`이면 전역 task를 같은 방식으로 넣는다. 처리기 배열은 고정 칸 `StateTreeMaxTransitionHandlers`(= 활성 상태 상한 × (그룹당 task 상한 + 1) + 그룹당 task 상한)이고, 넘치면 Fatal `StateTree transition handler list is full`이다(컴파일 상한으로 닿지 않는 내부 오류 — 다른 고정 칸과 같다).
3. 처리기를 우선순위 높은 것부터 안정 정렬한다(같으면 모은 순서).
4. 처리기마다:
   - task 처리기: Trace `{Indent}TriggerTransitions: '{Node}'` 뒤 `TriggerTransitions(ctx)`(task는 요청 API·`FinishTask`를 쓸 수 있다 — 5장).
   - 상태 처리기: 전환을 순서대로 — 꺼짐, 요청이 있고 전환 우선순위 ≤ 요청 우선순위, 완료 계열 trigger는 건너뛴다. 지연 전환은 만료된 칸부터 요청하고, 없거나 실패하면 condition이 참일 때 지연을 시작한다(9.11절). OnTick이면 전환 condition(4.12절)이 참일 때 요청(아래 5)한다. 성공해도 다음 전환으로 간다(UE `break` 6130은 event 반복만 빠진다) — 같은 상태 뒤쪽의 더 높은 우선순위 전환이 요청을 바꾼다(앞 거르기가 낮거나 같은 것을 건너뛴다).
5. **요청**(UE `RequestTransitionInternal`): 요청이 있고 그 우선순위 ≥ 새 우선순위면 거짓. 요청 전환은 `{ sourceStateId, targetState, currentRunStatus = 그때 lastTickStatus, changeType = Changed, priority }`다(UE `SetupNextTransition`). 대상이 완료 handle이면 요청을 두고 Debug `Transition on state '{State}' -> state '{Target}'`(`State`는 마지막 활성 상태) 뒤 참. 대상이 무효(None)면 빈 대상 요청을 두고 참(낮은 전환을 가린다). 아니면 선택(4.8절 — 소스 = 활성 경로의 소스 상태까지, 전역 처리기는 뿌리까지)이 성공하면 요청을 두고 Debug `Transition request. Source: '{State}'. Target: '{Target}'. Selected: '{Selected}'`(선택의 마지막 상태 이름 — UE 5667–5671) 뒤 참, 실패면 거짓.
6. **완료 전환**: 요청이 없고 (`lastTickStatus` ≠ Running || `hasPendingCompletedState`)면:
   - 전역 칸이 Running이 아니면 `requestedStop` = 우선순위(·, 그 값) 뒤 끝.
   - 활성 상태를 뿌리부터 보아 칸 `CompletionStatus`가 Running이 아닌 첫 상태를 찾는다. 찾으면 trigger = Succeeded면 OnStateSucceeded, 아니면 OnStateFailed. 그 상태에서 뿌리 쪽으로: 상태의 완료 전환 마커(`hasCompletedTriggerTransitions || (Succeeded && hasSucceeded…) || (Failed && hasFailed…)`)이면 전환을 순서대로 — 꺼짐 건너뜀, 받기 = Stopped가 아니면 (trigger & 완료 trigger) ≠ 0, Stopped면 trigger == OnStateCompleted. 받고 condition이 참이면 요청(우선순위 Normal, 전환 fallback·변화 규칙)하고 성공하면 끝.
   - 찾았는데 요청이 없으면(UE 6213 `CurrentStatus != Unset` 블록 안): Debug `Could not trigger completion transition, jump back to root state.` 뒤 요청(소스 = 뿌리 상태, 대상 Root, 우선순위 Normal). 실패하면 Warning `State Tree ({Asset}) failed to select the root state. Stopping the tree with failure.` 뒤 `requestedStop` = 우선순위(·, Failed).
   - 완료된 상태를 못 찾으면 아무것도 하지 않는다(`FinishTask`로도 닿지 않는다 — 5.7절 끝).
7. 만료된 지연 칸을 지운다(9.11절). 요청 대상이 무효면 요청을 지운다. 결과 = 요청이 있음.
8. 판정 중 노드(task `TriggerTransitions`·condition)가 Stop을 부르면 미뤄진다(4.6절).

### 4.12 condition 평가

1. **식**(UE `TestAllConditionsInternal` 5056–5181): 목록이 비면 참. `operands[6]` = Copy, `values[6]` = 거짓, level = 0(UE는 5칸 — UE 편집기가 들여쓰기를 3까지 막는다. Rocks 컴파일은 4까지 받아 한 칸 더 둔다). condition마다:
   - 값 = Evaluated면 `TestCondition(ctx)`, ForcedTrue면 참, ForcedFalse면 거짓.
   - 여는 괄호 = max(0, DeltaIndent) + 1, 닫는 괄호 = max(0, −DeltaIndent) + 1. `operands[level]` = (첫 항이면 Copy, 아니면 `Operand()`), level += 여는 괄호, `values[level]` = 값.
   - 닫는 괄호만큼: level −= 1, Copy면 `values[level] = values[level + 1]`, And면 &=, Or면 |=. `operands[level]` = Copy.
   - 결과 = `values[0]`. 단락 평가가 없다 — 모든 condition을 평가한다(UE 그대로). Multiply는 컴파일이 막는다(3.7절 6).
2. **평가 범위 instance**: 목록을 평가하기 전에 그 목록의 평가 범위 condition마다 template 기본값을 버퍼에 복사해 만들고(목록 순서), 평가 뒤 역순 소멸한다. 버퍼 배치는 목록마다 template이 미리 셈한 요구(크기·정렬 — UE `FMemoryRequirement`)이고 condition마다 버퍼 안 offset을 둔다(4.13절). 복사가 실패하면 Error `State Tree ({Asset}) node ({Node}) instance can't be made: {Code}`(consideration과 같은 코드) 뒤 만든 것을 소멸하고 `requestedStop` = 우선순위(·, Failed), 목록 결과는 거짓이다(SRD26, UE "Evaluation forced to false"와 같은 쪽).
3. **상태 변화 event**(UE `RunAllConditionsInternal`): 상태 `hasStateChangeConditions`일 때만, enter condition 목록의 평가 범위 instance를 위처럼 만들고 4.9절 규칙으로 부른 뒤 소멸한다(호출 묶음마다 새로 — UE 그대로). 만들기가 실패하면 같은 Error·`requestedStop` 뒤 그 묶음의 event 호출을 건너뛴다 — 그 묶음의 event는 어느 condition에도 전달되지 않는다. 새 상태 들어가기(Changed)는 4.9절 1의 길로 그 상태를 활성에서 빼므로 짝이 맞는다(SRD34). 나가기·상태 완료·Sustained 들어가기에서 빠진 event는 되살리지 않는다(Error와 Failed 멈춤으로 드러난다).

### 4.13 template 실행 마커

컴파일 끝에 셈한다(UE `UpdateRuntimeFlags` — UE는 로드 뒤, Rocks는 컴파일이 로드 때라 같은 때다. 3.8절 테이블의 "실행 마커는 SR1b"):

| 칸 | 셈 |
|---|---|
| 상태 `hasTickTasks` | 켜진 task 중 `ShouldCallTick()` |
| 상태 `hasTransitionTasks` | 켜진 task 중 `ShouldAffectTransitions()` |
| 상태 `cachedRequestTick` | 켜진 task 중 `ConsideredForScheduling()`이고 (`ShouldCallTick()` 또는 `ShouldAffectTransitions()`) — 소비는 SR3 일정 tick |
| template `hasGlobalTickTasks`·`hasGlobalTransitionTasks`·`cachedRequestGlobalTick` | 전역 task로 같은 셈 |
| 상태 `enterConditionScope`·전환 `conditionScope` | 평가 범위 condition의 `{ size, alignment }`(형식 크기·정렬을 차례로 정렬해 쌓은 합) |
| 실행 노드 `EvaluationScopeOffset()`(condition·consideration) | 그 목록 버퍼 안 offset(평가 범위 instance가 없으면 무효) |
| template `MaxEvaluationScope()` | 모든 목록 요구의 최대(Start가 버퍼를 이만큼 만든다) |

OnlyOnEvents 마커(`hasTickTasksOnlyOnEvents`·`cachedRequestTickOnlyOnEvents`)는 9.3·9.8절이다.

### 4.14 시험(SR1b)

새 fixture(`StateTreeTestFixtures` — 3.12절 모듈):
- `TestCallLog`(리플렉션 없는 C++ 기록부): 기록 `{ 노드 이름, 호출(EnterState·ExitState·StateCompleted·Tick·TriggerTransitions·TreeStart·TreeStop·TestCondition·ReentrantStart·ReentrantTick — 뒤 둘은 콜백 안에서 다시 부른 Start·Tick과 그 결과), changeType, 상태, run status, value(그때 instance 값) }` 최대 256개(넘치면 `Overflowed`). `Count(이름, 호출)`·`IndexOf`·순서 확인.
- `ProbeTask`(에셋 task): `enterResult`·`tickResult`·`ticksBeforeResult`(instance 값이 이 수를 넘을 때까지 Running 뒤 결과)·`shouldCallTick`·`shouldStateChangeOnReselect`·`shouldAffectTransitions`·`stopIn`(None·EnterState·Tick·ExitState·StateCompleted·TriggerTransitions — 그 콜백에서 `ctx.Stop(stopStatus)`)·`stopStatus`·`restartIn`(그 콜백에서 `ctx.Start()`·`ctx.Tick(0)`을 다시 부름)·instance `TestTaskInstanceData`(`value` — Tick마다 1 늘림)·`log`·`liveCounter`(native — 실행 노드 수).
- `ProbeCondition`: `result`·`stateChangeEvents`·`shouldStateChangeOnReselect`·instance(`value` — 평가마다 기본값인지 확인)·`allocatingInstance`(참이면 instance 형식이 `ProbeAllocatingInstanceData { value, Array<int32> payload }` — 복사가 allocator를 거쳐 평가 범위 instance 만들기 실패를 낸다)·`log`·`liveCounter`·`resultSource`(native — 있으면 평가 때 `result` 대신 읽는다).
- `ProbeEvaluator`: `log`·`liveCounter`·instance(`value` — Tick마다 1 늘림).

새 시험 파일 여섯(EngineTests — 공용 도움 `StateTreeExecTestSupport.h`):

| 시험 | 내용(UE 대응) |
|---|---|
| `StateTreeExec_StartStop` | 시작 경로 EnterState 순서(전역 → 뿌리 → 잎)·Changed, evaluator Tick(0), 이미 Running이면 Stop 뒤 시작, template 없음 Warning, 전역 task 결과(Succeeded·Failed·Stopped)로 시작 끝, 처음 선택 실패·들어가기 실패 Error, Stop 순서(잎 → 뿌리 → 전역 역순 → evaluator 역순)·결과·Unset 되돌림, 이미 멈춘 Stop, 전역·활성 자리가 template 기본값의 사본(0 아닌 기본값에서 Tick 값이 이어지고 실행 뒤 template 기본값은 그대로), 할당 실패를 차례로 낸 시작(전역·상태 자리·평가 범위 버퍼·condition instance — 들어간 것만 나가고 condition Enter·Exit 짝, instance 남지 않음, Error 횟수), 둘째 상태 자리 할당 실패 → 첫 상태 task·전역 ExitState와 Failed(Empty·Start·Stop_*·StopEnter*·Stop_ExternalStop·Stop_AlreadyStopped·Restart·Reentrant) |
| `StateTreeExec_DeferredStop` | 전역 task EnterState·Tick·ExitState, 상태 task EnterState·Tick·ExitState·StateCompleted, task TriggerTransitions에서 부른 Stop이 끝에서 처리됨, 갱신 중 Start·Tick Error(DeferredStop_*) |
| `StateTreeExec_Completion` | Any·All, 실패 우선, 완료 제외 task, 꺼진 task 중간, 빈 상태 자기 bit, 켜진 task 0개면 마지막 상태 Succeeded, mask 버퍼 경계, 전역 task 실패로 멈춤, 다시 들어갈 때 칸 초기화, 완료 제외 task의 EnterState 실패, 완료 제외 task만 있는 상태가 다시 들어갈 때 자기 bit가 지워짐(SRD31), Sustained 재진입의 reselect 거짓 task 칸이 결과에 들지 않음(TasksCompletion_* 전부 — AllAny·FailureTasks·StartGlobalFailureTasks·Status·ChildStateNotBlockedByNonCompletionTask_Base·_1Task_AddTask_All·_1Task_AddTask_Any·_1Task_SingleTask_All·_1Task_SingleTask_Any·_MultiTask_All·_MultiTask_Any·NonCompletionTaskReEntryResetsStatus·MixedEligibleTasks_All·IneligibleTaskEnterStateFail·Any_FailPriorityOverSucceeded·DisabledTaskInMiddle·EmptyState·MaskBufferBoundary) |
| `StateTreeExec_Selection` | TrySelectChildrenInOrder 순서·자식 없음, TryEnterState, 선택 방식 None·꺼진 상태 거부, enter condition·선행 검사 마커, 공통 조상 재평가 안 함, 완료된 소스 조상 실패 규칙, Changed·Sustained와 `shouldStateChangeOnReselect`, ForceChanged, ForceSustained가 Default 규칙에서 효과 없음(끝나지 않은 대상은 Sustained, 끝난 활성 대상은 Changed — UE 6116–6119·5546), TryFollowTransitions(우선순위·루프 Warning·서로 따라가는 두 상태의 사슬 루프(SRD33)·실패 되돌림·참인 전환 없음)(Sequence·Select·FailEnterState·FollowTransitions·InfiniteLoop) |
| `StateTreeExec_Transitions` | OnTick 우선순위·같은 우선순위는 잎 먼저, None 대상이 낮은 전환을 가림, Succeeded·Failed 대상, 완료 전환(Succeeded·Failed·Completed·Stopped 받기), 같은 상태의 [Normal → A, High → B]가 둘 다 참이면 B, 뿌리 되돌림 Debug와 실패 Warning(한 Tick 횟수 고정), 판정 반복 5(task TriggerTransitions 횟수), 뿌리 task 완료 + 완료 전환 없음 → 전역 ExitState(Sustained) → TreeStop → TreeStart → 전역 EnterState(Sustained) 순서, NextSelectableSibling fallback, 다른 뿌리 전환에서 전역 유지(전역 instance 값·전역 완료 칸 유지), 새 뿌리 상태에 task가 없을 때 Stop의 전역 ExitState, 새 뿌리 뒤 뿌리 되돌림이 첫 뿌리로 가는 새 뿌리 전환, task 처리기 순서(TransitionPriority·TransitionPriorityEnterState·TransitionNextSelectableState·RegularTransitions·TransitionToNone·TransitionTypes·Transition_DifferentRoot_GlobalTask) |
| `StateTreeExec_Conditions` | 식(들여쓰기·And·Or·마지막 항 들여쓰기 — LastConditionWithIndent, 두 단계를 한 번에 여는 항이 건너뛴 단계의 연산을 Copy로 보는 것), 단락 없음, Forced 값, 평가 범위 instance가 평가마다 기본값, 복사 실패 거짓, 상태 변화 event(Enter·Exit·StateCompleted, reselect 마커), 새 상태 Enter event 묶음 실패면 그 상태가 활성에 남지 않고 condition·task가 불리지 않음(SRD34) |
| `StateTreeExec_RuntimeFlags` | 4.13절 마커·평가 범위 요구·offset |

- 변이 확인(mutation)은 SR1a와 같은 도구로 4.4·4.8·4.9·4.10·4.11·4.12절의 비교·우선순위·역순 규칙마다 하나 이상 둔다.
- SR1a `StateTreeInstanceData_GlobalSlots`는 Start 시험으로 옮긴다(Initialize가 자리를 만들지 않는다 — SRD25).
- `InstanceDataOf`에 지금 노드가 아닌 노드를 넘기면 Fatal(죽음 시험이 없으면 계약 주석과 검토로 둔다).
- UE `TransitionReactivateTargetState`는 binding을 쓰므로 SR2 시험이다.
- SRD32(실패한 걷기의 `target` 되돌림)는 SR1b에서 결과로 보이지 않는다: fallback 형제는 늘 소스 뒤라 활성이 아니고(NextSelectableState·NextSelectableParent 대상은 소스·그 부모의 다음 형제), 새 상태 경로에서는 `target`이 Sustained 판정에 쓰이지 않는다. 연결 frame이 활성 형제를 대상으로 만들 수 있는 SR4가 시험한다. SR1b는 검토와 변이 확인으로 둔다.
- SR1b 데이터로 닿지 않아 검토로 두는 길: 완료된 상태를 못 찾은 완료 판정(4.11절 6 끝 — SR1c `FinishTask`로도 닿지 않는다, 5.7절), 완료 버퍼 수 상한(4.15절), 내부 오류 Fatal 셋(실행 중 빈 활성 상태 4.10절 3, 처리기 배열 넘침 4.11절 2, 평가 범위 버퍼 겹침 4.3절).

### 4.15 컴파일과 SR1a 변경

- 실행 노드 함수 모양(4.2절)과 condition `shouldStateChangeOnReselect_`.
- 컴파일 끝의 실행 마커(4.13절)와 template 상태 이름(`StateName(handle)` — 에셋 `name`, 비면 객체 이름. 로그용). frame `numberOfTasksStatusMasks` > 9는 내부 오류 검사(`static_assert(1 + StateTreeMaxActiveStates == StateTreeMaxTasksStatusMasks)`와 컴파일 검사 — 데이터로 닿을 수 없는 값이라 Error 문구 `State Tree ({Asset}) needs more than {Limit} completion masks`와 `CapacityExceeded`).
- `StateTreeInstanceData::Initialize`가 전역 자리를 만들지 않는다(4.3절). 3.8절 문장을 고친다.

### 4.16 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD22 | SR1b는 frame 하나만 둔다. 다른 맨 위 뿌리로 가는 전환은 frame 뿌리만 바꾸고 전역 노드·전역 자리·전역 완료 칸을 둔다 | UE 결과(시험 `GlobalTasksShouldStay`)와 같다. UE는 새 뿌리 frame이 `bHaveEntered`를 넘겨받아 전역을 멈추지 않지만 전역 instance는 기본값으로 다시 만들고(들어가기 없이) 선택이 실패해도 앞 frame의 `bHaveEntered`를 지운다 — 우연한 동작이라 들이지 않는다. UE 새 frame은 완료 칸도 새로 만들고(975 — 전역 완료 칸 0) `ActiveNodeIndex`가 무효로 시작해 새 뿌리 상태에 task가 없으면 Stop 때 전역 `ExitState`가 빠진다(4650). Rocks는 전역 완료 칸·`activeNodeIndex`를 이어 받아 모두 멈춘다. UE 시험(`StateTreeTransitionTest.cpp:2586–2670`)은 전역 ExitState가 없음과 Stop 순서만 본다. 여러 frame은 SR4가 시험과 함께 넣는다(쓰이지 않는 반복은 시험할 수 없다) |
| SRD23 | 선택 규칙은 UE Default(`CompletedTransitionStatesCreateNewStates` + `CompletedStateBeforeTransitionSourceFailsTransition`) 고정, 전환 `changeTypeTargetStateRule`만 적용한다 | 5.8 CVar 기본이 Default다. SR4e부터는 스키마가 정한다(10.12절) |
| SRD24 | 노드 함수는 `StateTreeExecutionContext&`를 받고 instance는 문맥 `InstanceDataOf`·`InstanceDataAs<T>`로 읽는다. 형식이 틀리면 Fatal | UE `Context.GetInstanceData(*this)`와 같은 길. 형식 오류는 노드 코드의 계약 위반이라 조용한 nullptr로 숨기지 않는다 |
| SRD25 | 전역 자리는 Start가 만들고 frame이 사라질 때 소멸한다. `Initialize`는 template만 쥔다 | UE도 Start가 만들고 Stop이 `Reset`한다. 시작 전·멈춘 뒤 전역 instance가 없다 |
| SRD26 | 실행 중 할당·복사 실패는 Error 로그 뒤 `requestedStop` = 우선순위(·, Failed)다. 들어가기는 결과 Failed로 경로 반복을 끝내고, condition 목록은 거짓이다. Start의 frame 만들기(4.5절 4)만 그 자리에서 Failed다 — 그 뒤의 실패는 Start·Tick 끝의 `Stop(Failed)`가 들어간 것을 나가게 한다 | UE는 할당 실패가 없다(crash). Rocks는 결과로 돌려 조용히 잘못된 상태로 가지 않게 한다(SRD8) |
| SRD27 | 평가 범위 condition instance는 instance data의 버퍼 하나에 목록마다 만들고 지운다. 버퍼 크기는 template 최대 요구 | UE `alloca`와 같은 수명. Tick마다 할당하지 않는다. 평가는 중첩되지 않는다 — 버퍼 사용 중 마커로 겹침을 Fatal로 막는다(4.3절). 겹침이 필요해지면(SR1c·SR3 콜백 안 요청) 그때 버퍼를 쌓는 방식으로 바꾼다 |
| SRD28 | 로그 수준: UE Log·Verbose → Debug, VeryVerbose → Trace, Warning·Error 그대로. 문구는 UE 문구를 Rocks 자리 표기로 | Rocks 수준 이름(Trace·Debug·Info·Warning·Error). UE `LogStateTree` 기본은 Warning이라 Log 줄이 기본에 보이지 않는다 — Debug가 같은 뜻 |
| SRD29 | 갱신 중 Start·Tick은 Error 뒤 Failed, Stop은 미룬다 | UE `ensure`(개발 빌드 assert, 출시 빌드 Failed)와 같은 결과를 늘 보이게 한다 |
| SRD30 | 완료 칸은 frame마다 버퍼 9개 고정(두 벌) | 깊이 상한으로 버퍼 수가 9를 넘지 않는다(4.4절). 실행 중 할당이 없다 |
| SRD32 | 실패한 선택 걷기는 넣은 상태와 함께 그 걷기가 정한 선택 `target`도 되돌린다 | UE는 `TargetState`를 한 번 정하면 실패해도 두어, 대상이 enter condition으로 실패한 뒤 fallback 형제가 골라지면 `target`이 선택에 없는 id를 가리킨다(형제가 활성 상태면 Sustained 재진입이 빠진다). 실패한 걷기의 흔적을 남기지 않는다 |
| SRD33 | TryFollowTransitions 루프 검사는 선택 결과와 함께 지금 펼치는 따라가기 사슬도 본다. 사슬 깊이는 16(`StateTreeMaxFollowDepth`)까지다 | UE는 따라간 선택이 결과를 비우고 새로 쌓아(`SelectedStates.Reset()` 8240) 바깥 follow 상태가 결과에 남지 않는다. 그래서 서로를 따라가는 두 형제(F → G → F)를 검사가 잡지 못해 재귀가 끝나지 않는다(stack 넘침). 사슬은 같은 상태를 두 번 펼치지 않게 하고, 깊이 상한은 서로 다른 follow 상태가 길게 이어질 때 stack을 묶는다 |
| SRD31 | 완료 칸 `ResetStatus`는 상태 mask가 덮는 bit 전체(task bit + 완료 제외일 때의 자기 bit)를 지운다 | UE는 task 수만큼만 지워 "켜진 task 0개" 길이 세운 자기 bit가 남고, 다시 들어간 같은 상태가 완료된 것처럼 보인다(UE 결함 — SRD21과 같은 고침) |
| SRD34 | 새 상태 들어가기에서 상태 변화 condition Enter 묶음의 평가 범위 instance 만들기가 실패하면 그 상태를 자리 실패와 같이 활성에서 빼고 결과 Failed다. 나가기·상태 완료·Sustained 들어가기 묶음 실패는 그 event만 빠진다 | UE는 할당 실패가 없다. 묶음 실패 뒤 상태를 활성에 두면 미룬 `Stop(Failed)`가 그 condition에 Enter 없는 Exit를 준다. 실패는 condition 호출 전에 나므로 상태를 빼면 condition·task 모두 짝이 맞는다. 나머지 묶음은 이미 들어간 상태라 빼면 task 짝이 깨지므로 event만 잃고 Error·Failed 멈춤으로 드러낸다 |

### 4.17 property binding 복사(SR2b3)

7.8절 시점 표를 이 장의 함수에 넣는다(개정 21). 입력 묶음은 노드 호출 바로 앞, 출력 묶음은 바로 뒤다. 실패 처리는 7.9절이다.

- 4.9절 1 들어가기: task마다 `activeNodeIndex`를 둔 뒤 호출 여부(reselect)와 상관없이 입력 복사(UE 3833–3837), `EnterState` 뒤 상태 칸의 남은 결과가 Failed가 아니면 출력 복사.
- 4.9절 2 나가기: frame 확인 뒤 처음에 전체 복사(UE `CopyAllBindingsOnActiveInstances(ExitState)` 3929) — evaluator, `ShouldCopyBoundPropertiesOnExitState`인 전역 task, 활성 상태를 뿌리부터 그 상태의 같은 마커 task. 모두 번호 ≤ `activeNodeIndex`이고 꺼진 task도 복사한다. task `ExitState`를 부른 뒤 출력 복사.
- 4.10절 1 전역 시작: evaluator `TreeStart`·전역 task `EnterState` 앞 입력, 뒤 출력(task는 남은 결과가 Failed가 아닐 때).
- 4.10절 2 전역 멈춤: 전역 task `ExitState`·evaluator `TreeStop` 뒤 출력. 전체 복사는 없다(나가기 처음의 것이 덮는다).
- 4.10절 3 tick: evaluator `Tick` 앞 입력·뒤 출력. 범위 tick은 tick하는 task만 `ShouldCopyBoundPropertiesOnTick`이면 앞 입력, 뒤 남은 결과가 Failed가 아니면 출력.
- 4.11절 4 task 처리기: `TriggerTransitions` 앞 입력.
- 4.12절 1: Evaluated condition의 `TestCondition` 앞 입력 — 묶음이 거짓이면 Warning 뒤 목록 거짓이고 남은 condition은 평가하지 않는다. 4.12절 3: event 호출 앞 입력(결과는 보지 않는다).
