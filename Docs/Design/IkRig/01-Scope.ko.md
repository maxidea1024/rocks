# 1. 범위

## 1.1 하는 일

- IK Rig 에셋: 목표의 목록과 솔버의 차례를 담는다. 뼈대가 비슷한 여러 메시에 같은 에셋을 쓴다.
- 솔버 여섯 가지(3장, 4장)를 적은 차례로 돌린다. 앞 솔버의 결과가 뒤 솔버의 입력이다.
- 애니메이션 그래프의 노드 하나로 pose에 적용한다.
- `IkRigComponent`로 게임 코드가 목표를 준다.

하지 않는 일:

- 물리 충돌은 보지 않는다. 발이 닿을 땅은 게임이 찾아 목표로 준다.
- 애니메이션 그래프에 바로 두는 작은 IK 노드(UE `TwoBoneIK`, `Fabrik`, `LookAt`)는 애니메이션 그래프의 다음 스펙이 정한다([AGD11](../AnimationGraph/12-Decisions.ko.md)). 그때 3.2절의 계산 함수를 함께 쓴다.
- control과 제약을 노드 그래프로 엮는 일은 CR40(Control Rig 대응)이다.

## 1.2 UE 이름 대응

| UE | Rocks |
|---|---|
| `UIKRigDefinition` | `IkRig`(에셋) |
| `UIKRigEffectorGoal` | `IkRigGoal`(에셋에 적은 목표) |
| `FIKRigGoal` | `IkGoal`(실행 중의 목표) |
| `EIKRigGoalSpace` | `IkGoalSpace` |
| `FIKRigSkeleton` | `IkPose` |
| `FIKRigProcessor` | `IkRigBinding`(메시마다 공유), `IkRigRunner`(캐릭터마다) |
| `FIKRigSolverBase` | `IkSolver` |
| `FIKRigLimbSolver` | `LimbIkSolver` |
| `FIKRigStretchLimbSolver` | `StretchLimbIkSolver` |
| `FIKRigPoleSolver` | `PoleIkSolver` |
| `FIKRigBodyMoverSolver` | `BodyMoverIkSolver` |
| `FIKRigSetTransform` | `SetTransformIkSolver` |
| `FIKRigFullBodyIKSolver`, `FPBIKSolver` | `FullBodyIkSolver` |
| `UIKRigComponent` | `IkRigComponent` |
| `FAnimNode_IKRig` | 그래프 노드 `IkRig` |
| `UIKRigController` | 편집기의 rig 편집 함수(5장) |

## 1.3 결정

| 번호 | 정한 것 | 까닭 |
|---|---|---|
| IKD1 | 풀이는 World도 에셋도 모르는 클래스다. 본 배열과 목표를 주면 본 배열을 돌려준다 | 화면 없이 시험하고, UE 식을 옮긴 시험용 함수와 견준다. 그래프 노드, 리타깃, 편집기가 같은 것을 쓴다 |
| IKD2 | 계산은 double로 한다. pose(`Transform3f`)와는 처음과 끝에만 바꾼다 | UE와 같다. 반복해서 푸는 계산이라 float의 오차가 쌓인다. 바꾸는 비용은 본 수만큼이다 |
| IKD3 | 본을 옮기는 함수는 늘 그 본의 local과 component를 함께 맞춘다 | UE의 몇 솔버는 component만 고쳐서, 뒤 솔버가 자식을 다시 이을 때 옛 local로 되돌아간다(1.5절) |
| IKD4 | 메시마다 한 번만 구할 것(본 번호, 사슬, 전신 솔버의 몸)은 `IkRigBinding`에 두고 캐릭터가 함께 쓴다. 캐릭터마다 있는 것은 `IkRigRunner`의 작업 메모리와 솔버의 기억뿐이다 | 같은 메시의 캐릭터 300명이 에셋을 300번 풀이용으로 바꾸지 않는다. 그래프도 같은 구조다(`AnimationGraphBinding`) |
| IKD5 | 에셋이 틀렸거나 메시에 본이 없으면 그 솔버만 쉬고, 연결할 때 한 번 까닭을 알린다. 나머지 솔버는 돈다 | UE는 필요한 본이 하나라도 없으면 rig 전체를 쓰지 않는다. 손가락이 없는 메시에서 발 IK까지 멈춘다 |
| IKD6 | 매 프레임 할당하지 않는다 | 목표가 바뀌어도 자리는 연결할 때 정한 만큼이다 |
| IKD7 | 결과가 유한하지 않으면 그 솔버의 결과를 버리고 입력을 그대로 쓰고 한 번 알린다 | 목표에 잘못된 값이 와도 캐릭터가 사라지지 않는다 |
| IKD8 | 솔버의 값은 UE와 같은 이름의 뜻과 기본값을 쓴다 | UE에서 옮긴 rig가 같은 모습이어야 한다. 1.5절의 흠만 고친다 |

