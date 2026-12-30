# 9. 기본 노드: 규칙과 계층

CTR4가 만드는 노드의 핀과 규칙이다. 이 장은 모두에 걸리는 규칙과 계층을 다루는 노드를, [10장](10-ValueNodes.ko.md)은 값을 다루는 노드를 정한다. UE 5.8 `RigVM/RigVMFunctions`와 `ControlRig/Units`의 낡지 않은 노드와 하나씩 견줬다. 만들지 않는 것은 9.12절과 10.10절에 까닭을 적는다.

## 9.1 나누는 차례

| 단계 | 내용 |
|---|---|
| CTR4a | 등록의 틀, 타입을 정하는 규칙(8.6절), 수와 벡터와 참·거짓의 계산, 비교, 상수, 만들기와 나누기(10.1–10.4절) |
| CTR4b | 회전, 변환, 색, 도형(10.5절) |
| CTR4c | 배열, 이름(10.6, 10.7절). `context.Spend`가 여기서 생기므로 CTR4a의 `Sum`, `Average`, `Any True`, `All True`에도 넣는다 |
| CTR4d | 변환, 컨트롤, 부모, 커브(9.3–9.6절) |
| CTR4e | 요소 찾기, 메타데이터와 태그, 만들기(9.7–9.9절) |
| CTR4f | pose(9.10절) |
| CTR4g | 시간, 곡선, 난수, 소음, 디버그 표시(10.8, 10.9, 9.11절) |

단계마다 노드와 시험을 함께 넣는다. 앞 단계만으로도 rig를 만들 수 있다.

## 9.2 모두에 걸리는 규칙

- **자리.** 노드는 `ControlRig` 모듈의 `Private/Nodes/`에 묶음마다 파일 하나로 둔다. `RegisterBuiltInRigNodes(registry)`가 모두 등록한다. 이미 있는 키는 그대로 두고, 중간에 실패하면 모두 되돌린다. 공용 등록표(`EngineRigNodes()`)는 처음 쓰일 때 이것을 부른다. 노드를 더하는 게임 모듈이 `ControlRig` 모듈보다 먼저 부를 수 있기 때문이다. 애니메이션 그래프와 같다.
- **키.** 계층 노드는 `Rig.GetTransform`처럼, 값 노드는 `Rig.Math.Add`, `Rig.Logic.And`, `Rig.Array.Insert`, `Rig.Name.Concat`처럼 적는다. 저장하는 이름이라 나중에 바꾸지 않는다.
- **노드 하나, 타입 여럿.** 같은 일을 하는 노드는 타입마다 두지 않고 `Any` 핀 하나로 둔다. 애니메이션 그래프는 타입마다 노드가 있다(13.4절). 그쪽은 값 노드의 핀을 고정해 파라미터와 상수를 명령 없이 넘기려는 것이고, 여기는 타입을 연결이 정하는 규칙(8.6절)이 이미 있다. UE도 배열, `If`, 비교는 하나이고 수학은 화면에서 하나로 묶어 보인다.
- **타입을 고르는 노드.** 입력이 타입을 정하지 못하는 노드는 속성 `Type`을 갖고 핀이 그 타입으로 고정된다(CTRD21). 컨트롤 값, 메타데이터, `Random`, `Constant` 등이다. 표에 `[Type]`으로 적는다. 핀에 값을 바로 적을 수 있고 성분 핀도 있다. 핀에서 끌어 만들면 그 핀의 타입을 갖는다. 회전 핀이면 컨트롤 값은 `Rotator`, 벡터 핀이면 `To World Space`는 `Position`이다. `Any`로 두면 핀에 적은 값만으로는 타입을 알 수 없어, 컨트롤에 1을 쓰는 노드 하나도 컴파일되지 않는다.
- **성분.** `Any` 핀에는 성분 핀이 없다. `Lerp`의 결과에서 Z만 읽거나 `Add`에 (0, 0, h)를 넣을 때는 `Break Vector`와 `Make Vector`를 쓴다(10.4절).
- **일부만 쓰는 노드.** 변환을 읽는 쪽은 성분 핀이 있으므로 `Get Translation` 같은 노드를 두지 않는다. 쓰는 쪽은 나머지 성분을 지켜야 하므로 따로 둔다.
- **요소 핀**의 기본값은 빈 이름이고, 빈 이름은 없는 요소다(`MissingElement`). 원점을 뜻하지 않는다. 앞 노드가 요소를 찾지 못했을 때 무기가 조용히 원점으로 떨어지지 않게 하려는 것이다. 원점은 따로 고른다. 예외는 만들기 노드(9.9절)의 `Parent`뿐이다. 거기서는 빈 이름이 부모 없음이다.
- **"모두"는 따로 고른다.** 요소의 목록을 받는 노드는 `All Items`(기본 참)가 거짓일 때만 `Items`를 본다. 빈 배열은 0개다. 빈 배열을 "모두"로 읽으면, 얼굴이 없는 캐릭터에서 얼굴의 목록이 비었을 때 온몸에 쓴다.
- **실패.** 못 한 일은 `context.Fail`로 알리고 출력은 기본값으로 둔다. "없을 수 있는 것"을 묻는 노드(`Item Exists`, `Get Metadata`, `Find In Array`)는 알리지 않고 `Found`를 거짓으로 한다. 요소를 다루다 실패하면 그 요소의 키를 함께 알린다. 배열의 몇 번째가 틀렸는지 로그로 알 수 있다.
- **하나가 틀린 배열.** 배열로 여럿을 다루는 노드는 틀린 항목만 건너뛰고 나머지를 한다. 읽는 노드는 그 자리에 기본값을 넣어 번호가 밀리지 않게 한다. 예외는 사슬이다. 하나를 빼면 다른 모양이 되므로 사슬 전체를 쓰지 않는다(13.3절).
- **유한하지 않은 값**을 요소에 쓰면 쓰지 않고 `NotFinite`다(CTRD9). `Weight`가 NaN일 때도 같다. 읽은 변환이 유한하지 않으면 그 자리는 항등이고 `NotFinite`다. 값을 그대로 담고 옮기기만 하는 변수, 배열, 메타데이터는 막지 않는다. 계산하거나 요소에 쓰는 노드에서 걸린다.
- **가중.** `Weight`의 기본은 1이고 0에서 1로 자른다. 아주 작으면(1e-8 이하) 아무것도 하지 않고, 1이면 섞지 않고 그대로 쓴다. 그 사이는 앞의 값과 섞는다. 이동과 크기는 직선으로, 회전은 짧은 쪽의 slerp다(UE와 같다). 컨트롤의 각도 셋은 성분마다 직선이다. slerp로 섞으면 370°로 가는 도중에 10° 근처를 지나다 끝에서 튄다.
- **여럿을 함께 쓰기.** 목록에 쓰는 노드(`Set Transforms`, `Set Pose`)는 모든 항목의 목표를 먼저 정한 뒤, 지금 계층에서 부모인 것부터 쓴다. 하나씩 읽고 쓰면 부모를 따라 이미 움직인 자식을 다시 섞어 두 번 움직인다. 예: 부모 0→10, 자식 10→20을 반만 쓰면 자식은 15여야 하는데 17.5가 된다.
- **빈 이름인 글.** `_`와 숫자만 있는 글(`_2`)은 이름 풀에서 빈 이름이다(UE의 `FName`처럼 번호로 읽는다). `Get Items`의 `Name Contains`에 `_2`를 적으면 모두가 나오므로 `*_2`로 적고, `Replace Items`에는 `finger_1`처럼 앞의 글을 함께 적는다. 도움말에 적는다.
- **일의 셈.** 배열, 찾기, pose 노드는 다룬 만큼을 `context.Spend`로 명령에 더한다(7.6절). 그러지 않으면 긴 배열을 반복 안에서 고치는 rig가 명령의 한도에 걸리지 않고 편집기를 멈춘다.
- **핀의 기본값**은 표에 적은 것이다. 적지 않은 것은 그 타입의 기본값이다. 나중에 바꾸면 노드의 버전을 올린다.

