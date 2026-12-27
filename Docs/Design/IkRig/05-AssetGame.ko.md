# 5. 에셋과 게임

각 단계를 시작할 때 이 장의 해당 절을 자세히 고쳐 쓴다.

## 5.1 에셋(IK3)

```
IkRig
  goals[]            IkRigGoal: 이름, 본
  solvers[]          IkSolverDefinition 하위 객체. 적은 차례대로 돈다
  excludedBones[]    전신 솔버가 풀지 않을 본
  pelvisBone, rootBone   포즈 리타깃이 골반과 루트로 볼 본. 비워도 된다
  chains[]           IkRigChain: 이름, 시작 본, 끝 본, 끝 본을 끄는 목표. 포즈 리타깃이 짝짓는다
```

| 솔버 클래스 | 담는 설정 |
|---|---|
| `LimbIkSolverDefinition` | `LimbIkSettings`(3.2절) |
| `StretchLimbIkSolverDefinition` | `StretchLimbIkSettings`(3.3절) |
| `PoleIkSolverDefinition` | `PoleIkSettings`(3.4절) |
| `BodyMoverIkSolverDefinition` | `BodyMoverIkSettings`(3.5절) |
| `SetTransformIkSolverDefinition` | `SetTransformIkSettings`(3.6절) |
| `FullBodyIkSolverDefinition` | `FullBodyIkSettings`(4.1절) |

모두 `isEnabled`(참)가 있다. 에셋에서 실행까지는 다섯 층이다.

| 층 | 만드는 때 | 담는 것 | 스레드 |
|---|---|---|---|
| `IkRig` | 편집, 로드 | 적은 값 | 에셋 스레드 |
| `IkRigTemplate` | 에셋마다 한 번(`BuildIkRigTemplate`) | 쓸 수 있는 목표와 사슬, 켜진 솔버(연결 전), 뺀 본, 골반과 루트의 이름 | 불변 |
| `IkRigBinding` | 메시마다 한 번(`BindIkRig`) | 뼈대, 목표의 본, 연결한 솔버, 쉬는 솔버의 까닭 | 불변 |
| `IkRigSolveState` | 캐릭터마다 | 목표의 값, 솔버의 작업 메모리와 기억 | 한 번에 한 스레드 |
| `IkRigRunner` | 캐릭터마다 | `IkRigSolveState`와 pose | 한 번에 한 스레드 |

```cpp
auto made = BuildIkRigTemplate(assets, access, rig, allocator);            // 에셋마다
auto binding = BindIkRig(made.Value(), hierarchyInput, allocator);         // 메시마다
for (const IkRigBindIssue& issue : binding.Value()->Issues()) { ... }      // 쉬는 까닭. 한 번 로그로 낸다
IkRigRunner runner(allocator);                                             // 캐릭터마다
if (auto bound = runner.Bind(binding.Value()); !bound) { ... }
(void)runner.SetGoal(hand);
const IkRigSolveResult result = runner.Solve({componentToWorld}, localPose, required); // 매 프레임
```

