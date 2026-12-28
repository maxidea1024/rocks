# 1. 범위

## 1.1 하는 일

- 본, 피벗, 컨트롤, 커브로 이루어진 rig 계층을 갖는다. 요소의 부모를 실행 중에 바꾸거나 여럿을 섞을 수 있다.
- 노드 그래프를 작은 프로그램으로 컴파일해 실행한다. 분기, 반복, 배열, 함수가 있다.
- 이벤트 넷을 실행한다. 만들기(`Construction`)는 요소를 만들고, 정방향(`Forward`)은 컨트롤에서 본을 구하고, 역방향(`Backward`)은 본에서 컨트롤을 구하고, 조작(`Interaction`)은 사람이 컨트롤을 끄는 동안의 일을 한다.
- 애니메이션 그래프의 노드 하나로 pose를 받아 고친다. 컴포넌트로는 메시와 다른 컴포넌트를 rig에 이어 쓴다.

하지 않는 일:

- 게임 규칙을 그래프로 적지 않는다. 노드는 rig 계층과 값만 다룬다. 게임 조건은 자체 언어(Sparks)로 적고 rig의 변수로 넘긴다(계획 24.3절).
- 물리 시뮬레이션을 rig 안에서 풀지 않는다(UE `RigPhysics`는 실험이다). [물리 제어](../ComponentCatalog/09-Plugins.ko.md) CR43에서 다룬다.
- Python으로 rig를 만들지 않는다.

## 1.2 UE 이름 대응

| UE | Rocks |
|---|---|
| `UControlRigBlueprint`, `UControlRig`(에셋과 실행 객체) | `ControlRig`(에셋), `ControlRigInstance`(실행) |
| `URigHierarchy` | `RigHierarchy` |
| `URigHierarchyController` | `RigHierarchyBuilder`(요소를 더하고 빼는 쪽) |
| `FRigElementKey`, `ERigElementType` | `RigElementKey`, `RigElementKind` |
| `FRigBoneElement`, `FRigNullElement`, `FRigControlElement`, `FRigCurveElement` | `RigElementKind::Bone`, `Pivot`, `Control`, `Curve` |
| `FRigSocketElement`, `FRigConnectorElement` | `Socket`, `Connector`(CTR10) |
| `ERigTransformType` | `RigSpace`(`Local`, `Global`)와 `RigPoseKind`(`Initial`, `Current`) |
| `FRigElementWeight`, parent constraint | `RigParentWeight` |
| `FRigControlSettings`, `FRigControlValue` | `RigControlSettings`, `RigControlValue` |
| `URigVM`, `FRigVMByteCode` | `RigProgram`, `RigProgramRunner` |
| `FRigUnit`(USTRUCT 하나가 노드 하나) | `RigNodeType`을 등록한 함수(3.3절) |
| `FRigVMDispatchFactory`(타입마다 펼치는 노드) | 타입을 받는 노드(3.3절) |
| `RigUnit_PrepareForExecution` / `BeginExecution` / `InverseExecution` / `InteractionExecution` | `Construction` / `Forward` / `Backward` / `Interaction` |
| `FAnimNode_ControlRig` | 애니메이션 그래프 노드 `ControlRig` |
| `UControlRigComponent` | `ControlRigComponent` |
| `UControlRigShapeLibrary` | `ControlShapeLibrary`(CTR11) |
| `UModularRig` | 조립 rig(CTR10) |

## 1.3 모듈

| 모듈 | 내용 | 기대는 곳 |
|---|---|---|
| `ControlRig` | 계층, 값, 프로그램, 실행기, 기본 노드, 인스턴스. 애니메이션과 World를 모른다 | `AssetRuntime`, `NodeGraph`, `Curves` |
| `ControlRigTools` | 문서의 노드 등록, 컴파일러, 쿠킹(도구 전용) | `ControlRig`, `NodeGraph` |
| `ControlRigAnimation` | 애니메이션 그래프 노드, `ControlRigComponent`, Sparks 접점 | `ControlRig`, `AnimationGraph`, `AnimationRuntime`, `World`, `WorldIntegration` |

