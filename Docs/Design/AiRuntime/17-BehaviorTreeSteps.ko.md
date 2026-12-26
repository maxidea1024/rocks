# AI 런타임 — 17. behavior tree 실행 기록과 디버거

[목차](README.ko.md)

도는 behavior tree가 어떤 노드를 거쳐 지금 task에 왔는지 단계마다 남기고 다시 본다. UE의 `UBehaviorTreeComponent::DebuggerSteps`(`BehaviorTreeComponent.cpp:3272`)와 `FBehaviorTreeDebugger`(`BehaviorTreeEditor`)의 화면 없는 부분이다. AI9의 마지막 몫이다. 화면은 Strata의 behavior tree 편집기가 만든다.

| 있는 곳 | 내용 |
|---|---|
| `Ai`(Runtime) `Ai/BehaviorTree/Debugger/` | 단계의 형식, `BehaviorTreeDebugSubsystem`, 실행기 안에서 단계를 모으는 코드 |
| `BehaviorTreeDebug`(Developer) | `BehaviorTreeRecorder`, `BehaviorTreeTimeline`, 중단점, `BehaviorTreeDebugger`. `StateTreeDebug`와 같은 자리다. 게임에는 링크하지 않는다 |

## 17.1 단계

단계(`BehaviorTreeStep`)는 트리가 멈춰 선 순간의 사본이다. StateTree처럼 사건을 하나씩 남기지 않는다(AID128). 다음 때에 하나씩 생긴다(UE `StoreDebuggerExecutionStep`과 같은 자리).

| 때 | 내용 |
|---|---|
| task를 실행하기 직전 | 활성 경로와 노드의 값 |
| 고를 노드가 없어 트리가 끝나거나 처음으로 돌아갈 때 | 활성 노드 없음 |
| `PauseLogic`(쌓인 트리가 있을 때) | 지금 활성 경로. `isPaused`가 참이다 |

| 칸 | 내용 |
|---|---|
| `number` | 1부터 느는 번호. component마다 센다. 트리를 다시 시작해도 이어 간다 |
| `run` | 트리를 시작할 때마다 느는 번호. UE는 시작할 때 앞의 단계를 지운다 |
| `worldTime` | 게임 시간(초) |
| `isPaused` | 논리가 멈춰 있다 |
| `trees` | 쌓인 트리(뿌리부터). 뒤에 이 단계에서 떠난 하위 트리(`hasLeft`)가 붙는다 |
| `blackboard` | 마지막 탐색을 시작할 때의 key 이름과 값의 글. 탐색 중 노드가 값을 바꾸기 전의 것이다 |

트리(`BehaviorTreeStepTree`)의 칸:

| 칸 | 내용 |
|---|---|
| `info` | 에셋 handle, 이름, 노드의 이름과 종류와 부모(`BehaviorTreeStepInfo`). template의 사본이라 모듈을 내려도 읽을 수 있다. 같은 template의 단계끼리 나눈다 |
| `activePath` | 활성 노드에서 뿌리까지의 실행 순번. 비면 활성 노드가 없다 |
| `activeNodes` | 활성 decorator, service, 병렬 task |
| `flow` | 앞 단계에서 여기까지 거친 노드(`BehaviorTreeStepFlow`) |
| `values` | 노드의 실행 값(`DescribeRuntimeValues`). 값이 있는 노드만 순번과 함께 |

`flow`의 종류는 `Failed`(실패하거나 막힘), `Passed`(성공), `Trigger`(탐색을 일으킨 요청), `DiscardedTrigger`(버린 요청)다. 요청이 앞에 오고 탐색이 뒤에 온다. 활성 경로에 든 노드의 탐색 결과는 빼고, 같은 노드가 이어서 두 번 나오면 하나만 남긴다. decorator는 막은 것만 적는다. 논리 연산으로 묶은 decorator는 막은 묶음의 첫 decorator를 적는다. 모두 UE와 같다.

요청으로 적는 것은 넷이다. 트리나 하위 트리를 시작하거나 처음으로 돌아갈 때의 뿌리, 중단을 청한 decorator, 끝나면서 배경 트리를 끊는 병렬 main task, 실행 중에 바뀐 하위 트리의 task다. 그냥 끝난 task는 결과(`Passed`나 `Failed`)만 있다(UE `bStoreForDebugger`). 병렬 main task가 돌기 시작하면 배경 트리를 고르러 가므로 도는 중에도 결과가 `Passed`로 남는다(UE와 같다).

떠난 하위 트리는 탐색이 그 뿌리를 지나 부모로 돌아갔을 때 붙는다. 부모 트리의 decorator가 중단해서 통째로 버린 하위 트리는 붙지 않는다(UE와 같다).