### 새로 드는 접점

```cpp
struct RigExecuteInput {
    double deltaSeconds = 0.0;
    // World의 시간(초)이다. 멈추면 함께 멈춘다. 되풀이해 만든 결과가 같도록 벽시계를 쓰지 않는다.
    double worldSeconds = 0.0;
    // rig의 원점이 World의 어디인지다. 대개 컴포넌트의 변환이다.
    Transform3d rigToWorld;
    uint64 maxInstructions = 1000000;
    // 디버그 노드가 그리는 곳이다. nullptr이면 디버그 노드는 아무 일도 하지 않는다.
    RigDebugOutput* debug = nullptr;
};
```

`RigNodeContext`에는 다음을 더한다.

| 함수 | 하는 일 |
|---|---|
| `WorldSeconds()`, `RigToWorld()`, `Debug()` | 위의 입력 |
| `NodeIndex()` | 프로그램에서 이 노드의 번호. `Print`가 쓴다 |
| `Iteration()` | 반복 안의 차례 번호(7.5절). 밖이면 0. 상태를 갖는 노드와, `debug`가 있을 때의 `isDebug`인 노드에서만 센다. 다른 노드가 있는 반복까지 세면 그만큼 느려진다 |
| `IterationKey()` | 차례를 섞은 수(7.5절). 앞의 실행과 상관없이 같은 차례면 같다. 세는 때는 `Iteration()`과 같다 |
| `Spend(count)` | 명령의 수를 더한다. 한도를 넘으면 거짓이고, 노드가 끝나면 이벤트가 멈춘다 |
| `Scratch<T>(count)` | 인스턴스가 빌려주는 임시 배열. 노드의 함수가 끝나거나 다시 부를 때까지 쓴다. 커질 때만 할당하고, 실패하면 `OutOfMemory`를 알리고 비어 있다 |
| `ElementText(element)` | 요소 이름의 글자. 계층의 구조가 바뀐 뒤 처음 부를 때 한 번 만든다. 이름 풀의 잠금을 요소마다 지나지 않는다 |
| `NameText(name)`, `MakeName(text)` | 이름의 글자를 읽고 새 이름을 만든다(10.7절) |
| `Cache<T>()` | `stateUse`가 `Cache`인 노드의 기억. 메모리를 얻지 못했으면 `nullptr`이다(4.4절) |
| `Fail(error, element)` | 요소의 키를 함께 적는다(4.6절) |

이름 풀은 프로그램을 연결할 때 받은 것이다. 프로그램의 이름과 다른 풀을 쓸 수 없으므로 실행기가 따로 받지 않는다. 새로 만드는 이름의 수는 `RigNameBudget`이 세고, 엔진의 모든 rig가 `EngineRigNameBudget()`을 함께 쓴다. `RigProgramRunner::Create`에는 시험만 다른 것을 준다. `RigNodeType`에는 다음을 더한다: 찾는 말 `keywords`(UE의 이름을 넣는다. 예: `Pivot`에 "Null", `Lerp`에 "Interpolate"), 상태의 종류 `stateUse`(4.4절), 시간이나 World에 따라 결과가 달라지는지 `changesOverTime`(6.2절), 디버그 노드인지 `isDebug`. `RigNodePin`에는 `Any` 핀의 기본값이 성분마다 1인지를 더한다. `Multiply`의 `B`가 0이면 새로 놓은 노드가 늘 0을 낸다.

노드가 핀에 쓰는 열거형은 `ROCKS_ENUM`이어야 한다. 새로 드는 것은 `RigControlValueType`(9.4절), `RigSpaceValueType`(9.3절), `RigElementFilter`, `RigTextMatch`(9.7절), `RigParentTarget`(9.5절), `RigAxis`, `RigClampShape`(10.5절), `RigEaseType`(10.8절)이다.

## 9.3 변환

