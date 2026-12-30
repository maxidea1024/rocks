# StateTree — 14. 실행 기록과 디버거(SR8)

[목차](README.ko.md)

## 14. 실행 기록과 디버거(SR8)

도는 StateTree가 무엇을 했는지 남기고 다시 본다. UE `ST/Public/Debugger/`의 trace(`StateTreeTrace`), 분석(`StateTreeTraceProvider`), 디버거(`FStateTreeDebugger`), 콜백(`UE::StateTree::Debug`), 실행 중 검증(`FRuntimeValidation`)에 해당한다. 보여 주는 화면은 Strata의 StateTree 편집기가 만들고, World에 그리는 디버그 표시는 CR23(렌더 RS13)이다.

### 14.1 나눔

| 단계 | 내용 | 절 |
|---|---|---|
| SR8a | 실행기가 내는 사건 `StateTreeDebugEvent`, 받는 쪽 `StateTreeDebugObserver`, 실행 중 검증 | 14.2–14.4 |
| SR8b | trace 채널에 쓰는 기록기와 파일을 읽는 분석 | 14.5·14.6 |
| SR8c | 디버거 모델: 시간 이동, 상태 변화로 건너뛰기, 중단점. World에서 바로 받기 | 14.7 |

### 14.2 사건과 관찰자(SR8a)

UE는 실행기의 같은 자리에서 trace 매크로와 delegate를 따로 부른다. Rocks의 실행기는 사건 하나를 만들어 관찰자 하나에 준다. trace 기록기, World의 디버거, 검증이 모두 관찰자다(SRD138).

```cpp
class StateTreeDebugObserver {
public:
    // tree를 돌리는 스레드에서, 실행기 안에서 불린다. event가 가리키는 것은 호출 동안만 산다.
    // 읽기만 한다: 이 안에서 그 tree를 돌리거나 멈추거나 event를 보내거나 관찰자를 바꾸지 않는다.
    virtual void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept = 0;
};

data.SetDebugObserver(&observer);   // 없애려면 nullptr. data보다 오래 산다.
data.SetDebugWorldTime(seconds);    // 뒤 사건에 실을 World 시각. 부르는 쪽이 갱신 전에 둔다.
```

- 관찰자는 instance data마다 하나다. tick 예약기(`SetTickScheduler`)와 같은 자리다. 여럿이 들으려면 나누어 주는 관찰자를 둔다(14.7절의 World subsystem). UE의 전역 delegate와 달리 다른 World의 tree가 섞이지 않고 잠금이 없다.
- 병렬 tree(11.17절)의 사건은 host의 관찰자가 받는다. 사건의 instance 번호는 병렬 tree 자신의 것이고 host의 번호를 함께 싣는다.
- 관찰자가 없으면 자리마다 드는 것은 함수 호출 하나와 분기 하나다. 사건을 만들지 않는다.
- 도는 중에 건 관찰자는 다음 사건 앞에 `Instance`의 `Push`와 지금 활성 경로를 먼저 받는다. 같은 관찰자를 다시 걸어도 그렇다. 도는 tree의 data를 `Initialize`나 `Reset`으로 비우면 `Pop`은 없다.
- Release 구성에서는 알리는 함수가 바로 돌아온다(`StateTreeDebugEnabled`)(UE `WITH_STATETREE_DEBUG`·`WITH_STATETREE_TRACE`). 부르는 자리와 공개 형식은 남고 관찰자는 불리지 않는다.

`StateTreeDebugEvent`의 칸:

