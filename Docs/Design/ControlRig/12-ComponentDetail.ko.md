# 12. `ControlRigComponent`의 세부(CTR6)

애니메이션 그래프 없이 rig 하나를 돌리고, 그 결과를 다른 컴포넌트에 넣는 컴포넌트다. UE `UControlRigComponent`에 해당한다.

예: 크레인의 기둥, 팔, 갈고리가 저마다 정적 메시다. rig에는 본 셋과 갈고리 컨트롤이 있다. 게임은 짐의 자리에 놓은 컴포넌트를 컨트롤에 입력으로 잇고, 본 셋을 정적 메시 셋에 출력으로 잇는다. rig가 팔의 각도를 풀면 메시들이 따라 움직인다.

자기 애니메이션 위에 rig를 얹는 캐릭터에는 이 컴포넌트를 쓰지 않는다. 애니메이션 그래프의 Control Rig 노드(11장)를 쓴다.

## 12.1 필드

| 필드 | 기본 | 뜻 |
|---|---|---|
| `rig` | | `ControlRig` 에셋 |
| `links[]` | | 요소 하나와 컴포넌트 하나를 잇는다(12.2절) |
| `meshLinks[]` | | 스켈레탈 메시의 본과 커브를 이름으로 한꺼번에 잇는다(12.2절) |
| `updatesOnTick` | 참 | 끄면 `Update(seconds)`를 부를 때만 돈다 |
| `resetsToInitial` | 참 | 풀기 전에 본을 처음 자세로 되돌린다. UE와 같이 본만이다 |
| `referenceMesh` | 비움 | 이 컴포넌트의 Actor에 있는 스켈레탈 메시 컴포넌트의 이름. 만들 때 그 메시의 기준 자세를 본의 처음 자세로 쓴다(11.4절). UE `SetBoneInitialTransformsFromSkeletalMesh` |
| `evaluatesOnlyWhenMoved` | 거짓 | 12.5절 |
| `positionThreshold`, `rotationThreshold`, `scaleThreshold` | 0.1cm, 0.5°, 0.01 | 12.5절 |
| `drawsDebug` | 거짓 | 디버그 노드가 그린 것과 rig의 상태를 보인다(11.9절). `animation.control_rig.draw`가 켜져 있어도 보인다 |

- `SceneComponent`다. rig의 공간은 이 컴포넌트의 변환이다. UE는 화면에 그리려고 `UPrimitiveComponent`지만 여기서는 디버그 Subsystem이 그린다. UE의 `bDrawBones`(기본 참)는 두지 않는다. 본은 rig의 `Draw Hierarchy` 노드로 그린다.
- UE `bResetInitialsBeforeConstruction`은 두지 않는다. 만들기는 늘 rig의 처음 값에서 시작한다(11.4절). UE가 이것을 끄는 까닭은 메시에서 가져온 처음 자세가 지워지지 않게 하려는 것이고, 여기서는 `referenceMesh`가 만들 때마다 넣는다.
- `referenceMesh`는 `Import Bones` 노드가 읽는 본도 정한다. 비우면 `meshLinks[]`의 첫 메시, 그것도 없으면 본의 목록이 비어 있다. 이 둘에서는 처음 자세를 바꾸지 않는다: 이름만 같은 다른 비율의 메시에 이은 rig가 말없이 달라지지 않게 한다. 메시가 바뀌면 다시 만든다.
- 게임을 돌리지 않는 편집기 World에서는 실행하지 않는다. 출력이 저장되는 자리를 덮어쓴다. UE `bUpdateInEditor`에 해당하는 미리 보기는 CTR11이다.

## 12.2 잇기

```cpp
// 요소 하나와 컴포넌트 하나를 잇는다.
struct ControlRigLink {
    bool usesOtherActor = false;         // 거짓이면 이 컴포넌트의 Actor에서 찾는다
    WeakObjectRef<Actor> actor;          // usesOtherActor일 때의 Actor
    Name componentName;                  // 다른 Actor면 비울 수 있고, 그때는 루트다
    Name bone;                           // 스켈레탈 메시의 본. 비면 컴포넌트 자신. 커브면 메시의 커브(비면 같은 이름)
    int32 instance = -1;                 // 인스턴스 메시의 번호. 0 이상이면 그 인스턴스
    RigElementKind elementKind;          // Bone, Pivot, Control, Curve
    Name element;
    ControlRigLinkDirection direction;   // Input, Output
    ControlRigLinkSpace space;           // World, Component
    Transform offset;
    float weight = 1.0f;
};
```

- **입력**은 컴포넌트의 자리를 요소의 `Current`에 쓰고, **출력**은 요소의 자리를 컴포넌트에 쓴다. 자식은 함께 움직인다.
- **공간.** `World`면 둘이 세계의 같은 곳에 있게 한다. `Component`면 값을 그대로 옮긴다: 본과 인스턴스는 메시 기준의 자리, 그 밖의 컴포넌트는 붙어 있는 곳(소켓 포함) 기준의 자리가 rig 기준의 자리와 같다. 멀리 떨어진 두 메시가 같은 자세를 하게 할 때 쓴다. UE는 다섯을 고르게 하지만, 일반 컴포넌트와 인스턴스에서는 `World`와 `Actor` 말고는 세계의 값을 rig의 값으로 읽는다. 본에서는 `Component`, `Rig`, `Local`이 같은 뜻이다.
- **오프셋**은 움직이는 쪽의 축에서 잰다. 입력이면 `요소 = 오프셋 × 컴포넌트`, 출력이면 `컴포넌트 = 오프셋 × 요소`다. 예: 손 본에 붙인 칼의 오프셋 (10, 0, 0)은 손의 X축으로 10cm다. UE는 세계(또는 고른 공간)의 원점을 중심으로 곱해서, 회전이 있는 오프셋이 물체를 세계의 원점 둘레로 돌린다. 크기도 옮기므로 크기 2로 만든 메시를 출력으로 이으면 오프셋의 크기를 2로 적는다.
- 축마다 크기가 다르거나 거울인 자리에서는 찌그러짐(shear)을 버린다. 위치는 맞고, 회전과 크기는 가장 가까운 값이다.
- **커브**는 스켈레탈 메시하고만 잇는다. `elementKind`가 `Curve`인 줄이다. 입력은 메시의 마지막 커브 값이고, 없는 커브는 0이다. 공간과 오프셋은 쓰지 않는다. UE는 입력으로 적어도 출력으로 다룬다.