## 1.4 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| IK1 | 모듈 `IkRig`. `IkPose`, 목표와 섞기, 솔버 다섯(3장). World와 에셋 없이 시험한다 | — |
| IK2 | 전신 솔버(4장) | IK1 |
| IK3 | 에셋 `IkRig`, 검증, 쿠킹, `IkRigBinding`, `IkRigRunner` | IK2 |
| IK4 | 그래프 노드, 목표 전달, `IkRigComponent`, Sparks, 디버그 표시 | IK3, 애니메이션 그래프 push |
| IK5 | 성능 측정 | IK4 |
| IK6 | 편집기: 목표를 끌어 바로 결과를 보고, 솔버와 본 설정을 고친다 | IK4, Strata의 에셋 미리 보기 |
| IK7 | UE `UIKRigDefinition` 가져오기 | IK3, [메시 교환](../MeshUnrealExchange/README.ko.md) |

## 1.5 UE에서 고친 것

읽으면서 찾은 것이다. 시험에 하나씩 넣는다.

| UE | 생기는 일 | Rocks |
|---|---|---|
| 무릎 방향, 본 정하기, 몸통 옮기기 솔버가 고친 본의 local을 맞추지 않는다 | 뒤에 도는 솔버가 자식을 다시 이으면서 앞 솔버의 결과를 지운다 | IKD3 |
| 사슬을 만들 때 번호만 보고(`BoneIndex >= RootIndex`) 시작 본이 정말 조상인지 보지 않는다 | 다른 가지의 본을 고르면 엉뚱한 본이 사슬이 된다 | 조상이 아니면 연결할 때 알리고 쉰다 |
| 무릎 방향, 늘이기 솔버를 다시 준비할 때 자식 목록을 비우지 않는다 | 다시 준비할 때마다 자식을 여러 번 계산한다 | 연결할 때 한 번만 만든다 |
| 두 본 풀이에서 목표가 엉덩이에 너무 가까우면 무릎 자리가 두 길이를 함께 지키지 못한다 | 아랫다리가 늘어난다 | 닿을 수 있는 가장 가까운 거리에서 멈춘다 |
| 무릎 방향 솔버가 세기로 위치를 직선으로 섞는다 | 세기가 0과 1 사이면 뼈가 짧아진다 | 회전을 섞어 위치에 같은 회전을 쓴다 |
| 늘이기 솔버의 길이 합에 시작 본에서 그 부모까지의 길이가 든다 | 다리가 다 펴지기 전에 다 편 것으로 보지 않아 `stretchStartPercent`의 뜻이 달라진다 | 사슬 안의 길이만 더한다 |
| 늘이기 솔버의 길이가 주석과 달리 기준 pose의 것이다 | 크기를 바꾼 뼈대에서 원래 길이로 되돌아간다 | 입력 pose의 길이를 쓴다 |
| 전신 솔버의 각도 제한이 기준 pose의 축을 쓴다 | 입력 pose가 기준 pose와 많이 다르면 엉뚱한 축을 막는다 | 입력 pose의 본 축을 쓴다(4.3절) |
| 목표를 다른 본으로 옮기면 늘이기 솔버의 시작 본이 바뀐다 | 편집기에서 사슬이 뒤집힌다 | 끝 본을 바꾼다 |
| 목표가 본 이름을 비워 두면 에셋에서 찾은 이름을 쓰지 않고 빈 이름으로 본을 찾는다 | `IkRigComponent`로 준 목표가 듣지 않는다 | 에셋의 본을 쓴다 |