| 칸 | 내용 |
|---|---|
| `kind` | 아래 표의 종류 |
| `type` | `StateTreeDebugEventType`(UE `EStateTreeTraceEventType` — `Entering`·`Entered`·`Exiting`·`Exited`·`Push`·`Pop`·`Selected`·`Completed`·`Ticked`·`Passed`·`Failed`·`ForcedSuccess`·`ForcedFailure`·`InternalForcedFailure`·`Requesting`·`Evaluating`·`Applying`·`TreeStarted`·`TreeStopped`). 전환을 적용하는 것은 UE에서 `OnTransition`이다 |
| `instance`·`host` | 실행의 번호와, 이 실행을 노드로 돌리는 실행의 번호. process 안에서 Start마다 새로 준다 |
| `templ` | 번호들이 속한 에셋의 template. 부른 에셋 안이면 그 에셋의 것 |
| `state`·`target`·`node`·`transition` | 번호. 쓰지 않는 것은 무효. 에셋의 전환이 아닌 요청(노드나 밖의 요청, 완료 뒤 뿌리로 돌아가기)은 `transition`이 무효다 |
| `phase`·`status`·`priority`·`score`·`event` | 단계, 결과, 전환 우선순위, utility 점수, 보내거나 소비한 event |
| `instanceType`·`instanceValue` | 노드 instance의 형식과 주소. 평가하지 않은 condition과 instance 없는 노드는 비어 있다 |
| `data` | 사건을 낸 실행의 instance data. 활성 경로는 `ExecutionState().activeStates`에서 읽는다 |
| `worldTime`·`owner` | `SetDebugWorldTime`의 값과 시작할 때의 주인 |

| 종류 | 때 |
|---|---|
| `Instance` | Start가 frame을 만든 뒤 `Push`, 멈춘 뒤 `Pop` |
| `Phase` | 단계의 시작과 끝. 단계는 UE `EStateTreeUpdatePhase`와 같은 목록이다(StartTree, StopTree, StartGlobalTasks, StopGlobalTasks, TickStateTree, TickTransitions, TriggerTransitions, ApplyTransitions, TickingGlobalTasks, TickingTasks, EnterStates, ExitStates, StateCompleted, StateSelection, TrySelectBehavior, EnterConditions, TransitionConditions, EvaluateUtility) |
| `State` | 들어가기 앞뒤, 나가기 앞뒤, 완료, 선택의 끝(잎)으로 골라짐(`Selected`). 자리를 만들지 못했거나 들어가지 못한 상태는 `Entered`가 없다 |
| `Task` | 들어감, 나감, tick 결과(끝났으면 `Completed`, 아니면 `Ticked`), 전환 판정(`Evaluating`) |
| `Evaluator` | tree 시작, tick, tree 멈춤 |
| `Condition` | 평가 결과. 강제한 것과 입력을 읽지 못한 것을 나눈다 |
| `ConditionChange` | 상태 변화 콜백(UE `OnConditionEnterState`·`ExitState`·`StateCompleted`) |
| `Transition` | condition을 보기 전(`Evaluating`), 받아들인 요청(`Requesting`), 상태를 나가기 전(`Applying`). 뒤의 높은 우선순위가 바꾼 요청은 `Applying`이 없다 |
| `Utility` | 상태의 점수(UE `OnStateUtilityEvaluated`) |
| `EventSent`·`EventConsumed` | 도는 tree에 넣은 event와 소비해 뺀 event. 쓰이지 않고 비워진 것은 내지 않는다 |
| `ActiveStates` | 들어가기가 끝난 뒤와 멈춘 뒤(빈 경로) |

- `Requesting`은 상태를 고르는 데 성공한 요청만 낸다. 대상이 없는(`None`) 요청과, 연결된 하위 트리나 에셋을 끝내는 요청은 뒤에 `Applying`이 없다.
- 기한이 지난 지연 전환은 condition을 다시 보지 않으므로 `Evaluating`이 없다.
- `ConditionChange`의 완료(`StateCompleted`)는 UE에 해당하는 trace 사건이 없다.
- UE의 `OnTickTask`처럼 노드의 tick 직전에 알리는 콜백은 두지 않는다. 같은 자리에 상태가 있는 단계의 `Push`가 있고, 노드에서 멈추려면 C++ 디버거를 쓴다. tick 뒤의 사건은 결과와 바뀐 instance를 함께 준다. 전환 판정(`Evaluating`)만 UE처럼 노드의 `TriggerTransitions`를 부르기 전에 낸다.
- UE의 상태 `Push`·`Pop` 사건은 따로 없다. 상태의 task tick과 전환 판정은 상태를 가진 단계 범위(`TickingTasks`·`TriggerTransitions`의 `state`)가 나타낸다.
- 글(UE `TRACE_STATETREE_LOG_EVENT`)은 사건으로 내지 않는다. 같은 글이 `LogStateTree`에 있고 trace의 `log` 채널에 시각과 함께 남는다. 디버거는 시각으로 맞춰 보여 준다(SRD139).

