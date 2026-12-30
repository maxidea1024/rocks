# StateTree — 5. 시작 인자·나눠 부르는 Tick·요청 API(SR1c)

[목차](README.ko.md)

## 5. 시작 인자·나눠 부르는 Tick·요청 API(SR1c)

UE 원본(`ST/` 약어는 README):
- 실행기: `ST/Private/StateTreeExecutionContext.cpp` — `GetSelectStartStateInfo`(258–293)·`Start(FStartParameters)`(1461–1673)·`TickPrelude`·`TickPostlude`·`Tick`·`TickUpdateTasks`·`TickTriggerTransitions`(1754–1873)·`RequestTransition`(2176–2244)·`FinishTask`(2246–2307)·`TriggerTransitions`의 요청 처리(5734–5800).
- 선언: `ST/Public/StateTreeExecutionContext.h` — `FStartParameters`(440–471)·`RequestTransition`(768–779)·`FinishTask`(787).
- 태그 찾기: `ST/Private/StateTree.cpp` `GetStateHandleFromGameplayTag`(100–149), `ST/Public/StateTree.h` `EStateGameplayTagQueryMethod`(213–222).
- 요청 대기열: `ST/Private/StateTreeInstanceData.cpp` `AddTransitionRequest`(581–592 — 상한 32).
- 시험: `StateTreeTestSuite/Private/StateTreeTest.cpp` `OverrideStartState`(2231)·`FinishTask`(1737), `StateTreeTransitionTest.cpp` `RequestTransition`(1062–1824).

### 5.1 범위

SR1c는 3.1절 테이블의 SR1c 줄이다. 4장 실행기 위에 다음을 더한다.

| 더하는 것 | 절 |
|---|---|
| 시작 인자: 태그로 시작 상태 지정(`StateTreeStartParameters`) | 5.2 |
| 태그 사전 문맥 인자 | 5.2 |
| 나눠 부르는 Tick(`TickUpdateTasks`·`TickTriggerTransitions`) | 5.3 |
| `RequestTransition`(바로 처리·대기열), 대기열 소비 | 5.4 |
| `FinishTask` | 5.5 |
| 지금 상태 마커 | 5.6 |

다음은 SR1c에 넣지 않고 아래 단계로 미룬다.

| 빠지는 것 | 단계 |
|---|---|
| `RandomSeed`와 실행 난수 stream | SR3b(9.11절) — 첫 소비자인 전환 지연의 편차와 함께 넣었다(SRD35·SRD66) |
| 초기 전역 매개변수(`InitialGlobalParameters`) | SR2c2(8.5절) |
| 실행 확장(`ExecutionExtension`) | 두지 않는다. 다음 tick 알림은 `StateTreeTickScheduler`(9장), 사건은 `StateTreeDebugObserver`(14.2절)가 한다 |
| 공유 event 대기열(`SharedEventQueue`), 다음 Tick 예약(`ScheduleNextTick`), task 완료 dispatcher, 약한 문맥의 비동기 요청·끝내기 | SR3 |

### 5.2 시작 인자

`StateTree/Execution/`의 `StateTreeStateTagMatch.h`·`StateTreeStartStateOverride.h`·`StateTreeStartParameters.h`(클래스당 파일 — 개정 15. UE `FStartParameters` 중 SR1c 칸):

| 형식 | 칸 | 뜻 |
|---|---|---|
| `StateTreeStateTagMatch`(enum) | `Includes`·`MatchesExact` | UE `EStateGameplayTagQueryMethod`. Includes는 상태 태그가 찾는 태그와 같거나 그 하위 태그면 맞는다. MatchesExact는 같은 태그만 맞는다 |
| `StateTreeStartStateOverride` | `tags::Tag tag`, `StateTreeStateTagMatch match = MatchesExact` | UE `FStateToSelectOverrideArgs` |
| `StateTreeStartParameters` | `Optional<StateTreeStartStateOverride> startState` | 비면 Root에서 시작한다 |
| | `const PropertyBag* globalParameters = nullptr`(SR2c2) | 이 실행의 전역 매개변수. 비면 template 기본값이다(8.5절) |