`Space`의 기본은 `Global`, `Initial`은 거짓, `Move Children`은 참이다.

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Get Transform` | `Item`, `Space`, `Initial` → `Transform` | |
| `Set Transform` | `Item`, `Space`, `Initial`, `Value`, `Weight`, `Move Children` | 아래 |
| `Set Translation`, `Set Rotation`, `Set Scale` | 위와 같고 `Value`가 성분 하나 | 나머지 성분은 같은 `Space`와 `Initial`로 읽은 값이다 |
| `Get Transforms` | `Items[]`, `Space`, `Initial` → `Transforms[]` | |
| `Set Transforms` | `Items[]`, `Space`, `Initial`, `Values[]`, `Weight`, `Move Children` | 수가 다르면 `InvalidValue`이고 아무것도 쓰지 않는다. 같은 요소가 두 번 있으면 뒤의 것 |
| `Get Relative Transform` | `Child`, `Child Initial`, `Parent`, `Parent Initial` → `Transform` | `Parent`의 global에서 본 `Child`다. 실제 부모가 아니어도 된다 |
| `Set Relative Transform`, `… Translation`, `… Rotation` | `Child`, `Parent`, `Parent Initial`, `Value`, `Weight`, `Move Children` | 부모가 바뀌지는 않는다. 성분 하나를 쓰는 것은 그 성분의 global만 바꾼다. 부모 기준으로 바꿨다가 되돌리면 크기가 0인 부모에서 자식의 크기까지 0이 된다 |
| `Offset Transform` | `Item`, `Offset`, `Weight`, `Move Children` | `Offset`을 먼저, 지금 global을 나중에 한 변환을 쓴다(UE와 같다) |
| `Project To New Parent` | `Child`, `Child Initial`, `Old Parent`, `Old Parent Initial`, `New Parent`, `New Parent Initial` → `Transform` | 옛 부모에 대한 자리를 새 부모에 옮긴 global이다 |
| `To World Space`, `To Rig Space` | 속성 `Type`: `Position`, `Vector`, `Rotation`, `Transform`. `Value` → `Result` | `rigToWorld`로 바꾼다. 총의 조준점이나 문손잡이는 World의 자리로 온다 |

- 목록의 차례를 정하는 부모의 순위(`RigHierarchy::ParentRank`)는 따르는 부모가 바뀐 뒤 처음 읽을 때 한 번 센다.
- `Rotation`을 World로 바꿀 때는 회전끼리만 곱한다. 크기로 거울이 된 컴포넌트는 보지 않는다(UE와 같다).

**`Initial`에 쓰기.**

- 컨트롤의 `Initial`에 쓰면 값이 아니라 **오프셋**이 바뀐다. 컨트롤을 손목에 놓는 일이 이것이다(UE와 같다). 만들기 이벤트면 먼저 값을 처음 값으로 돌린다: 이동과 회전 0, 크기 1을 제한으로 자른 것이다.
- **컨트롤의 `Initial`에서 local은 `값 × 오프셋`이다.** 읽기, 쓰기, 섞기, 나머지 성분이 모두 이것을 쓴다. 쓸 때는 읽으면 그 값이 나오는 오프셋(`값⁻¹ × 목표`)을 구한다. UE는 읽으면 값을, 쓰면 오프셋을 가리켜서, 만들기에서 회전만 바꾸면 컨트롤이 부모의 원점으로 튄다. 값만 읽으려면 `Get Control Value`를 쓴다.
- 만들기 이벤트에서 `Initial`에 쓰면 `Current`에도 쓴다. 만들기가 끝나면 `Current`가 `Initial`로 돌아가므로, 뒤의 노드가 같은 이벤트 안에서 새 자리를 읽게 하려는 것이다. 만들기에서 `Current`에만 쓴 본의 자리는 남지 않는다. 도움말에 적는다.
- 정방향에서 `Initial`에 쓰는 것도 막지 않는다. 다음 만들기까지 남는다.
- UE는 컨트롤의 `Initial`에서 `Weight`를 무시한다. 여기서는 다른 요소와 같이 섞는다.

UE의 `Propagate Transform`은 두지 않는다. 낡은 global을 다시 계산하라는 노드인데 Rocks는 읽을 때 저절로 계산한다. UE에서도 5.0부터 낡은 노드다.

## 9.4 컨트롤

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Get Control Value` | `[Type]`. `Control`, `Initial` → `Value`. `Rotator`면 `Rotation Order`도 | |
| `Set Control Value` | `[Type]`. `Control`, `Value`, `Weight`, `Initial`, `Move Children` | 제한으로 자른다. `Bool`과 `Int`는 가중이 0.5 이상이면 쓴다. 만들기에서는 `Initial`과 `Current`에 함께 쓴다 |
| `Get Control Limits` | `[Type]`. `Control` → `Minimum`, `Maximum` | 켜지 않은 쪽은 그 타입의 가장 작은 값과 큰 값이다. `Int`는 값이 실제로 닿는 정수다(최대 2.5면 2). `Transform`이면 `Translation`, `Rotation`(`Rotator`), `Scale`마다 둘씩이고 `Transform` 컨트롤만 받는다. 사원수로는 180°를 넘는 제한을 담지 못한다 |
| `Get Control Offset` | `Control`, `Space`, `Initial`(기본 참) → `Offset` | |
| `Set Control Offset` | `Control`, `Offset`, `Space`, `Move Children` | `Initial`과 `Current`에 함께 쓴다(UE와 같다) |
| `Get Control Shape` | `Control` → `Visible`, `Color`, `Shape`, `Shape Transform` | |
| `Set Control Shape` | 위와 같은 입력(`Visible`의 기본은 참) | 네 가지를 모두 쓴다. 쓸 수 없는 것이 하나라도 있으면 아무것도 바꾸지 않는다. 색은 채널마다 1바이트로 담고 0에서 1 밖은 자른다 |
| `Set Control Color` | `Control`, `Color` | |
| `Find Channel` | `Control`, `Channel` → `Item`, `Found` | 컨트롤을 따르는 채널 가운데 애니메이터가 보는 이름이 `Channel`인 것. 이름은 `DisplayName` 메타데이터이고, 없으면 모듈을 뗀 요소의 이름이다. 없으면 `Found`가 거짓이고 알리지 않는다 |
| `Set Control Visibility` | `Control`, `Visible`(기본 참) | 여럿은 `Get Items`와 `For Each`로 한다 |

- `Type`은 `Bool`, `Int`, `Float`, `Vec2`, `Vec3`, `Rotator`, `Transform`이고 기본은 `Float`다. 컨트롤의 종류와 맞아야 한다: `Float`는 `Float`와 `ScaleFloat`, `Vec3`는 `Position`과 `Scale`, `Rotator`는 `Rotator`와 `Transform`이다. 다르면 `WrongElementKind`다. 저절로 바꾸지 않는다. UE는 경고 없이 뜻 없는 값을 읽는다.
- **`Rotator`로 읽으면** 기억한 각도다. `Transform` 컨트롤의 370°도 그대로 읽는다. `Rotator`로 `Transform` 컨트롤에 쓰면 각도만 바뀐다.
- **`Transform`으로 읽고 쓰면** 어느 종류에나 된다. 오프셋 기준의 local 변환을 읽고(9.3절의 오프셋을 섞지 않는다), 쓸 때는 종류에 없는 성분을 버린다. 각도는 앞 각도에 가까운 것을 고른다. 부모가 움직이는 동안 제자리를 지킨 컨트롤은 종류에 없는 성분도 local에 남는다. 예: X축 `Float` 컨트롤이 옆으로 밀린 만큼이다. `Transform`으로 읽으면 그것까지 나오고(UE와 같다), 종류에 맞는 타입으로 읽으면 값만 나온다.
- 열거형을 붙인 `Int` 컨트롤은 `Int`로 읽는다. 에셋의 열거형과 핀의 열거형이 같은지를 컴파일할 때 알 수 없다.
- 채널도 컨트롤 요소이므로 같은 노드로 읽고 쓴다. UE는 (컨트롤, 채널 이름)으로 찾는 노드를 타입마다 따로 둔다. `Find Channel`로 찾은 뒤 읽고 쓴다.
- 대리 컨트롤이 움직일 컨트롤의 목록을 읽고 바꾸는 노드는 편집기가 쓰는 자료라 CTR11로 미룬다.

