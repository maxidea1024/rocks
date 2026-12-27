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
  previewMesh        편집기가 보일 메시(편집기 전용)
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
- `previewMesh`는 편집기가 rig를 보일 메시다. 편집기 전용이고 약한 참조다. 비워도 된다.
- 뼈대를 복사해 담지 않는다. UE는 미리 보기 메시의 뼈대를 에셋에 담아 메시를 바꾸면 에셋이 바뀐다. Rocks는 이름만 담고 메시에 연결할 때 찾는다.
- 사슬은 IK를 푸는 데 쓰지 않는다. 이름과 두 본이 있고 이름이 앞과 겹치지 않은 것만 실행 사본에 담는다. 목표가 잘못된 사슬은 남는다. 시작 본이 끝 본의 조상인지는 메시에 연결할 때 리타깃이 본다([포즈 리타깃 2.3절](../PoseRetarget/02-Execution.ko.md)).

## 5.2 그래프 노드(IK4b)

노드 `IkRig`다(모듈 `IkRigAnimation`, UE `FAnimNode_IKRig`).

| 속성 | 기본 | 뜻 |
|---|---|---|
| `rig` | — | 에셋. 고르지 않으면 컴파일 오류 |
| `goals[]` | 없음 | 핀으로 줄 목표(아래). 60개까지 |
| `weight` | 1 | 그래프의 다른 섞는 노드와 같은 입력(`AnimationWeightInput`: 수, 참·거짓, 커브) |
| `startsFromReferencePose` | 거짓 | 참이면 입력 pose 대신 기준 pose에서 푼다. 입력 핀이 없어진다. UE는 핀을 두고 이은 것을 무시한다 |
| `maxLod` | −1 | 이 번호보다 먼 LOD에서는 풀지 않는다(2.5절) |

`goals[]`의 한 줄(`AnimationIkGoalPins`):

| 필드 | 기본 | 뜻 |
|---|---|---|
| `name` | — | rig의 목표 이름. 비었거나 겹치면 컴파일 오류 |
| `position`, `rotation` | 참, 거짓 | 핀 `이름.Position`(Vec3, cm), `이름.Rotation`(Vec3, 도)을 보인다 |
| `positionAlpha`, `rotationAlpha` | 거짓, 거짓 | 핀 `이름.PositionAlpha`, `이름.RotationAlpha`(Float)를 보인다. 위치나 회전의 핀이 있을 때만 뜻이 있다 |
| `positionSpace`, `rotationSpace` | `Component` | 값의 공간(2.3절) |

- 그래프의 값에는 회전 타입이 없다. 회전 핀은 X가 roll, Y가 pitch, Z가 yaw다. UE의 벡터를 회전으로 바꾸는 규칙과 같다.
- 핀을 보이지 않는 칸은 그 값을 주지 않은 것이다: 위치 핀이 없으면 위치의 비율이 0이고, 회전 핀이 없으면 회전의 비율이 0이다. 비율 핀이 없으면 1이다. 그래서 위치만 이으면 손의 회전은 애니메이션 그대로다. UE는 숨긴 핀의 값(0, 0, 0)으로 회전까지 돌린다.
- 핀의 키가 목표의 이름에서 나오므로 줄의 차례를 바꿔도 이은 선이 남는다. 목표의 이름에 `.`이 들어도 된다.
- 핀의 차례는 입력 자세, 가중, 그다음 줄마다 위치, 위치의 비율, 회전, 회전의 비율이다.
- 이름이 비었거나 앞줄과 같은 줄은 핀을 내지 않는다. 이름을 적는 동안에도 다른 줄의 핀과 선이 남는다. 그런 줄이 있는 그래프는 컴파일되지 않는다.

**목표가 정해지는 차례.** 목표마다 뒤가 이긴다. 섞지 않고 통째로 바꾼다.

1. 아무도 주지 않음: 본의 자리(비율 0).
2. 노드의 핀.
3. `IkRigComponent`가 준 목표. 꺼진 목표(`isEnabled`가 거짓)도 핀을 이긴다.

