# 11. 인스턴스와 애니메이션 노드의 세부(CTR5)

4.1, 4.2, 6.1절의 세부다. rig 하나를 캐릭터 하나에 쓰는 `ControlRigInstance`, 메시의 pose와 주고받는 `RigPoseTransfer`, 애니메이션 그래프의 `ControlRig` 노드를 정한다.

## 11.1 모듈

| 모듈 | 넣는 것 |
|---|---|
| `ControlRig` | `ControlRigBones`, `ControlRigInstance`, `RigPoseTransfer`, `Import Bones` 노드, 오류의 영어 글 |
| `ControlRigAnimation`(새로) | 그래프 노드와 설정, `ControlRigNodeAsset`, CVar, 디버그 표시 |

`ControlRigAnimation`은 `AnimationGraph`, `AnimationRuntime`, `ControlRig`, `World`, `WorldIntegration`을 공개로, `Config`, `ModuleLoader`, `NodeGraph`를 비공개로 쓴다. `ControlRig`는 애니메이션과 World를 모른다. 편집기의 미리 보기(CTR11)와 클립 굽기(CTR12)가 그래프 없이 인스턴스를 쓴다.

## 11.2 메시의 뼈대

```cpp
// 메시 하나의 뼈대다. 바꾸지 않으며 같은 메시를 쓰는 캐릭터가 함께 쓴다.
struct ControlRigBone {
    Name name;
    int32 parent = -1;            // 앞의 본만 가리킨다
    Transform3d local;            // 기준 자세
    bool isSocket = false;
};

class ControlRigBones {
public:
    static Result<SharedPtr<const ControlRigBones>>
    Create(Span<const ControlRigBone> bones, Span<const Name> curves, Allocator& allocator) noexcept;
    Span<const ControlRigBone> Bones() const noexcept;
    uint32 PoseBoneCount() const noexcept;   // 소켓을 뺀 수
    Span<const Name> Curves() const noexcept;
    uint32 Find(Name name) const noexcept;
};
```

- 본의 번호는 pose의 번호와 같다. 가상 본도 pose에 있으므로 본이다. 소켓은 본들의 뒤에 온다. pose와 주고받지 않고 `Import Bones`만 쓴다.
- 부모가 뒤에 있거나 소켓이거나, 변환이 유한하지 않거나, 본의 이름이 비었거나 겹치면 `InvalidArgument`다. 소켓은 이름이 비었거나 본이나 앞의 소켓과 겹치면 뺀다. `Find`는 없으면 `NoBone`이다.
- 커브의 이름은 스켈레톤의 커브 목록이다. 그래프를 연결할 때 받도록 `AnimationGraphMesh::curveNames`를 새로 둔다.

## 11.3 `ControlRigInstance`

```cpp
struct ControlRigInstanceOptions {
    // 만들 때 이름이 같은 본의 Initial에 메시의 기준 자세를 넣는다.
    bool usesMeshReferencePose = false;
};

class ControlRigInstance {
public:
    Result<void> Bind(SharedPtr<const ControlRigData> rig, SharedPtr<const ControlRigBones> bones,
                      const ControlRigInstanceOptions& options = {}) noexcept;

    uint32 FindVariable(Name name) const noexcept;
    RigValueSlot Variable(uint32 variable) noexcept;

    // 만들기를 기다리는 동안 준 값은 기억했다가 만든 뒤에 넣는다.
    Result<void> SetControlValue(Name control, RigControlType type,
                                 const RigControlValue& value) noexcept;

    void RequestConstruction() noexcept;
    // 예약이 없으면 바로 돌아간다. 거짓이면 rig를 쓸 수 없다(11.4절).
    bool ConstructIfRequested(const RigExecuteInput& input) noexcept;
    // 만들 때마다 다른 수다. 요소의 번호를 기억한 쪽이 다시 찾을 때를 안다.
    uint64 ConstructionSerial() const noexcept;

    bool HasEvent(RigEvent event, Name name = Name()) const noexcept;
    RigExecuteResult Execute(RigEvent event, const RigExecuteInput& input) noexcept;
    RigExecuteResult Execute(Name event, const RigExecuteInput& input) noexcept;

    void InterruptState() noexcept;   // Continuous만 처음부터
    void ResetSimulation() noexcept;  // 모든 상태를 처음부터
    Result<void> Reset() noexcept;    // 변수의 기본값, 컨트롤의 처음 값, 만들기 예약

    Result<void> CopyFrom(const ControlRigInstance& source) noexcept;

    RigHierarchy& Hierarchy() noexcept;
    // 앞에서 알린 뒤 새로 난 오류를 로그에 적는다.
    void LogNewFailures() noexcept;
};
```