**가중.** 섞는 바탕은 이 잇기가 바꾸기 전의 값이다. 바탕을 기억해 두고, 지금 값이 이 잇기가 마지막에 쓴 값과 다르면 남이 바꾼 것이므로 그 값을 새 바탕으로 한다. 기억은 상대 변환(컨트롤은 컨트롤의 값)으로 한다. UE는 출력을 지금 자리에서 섞어, 0.5를 주어도 몇 프레임이면 목표에 닿고 그 빠르기가 프레임 수에 달린다. 메시의 본은 기준 자세의 local이 바탕이고 커브는 0이 바탕이다. UE는 입력, 본, 커브의 가중을 쓰지 않는다. 0이면 잇지 않은 것과 같고, 0에서 1 밖의 값은 끊어서 쓴다. 함수로 잇기의 목록을 바꿔도 요소와 대상이 같은 줄은 바탕을 지킨다. 그래서 가중만 0으로 바꾸면 바탕으로 돌아간다. 편집기에서 속성을 고치면 바탕부터 새로 잡는다. 출력의 대상이 지워져 같은 이름의 다른 컴포넌트로 바뀌어도 새로 잡는다. 에디터가 다시 만들면서 알려 준 컴포넌트는 같은 대상이라 바탕을 지킨다.

`ControlRigMeshLink`는 메시(위와 같은 세 칸), 방향(기본 출력), 공간(기본 `Component`), 커브도 이을지(기본 참)를 갖는다. 메시와 rig에 같은 이름으로 있는 본(가상 본 포함)과 커브를 모두 잇는다. 가중은 1이고 오프셋은 없다. UE는 본마다 줄을 만들어 두므로 본이 바뀌면 낡는다. 이름이 다른 본은 `links[]`에 적는다. 상태는 `MeshLinkState(index)`로 읽는다.

**같은 것을 둘이 이을 때.** 한 요소에 입력이 둘이거나 한 대상(컴포넌트, 본, 커브, 인스턴스)에 출력이 둘이면 뒤의 줄만 쓰고 경고한다. `meshLinks[]`끼리도 뒤의 것이 이기고, `links[]`는 `meshLinks[]`를 이긴다. 이 둘은 경고하지 않는다. 메시를 한꺼번에 잇고 몇 본만 따로 적는 것이 흔한 쓰임이다. 가중 0인 줄은 메시 잇기에서 그 본을 빼는 데 쓴다: 출력이면 기준 자세로 남고 입력이면 요소가 바뀌지 않는다.

**이름과 저장.** `componentName`은 Actor 안의 오브젝트 이름이다. 이름을 바꾸면 끊긴다. `actor`는 같은 레벨의 Actor만 저장된다(`WeakObjectRef`의 규칙). 다른 레벨의 것은 실행 중에 함수로 잇는다. `usesOtherActor`인데 `actor`가 비었으면 아직 오지 않은 것으로 보고 기다린다. 빈 참조를 자기 Actor로 읽으면 스트리밍으로 상대가 없는 동안 rig가 자기 몸을 움직인다.

### 잇지 않는 것

다음은 그 줄만 건너뛴다. 까닭이 바뀔 때마다 한 번 경고하고, `LinkState(index)`로 읽을 수 있다.

| 까닭 | 다루는 법 |
|---|---|
| 컴포넌트, 본, 요소, 인스턴스가 없다 | 돌 때마다 다시 찾는다. 나중에 더한 컴포넌트나 늦게 온 Actor도 이어진다. 찾기는 할당하지 않는다 |
| 메시를 아직 로드하지 않았다. `actor`가 아직 없다 | 경고하지 않고 기다린다 |
| 이 컴포넌트 자신이다. 출력인데 이 컴포넌트가 그 대상에(대상의 자손에) 붙어 있다 | rig가 움직이면 rig의 공간도 움직여 프레임마다 더 멀어진다. "나란히 붙이라"고 알린다 |
| 본이나 커브의 입력인데 그 메시의 pose를 이 컴포넌트가 준다. 그런 메시를 따라 하는 메시도 같다 | 앞 프레임의 출력을 다시 읽어 회전이 쌓인다. 그래프의 Control Rig 노드를 쓰라고 알린다. 컴포넌트의 자리를 읽는 것은 된다 |
| pose를 주려는 메시의 소켓이나 본 아래에 이 컴포넌트가 붙어 있다 | 메시의 새 pose가 아직 화면에 없어 한 프레임씩 어긋난다. 메시 자신에 붙이라고 알린다 |
| `World` 공간의 출력인데 이 컴포넌트가 pose를 주는 메시의 소켓이나 본 아래에 붙어 있다 | 소켓의 앞 프레임 자리로 셈하게 되어 한 프레임씩 어긋난다. 메시 자신에 붙이거나 부모 기준으로 이으라고 알린다. 부모 기준의 출력은 소켓과 함께 움직이므로 된다 |
| 출력인데 움직일 수 없다(시작한 뒤의 `Static`, `Stationary`), 물리가 움직인다(시뮬레이션), 서버가 움직인다 | 다른 것과 싸우지 않는다 |
| 메시 잇기인데 이름이 같은 본도 커브도 없다 | 메시의 재생을 건드리지 않는다. 메시나 rig가 바뀌면 다시 본다 |
| 메시의 pose를 다른 컴포넌트가 준다(`AlreadyExists`). 다른 메시를 따라 하는 메시다(`Unsupported`) | 돌 때마다 다시 해 본다. 자리가 나면 이어진다 |
| 요소의 종류와 대상이 맞지 않는다(커브를 정적 메시에, 자리가 없는 채널 컨트롤) | |
| 자리를 셈할 수 없다. 출력이 붙은 곳의 크기가 0이거나 결과가 유한하지 않다 | 상태는 `UnusableTransform`이다. 돌 때마다 다시 해 본다 |