## 9.5 부모

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Switch Parent` | 속성 `Target`: `Parent`(기본), `Default`, `Origin`. `Child`, `Parent`(`Target`이 `Parent`일 때), `Keep Global`(기본 참) | 하나만 따른다. 목록에 없던 부모는 더한다. 만들기 이벤트면 `Initial`도 바꾼다 |
| `Get Parent Weights` | `Child`, `Initial` → `Parents[]`, `Weights[]`(`Vec3`) | 이동, 회전, 크기의 차례다. 가중이 0인 부모도 낸다 |
| `Set Parent Weights` | 속성 `Per Component`(기본 거짓). `Child`, `Parents[]`, `Weights[]`(`Float`, 켜면 `Vec3`), `Keep Global`(기본 거짓) | `Parents`와 번호로 짝짓는다. 적히지 않은 부모의 가중은 0이다. 목록에 없던 부모는 더한다 |

- 피벗과 컨트롤만 받는다. 순환은 `ParentCycle`이고 앞 부모가 남는다. 커브와 채널은 부모가 될 수 없다(`WrongElementKind`).
- `Set Parent Weights`도 만들기 이벤트면 `Initial`을 함께 바꾼다. 만들기가 끝나면 `Current`가 `Initial`로 돌아가기 때문이다.
- `Set Parent Weights`는 쓸 수 없는 부모만 건너뛴다. 적은 부모를 하나도 쓸 수 없으면 앞 부모를 그대로 둔다. 손을 찾지 못한 무기가 원점으로 떨어지지 않게 하려는 것이다. 빈 목록은 원점을 따르는 것이다. 같은 부모가 둘이면 뒤의 것이다.
- **`Default`는 `Initial`에서 따르던 부모**(가중까지)다. 목록의 첫째가 아니다. 부모가 없던 칼을 손에 붙이면 손이 목록의 첫째가 되어, 첫째로 돌리면 원점으로 돌아가지 못한다.
- `Set Parent Weights`에서 `Keep Global`이 거짓인 까닭: 참이면 가중을 바꿔도 컨트롤이 제자리에 남아, 두 공간을 섞는 슬라이더가 아무 일도 하지 않는 것처럼 보인다. UE의 노드에는 이 핀이 없고 자리를 지키지 않는다.
- 이미 그 부모만 따르고 있으면 `Switch Parent`는 아무 일도 하지 않는다. 매 프레임 불러도 된다.
- 가중을 담는 타입을 따로 두지 않는다. UE의 구조체는 그 노드들 말고 쓰는 곳이 없다.

## 9.6 커브

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Get Curve Value` | `Curve` → `Value`, `Has Value` | 값이 없으면 0과 거짓이다 |
| `Set Curve Value` | `Curve`, `Value` | |
| `Unset Curve Value` | `Curve` | 값을 지워 pose로 나가지 않게 한다 |

커브의 핀은 `Element`이고 기본 종류가 `Curve`다. 편집기는 기본 종류로 목록을 거른다. UE는 이름만 받는다. `Element`면 `Get Items`의 결과를 `For Each`로 바로 돌 수 있고, 찾은 번호가 핀에 남고, 없는 커브를 컴파일할 때 경고한다. 다른 종류의 요소면 `WrongElementKind`다. 요소가 있는지는 `Item Exists`로 안다.

## 9.7 요소 찾기

| 노드 | 핀 | 결과와 차례 |
|---|---|---|
| `Item Exists` | `Item` → `Exists` | |
| `Get Items` | `Name Contains`, `Kind` → `Items[]` | 이름에 글이 든 요소. 비면 모두다. `*`와 `?`가 있으면 이름 전체를 견준다. 번호의 차례이고 부모가 앞선다는 약속은 없다 |
| `Get Children` | `Parent`, `Include Parent`(거짓), `Recursive`(거짓), `Kind` → `Items[]` | 가까운 것부터(너비 먼저). `Kind`에 맞지 않는 요소는 넣지 않지만 그 아래는 계속 찾는다 |
| `Get Parents` | `Child`, `Include Child`(거짓), `Reverse`(거짓) → `Items[]` | 뿌리부터. `Reverse`면 가까운 것부터 |
| `Get Parent` | `Child` → `Parent`, `Found` | 부모가 없으면 빈 이름과 거짓이고 알리지 않는다 |
| `Get Siblings` | `Item`, `Include Item`(거짓) → `Items[]` | 부모의 자식 차례. 부모가 없으면 부모 없는 요소들. 커브는 빼고, 커브에 물으면 비어 있다 |
| `Get Chain` | `Start`, `End`, `Include Start`(참), `Include End`(참), `Reverse`(거짓) → `Items[]` | `Start`에서 `End`까지. `End`에서 부모를 따라 `Start`를 찾는다. 닿지 못하면 비고 `InvalidValue`다. 둘이 같으면 하나다 |
| `Get First Child Chain` | `Start` → `Items[]` | `Start`, 그 첫 자식, 그 첫 자식의 차례로 끝까지. 첫 부모가 그 요소인 것 가운데 번호가 가장 작은 것이 첫 자식이다. 첫 본만 아는 꼬리와 밧줄에 쓴다 |
| `Find Closest Item` | `Items[]`, `Point` → `Item`, `Index`, `Distance`, `Found` | global로 잰다. 같으면 앞의 것. 목록이 비면 `Found`가 거짓이다 |
| `Get Parent Indices` | `Items[]` → `Indices[]` | 배열 안에서 가장 가까운 조상의 자리. 없으면 −1 |
| `Make Item`, `Break Item` | `Kind`(`RigElementKind`, 기본 `Bone`), `Name` ↔ `Item`. `Break Item`은 `Short Name`도 준다 | 짧은 이름은 조립 rig에서 모듈의 이름을 뗀 것이다(18.3절). 보통 rig에서는 `Name`과 같다 |
| `Replace Items` | `Items[]`, `Old`, `New`, `Match`(기본 `Anywhere`), `Remove Missing`(거짓) → `Items[]` | 이름을 바꾼 요소의 목록. 왼쪽 rig를 오른쪽에 쓴다 |