- `Bind`가 실패하면 앞의 연결이 남는다. 계층의 사본과 실행기를 새로 만든 뒤에 바꾼다. pose와의 짝은 인스턴스가 모른다. `RigPoseTransfer`를 쓰는 쪽이 갖는다.
- 없는 이벤트를 실행하면 아무 일도 하지 않고 `isComplete`가 참이다. rig에 `Backward`가 없는 것은 오류가 아니다.
- `Execute`는 예약된 만들기를 먼저 한다. `Execute(RigEvent::Construction, …)`은 만들기를 예약하고 바로 한다. 만들기의 순서(11.4절)를 건너뛰는 길은 없다.
- `SetControlValue`의 오류: 이름이 없음 `NotFound`, 종류가 다름 `TypeMismatch`, 유한하지 않음 `InvalidArgument`. 값에는 종류가 적혀 있지 않으므로(`RigControlValue`는 수 아홉 개다) 부르는 쪽이 종류를 준다. 만들기를 기다리는 동안에는 만들기가 그 컨트롤을 만들지 아직 모르므로 이름과 종류를 보지 않고 기억한다. 만든 뒤에도 없거나 종류가 다르면 버리고 로그에 적는다.
- `Execute`는 로그를 적지 않는다. 묻는 평가와 시험이 조용해야 한다. 노드가 평가한 뒤 `LogNewFailures`를 부른다. rig의 에셋, 노드의 종류와 번호, 오류, 요소의 이름이 나온다. 명령의 한도에 걸린 이벤트는 그 이름을 적는다. 모두 연결 한 번에 한 번이다. 매 프레임 다시 만드는 rig가 로그를 채우지 않게 하려는 것이다.
- `CopyFrom`은 같은 rig와 같은 뼈대에 연결한 인스턴스에서 계층, 변수, 배열, 노드의 상태, 회차, 기다리는 요청까지 옮긴다. 연결이 다르면 먼저 `Bind`한다. 두 번째부터는 커진 것이 없으면 할당하지 않는다. 실패하면 이 인스턴스는 다시 옮길 때까지 쓸 수 없다.
- 이름 풀은 인스턴스보다 오래 산다. 요소의 글(`NameLease`)을 갖고 있기 때문이다.
- 게임 스레드가 변수를 쓰는 동안 작업 스레드가 실행하지 않는다. 그래프 노드는 갱신에서 값을 모으고 평가에서 넣는다(11.8절).

실행기에 두 가지를 더한다. `RigProgramRunner::CopyFrom`은 같은 프로그램의 실행기에서 값만 옮긴다. 표에 든 주소는 자기 메모리의 것이라 그대로 둔다. `InterruptState`는 이벤트의 회차를 하나 건너뛴다. `Continuous`인 상태는 모두 이어지지 않은 것이 되고 나머지는 남는다.

## 11.4 만들기

4.2절의 순서를 이렇게 한다.

1. 오류의 기록과 노드의 상태를 비운다.
2. 지킬 컨트롤을 적는다: `Current`의 값이나 부모의 가중이 `Initial`과 다른 컨트롤의 이름, 종류, 값, 부모마다의 가중. 기다리던 `SetControlValue`가 있으면 그 값이 이긴다. **앞의 만들기가 끝나지 못했으면 새로 적지 않고** 그때 적은 것을 쓴다.
3. 계층을 에셋의 사본으로 바꾼다.
4. `usesMeshReferencePose`면 이름이 같은 본의 `Initial`에 메시의 기준 자세를 넣는다. 자리를 옮기는 기준은 11.5절의 읽기와 같다. 커브, 피벗, 컨트롤은 그대로다.
5. `Current`를 `Initial`과 같게 하고 `Construction`을 실행한다. `deltaSeconds`는 0이다.
6. `Current`를 모두 `Initial`과 같게 한다. 커브는 비운다.
7. 적어 둔 컨트롤에 부모의 가중을 넣고 값을 넣는다. 가중을 바꿨던 컨트롤은 따르던 부모가 없어졌거나 순환이 되면 처음 값이다. 부모가 다르면 값의 뜻도 다르기 때문이다. 가중이 0이던 부모는 없어져도 된다. 다 넣은 뒤에 적어 둔 것을 버린다.
8. 노드의 상태를 비운다. 오류의 기록은 남긴다. 변수는 그대로다. `ConstructionSerial`에 새 수를 준다. 프로세스에서 하나씩 오르는 수라, 다른 인스턴스에서 만든 것과도 겹치지 않는다.