부착은 게임이 언제든 바꾸므로 출력마다 프레임에 한 번 부모를 따라 올라가며 본다. 사슬은 대개 서너 칸이다.

### 이은 것의 표

- 메시와 주고받을 본과 커브의 짝은 따로 갖고, 표의 번호(`Serial`)가 바뀔 때만 다시 짝짓는다. 자세를 주는 메시부터 찾는다. 그래야 그 메시를 읽는 입력을 거를 수 있다.
- 이름을 핸들과 번호로 바꾼 표를 갖는다. 등록할 때 만들고, 다음이 바뀌면 다시 한다: 잇기의 목록, rig의 만들기 번호(`ConstructionSerial`), 메시의 에셋(세대 번호), 사라진 컴포넌트. 프레임마다 이름을 찾는 것은 잇지 못한 줄뿐이다.
- 다시 할 때는 새 표를 만들고 달라진 것만 바꾼다. pose를 주던 메시와 Tick 순서는 그대로 남는다. 풀었다가 다시 걸면 메시가 원래의 재생을 한 번 시작한다.
- 인스턴스는 처음 이을 때 번호를 `PrimitiveInstanceId`로 바꾼다. 다른 인스턴스를 지워 번호가 밀려도 같은 것을 움직인다. 그 인스턴스가 없어지면 끊긴다. UE는 번호를 그대로 쓴다.
- 컴포넌트 핸들은 `RemapRegenerationHandles`로 옮긴다(스크립트를 다시 로드할 때).

### 순서

입력을 **움직이는 것**이 먼저, 이 컴포넌트가 그다음, 출력이 뒤에 Tick한다.

- 컴포넌트는 대부분 Tick하지 않는다. 그래서 입력마다 다음을 모아 이 컴포넌트보다 먼저 돌게 한다: 대상과 그 부착 조상 가운데 Tick하는 것, 그것을 움직이는 이동 컴포넌트와 그 Actor의 Tick, 그것을 출력으로 쓰는 다른 `ControlRigComponent`. 이 컴포넌트의 자리를 움직이는 것도 같다. 움직이는 것을 모으는 일은 모션 워핑의 것을 `WorldIntegration`으로 옮겨 함께 쓴다(`CollectComponentMovers`).
- 다른 rig를 찾으려고 World마다 "이 컴포넌트를 움직이는 rig" 표를 둔다(`ControlRigDriverSubsystem`). 표가 바뀌면 그것을 읽는 rig의 순서도 그 자리에서 다시 정한다. 그래서 읽는 rig를 먼저 등록해도 첫 프레임부터 맞는다. 자세를 줄 메시에 rig가 다른 Tick하는 컴포넌트를 거쳐 붙어 있으면 순환이 남는다: World가 경고하고 메시가 한 프레임 늦다.
- 도는 동안 `AddLink`, `SetLinks`, `AddMeshLink`, `SetMeshLinks`로 바꾼 잇기도 그 자리에서 찾아 순서를 건다. 그래서 다음 프레임부터 맞는다. 다음에 돌 때까지 미루면 출력이 먼저 Tick한 뒤라 한 프레임 늦는다. 메시를 잡고 놓는 것과 뗀 잇기의 순서는 다음에 돌 때 바꾼다. 떼었다가 바로 다시 이은 메시를 놓지 않기 위해서다.
- 입력은 `TickEdgeSource::Target`, 출력은 `TickEdgeSource::Framework`로 건다. 출처는 수가 아니라 표시라서, 한 컴포넌트를 여러 번 이어도 한 번만 걸고 한 번만 뗀다.
- 이 컴포넌트가 자세를 줄 메시에 붙어 있으면 부착이 건 순서(부모 뒤에 자식)를 뗀다. 메시가 이 컴포넌트 뒤에 돈다. 메시를 놓으면 되돌린다. 메시의 자리는 이미 정해져 있으므로 잃는 것이 없다. 본이나 소켓에 붙은 것은 거절한다(위의 표).
- 순환이면 World가 그 순서를 걸지 않고 경고한다. 잇기는 그대로이고 값이 한 프레임 늦는다. UE도 잇기를 막지 않는다. 한 컴포넌트를 입력과 출력에 함께 쓰면 입력의 순서만 건다.
- 뒤의 단계(`PostPhysics`)에서 움직이는 입력에는 순서를 걸지 않는다. 걸면 이 컴포넌트와 출력까지 그 단계로 밀려 물리가 새 자리를 놓친다. 입력은 한 프레임 늦다. 이 컴포넌트의 Tick 단계를 `PostPhysics`로 바꾸면 물리로 움직이는 상자를 그 프레임에 읽는다.
- 스켈레탈 메시의 본 입력은 물리를 섞기 전의 애니메이션 pose다. 물리는 그 뒤에 섞인다.
- 게임의 코드가 아무 데서나 옮기는 컴포넌트의 순서는 알 수 없다. 게임이 `AddTickPrerequisite`를 건다.