- 부모가 여럿인 요소의 부모는 지금 따르는 첫 부모(`FirstParent`)다. UE는 목록의 첫 부모이고 따르는 부모는 옵션이다. 칼을 손에 옮긴 뒤 부모를 물으면 손이 나오는 쪽을 골랐다.
- 자식에는 가중이 있는 부모를 따르는 요소가 모두 든다. 두 부모를 반씩 따르는 요소도 **한 번만** 나온다. 처음 닿은 자리다.
- `Kind`는 `RigElementFilter`(`All`, `Bone`, `Pivot`, `Control`, `Curve`)이고 기본은 `All`이다. UE처럼 종류 여럿을 한꺼번에 고르지는 않는다. 배열을 합치면 된다.
- `Get Children`에서 종류가 다른 요소의 아래도 찾는 것은 UE의 기본과 다르다. UE의 기본은 거기서 멈추므로, 본 사이에 피벗이 하나 있으면 손가락이 통째로 빠진다.
- **`Match`**는 `RigTextMatch`(`Anywhere`, `Start`, `End`)다. `_l`을 `_r`로 바꿀 때 `Anywhere`면 `upper_leg_l`이 `upper_reg_r`이 된다. `End`를 쓴다. 글은 모두 영문자의 대소문자를 구별하지 않는다. 이름도 그렇다.
- `Remove Missing`이 거짓이면 rig에 없는 요소도 바꾼 이름으로 남는다. 왼쪽 배열과 오른쪽 배열의 번호가 맞는다. 두 항목이 같은 이름이 되어도 둘 다 남긴다.
- `Get Parents`, `Get Chain`, `Get Siblings`도 훑는 요소가 없으면 `MissingElement`다. `Get Siblings`의 "부모가 없는 요소"에는 커브가 들지 않는다.
- `Find Closest Item`은 자리가 없는 항목(커브, 없는 요소)과 자리가 넘친 항목을 알리고 나머지에서 찾는다. `Found`가 거짓이면 `Index`는 −1이다. `Point`가 유한하지 않으면 `NotFinite`다.
- `Get Parent Indices`에 같은 요소가 여럿이면 앞의 자리를 준다.
- 나온 요소에는 찾은 번호가 적혀 있다. 그 배열을 도는 노드는 이름을 다시 찾지 않는다.
- **비용.** 찾는 노드는 요소의 수만큼 훑고 그만큼을 명령으로 센다. 와일드카드는 글의 길이 8바이트마다 하나를 더 센다. 요소의 이름은 인스턴스가 글로 기억해 두므로 매번 이름 풀의 잠금을 지나지 않는다. UE는 결과를 계층에 기억한다. Rocks는 만들기 이벤트에서 한 번 찾아 변수에 담는 것을 권하고 기억하지 않는다. 구조는 그 뒤로 바뀌지 않는다. 노드의 도움말에 적는다.
- 손가락마다의 사슬처럼 배열이 여럿이면, 만들기에서 `Set Metadata Array`로 손가락의 뿌리에 담는다. 배열의 배열은 없다.