- 검사(`ValidateIkRig`)는 잘못을 모두 모아 준다: 이름이나 본을 비운 목표, 이름이 겹친 목표, 비었거나 읽지 못하는 솔버 칸, 이름을 비운 뺀 본, 솔버가 필요한 칸을 비웠거나 목록에 없는 목표를 적은 것, 정하지 않은 축, 유한하지 않은 값, 어느 솔버도 쓰지 않는 목표, 이름이나 본을 비운 사슬, 이름이 겹친 사슬, 목록에 없는 목표나 앞의 사슬과 같은 목표를 적은 사슬. 항목마다 몇 번째 목표나 솔버의 어느 칸인지 들어 있다(예: `solvers[2].settings.goals[1].pinRotation`). 편집기는 그 칸에 표시한다.
- 꺼진 솔버의 칸은 검사하지 않지만, 꺼진 솔버가 쓰는 목표는 쓰는 것으로 센다. 잠깐 껐다고 경고가 나오지 않게 한다.
- 이름이 겹친 목표는 앞의 것이 남는다. 본을 비운 목표는 어차피 빠지므로 견주지 않는다.
- `BuildIkRigTemplate`은 잘못을 모두 경고로 알리고, 이름이나 본이 없거나 이름이 앞과 겹친 목표와, 비었거나 꺼졌거나 만들지 못한 솔버만 뺀다. 칸을 덜 채운 솔버는 남고 메시에 연결할 때 쉰다. 본이 없어 쉬는 것과 같은 길이라 일부만 틀린 솔버는 나머지로 돈다(IKD5). 에셋을 읽지 못하면 오류다.
- 에셋 없이 코드로 만들 때는 목표와 솔버를 `IkRigTemplate::Make`에 준다. 이름이나 본이 없거나 이름이 겹친 목표가 있으면 오류다.
- `BindIkRig`는 메시에 없는 본의 목표와, 솔버마다 까닭 하나를 `Issues`에 담는다. 쉬는 솔버인지 일부만 쓰지 않는 솔버인지도 들어 있다. `excludedBones`가 메시에 없는 것은 까닭으로 담지 않는다. 옷이 다른 메시 여럿이 rig 하나를 쓰기 때문이다.
- `IkRigRunner`를 다른 메시에 연결하면 솔버의 기억은 지우고, 준 목표는 이름으로 옮긴다. `sourceBone`도 새 메시에서 다시 찾는다. 본이 메시에 없는 목표도 값을 갖고 있다가 본이 있는 메시로 바뀌면 듣는다. 같은 연결을 다시 주면 아무것도 하지 않는다. 연결하지 못하면(메모리 부족) 앞의 연결로 계속 돈다.
- 이미 `IkPose`를 가진 쪽(포즈 리타깃의 IK step)은 `IkRigRunner` 대신 `IkRigSolveState`를 쓴다. 준 pose 위에서 바로 풀어 pose를 두 벌 두지 않는다. pose의 뼈대는 연결한 메시와 본의 수와 차례가 같아야 하고, 기준 pose는 달라도 된다.
- 결과가 유한하지 않은 솔버는 그 결과만 버리고 나머지는 돈다. `IkRigSolveResult`가 첫 솔버의 번호를 준다. 번호는 모두 에셋의 솔버 목록에서의 번호다.
- 솔버 종류를 더하려면 `IkSolverDefinition`을 상속해 `CreateSolver`와 `Validate`를 만든다. `Validate`에서 쓰는 목표를 모두 `NeedGoal`로 알려야 쓰지 않는 목표로 세지 않는다. `CreateSolver`가 준 솔버는 연결하지 않은 것이고, 여러 메시의 연결이 함께 쓰므로 고치지 않는다. `IkSolver::CloneUnbound`로 메시마다 하나씩 복사해 연결한다. 이 함수는 빈 포인터를 주면 안 된다(단언).
- 모르는 이름의 목표를 `SetGoal`에 주면 `NotFound`다. 부르는 쪽(IK4)이 이름마다 한 번 알린다.
- `ClearGoal(name)`은 목표 하나를, `ClearGoals()`는 모두를 지운다. 매 프레임 지우고 다시 주어도 `sourceBone`은 이름이 바뀔 때만 다시 찾는다.
- 볼 메시(`previewMesh`)는 편집기를 만들 때(IK6) 더한다.
- 뼈대를 복사해 담지 않는다. UE는 미리 보기 메시의 뼈대를 에셋에 담아 메시를 바꾸면 에셋이 바뀐다. Rocks는 이름만 담고 메시에 연결할 때 찾는다.
- 사슬은 IK를 푸는 데 쓰지 않는다. 이름과 두 본이 있고 이름이 앞과 겹치지 않은 것만 실행 사본에 담는다. 목표가 잘못된 사슬은 남는다. 시작 본이 끝 본의 조상인지는 메시에 연결할 때 리타깃이 본다([포즈 리타깃 2.3절](../PoseRetarget/02-Execution.ko.md)).

## 5.2 그래프 노드(IK4)

| 핀·속성 | 뜻 |
|---|---|
| 입력 pose | 풀이의 시작. 잇지 않으면 기준 pose |
| `rig` | 에셋 |
| 세기 | 그래프의 다른 섞는 노드와 같은 입력(수, 참·거짓, 커브) |
| 목표마다의 위치·회전·비율 | 노드에서 "핀으로 보이기"를 고른 것만 |
| `lodLimit` | 2.5절 |