- 상태를 앞뒤로 비우는 까닭: 만들기와 정방향이 같은 이벤트를 부르면 노드도 같다. 앞의 프레임이 만들기의 결과를 바꾸면 안 되고, 만들기가 정방향의 스프링을 나아가게 해도 안 된다.
- `Initial`과 같은 컨트롤은 지키지 않는다. 메시를 바꾼 뒤 만들기가 컨트롤을 새 손목 자리에 놓았는데 옛 손목의 처음 값이 덮어쓰지 않게 하려는 것이다. UE는 본, 컨트롤, 커브의 자세를 모두 되돌린다(CTRD28).
- **끝나지 못한 만들기.** 명령의 한도에 걸리면 계층이 반만 있다. 인스턴스는 쓸 수 없는 상태가 되고, 실행은 `isComplete`가 거짓이다. `RequestConstruction`, `Reset`, `Bind`가 있거나 한도가 그때보다 커질 때까지 다시 하지 않는다. 매 프레임 명령 백만 개를 헛돌지 않게 한다. 메모리가 모자라 실패한 것은 다음 실행에서 다시 한다. 만들기의 노드가 메모리를 얻지 못한 것(`RigExecuteResult::isOutOfMemory`)도 같다. 그대로 쓰면 본이 빠진 rig가 다음 만들기까지 남는다. 노드의 다른 실패는 만들기를 막지 않는다.
- **서로 부모를 바꾼 컨트롤.** `A`가 `B`를 따르던 것을 `B`가 `A`를 따르게 바꾸었으면, 하나씩 되돌리는 동안에는 순환이다. 막힌 것은 남겨 두었다가 다른 것을 되돌린 뒤 다시 한다. 한 바퀴를 돌아도 하나도 되돌리지 못하면 되돌린 뒤의 모습이 순환인 것이므로(만들기가 부모를 바꾸었다) 앞의 하나를 처음 값으로 두고 이어 간다. 결과가 요소의 차례에 달리지 않는다.
- 만들기에서 변수를 읽는 rig는 변수를 바꾼 뒤 `RequestConstruction`을 불러야 한다. 변수를 바꿀 때마다 저절로 만들지 않는다. UE도 요청해야 한다. 그래프 노드에는 이것을 대신하는 설정이 있다(11.7절 `rebuildsRig`).

## 11.5 본의 짝과 `RigPoseTransfer`

```cpp
struct RigPoseTransferOptions {
    Span<const Name> inputBones;    // 비면 모두
    Span<const Name> outputBones;
    bool transfersPose = true;
    bool resetsToInitial = true;
};

class RigPoseTransfer {
public:
    Result<void> Bind(const RigHierarchy& hierarchy, const ControlRigBones& bones,
                      const RigPoseTransferOptions& options) noexcept;
    // bones는 pose에 값이 있는 본이다. 오름차순이고 부모가 늘 함께 있다.
    void Read(Span<const Transform3f> pose, Span<const uint16> bones, RigHierarchy& rig) noexcept;
    // rig가 바꾼 본만 pose에 쓰고 그 번호를 돌려준다. pose에는 Read에 준 자세가 들어 있어야 한다.
    Span<const uint16> Write(const RigHierarchy& rig, Span<const uint16> bones,
                             Span<Transform3f> pose, bool& isRejected) noexcept;
};
```