### 14.3 단계 범위

실행기는 단계마다 stack에 범위 객체(`StateTreeDebugPhaseScope`)를 둔다. 범위는 바깥 범위를 가리키는 포인터와 "알렸는지"를 가진다. 할당하지 않고 깊이 상한이 없다. 가장 안쪽 범위는 instance data가 가리킨다. 그래서 콜백 안에서 새로 만든 문맥이 낸 사건도 밀린 `Push` 뒤에 온다. 나란히 도는 tree의 사건은 그것을 부른 단계의 `Push` 뒤에 온다.

UE처럼 빈 단계는 남기지 않는다. 안에서 다른 사건이 나올 때 바깥부터 밀린 `Push`를 내고, 알린 범위만 `Pop`을 낸다. 도는 중에 관찰자를 걸어도 `Push`와 `Pop`의 짝이 맞는다.

### 14.4 실행 중 검증(SR8a)

UE `StateTree.RuntimeValidation.*` 넷 가운데 Rocks에 뜻이 있는 것만 둔다.

| UE | Rocks |
|---|---|
| `Context`(문맥의 tree와 owner가 늘 같은지) | 시작한 주인(`StateTreeObjectAccess::Owner`)과 다른 접근으로 Tick이나 Stop을 부르면 Error `State Tree ({Asset}) is updated for a different owner than it was started for`. tree는 instance data가 가지므로 달라질 수 없다 |
| `EnterExitState`(들어가기와 나가기의 짝) | 두지 않는다. 나가기는 `activeNodeIndex`까지 들어간 노드만 부르므로 어긋날 수 없다. 시험이 관찰자로 본다 |
| `DoesNewerVersionExists`(바뀐 Blueprint 형식) | 두지 않는다. template이 형식의 lease를 쥐고, 다시 적용한 클래스는 `ObjectFieldShape`가 가린다(13.2절) |
| `InstanceData`(자리가 모두 유효한지) | 두지 않는다. instance 자리의 형식은 바뀌지 않는다 |

- 주인 검사는 Release가 아니면 늘 한다. handle 하나를 견주는 비용이라 CVar를 두지 않는다. 실행은 그대로 이어 간다.
- 실행마다 한 번만 알린다. UE는 process 전체에서 한 번 알리고 스스로 끈다. 다른 tree의 문제를 가리지 않게 다르게 했다(SRD140).

### 14.5 trace 기록(SR8b)

채널 둘을 `StateTree` 모듈이 시작할 때 등록한다. 처음에는 꺼져 있다.

| 채널 | 내용 |
|---|---|
| `state_tree` | 14.2절의 사건 전부. 노드 instance의 값은 없다 |
| `state_tree.data` | 노드 사건의 instance 값을 JSON 글로 더한다. `state_tree`도 켜야 남는다 |

UE는 채널 하나가 늘 값까지 쓴다. 값을 글로 바꾸는 비용이 사건보다 훨씬 커서 나눴다(SRD141). 값의 글은 `ReflectionText`의 `ExportJson`이 만든다. 객체 참조는 `형식:자리.세대` 글이다. 쓸 수 없는 값이 있거나 글이 64 KiB를 넘으면 까닭만 남긴다.

쓰는 쪽은 관찰자 `StateTreeTraceRecorder`다. 만들 때 `ObjectRegistry`와 접근 문맥, 태그 사전을 받는다. registry가 없으면 주인과 origin의 이름이 비고 값의 글이 없다. 사전이 없으면 태그는 id 글이다. 채널이 꺼져 있으면 읽기 한 번으로 돌아간다. 한 스레드에서 쓴다.