세기가 0이면 풀지 않는다. 커브와 이벤트는 그대로 지나간다.

목표는 두 곳에서 온다. 뒤가 이긴다: 노드의 핀, 게임이 준 목표. 둘 다 없으면 본의 자리다(2.3절).

## 5.3 `IkRigComponent`(IK4)

소유 Actor의 스킨 메시가 쓰는 목표를 담는다. 풀이는 그래프 노드가 한다.

```cpp
IkGoal hand;
hand.name = names.leftHand;
hand.positionSpace = IkGoalSpace::World;
hand.position = handle.WorldLocation();
hand.rotationAlpha = 0.0f;   // 손의 회전은 애니메이션 그대로
ikRig.SetGoal(hand);
...
ikRig.ClearGoals();
```

- 목표는 지울 때까지 남는다. 매 프레임 다시 주지 않아도 된다.
- 그래프는 컴포넌트를 모른다. 스킨 메시 컴포넌트가 평가 직전에 목표를 모아 평가의 선택(`AnimationGraphEvaluation`)으로 넘긴다. 목표의 타입은 `AnimationRuntime`에 두어, 다음에 만들 보기 맞추기 같은 노드도 함께 쓴다. IK4에서 AnimationComposition 세션과 정한다.
- 한 Actor에 스킨 메시가 여럿이면 모두에 준다. `targetMesh`를 정하면 그것에만 준다. UE는 늘 모두에 준다.
- 목표는 복제하지 않는다. 서버가 정하는 목표가 필요하면 게임이 값을 복제해 각자 넣는다.

## 5.4 편집기(IK6)

메시를 보며 본을 골라 목표를 만들고 끌면 바로 결과가 보인다. 솔버 목록에서 차례를 바꾸고 켜고 끈다. 솔버가 움직이는 본을 강조한다. UE `IK Rig Editor`의 구성(뼈대 나무, 솔버 목록, 뷰포트, 세부)을 따른다.

## 5.5 시험

- 솔버마다 UE의 식을 옮긴 시험용 함수와 무작위 입력에서 같다. 1.5절에 적은 곳은 따로 기대값을 쓴다.
- 성질: 본의 길이가 지켜진다(늘이기 말고). 닿을 수 있는 목표에 닿는다. 목표가 본의 자리면 pose가 그대로다(2.3절에 적은 솔버 말고). 메시를 통째로 돌리고 옮겨도 결과가 함께 돌고 옮겨진다. 유한하지 않은 값이 나오지 않는다. 할당하지 않는다.
- 이어 붙이기: 어떤 솔버 뒤에 어떤 솔버를 두어도 앞의 결과가 남는다(IKD3).
- 뼈대: 본이 빠진 메시, 사이에 본이 더 있는 메시, 가상 본, 크기가 다른 본, 길이가 0인 본, 곧게 편 다리, 접힌 다리.
- 에셋(IK3): 검사의 항목마다 틀린 에셋과 맞는 에셋. 읽지 못하는 솔버 칸만 예외다. 참조를 넣을 때 타입을 보므로 시험으로 만들 수 없다. 다른 모듈이 만든 솔버(`IkRigTestFixtures`). 저장하고 다시 읽은 값. 틀린 솔버를 뺀 나머지가 돈다. 연결 하나를 두 캐릭터가 두 스레드에서 함께 쓴다.
- 필요한 본(IK3): 읽지 않아야 할 칸에 NaN을 넣어도 결과가 같고 그 칸이 바뀌지 않는다. 끝 본이 빠진 솔버만 쉰다. 본이 돌아오면 다시 돈다.
- 그래프와 게임(IK4): 세기, LOD, 목표 셋의 차례, 순간 이동, 질의 평가, Sparks 예제.

## 5.6 측정(IK5)

본 70개인 메시에서 다리 둘(팔다리 솔버)과 전신(목표 넷, 20번)을 1명과 100명으로 잰다. 표에 적을 것: 풀이 한 번의 시간, 본을 읽고 쓰는 시간. 전신 풀이는 UE의 `stat` 값과 같은 자릿수인지 본다.