## 12.3 한 프레임

돌 수 있는지부터 본다. rig가 없거나 로드되지 않았거나, 꺼졌거나, `animation.control_rig.enabled`가 0이거나, 이 컴포넌트의 변환을 뒤집을 수 없으면(크기 0) 돌지 않는다. 앞의 넷이면 pose를 주던 메시를 놓아 메시가 자기 애니메이션으로 돌아간다. 정적 메시는 마지막 자리에 남는다.

1. 표가 낡았으면 다시 잇는다. 잇지 못한 줄을 다시 찾는다.
2. 예약된 만들기를 한다: `beforeConstruction`, 만들기, 다시 잇기, `constructionFinished`.
3. 입력의 자리를 모은다. 아직 쓰지 않는다. `evaluatesOnlyWhenMoved`면 여기서 9로 갈 수 있다(12.5절).
4. `resetsToInitial`이면 본의 `Current`를 `Initial`로 되돌린다.
5. 입력을 쓴다. 바탕으로 되돌린 뒤 목표를 모두 정하고 부모부터 쓴다(CTRD23과 같다).
6. `beforeSolve`를 낸다. 게임은 여기서 본과 컨트롤을 바꾼다.
7. `Forward`를 실행한다.
8. `solveFinished`를 낸다. 여기서 바꾼 값도 출력된다. 출력할 요소의 자리(rig 기준)와 커브를 적어 둔다.
9. 적어 둔 것을 출력에 쓴다.

- **끝나지 못한 실행.** 한도에 걸리면 7에서 멈춘 것으로 보고 8을 하지 않는다. 앞에 적어 둔 출력이 남는다. 그래프 노드는 입력 pose를 내지만(CTRD13) 여기서는 입력 pose라 할 것이 없다. 계층은 반만 풀렸으므로 본을 처음 자세로 되돌리고 상태를 끊는다. 만들기가 실패하면 2에서 멈춘다. 반만 만든 계층의 요소는 다음에 다 만들 때까지 읽지도 쓰지도 않는다(`ElementTransform`은 `NotReady`). 출력은 앞의 것이 남고, 메시도 놓지 않는다. 다시 하는 때는 11.4절과 같다.
- **쓸 수 없는 결과.** 유한하지 않은 출력은 그 줄만 쓰지 않고 한 번 경고한다.
- **만드는 프레임의 입력.** UE는 입력을 만들기보다 먼저 넣어, 만드는 프레임에는 입력이 지워진다. 여기서는 만든 뒤에 넣는다. UE는 이벤트마다 출력을 쓰지만 여기서는 프레임에 한 번이다.
- **시간**은 Tick이 준 것이다. World의 시간 배율이 들어 있다. World가 멈추면 돌지 않는다. UE는 멈춘 동안에도 돈다. `tickWhenPaused`를 켜면 멈춘 동안 시간 0으로 돈다.
- **끊김.** 돌 수 없던 프레임 뒤에 다시 돌 때와 이 컴포넌트가 순간 이동했을 때(`TeleportMode`) `InterruptState`를 부른다. Tick 간격을 1초로 정한 컴포넌트는 끊기지 않는다. 지나간 시간을 한꺼번에 받는다.

### 출력을 쓰는 법

- 출력끼리 붙어 있으면 부모부터 쓴다. 자식을 먼저 놓으면 뒤에 움직인 부모가 자식을 끌고 간다. UE는 목록의 차례대로 쓴다.
- 컴포넌트에는 붙은 곳 기준의 자리, 회전, 크기를 한 번에 쓴다. 이미 그 자리면 쓰지 않는다. `SceneComponent::SetWorldTransform(transform)`을 새로 둔다. 지금의 `SetWorldLocationAndRotation`은 크기를 남긴다.
- 인스턴스는 하나씩 쓴다. 인스턴스 메시의 갱신이 이미 프레임에 한 번 모아 렌더러에 보내므로 따로 모아도 얻는 것이 없다. 쓸어 보기(sweep)는 하지 않는다.
- 이 컴포넌트가 순간 이동한 프레임과 끊긴 뒤의 첫 프레임(처음 도는 프레임도)에는 출력도 순간 이동으로 쓴다. 물리와 모션 블러가 그 사이를 움직인 것으로 보지 않는다.

### 이벤트

이벤트 넷은 게임 스레드에서 난다. 1에서 9까지의 어느 때든(이벤트, 출력을 쓰다가 나는 겹침 통지와 transform 통지) 게임의 코드가 이 컴포넌트를 부를 수 있다.