리플렉션 struct가 아니다. 실행 인자일 뿐 저장하지 않는다.

**문맥 API 추가**(4.2절 테이블):

| 함수 | 뜻 |
|---|---|
| `StateTreeExecutionContext(StateTreeInstanceData& data, const tags::TagDictionary* tags = nullptr) noexcept` | 태그 사전을 받는다(SRD6·SRD36). 컴포넌트는 `World::Tags()`를 넘긴다 |
| `StateTreeRunStatus Start(const StateTreeStartParameters& parameters) noexcept` | 아래 순서. `Start()`는 빈 인자로 부른다 |
| `StateTreeInstanceData& InstanceData() const noexcept` | 빌린 실행 상태(UE `GetMutableInstanceData`). 콜백이 같은 상태로 새 문맥을 만들 때 쓴다 — 새 문맥은 지금 노드·지금 상태 마커가 없다(5.6절, 개정 14) |

**태그로 시작 상태 찾기**(UE `GetStateHandleFromGameplayTag`): 맨 위 상태(형제 사슬 0, 1, …)를 대기열에 넣고 너비 우선으로 돈다. 자식은 `childrenBegin`부터 형제 순서로 넣는다. 처음 맞는 상태를 고른다. 꺼진 상태도 후보다(찾은 뒤 선택이 거부한다 — UE 그대로).
- MatchesExact: 상태 태그 `id`와 찾는 태그 `id`가 같고 비어 있지 않다(사전이 필요 없다 — Guid 비교).
- Includes: 사전으로 두 Guid를 `FindById`하고 `Matches(상태, 찾는 태그)`다. 사전에 없는 Guid는 맞지 않는다.
- 대기열 없이 깊이마다 상태 배열을 훑는다: 배열이 선순서라 한 깊이를 배열 순서로 훑은 순서가 너비 우선의 그 깊이 순서와 같다(개정 14 — 대기열 칸·할당이 없다).

**Start 순서 변경**(4.5절 4를 둘로 나눈다 — UE는 `InstanceData.Reset()`(1493) 뒤에 `GetSelectStartStateInfo`(1520)를 부른다):
- 4a: 실행 상태를 초기값으로 되돌리고 요청 대기열을 비운다.
- 4a 뒤에 시작 대상을 정한다. 실패해도 실행 상태는 시작 전(`RunStatus()` Unset·활성 없음·대기열 빔)이다:
  - `startState`가 비면 대상 = Root, frame 뿌리 = Root(4.5절 그대로).
  - 태그가 비었으면 아래 못 찾음과 같다(사전 판정보다 먼저 — 사전 없이도 안다. UE는 무효 태그면 곧바로 못 찾음이다 — 266).
  - Includes인데 사전이 없으면 Error `State Tree ({Asset}) needs a tag dictionary to match the start state tag ({Code})` 뒤 Failed. `{Code}`는 `NotReady`다(SRD6). Start는 run status만 돌려주므로 코드는 이 로그 문구로만 보인다. 시험은 이 Error 줄을 단언한다.
  - 찾지 못하면 Warning `State Tree ({Asset}) start state could not be found. The overriding state tag is either invalid or no state corresponds to that tag.` 뒤 Failed(UE 1522–1529).
  - 찾으면 대상 = 그 상태, frame 뿌리 = 그 상태에서 압축 부모(template 상태의 `parent`)를 따라 올라간 맨 위 상태다(UE 270–283 — compact `Parent`. 편집 부모가 아니다. Subtree 상태는 압축 부모가 없어 그 자신이 frame 뿌리다).
- 4b: frame을 만든다. `rootState` = 위 frame 뿌리. 만들기 실패는 4.5절 4 그대로다.
- 7의 선택 대상 = 위 대상이다. 들어가기 전환은 `{ targetState = frame 뿌리, currentRunStatus = Unset }`이다(UE 1599 — `InitFrameHandle.GetRootState()`).
- 그 뒤 실행은 4장 그대로다. 뿌리 되돌림(4.11절 6)은 UE 그대로 frame 뿌리가 아니라 `Root`(첫 맨 위 상태)로 간다(UE 6312·6316). frame 뿌리가 다르면 새 뿌리 전환(4.8절 6)이다.