- 이름이 같은 본을 잇는다. 만들기가 더한 본도 된다. 피벗과 컨트롤은 잇지 않는다. 노드가 하나 갖고 `ConstructionSerial`이 바뀌면 다시 연결한다.
- **자리를 옮기는 기준.** 본마다, 읽기와 쓰기를 따로 정한다. 메시의 부모와 rig의 부모가 같은 본이고 그 부모도 같은 방향으로 옮기면 local을 그대로 옮긴다. 둘 다 부모가 없어도 그렇다. 아니면 component 기준의 자리로 옮긴다. 예:
  - 메시에는 있고 rig에는 없는 비틀림 본 아래의 손.
  - rig에서 부모가 컨트롤이나 피벗인 본.
  - `inputBones`가 `foot_l`뿐일 때의 발. local로 옮기면 발이 rig의 처음 다리 끝에 달린다.
  - `outputBones`가 `hand_r`뿐인 팔 IK의 손. 손의 local은 그대로라 local로 옮기면 아무것도 나가지 않는다.

  UE는 노드 하나가 모두 한 방식을 쓰고, 기본 설정에서는 고른 본의 목록을 보지 않는다(CTRD29).
- **읽기.** `resetsToInitial`이면 본의 `Current`를 `Initial`로 되돌린다. 컨트롤과 피벗은 그대로다. 그다음 rig에서 부모인 것부터(`ParentRank`) 입력을 넣는다. 차례는 연결할 때 정해 두고, 컨트롤의 부모가 바뀌어 어긋났으면 다시 정한다. 입력을 받을 본인데 LOD로 빠져 pose에 없으면 `resetsToInitial`과 관계없이 `Initial`의 local이다. 앞 프레임의 결과에 다시 더해지지 않게 한다.
- **쓰기.** 바뀐 본만 쓴다. 읽기가 끝난 바로 뒤 rig에서 도로 읽은 값을 `float`로 줄여 두고, 쓸 때 같은 길로 줄인 값과 비트로 견준다. 같으면 받은 값을 그대로 둔다. `double`로 바꿨다 돌아오거나 정규화한 값이 나가지 않는다.
  - local로 옮기는 본은 local을 견준다. 부모가 움직여도 바뀐 것이 아니다.
  - component 기준인 본은 rig의 자리가 바뀌었거나 **메시의 조상 가운데 하나라도 바뀌었으면** 바뀐 것이다. 나가는 자세에서 구한 부모의 자리로 local을 구한다. 메시에서 `Upper → Fore → Hand`이고 rig의 `Hand`는 뿌리 바로 아래인데 rig가 `Upper`만 돌린 경우다. 바로 위의 `Fore`만 보면 손이 팔을 따라 흔들린다.
  - 본은 읽는데 메시의 부모는 읽지 않고 쓰기만 하면 견주지 않고 언제나 쓴다. 읽은 자리는 메시와 같지만 부모의 자리가 달라 rig의 local이 받은 local과 다르다.
  - 메시의 부모의 크기가 0인 축은 받은 local의 값을 둔다.
- 입력을 받지 않은 본(`inputBones`에 없거나 `transfersPose`가 거짓)은 rig의 값이 언제나 나간다.
- 결과가 유한하지 않거나 `float`로 줄여 넘치면 받은 값을 두고 `isRejected`가 참이다. 회전은 정규화한다.

**커브**는 노드가 옮긴다. `CurveSet`은 `AnimationRuntime`의 것이라 `ControlRig`가 모른다.

- 읽기: `transfersCurves`면 rig의 커브마다 이름이 같은 입력을 넣고, 입력에 없으면 비운다. `transfersCurves`가 거짓이면 `resetsToInitial`일 때만 비운다.
- 쓰기: 값이 있는 커브를 내보낸다. 받은 값과 `float`로 같으면 그대로 둔다. **읽기에서 넣은** 커브를 rig가 비웠으면 뺀다. 넣은 적이 없으면 지우지 않는다. rig에 없는 커브는 그대로 지나간다. `float`를 넘치면 받은 것을 둔다. UE는 rig가 비워도 입력의 값을 남긴다. `Clear Curve`가 아무 일도 하지 않게 되므로 따르지 않는다.
- 평가가 커브를 구하지 않으면(`evaluatesCurves`가 거짓) 내보내지 않는다.

## 11.6 `Import Bones`