| 하는 일 | 결과 |
|---|---|
| 변수, 컨트롤 쓰기 | 언제나 된다. `beforeConstruction`에서 쓰면 만들기가 읽는다 |
| 본, 피벗의 `Current` 쓰기 | `beforeSolve`와 `solveFinished`에서 뜻이 있다. `beforeConstruction`에서는 계층이 곧 바뀌므로 `NotReady`다. `constructionFinished`에서 쓴 본은 4가 지운다 |
| `Initial` 쓰기 | `constructionFinished`부터 된다. 다음 만들기까지 남는다 |
| `Execute(이름)` | `beforeSolve`와 `solveFinished`에서 된다. 그 밖에는 `Busy` |
| `RequestConstruction` | 다음 프레임의 2에서 한다. 지금 하면 요소의 번호가 바뀐다 |
| `SetRig`, 잇기 바꾸기, `Update` | `Busy`. 도는 중이 아니면 `SetRig`는 읽지 못했던 같은 에셋을 다시 읽는다 |
| 끄기, World에서 빼기, 지우기(컴포넌트나 Actor) | 남은 일을 하지 않는다. 이벤트와 쓰기 하나마다 확인한다. 꺼진 Actor의 컴포넌트는 스스로 켜져 있어도 꺼진 것이고, `Update`와 `Execute`는 `NotReady`다 |
| 메시를 놓는 동안의 알림(소켓에 붙은 것이 움직인다) | 도는 중과 같다. rig를 놓으면 메시를 모두 놓은 뒤에 지운다 |

`Sparks`의 처리기는 다음 스크립트 단계에서 돈다. 그래서 `constructionFinished`와 `solveFinished`만 내고, 이번 프레임의 출력은 바꾸지 못한다. 컨트롤과 변수를 바꾸면 다음 프레임에 쓴다. 모션 워핑과 같다.

## 12.4 스켈레탈 메시로 내보내기

본이나 커브를 출력으로 이으면 그 메시는 재생하던 것 대신 rig의 pose를 쓴다. UE가 메시의 애니메이션 인스턴스를 `UControlRigAnimInstance`로 바꾸는 것과 같다.

`SkeletalMeshComponent`에 다른 컴포넌트가 pose를 주는 자리를 둔다. 저장하지 않는다.

```cpp
// 이 메시의 pose를 source가 준다. 재생하던 그래프, 클립, 컴포지션을 끝낸다. 오류: 등록된 다른
// 컴포넌트가 주고 있으면 AlreadyExists, 다른 메시를 따라 하면 Unsupported, 등록 전이거나 메시가 없으면
// NotReady, 끝을 받은 처리기가 자리를 놓으면 StaleHandle.
Result<void> TakePose(ObjectHandle source) noexcept;
// 본마다의 local과 커브, 속성을 준다. 복사하므로 부른 뒤에 지워도 된다. 오류: source가 주는 쪽이
// 아니면 StaleHandle, 본의 수가 메시와 다르거나 속성의 본이 메시에 없으면 InvalidArgument, 할당 실패.
Result<void> GivePose(ObjectHandle source, Span<const Transform3f> local, const PoseChannels& channels) noexcept;
// source가 주는 쪽이 아니면 아무것도 하지 않는다.
void ReleasePose(ObjectHandle source) noexcept;
ObjectHandle PoseSource() const noexcept;
```

- **메시가 pose를 갖는다.** 주는 쪽을 부르지 않으므로 rig가 먼저 없어져도 되고, 몇 번을 물어도 같은 답이다. 모든 본을 주므로 LOD가 바뀌어도 빈 곳이 없다.
- **자리는 하나다.** UE는 나중에 돈 것이 이긴다. 놓지 않고 없어지거나 등록이 풀린 쪽은 자리를 막지 않는다.
- **잡는 때.** 첫 온전한 실행의 9에서 잡고 바로 준다. 로드를 기다리는 동안과 첫 실행이 멈췄을 때 메시는 하던 재생을 계속한다. 기준 자세가 한 프레임 보이지 않는다: 잡은 뒤 다음 pose 갱신까지는 보이던 pose가 남는다.
- **놓는 때.** 잇기를 지우거나, 돌 수 없게 되거나(12.3절), World에서 빠질 때다. 메시는 설정대로 처음부터 다시 재생한다. UE도 인스턴스를 새로 만든다. 메시가 World에서 빠질 때는 메시가 스스로 비운다. 다시 등록되면 주는 쪽이 `PoseSource()`를 보고 다시 잡는다.
- 메시의 에셋이 바뀌면 준 pose를 버리고, 새로 줄 때까지 기준 자세다. 잡은 것은 남아서 메시가 스스로 재생을 시작하지 않는다.
- **잡고 있는 동안.** 재생 방식과 그래프를 바꾸는 함수는 값만 적고 놓은 뒤에 쓴다. 클립과 컴포지션을 재생하라는 요청은 `Unsupported`, 전이 요청은 `NotReady`다. 재생된 것처럼 답하지 않는다. 그래프 파라미터는 기억했다가 놓은 뒤에 쓴다. root motion은 없다. 재생 방식의 저장 필드(`animationMode`)는 건드리지 않는다.
- 뒤에 다른 메시를 따라 하게 하면 따라 하는 쪽이 이기고, 그만두면 준 pose가 다시 보인다.
- 그 뒤의 일은 그대로다: 관성 블렌드(잡을 때와 놓을 때 지운다), 후처리 그래프, 물리 섞기, 화면 밖과 예산으로 건너뛰는 프레임, morph와 커브. rig의 출력 위에 후처리 그래프를 얹을 수 있다. 주 그래프와 같은 후처리 그래프는 보통 두 번 돌지 않게 빼지만(AnimationGraph 19.9절), 잡고 있는 동안에는 주 그래프가 돌지 않으므로 쓴다.

**주지 않는 때.** 한 메시로 가는 출력의 가중이 모두 0이면 메시를 잡지 않는다. 메시는 하던 재생을 한다. 가중을 0으로 내리면 놓는다. 다시 만들기를 기다리는 동안에는 잡고 있던 메시를 그대로 둔다. 값도 자리도 지난번과 같으면 다시 주지 않는다.