### 5.3 나눠 부르는 Tick

| 함수 | 뜻 |
|---|---|
| `StateTreeRunStatus TickUpdateTasks(float deltaTime) noexcept` | prelude(4.7절 1) → task 갱신(4.7절 2) → postlude(4.7절 4) |
| `StateTreeRunStatus TickTriggerTransitions() noexcept` | prelude → 전환(4.7절 3) → postlude |

- `Tick` = prelude → 2 → 3 → postlude(4.7절 그대로)다. 셋은 prelude·postlude를 함께 쓴다.
- 두 함수를 차례로 부른 결과는 `Tick` 한 번과 같다. 다만 사이에서 미룬 Stop이 처리된다(두 postlude). UE RunParallel task가 이렇게 부른다.
- `TickTriggerTransitions`만 부르면 앞 갱신의 `lastTickStatus`·`hasPendingCompletedState`로 판정한다.

### 5.4 RequestTransition

**API**(UE `FStateTreeTransitionRequest`의 쓰는 쪽 칸):
- `struct StateTreeTransitionRequest { StateTreeStateHandle targetState; StateTreeTransitionPriority priority = Normal; StateTreeSelectionFallback fallback = None; }` — `StateTree/Execution/StateTreeTransitionRequest.h`. 리플렉션 struct가 아니다(UE는 USTRUCT지만 Rocks에서는 실행 인자일 뿐 저장·편집하지 않는다. task 칸으로 저장할 쓰임이 생기면 그때 리플렉션으로 올린다).
- 대기열 원소: `struct StateTreePendingTransitionRequest { uint32 sourceStateId; StateTreeTransitionRequest request; }` — `StateTree/Execution/StateTreePendingTransitionRequest.h`(공개 — 실행 상태 헤더가 고정 칸으로 가진다. 개정 14. UE `FStateTreeTransitionRequest`의 `SourceStateID`·`SourceFrameID` 칸 — frame id는 SR4).
- SR1b 내부 판정 결과 struct와 파일 이름을 `StateTreeRequestedTransition`(`Private/Execution/StateTreeRequestedTransition.h` — UE `FRequestTransitionResult`·`RequestedTransition`)으로 바꾼다. 공개 헤더와 파일 이름이 겹치지 않게 한다.
- `StateTreeActiveStates`에 `uint32 IdOf(StateTreeStateHandle state, uint32 tree) const noexcept`(실행 tree에서 뒤부터 찾은 같은 handle의 id, 없으면 0 — UE `IndexOfReverse(FStateTreeStateHandle)`·`FindStateID`)를 더한다(4.2절 줄).
- `void RequestTransition(const StateTreeTransitionRequest& request) noexcept`
- `void RequestTransition(StateTreeStateHandle target, StateTreeTransitionPriority priority = Normal, StateTreeSelectionFallback fallback = None) noexcept`

**처리 순서**(UE 2176–2239):
1. template이 없으면 Warning(4.5절 1) 뒤 끝.
2. **바로 처리**(전환 판정 중 — UE `bAllowDirectTransitions`): 실행 핵심이 판정 함수(4.11절 1–7) 전체 동안 바로 처리 마커를 둔다(UE `FAllowDirectTransitionsScope` 5748 — 처리기·상태 전환 condition·선택 enter condition·완료 전환·뿌리 되돌림 모두 안이다).
   - 평가 범위 버퍼가 쓰이는 중(condition·consideration·property function 콜백 안 — 목록이 비어 있지 않으면 평가 동안 늘 잡힌다)이면 Error `State Tree ({Asset}) can't request a transition while conditions, considerations or property functions are evaluated` 뒤 무시한다(SRD37).
   - 아니면 Debug `Request transition to '{Target}' at priority {Priority}` 뒤 4.11절 5의 요청을 한다. 소스 = 지금 상태(5.6절)의 활성 id(`IdOf`)다. 지금 상태가 없으면(전역 task) 전역 처리기와 같이 frame 뿌리까지다(UE `SelectState` 6708–6725). fallback은 인자 값, 변화 규칙은 Default다(UE 2200 `FTransitionArguments{Priority, Fallback}`).
   - 바로 처리 요청은 판정 안의 다른 요청과 같은 우선순위 규칙을 따른다. 뒤 처리기의 더 높은 우선순위 전환이 덮어쓴다.
