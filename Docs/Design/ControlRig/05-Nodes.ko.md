# 5. 노드

이름은 UE의 것을 따라 찾기 쉽게 하고, UE에서 낡은 것으로 표시한 노드는 만들지 않는다. 표의 노드는 모두 엔진 모듈이 등록한다.

## 5.1 기본 노드(CTR4)

핀과 규칙은 [9장](09-HierarchyNodes.ko.md)과 [10장](10-ValueNodes.ko.md)이 정한다. 이 표는 묶음의 목록이다.

| 묶음 | 노드 | UE |
|---|---|---|
| 이벤트 | `Construction`, `Post Construction`, `Pre Forward Solve`, `Forward Solve`, `Post Forward Solve`, `Backward Solve`, `Interaction`, `Connect`, `User Event`, `Run Event` | `RigUnit_*Execution`, `UserDefinedEvent`, `InvokeEvent` |
| 흐름 | 4.3절 | `RigVMFunction_ForLoop`, `Sequence`, `ControlFlow` |
| 변환 | `Get Transform`, `Set Transform`, `Get Relative Transform`, `Set Relative Transform`, `Offset Transform`, 이동·회전·크기만 쓰는 것, 배열로 여럿을 한꺼번에, World와 rig 사이 | `RigUnit_GetTransform` 등 |
| 컨트롤 | 값 읽기와 쓰기, 처음 값, 제한, 오프셋, 모양과 색, 보이기 | `RigUnit_GetControl*`, `SetControl*` |
| 부모 | `Switch Parent`, `Get Parent`, `Get Parent Weights`, `Set Parent Weights` | `RigUnit_SwitchParent` 등 |
| 계층 찾기 | 부모, 자식, 형제, 사슬(시작과 끝), 이름으로 거르기, 있는지, 가장 가까운 요소 | `RigUnit_Hierarchy`, `Item`, `Collection` |
| 만들기 | 본·피벗·컨트롤·채널 더하기, 부모 더하기, 부모 정하기, 지우기 | `RigUnit_DynamicHierarchy` |
| 커브 | 읽기, 쓰기, 지우기 | `RigUnit_*CurveValue` |
| 메타데이터 | 읽기, 쓰기, 지우기, 태그 달기, 태그로 찾기 | `RigUnit_Metadata` |
| pose | 여러 요소의 pose를 값으로 담기, 되돌리기, 섞기 | `RigUnit_HierarchyGetPose` 등 |
| 수학 | `Bool`, `Int`, `Float`, `Vec2`, `Vec3`, `Quaternion`, `Rotator`, `Transform`의 셈, 비교, 보간, 범위 옮기기, 반직선과 평면, 소음, 난수 | `RigVMFunction_Math*`, `Noise`, `Random` |
| 배열 | 만들기, 길이, 읽기, 쓰기, 더하기, 끼우기, 지우기, 찾기, 뒤집기, 합치기, 겹친 것 없애기, 교집합, 차집합 | `RigVMDispatch_Array` |
| 값 | `If`, `Select`, 변수 읽기와 쓰기, `Element` 만들기와 나누기, 이름 붙이기와 바꾸기 | `RigVMDispatch_If`, `Select`, `RigVMFunction_Name` |
| 시간 | 지난 시간, World의 시간, 곡선 읽기, easing | `RigVMFunction_GetDeltaTime`, `AnimEvalRichCurve`, `AnimEasing` |
| 디버그 | 점, 선, 이은 선, 축, 상자, 구, 계층, 값 적기 | `RigVMFunction_Debug*`, `RigUnit_DebugHierarchy` |

- pose는 `PoseItem`의 배열이다(CTRD18).
- 디버그 노드는 배포용 쿠킹에서 빠진다. 그리는 곳은 `RigExecuteInput`이 준다. 없으면 건너뛴다.
- 난수는 씨앗을 노드의 입력으로 받는다. 같은 씨앗과 순서면 어느 기계에서나 같다.
- 수학의 규칙(0으로 나누기, 넘침)은 애니메이션 그래프 13.4절과 같다.

## 5.2 풀이 노드(CTR7)

| 노드 | 하는 일 | 계산하는 곳 |
|---|---|---|
| `Parent Constraint`, `Position`, `Rotation`, `Scale Constraint` | 가중을 준 여러 요소를 따른다. 축마다 끌 수 있고 처음 간격을 지킬 수 있다 | rig |
| `Aim`, `Aim Constraint` | 축을 목표로 돌리고 위쪽을 맞춘다 | rig |
| `Two Bone IK` | 두 마디를 푼다. 늘리기, 극 | `IkRig` |
| `Pole Position` | 풀린 세 본에서 극의 자리를 구한다. IK에서 FK로 맞출 때 쓴다 | rig |
| `FABRIK`, `CCDIK` | 긴 사슬 | `IkRig` |
| `Full Body IK` | 목표 여럿으로 온몸 | `IkRig`의 전신 IK |
| `Spring IK`, `Spring IK Over Time` | 점과 스프링으로 꼬리와 줄 | rig |
| `Distribute Rotation`, `Twist Bones`, `Fit Chain On Curve`, `Slide Chain`, `Chain Reach`, `Chain Wave`, `Chain Pendulum`, `Item Harmonics` | 사슬에 회전과 곡선을 나눈다 | rig |
| `Spring Interpolate`, `Spring Rotation`, `Damp`, `Alpha Interpolate`, `Accumulate`와 갈래 셋(14.3절), `Delta From Previous`, `Average Over Time`(UE `Kalman`), `Verlet`, `Value Over Time`(UE `Time Offset`), `Accumulated Time`(UE `Timeline`), `Toggled`, `Flip Flop`, `Once`, `Timer`, `Time Loop` | 시간에 따라 바뀌는 값 | rig |
| `Multi FABRIK` | 뿌리 하나에서 갈라지는 사슬 여럿 | `IkRig` |
| `Chain Info`, `Modify Transforms`, `RBF Interpolate`, `Spherical Pose Reader` | 사슬의 길이와 비율, 여러 요소를 한꺼번에 고치기, 자세의 가까움으로 값을 섞기 | rig |

같은 문제의 풀이를 두 벌 두지 않는다. IK는 이미 있는 풀이를 부르고, 노드는 계층에서 사슬을 읽고 결과를 쓰는 일만 한다. 풀이는 모두 `IkRig`에 두고 애니메이션 그래프 노드와 함께 쓴다(CTRD39). 핀과 규칙은 [13장](13-SolverNodes.ko.md)과 [14장](14-MotionNodes.ko.md)에, 스플라인 노드는 [15장](15-SplineNodes.ko.md)에 있다.

## 5.3 나중 단계의 노드

- CTR9: `Sphere Trace`, `Line Trace`([17장](17-WorldNodes.ko.md)), 애니메이션 속성 읽기와 쓰기.
- CTR10: 커넥터가 이은 것 읽기, 후보 고르기, 모듈의 이름과 메타데이터, 소켓([18.9절](18-Modules.ko.md)).