**주는 pose.** 기준 자세에서 시작한다. 잇지 않은 본은 기준 자세의 local로 부모를 따른다. 이은 본은 component 기준의 자리가 목표와 같게, 이미 놓인 부모 기준으로 바꾼다. 가중은 그 local과 기준 자세의 local을 섞는다. 팔이 짧아지지 않는다. `World` 공간이면 메시의 지금 자리를 쓰고, 메시가 움직이면 다음 프레임에 맞는다.

**메시에서 읽기.** 화면에 나간 마지막 계산(`PoseView`)을 읽는다. LOD로 빠진 본은 계산된 가장 가까운 조상에 기준 자세를 이어 붙인 자리다. 멈춘 옛 값을 읽지 않는다.

**고칠 곳.** 메시가 "무엇을 재생하는가"를 따로 묻는 곳이 여럿이라 하나라도 빠지면 기준 자세로 돌아간다.

| 파일(`WorldIntegration/Private/Components`) | 함수 |
|---|---|
| `SkeletalMeshGivenPose.{h,cpp}` | 자리와 네 함수, 지금 재생하는 방식(`PlaysAsGraph`, `PlaysAsSingleNode`) |
| `SkeletalMeshPoseUpdate.cpp` | `UpdatePose` |
| `SkeletalMeshInertialPose.cpp` | `NeedsPoseEvaluation` |
| `SkeletalMeshClipPlayback.cpp` | `RefreshBoneTransforms`, `EvaluateBasePose`와 `EvaluateBaseCurves`(클립의 자리에 준 pose를 넣는다), 단일 재생의 함수들 |
| `SkeletalMeshSingleNode.cpp` | `RefreshMainPlayback`, `ShowRemainingPose`, 등록과 해제, 메시 바꾸기 |
| `SkeletalMeshAnimationGraph.cpp`, `SkeletalMeshPostProcess.cpp`, `SkeletalMeshAnimationCompositions.cpp` | `animationMode`를 직접 보던 곳, 컴포지션의 재생 조건 |
| `SkeletalMeshBoneQuery.cpp` | `EvaluateAnimationBones` |
| `SkeletalMeshRootMotion.cpp` | `IsPlayingRootMotion`과 뽑는 곳 |
| `SkeletalMeshAnimationText.cpp` | 디버그 글에 주는 쪽을 적는다 |

## 12.5 자리가 바뀔 때만 풀기

`evaluatesOnlyWhenMoved`면 다음 가운데 하나일 때만 12.3절의 4에서 8까지를 한다.

- 입력의 자리(rig 기준)나 커브가 **마지막으로 풀었을 때**와 문턱보다 다르다. UE는 바로 앞 프레임과 견준다. 문턱보다 느리게 움직이는 물체는 아무리 멀리 가도 rig가 돌지 않는다.
- 이 컴포넌트의 변환이 같은 문턱보다 다르다. World의 자리를 읽는 노드가 있을 수 있다.
- 함수로 변수, 컨트롤, 본을 바꿨거나, `Execute`나 `ResetSimulation`을 불렀거나, 만들기를 했거나, 잇기가 바뀌었거나, 끊겼거나, 앞의 실행이 끝나지 못했다. UE는 컨트롤을 바꿔도 돌지 않는다.
  - 같은 값을 다시 준 것은 바꾼 것이 아니다. 프레임마다 같은 목표를 주는 게임에서도 rig가 쉰다. 배열 변수는 견주지 않고 바꾼 것으로 본다.
  - `beforeSolve`까지 바꾼 것은 그 프레임이 이미 읽었다. `solveFinished`에서 옮긴 본은 출력만 바꾸므로 다시 풀지 않는다. 컨트롤, 피벗, 처음 자세, 변수를 바꾸면 다음 프레임에 푼다.

문턱: 위치는 거리, 회전은 두 회전 사이의 각, 크기는 가장 많이 다른 축의 차이다. 커브는 0.001이다. 0이면 조금만 달라도 돌고, 음수면 그 성분을 보지 않는다.

- 풀지 않은 프레임에도 출력은 쓴다(9). 이 컴포넌트나 출력의 부모가 움직였으면 출력의 자리가 달라진다. 이미 그 자리면 아무것도 쓰지 않는다.
- 풀지 않은 프레임에는 `beforeSolve`와 `solveFinished`를 내지 않는다. 매 프레임 컨트롤을 정하는 게임은 밖에서 `SetControlValue`를 부른다.
- 입력이 하나도 없으면 UE는 늘 돈다. 여기서는 위의 규칙 그대로다. 변수로만 움직이는 rig가 쉴 수 있다.
- 입력이 같아도 결과가 달라지는 rig에는 쓰지 않고 매 프레임 푼다. rig마다 한 번 경고한다: 시간을 읽는 노드, World를 묻는 노드(17장), 상태를 갖는 노드(`Cache`는 빼고), `Forward`가 변수에 쓰는 것, `resetsToInitial`이 꺼진 것. 앞의 셋은 `RigProgram::Link`가 `Forward`와 그것이 부르는 이벤트를 보고 한 번 계산해 `ChangesWithoutInput()`으로 준다. 게임이 부르는 이벤트와 만들기는 부른 뒤에 어차피 풀므로 세지 않는다.
- 컨트롤, 피벗, 커브, 메타데이터에 프레임마다 쌓는 rig(예: 피벗을 제 자리에서 조금씩 미는 것)는 알아내지 못한다. 이런 rig에는 켜지 않는다. 쌓을 것은 변수에 둔다.
- `To World Space`와 `To Rig Space`는 이 컴포넌트의 자리만 읽는다. `RigNodeType::changesOverTime`을 끈다. 이 컴포넌트가 움직이면 다시 풀기 때문이다.