task의 `ExecuteTask`가 끝나면 그 노드의 값을 다시 읽고(UE `UpdateDebuggerAfterExecution`) 단계를 내보낸다. `ExecuteTask`가 `PauseLogic`을 부르면 그 task의 단계가 먼저 나간다. 이때 그 단계의 값은 실행하기 전의 것이고, 멈춘 단계의 값은 멈춘 때의 것이다.

## 17.2 듣기

```cpp
class BehaviorTreeStepObserver {
public:
    // tree의 단계 하나다. 바뀌지 않으므로 World가 끝난 뒤까지 들고 있어도 된다.
    virtual void OnBehaviorTreeStep(const BehaviorTreeComponent& tree,
                                    const SharedPtr<const BehaviorTreeStep>& step) noexcept = 0;
};

auto* debug = world.GetSubsystem<BehaviorTreeDebugSubsystem>();
debug->AddObserver(recorder);
...
debug->RemoveObserver(recorder);   // recorder가 사라지기 전에
```

- `BehaviorTreeDebugSubsystem`은 `Ai`가 World catalog에 올린다. Game, Tryout, Preview World에 생기고 Release 구성에는 없다. `StateTreeDebugSubsystem`(StateTree 14.7절)과 같은 모양이다.
- 듣는 쪽이 없으면 component는 아무것도 모으지 않는다. Tick마다 Subsystem을 한 번 찾고, 탐색 중의 자리마다 포인터를 한 번 비교한다.
- 단계의 메모리는 Engine에 준 allocator의 것이다. World보다 오래 남지만 그 allocator가 사라지기 전에는 놓아야 한다. 기록기도 같다. 에셋이나 template을 나눠 가질 때와 같은 규칙이다.
- component는 트리를 시작할 때, Tick의 처음, `PauseLogic`에서 듣는 쪽이 있는지 본다. 도는 중에 듣기 시작하면 그다음 Tick부터 모은다.
- 부르는 동안 component를 바꾸지 않는다. 읽기만 한다. World를 멈추는 요청(`World::SetDebugPaused`)은 된다.
- 단계에 넣을 것을 모으거나 만들다 할당에 실패하면 그 단계를 통째로 버리고 Warning을 한 번 남긴다. 일부만 든 단계는 내보내지 않는다. 번호는 건너뛴다. 모으는 것 자체를 만들지 못하면 Tick마다 다시 하고 Warning은 한 번만 남긴다. 트리의 실행은 달라지지 않는다.
- `ExecuteTask` 안에서 component의 등록이 풀리면 그 단계는 나가지 않는다.

## 17.3 기록기와 중단점

`BehaviorTreeRecorder`는 듣는 쪽이고 component마다 단계의 열(`BehaviorTreeTimeline`)을 가진다. World가 끝나도 기록은 남는다.

| 상한(`BehaviorTreeRecorderOptions`) | 기본값 |
|---|---|
| `stepsPerComponent`: component마다의 단계 수 | 100(UE `MaxDebuggerSteps`) |
| `totalSteps`: 모두의 단계 수. component 수로 나눈 몫이 `stepsPerComponent`보다 작으면 그 몫이 상한이다. 몫은 10(`MinStepsPerComponent`)보다 작아지지 않는다 | 20,000 |
| `components`: component 수. 넘으면 마지막 단계가 가장 오래된 것을 버린다 | 1,024 |

- 트리를 다시 시작하면(`run`이 바뀌면) 그 component의 앞 단계를 버린다(UE와 같다).
- 할당에 실패한 단계는 버리고 `LostSteps()`로 센다.

중단점(`BehaviorTreeBreakpoint`)은 트리 에셋과 실행 순번이다. 실행 순번은 에셋을 고치면 달라지므로 편집기가 다시 준다. UE도 그렇다.

- 새 단계의 활성 경로에 든 노드가 앞 단계의 경로에 없었으면 맞는다. sequence에 둔 중단점은 자식마다가 아니라 들어갈 때 한 번 맞는다.
- 앞 단계에도 뿌리부터 그 자리까지 같은 트리가 쌓여 있었어야 앞 경로가 있다. 아니면 새로 들어온 것으로 본다(UE `HasContinuousPrevStep`).
- 한 단계에서는 가장 안쪽 트리의 활성 노드부터 본다. 맞으면 `onBreakpoint`를 부르고 `Hit()`에 남긴다. `ClearHit`까지 뒤의 것은 무시한다.
- `SetBreakpointComponent`로 component 하나만 볼 수 있다. World를 멈추는 일은 듣는 쪽이 한다. 지금 프레임은 끝까지 돌고 다음 프레임부터 멈춘다.