기록은 이름까지 스스로 담는다. UE의 분석기는 번호를 풀려고 같은 컴파일의 에셋을 찾는다(`CompiledDataHash`). Rocks는 정의 기록에 이름과 id를 넣어 에셋 없이 읽는다(SRD142).

| 정의 | 내용 |
|---|---|
| `StateTree.Asset` | 번호, 이름, 상태·노드·전환 수 |
| `StateTree.State` | 에셋, 번호, 부모, id, 이름 |
| `StateTree.Node` | 에셋, 번호, 상태, 종류, id, 이름, instance 형식 이름 |
| `StateTree.Transition` | 에셋, 번호, 상태, 계기, 우선순위, id |

- 에셋 번호는 `StateTreeTemplate::Number()`다. template을 만들 때 process 안에서 새로 준다. 주소는 다시 쓰일 수 있어 쓰지 않는다.
- 정의는 그 template의 첫 사건 앞에 쓴다. 정의라서 나중에 붙은 출력과 snapshot에도 남는다.
- 이름은 1,024 byte에서 자른다. 정의 하나가 버퍼의 몫을 넘으면 뒤의 정의까지 막힌다.
- 정의 버퍼가 차서 쓰지 못한 것은 다음 사건 때 그 자리부터 이어 쓴다. 어디까지 썼는지는 기록기가 기억하고, trace 세션이 바뀌면 처음부터 다시 쓴다.
- 기록기가 여럿이면 같은 정의가 되풀이될 수 있다. 읽는 쪽은 나중 것으로 덮는다. 전역 표와 잠금이 필요 없다.

| 기록 | 내용 |
|---|---|
| `StateTree.Event` | 사건 하나. tick, instance, World 시각, 에셋, 점수, 상태, 대상, 노드, 전환, 종류, 일, 단계, 결과, 우선순위 |
| `StateTree.Instance` | 실행의 시작(`Push`)과 `ActiveStates` 사건 뒤. host, 주인 handle, 에셋. 가변: 주인 이름과 형식 |
| `StateTree.Path` | `ActiveStates` 사건 뒤. 가변: 에셋 번호 배열과 상태 번호 배열 |
| `StateTree.Message` | `EventSent`·`EventConsumed` 사건 뒤. 가변: 태그, origin, payload 형식 |
| `StateTree.NodeData` | 노드 사건 뒤(`state_tree.data`). 결과와 JSON 글 |

- 사건은 종류와 상관없이 고정 칸 한 벌(45 byte)이다. 쓰는 쪽과 읽는 쪽이 같은 자리 표를 쓴다. 종류마다 형을 두면 몇 byte를 아끼지만 자리 표가 여섯이 된다(SRD144).
- World 시각은 사건마다 넣는다. UE처럼 바뀔 때만 쓰면 그 기록 하나를 잃었을 때 뒤의 시각이 모두 틀린다(SRD145). 값은 `StateTreeInstanceData::SetDebugWorldTime(double)`이 준다. World 안의 실행은 14.7절의 subsystem이 넣는다. 넣지 않으면 0이다. UE는 전역 시각 하나를 World tick마다 바꿔 World가 둘이면 섞인다.
- 채널을 도는 중에 켰거나 껐다 켰으면 그 실행의 첫 사건 앞에 지금 활성 경로를 `ActiveStates` 사건으로 쓴다.
- 실행의 주인(`StateTree.Instance`)은 정의로 쓰지 않는다. 실행은 끝없이 늘 수 있는데 정의 저장소(8 MiB)는 trace 전체가 함께 쓰고 비우지 않는다. 대신 활성 경로와 함께 되풀이한다. 나중에 붙은 출력과 snapshot은 상태가 다음에 바뀔 때부터 주인과 활성 경로를 안다(SRD149).
- 뒤에 붙는 기록(`Instance`·`Path`·`Message`·`NodeData`)은 그 사건과 tick이 같다. 읽는 쪽은 같은 instance의 바로 앞 사건에 붙이고, tick이 다르면 사건을 잃은 것이므로 버리고 센다.
- 기록 배치는 공개 헤더 `StateTree/Debugger/StateTreeTraceLayout.h`가 단일 출처다(`ScriptTraceLayout`과 같은 모양).