3. **대기열**(판정 밖):
   - frame이 없으면 Warning `State Tree ({Asset}) can't request a transition without an active frame. Start() must be called before requesting a transition.` 뒤 끝. Start가 첫 상태를 활성에 넣기 전(전역 task 들어가기·처음 선택의 condition)도 frame 없음이다 — UE는 init frame을 임시 frame으로 두고 상태 들어가기(3705)에서야 활성 frame에 넣는다(2236–2240). frame에 "활성 목록에 있음" 마커(`StateTreeExecutionFrame::listed` — 들어가기 처음에 참, frame을 만들거나 없애면 거짓)를 둔다.
   - frame은 있는데 활성 상태가 없으면 Warning `State Tree ({Asset}) can't request a transition without an active state. Start() must be called before requesting a transition.` 뒤 끝(UE 2213 — 같은 뿌리 재선택에서 전역을 Sustained로 다시 시작하는 동안, 4.9절 2).
   - 소스 id = 지금 상태가 활성에 있으면 그 id(`IdOf` — UE 2229), 아니면 첫 활성 상태(뿌리) id다(UE 2230). 문맥 밖 호출(게임 코드)과 콜백 안에서 새로 만든 다른 문맥은 지금 상태가 없어 뿌리다.
   - 대기열이 차 있으면(32 — `StateTreeMaxPendingTransitionRequests`, UE `MaxPendingTransitionRequests`) Error `State Tree ({Asset}) has too many transition requests ({Count} pending). Dropping request.` 뒤 버린다.
   - 아니면 Debug(2와 같은 문구) 뒤 `{ 소스 id, 대상, 우선순위, fallback }`을 넣는다.
4. **대기열 소비**: 4.11절 1(요청 지우기) 바로 뒤에 대기열을 넣은 순서대로 본다(UE 5781–5797).
   - 소스 id가 활성에 남아 있으면 4.11절 5의 요청을 한다(우선순위 비교 포함). 소스 경로 = 활성 경로의 그 id까지다.
   - 남아 있지 않으면 건너뛴다(로그 없음 — UE 그대로).
   - 그 뒤 대기열을 비운다(성공 여부와 상관없이 — UE 5799–5802).
   - 소비 중 선택 condition이 콜백 안에서 새로 만든 문맥으로 넣은 요청(대기열 끝에 붙음)은 비우지 않고 앞으로 당겨 다음 판정에서 처리한다(SRD40 — 개정 15).
- 대기열은 instance data의 고정 칸(SRD38)이다. 실행 상태를 초기값으로 되돌릴 때(Start 4a·Stop 5) 함께 비운다.
- 한 Tick의 판정 반복(4.7절 3)은 매 반복 처음에 대기열을 소비한다. 들어가기 콜백이 넣은 요청은 같은 Tick의 다음 반복이 있으면 거기서, 없으면 다음 Tick에서 처리된다(UE 그대로).
- 판정 밖 콜백의 갈래: Start의 처음 선택 condition·전역 task 들어가기는 frame 없음 Warning으로 버려진다. 상태 task 들어가기는 대기열로 가고 소스는 그 상태다(UE도 상태를 넣은 뒤(3772) task를 부른다). 나가는 상태의 ExitState가 넣은 요청은 소비 때 소스가 빠져 무시된다.

### 5.5 FinishTask

**API**: `void FinishTask(const StateTreeRuntimeTask& task, StateTreeFinishTaskType type) noexcept`(UE 2246–2307).