핀의 값은 갱신할 때 담아 두고 평가할 때 쓴다. 컴포넌트의 목표는 평가할 때 읽는다. 갱신을 건너뛴 프레임에도 게임이 준 새 자리로 간다.

**한 프레임.**

- 세기가 0이거나 `maxLod`를 넘으면 풀지 않고 입력을 그대로 넘긴다. 세기가 1이면 풀이의 결과, 그 사이면 본마다 입력과 섞는다(위치와 크기는 직선, 회전은 짧은 쪽으로 — 그래프의 다른 섞기와 같은 함수).
- 커브와 이벤트, root motion은 입력의 것이 그대로 나간다. 기준 pose에서 시작하면 커브가 없다.
- 앞 갱신에 쓰이지 않다가 다시 쓰이면 솔버의 기억을 지운다(`Forget`). `maxLod`를 넘었거나 세기가 0인 동안은 지우지 않는다(2.5절). 순간 이동은 보지 않는다. 기억이 component 공간의 방향이라 메시가 옮겨져도 맞다.
- 질의 평가는 기억을 바꾸지 않는다(`IkRigSolveInput::updatesMemory`). 본 몇 개만 물어도 모든 본을 계산해 푼다(IKD20). 손의 목표가 팔꿈치와 골반을 옮기므로, 물은 본만 계산하면 화면과 다른 자리를 답한다.
- 목표의 `sourceBone`이 메시에 없으면 이름마다 한 번 경고한다. 목표는 본의 자리에 머문다(2.3절).
- 유한하지 않은 핀의 값이나 버린 솔버의 결과는 `ReportInvalid`로 알린다. 그 목표만 본의 자리에 둔다.
- 콘솔 변수 `animation.ik_rig.enabled`(기본 참)를 끄면 모든 노드가 입력을 그대로 넘긴다(UE `a.animnode.IKRig.Enable`). IK의 비용을 재거나 문제를 가를 때 쓴다.

**연결.** 메시마다 한 번 `BindIkRig`를 부른다. 캐릭터는 그 연결을 함께 쓴다. 메시에 없는 본의 목표, 쉬는 솔버, rig에 없는 핀의 목표를 여기서 한 번씩 경고로 남긴다([AnimationGraph 22.5절](../AnimationGraph/22-ExtensionDetail.ko.md)). 솔버의 경고에는 에셋에서의 번호를 함께 적는다. rig에 없는 목표와, rig에는 있지만 본이 메시에 없는 목표를 다른 글로 알린다. 그래프의 연결은 실패하지 않는다. IK가 되지 않는다고 캐릭터의 애니메이션이 멈추면 안 된다.

에셋의 실행 자료(`IkRigTemplate`)는 그래프 자료가 갖는다([AnimationGraph 22.1절](../AnimationGraph/22-ExtensionDetail.ko.md)). 에셋을 읽지 못하면 그래프도 읽지 못한다. 다른 참조와 같다.

## 5.3 `IkRigComponent`(IK4c)

소유 Actor의 스킨 메시가 쓰는 목표를 담는다(UE `UIKRigComponent`). 풀이는 그래프 노드가 한다.

```cpp
IkGoal hand;
hand.name = names.leftHand;
hand.positionSpace = IkGoalSpace::World;
hand.position = handle.WorldLocation();
hand.rotationAlpha = 0.0f;   // 손의 회전은 애니메이션 그대로
if (auto set = ikRig.SetGoal(hand); !set) { ... }
...
ikRig.ClearGoals();
```

| 함수 | 하는 일 |
|---|---|
| `SetGoal(goal)` | 이름이 같은 목표를 바꾸거나 더한다. 오류: 이름이 비었거나, 값이 유한하지 않거나, 회전의 크기가 0이면 `InvalidArgument`(앞의 값이 남는다), 할당 실패 |
| `ClearGoal(name)` | 하나를 지운다. 없었으면 거짓 |
| `ClearGoals()` | 모두 지운다. 자리는 남겨, 매 프레임 지우고 다시 주어도 할당하지 않는다 |
| `Goals()` | 지금 담은 목표. C++에만 있다 |
| `SetTargetMesh(mesh)` | 이 메시에만 준다. 비우면 Actor의 모든 스킨 메시에 준다. 속성 `targetMesh`로도 정한다 |
| `SetDrawsGoals(on)` | 목표를 화면에 그린다. 속성 `drawsGoals`로도 정한다 |