## 1.4 단계

| 단계 | 내용 | 먼저 있어야 하는 것 |
|---|---|---|
| CTR1 | rig 계층: 요소, 변환, 여러 부모, 컨트롤의 값과 제한, 커브, 태그(2장) | — |
| CTR2 | 값 타입, 요소의 메타데이터, 노드 등록, 프로그램 형식과 검사, 실행기(3, 4장). 프로그램은 시험이 손으로 만든다(7장) | CTR1 |
| CTR3 | 에셋, 문서, 컴파일러, 쿠킹, 변수(3, 8장) | CTR2 |
| CTR4 | 기본 노드: 계층 읽고 쓰기, 수학, 흐름, 배열, 디버그 표시(5.1절) | CTR3 |
| CTR5 | 인스턴스와 이벤트, 애니메이션 그래프 노드(4.1, 6.1절, 11장) | CTR4 |
| CTR6 | `ControlRigComponent`, Sparks 접점(6.2절) | CTR5 |
| CTR7 | 풀이 노드: 구속, 두 본 IK, 사슬, 전신 IK, 스프링, 시간에 따라 바뀌는 노드(5.2절) | CTR5 |
| CTR8 | 함수와 접은 그래프, 다른 rig의 함수 쓰기 | CTR3 |
| CTR9 | 충돌 검사 노드와 애니메이션 속성 | CTR6 |
| CTR10 | 조립 rig: 커넥터, 소켓, 모듈 | CTR8 |
| CTR11 | 편집기: 그래프, 계층, 컨트롤 모양과 잡아 끌기 | Strata의 에셋 미리보기 |
| CTR12 | 시퀀스의 rig 트랙, 역방향으로 굽기, 덧씌우는 rig(UE additive, FK rig) | 시퀀스 |
| CTR13 | UE Control Rig 가져오기 | CTR10 |