1. template이 없으면 Warning 뒤 끝.
2. task가 지금 콜백 중인 노드가 아니면 Error `State Tree ({Asset}) FinishTask was called for task '{Node}' that is not being processed` 뒤 무시한다(UE `ensure` — SRD39).
3. 상태 값 = Succeeded면 Succeeded, Failed면 Failed(UE `CastToTaskStatus`).
4. 지금 상태(5.6절)가 있으면 그 상태 완료 칸 view로 `SetStatusWithPriority(task 번호 − 상태 task 시작, 상태 값)`를 하고 `hasPendingCompletedState` |= 그 view `IsCompleted()`다.
5. 지금 상태가 없으면(전역 task) 전역 완료 칸 view로 같은 일을 한다(task 번호 − 전역 task 시작).

- task 콜백(EnterState·ExitState·StateCompleted·Tick·TriggerTransitions) 안에서만 뜻이 있다.
- 칸은 높은 값만 덮어쓴다(4.4절). 그래서 콜백이 뒤이어 Running을 돌려줘도 끝낸 값이 남는다.
  - Tick 안이면 같은 Tick의 결과 모으기(4.10절 3)가 상태를 끝난 것으로 본다.
  - EnterState 안이면 그 task 결과(4.9절 1의 남은 값)가 끝낸 값이다.
  - TriggerTransitions 안이면 `hasPendingCompletedState`가 서서, 같은 판정의 완료 전환(4.11절 6)이 처리한다.
- 완료 제외 task(`considerForCompletion` 거짓)는 칸만 바뀌고 mask 밖이라 완료에 들지 않는다(UE 그대로).
- 나가는 상태의 ExitState 안에서 끝내도 그 상태는 곧 빠진다. 다시 들어간 같은 상태는 칸이 초기화된다(4.9절 1 — UE 시험 "finish in exit state").
- Sustained로 남는 상태의 ExitState(reselect 마커 참)에서 끝내면 칸이 초기화되지 않는다(Sustained 들어가기는 `ResetStatus`를 하지 않는다 — 4.9절 1). Sustained 들어가기가 그 task EnterState를 다시 부르면 칸에 남은 끝낸 값이 들어가기 결과가 되어 같은 Tick의 다음 판정 반복이 완료 전환을 한다(UE 그대로 — 개정 14 정정).

### 5.6 지금 상태 마커

UE `CurrentlyProcessedState`(`FCurrentlyProcessedStateScope`): 실행 핵심이 상태에 속한 노드를 부르기 전에 문맥에 "지금 상태"(handle)를 두고, 부른 뒤 되돌린다(4.3절 "지금 노드"와 같은 범위 — `CurrentNodeRestore`를 넓힌다).
- 상태 task(들어가기·나가기·상태 완료·tick — UE 3785·4012·4121·4813)와 상태 변화 condition: 그 상태.
- condition 목록 평가(enter condition·전환 condition — UE `TestAllConditionsInternal` 5069): 목록을 가진 상태. 선택 걷기의 enter condition은 평가하는 상태다.
- 전환 처리기(UE 5950): task 처리기는 그 task의 상태, 전역 task 처리기는 무효. 완료 전환(6242)은 보는 상태, 뿌리 되돌림(6312)은 `Root` handle이다(frame 뿌리가 둘째 맨 위 상태면 활성에 없는 handle이다. 이 범위에서는 condition만 불려 차이가 보이지 않는다).
- 전역 노드(evaluator·전역 task의 시작·멈춤·tick)는 무효다.
- 지금 노드·지금 상태 마커와 바로 처리 마커는 콜백이 받은 문맥에만 있다(문맥이 호출 중 실행 핵심을 가리킨다). 바로 처리 요청, 대기열 소스(지금 상태), `FinishTask`(지금 노드·지금 상태)가 모두 이 마커를 읽는다. 콜백 안에서 새로 만든 다른 문맥은 마커가 없어 `RequestTransition`은 대기열(소스 뿌리)로 가고 `FinishTask`는 지금 노드 아님 Error(SRD39)다.

### 5.7 시험(SR1c)