- 목표는 지울 때까지 남는다. 매 프레임 다시 주지 않아도 된다. 저장하지 않는다.
- 컴포넌트를 꺼도(`SetEnabled(false)`) 목표는 계속 준다. UE도 그렇다. 멈추려면 `ClearGoals`를 부른다. 다른 Actor의 메시에는 주지 않는다.
- 그래프는 컴포넌트를 모른다. 컴포넌트가 `IAnimationInputSource`를 구현하고, 스킨 메시가 평가 직전에 묻는다([AnimationGraph 22.2절](../AnimationGraph/22-ExtensionDetail.ko.md)). 넘기는 타입은 `IkGoalInput`(목표의 `Span`과 디버그 기록)이다.
- 한 Actor에 스킨 메시가 여럿이면 모두에 준다. `targetMesh`를 정하면 그것에만 준다. 정한 메시가 없어졌으면 아무에게도 주지 않는다. UE는 늘 모두에 준다.
- 메시 하나는 `IkRigComponent` 하나만 듣는다. 둘이 주면 먼저 더한 것을 쓰고, 쓰이지 못한 컴포넌트가 한 번 알린다(IKD17).
- 공간은 받는 메시 기준이다. 메시가 여럿일 때 `Component` 목표는 메시마다 다른 자리다. 같은 자리로 보내려면 `World`를 쓴다.
- 목표를 부드럽게 옮기는 일은 게임이 한다. 노드는 준 자리로 바로 간다.
- 목표는 복제하지 않는다. 서버가 정하는 목표가 필요하면 게임이 값을 복제해 각자 넣는다.
- Sparks에서 `IkGoal`, `IkGoalSpace`와 위의 함수를 쓴다(IKD18). 이름은 문자열이고 대소문자를 가리지 않는다.

```
var hand = IkGoal(Name: "LeftHand");
hand.PositionSpace = IkGoalSpace.World;
hand.Position = handle.WorldLocation();
hand.RotationAlpha = 0.0;
_ = rig.SetGoal(hand);
```

**디버그 표시.** `drawsGoals`가 참이면 노드가 풀 때마다 rig의 목표를 월드의 값으로 기록하고, 컴포넌트가 그릴 때 자기 목표만 골라 그린다.

| 그리는 것 | 뜻 |
|---|---|
| 노란 상자(반 크기 8cm)와 이름 | 비율로 섞은 자리와 회전. 솔버가 본 목표다. 꺼졌거나 `sourceBone`이 메시에 없는 목표는 회색이다 |
| 축 셋(16cm, X 빨강, Y 초록, Z 파랑) | 게임이 준 자리와 회전 |
| 노란 선 | 게임이 준 자리에서 푼 뒤의 본까지. 짧을수록 잘 닿았다 |

- 목표는 손과 발 안에 있을 때가 많으므로 메시에 가려지지 않게 그린다.
- 그리는 도중에 새로 평가하지 않는다. 공급자를 World에 더해 두고 마지막 기록을 그리므로, 멈춘 World에서도 보인다. 멈춘 뒤에 켜면 기록이 없어 다시 움직일 때까지 보이지 않는다.
- 기록은 게임 시간 1초가 지나면 버린다. 노드가 쉬거나(세기 0, LOD) 메시가 없어지면 그때 사라진다.
- 마지막으로 푼 뒤 1초가 지난 목표는 Actor의 자리에 이름을 빨갛게 적는다. rig에 없는 이름, 메시에 없는 본, 쉬는 노드가 모두 여기에 든다.
- 노드의 세기가 1보다 작으면 선의 끝은 섞기 전의 본이다.
- 질의 평가는 기록하지 않는다. 기록할 메모리가 없으면 그리지 않을 뿐이다.
- 모든 컴포넌트에 켜는 콘솔 변수는 `animation.ik_rig.draw_goals`(기본 거짓)다. Shipping에서는 기록도 그리기도 없다.

