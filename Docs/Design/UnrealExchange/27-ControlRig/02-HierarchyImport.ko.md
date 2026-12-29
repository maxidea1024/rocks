## 27. Control Rig — 계층과 변수, 임포터

### 27.4 계층과 변수의 변환

**요소**

| UE | Rocks | 비고 |
|---|---|---|
| `Bone` | `Bone` | `imported`면 `isFromSkeleton` |
| `Null` | `Pivot` | |
| `Control` | `Control`과 `controls`의 설정 | 아래 표 |
| `Curve` | `Curve` | 처음 값은 언제나 0이다. UE의 값이 0이 아니면 경고한다 |
| `Socket` | `Socket` | 색과 설명은 메타데이터로 온다 |
| `Connector` | `connectors`에만 적는다 | 요소의 목록에는 넣지 않는다(ControlRig 18.3절). 27.12절 |
| `Reference` | 뺀다. 경고 | 월드가 자리를 주는 요소다. 아래의 "뺀 부모" |
| `Physics` | 뺀다. 경고 | 낡은 요소다 |

- 부모의 가중은 양쪽 다 이동, 회전, 크기로 나뉜다. 그대로 옮긴다.
- 뺀 부모: UE는 가중이 0인 부모를 따르지 않는다. 따르는 부모가 뺀 요소 하나뿐이고 세 성분을 모두 따르면, 자리를 지킨 채 뺀 요소가 따르던 부모를 따른다. 그 부모도 뺀 요소면 더 올라가고, 없으면 rig의 원점이다. 가중이 0인 나머지 부모는 그대로 남는다. 뺀 요소의 가중이 0이면 그것만 뺀다. 여럿을 섞어 따르거나 성분마다 다른 부모를 따르면 하나로 옮길 수 없으므로, 뺀 요소를 빼고 경고한다.
- 조립 rig에서 이름에 `/`가 있는 요소와 커넥터는 모듈이 만든 것이라 옮기지 않는다. 모듈의 요소를 따르던 요소는 위의 규칙으로 옮기고 경고한다. 모듈이 움직여도 따라가지 않기 때문이다. 자리를 셈할 때 컨트롤의 변환은 처음 값(`transform`)과 오프셋의 곱이다.
- 이름: UE는 공백, `:`, `/`, `|`, `-`, `.`도 받는다. Rocks가 이름으로 받는 것은 그대로 둔다. `/`는 모듈의 경계이므로 `_`로 바꾸고, 그래프의 상수도 함께 바꾼다. 겹치면 번호를 붙이고 알린다. 바꿀 것이 없는 이름이 먼저 자리를 차지한다. 변수도 같다. `Name`이나 글의 값이 바뀐 요소의 옛 이름과 같으면 그대로 두고 경고한다. 요소를 가리키는지는 값만 보고 알 수 없다.
- 메타데이터의 종류는 UE의 `ERigMetadataType`이다(`Quat`, `RotatorArray` 등). `Tags`는 `tags`로 간다. 모르는 종류는 빼고 경고한다. 그대로 담지 못하는 값은 가까운 값이나 기본값으로 두고 경고한다.

**컨트롤**