## 17.4 디버거

`BehaviorTreeDebugger`는 기록에서 component, 단계, 트리를 하나씩 골라 본다.

- 고른 단계는 번호로 기억한다. 앞이 버려져도 어긋나지 않는다. 고른 단계가 버려졌으면 보이는 단계가 없다.
- `FollowLatest`면 늘 마지막 단계의 가장 안쪽 활성 트리를 본다. 단계나 트리를 고르면 풀린다.
- 단계를 옮기면 그 단계의 가장 안쪽 활성 트리를 본다. `SelectTree`로 부모나 하위 트리를 볼 수 있다(UE `OpenParentTree`, `OpenSubtree`).

| 함수 | 가는 곳 |
|---|---|
| `StepBackInto`, `StepForwardInto` | 바로 앞뒤 단계 |
| `StepBackOver`, `StepForwardOver` | 앞뒤 단계. 보고 있는 트리의 하위 트리 안에서 일어난 단계는 건너뛴다 |
| `StepOut` | 보고 있는 트리를 떠난 첫 단계. 이미 떠난 트리나 뿌리 트리를 보고 있으면 갈 데가 없다 |
| `SelectTime` | 그 시각보다 늦지 않은 마지막 단계 |

갈 데가 없으면 거짓이고 그대로다. `Can…`이 갈 수 있는지를 준다. 건너뛰다가 기록의 끝에 닿으면 그 끝으로 간다(UE와 같다).

`NodeState(node)`는 노드를 그리는 데 쓰는 상태다(UE `SetNodeFlags`). 활성인지, 탐색을 일으켰는지, 버린 요청인지, 탐색 결과, 탐색에서 몇 번째인지를 준다. 순번의 범위로도 물을 수 있다. 논리 연산으로 묶은 decorator는 노드 여럿이 화면의 한 칸이기 때문이다.

지금 값은 기록이 아니라 component에서 읽는다. `BehaviorTreeComponent::DescribeNodeValues`가 쌓인 트리 하나의 값을 모두 준다.

## 17.5 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID128 | 사건이 아니라 단계의 사본을 남긴다 | UE와 같다. 화면이 보이는 것은 멈춰 선 순간과 거기까지의 길이다. 사건으로 남기면 읽는 쪽이 탐색의 되돌림까지 다시 계산해야 한다 |
| AID129 | 단계는 component가 아니라 듣는 쪽이 가진다 | 듣는 이가 없으면 메모리가 없다. component가 사라진 뒤에도 볼 수 있다 |
| AID130 | trace 채널에는 쓰지 않는다 | UE도 쓰지 않는다. 노드 값의 글이 커서 늘 켜 둘 수 없다. 필요해지면 듣는 쪽 하나로 더한다 |
| AID131 | 기록은 template을 붙들지 않고 이름의 사본을 가진다 | 실행 노드는 다른 모듈의 코드를 가리킨다. 기록이 모듈보다 오래 살 수 있다 |

## 17.6 UE와 다른 점

1. 단계를 component가 가지지 않는다(AID129). 켜는 스위치(전역 셈과 `bAlwaysGatherBehaviorTreeDebuggerData`)가 없고 듣는 쪽이 있으면 모은다.
2. 떠난 하위 트리를 활성 트리의 수에 넣지 않는다. UE는 넣어서, 하위 트리가 끝난 단계를 `StepForwardOver`가 지나치고 `StepOut`이 한 단계 늦게 선다.
3. 중단점을 보고 있는 트리 하나가 아니라 쌓인 트리 모두에서 본다. 편집기에 열지 않은 하위 트리의 중단점도 맞는다. 앞 단계와 이어지는지도 트리마다 따로 본다. UE는 쌓인 수가 달라지면 이어지지 않은 것으로 보아, 하위 트리에 들어가거나 나올 때 부모의 중단점이 다시 맞는다.
4. `ExecuteTask` 뒤의 값은 그 task를 실행한 단계에만 적는다. 그 단계가 `PauseLogic` 때문에 이미 나갔으면 적지 않는다. UE는 마지막 단계에 적어서 멈춘 단계에 들어간다.
5. 번호와 `run`은 트리를 다시 시작해도 이어 간다. UE는 시작할 때 0으로 돌린다.
6. 떠난 하위 트리의 뿌리 결과는 그 하위 트리에 적는다. UE는 이미 부모로 바뀐 번호를 써서 부모의 0번 노드에 적는다.
7. 탐색을 되돌리면 그 탐색이 떠난 하위 트리를 버린다. 하위 트리는 아직 쌓여 있다. 거친 노드는 UE처럼 다음 단계에 남긴다.
8. 쌓인 트리가 없을 때의 `PauseLogic`은 단계를 만들지 않는다. 보일 것이 없다.
9. 하위 트리를 떠나려고 latent 중단을 기다리는 동안 멈추면, 떠난 트리는 멈춘 단계가 아니라 중단이 끝난 뒤의 단계에 붙는다. UE는 멈춘 단계에 같은 트리를 두 번 넣고 정작 떠난 단계에는 넣지 않는다.
10. `SelectTime`은 시각이 같은 단계도 고르고 첫 단계도 고른다. UE는 더 이른 것만 보고 첫 단계는 고르지 않는다.
11. `Can…`은 World가 멈췄는지 보지 않는다. UE의 단추는 모든 게임 World가 멈췄을 때만 켜진다. 도는 중에도 앞의 단계를 볼 수 있으므로 막을지는 편집기가 정한다.