### 14.6 분석(SR8b)

새 모듈 `StateTreeDebug`(Developer — `StateTree`·`TraceAnalysis` 위)다.

- `StateTreeTimeline`: instance 하나의 사건 열(`StateTreeRecordedEvent`), 프레임 구간(`StateTreeRecordedFrame` — World 시각이 같은 사건 묶음), 활성 상태가 바뀐 사건의 번호(같은 경로를 다시 알린 것은 넣지 않는다). UE `FInstanceEventCollection`이다. 글과 활성 경로를 스스로 가진다.
- `StateTreeRecording`: 에셋 정의(`StateTreeRecordedAsset`)와 instance 목록. `Read(const TraceStreamDecoder&)`가 파일에서 채운다. 손실과 잘림은 실패가 아니라 `LostRecords()`와 `IsTruncated()`로 알린다. 정의가 없는 번호는 이름이 비고, 그 수는 `MissingDefinitions()`다(에셋·상태·노드·전환, 주인과 에셋을 모르는 실행).
- tree가 스레드를 옮길 수 있으므로 모든 스레드의 기록을 tick 순으로 합친다. 같은 tick은 스레드 안의 순서를 지킨다.
- 파일은 믿지 않는다. 깨진 글(UTF-8이 아님)은 비우고, 정의의 번호가 에셋이 말한 수를 넘거나 딸린 기록에 맞는 사건이 없으면 버린다. World 시각이 유한하지 않거나 그 실행의 앞 사건보다 이른 사건도 버린다. 프레임을 시각으로 찾으려면 시각 순이어야 한다. 모두 `LostRecords()`에 센다. 형 id가 겹치는 파일은 `TraceStreamDecoder`가 거부한다.
- 사건이 하나도 없는 실행은 목록에 넣지 않는다. 다른 채널의 기록이 많을 수 있어 스레드 하나를 읽을 때마다 StateTree의 것만 남긴다.
- `DescribeStateTreeEvent(recording, timeline, event, out)`: 사건 하나의 영어 글이다(UE `ToFullString`). 시험과 화면이 함께 쓴다.

### 14.7 디버거(SR8c)

World에서 바로 받기(`GameplayStateTree`):

```cpp
auto* debug = world.GetSubsystem<StateTreeDebugSubsystem>();
debug->AddObserver(recorder);      // 이 World의 모든 StateTree 실행을 받는다
...
debug->RemoveObserver(recorder);   // recorder가 사라지기 전에
```

- `StateTreeDebugSubsystem`은 `GameplayStateTree` 모듈이 World catalog에 올리고 Game·Tryout·Preview World에 생긴다. Release 구성에서는 생기지 않는다(`GetSubsystem`이 nullptr).
- 자신이 관찰자이고 받은 사건을 더한 순서로 나눠 준다. `StateTreeTraceRecorder` 하나를 가져, `state_tree` 채널이 켜져 있으면 그것에도 준다. 그래서 채널만 켜면 게임의 모든 StateTree가 trace에 남는다.
- `StateTreeComponent`와 behavior tree의 task는 tree를 부르기 전마다(시작·Tick·멈춤·event) `StateTreeDebugSubsystem::Attach`로 관찰자와 World 시각을 맞춘다. 다른 곳에서 StateTree를 돌리는 코드도 이것을 부르면 된다. 듣는 쪽도 채널도 없으면 관찰자를 걸지 않으므로 실행기가 사건을 만들지 않는다.
- 듣는 쪽이 바뀌거나 채널이 켜지면 도는 실행은 다음에 불릴 때 모두에게 `Push`와 활성 경로를 다시 알린다(14.2절). 이미 듣던 쪽도 한 번 더 받는다(SRD146).
- 갱신 밖에서 약한 문맥이 보낸 event의 World 시각은 마지막 갱신의 것이다.