| UE | Rocks `ControlRigControl` |
|---|---|
| `AnimationType` | `role` |
| `ControlType` | `type`. `ScaleFloat`, `Scale`, `Rotator` 등은 같은 것이 있다. `TransformNoScale`과 `EulerTransform`은 `Transform`이다. `TransformNoScale`은 크기를 제한으로 1에 묶는다. `EulerTransform`과 `Rotator`의 각은 한 바퀴를 넘어도 그대로다 |
| `PrimaryAxis` | `primaryAxis` |
| `LimitEnabled`, `MinimumValue`, `MaximumValue` | `limits`. UE의 `Rotator`는 X, Y, Z(Roll, Pitch, Yaw)의 차례로 세고, 나머지는 Rocks와 차례가 같다. 최소가 최대보다 크면 둘을 바꾼다. UE가 그렇게 쓴다. 목록이 종류의 수보다 짧으면 쓰지 않는다. UE도 그렇다. 켜진 제한의 수를 읽지 못하면 그 제한만 빼고 경고한다 |
| `bUsePreferredRotationOrder`, `PreferredRotationOrder` | `rotationOrder`. 쓰지 않으면 `XYZ`다. UE의 값이 `FRotator`이고 그것이 `XYZ`다. 쓰면 `Rotator`와 `EulerTransform`의 값은 이미 그 차례의 각도라 그대로 두고, 변환으로 오는 `Transform`과 `TransformNoScale`만 그 차례의 각도로 바꾼다. 회전의 제한은 UE에서 언제나 `FRotator`의 성분에 걸리므로, 제한과 다른 차례가 함께 있으면 경고한다 |
| `bShapeVisible`, `ShapeName`, `ShapeColor`, 모양의 변환 | 같은 뜻. 모르는 모양의 이름도 그대로 적는다. 색은 8비트 `Color`라 1을 넘는 밝기는 1이 된다 |
| 오프셋 | 요소의 `transform` |
| `DisplayName` | 이름과 다르면 메타데이터 `DisplayName`. 채널 노드가 이것으로 찾는다(27.10절) |
| `PreferredEulerAngles` | 처음 값의 각도. 처음 자세의 변환과 다른 회전이면 변환에서 각도를 다시 구한다 |
| `bDrawLimits`, `ShapeVisibility`, `DrivenControls`, `bGroupWithParentControl`, `bRestrictSpaceSwitching`, `FilteredChannels`, `Customization`, `ControlEnum` | 버린다. 편집기의 조작에만 쓴다. 기본값과 다르면 정보로 알린다 |

**변수와 값의 타입**

| UE 타입 | Rocks |
|---|---|
| `bool`, `int32`, `float`와 `double`, `FName` | `Bool`, `Int`, `Float`, `Name` |
| `FString`, `FText` | `Name`. 글자열은 없다. 이름이 될 수 없는 값은 비우고 경고한다 |
| `FVector2D`, `FVector`, `FQuat`, `FRotator`, `FTransform`, `FLinearColor` | 같은 뜻 |
| `FEulerTransform` | `Transform`. 180°를 넘는 각은 줄어든다. 넘는 값이면 경고한다 |
| `FRigElementKey`, `FRigElementKeyCollection` | `Element`, `Element[]` |
| `FRigPose` | `PoseItem[]` |
| `FControlRigSpline` | `Transform[]`(ControlRig 15.2절). 조절점과 방식은 남지 않는다 |
| 열거형, `uint8` | `Int`. 값은 UE의 수다. 핀에 놓을 때 바꾼다(27.6절) |
| `FBox` | 칸의 묶음 `Min`, `Max`, `IsValid` |
| 그 밖의 구조 | 칸의 묶음. 칸마다 위의 규칙을 따른다 |
| 위의 배열 | 같은 타입의 배열. 묶음의 배열은 칸마다 배열이다 |
| 객체, 배열의 배열, 배열이 든 구조의 배열 | 없다. 쓰는 노드는 옮기지 못한 노드다 |

Rocks에는 구조 타입이 없다. **구조는 칸마다 값 하나로 펼친다**(CTRD65). 변수 하나가 `Aim.Weight`, `Aim.Axis`처럼 여러 변수가 되고, 함수의 핀, `If`, `Select`, 재경유, 배열 노드도 칸마다 하나씩이 된다. 칸이 32개를 넘는 구조, 칸이 없는 구조, 자기를 담는 구조는 없는 타입으로 다룬다. 없는 타입의 변수는 빼고 경고한다. 변수의 이름이 겹치면(UE의 두 이름이 대소문자만 다른 것 등) 번호를 붙이고 알린다.

### 27.5 임포터 `unreal_control_rig`