`RigExecuteInput::bones`(`const ControlRigBones*`)에서 rig에 없는 본을 기준 자세로 더한다. 만들기에서만 되고, 다른 이벤트면 `NotAllowed`다. `bones`가 없으면 아무 일도 하지 않고 빈 배열을 준다. 메시 없이 여는 편집기의 rig가 오류투성이가 되지 않는다. 인스턴스가 이 값을 채운다.

- 부모부터 더한다. rig에 이미 있는 본은 부모와 자세를 바꾸지 않고 그 아래에 잇는다. 자세를 맞추는 것은 `usesMeshReferencePose`가 한다. UE의 노드는 이미 있는 본에 새 이름을 붙여 하나 더 만든다. 이름이 다른 그 본은 pose와 이어지지 않으므로 따르지 않는다.
- 소켓은 `RigElementKind::Bone`으로 더한다. UE는 옵션을 켜면 Null로 더한다. `Include Curves`면 메시의 커브도 더한다.
- `Items[]`는 이번에 더한 것이다. 요소마다 이름 하나를 찾는 일로 센다.

## 11.7 그래프 노드의 설정

| 필드 | 기본 | 뜻 |
|---|---|---|
| `rig` | | `ControlRig` 에셋 |
| `weight` | | `AnimationWeightInput`. 다른 풀이 노드와 같다 |
| `variables[]` | | 핀으로 낼 변수의 이름, 타입, `rebuildsRig`. 40개까지 |
| `controls[]` | | 핀으로 낼 컨트롤의 이름, 종류. 40개까지 |
| `events[]` | 비움(`Forward` 하나) | 차례로 실행할 이벤트. 만들기는 넣을 수 없다. 8개까지 |
| `transfersPose`, `transfersCurves`, `resetsToInitial` | 참 | 11.5절 |
| `inputBones`, `outputBones` | 비움(모두) | 11.5절 |
| `maxLod` | −1 | 넘는 LOD에서는 입력이 그대로 나간다 |
| `usesMeshReferencePose` | 거짓 | 11.4절. UE는 가져온 본만 바꾸고 메시의 local을 그대로 넣는다. 여기서는 이름이 같은 본 모두이고 부모가 다르면 자리를 맞춘다 |

- 핀의 키는 `Variable.<이름>`과 `Control.<이름>`이다. 그래프의 핀에는 회전과 변환이 없다. 회전은 `Vec3` 핀 하나이고 X가 roll, Y가 pitch, Z가 yaw(도)다(IK Rig 노드와 같다). 변환은 `.Translation`, `.Rotation`, `.Scale` 세 핀이다. 잇지 않은 핀은 핀에 적은 값이고 처음에는 0이다. 크기(변환의 `.Scale`, `Scale`과 `ScaleFloat` 컨트롤)만 1이다. 핀을 두었으면 값은 늘 핀이 정한다. rig의 값을 쓰려면 목록에서 뺀다.
- 핀이 되는 타입은 변수면 `Bool`, `Int`, `Float`, `Vec2`, `Vec3`, `Name`, `Rotator`, `Quaternion`, `Transform`이고, 컨트롤이면 그 종류가 쓰는 성분이다. `Color`, `Element`, `Enum`, 배열은 핀이 되지 않는다.
- 설정에 타입을 적는 까닭: 그래프는 rig 에셋을 읽지 않고 핀을 만든다. 변수가 없거나 타입이 다르거나 밖에서 쓸 수 없으면(`isPublic`이 거짓) 연결할 때 경고하고 그 핀을 쓰지 않는다. 컨트롤은 만들기가 더할 수 있으므로 연결할 때 보지 않고, 만든 뒤 없거나 종류가 다르면 로그에 핀마다 한 번 적는다. 다시 만들어도 되풀이하지 않는다.
- **`rebuildsRig`**: 이 변수의 핀이 마지막으로 만들 때의 값과 다르면 만들기를 요청한다. 손가락의 수처럼 만들기가 읽는 변수에 켠다. 매 프레임 바뀌는 값에 켜면 매 프레임 만들므로 도움말에 적는다. 넣지 않은 값(rig에 없는 변수, 유한하지 않은 핀)은 견주지 않는다.
- 변수와 컨트롤은 이름이 같아도 된다. 핀의 키가 다르다. 같은 목록 안에서는 겹칠 수 없다. 변환은 키가 셋이므로 `Aim`이 변환이면 `Aim.Translation`이라는 이름도 함께 쓸 수 없다. 노드의 핀을 만들지 못하고 `InvalidArgument`다.
- 그래프의 `Name` 핀은 이름의 번호만 나르고 처음 적은 대소문자를 나르지 않는다. 변수에 넣을 때 `NamePool::TryFindIdentity`로 되찾는다. 이름 풀에 처음 들어온 표기가 된다. 이름을 견주는 결과는 같다.
- rig를 실행 중에 바꾸는 핀은 두지 않는다. 그래프 층을 바꾼다. UE의 커브로 변수를 움직이는 것은 rig의 커브 요소로 한다.
- 에셋을 읽지 못하면(컴파일하지 않은 rig) 메모리 부족이 아닌 한 그래프를 막지 않는다. 읽는 함수는 빈 `ControlRigNodeAsset`으로 성공하고, 연결할 때 경고하고, 노드는 입력을 그대로 낸다. rig 하나가 틀렸다고 캐릭터의 애니메이션이 모두 멈추지 않는다. 메시의 뼈대를 rig가 쓸 수 없을 때(본의 한도를 넘는 것 등)도 같다.
- 메시에 없는 스켈레톤 본은 이름마다 경고한다. rig를 만들며 손으로 더한 본은 알리지 않는다. 이것을 가리려고 `ControlRigElement::isFromSkeleton`을 편집기 전용에서 실행 자료로 옮기고, `ControlRigData::skeletonBones`에 그 본의 번호를 둔다.
- 서술: `needsEveryBone`과 `readsCurves`가 참이다. 가산 pose를 이으면 컴파일 오류다.