바로 기록하기(`StateTreeDebug`):

- `StateTreeRecorder`: 관찰자다. 받은 사건으로 `StateTreeRecording`을 바로 채운다. 파일을 거치지 않으므로 같은 process의 Tryout을 볼 때 쓴다. trace 파일을 읽은 것과 같은 모양이라 화면이 둘을 나누지 않는다. 다른 process의 실시간 연결은 trace의 네트워크 출력(TraceSystem 8절) 뒤다.
- 노드 값의 글은 `StateTreeRecorderOptions::recordValues`가 켜져 있으면 남긴다(기본 켬 — UE와 같다).
- 실행마다 사건 상한이 있다: 65,536개와, 전체 4,194,304개를 실행 수로 나눈 몫 가운데 작은 쪽(기본값). 실행이 많아도 실행마다 64개는 남긴다. 넘으면 오래된 프레임부터 상한의 1/4을 버린다. 한 프레임이 길면 그 가운데에서 자른다. 버린 수는 `StateTreeTimeline::DroppedEvents`다. 버린 마지막 활성 경로는 남겨, 앞쪽 프레임의 활성 상태를 잃지 않는다.
- 글(노드 값의 JSON, event의 태그와 이름)에도 같은 모양의 상한이 있다: 실행마다 16 MiB와, 전체 256 MiB를 실행 수로 나눈 몫 가운데 작은 쪽(기본값). 가장 긴 값 둘(128 KiB)보다 작아지지 않는다. 넘으면 글이 상한의 3/4이 될 때까지 앞의 사건을 버린다. 값 하나가 64 KiB까지라 사건 수만으로는 메모리를 가둘 수 없다.
- 실행 수 상한(기본 1,024)을 넘으면 끝난 실행을 오래된 것부터 상한의 1/4까지 버린다. 도는 실행은 버리지 않는다. 멈추기 전에 듣기를 그만둔 실행은 끝난 줄 모르므로 도는 것으로 남고, 에셋의 정의는 쓰던 실행이 사라져도 남는다. 둘 다 `Clear`가 비운다. UE는 상한이 없어 오래 돌리면 메모리가 계속 는다(SRD147).
- 할당에 실패한 사건과 World 시각이 맞지 않는 사건(14.6절)은 버리고 `LostRecords`로 센다. 나머지 기록은 어긋나지 않는다.
- 사건의 값·태그·이름을 글로 바꾸는 일은 `StateTreeDebugText`(`StateTree`) 하나가 한다. trace 기록기와 함께 쓴다.

중단점(`StateTreeRecorder`):

| `StateTreeBreakpointType` | 맞는 사건 | UE |
|---|---|---|
| `OnEnter` | 상태나 task의 `Entered` | `OnEntered` |
| `OnExit` | 상태나 task의 `Exited` | `OnExited` |
| `OnTransition` | 전환의 `Applying` | `OnTransition` |

- `StateTreeBreakpoint`는 상태·task·전환의 id(Guid)와 종류다. UE도 편집기는 id로 저장하지만 디버거에는 번호로 바꿔 주고, 다시 컴파일할 때마다 다시 바꾼다. Rocks는 디버거가 id를 바로 받는다(SRD143).
- 맞으면 `onBreakpoint`를 부르고 `Hit()`에 남긴다. `ClearHit`까지 뒤의 것은 무시한다(UE와 같다 — 한 프레임에 첫 번째만).
- `SetBreakpointInstance`로 실행 하나만 볼 수 있다(UE 선택한 instance).
- World를 멈추는 일은 듣는 쪽이 한다(UE도 편집기가 멈춘다). 실행기 안에서 불리므로 `World::SetDebugPaused` 같은 요청만 하고 tree를 부르지 않는다. 지금 프레임은 끝까지 돌고 다음 프레임부터 멈춘다.