## 12.6 함수

```cpp
Result<void> SetRig(const SoftObjectRef<ControlRig>& rig) noexcept;   // Busy
bool IsRigLoadPending() const noexcept;
const ControlRigInstance* Instance() const noexcept;                  // 연결하기 전이면 nullptr

Result<void> SetControlValue(Name control, RigControlType type, const RigControlValue& value) noexcept;
Result<void> SetVariable(Name variable, const RigValueView& value) noexcept;
Result<Transform> ElementTransform(const RigElementKey& element, ControlRigSpace space,
                                   RigPoseKind pose = RigPoseKind::Current) const noexcept;
Result<void> SetElementTransform(const RigElementKey& element, const Transform& transform,
                                 ControlRigSpace space, const ControlRigSetOptions& options = {}) noexcept;

Result<uint32> AddLink(const ControlRigLink& link) noexcept;          // Busy
Result<void> RemoveLink(uint32 index) noexcept;
Result<void> SetLinks(Span<const ControlRigLink> links) noexcept;
Result<void> SetLinkWeight(uint32 index, float weight) noexcept;      // Busy, InvalidArgument
ControlRigLinkState LinkState(uint32 index) const noexcept;

Result<void> Update(double seconds) noexcept;
Result<RigExecuteResult> Execute(Name event, double seconds) noexcept;
void RequestConstruction() noexcept;
void ResetSimulation() noexcept;
```

- `Instance()`는 읽기만 준다. 밖에서 만들기를 요청하거나 계층을 바꾸면 표의 번호가 틀어지고, 바뀐 것을 12.5절이 모른다.
- `ControlRigSpace`는 `World`, `Actor`, `Component`, `Parent`다. rig의 공간은 컴포넌트의 공간과 같으므로 따로 두지 않는다. UE의 `RigSpace`도 "지금은 같다"고 적혀 있다. `Actor`는 Actor의 루트 기준이다. UE는 컴포넌트의 상대 변환만 곱해, 루트에 바로 붙지 않은 컴포넌트에서 틀린다. `Parent`는 `RigSpace::Local`이다. 컨트롤이면 오프셋을 뺀 값이다.
- 요소를 종류와 이름으로 가리키므로 UE의 본, 스페이스, 컨트롤 함수 쌍이 하나가 된다. `options`는 `pose`(`Current`, `Initial`), 가중, 자식을 함께 옮길지다. 컨트롤에 쓰면 제한을 지킨다. UE는 본의 가중을 셈만 하고 쓰지 않고, 스페이스를 컨트롤에서 찾고, 컨트롤의 공간을 두 번 바꾼다.
- `Execute`는 `Named` 이벤트다. 없으면 `NotFound`다. 예약된 만들기를 먼저 하고(이벤트도 낸다), 입력을 넣지 않고 출력도 쓰지 않는다. `beforeSolve`에서 부르면 그 결과가 `Forward`로 이어진다.
- `seconds`가 음수이거나 유한하지 않으면 `InvalidArgument`다. 메시가 이미 Tick한 뒤에 `Update`를 부르면 정적 메시는 바로, 스켈레탈 메시는 다음 프레임에 움직인다.
- `SetLinkWeight`는 섞던 바탕과 잇기의 상태를 지킨다. 입력의 가중이 바뀌면 쉬는 rig도 다시 푼다. 출력의 가중은 풀지 않고 다시 쓰기만 한다.
- **함수로 준 값.** 컨트롤과 변수의 값은 이름마다 마지막 것을 기억한다. 컨트롤의 `Current`를 `SetElementTransform`으로 옮긴 것도 값이다. 로드를 기다리는 동안 준 값은 연결할 때 들어간다. 변수는 연결할 때, 컨트롤은 만든 뒤에 넣는다. 수 하나(`Float`)는 `ScaleFloat` 컨트롤에도 넣는다. 에셋을 다시 저장하거나 `referenceMesh`가 늦게 와서 다시 연결해도 게임이 준 값이 남는다. 게임이 주지 않은 값은 rig의 새 기본값이다. `SetRig`로 다른 rig를 고르면 모두 잊는다. 새 rig에 이름이 없거나 타입이 맞지 않으면 한 번 경고하고 버린다. 메모리가 모자라 다시 연결하지 못하면 다음 프레임에 다시 하고 값은 남는다. 다른 rig를 로드하는 동안 준 값은 새 rig의 것이다. 도는 rig에도 넣어 보고, 맞지 않아도 오류가 아니다. 고른 rig가 없거나 로드에 실패했으면 `NotReady`다. 본에 쓰는 것은 기억하지 않는다. 로드 전이면 `NotReady`다. 만들기를 기다리는 동안에도 컨트롤의 `Current`가 아니면 `NotReady`다. 만들기가 지운다.
- 새 rig를 로드하는 동안 앞의 rig가 돈다. 로드에 실패하면 멈추고 오류를 한 번 적는다. 비우면 바로 멈춘다. 다시 저장된 에셋이 틀렸으면 옛 판으로 계속한다.
- 공통 오류: `NotReady`(연결 전), `NotFound`, `TypeMismatch`, `InvalidArgument`, `Unsupported`(변수의 `isPublic`이 거짓이거나 다른 변수에서 값을 받는다). UE처럼 실패를 단위 변환으로 돌려주지 않는다.

### Sparks