**fixture 추가**(`StateTreeTestFixtures`):
- `ProbeTask`:
  - `finishIn`(None·EnterState·Tick·ExitState·StateCompleted·TriggerTransitions — 그 콜백에서 `ctx.FinishTask(*this, finishType)`), `finishType`, `finishTwice`·`finishSecondType`(이어서 둘째 값으로 한 번 더).
  - `requestIn`(같은 값 — 그 콜백에서 `ctx.RequestTransition`), `requestTarget`(native `StateTreeStateHandle` — 시험이 컴파일 뒤 넣는다), `requestPriority`, `requestFallback`, `requestCount`(한 콜백에서 부르는 횟수 — 대기열 상한 시험).
  - `freshContext`(끝내기·요청을 콜백 안에서 `ctx.InstanceData()`로 새로 만든 문맥으로 부름), native `publishSelf`(실행 노드 주소를 내보냄)·`finishOther`(그 task를 끝냄 — 지금 노드 아님 시험), `restartSplit`(`restartIn`에서 나눠 부르는 Tick 둘을 부름 — 갱신 중 호출 시험).
- `TestCallRecord::target`: 들어가기·나가기 전환의 `targetState`(들어가기 전환 대상 시험).
- `ProbeCondition`: `requestInTest`(TestCondition에서 `ctx.RequestTransition` — 바로 처리 거부 시험), `requestFresh`(그 요청을 새로 만든 문맥으로 — 소비 중 넣은 요청 시험, SRD40).
- `TestCallLog::Truncate`(앞 기록만 남김 — 시험 끝 Stop의 기록을 버림).
- `TestCallLog`에 `FinishTask`·`RequestTransition` 기록은 두지 않는다. 결과(활성 경로·콜백 순서·로그)로 본다.

**새 시험 파일 넷**(EngineTests):

| 시험 | 내용(UE 대응) |
|---|---|
| `StateTreeExec_StartParameters` | 인자 없음 → Root, 가운데 상태 태그 → 경로와 그 아래 자식 선택, 잎 태그, 둘째 맨 위 상태 태그 → frame 뿌리가 바뀜(뿌리 되돌림은 Root로 가는 새 뿌리 전환), 같은 태그가 둘이면 너비 우선의 얕은 쪽, Includes(사전 — 부모 태그로 하위 태그 상태를 찾음), Includes 음성(하위 태그로 부모 태그 상태를 못 찾음, 사전에 없는 Guid), Includes 사전 없음 Error(`NotReady` 문구)·Failed, 빈 태그는 사전 없음보다 먼저 못 찾음 Warning, 완료로 끝난 실행 뒤 못 찾음·사전 없음 → Failed·`RunStatus()` Unset·활성 없음, 꺼진 상태 태그 → 처음 선택 실패 Error, 들어가기 전환 `targetState`가 frame 뿌리, Running 중 인자 시작 → 먼저 Stop, 인자 시작 실패 뒤 `Start()` 성공(OverrideStartState) |
| `StateTreeExec_SplitTick` | `TickUpdateTasks`만: task tick·완료가 되지만 전환 없음. 이어서 `TickTriggerTransitions`: 전환. 둘의 결과가 `Tick` 한 번과 같은 기록. `TickTriggerTransitions`만 반복: task tick 없음. 바깥에서 넣은 요청을 `TickTriggerTransitions` 하나로 소비. 각 함수 안 콜백의 Stop이 그 postlude에서 처리됨, 갱신 중 호출 Error·Failed, Running 아님 → 그 상태 |
| `StateTreeExec_RequestTransition` | UE RequestTransition의 Default 규칙 경우 전부(D→E 새 자식, 끝난 D에서 D→E, 끝난 B 위에서 D→E 실패, B→I 형제, B→C 재선택 Sustained, C→B, B→X, B→B, B→P 다른 뿌리 — 소스는 task 상태). 대기열: 바깥 문맥 요청 → 소스 뿌리, 콜백 안에서 새로 만든 문맥 요청 → 소스 뿌리, 들어가기 콜백 요청이 같은 Tick의 다음 반복에서 처리, 나가는 상태 ExitState 요청은 소스가 빠져 무시, 소스 상태가 Changed로 다시 들어가 새 id가 된 뒤 소비 → 무시, 같은 우선순위 두 요청은 먼저 넣은 것, 여러 요청 중 높은 우선순위, 32 넘침 Error와 앞 32개 유지, Stop·Start가 대기열을 비움. 바로 처리: task TriggerTransitions(같은 판정 안 우선순위로 덮임·덮음), 전역 task TriggerTransitions → 소스 frame 뿌리, 대상 Succeeded·Failed(완료 전환)·None(더 낮은 전환을 가림). 거부: 상태 처리기 전환 condition 안과 선택 enter condition 안 바로 처리 각각 Error·무시(SRD37), Start의 전역 task 들어가기·처음 선택 condition 안 → frame 없음 Warning, 같은 뿌리 재선택의 전역 재시작(전역 task 들어가기) 안 → 활성 없음 Warning, Tick이 완료로 끝난 뒤 요청 → frame 없음 Warning |
| `StateTreeExec_FinishTask` | Tick 안 끝냄 → 완료 전환(실패하면 뿌리 되돌림으로 새 상태), 두 번 끝냄 결과 같음, ExitState 안 끝냄이 다시 닫지 않음(FinishTask 세 경우), EnterState 안 끝냄 → 들어가기 결과, TriggerTransitions 안 끝냄 → 같은 판정 완료 전환, StateCompleted 안 끝냄, Failed 끝냄, 한 콜백에서 Succeeded 뒤 Failed → Failed·Failed 뒤 Succeeded → Failed, 완료 제외 task 끝냄 → 상태 Running 유지, Sustained로 남는 상태의 ExitState 끝냄 → 다음 Tick에 완료, 전역 task Tick 안 끝냄 → tree 멈춤, 전역 task Start EnterState 안 끝냄 → Start 결과, 지금 노드가 아닌 task·콜백 안에서 새로 만든 문맥의 끝냄 → Error·무시(SRD39) |