- `settings`에서는 미리 보기 메시와 본을 가져온 에셋만 쓴다. 모듈 설정(`RigModuleSettings`)은 버린다(27.12절).
- 만든 계층을 `BuildRigHierarchy`로 검사하고 잘못은 로그로 알린다. 임포트를 막지 않는다. 편집기에서 고칠 수 있다.
- 값과 그래프를 모두 만든 뒤에 출력에 쓴다. 읽다가 실패하면 출력은 바뀌지 않는다.
- **재임포트는 모든 값과 그래프를 바꾼다.** Rocks에서 고친 그래프도 지워진다. 앞 임포트 뒤에 그래프를 고쳤으면 경고 `RigGraphReplaced`를 낸다. 임포트가 끝난 문서와 배치의 해시를 태그 `UnrealExchange.RigGraph`에 적어 두고, 다시 쓰기 바로 앞에 지금 것과 견준다. 노드를 옮기거나 주석을 단 것도 고친 것이다. 이름의 대소문자만 바꾼 것도 그렇다. 태그가 없는 옛 에셋은 알 수 없으므로 알리지 않는다.
- 노드의 id는 (에셋의 경로, 그래프의 경로, UE 노드 이름, Rocks 노드의 키, 그 UE 노드에서 같은 키로 만든 차례)의 해시다. 숨은 변수의 노드는 값을 낸 UE 노드의 것이다. 바뀌지 않은 rig를 다시 임포트하면 파일이 bytes까지 같다.
- 그래프를 쓰기 전에 컴파일러로 확인한다. 오류가 난 노드는 27.9절의 옮기지 못한 노드로 적고 그래프를 처음부터 다시 만든다. 옮긴 노드가 컴파일되지 않는 것은 이 임포터의 결함이다. 그래도 프로젝트의 쿠킹을 막지 않는다.
- 결과를 태그 `UnrealExchange.RigResult`(`Converted`, `Disabled`)에 적고, 재임포트로 옮긴 rig와 멈춘 rig 사이가 바뀌면 경고 `RigResultChanged`를 낸다(머티리얼의 `MaterialResultChanged`와 같다).
- **다시 임포트한 rig를 쓰는 rig를 검사한다.** 함수 라이브러리나 모듈 rig만 다시 임포트하면 그것을 쓰는 rig가 깨질 수 있다. 명령은 임포트를 마친 뒤 다시 임포트한 rig에 Build나 Hard 의존이 있는 rig를 끝까지 찾아(그 rig를 쓰는 rig도) 컴파일해 보고, 컴파일되지 않으면 경고 `RigUserBroken`을 낸다. 이번 실행에서 함께 임포트한 rig는 이미 확인했으므로 뺀다. 에셋은 바꾸지 않는다. 앞에도 깨져 있던 rig인지는 가리지 않는다. 열 수 없는 rig도 깨진 것으로 알린다. 검사 자체가 실패하면(메모리 부족 등) 명령은 임포트의 결과를 모두 적은 뒤에 그 오류로 끝난다.
- **보고.** 명령이 끝에 옮긴 rig와 멈춘 rig의 수, 노드의 수, 옮기지 못한 노드의 종류와 그것이 든 rig의 수를 적는다(10.2절). 값은 태그 `UnrealExchange.RigNodes`(`<옮긴 수>/<전체 수>`)와 `UnrealExchange.UntranslatedRigNode`(UE 노드의 타입, 종류마다 하나)에서 읽는다. 태그라 임포트한 뒤에도 어느 rig에 무엇이 모자란지 에셋 색인에서 찾을 수 있다. 종류는 rig 하나에 64개까지 적는다. 수에는 이벤트와 함수에 든 UE의 노드만 넣고 주석, 재경유, 함수의 경계, 접은 노드는 넣지 않는다. 안쪽 그래프가 없어 옮기지 못한 접은 노드는 넣는다. 부르는 함수나 이벤트가 없거나 옮겨지지 않아 빠진 노드는 모자란 노드가 아니므로 종류에 넣지 않는다.