## 1.5 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| CTRD1 | 애니메이션 그래프나 `PlumeVm`의 실행기를 넓히지 않고 rig 전용 프로그램을 둔다 | 애니메이션 그래프의 값 노드는 부작용과 반복이 없다. `PlumeVm`은 입자 수천 개의 같은 계산을 한꺼번에 하는 기계라 분기와 배열이 맞지 않는다. rig는 요소를 쓰는 차례가 결과를 바꾸는 순차 프로그램이다. 문서, 노드 등록, 진단, 접기는 `NodeGraph`를 함께 쓴다 |
| CTRD2 | 변환은 `double`(`Transform3d`)로 계산하고 pose로 내보낼 때 `float`로 바꾼다 | UE와 같다. 깊은 사슬에서 global과 local을 오가도 오차가 쌓이지 않는다. IK Rig도 같다(`IkPose`) |
| CTRD3 | 요소의 구조는 만들기 이벤트에서만 바뀐다. 그 뒤로는 번호가 그대로다 | UE도 실행 중에는 컨트롤러를 막는다. 노드가 이름을 번호로 한 번만 바꾸면 된다 |
| CTRD4 | 노드 하나는 함수 하나와 핀의 표다. UE처럼 struct 하나가 노드 하나이지 않다 | UE는 `USTRUCT` 필드를 핀으로 쓰고 실행할 때마다 그 메모리를 그대로 넘긴다. Rocks의 등록 방식은 애니메이션 그래프와 같게 한다. 게임이 노드를 더하는 방법이 하나로 같아진다 |
| CTRD5 | 프로그램의 메모리는 인스턴스마다 하나의 연속한 블록과 배열 자리다. 실행 중에는 할당하지 않는다(배열이 처음 커질 때만 빼고) | 캐릭터 수백이 매 프레임 돈다 |
| CTRD6 | 실행 횟수에 한도를 둔다. 넘으면 그 이벤트를 멈추고 오류를 알린다 | UE는 `While`이 없고 `For`의 횟수가 크면 그대로 멈춘 것처럼 보인다. 도구에서 잘못 만든 값으로 편집기가 멈추지 않게 한다 |
| CTRD7 | 부모가 서로를 따르게 되는 부모 바꾸기는 거절하고 앞 부모를 둔다 | UE `CanSwitchToParent`와 같다. UE는 컴파일한 그래프의 의존까지 본다. Rocks는 계층의 부모만 보고, 그래프가 만드는 순환은 노드의 차례로 풀린다 |
| CTRD8 | 이름은 한 종류 안에서 하나뿐이다. 본 `hand_r`과 컨트롤 `hand_r`은 함께 있을 수 있다 | UE와 같다. 키가 종류와 이름이다 |
| CTRD9 | 유한하지 않은 변환과 값은 요소에 쓰지 않는다. 앞 값을 두고 노드를 적어 한 번 알린다 | UE는 NaN을 그대로 퍼뜨려 메시가 사라진다 |
| CTRD10 | 정수는 `int32`, 실수는 `double`, 벡터는 `Vec3d`다. `float` 핀은 없다 | UE도 5.0부터 실수 핀이 `double`이다. 타입이 하나면 바꾸는 노드가 준다 |
| CTRD11 | 상태를 갖는 노드가 한 번이라도 실행되지 않은 프레임이 있으면 다음에 처음부터 시작한다 | UE는 분기에서 빠졌던 스프링이 돌아올 때 옛 자리와 속도에서 튄다. 노드마다 마지막으로 실행한 번호 하나로 알 수 있다 |
| CTRD12 | 값 노드는 한 실행 줄에서 처음 쓰일 때 한 번만 계산한다(3.4절) | UE와 같다. 쓸 때마다 다시 계산하는 쪽이 읽기에는 쉽지만, 옮겨 온 rig의 결과가 말없이 달라진다 |
| CTRD13 | 이벤트가 도중에 멈추면 그 프레임은 입력 pose를 낸다 | 반만 푼 자세보다 rig가 없는 자세가 덜 이상하다. 오류는 로그와 편집기로 안다 |
| CTRD14 | 실행 입력은 하나에서만 받는다. 갈래를 모으는 것은 흐름 노드의 `Completed`다 | UE와 같다. 실행 줄이 나무라 값 노드를 어디서 계산할지가 분명하고 컴파일러가 코드를 두 번 내지 않는다 |
| CTRD15 | 전체 연결과 성분 연결을 함께 둘 수 있다. 성분이 이긴다 | UE는 하나를 이으면 다른 하나를 뗀다. 변환을 받아 높이만 바꾸는 일이 흔하고, 그때마다 풀고 묶는 노드가 필요하지 않다. UE에서 온 문서에는 겹치는 연결이 없어 결과가 달라지지 않는다 |
| CTRD16 | 컨트롤의 설정은 요소 목록과 따로 두고 이름으로 짝짓는다 | 본이 수백이고 컨트롤이 수십인 rig에서 요소마다 빈 설정을 갖지 않는다 |
| CTRD17 | 돌지 않았을 수 있는 출력을 읽으면 경고하고 기본값을 준다. 뒤에 도는 노드의 출력을 읽으면 오류다 | UE는 앞 프레임의 값이 남아 보인다. 프레임을 넘는 값은 변수로 적게 한다 |
| CTRD18 | pose는 새 타입이 아니라 `PoseItem`의 배열이다(9.10절) | 담고, 돌고, 합치는 일이 이미 있는 배열 노드로 된다. UE는 `FRigPose`를 위한 노드를 따로 만든다 |
| CTRD19 | rig의 노드가 새로 만드는 이름에 한도를 둔다: 길이, 모든 rig의 합, 만들기가 아닌 이벤트의 인스턴스마다(10.7절) | 엔진의 이름 풀은 지워지지 않고 한도가 있다. rig 하나의 실수가 엔진의 다른 곳을 막지 못하게 한다 |
| CTRD20 | 곡선은 노드의 속성에 바로 담는다(10.8절) | 에셋을 가리키면 의존 에셋이 생기고 이 모듈이 에셋을 열어야 한다. UE의 기본도 담는 것이다 |
| CTRD21 | 입력이 타입을 정하지 못하는 노드는 속성으로 타입을 고른다. 핀은 그 타입으로 고정된다(9.2절) | `Any`로 두면 핀에 적은 값만으로는 타입을 알 수 없다. 컨트롤에 1을 쓰는 노드 하나도 컴파일되지 않는다. 변수 노드와 같은 방식이다 |
| CTRD22 | 컨트롤의 `Initial`에서 local은 읽을 때도 쓸 때도 `값 × 오프셋`이다(9.3절) | UE는 읽으면 값을, 쓰면 오프셋을 가리킨다. 만들기에서 성분 하나만 바꾸면 컨트롤이 부모의 원점으로 튄다 |
| CTRD23 | 목록에 쓰는 노드는 목표를 모두 정한 뒤 부모부터 쓴다(9.2절) | 하나씩 섞으면 부모를 따라 움직인 자식이 두 번 움직인다. 사슬이 깊을수록 커진다 |
| CTRD24 | 빈 이름은 원점이 아니고 빈 배열은 "모두"가 아니다(9.2절) | 앞 노드가 찾지 못한 결과가 이어졌을 때 뜻이 바뀌지 않게 한다. UE는 둘 다 다른 뜻으로 읽는다 |
| CTRD25 | `Any` 노드에 `Int`와 `Float`를 섞어 이으면 수에 상관없이 `Float`로 계산한다(8.6절) | 반복의 번호를 개수로 나눠 비율을 만드는 일이 흔하다. 이때는 `Int`가 둘이고 `Float`가 하나인데, 많은 쪽을 따라 `Int`로 계산하면 0만 나온다 |
| CTRD26 | 디버그 노드를 쿠킹에서 뺄지는 대상 프로필의 칸이 정하고 기본은 남긴다(9.11절) | 개발 중인 쿠킹 빌드에서도 rig를 그려 보아야 한다. 등록은 빌드마다 같아야 하므로 노드를 빌드에서 없애지는 않는다. UE는 배포 빌드에서 그리는 코드만 빼고 계산은 남긴다 |
| CTRD27 | 그래프 노드는 변수, 만들기, 컨트롤, 본의 차례로 넣는다(11.8절) | 만들기가 핀으로 받은 변수를 읽는다. 컨트롤 아래의 본은 컨트롤보다 나중에 넣어야 프레임마다 같은 자리에 있다 |
| CTRD28 | 다시 만들 때 `Initial`과 다른 컨트롤만 지킨다. 부모의 가중도 함께 지킨다(11.4절) | UE는 모든 요소의 자세를 되돌린다. 메시를 바꾸면 손대지 않은 컨트롤이 옛 손목 자리에 남는다 |
| CTRD29 | 메시와 주고받을 때 local로 옮길지 component 기준의 자리로 옮길지를 본마다, 방향마다 정한다(11.5절) | UE는 노드 하나가 한 방식을 쓴다. 비틀림 본이 빠진 rig나 본 하나만 고른 노드에서 자리가 어긋난다 |
| CTRD30 | 묻는 평가는 인스턴스의 사본에서 한다. 만들기도 그렇다(11.8절) | 만들기와 노드가 시간과 컴포넌트의 자리를 읽는다. 물었다고 다음 프레임이 달라지면 안 된다 |
| CTRD31 | 평가하지 않은 동안의 시간을 쌓아 주되 0.5초를 넘으면 버리고 상태를 끊는다(11.8절) | UE는 마지막 프레임의 시간만 준다. 예산으로 건너뛴 스프링이 느려진다. 다 주면 화면 밖에 오래 있던 스프링이 튄다 |