- 리뷰 반영 시험(개정 15): 대기열 소비가 전환 처리기 앞(같은 우선순위 상태 전환보다 요청이 남음), 소비 중 새 문맥 요청이 다음 판정에서 처리(SRD40), 전역 task 처리기 소스가 뿌리(끝난 B 아래 대상이 성공), 가운데 상태 task의 대기열 소스가 그 상태, fallback NextSelectableSibling 전달(바로 처리·대기열), FinishTask 칸 번호(둘째 상태 task, evaluator 뒤 둘째 전역 task — Succeeded·Failed), Includes의 같은 태그.
- 변이 확인은 5.2(너비 우선 순서·frame 뿌리)·5.4(소스 id·소비 조건·상한·바로 처리 조건)·5.5(상태·전역 갈래·`hasPendingCompletedState` 합) 규칙마다 하나 이상 둔다.
- 4.14절의 검토 항목 "완료된 상태를 못 찾은 완료 판정"은 FinishTask로도 닿지 않는다. `hasPendingCompletedState`를 세우는 길은 모두 완료된 상태나 전역 칸을 함께 만든다. 검토로 남긴다.

### 5.8 앞 장 변경

- 3.1절 테이블 SR1c 줄: `RandomSeed`를 SR3으로 옮긴다(SRD35).
- 3.8절 `NeedsTagDictionary()` 줄: 시작 태그는 template이 아니라 Start 인자라 컴파일이 알 수 없다. 이 마커는 SR3(event 조건·필요 event·태그 condition)이 켠다(SRD36).
- 4.1절 테이블 SR1c 줄: 초기 전역 매개변수는 SR2, `RandomSeed`는 SR3.
- 4.2절: 문맥 생성자 인자, `Start(parameters)`, 나눠 부르는 Tick, 요청 API(이 장).
- 4.3절 평가 범위 문단과 SRD27: 바로 처리 요청이 condition 콜백에서 막히므로(SRD37) SR1c에서도 평가가 겹치지 않는다. 버퍼 하나를 유지한다.
- 4.11절: 판정 함수 전체(1–7) 동안 바로 처리 마커(UE 5748). 1: 요청 지우기 뒤 대기열 소비(5.4절 4). 4의 task 처리기 `TriggerTransitions`에서 요청 API를 쓸 수 있다.
- 4.11절 6 끝과 4.14절 검토 항목: "완료된 상태를 못 찾은 완료 판정"은 `FinishTask`로도 닿지 않는다(5.7절 끝).
- Subtree 안의 태그로 시작하면 그 Subtree가 frame 뿌리다(UE OverrideStartState Tag3 — 압축 부모를 따른다. `StateTreeLinked_StartInSubtree`).
- 실행 상태: frame `listed` 마커(5.4절 3), 요청 대기열(SRD38).
- 4.2절: 문맥 `InstanceData()`(UE `GetMutableInstanceData` — 콜백이 같은 상태로 다른 문맥을 만들 때. 개정 14).