시간 이동(`StateTreeDebugger`):

- 기록 하나와 고른 실행, 보는 시각(초)만 가진다. 프레임과 활성 경로는 물을 때마다 시각에서 찾는다. 기록이 늘거나 앞이 버려져도 어긋날 번호가 없다(UE `FScrubState`는 번호를 가지고 있어 바뀔 때마다 다시 센다).
- 보이는 프레임은 시각이 보는 시각보다 늦지 않은 마지막 프레임이다. 첫 프레임 앞이면 없다.
- `StepToPreviousFrame`·`StepToNextFrame`: 사건이 있는 앞뒤 프레임으로 간다. `StepToPreviousChange`·`StepToNextChange`: 활성 상태가 바뀐 앞뒤 프레임으로 간다. 갈 데가 없으면 거짓이고 그대로다. `Has…`가 갈 수 있는지를 준다.
- 한 프레임에 활성 상태가 여러 번 바뀌면 한 번에 지나간다. UE는 같은 시각에서 번호만 옮긴다. 중간 경로는 그 프레임의 사건 목록에 있다(SRD148).
- `ActivePath`: 보이는 프레임이 끝났을 때의 활성 상태다. `IsRunningAt(instance, seconds)`: 그 시각에 돌고 있었는지다(UE `IsActiveInstance`).
- 최신을 따라가려면 `StateTreeRecording::LastWorldTime`으로 옮긴다.

### 14.8 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD138 | 실행기는 사건 하나를 관찰자 하나에 준다. trace와 디버거가 관찰자다 | 자리마다 매크로 둘을 두지 않고, World가 섞이지 않는다 |
| SRD139 | 글은 사건으로 내지 않는다 | 로그가 이미 trace에 있다 |
| SRD140 | 주인 검사는 실행마다 한 번 알리고 끄는 스위치가 없다 | 한 tree의 문제가 다른 tree의 것을 가리지 않는다. 비용이 비교 하나다 |
| SRD141 | instance 값은 다른 채널이다 | 값을 글로 바꾸는 비용이 크다 |
| SRD142 | 이름과 id를 정의 기록에 담는다 | 에셋이 바뀌어도 옛 기록을 읽는다 |
| SRD143 | 디버거의 중단점도 id다 | 다시 컴파일해도 맞고, 번호로 바꾸는 단계가 없다 |
| SRD144 | trace의 사건은 고정 칸 한 벌이다 | 쓰는 쪽과 읽는 쪽이 자리 표 하나를 쓴다 |
| SRD145 | World 시각은 사건마다 넣는다 | 기록 하나를 잃어도 뒤의 시각이 틀리지 않는다 |
| SRD146 | 듣는 쪽이 바뀌면 도는 실행을 모두에게 다시 알린다 | 듣는 쪽마다 아는 실행을 따로 세지 않는다. 받는 쪽은 `Push`와 경로를 다시 받아도 뜻이 같다(같은 경로는 상태 변화로 세지 않는다) |
| SRD147 | 기록기는 사건 수, 글의 byte 수, 실행 수에 상한이 있다 | 오래 켜 둔 편집기의 메모리가 계속 늘지 않는다 |
| SRD148 | 상태 변화로 건너뛰기는 프레임 단위다 | 보는 상태가 시각 하나로 정해진다 |
| SRD149 | 실행의 주인은 정의가 아니라 활성 경로와 함께 되풀이하는 기록이다 | 실행이 늘어도 trace 전체의 정의 저장소를 채우지 않는다 |

### 14.9 시험