## 9.8 메타데이터와 태그

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Get Metadata` | `[Type]`. `Item`, `Name`, `Default` → `Value`, `Found` | 이름이 없으면 `Default`이고 알리지 않는다 |
| `Set Metadata` | `[Type]`. `Item`, `Name`, `Value` | 담긴 것의 타입이 다르면 타입을 바꾼다 |
| `Get Metadata Array`, `Set Metadata Array` | 위와 같고 값이 배열 | |
| `Remove Metadata` | `Item`, `Name` → `Removed` | |
| `Remove All Metadata` | `Item` → `Removed` | 태그는 남는다. UE는 태그도 지운다 |
| `Has Metadata` | `Item`, `Name` → `Found` | 타입은 보지 않는다. UE는 타입을 받는다 |
| `Get Items With Metadata` | `Name`, `Kind` → `Items[]` | |
| `Add Tags` | `Item`, `Tags[]` | |
| `Remove Tags` | `Item`, `Tags[]` → `Removed` | 하나라도 있어서 지웠으면 참이다 |
| `Has Tags` | `Item`, `Tags[]` → `Found` | 모두 있으면 참이다. 빈 배열이면 참이다 |
| `Get Tags` | `Item` → `Tags[]` | 단 차례 |
| `Get Items With Tags` | `Tags[]`, `Kind` → `Items[]` | 모두 가진 요소 |
| `Filter Items By Tags` | `Items[]`, `Tags[]`, `Keep`(기본 참) → `Items[]` | `Keep`이 참이면 모두 가진 것만, 거짓이면 하나도 없는 것만 남긴다 |

- `Type`은 `PoseItem`과 `Enum`을 뺀 모든 타입이다. 열거형은 `Enum To Int`(10.2절)로 담는다.
- **읽는 타입이 담긴 타입과 다르면** 3.1절의 저절로 바꾸기가 되는 것은 바꾼다. 예: `Int`로 담은 차례를 `Float`로 읽는다. 바꿀 수 없거나 한쪽만 배열이면 `Default`이고 `InvalidValue`를 알린다. 조용히 기본값을 주면 까닭을 찾기 어렵다.
- 요소가 없으면 `MissingElement`이고 읽는 노드는 `Default`를 준다. 빈 이름으로는 쓸 수 없다(`InvalidValue`). 빈 태그도 그렇고, 나머지 태그는 단다.
- `Get Items With Tags`에 빈 배열을 주면 `Kind`에 맞는 모두다. 조립 rig에서는 읽는 모듈과 바탕의 것만이고, `Scope`가 `Rig`면 rig 전체다.
- **`Type`을 끌어온 핀에 맞추는 것.** 값의 핀에서 노드를 만들면 `Type`이 그 타입이 된다. `Element`나 `Name` 하나를 내는 핀에서 만들면 바꾸지 않는다. `Item`이나 `Name`에 이으려는 것일 수 있다.
- 단일 값과 배열을 한 노드가 함께 받지 않으므로 두 벌이다. 조립 rig에서 누가 단 것인지는 속성 `Scope`로 고른다(18.9절). 배열의 메타데이터를 쓸 때의 할당은 처음과 커질 때뿐이다.
- 태그는 단 차례로 담고 `RigHierarchy::CopyTags`가 그 차례로 준다.

## 9.9 만들기

만들기 이벤트에서만 된다. 다른 이벤트면 `NotAllowed`다.

| 노드 | 핀 |
|---|---|
| `Add Bone`, `Add Pivot` | `Parent`, `Name`, `Transform`, `Space` → `Item` |
| `Add Control` | `Parent`, `Name`, `Offset`, `Offset Space`, `Value`, 켠 제한마다 `Minimum`과 `Maximum`, `Shape`, `Color`, `Shape Transform`, `Visible` → `Item` |
| `Add Socket` | `Parent`, `Name`, `Transform`, `Space`, `Color`, `Description` → `Item`(18.9절) |
| `Add Curve` | `Name` → `Item` |
| `Add Parent` | `Child`, `Parent`, `Weight`(기본 0) |
| `Set Parent` | `Child`, `Parent`, `Keep Global`(기본 참) |
| `Remove Parent` | `Child`, `Parent`, `Keep Global`(기본 참) |
| `Remove Item` | `Item` → `Removed` |
| `Remove All Items` | |
| `Import Bones` | `Include Curves`(기본 참) → `Items[]` |

- `Parent`가 빈 이름이면 부모가 없는 요소다. 이름을 적었는데 없으면 `MissingElement`이고 만들지 않는다. `Set Parent`도 같다: 빈 이름이면 부모를 모두 뺀다.
- `Space`의 기본은 `Local`(부모 기준)이다(UE와 같다). `Add Curve`를 빼면 놓은 자리와 값은 `Initial`과 `Current`에 함께 넣는다.
- `Add Parent`는 요소를 제자리에 둔다. 이미 있는 부모면 아무것도 바꾸지 않는다(UE와 같다). 기본 가중이 0이므로, 가중을 바꾸면 이미 따르던 부모를 다시 더하는 것만으로 따르기를 멈춘다. 자신은 가중이 0이어도 `ParentCycle`이다. `Remove Parent`는 부모가 아니면 `InvalidValue`다.
- 만들지 못하면 아무것도 바뀌지 않는다.
- **`Add Control`의 속성**은 종류, 쓰임, 기준 축, 회전 차례, 최소와 최대를 켤지다. 종류에 따라 `Value`와 제한의 핀이 달라진다(`describePins`). 그 핀의 키에는 종류를 넣는다(`ValuePosition`, 화면에는 `Value`). `Position`에 적은 (0, 0, 0)이 종류를 `Scale`로 바꾼 뒤 크기 0으로 읽히지 않는다. UE는 종류마다 노드가 하나씩, 채널은 또 따로 있어 열 몇 개다.
- 종류가 `Transform`이면 값과 제한은 이동, `Rotator`, 크기로 나뉜 핀이다.
- 핀의 기본값은 값이 0(크기는 1)이고, 제한의 수는 UE와 같다: `Int`와 `Float` 0–100, `Vec2` 0–1, 회전 ±180°, 이동 ±100, 크기 0–10. `Bool`에는 제한의 핀이 없다.
- 제한은 처음에 꺼져 있다. UE는 `Float`, `Int`, `Vec2`의 제한을 켜 두므로 옮길 때 켠다.
- 제한은 노드에서 성분 모두를 함께 켠다. 성분마다 다르게 켜는 것, 표시 이름, 열거형, 대리가 움직일 컨트롤은 에셋에 적는 컨트롤로 한다. 편집기가 쓰는 자료이기 때문이다.
- **이름이 겹치면** 뒤에 번호를 붙인 이름을 쓰고 `Item`이 그 이름을 준다. 이름에 붙은 번호를 떼고 2부터 빈 번호를 찾는다(`hand` 다음은 `hand_2`, `hand_3`이고, `hand_5`가 겹치면 `hand_2`부터 본다). 종류가 다르면 겹치지 않는다. UE와 같아서 옮겨 온 rig의 이름이 그대로다. 반복 안에서 같은 이름으로 여럿을 만드는 rig가 흔하므로 알리지 않는다. 만드는 수가 때에 따라 달라지면 번호가 다른 요소로 옮겨 가므로, 게임이나 애니메이션이 이름으로 찾는 컨트롤은 이름을 겹치지 않게 한다. 도움말에 적는다.
- `Value`는 `Initial`과 `Current`에 함께 넣는다. 만들기가 끝날 때 컨트롤의 앞 값을 되돌리는 규칙(4.2절)은 그대로다.
- 커브의 값은 `Initial`이 없고 만들기가 끝날 때 지워진다. 그래서 `Add Curve`는 값을 받지 않는다. 정방향에서 쓴다.
- **`Import Bones`**는 메시의 본(소켓과 가상 본 포함) 가운데 rig에 없는 것을 메시의 기준 자세로 더한다. 메시를 아는 것은 인스턴스이므로 `RigExecuteInput`이 본의 목록을 준다. 이미 있는 본은 바꾸지 않는다. 세부와 UE와 다른 점은 11.6절이다. CTR5에서 만든다.
- 지운 뒤에 그 요소를 가리키던 값은 `MissingElement`가 된다.
- UE의 `Reset Hierarchy`는 두지 않는다. 만들기는 늘 에셋의 계층에서 시작한다.

## 9.10 pose

**`Pose`는 타입이 아니라 `PoseItem`의 배열이다**(CTRD18). `RigValueType`에 `PoseItem`(12번) 하나를 더한다.

```cpp
// 요소 하나의 자세를 담은 것이다.
struct RigPoseItem {
    RigElementRef element;
    Transform3d local;
    Transform3d global;
    // 컨트롤이 기억한 각도다. 370°가 10°로 돌아오지 않게 한다. 다른 요소면 쓰지 않는다.
    Rotator<double> angles;
    double curveValue = 0.0;
    bool hasCurveValue = false;
};
```

배열이므로 변수에 담고, `For Each`로 돌고, 길이를 재고, 합치는 것이 모두 이미 있는 노드로 된다. UE는 `FRigPose`라는 구조체를 두고 도는 노드, 비었는지 보는 노드, 요소를 얻는 노드를 따로 만든다. 화면에는 `Pose Item[]`으로 보인다.

컨트롤의 `local`은 어느 자세에서나 오프셋을 섞지 않은 값이다. `Get Transform`의 `Initial`과 다르다. `Set Pose`가 `Local`로 그대로 되돌릴 수 있어야 하기 때문이다.

이 타입은 상수로 적을 수 없다. 수의 개수(7.1절)가 0이고, 잇지 않은 핀과 변수의 처음 값은 빈 요소와 항등 변환이다. 에셋의 메타데이터로도 적을 수 없다. 성분 핀도 없고, `Equal`은 받지 않는다. 값 하나가 약 250바이트라 요소 1,000개의 pose는 복사 한 번에 250KB다. 도움말에 적는다.

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Get Pose` | `All Items`, `Items[]`, `Kind`, `Initial` → `Pose` | 따르는 모든 부모가 자식보다 앞선다. 커브는 뒤에 모은다 |
| `Set Pose` | `Pose`, `All Items`, `Items[]`, `Kind`, `Space`(기본 `Global`), `Weight`, `Move Children` | `All Items`면 `Pose`의 모두 |
| `Make Pose Item` | `Item`, `Local`, `Global`, `Angles`, `Curve Value`, `Has Curve Value` → `Pose Item` | |
| `Break Pose Item` | `Pose Item` → 위의 여섯 | |
| `Make Pose` | `Items[]`, `Local[]`, `Global[]`, `Curve Values[]` → `Pose` | 짧은 배열에 없는 변환은 항등이고, 커브 값은 없는 것이다. 유한하지 않은 값이 든 항목은 알리고 뺀다 |
| `Break Pose` | `Pose`, `Kind` → `Items[]`, `Local[]`, `Global[]`, `Curve Values[]` | 네 배열의 길이가 같다. 계층이 아니라 담은 값이다. UE의 `Pose Get Transform Array` |
| `Find Pose Item` | `Pose`, `Item` → `Pose Item`, `Index`, `Found` | |
| `Blend Poses` | `A`, `B`, `Weight`(기본 0.5) → `Pose` | `A`에 있는 요소만. `B`에 없으면 `A`의 것 |
| `Compare Poses` | `A`, `B`, `All Items`, `Items[]`, `Kind`, `Space`(기본 `Local`), `Position`·`Rotation`·`Scale`·`Curve Threshold`(기본 0.1, 0, 0, 0) → `Equal`, `Changed[]` | UE의 `Get Pose Cache Delta` |