## 5.4 편집기(IK6)

메시를 보며 본을 골라 목표를 만들고 끌면 바로 결과가 보인다. 솔버 목록에서 차례를 바꾸고 켜고 끈다. 솔버가 움직이는 본을 강조한다. UE `IK Rig Editor`의 구성(뼈대 나무, 솔버 목록, 뷰포트, 세부)을 따른다.

## 5.5 시험

- 솔버마다 UE의 식을 옮긴 시험용 함수와 무작위 입력에서 같다. 1.5절에 적은 곳은 따로 기대값을 쓴다.
- 성질: 본의 길이가 지켜진다(늘이기 말고). 닿을 수 있는 목표에 닿는다. 목표가 본의 자리면 pose가 그대로다(2.3절에 적은 솔버 말고). 메시를 통째로 돌리고 옮겨도 결과가 함께 돌고 옮겨진다. 유한하지 않은 값이 나오지 않는다. 할당하지 않는다.
- 이어 붙이기: 어떤 솔버 뒤에 어떤 솔버를 두어도 앞의 결과가 남는다(IKD3).
- 뼈대: 본이 빠진 메시, 사이에 본이 더 있는 메시, 가상 본, 크기가 다른 본, 길이가 0인 본, 곧게 편 다리, 접힌 다리.
- 에셋(IK3): 검사의 항목마다 틀린 에셋과 맞는 에셋. 읽지 못하는 솔버 칸만 예외다. 참조를 넣을 때 타입을 보므로 시험으로 만들 수 없다. 다른 모듈이 만든 솔버(`IkRigTestFixtures`). 저장하고 다시 읽은 값. 틀린 솔버를 뺀 나머지가 돈다. 연결 하나를 두 캐릭터가 두 스레드에서 함께 쓴다.
- 필요한 본(IK3): 읽지 않아야 할 칸에 NaN을 넣어도 결과가 같고 그 칸이 바뀌지 않는다. 끝 본이 빠진 솔버만 쉰다. 본이 돌아오면 다시 돈다.
- 그래프와 게임(IK4):
  - 노드: 세기 0(입력과 비트까지 같다)·0.5·1(풀이만 한 것과 같다), `maxLod`를 넘은 때, 기준 pose에서 시작, 커브가 그대로 나간다, 다시 쓰일 때 기억을 지운다, 같은 갱신에서 두 번 평가해도 같다, 질의 평가가 다음 결과를 바꾸지 않는다, LOD로 끝 본이 빠진다, 물은 본이 아닌 본의 목표도 질의의 답을 바꾼다, 메시에 없는 `sourceBone`.
  - 핀: 목표마다 넷의 조합, 이름이 겹치거나 빈 목표, 적어 둔 값과 이은 값, 회전의 각도 순서, 목표의 차례를 바꿔도 이은 선이 남는다.
  - 목표의 차례: 핀만, 게임만, 둘 다, 둘 다 없음. 꺼진 목표(`isEnabled`)도 핀을 이긴다.
  - 디버그 표시: 켜고 끄기, 콘솔 변수, 지운 목표, 쓰이지 않은 목표, 시간이 지난 기록, 멈춘 World.
  - 컴포넌트: 목표가 남고 지워진다, 메시 하나에 컴포넌트 둘, `targetMesh`, 메시 둘, 중간에 더한 컴포넌트, 세 공간과 옮기고 돌린 Actor, 유한하지 않은 값, 후처리 그래프, 편집 World, 값을 쓰지 않는 그래프, Sparks 예제.
  - 알림: rig에 없는 핀의 목표와 메시에 없는 본을 한 번만 알린다.

## 5.6 측정(IK5)