| 시험 | 보는 것 |
|---|---|
| `StateTreeDebugEvents_Order` | 시작·tick·전환·멈춤의 사건 열 전체, 실행 번호 |
| `StateTreeDebugEvents_Phases` | 빈 단계는 없음, 짝, 도는 중에 건 관찰자 |
| `StateTreeDebugEvents_Requests`·`_ReplacedRequest`·`_Completion` | 에셋의 전환이 아닌 요청, 바뀐 요청, 완료와 tree의 끝 |
| `StateTreeDebugEvents_Globals`·`_Conditions`·`_ConditionSources`·`_Utility`·`_Events` | 전역 노드, 강제 결과와 읽지 못한 입력, 상태 변화 콜백, 점수, 보내고 소비한 event |
| `StateTreeDebugEvents_Followed`·`_TaskTransitions` | 따라간 전환의 `Selected`, 노드 앞의 `Evaluating` |
| `StateTreeDebugEvents_LinkedAsset`·`_Parallel` | 부른 에셋의 template과 번호, 나란히 도는 tree의 host와 순서 |
| `StateTreeDebugEvents_SameResult` | 관찰자가 있을 때와 없을 때 실행 결과가 같다 |
| `StateTreeDebugValidation_Owner` | 바뀐 주인을 실행마다 한 번 알림 |
| `StateTreeTrace_RoundTrip` | 기록하고 읽은 사건이 관찰자가 받은 것과 같다 |
| `StateTreeTrace_Definitions` | 이름과 id, 늦게 켠 채널, 세션을 바꾸면 다시 쓰기, 부른 에셋 |
| `StateTreeTrace_Messages`·`_Data` | event의 태그와 payload 형식, 값의 글과 남기지 못한 까닭 |
| `StateTreeTrace_Frames` | 프레임 구간과 활성 상태가 바뀐 자리 |
| `StateTreeTrace_DefinitionBuffer` | 정의 버퍼가 찼다가 이어 쓰기, 없는 정의의 수, 긴 이름 |
| `StateTreeTrace_ChannelToggle`·`_Recorders` | 껐다 켠 채널의 활성 경로, 기록기 여럿 |
| `StateTreeTrace_LateOutput`·`_Snapshot` | 나중에 붙은 출력과 snapshot이 아는 주인과 활성 경로 |
| `StateTreeTraceFile_Threads`·`_Orphans`·`_Broken`·`_MissingDefinitions` | 직접 만든 파일: 스레드 합치기, 사건을 잃은 기록, 깨진 글과 번호, 없는 정의 |
| `StateTreeTraceFile_WorldTime`·`_RepeatedPaths` | 어긋난 World 시각, 다시 알린 경로와 잘못 붙은 경로 |
| `TraceAnalysisRejectsRepeatedSchemaIds` | 형 id가 겹치는 파일 |
| `StateTreeTrace_Truncated` | 어디서 잘린 파일이든 멈추지 않고 앞부분을 읽는다 |
| `StateTreeTrace_Describe` | 사건의 글 |
| `StateTreeRecorder_SameAsTrace` | 바로 기록한 것이 trace를 읽은 것과 같다 |
| `StateTreeRecorder_EventLimit`·`_RunLimit` | 상한, 버린 뒤에도 남는 활성 경로와 글, 도는 실행은 남음 |
| `StateTreeRecorder_LongFrame`·`_TextLimit` | 상한보다 긴 프레임, 오가는 활성 경로, 글의 상한, 값을 남기지 않기 |
| `StateTreeRecorder_AllocationFailure` | 할당이 어디서 실패해도 사건 하나만 잃고 기록이 맞음 |
| `StateTreeRecorder_Breakpoints` | 종류 셋, id, 첫 번째만, 실행 고르기 |
| `StateTreeDebugger_Scrub`·`_Steps`·`_Live` | 시간 이동, 앞뒤 프레임과 상태 변화, 기록이 늘고 앞이 버려질 때 |
| `StateTreeDebugSubsystem_Components`·`_BehaviorTree` | World의 컴포넌트와 task가 내는 사건, World 시각 |
| `StateTreeDebugSubsystem_CallsFromNodes`·`_WorldEnds` | 노드가 자기 tree를 멈추고 event 보내기, 듣는 채로 끝난 World |
| `StateTreeDebugSubsystem_Observers`·`_Trace` | 듣는 쪽 여럿과 다시 알림, 채널만 켜면 남는 trace |