이름은 글로 받는다. 대소문자를 가리지 않는다. 만든 rig에 없는 이름은 `NotFound`이고 이름 풀에 넣지 않는다. 읽는 함수는 없거나 타입이 다르면 `null`이다.

| 함수 | 타입 |
|---|---|
| `SetControl…`, `Control…` | `Bool`, `Int`, `Float`, `Vec2`, `Position`, `Scale`, `Rotator`, `Transform` |
| `SetVariable…`, `Variable…` | `Bool`, `Int`, `Float`, `Name`(글), `Vec2`, `Vec3`, `Rotator`, `Transform`, `Color`. 배열은 없다 |
| `ElementTransform`, `SetElementTransform` | 종류, 이름, 공간. 쓸 때는 가중까지. `Initial`은 없다 |
| `ExecuteRigEvent`, `UpdateRig`, `RequestConstruction`, `ResetSimulation` | `Update`는 스크립트의 생명주기 함수와 이름이 같다. 이벤트가 한도에 걸리면 오류다 |
| `AddLink`, `AddMeshLink`, `RemoveLink`, `RemoveMeshLink`, `SetLinkWeight`, `LinkState`, `MeshLinkState` | 더하는 것은 이름이 글인 `ControlRigScriptLink`, `ControlRigScriptMeshLink`다. `Actor`는 예약된 이름이라 필드가 `OtherActor`다. `null`이면 이 컴포넌트의 Actor다 |

이벤트는 `ConstructionFinished`와 `SolveFinished`다(12.3절).

## 12.7 앞서 할 일

| 어디 | 무엇 |
|---|---|
| `ControlRig` | `ControlRigInstance::IsConstructionRequested()`, `RigProgram::ChangesWithoutInput()`, 계층 밖에서도 쓰는 변환의 셈(`RigTransformMath.h`)을 공개 |
| `World` | `SceneComponent::SetWorldTransform`(크기까지, 순간 이동을 고를 수 있다). 지금 옮기는 것이 순간 이동인지 묻는 `CurrentMoveTeleport`를 `PrimitiveComponent`에서 `SceneComponent`로 옮긴다 |
| `WorldIntegration` | 12.4절의 자리, 움직이는 것을 모으는 함수 |
| `EngineAssets` | rig 에셋의 자리 번호(`ComponentPoseRetargetAssetSlot` 뒤) |
| `ControlRigAnimation` | `EngineAssets` 의존. `World`와 `WorldIntegration`은 공개 의존이 된다. 디버그 Subsystem이 이 컴포넌트도 그린다 |

나누는 차례: CTR6a(메시가 pose를 받는 자리), CTR6b(컴포넌트, 한 프레임, 컴포넌트와 인스턴스 잇기, 순서), CTR6c(메시 잇기, 자리가 바뀔 때만 풀기), CTR6d(함수로 준 값, 다시 연결하기, Sparks, 디버그 표시).

## 12.8 시험

- **값**: 대상(컴포넌트, 본, 인스턴스, 메시 전체, 커브)과 방향과 공간의 모든 짝. 회전하고 크기가 다른 컴포넌트에서 손으로 구한 값. 부모와 자식을 함께 입력하고 함께 출력(목록의 차례 둘 다). 다른 Actor의 컴포넌트.
- **가중**: 0.5로 60프레임 뒤에도 그대로이고 프레임 수와 관계없다. 중간에 남이 옮기면 새 바탕이다. 컨트롤의 입력도 같다.
- **잇지 않는 것**: 표의 줄마다 하나. 경고는 까닭마다 한 번. 나중에 더한 컴포넌트, 놓인 메시, 늦게 온 Actor가 이어진다. 실행 중에 부착을 바꿔 금지된 모양이 됐을 때.
- **순서**: Actor의 Tick이 옮기는 입력, 이동 컴포넌트, Tick하는 메시의 소켓, 정적 메시를 거쳐 이어진 rig 둘(등록 차례 둘 다). 첫 프레임부터 맞는다. 순환이면 한 프레임 늦고 경고 한 번. 게임이 건 순서가 남는다.
- **메시**: 12.4절의 표마다 하나씩, LOD로 빠진 본, 후처리, 물리 섞기, 따라 하는 메시, morph, 본의 질의가 화면과 같은지, 놓은 뒤의 재생, 구간 이벤트의 끝이 한 번, rig와 메시의 Tick 사이에 에셋 바꾸기, 두 컴포넌트가 다투기.
- **이벤트**: 이벤트마다 12.3절의 표의 모든 줄. 요소를 줄이는 만들기를 이벤트 안에서 요청하기. 겹침 통지에서 Actor 지우기.
- **자리가 바뀔 때만**: 프레임마다 문턱의 십분의 일씩 움직이기, 컨트롤 바꾸기, 풀지 않은 프레임의 `ElementTransform`, 출력의 부모만 움직이기, 쓰지 못하는 rig의 네 까닭.
- **시간**: 간격 1초인 Tick에서 스프링이 이어짐, 껐다 켜기, 순간 이동, 멈춘 World.
- **로드**: 차례 네 가지(rig와 메시), 로드 중에 바꾸기와 지우기, 실패, 다시 저장된 에셋, 준 값이 남는지.
- **저장**: 두 목록의 왕복, 복제한 Actor와 프리팹이 자기 쪽 컴포넌트를 가리키는지, 인스턴스를 지워 번호가 밀릴 때.
- **할당**: 두 번째 프레임부터 없다. 할당이 하나씩 실패할 때.
- **Sparks**: 컨트롤과 변수를 쓰고 끝난 뒤의 이벤트를 받는다.