## 11.8 갱신과 평가

노드는 다음 평가에 줄 것을 **기다리는 일**로 모은다: 지난 시간, 끊김, 처음으로 되돌리기, 핀의 값, World의 시간. 진짜 평가가 끝나면 비운다.

**갱신**(`Update`)

1. 입력을 갱신한다.
2. 다시 시작했으면(`IsRestarted`) 지난 시간을 0으로 하고 "끊김"을 표시한다.
3. 가중이 0이거나 LOD를 넘거나 `animation.control_rig.enabled`가 꺼졌으면 2와 같이 하고 끝낸다.
4. `DeltaSeconds`를 지난 시간에 더한다. 쌓인 시간이 있었는데 0.5초를 넘으면 "끊김"을 표시하고 지난 시간을 이번 `DeltaSeconds`로 한다. 건너뛰지 않은 느린 프레임 하나는 0.5초보다 길어도 끊지 않고 그대로 준다. 화면 밖에서 오래 평가하지 않던 캐릭터의 스프링이 1분을 한 번에 가지 않는다.
5. 핀의 값과 World의 시간을 적는다. World의 시간은 `AnimationUpdateContext::WorldSeconds()`를 새로 두어 얻는다.

그래프의 `Reset`은 할당할 수 없고 실패를 알릴 수도 없다. 노드는 "처음으로 되돌리기"만 표시하고 다음 평가가 `ControlRigInstance::Reset`을 부른다.

**평가**(`Evaluate`)

1. 입력 pose를 받는다. 쉬는 중이거나 rig가 없으면 그대로 낸다.
2. rig의 자리(`rigToWorld`)는 `Options().componentToWorld`다. 쓸 수 없는 변환이면 `ReportInvalid`를 부르고 입력을 낸다.
3. 되돌리기, 끊김의 차례로 한다. 컴포넌트가 앞의 진짜 평가보다 `teleportDistance`보다 멀리 옮겨졌어도 끊김이다. 끊김은 `InterruptState()`다. 변수와 컨트롤은 그대로다.
4. 변수의 핀을 넣는다. `rebuildsRig`인 것이 바뀌었으면 만들기를 요청한다.
5. 예약된 만들기를 한다. 쓸 수 없는 rig면 입력을 낸다. 새로 만들었으면 짝을 다시 잇는다.
6. 컨트롤의 핀을 넣는다.
7. 본을 되돌리고 입력을 넣는다. 커브를 넣는다.
8. `events[]`를 차례로 실행한다.
9. 모두 끝까지 돌았으면 바뀐 본, 커브, 속성(17.7절)을 꺼낸다. 하나라도 멈췄으면 입력을 그대로 낸다.