측정 프로그램은 `Programs/PoseBench`이다(IKD21). 리타깃의 측정([PoseRetarget 5.7절](../PoseRetarget/05-AssetGame.ko.md))도 이 프로그램이 한다.

- **뼈대.** UE 마네킹과 같은 짜임의 본 70개다: 루트, 골반, 척추 다섯, 목 둘, 머리, 비틀림 본이 있는 팔다리 넷, 손가락 다섯씩, 무기와 발의 IK 본 여섯.
- **풀 것.** 솔버가 없는 rig(본을 읽고 쓰는 시간), 두 다리의 팔다리 솔버, 전신 솔버(목표는 손과 발 넷, 20번 되풀이). 전신 솔버는 목표에서 골반까지의 본만 풀므로 손가락과 비틀림 본은 풀이에 들지 않는다. 목표를 주는 시간도 넣는다.
- **수.** 캐릭터 1명과 100명이다. 100명은 연결을 함께 쓰고 러너와 pose는 따로 갖는다. 한 스레드에서 차례로 푼다. 게임에서는 캐릭터마다 다른 스레드에서 풀 수 있으므로 한 명의 값에 수를 곱해 어림한다.
- **pose.** 미리 만든 pose 16개를 돌려 가며 쓴다. 본마다 0.3라디안까지 돌리고 목표는 본에서 10cm까지 떨어뜨린다. 같은 pose만 풀면 캐시와 분기 예측이 실제보다 잘 맞는다.
- **재는 법.** pose를 복사하는 시간은 따로 재어 뺀다. 여러 번 되풀이해 가장 작은 값과 가운데 값을 함께 적는다. 다른 일이 컴퓨터를 쓰는 동안에도 가장 작은 값은 믿을 수 있다. 푸는 동안 할당이 하나라도 있으면 실패로 끝낸다.

`Development` 구성으로 잰다. 전신 풀이는 UE 5.8에서 같은 조건으로 잰 값과 견준다.

    dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PoseBench -p:Configuration=Development
    PoseBench --characters 100

첫 측정(2026-12-28)이다. 한 명에 드는 시간의 가장 작은 값이고, 단위는 마이크로초다. 다른 빌드가 도는 컴퓨터에서 쟀고, 같은 깃발(`/O2`, 검사 있음)로 이 프로그램만 따로 지었다.

| 풀 것 | 1명 | 100명 |
|---|---|---|
| 본을 읽고 쓰기만 | 1.2 | 1.6 |
| 두 다리(팔다리 솔버) | 2.5 | 2.4 |
| 전신(목표 넷, 20번) | 45 | 45 |

- 전신 풀이는 두 다리의 18배다. 100명이 모두 쓰면 한 스레드에서 4.5ms이므로, 멀리 있는 캐릭터는 `maxLod`로 끄거나 `iterations`를 줄인다.
- 100명이어도 한 명의 값이 거의 그대로다. 캐릭터마다의 메모리가 커서 느려지는 일은 없다.

**UE와 견주기(2026-12-28).** 같은 컴퓨터에서 같은 날 쟀다. UE의 값은 golden을 만들 때 나오는 시간이고([교환 12.3절](../UnrealExchange/12-Tests.ko.md)), 2,000번의 평균이다. 솔버의 몫만 보려고 솔버를 켠 run에서 끈 run(`Ik`)을 뺐다. `PoseBench`는 잠시 고쳐 푸는 막대의 수(여덟), 목표(손과 발 하나씩), 되풀이(40번, 하위 3번)를 golden과 맞췄다.

| 풀 것 | Rocks | UE |
|---|---|---|
| 전신 솔버 | 34 | 30(세 번 재어 27–39) |

- 비슷하다. Rocks가 1할쯤 느려 보이지만 UE의 값이 재는 때마다 그보다 크게 흔들린다. 어디서 차이가 나는지는 재지 않았다.
- 팔다리 솔버는 두 엔진 모두 하나에 1 안팎이라 견줄 만한 차이가 없다.