- **같은 요소가 여럿이면** 뒤의 것이 이긴다. 담은 자세의 끝에 `Add`로 하나를 덧붙여 그 요소만 바꿀 수 있다. `Set Pose`는 쓸 수 없는 값인 항목을 먼저 빼므로, 뒤의 것이 틀렸으면 앞의 것을 쓴다. `Set Pose`, `Find Pose Item`, `Blend Poses`가 같다. `Get Pose`는 요소마다 하나만 담는다.
- **담지 못하는 요소**(없는 요소, 넘친 변환)는 알리고 뺀다. 부모의 차례로 다시 늘어놓으므로 `Items`의 번호와 맞지 않고, 자리를 남길 까닭이 없다. `Initial`의 커브는 값이 없다.
- **각도.** `Set Pose`는 회전을 내는 각도 가운데 담은 `Angles`에 가장 가까운 것을 기억한다. 가중이 1보다 작으면 지금 각도와 담은 각도를 성분마다 섞은 것에 가장 가까운 것이다. 회전 자체는 다른 요소처럼 짧은 쪽으로 간다. 자리가 그대로여도 각도는 돌아온다.
- **채널**(2.4절)은 자리가 아니라 값이므로 `Space`와 상관없이 local로 읽고 섞고 쓴다. global로 섞으면 부모가 도는 만큼 값이 달라진다. UE는 채널도 global로 되돌린다.
- **제자리에 남은 컨트롤**(2.4절)은 `Set Pose`가 쓸 때 자기 축과 제한으로 돌아간다. 자리가 pose와 같아도 그렇다. 값을 쓰는 다른 노드와 같다.
- **`Set Pose`의 `Items`**: `All Items`가 거짓이면 목록에 있는 것만 쓴다. 목록에 있는데 rig에 없는 것은 알리고, pose에 있는데 고르지 않은 것은 알리지 않는다. 쓰지 않는 공간의 변환은 보지 않는다.
- **`Blend Poses`**는 local과 global을 저마다 섞는다. rig에 있는 요소만 짝짓고, 없는 요소는 `A`의 것을 그대로 둔다. `Set Pose`가 알린다. 가중이 0이면 `A`, 1이면 `B`의 것 그대로다. 섞지 못한 항목은 알리고 `A`의 것을 둔다. 어느 쪽을 쓸지는 `Set Pose`의 `Space`가 고른다. 커브는 둘 다 값이 없으면 없고, 한쪽만 있으면 없는 쪽을 0으로 본다.
- **`Set Pose`의 커브**: 값이 있으면 `Weight`로 섞어 쓴다. 값이 없으면 `Weight`가 1일 때만 지운다.
- **부모.** local은 담을 때의 부모 기준이다. 그 사이에 부모를 바꿨으면 global로 써야 제자리다. UE는 담을 때의 부모로 되돌리는데, 가중을 준 부모 여럿을 담지 못한다. 도움말에 적는다.
- 요소를 짝지을 때는 번호로 찾는 임시 표를 써서 원소의 수에 비례한다.
- **`Compare Poses`**는 달라진 요소를 `A`의 차례로 내고, `B`에만 있는 것을 뒤에 붙인다. 한쪽에만 있는 것은 달라진 것이다. 고른 요소가 두 pose에 모두 없어도 그렇다. 차이가 문턱과 같거나 크면 달라진 것이고, 문턱이 0이면 그것은 견주지 않는다. 이동과 크기는 축마다 보고, 회전은 두 회전 사이의 각을 본다. UE는 오일러 각을 축마다 빼서 179°와 -179°를 358° 다르다고 한다. 그것은 고쳤다. 값이 없는 커브는 0이고, rig에 없는 요소는 견주지 않는다.
- `Pose Asset` 노드(자세 에셋의 이름과 값으로 섞기)는 자세 에셋이 Rocks에 있을 때 CTR9에서 다룬다.

## 9.11 디버그 표시

```cpp
// 디버그 노드가 그리는 곳이다. 자리는 rig의 원점 기준이다. 받는 쪽이 World로 옮긴다.
//
// 인스턴스마다 하나이고, 그 인스턴스를 도는 스레드만 부른다. 받는 쪽은 모아 두었다가 게임
// 스레드에서 그린다.
class RigDebugOutput {
public:
    // 이어진 점 둘씩 선 하나다. thickness는 cm이고, 0이면 화면에서 한 픽셀이다.
    virtual void DrawLines(Span<const Vec3d> points, const LinearColor& color,
                           double thickness) noexcept = 0;
    // size는 화면의 픽셀이다.
    virtual void DrawPoints(Span<const Vec3d> points, const LinearColor& color,
                            double size) noexcept = 0;
    // 화면이나 로그에 보일 글이다. 같은 module과 node와 iteration의 앞 글을 바꾼다. 반복 안의 글이
    // 마지막 차례만 남지 않고, 같은 rig를 쓰는 두 모듈의 글이 섞이지 않는다. 보통 rig면 module은
    // NoModule이다.
    virtual void Print(uint32 module, uint32 node, uint32 iteration,
                       StringView text) noexcept = 0;
};
```

그리는 노드의 끝 핀은 `Color`(빨강), `Thickness`(0 — 화면에서 한 픽셀), `Space`, `Enabled`(참)의 차례다. 점은 `Thickness` 대신 `Size`(10픽셀)다. 길이는 cm다.