### 5.9 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD35 | `RandomSeed`와 실행 난수 stream은 SR3에서 첫 소비자(전환 지연 편차)와 함께 넣는다. 기본 seed는 고정 상수다(시각 기반 초기화 없음) | SR1c에는 난수를 읽는 곳이 없어 시험할 수 없는 칸이 된다. Rocks `RandomStream`은 시각 초기화를 두지 않고 BT도 고정 기본 seed다(`DefaultBehaviorTreeRandomSeed`). UE는 seed가 없으면 `FPlatformTime::Cycles()`다. 상수 하나면 같은 template의 모든 instance가 같은 난수 순서로 움직이므로, SR3 설계는 seed를 주지 않을 때 고정 상수에 instance·소유자 id를 섞어 instance마다 결정적으로 다르게 하는 안을 권장안으로 다룬다(결과는 SRD66) |
| SRD36 | 태그 사전은 실행 문맥 생성자 인자다. 시작 태그 MatchesExact는 Guid 비교라 사전 없이 되고, Includes는 사전이 없으면 `NotReady` Error·Failed다. template `NeedsTagDictionary`는 SR3이 켠다 | 시작 태그는 Start 인자라 컴파일이 알 수 없다. 계층 판정이 조용히 거짓이 되지 않게 시작에서 막는다(SRD6과 같은 결과) |
| SRD37 | 전환 판정 중 condition 콜백(평가 범위 버퍼 사용 중)에서 부른 `RequestTransition`은 Error 뒤 무시한다 | UE는 바로 처리하며 선택이 condition을 다시 평가한다(`alloca`라 겹쳐도 된다). Rocks는 버퍼 하나라 겹치면 instance를 덮어쓴다. condition이 전환을 요청하는 쓰임은 UE 노드에 없고, 대기열로 바꾸면 처리 시점이 조용히 달라진다. 필요해지면 SRD27대로 버퍼를 쌓는 방식으로 바꾼다 |
| SRD38 | 요청 대기열은 instance data의 고정 칸 32개다. 넘치면 Error 뒤 새 요청을 버린다 | UE 상한·문구와 같다. 요청 때 할당하지 않아 할당 실패 길이 없다 |
| SRD39 | `FinishTask`의 계약 위반(지금 콜백 중인 노드가 아닌 task — 콜백 안에서 새로 만든 문맥 포함)은 Error 뒤 무시다. `InstanceDataOf`의 Fatal(SRD24)과 다르다 | UE가 `FinishTask`는 `ensure`, `GetInstanceData`는 `check`다. SRD29와 같이 `ensure`는 Error로 늘 보이게 한다 |
| SRD40 | 대기열 소비 중 넣은 요청(선택 condition이 콜백 안에서 새로 만든 문맥으로 — 그 문맥은 마커가 없어 대기열로 간다)은 소비가 끝날 때 앞으로 당겨 남기고 다음 판정에서 처리한다 | UE는 대기열을 도는 중에 추가해 정의되지 않은 동작이다. 비우면 요청이 로그 없이 사라진다(조용한 대체 금지). 판정 뒤에 넣은 요청과 같은 규칙(다음 판정)이 된다 |