- **변수, 만들기, 컨트롤, 본의 차례인 까닭**(CTRD27). 만들기가 핀으로 받은 변수를 읽는다. 컨트롤은 만들기가 더할 수 있다. rig에서 컨트롤 아래에 있는 본은 컨트롤보다 나중에 입력을 넣어야 받은 자리에 있다. 거꾸로 하면 핀의 값이 바뀐 프레임에만 본이 함께 움직인다.
- **이벤트의 시간.** 서로 다른 이벤트는 저마다 지난 시간을 모두 받는다. 목록에 같은 이벤트가 또 있으면 그때는 0이다. rig에 없는 이벤트는 건너뛴다. 노드는 이벤트 하나에 속하므로 두 번 나아가지 않는다. 두 이벤트가 함께 부르는 이벤트 안의 노드만 두 번 나아간다(4.4절).
- **가중.** 1보다 작으면 바뀐 본만 입력과 rig의 결과를 local에서 섞는다(`BlendTwoPoses`, IK Rig 노드와 같다). 커브는 입력과 결과의 차이에 가중을 곱해 더하고, 없는 쪽은 0으로 본다. 가중이 있는 동안 rig가 뺀 커브는 남는다.
- **건너뛴 프레임.** 갱신만 하고 평가하지 않은 프레임의 시간은 쌓였다가 다음 평가에 한꺼번에 들어간다.

**묻는 평가**(`isQuery`)는 다음 평가의 결과를 바꾸면 안 된다. 갱신 한 번에 두 번째로 오는 평가도 똑같이 다룬다. 상태가 두 번 나아가지 않는다.

- 마지막 진짜 평가의 입력과 결과(pose, 커브, 속성, 본의 목록, 컴포넌트의 변환)를 기억한다. 자리는 연결할 때 모든 본의 수만큼 잡는다. 그 뒤로 갱신이 없었고, 컴포넌트의 변환이 같고, 두 목록에 함께 있는 본과 커브의 입력이 비트로 같고 그 본들의 속성이 같으면 기억한 결과를 준다. 속성이 한쪽에만 있으면 다른 입력이다. rig가 속성이 있는지도 읽기 때문이다. 기억에 없는 본은 입력을 그대로 낸다. LOD로 빠져 화면에도 rig의 결과가 나가지 않은 본이다. 모든 본을 묻는 질의가 여기에 든다.
- 아니면 두 번째 인스턴스에 `CopyFrom`으로 옮겨, 기다리는 일을 똑같이 주고 거기서 실행한다. 기다리는 일은 비우지 않는다. 만들기도 두 번째 인스턴스에서만 하고 첫 인스턴스의 예약은 남는다. 만들기가 시간과 컴포넌트의 자리를 읽을 수 있어, 먼저 만들면 결과가 달라진다. 두 번째 인스턴스와 그 짝은 처음 필요할 때 만든다.
- 이미 평가한 뒤에 다른 입력으로 물으면 지난 시간이 0이다. 시간 없이 실행한 횟수로 나아가는 노드(`Per Second`를 끈 `Accumulate`, 14.3절의 "실행마다")는 그 답에서만 한 걸음 더 나아가 있다.
- 묻는 평가도 순간 이동을 본다. 컴포넌트가 `teleportDistance`를 준다. 보지 않으면 순간 이동한 프레임의 답이 곧 나갈 화면과 다르다.
- 묻는 평가는 모든 본을 받지만 rig에는 화면에 나갈 본(`AnimationGraphEvaluation::shownBones`)만 넣는다. LOD로 빠진 본을 읽는 rig가 물을 때와 화면에서 다른 자리를 읽지 않는다. 빠진 본은 입력을 그대로 낸다.
- 메모리가 모자라 옮기지 못하면 입력을 그대로 낸다.
- 디버그로 그리지 않고 로그를 적지 않는다.

## 11.9 CVar와 디버그