| 노드 | 핀 |
|---|---|
| `Draw Point`, `Draw Points` | `Position` 또는 `Positions[]` |
| `Draw Line`, `Draw Line Strip` | `Start`와 `End` 또는 `Positions[]` |
| `Draw Spline` | `Spline[]`(15장). 표본의 자리를 선으로 잇는다 |
| `Draw Axes` | `Transform`, `Scale`(10). 색은 X 빨강, Y 초록, Z 파랑이고 `Color`는 없다 |
| `Draw Box`, `Draw Rectangle` | `Transform`, `Extent`(10). 크기의 절반이다. 사각형은 XY 평면이고 `Extent`가 `Vec2`다 |
| `Draw Sphere` | `Transform`, `Radius`(10), `Segments`(16, 3에서 64로 자른다). 원 셋이다 |
| `Draw Arc` | 위와 같고 `Start Degrees`(0), `End Degrees`(360). XY 평면에서 X축이 0도, Y축이 90도다. 한 바퀴를 넘으면 한 바퀴다 |
| `Draw Hierarchy` | `All Items`(참), `Items[]`, `Scale`(10), `Initial`. 요소마다 축 셋과, 가중이 있는 부모마다 `Color`(이 노드만 기본이 흰색)의 선 하나다. `Items[]`를 주면 고른 것끼리만 잇는다. 커브와 채널은 자리가 없어 건너뛴다. `Items[]`에 커브를 적으면 알린다 |
| `Print` | `Label`(`Name`), `Value`(`Any`), `Enabled` |

- `Space`는 `Element`다. 이것만 빈 이름이 rig의 원점이다. 그 요소의 global에서 그린다. 이름을 적었는데 없으면 그리지 않고 알린다.
- `debug`가 없거나 `Enabled`가 거짓이면 입력도 보지 않는다. 틀린 입력도 알리지 않는다.
- 유한하지 않은 점이 있는 선은 그 선만 빼고 `NotFinite`를 알린다. 두께와 크기가 음수면 0이다.
- 선의 점은 노드의 스택에 64개씩 모아 보내므로 할당하지 않는다. 명령으로는 배열의 원소와 계층의 요소와 부모마다 하나, 구와 호의 선마다 하나, `Print`가 이름 풀에서 얻는 이름마다 64를 센다.
- **`Print`의 글**은 `이름표: 값`이다. 이름표가 빈 이름이면 값만이다. 수는 여섯 자리까지, 회전은 도, 열거형은 번호, 요소는 종류와 이름, 빈 이름은 `None`으로 적는다. 1,024바이트를 넘으면 뒤를 자른다. 배열은 `For Each`로 적는다. 반복 안에서는 차례마다 다른 줄이다. 반복에서 부른 이벤트의 `Print`는 차례를 세지 않으므로(7.5절) 한 줄이고 마지막 것이 남는다.
- pose는 `For Each`와 `Draw Axes`로 그린다.
- **배포하는 빌드.** 등록은 모든 빌드에서 한다. 빌드에 따라 등록되는 노드가 다르면 쿠킹한 프로그램을 로드하지 못한다. 대신 쿠킹이 뺀다. 대상 프로필(`TargetProfile`)의 `controlRigDebugNodes`가 거짓일 때다. 기본은 참이라 개발 중인 쿠킹 빌드에서는 그려 볼 수 있다(CTRD26). 남은 프로그램을 배포 빌드에서 돌려도 `debug`가 없어 아무 일도 하지 않는다.

**빼는 규칙.** 나머지 노드의 결과는 디버그 노드가 있을 때와 같다. 노드가 셈하는 값이 같다는 뜻이다. 디버그 노드가 global을 먼저 읽어 두면 계층이 그 값을 기억하므로, 그 뒤에 구하는 local의 끝자리는 반올림만큼 다를 수 있다.

- `isDebug`인 노드와, 그 노드만 쓰던 값 노드가 빠진다. 명령도 메모리도 남지 않는다.
- 값 노드는 블록에서 처음 쓰일 때 한 번 계산한다(3.4절). 디버그 노드가 처음 읽던 값을 뒤의 노드도 읽으면, 그 값은 디버그 노드의 자리에서 그대로 계산한다. 예: 본을 옮기기 앞에서 `Print`가 읽은 본의 자리를 옮긴 뒤에 다른 노드가 쓴다. 자리를 뒤로 미루면 옮긴 뒤의 값을 읽는다. 빠지는 값 노드를 거쳐 읽던 것도 같다.
- `If`와 `Select`의 고르는 값은 안쪽 블록의 것이라 다시 쓰이지 않는다. 조건과 번호만 그 자리에서 계산한다.
- 갈래와 반복은 디버그 노드만 들어 있어도 남는다. 디버그 노드가 많은 갈래는 `Branch`로 묶지 말고 `Enabled`에 조건을 이으면 모두 빠진다.
- 빠진 노드의 경고와 오류 가운데 명령을 만들 때 아는 것(돌지 않았을 수 있는 출력, 계층에 없는 요소의 이름)은 나오지 않는다. 편집기에서 저장할 때 이미 나온다.
- 명령의 수와 만드는 이름의 수가 달라지므로 두 한도에 걸리는 자리는 달라질 수 있다.

## 9.12 만들지 않는 것

| UE | 까닭 |
|---|---|
| `Collection` 타입과 그 노드 | UE도 배열로 옮겨 가는 중이다. 배열로 다 된다 |
| 여러 컨트롤의 값을 한꺼번에(`SetMultiControl*`) | `For Each`와 `Set Control Value`로 된다. UE는 반복의 비용을 피하려고 두었다 |
| `Setup Shape Library`, `Shape Exists` | 모양의 라이브러리는 편집기의 것이다(CTR11) |
| `Get User Data`, `Component` 노드 | 게임의 자료는 변수로 넣는다. 요소에 붙는 부품(`FRigBaseComponent`)이 Rocks에 없다 |
| `Send Event`(자동 키 요청), `Is Interacting` | 편집기와 시퀀스의 것이다(CTR11, CTR12) |
| `Set Channel Hosts`, `Add Available Spaces` | 채널이 부모를 여럿 갖는 것과 편집기의 부모 메뉴다(CTR11) |
| `Get Control Preferred Euler Angles`, `Item Type Equals` | `Rotator`로 읽는 `Get Control Value`, `Break Item`과 `Equal` |
| `Profiling Bracket`, `Visual Log`, `Visual Debug` | 재는 것은 엔진의 trace가 노드마다 한다. 보이는 것은 9.11절로 된다 |