## 17.7 시험

| 시험 | 보는 것 |
|---|---|
| `BehaviorTreeSteps_ActivePath` | 단계가 생기는 때, 활성 경로, 활성 decorator와 service, 병렬 task, 번호와 시각 |
| `BehaviorTreeSteps_Flow` | 막은 decorator, 실패한 task, 요청과 버린 요청, 경로에 든 노드는 빠짐, 이어진 반복 |
| `BehaviorTreeSteps_LogicOperations` | 논리 연산에서 막은 묶음의 첫 decorator |
| `BehaviorTreeSteps_Values` | 노드 값, 실행한 뒤의 값, 탐색을 시작할 때의 blackboard, `DescribeNodeValues` |
| `BehaviorTreeSteps_Subtrees` | 쌓인 트리, 떠난 하위 트리, 트리의 이름과 노드의 정보 |
| `BehaviorTreeSteps_NestedSubtrees` | 세 겹 하위 트리를 안쪽부터 떠남, 뿌리 트리의 decorator가 버린 하위 트리는 붙지 않음 |
| `BehaviorTreeSteps_PauseAndFinish` | 멈춘 단계, 노드가 없는 단계, 다시 시작한 `run` |
| `BehaviorTreeSteps_LogicChangedInExecute` | `ExecuteTask` 안에서 `PauseLogic`, `StopTree` |
| `BehaviorTreeSteps_FinishAndReplaceInExecute` | `ExecuteTask` 안에서 스스로 끝냄, 다른 트리를 시작 |
| `BehaviorTreeSteps_ObserversChangedInExecute` | `ExecuteTask` 안에서 듣기 시작하고 그만둠, 듣는 이가 없어짐 |
| `BehaviorTreeSteps_DestroyedInExecute` | `ExecuteTask` 안에서 자기 component의 파괴를 청함 |
| `BehaviorTreeSteps_DynamicSubtree` | 도는 동적 하위 트리를 바꿈, 정리한 뒤 다시 시작 |
| `BehaviorTreeSteps_PauseWhileLeaving` | 하위 트리를 떠나는 latent 중단 중에 멈춤 |
| `BehaviorTreeSteps_Listening` | 듣는 이가 없으면 모으지 않음, 도는 중에 듣기, 그만두기, 멈추는 순간에 듣기, 실행이 같음 |
| `BehaviorTreeSteps_AllocationFailure` | 어느 할당이 실패해도 그 단계만 없고, 받은 단계는 온전하고, 다음 단계는 옴 |
| `BehaviorTreeRecorder_Limits` | 세 상한, 번호와 시각으로 찾기, 다시 시작, 끝난 World 뒤의 기록 |
| `BehaviorTreeRecorder_SharedLimit` | 모두의 상한을 component 수로 나눈 몫, component가 늘 때 줄이기 |
| `BehaviorTreeRecorder_AllocationFailure` | 잃은 단계를 세고, 빈 기록을 두지 않고, 중단점은 그래도 맞음 |
| `BehaviorTreeRecorder_Breakpoints` | 들어갈 때 한 번, 하위 트리, component 하나만, 첫 번째만, 이어지지 않은 앞 단계 |
| `BehaviorTreeRecorder_ParentBreakpoints` | 부모 트리의 중단점은 하위 트리에 들고 날 때 다시 맞지 않음 |
| `BehaviorTreeDebugger_Steps` | 다섯 방향과 끝, 하위 트리 건너뛰기, 마지막 따라가기, 버려진 단계 |
| `BehaviorTreeDebugger_NodeState` | 활성, 결과와 순서, 요청, 범위로 묻기 |