| CVar | 기본 | 뜻 |
|---|---|---|
| `animation.control_rig.enabled` | 참 | 끄면 모든 노드가 입력을 그대로 낸다 |
| `animation.control_rig.max_instructions` | 1,000,000 | 이벤트 하나의 한도. 1,000에서 100,000,000 |
| `animation.control_rig.draw` | 거짓 | 디버그 노드가 그린 것을 화면에 보인다 |

디버그 노드가 그리는 것은 작업 스레드에서 나온다. 노드마다 기록을 하나 두고 선, 점, 글을 rig의 자리로 모은다. 진짜 평가를 시작할 때 비운다. World의 Subsystem이 그릴 때 노드의 상태를 읽어 컴포넌트의 변환으로 옮긴다(`PoseRetargetDebugSubsystem`과 같다). World가 멈춰도 보인다. `draw`가 꺼져 있으면 `RigExecuteInput::debug`가 비어 비용이 없다. 디버그 그리기가 없는 빌드에는 Subsystem이 없다.

노드가 보이는 상태는 rig의 에셋, 마지막 결과(끝까지 돌았는지, 오류의 수, 바뀐 본의 수), 쉬는 까닭, 기록이다. 갱신만 하고 아직 평가하지 않았으면 쉬는 까닭이 그것을 말한다.

`ControlRigComponent`(12장)도 같은 Subsystem이 그린다. `draw`나 그 컴포넌트의 `drawsDebug`가 켜져 있으면 컴포넌트의 변환으로 그리고, 위에 글을 놓는다. 글은 에셋, 돌지 않는 까닭, 노드 오류의 수, 쓰이지 않는 잇기의 수, 노드가 적은 글이다. 만들기와 풀기가 같은 프레임에 그린 것은 함께 보인다. 쉬는 rig(12.5절)에서 표시를 켜면 한 번 풀어 그리고, 그 그림이 남는다. 돌지 않거나 풀이가 한도에 걸리면 그림과 노드의 글은 보이지 않는다.

6.4절의 통계와 Trace는 미룬다. 애니메이션 그래프의 다른 노드에도 아직 없다. 그래프가 노드마다 재게 될 때 함께 한다.

## 11.10 시험

- **만들기**: 순서의 단계마다 그것이 없으면 틀리는 rig 하나씩. 컨트롤의 값을 지키는 것과 지키지 않는 것, 부모를 바꾼 컨트롤, 부모가 없어진 컨트롤, 종류가 바뀐 컨트롤. 만들기가 더하는 컨트롤에 미리 준 값. 한도에 걸린 만들기를 고쳐 다시 했을 때 처음의 값이 남는지. 만들기에서 난 오류가 로그에 나오는지. 할당이 하나씩 실패할 때.
- **짝**: 무작위 메시와 rig(본을 빼고, 더하고, 부모를 바꾸고, 컨트롤 아래에 둔 것)에서 아무것도 하지 않는 rig는 받은 pose를 비트까지 그대로 낸다. 무작위로 본을 움직인 결과를 component 자리로 푸는 단순한 구현과 견준다. 조상만 바뀐 본, LOD로 빠진 본, 고른 본, 크기 0, 유한하지 않은 결과.
- **커브**: 받은 것, 만든 것, 지운 것, rig에 없는 것, 받지 않는 설정, 커브를 구하지 않는 평가.
- **노드**: 가중 0, 0.5, 1. 이벤트 둘의 시간. 건너뛴 프레임의 시간과 그 상한. 가중이 0이었다가 돌아온 스프링, 순간 이동. 컨트롤 아래 본의 자리가 프레임마다 같은지. 핀의 타입마다 하나와 `rebuildsRig`. 읽지 못한 rig.
- **묻기**: 평가 사이에 묻는 평가를 무작위로 넣은 캐릭터와 넣지 않은 캐릭터의 결과가 비트까지 같다. 묻는 평가의 답이 바로 뒤의 진짜 평가와 같다. 만들기를 기다리는 동안, 컴포넌트가 움직인 뒤, 다른 본의 목록으로도 한다.
- **할당**: 두 번째 평가부터 없다. 묻는 평가도 두 번째부터 없다.
- **스레드**: 같은 에셋을 쓰는 인스턴스 여럿을 함께 돌린다.
