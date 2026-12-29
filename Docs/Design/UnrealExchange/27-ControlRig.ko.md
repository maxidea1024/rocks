## 27. Control Rig(UE Control Rig)

UE의 Control Rig 에셋을 Rocks `ControlRig`로 옮긴다([ControlRig](../ControlRig/README.ko.md) CTR13). UE 경로는 `Engine/Plugins/Animation/ControlRig/Source/`와 `Engine/Plugins/Runtime/RigVM/Source/` 아래다.

### 27.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CTR13a | 추출과 UE 노드 목록(UE 플러그인, 27.3절). 낡은 노드를 사본에서 올리는 것을 먼저 시험한다 | CTR10 |
| CTR13b | 임포터 `unreal_control_rig`, 계층, 컨트롤, 커넥터, 변수(27.4절, 27.5절). 그래프는 비운다 | CTR13a의 형식 |
| CTR13c | 그래프 변환의 뼈대: 식, 읽는 때, 이벤트와 흐름, 변수, 배열, 타입 맞추기(27.6절–27.8절) | CTR13b |
| CTR13d | 노드 표 전부와 목록 시험, 모자란 Rocks 노드(27.8절, 27.10절) | CTR13c |
| CTR13e | 함수, 접은 그래프, 다른 에셋의 함수(27.11절) | CTR13d |
| CTR13f | 모듈과 조립 rig(27.12절) | CTR13e |
| CTR13g | golden 묶음과 UE 자세 비교(27.14절) | CTR13a–CTR13f |

자세 비교는 CTR13d부터 노드를 더하면서 함께 한다. 컴파일은 되지만 뜻이 다른 변환은 이것으로만 드러난다.

### 27.2 클래스와 의존

- 교환 클래스 `ControlRig`를 더한다. UE의 두 에셋 클래스가 모두 이 이름으로 나간다. 실제 클래스는 `ueClass`에 남는다.

| UE 클래스 | 그래프가 있는 곳 |
|---|---|
| `/Script/ControlRigDeveloper.ControlRigBlueprint`(옛) | 자신 |
| `/Script/ControlRig.ControlRigRuntimeAsset`(5.8의 새 에셋) | 편집기 전용 하위 객체 `UControlRigEditorAsset`. `GetEditorAsset()`으로 얻는다 |

- 둘 다 `IControlRigEditorAssetInterface`와 `IRigVMEditorAssetInterface`로 같은 것을 준다. 참조와 `objectPath`는 언제나 바깥 에셋이다. `…_C`나 하위 객체를 가리키는 함수의 주인은 바깥 에셋으로 바꾼다.
- RocksExport가 UE의 `ControlRig`와 `RigVM` 플러그인에 기댄다(모듈 `ControlRig`, `ControlRigDeveloper`, `RigVM`, `RigVMDeveloper`).
- **함수의 주인과 모듈은 UE에서 soft 경로다.** 닫힘(9.3절)은 hard만 따라가므로, 추출이 이 둘을 hard 의존으로 더한다. 그러지 않으면 함수 라이브러리가 말없이 빠진다. UE의 콘텐츠(`/ControlRig/…`, `/ControlRigModules/…`)도 닫힘이 담는다. Rocks는 이 콘텐츠를 배포하지 않는다. 사용자가 자기 UE에서 내보낸다.

| UE의 참조 | Rocks | 묶음에도 프로젝트에도 없을 때 |
|---|---|---|
| 미리 보기 메시, 본을 가져온 메시나 스켈레톤 | `previewMesh`, `skeletonSource`(편집기 전용) | 비우고 경고 `MissingUnrealDependency` |
| 다른 rig의 함수 | `Rig.CallFunction`의 rig | 옮기지 못한 노드(27.9절) |
| 조립 rig가 끼운 모듈 | `modules[i].rig` | 그 모듈과 자식을 빼고 경고 |

- rig의 의존 가운데 메시, 스켈레톤, 다른 rig만 순서와 누락 판정에 쓴다. 없으면 `MissingUnrealDependency` 경고이고 rig는 임포트된다. 노드가 가리키는 그 밖의 에셋은 옮기지 않으므로 보지 않는다.
- rig를 가리키는 의존은 `ControlRig`에서만 순서와 누락 판정에 쓴다. 애니메이션 블루프린트의 노드가 가리키는 rig 등은 어느 임포터도 옮기지 않는다.
- UE에서는 두 rig가 서로의 함수를 부를 수 있다. Rocks의 함수 참조는 Build 의존이라 이런 묶음은 `UnsupportedCycle`이다. 머티리얼 함수와 같다. 실제로 쓰는 에셋이 나오면 다시 본다.

### 27.3 추출

`FRocksControlRigExtractor`가 쓴다. 에셋의 내용은 그래프와 계층 객체 안에 있어 UPROPERTY 덤프로는 나오지 않는다. 그래서 `data`에 쓴다.

```json
{
  "rigType": "IndependentRig",
  "elements": [
    { "type": "Bone", "name": "pelvis", "imported": true,
      "parents": [ { "type": "Bone", "name": "root", "weight": { "Location": 1, "Rotation": 1, "Scale": 1 } } ],
      "local": { "Translation": { "X": 0, "Y": 0, "Z": 96 } },
      "metadata": [ { "name": "Tags", "type": "NameArray", "value": ["body"] } ] },
    { "type": "Control", "name": "hand_l_ctrl", "parents": [],
      "offset": {}, "shape": {}, "transform": {}, "value": {}, "minimum": {}, "maximum": {}, "settings": {} }
  ],
  "variables": [ { "name": "Weight", "type": "double", "typeObject": "", "isArray": false, "isPublic": true, "tooltip": "", "value": 1 } ],
  "graphs": [
    { "path": "RigVMModel", "role": "Event",
      "nodes": [
        { "name": "SetTransform", "kind": "Unit", "type": "/Script/ControlRig.RigUnit_SetTransform",
          "position": [240, 0],
          "pins": [ { "name": "Item", "direction": "Input", "type": "FRigElementKey",
                      "typeObject": "/Script/ControlRig.RigElementKey", "isArray": false,
                      "value": { "Type": "Bone", "Name": "hand_l" } } ] } ],
      "links": [ [ "GetTransform.Transform", "SetTransform.Value" ] ] }
  ],
  "modules": [
    { "name": "Arm", "parent": "Spine", "rig": { "objectPath": "/ControlRigModules/Modules/Arm.Arm" },
      "overrides": [ { "path": "Settings->Length", "value": 2 } ],
      "bindings": [ { "variable": "Blend", "source": "Spine/Blend" } ] }
  ],
  "connections": [ { "connector": { "type": "Connector", "name": "Arm/Root" }, "targets": [ { "type": "Bone", "name": "clavicle_l" } ] } ],
  "types": [
    { "path": "/Script/ControlRig.RigElementKey", "kind": "Struct",
      "fields": [ { "name": "Type", "type": "ERigElementType", "typeObject": "/Script/ControlRig.ERigElementType", "isArray": false } ] },
    { "path": "/Script/ControlRig.ERigElementType", "kind": "Enum", "values": [ { "name": "Bone", "value": 1 } ] }
  ]
}
```

- `rigType`은 `IndependentRig`, `RigModule`, `ModularRig`다. `modules`와 `connections`는 조립 rig에만 내용이 있다. 모듈의 순서는 UE의 차례다.
- 요소마다 종류에 맞는 칸이 있다. 본은 `imported`, 컨트롤은 `offset`, `shape`, `transform`, `value`, `minimum`, `maximum`, `settings`, 커브는 `value`, 커넥터는 `settings`와 `rules`다. 컨트롤과 커브, 커넥터가 아니면 `local`이 있다. 컨트롤의 값은 `ControlType`이 뜻하는 타입으로 적는다. `transform`은 처음 자세의 변환이다. UE는 `Rotator`와 `EulerTransform`의 각도를 변환과 따로 저장하므로 둘이 다를 수 있다(옛 에셋의 각도는 0이다). 자세는 변환이다.
- 노드마다 종류에 맞는 칸이 있다.

| `kind` | 더 있는 칸 |
|---|---|
| `Variable` | `variable`(이름), `isGetter`, `scope`(`Rig`, `Local`, `Argument`) |
| `FunctionReference` | `function`(`owner.objectPath`, `name`) |
| `Collapse` | `graph`(안의 그래프의 `path`) |
| `InvokeEntry` | `entry`(이벤트의 이름) |
| `Comment` | `text`, `size`, `color` |

- 함수의 그래프(`role`이 `Function`)에는 `function`이 있다. `name`, `category`, `keywords`, `description`, `isPublic`, `isPure`, `pins`(라이브러리에 있는 노드의 핀과 기본값), `variables`(지역 변수)다.
- 그래프의 `path`는 뿌리의 이름에 노드의 이름을 `|`로 이은 것이다(`RigVMFunctionLibrary|Shift`).
- `types`는 변수와 핀에 나온 구조와 열거형의 표다. 구조의 칸이 다시 구조나 열거형이면 그것도 있다. 경로의 차례다. 값의 덤프에는 칸의 타입과 열거자의 수가 없어, 이것이 없으면 구조를 칸으로 펼치지 못한다(27.4절). 클래스는 없다.
- `settings`에는 `PreviewSkeletalMesh`, `SourceHierarchyImport`, `SourceCurveImport`, `ShapeLibraries`, `RigModuleSettings`만 적는다. 두 에셋 클래스에 같은 이름으로 있는 것이다.

| 진단 | 수준 | 때 |
|---|---|---|
| `RigUpgradeFailed` | 경고 | 그래프를 복제하지 못했거나 낡은 노드 하나를 올리지 못했다. 그 뿌리 그래프를 올리지 않은 채 적는다 |
| `RigLinkLost` | 경고 | 올리면서 핀이 없어진 연결, 없는 핀에 닿는 연결 |
| `UnreadableRigValue` | 경고 | 값을 읽지 못했다. `value`가 없다. 모듈의 덮어쓰기는 항목이 빠지고, 커넥터의 규칙은 경로만 남는다 |
| `NativeRigModule` | 경고 | 모듈이 C++로 짠 rig를 쓴다. 에셋이 아니라 내보내지 못한다. 경로는 적는다 |
| `RigComponentSkipped` | 정보 | 요소에 붙은 rig 컴포넌트는 적지 않는다 |

**낡은 노드를 먼저 올린다**(CTRD64). UE의 낡은 노드 구조는 187개이고, 로드할 때 저절로 바뀌지 않는다. 추출은 그래프를 임시 패키지에 `DuplicateObject`로 복제하고, 새 `URigVMController`에 스키마와 그래프를 준 뒤 `UpgradeNodes(노드들, true, false)`를 부른다.

- 에셋 전체를 복제하지 않는다. 복제하면 함수의 식별자가 다시 쓰인다.
- `UpgradeNodes`의 `bRecursive`는 결과를 다시 올린다는 뜻이다. 안쪽 그래프로 내려가지 않으므로 그래프마다 안쪽부터 부른다.
- 약 60개는 UE에도 올리는 길이 없다. `"isDeprecated": true`로 적어 내보낸다. 흔한 것(`FABRIK`, `CCDIK`, `Twist Bones`, `Distribute Rotation`, `Slide Chain`의 옛 판)은 Rocks의 표에 넣고 나머지는 옮기지 못한 노드다.
- 그래프만 복제하는 것은 UE가 옛 에셋을 새 에셋으로 바꿀 때 쓰는 방법과 같다(`RigVMBlueprintLegacy.cpp`). 올리지 못한 그래프는 `RigUpgradeFailed`를 내고 낡은 노드를 그대로 적는다.
- 원래 에셋은 건드리지 않는다. 다만 UE가 로드하면서 패키지를 바뀐 것으로 표시하는 일은 이 추출과 상관없이 있다.

**값은 구조로 적는다.** 핀의 값은 UE 안에서 글자다. 뿌리 핀의 `GetDefaultValue()`가 하위 핀을 모두 모아 주므로 그것을 핀의 타입으로 읽어 들인 뒤 11.5절의 덤프로 적는다. Rocks는 UE의 글자 문법을 모른다. 이어지지 않은 입력은 기본값이어도 적는다. 두 엔진의 기본값이 다르다. UE의 글자는 구조 안의 따옴표를 가리지 않으므로, 읽지 못한 값은 하위 핀을 하나씩 읽고, 그래도 안 되면 `value`를 빼고 알린다.

**그 밖의 규칙**

- 연결은 경로의 짝이다. `노드.핀.하위핀`이고 배열의 원소는 번호다(`Parents.0.Weight`).
- 노드의 `kind`는 `Unit`, `Dispatch`, `Variable`, `FunctionReference`, `FunctionEntry`, `FunctionReturn`, `Collapse`, `Aggregate`, `Reroute`, `Comment`, `Enum`, `InvokeEntry`다. `Aggregate`는 UE에서 `Collapse`의 하위 클래스라 먼저 가린다. 안의 노드 종류와 핀만 적는다.
- `Dispatch`의 `type`은 factory 구조의 경로다. 핀마다 정해진 타입이 있고, 정해지지 않았으면 `"isWildcard": true`다.
- 핀에 묶은 변수는 UE가 핀 안에 숨겨 둔 변수 노드다. 보통의 변수 노드와 연결로 풀어 적는다.
- 숨은 핀(`Hidden`)은 빼고, 상수만 받는 핀(`Visible`)은 넣는다.
- `GetAllModels`에는 접은 그래프, 함수 라이브러리와 함수의 그래프가 이미 들어 있다. `role`로 `Event`, `Function`, `Collapse`를 가리고 라이브러리 자체와 `Aggregate` 안의 그래프는 뺀다.
- 함수에는 이름, 분류, 설명, 공개 여부, 값 함수인지, 지역 변수가 붙는다. 함수를 부르는 노드에는 주인의 `objectPath`, 함수 이름, 핀의 목록이 있다. 함수가 읽는 바깥 변수는 `isInputVariable`인 핀이고 `boundVariable`이 묶은 변수의 경로다.
- 요소의 부모 가중, 오프셋, 모양의 변환, 값은 처음 자세(`Initial`)의 것이다. `Settings.ShapeTransform`은 저장되지 않는 값이라 `GetControlShapeTransform`으로 읽는다. 임시 컨트롤(`bIsTransientControl`)은 뺀다.
- 순서: 요소는 계층의 차례, 그래프와 노드는 경로와 이름의 차례, 연결은 글자의 차례다. 같은 에셋은 같은 bytes를 낸다.

**노드 목록.** commandlet `-run=RocksExport -RigNodes=<파일>`이 등록된 모든 노드의 종류, 핀, 타입, 방향, 기본값, 낡은 것인지와 올라가면 되는 노드(`upgradesTo`)를 적는다. dispatch의 핀이 받는 타입은 하나면 `type`, 16개까지는 `types`, 더 많으면 `isWildcard`다. 기본값을 읽지 못하면 `isUnreadable`이다. `types`는 에셋의 것과 같은 표다. 시험 자료 `UnrealRigNodes.json`이 이것이다. 플러그인 `ControlRig`, `RigVM`, `ControlRigSpline`, `FullBodyIK`의 노드만 담는다. 다른 플러그인의 노드(`ControlRigPhysics`, `DeformerGraph` 등)는 옮기지 못한 노드다.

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

- `settings`에서는 미리 보기 메시와 본을 가져온 에셋만 쓴다. 모듈 설정은 CTR13f에서 쓴다.
- 만든 계층을 `BuildRigHierarchy`로 검사하고 잘못은 로그로 알린다. 임포트를 막지 않는다. 편집기에서 고칠 수 있다.
- 값과 그래프를 모두 만든 뒤에 출력에 쓴다. 읽다가 실패하면 출력은 바뀌지 않는다.
- **재임포트는 모든 값과 그래프를 바꾼다.** Rocks에서 고친 그래프도 지워진다. 앞 임포트 뒤에 그래프를 고쳤으면 경고 `RigGraphReplaced`를 낸다. 임포트가 끝난 문서의 해시를 ImportRecord에 적어 두고 견준다.
- 노드의 id는 (에셋의 경로, 그래프의 경로, UE 노드 이름, Rocks 노드의 키, 그 UE 노드에서 같은 키로 만든 차례)의 해시다. 숨은 변수의 노드는 값을 낸 UE 노드의 것이다. 바뀌지 않은 rig를 다시 임포트하면 파일이 bytes까지 같다.
- 그래프를 쓰기 전에 컴파일러로 확인한다. 오류가 난 노드는 27.9절의 옮기지 못한 노드로 적고 그래프를 처음부터 다시 만든다. 옮긴 노드가 컴파일되지 않는 것은 이 임포터의 결함이다. 그래도 프로젝트의 쿠킹을 막지 않는다.
- 결과를 태그에 적고, 재임포트로 옮긴 rig와 멈춘 rig 사이가 바뀌면 경고 `RigResultChanged`를 낸다(머티리얼의 `MaterialResultChanged`와 같다).
- 함수 라이브러리만 다시 임포트하면 부르는 rig가 깨질 수 있다. 명령이 그 라이브러리를 쓰는 rig의 검사를 함께 돌리고 깨진 것을 알린다.
- 보고: 옮긴 노드, 옮기지 못한 노드의 수와 종류별 빈도(10.2절).

### 27.6 식

UE 핀 하나는 Rocks 핀 하나가 아닐 때가 많다. `Aim`은 `Primary.Axis`처럼 구조 하나에 여러 칸을 묶고, `Parent Constraint`의 부모는 (요소, 가중)의 배열이고, `FName` 핀이 컨트롤을 가리킨다. 핀마다 따로 처리하면 연결된 것, 상수인 것, 일부만 연결된 것마다 갈래가 생긴다.

그래서 변환은 핀이 아니라 **식**을 다룬다(CTRD65). UE 핀의 경로 하나는 다음 가운데 하나로 읽힌다.

| 식 | 뜻 |
|---|---|
| 상수 | 핀의 값 |
| 출력 | Rocks 노드의 출력 핀과 그 성분 |
| 칸의 묶음 | 구조의 칸마다 식 하나 |
| 원소의 목록 | 배열의 원소마다 식 하나 |

식을 Rocks 핀에 놓을 때 타입을 보고 정한다.

| 놓을 핀 | 식 | 하는 일 |
|---|---|---|
| 어느 것이나 | 상수, 타입이 맞는 출력 | 값을 적거나 잇는다 |
| 벡터, 각도, 색, 변환 | 칸의 묶음 | 상수 칸을 핀에 적고 이어진 칸을 성분 핀에 잇는다. 변환의 회전 아래와 `Any` 핀에는 성분이 없으므로 `Make` 노드를 넣는다 |
| 요소 | 이어진 `Name`이나 `Type` | `Make Item`을 넣는다 |
| 배열 | 이어진 원소가 있는 목록 | `Make Array`. 64개를 넘으면 나눠 만들어 `Join Arrays`로 잇는다 |
| 각도와 벡터 사이 | 출력 | `Break`와 `Make`를 넣는다 |
| `Name` | 요소 | `Break Item`의 이름 |
| 열거형 | 이어진 `Int` | 값마다 견주는 `If`의 사슬. 열거자가 16개를 넘으면 옮기지 못한다 |
| `Int` | Rocks 열거형의 출력 | `Select`로 UE의 수로 바꾼다 |

- UE 구조를 만드는 `Make`와 푸는 `Break`는 노드가 되지 않고 식으로 풀린다. `ArrayMake`, `Constant`, `Reroute`, 배열의 `Clone`, 열거형의 캐스트도 그렇다. 원소가 모두 상수인 배열은 `Constant` 노드 하나가 된다.
- UE 열거형에 대응하는 Rocks 열거형이 없으면 수로 옮긴다. 수를 거쳐 다른 열거형으로 캐스트한 상수는 값이 같은 열거자가 된다.
- 핀은 전체를 한 번만 읽고, 안쪽은 그 식에서 꺼낸다. 이어진 원소가 많은 배열도 연결의 수에 비례해 끝난다. `Reroute`와 `Constant`는 값을 지나 보내기만 하므로 읽는 쪽마다 읽는다.
- 덤프에 값이 없는 배열 핀도 이어진 원소의 가장 큰 번호만큼 원소가 있다. 65536개를 넘으면 옮기지 못한다.
- 벡터, 변환처럼 Rocks의 값 하나가 되는 구조의 칸은 덤프가 아니라 임포터의 표가 정한 차례를 쓴다. `EulerTransform`은 UE의 칸 차례(이동, 회전, 크기)가 Rocks 변환의 수 차례와 다르다.
- 연결의 고리(깨진 덤프)를 읽은 노드는 옮기지 못한다.
- 읽는 쪽의 경로가 출력보다 깊으면(`Transform.Translation.X`) 성분 핀, `Break Item`, `Get At Index`로 내려간다. `Any` 출력과 변환의 회전에는 성분 핀이 없으므로 그 타입의 `Rig.Constant`를 거친 뒤 내려간다.
- 요소의 종류는 UE의 비트값(`Null`은 2, `Socket`은 128)이고, Rocks는 요소의 종류와 찾기의 종류가 다른 열거형이다. 핀이 어느 쪽인지 보고 바꾼다. 여러 비트를 합친 값은 찾기에서 `All`이 아니면 옮기지 못한다.

### 27.7 읽는 때

값이 맞아도 읽는 때가 다르면 결과가 다르다. 두 엔진 모두 값 노드를 처음 쓰일 때 한 번 계산하고 다시 쓴다(ControlRig 3.4절). 다른 것은 다음과 같고, 거의 모두 **숨은 변수**로 맞춘다(CTRD66). 숨은 변수는 임포터가 rig에 더하는 비공개 변수다. 이름은 `UE노드_핀`이고 겹치면 번호를 붙인다.

| 경우 | UE | 하는 일 |
|---|---|---|
| UE의 실행 노드가 Rocks에서는 값 노드다(`Find Closest Item`, `Spherical Pose Reader`, `Make Transform Array Relative` 등) | 실행 줄의 그 자리에서 잰다 | 그 자리에서 숨은 변수에 적고, 읽는 쪽은 변수를 읽는다 |
| 다른 이벤트의 출력, 뒤에 도는 노드의 출력, 돌지 않을 수 있는 노드의 출력을 읽는다 | 앞에 적힌 값이 남아 있다 | 낸 노드 바로 뒤에서 숨은 변수에 적고, 읽는 쪽은 변수를 읽는다. 어느 연결인지는 따로 셈하지 않고 컴파일러의 진단 `ValueNotReady`와 `ValueMaybeMissing`으로 찾는다 |
| 입출력 핀에 변수를 통째로 이었다 | 노드가 그 변수를 고친다 | Rocks 노드의 핀도 `InOut`이면 그대로 잇는다. 아니면 노드 뒤에 그 출력을 변수에 적는 `Set Variable`을 넣는다. 배열만이 아니라 모든 타입이 그렇다 |
| 변수에서 온 값을 풀거나 바꾸는 노드를 끼운다 | 읽을 때마다 변수의 지금 값이다 | 읽는 노드마다 따로 끼운다. 뿌리가 변수이거나 제자리에서 고친 출력일 때만이다. 그 밖에는 같은 출력에 하나만 끼운다 |

- 입출력 핀에 변수가 아닌 출력을 이었으면 UE는 원래 노드의 값까지 바꾼다. 그 출력을 다른 노드도 읽거나 반복 안에서 거듭 고치면 출력을 숨은 변수에 담고 모두 그 변수를 쓴다. 나눠 쓰는 곳이 없으면 고친 노드의 출력을 다음 노드가 받으므로 변수를 만들지 않는다. 값 노드의 출력은 이벤트마다 다시 계산되므로, 여러 이벤트가 쓰면 이벤트마다 처음 쓰는 자리 앞에서 한 번씩 담는다. `Sequence`처럼 언제나 먼저 도는 갈래에 쓰는 노드가 있으면 그 안이 처음 쓰는 자리이고, 조건에 따라 도는 갈래면 갈래의 앞이다.
- 입출력 핀에 출력이나 변수의 일부(배열의 원소, 벡터의 성분)를 이었으면 Rocks의 노드는 사본을 고친다. 경고한다. 구조 변수의 칸은 Rocks에서도 변수이므로 그 변수가 고쳐지고 경고하지 않는다.
- `Clone`, `Make`, `Break`, 캐스트는 노드가 되지 않지만 UE에서는 값을 베낀다. 변수에서 온 칸은 `Constant` 노드를 거쳐 처음 쓰일 때의 값으로 굳힌다. 그래서 변수의 `Clone`을 고쳐도 변수는 그대로다.
- 구조 변수를 통째로 쓰는 `Set Variable`의 값이 그 변수 자신을 읽으면(`X`와 `Y`를 서로 바꾸는 대입) 모든 칸을 임시 변수에 담은 뒤에 옮긴다. 칸마다 따로 이은 것은 UE도 차례대로 적으므로 그대로 둔다.
- 구조의 배열을 도는 `For Each`는 첫 칸만 반복 노드가 낸다. 몸통이 배열을 고칠 수 있으면 나머지 칸도 바퀴의 첫머리에서 담는다. `Count`는 반복에 들어가기 전에 잰다.

반복의 출력을 몸통 밖에서 읽으면 UE에서는 끝날 때 남은 값이다. 그 값을 숨은 변수에 담고, 밖에서는 변수를 읽는다. 반복까지 가지 않은 프레임에는 앞 프레임의 값이 남는다.

| 출력 | 정상으로 끝남 | `Break`로 끝남 | 한 번도 돌지 않음 |
|---|---|---|---|
| `For Loop`의 `Index` | `Count` | 멈춘 번호 | 0 |
| `For Each`의 `Index` | 배열의 길이 | 멈춘 번호 + 1 | 0 |
| `For Each`의 `Element` | 마지막 원소 | 다음 원소. 없으면 그대로 | 앞 값 |
| `Ratio` | 마지막 바퀴의 값 | 멈춘 바퀴의 값 | 0 |
| `For Each Pose Cache Element`의 항목과 변환, 커브 값 | 빈 요소, 항등 변환, 0 | 멈춘 항목 | 빈 요소, 항등 변환, 0 |

`For Each`의 `Ratio`는 끝난 뒤 UE에서 1보다 크다(길이가 3이면 1.5). 비율이 1을 넘는 것은 UE의 결함이므로 마지막 바퀴의 값을 남긴다.

- `Critical Spring Damp`는 자리와 속도를 핀으로 넘긴다. `Use Current`를 켠 `Spring Interpolate`로 옮기고 두 변수에 되적는다. 속도 변수만 밖에서 바꾸는 rig는 결과가 다르므로 경고한다.
- 함수에 변수를 이은 입력은 UE에서 변수 자체다. Rocks는 복사한다(CTRD51). 함수 안에서 그 변수를 고친 뒤 입력을 다시 읽으면 결과가 다르다. 그런 함수를 부르면 경고한다.

### 27.8 노드 표

UE 노드마다 Rocks 노드 여럿, 속성, 핀의 식을 적은 표를 둔다(CTRD67). 표는 짧은 글이고 노드 하나가 한 묶음이다. 들여쓰지 않은 줄이 UE 노드의 이름이고, 여럿을 적으면 함께 쓴다. 두 칸 들여쓴 줄이 대응이다. 표는 분야마다 `ExchangeRig…Table.cpp` 하나이고 문법은 `ExchangeRigNodeTable.h`에 있다.

```text
GetControlFloat
  value = Rig.GetControlValue{type: "Float"}(control(Control))
  limits = Rig.GetControlLimits{type: "Float"}(control(Control))
  FloatValue -> value.Value
  Minimum -> limits.Minimum
  Maximum -> limits.Maximum
PositionConstraintLocalSpaceOffset
  Rig.PositionConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX,
    followsY: Filter.bY, followsZ: Filter.bZ}(Child, Parents.Item, Parents.Weight, Weight)
```

| 줄 | 뜻 |
|---|---|
| `이름 = 노드{속성: 식}(식, 핀: 식, 핀?: 식)` | Rocks 노드를 하나 만든다. 뒤에서 쓰지 않으면 이름을 적지 않는다. `핀?`은 속성에 따라 없을 수 있는 핀이다 |
| `UE핀 -> 식` | UE 출력의 식 |
| `when 설정 is 값 …` | 설정이 값 가운데 하나면 아래 줄을 쓴다. 겹쳐 쓸 수 있다 |
| `each 배열` | 원소마다 아래의 노드를 만들어 차례로 잇는다(`Set Multiple Controls` 등). 배열이 통째로 이어졌으면 옮기지 못한다 |
| `drop UE핀` | 뜻을 알고 버린다. `unless 값`이 있으면 그 값이 아닐 때 경고한다 |
| `differs 까닭` | 옮기고, 결과가 다를 수 있다고 까닭을 알린다. 이것만 든 `when`은 설정이 이어져 있으면 언제나 알린다 |
| `none 까닭` | 옮기지 못한다. `when` 안에도 쓴다 |
| `skip` | 자세에 영향이 없는 노드다. 실행 줄에서 뺀다 |

- `,`, `(`, `{`로 끝나는 줄은 다음 줄로 이어진다. `#`으로 시작하는 줄은 설명이다.
- 이름 없는 식은 **그 호출에서 이름으로 주지 않은 핀**에 앞에서부터 놓인다. 속성에 따라 가운데에 생기는 핀(`Pole Space`, `Current`)은 이름으로 준다. 그 핀이 있든 없든 뒤의 식이 밀리지 않는다.
- **고르는 핀이나 속성에 닿은 핀이 이어져 있으면** 값마다 노드를 하나씩 만든다. 실행 노드는 `Branch`나 `Switch`로 가르고 출력은 숨은 변수에 모은다. 값 노드는 `If`로 고른다. `bool`과 값이 여덟 이하인 열거형만이고, 노드 하나에 그런 핀은 하나까지다. 넘거나 수인 속성이면 옮기지 못한다.
- 상수만 내는 UE 노드(`Rotation Order`, `Ease Type`, `Curve`, `Enum`, `Constant`)에 이은 것은 상수로 본다.
- 식에 쓰는 함수는 다음과 같다. 상수는 바로 계산하고 이어진 것이면 노드를 넣는다. 함수의 인자에는 UE의 핀과 상수만 쓴다.

| 함수 | 뜻 |
|---|---|
| `bone`, `pivot`, `control`, `curve`, `socket` | 이름을 요소로. 이름의 배열도 된다 |
| `enum(식, UE이름=Rocks이름 …)`, `axis`, `filter`, `channel`, `controlType` | 열거자를 Rocks의 것으로. 배열도 된다 |
| `pick(참거짓, 식, 식)`, `not`, `any(식 …)`, `is(식, 값)` | 고르기와 참거짓 |
| `isNone`, `isEmpty`, `isIdentity` | 빈 이름이나 요소, 빈 배열, 0이나 항등인지. 이어져 있으면 거짓이다 |
| `hasKeys`, `hasCurveAsset` | 곡선에 키가 있는지, 곡선이 에셋인지 |
| `typeOf`, `isArray` | 핀의 UE 타입과 배열인지. 메타데이터처럼 타입을 받는 노드의 속성을 고른다 |
| `columns(배열, 칸 …)` | 구조의 배열에서 적은 칸만 모은 속성. 적지 않은 칸은 이어져 있어도 된다 |
| `made("속성")` | 이 스플라인을 만든 노드의 설정. rig의 만드는 노드들이 서로 다르면 알 수 없다 |
| `changesParents()` | rig에 부모를 바꾸는 노드가 있는지 |
| `isRead(출력)`, `hasMany(배열)` | 출력을 읽는 노드가 있는지, 원소가 둘 이상일 수 있는지 |
| `isLimited(이름)` | 컨트롤의 모든 성분에 최소와 최대가 있는지. 모르는 컨트롤이면 거짓이다 |

- 상수 낱말 `Identity`는 항등 변환과 회전이다. 속성에는 수, 열거자, 이름, 이름의 배열, 곡선, 전신 IK의 목표와 뼈 설정을 적는다.
- 실행 노드가 여럿이면 적힌 차례로 실행 줄에 잇는다.
- 표에 있는 핀은 기본값이어도 UE의 값을 적는다. 표에 없는 핀이 있으면 경고한다.
- 모든 요소를 고르는 노드는 `Whole Rig`를 켠다. UE는 모듈에서도 rig 전체를 본다(ControlRig 18.3절).

**코드가 다루는 노드.** 핀의 수나 타입이 노드마다 다르거나 실행 줄을 가르는 것이다.

| UE | Rocks |
|---|---|
| 이벤트 노드 여덟 | 같은 이벤트. 이벤트 그래프가 여럿이면 하나로 모으고 뒤의 그래프를 아래에 놓는다 |
| `User Defined Event`, `InvokeEntry` | `Rig.NamedEvent`, `Rig.CallEvent`. 이름 없는 이벤트를 부르면 옮기지 못한다 |
| `Sequence`, `Branch`, `For Loop`, `For Each`, `Break From Loop`, `Continue Loop` | 같은 흐름 노드. 출력이 64개를 넘는 `Sequence`는 겹쳐 만든다 |
| `Switch`, `Switch Enum` | `Int`의 `Switch`. 경우의 값이 0부터 이어지지 않거나 64개를 넘으면 `Branch`의 사슬이다 |
| `Run Once` | `Rig.Once`와 `Branch`. 뒤에 `Completed`를 잇는다 |
| `Timer`(흐름) | `Rig.Timer`와, `Completed`로 이은 `Branch` 셋. 한 프레임에 여러 갈래가 돌 수 있다 |
| `For Each Pose Cache Element` | `For Each`와 `Break Pose Item` |
| `If`, `Select`, `Equals`, `Not Equals`, 배열 노드, `Print` | 타입을 받는 노드. `Union`은 `Join Arrays`와 `Unique`다. `Other`가 비면 UE처럼 겹친 원소를 그대로 둔다. `Equals`는 벡터, 각도, 사원수, 변환, 색이면 `Nearly Equal`(1e-4)이고 나머지는 정확히 견준다 |
| `Aggregate` | 두 값 노드의 사슬. `A`, `B`, `C`의 합은 `(A+B)+C`다. 출력을 모은 것도 같은 방법으로 푼다 |
| 변수 읽기와 쓰기 | `Get Variable`, `Set Variable` |
| 함수의 입력 인자 읽기 | `Function Input`의 핀. UE도 그렇게 바꿔 읽는다 |
| 이름으로 찾는 채널 노드 | 컨트롤과 채널이 상수면 그 컨트롤의 자식 채널에서 `DisplayName`이나 이름이 같은 요소. 이어져 있으면 `Find Channel` |
| `Set Spline Points`, `Set Spline Transforms` | 처음 점을 만들기에서 담는 노드가 함께 든다(ControlRig 15.2절) |

**타입 맞추기.** UE의 핀에는 타입이 정해져 있고 Rocks의 `Any`는 연결에서 구한다. 상수만 이은 노드는 타입을 알 수 없고 `Int`와 `Float`가 섞이면 `Float`가 된다. 정수 나눗셈처럼 결과가 달라지는 것이 있다. 그래서 식이 타입을 들고 다니고, 놓는 자리에서 맞춘다.

- UE 노드마다 Rocks 노드를 먼저 모두 만들어 출력의 식을 정하고, 그다음에 입력을 놓는다. 노드를 고르는 `when`은 상수와 이어졌는지만 보므로 입력의 식이 없어도 된다.
- 출력의 타입이 놓을 핀의 UE 타입과 다르면 그 사이에 변환 노드를 넣는다. Rocks가 저절로 바꾸는 것(`Int`에서 `Float` 등)도 `Any`에 놓을 때는 넣는다.
- `Any`에 놓는 상수와 이어지지 않은 `Any` 입력은 UE의 타입을 정한 `Constant`로 놓는다. `Any` 묶음의 타입은 언제나 UE의 타입이 된다.
- 다 만든 그래프를 Rocks의 컴파일러로 확인한다. 읽는 때의 진단은 숨은 변수로 고치고(27.7절), 다른 오류가 난 노드는 옮기지 못한 노드다(27.9절). 고칠 것이 없을 때까지 되풀이한다.

사원수의 곱(`Quat Mul`)은 `B`가 먼저다. `Combine Rotations`에 핀을 바꿔 잇는다(ControlRig 10.7절).

### 27.9 옮기지 못한 노드

쿠킹은 에셋 하나만 실패해도 게시하지 않으므로 컴파일되지 않는 rig를 남기지 않는다. 그렇다고 IK 하나가 빠진 rig를 말없이 돌리면 틀린 자세가 나온다. 그래서 결과는 둘이다(CTRD68).

| 결과 | 언제 | 하는 일 |
|---|---|---|
| **옮긴 rig** | 이벤트에서 닿는 노드가 모두 옮겨졌다 | 그대로 쓴다 |
| **멈춘 rig** | 닿는 노드 하나라도 옮기지 못했거나 컴파일 오류가 있다 | 계층, 컨트롤, 변수, 옮긴 노드를 모두 남기고 이벤트의 실행 줄만 끊는다. 입력 자세가 그대로 나간다 |

- 멈춘 rig는 끊은 이벤트마다 주석을 둔다. 무엇을 채워야 하는지, 그 뒤 어느 핀을 다시 이으면 되는지 적는다. 사람이 몇 군데를 채우고 이으면 돈다.
- 옮기지 못한 노드의 자리는 앞뒤를 이어 둔다. 다시 이었을 때 컴파일되게 하려는 것이다.
  - 실행 노드는 앞과 뒤를 잇는다. 반복과 갈래는 `Completed`로 잇고 몸통과 갈래에만 있던 노드는 함께 옮기지 못한 것이 된다.
  - 입출력 핀의 출력은 그 입력을 그대로 낸다. 다른 출력을 읽던 핀은 자기 값을 쓴다.
  - 그 결과 타입을 잃은 `Any`에는 UE의 타입으로 `Constant`를 넣는다. 더 바뀌지 않을 때까지 되풀이한다.
  - 그 자리에 주석을 둔다. 제목은 UE 노드의 이름이고 글은 이어졌던 핀과 값이다.
- 자세와 상관없는 노드(디버그 그리기, `Print`, 측정, Visual Log)는 옮기지 못해도 멈추지 않는다. 건너뛰고 정보로 알린다.
- 이벤트에서 닿지 않는 노드는 옮기지 못해도 멈추지 않는다. 다만 없는 rig의 함수를 부르는 노드는 닿지 않아도 지운다. 쿠킹의 의존은 닿지 않는 것도 모은다(ControlRig 16.7절).
- 함수가 쓰는 노드를 옮기지 못했으면 그 함수도, 그것을 부르는 같은 에셋의 함수도 옮기지 못한 함수다. 이벤트가 부르면 멈춘 rig다. 부르지 않으면 노드의 경고만 내고 함수의 `Public`을 끈다. 그러면 다른 에셋에서 부르는 rig가 멈춘 rig가 된다. 빈 곳을 채운 뒤 `Public`을 켜고 부르는 rig를 다시 임포트한다.
- 노드마다 경고 `UntranslatedRigNode`를 낸다. `detail`은 까닭(대응 없음, 타입, 이어진 속성, 낡은 노드, 없는 함수, 컴파일 오류)이고 로그에 그래프와 노드의 이름이 남는다. 멈춘 rig는 경고 `RigDisabled`를 하나 더 낸다.

### 27.10 모자란 노드와 대응이 없는 노드

**CTR13d에서 Rocks에 더한 것**

| Rocks | 옮길 UE |
|---|---|
| `Compare Poses`(ControlRig 9.10절) | `Get Pose Cache Delta` |
| `Break Pose`, `Make Pose`(9.10절) | `Get Pose Cache Transform Array`, `Get Pose Cache Items`, `Create Pose Cache`. 계층이 아니라 담은 값을 다룬다 |
| `Break Transforms`, `Make Vectors`, `Break Vectors`(10.6절) | `Transform Array to SRT`, 부모 가중의 배열. 값 노드라 `For Each`로 나눌 수 없다 |
| `Find Channel`(9.4절) | 이름이 이어진 채널 노드 14개. `DisplayName` 메타데이터와 이름을 본다 |
| `Get First Child Chain`(9.7절) | `Chain Harmonics` |
| `CCDIK`의 `Limit Items`(13.7절) | `CCDIK`의 요소마다의 한도 |
| `Remove Tags`의 `Removed`(9.8절) | `Remove Metadata Tag` |

`Intersect Ray`의 비율은 `Closest Points On Rays`의 두 점에서, `Alpha Interpolate`(Quat)는 비율을 섞은 뒤 `Scale Rotation`으로 구한다. 그래서 노드를 더하지 않았다.

**대응 없음.** 표에 까닭과 함께 적는다.

| UE 노드 | 까닭 |
|---|---|
| Pose Asset 노드 13개 | Rocks에 자세 에셋이 없다 |
| `Get User Data`, `Set Shape Library from User Data`, `Shape Exists`, `Cast` | rig가 밖의 객체를 다루지 않는다 |
| `Spawn`/`Get`/`Set Component` | 요소에 붙는 컴포넌트가 없다 |
| `Length`, `Find`, `Reverse`, `Trim Whitespace`, `Split`, `Join`, `To Integer` | 글자열이 없고 이름으로 다룬다(ControlRig 10.7절). 이름에도 있는 것(`Concat`, `Replace`, `Contains`, `Starts With`, `Ends With`, `Chop`, `Left`, `Right`, `Middle`, 대소문자)과 `Pad Integer`는 옮긴다. 이름은 대소문자를 가리지 않는다 |
| `Reset Hierarchy` | 만들기 이벤트가 언제나 처음 계층에서 시작한다. 노드는 지우면 된다 |
| `Matrix` 노드 | 값 타입이 없다 |
| `Now` | 현실의 시각이라 프레임마다 결과가 달라진다 |
| 곡선 에셋을 고른 노드 | 에셋의 키를 노드에 베껴 넣으면 된다 |
| `Set Control Visibility`의 `Pattern` | 이름의 조각으로 컨트롤을 찾는다. `Get Items`와 `For Each`로 고친다 |

**건너뛰는 것**(자세에 영향이 없다): `Add Spaces`, `Set Channel Hosts`, `Get`/`Set Driven Controls`, 측정, Visual Log, `Is Asset Editor Open`(거짓), `Get Interaction`(거짓과 빈 목록), `Visual Debug` 값 노드(값은 지나간다), `Send Event`(편집기에 알릴 뿐이다).

**뜻이 조금 다른 것.** 옮기고 경고한다.

- `Set Default Parent`는 `Set Parent`다(모든 부모를 바꾸고 전역 자리를 지킨다). `Get Parent` 등의 `bDefault…`가 참이면 처음 부모를 묻는 것인데 Rocks는 지금 따르는 부모를 준다. 부모를 바꾸는 노드가 rig에 없으면 같으므로 그때는 경고하지 않는다.
- `Average Over Time`과 `Value Over Time`의 프레임 수는 60으로 나눈 초다.
- 컨트롤을 만드는 노드의 성분마다 다른 제한은 하나로 합친다(ControlRig 9.9절).
- `Import Skeleton`의 이름공간, 소켓, 가상 본은 고를 수 없다.
- 디버그 그리기의 `World Offset`이 항등이 아니면 버린다.
- 벡터의 `Make Relative`와 `Make Absolute`는 부모가 벡터다. 빼기와 더하기로 옮긴다. 사원수의 것과 `Mirror`는 부모를 `Make Transform`으로 만든다.
- 가중이 1이 아닌 `CCDIK`와 `FABRIK`: UE는 부모를 옮긴 뒤의 자세에서 요소마다 다시 섞어 끝이 가중보다 더 간다. Rocks는 사슬을 한 번 섞는다.
- 가중이 1이 아닌 지역 공간의 `Set Control Vector`와 `Set Control Rotator`: UE는 컨트롤의 값이 아니라 0에서 섞는다. 정수 컨트롤은 UE가 섞은 수를 버림하고 Rocks는 가중 0.5에서 바꾼다.
- `Multi FABRIK`: UE는 뿌리의 회전을 쓰지 않는다. Rocks에서는 뿌리도 사슬 쪽으로 돈다.
- `Spline Constraint`의 `Maximum`이 1이 아니면 UE는 `Stretched`에서 두 번 곱하고 `Front`에서는 쓰지 않는다.
- `Modify Transforms`의 `Additive Global`에 부모와 자식이 함께 있으면 UE는 자식을 두 번 옮긴다.
- `Chain Harmonics`의 `Reach`와 물결을 함께 켜면 UE는 요소마다 차례로, Rocks는 사슬마다 차례로 한다.
- 스프링이 지금 값을 받으면서 목표에서 시작하는 설정, 참에서 시작하는 `Flip Flop`(UE는 언제나 거짓부터다), 제한이 없는 컨트롤의 최소와 최대를 읽는 것, 정수 컨트롤의 열거형.
- 상자와 광선의 노드는 칸의 묶음과 `Bounds`, `Ray` 노드로 옮긴다. 결과가 다르지 않다.

### 27.11 함수와 접은 그래프

**접은 그래프를 먼저 편다.** 덤프를 읽는 단계에서 접은 그래프를 없앤다. 경계의 값 핀은 저마다 재경유 하나가 되고, 실행 연결은 경계를 건너 바로 잇는다. 그래서 식과 읽는 때와 흐름의 규칙(27.6절–27.9절)은 접은 그래프를 모른다. UE도 접은 그래프를 건너 읽으므로 뜻이 같다. 다 만든 뒤 안쪽부터 다시 접는다. 제목은 UE 노드의 이름이다. 접지 못하면(이벤트가 든 것, 경계의 핀이 1024개(노드 하나의 핀의 한도)를 넘는 것) 펼친 채로 둔다. 접은 뒤 한 번 더 컴파일해 오류면 펼친 문서를 쓴다.

**함수.**

- 함수의 그래프 id는 함수 이름의 해시다. 핀의 id는 (함수 이름, 핀 이름, 칸, 입력인지)의 해시다. 이름은 영문 소문자로 맞춘 뒤 구한다. 부르는 쪽은 자기 묶음에 든 것만으로 같은 id를 안다. UE에서 함수의 이름을 바꾸면 다른 함수가 되므로 부르던 rig도 함께 다시 임포트한다. UE의 `Variant.Guid`는 갈래끼리 같아서 쓰지 않는다.
- 구조 핀은 칸마다 핀 하나다. 이름은 `핀.칸`이다. 실행 핀이 없으면 값 함수(`Pure`)다. 부르는 노드에 적지 않은 입력의 기본값은 함수의 덤프에 있는 핀의 값이다.
- 핀의 타입이 Rocks에 없으면(객체 등) 그 핀을 빼고, 그 핀을 읽는 노드는 옮기지 못한 노드다.
- `Function Return`이 실행 줄에 닿지 않으면 UE에서 출력은 기본값이다. Rocks는 이것을 오류로 보므로, 시작 뒤에 `Sequence`를 두어 값을 적지 않은 `Function Output`을 먼저 지난다.
- 지역 변수와 함수 안의 숨은 변수(27.7절)는 함수의 지역 변수다. 이름이 같으면 지역 변수가 rig의 변수를 가리는 것은 덤프의 `scope`가 말한다. 지역 변수는 부를 때마다 처음 값이다. 함수 안에서 이번에 돌지 않은 노드의 출력을 읽으면 UE는 앞에 부른 때의 값이고 Rocks는 기본값이다.

**바깥 변수.** 함수가 rig의 변수를 읽으면 UE는 그 변수를 함수의 핀으로도 만든다(`isInputVariable`). 이 핀은 함수의 핀이 아니라 바깥 변수다. 함수 안에서는 이름이 같은 rig의 변수를 읽는다. 사람이 핀을 바깥 변수로 정하면 그 이름의 변수가 rig에 없을 수 있다. 그때는 비공개 변수를 더한다.

| 부르는 함수 | 묶은 것 | 하는 일 |
|---|---|---|
| 다른 에셋 | 변수나 구조 변수의 칸 | `Rig.CallFunction`의 변수 잇기 |
| 다른 에셋 | 그 밖의 성분(`Var.X`) | 부르기 앞에서 숨은 변수에 담아 잇는다. 함수가 고친 값은 돌아오지 않으므로 경고한다 |
| 다른 에셋 | 묶지 않음, 함수의 지역 변수, 없는 변수 | 옮기지 못한 노드다. 묶지 않은 것은 UE에서도 컴파일 오류다 |
| 같은 에셋 | 이름이 같은 변수 | 할 일이 없다 |
| 같은 에셋 | 다른 변수 `M` | 이어진 입력을 먼저 숨은 변수에 담는다. 그 뒤 함수가 쓰는 변수에 `M`을 담고, 부른 뒤 되돌려 적는다. 값 함수면 옮기지 못한 노드다 |
| 같은 에셋 | 성분, 또는 두 핀을 같은 변수에 | 옮기지 못한 노드다 |

UE에서 `M`만 쓰던 함수가 이 바꿔치기나 숨은 변수 때문에 다른 변수도 쓰게 되면 다른 rig는 그 변수를 주지 못한다. 그런 함수와 그것을 부르는 함수는 공개하지 않고, UE에서 공개였으면 경고한다. 값으로 준 변수를 함수가 바깥 변수로도 고치면 결과가 다르므로 경고한다(27.7절). 다른 에셋의 함수면 고치는지 보지 않고 경고한다.

이벤트의 그래프에 남은 함수의 시작과 끝은 UE에서 돌지 않는다. 옮기지 못한 노드로 다룬다.

**다른 에셋의 함수.** 라이브러리는 부르는 rig보다 먼저 임포트된다. 서로 부르는 두 rig는 임포트 계획이 순환으로 거절한다. 그래서 부르는 rig를 만들 때 라이브러리의 문서를 열어 함수, `Public`, 핀과 타입을 확인한다. 하나라도 없으면 옮기지 못한 노드(없는 함수)이고, 닿지 않는 노드여도 지운다. 라이브러리가 부르는 rig까지 열어 27.5절의 컴파일에 준다. 라이브러리가 묶음에 없거나 열리지 않으면 경고하고 없는 함수로 본다.

### 27.12 모듈과 조립 rig

- 커넥터의 설정: `Type`(기본, 보조), `bOptional`, `bIsArray`, `bPostConstruction`(→ `isAfterConstruction`), `Description`, `Rules`. 규칙은 UE의 여섯(`And`, `Or`, `Type`, `Tag`, `ChildOfPrimary`, `ArraySize`)을 같은 규칙으로 옮긴다([ControlRig 18.8절](../ControlRig/18-Modules.ko.md)). 플러그인이 더한 규칙, 추출이 읽지 못해 경로만 있는 규칙, 최대가 0인 `ArraySize`는 빼고 경고한다. Rocks에서 최대 0은 제한이 없다는 뜻이다.
- **모듈 rig의 에셋에 적힌 요소는 옮기지 않는다.** UE의 모듈 인스턴스에는 커넥터만 들어가고, 적힌 본과 컨트롤은 미리 보기에만 쓰인다. Rocks는 적힌 요소를 캐릭터에 넣는다(CTRD61). 그대로 옮기면 만들기 그래프가 만든 것과 겹친다. 스켈레톤에서 온 본만 남기고 나머지는 정보로 알린다.
- 모듈 설정(`Identifier`, `Icon`, `Category`, `Keywords`, `Description`)은 분류와 검색어, 설명만 쓴다. `ExposedConnectors`는 커넥터의 목록과 같으므로 버린다.
- 조립 rig의 모듈은 `modules[i]`다. `ParentModuleName`은 `parent`다. 변수 잇기는 모듈에 있고(`Bindings`), 커넥터의 연결은 모델에 `모듈/커넥터`의 목록으로 있다. 대상이 여럿이면 배열 연결이다.
- `ConfigOverrides`는 변수의 값이다. 변수 안쪽의 경로(`Var->X`)면 모듈의 기본값에 그 칸만 바꾼 값을 적는다. 공개 변수가 아니면 빼고 경고한다.
- 조립 rig 자신의 그래프는 옮기지 않는다. UE도 돌리지 않는다. Rocks에서는 이벤트가 있으면 컴파일 오류다. 비어 있지 않으면 알린다.
- 모듈이 멈춘 rig여도 커넥터는 남으므로 조립 rig는 컴파일되고 다른 모듈은 돈다.

### 27.13 결과가 UE와 다른 곳

[ControlRig](../ControlRig/README.ko.md)의 각 장이 적은 차이가 그대로 남는다. 임포터는 값과 연결로 알 수 있는 것만 알린다. 27.7절의 변수, 27.10절의 "뜻이 조금 다른 것"이 그렇다.

다음은 드물거나 UE의 결함이어서 알리지 않는다.

- `Get Chain`의 처음과 끝이 같으면 UE는 빈 배열, Rocks는 요소 하나다. 끝이 소켓이면 UE는 그 부모까지다.
- 없는 요소와 커브를 담은 `Create Pose Cache`는 UE가 그 원소를 뺀다. Rocks는 남긴다.
- 태그의 목록이 비면 UE는 태그가 없는 요소를 거짓으로 본다. Rocks는 참이다.
- 음수를 자릿수에 맞춰 이름으로 바꾼 글, 법선이 0인 평면.
- `Spring Interpolate`(벡터)의 `Velocity`를 UE는 쓰지 않는다. Rocks는 진짜 속도를 낸다.
- `Basic IK`에서 UE는 아래 요소의 크기와 굴림을 위 요소에서 가져온다. Rocks는 자기 것을 지킨다.

### 27.14 시험

- **목록:** `Tests/RigNodes/UnrealRigNodes.json`의 낡지 않은 모든 노드가 표, 코드가 다루는 것, 대응 없음, 건너뛰는 것 가운데 정확히 하나에 있다. 표의 노드는 모든 핀이 쓰이거나 버린다고 적혀 있다. 표가 쓰는 Rocks의 노드, 핀, 속성이 있고 타입이 맞다. UE 자기 시험이 목록을 다시 뽑아 자료와 견준다.
- **표의 노드마다:** 모든 핀이 상수인 것, 모든 핀이 이어진 것, 벡터·회전·변환의 출력에서 성분만 읽는 것을 옮기고 컴파일한다. 출력을 읽는 두 노드 사이에서 변수가 바뀌는 것, 노드와 읽는 노드 사이에서 요소가 움직이는 것, 입출력 핀에 변수를 이은 것은 돌려서 값을 본다.
- **결과:** 목록의 노드를 UE의 기본값으로 놓고 몇 핀만 바꿔 돌린다. UE의 식으로 셈한 값과 견준다. 핀이 밀리거나 뒤바뀐 것, 단위가 다른 것은 컴파일로 드러나지 않는다.
- **식:** 일부만 이어진 구조와 배열, 배열의 구조, 구조의 변수와 함수 핀, 이름과 요소, 오일러 벡터, 열거형과 수, 성분까지 내려가는 출력, `Make`를 건너는 것.
- **읽는 때:** 27.7절의 네 경우를 이벤트 사이, 반복 안, 함수 안에서.
- **흐름과 타입:** 이벤트 여럿, 65개 갈래, 띄엄띄엄한 `Switch`, 흐름 `Timer`의 여러 갈래, 상수만 이은 `Any`, 정수 나눗셈을 실수 핀에 이은 것, 사원수의 곱.
- **못 옮긴 노드:** 실행 줄의 가운데와 끝, 값 노드, 반복, 배열을 고치는 노드, 함수 안. 프로젝트가 쿠킹되고, 입력 자세가 그대로 나가고, 실행 줄을 다시 이으면 컴파일된다.
- **함수:** 값 함수와 실행 함수, 구조 핀, 지역 변수, 함수 안의 숨은 변수, 닿지 않는 `Function Return`, 다른 에셋의 함수, 없는 rig와 함수와 핀, 비공개 함수, 옮기지 못한 함수를 부르는 함수와 이벤트, 묶은 변수의 표마다 하나.
- **접은 그래프:** 겹친 것, 구조의 칸이 경계를 건너는 것, 비어 있는 것, 경계의 적은 값, 반복의 몸통, 핀이 한도를 넘는 것, 함수 안의 것. 접은 결과와 펼친 결과가 같다.
- **조립 rig:** 모듈의 값과 연결, 요소가 적힌 모듈.
- **명령:** 새 임포트, 재임포트의 bytes, 고친 그래프의 재임포트, 라이브러리만 다시 임포트, 형식 거부, 할당 실패.
- **UE 자기 시험:** 두 번 내보낸 bytes가 같고, 내보낸 뒤 에셋이 바뀐 것으로 표시되지 않는다. 낡은 노드가 올라간다. 함수의 주인과 모듈이 닫힘에 든다.
- **golden:** 묶음 `GoldenControlRig.rxbundle`에 UE가 만든 rig들을 넣는다. 팔 IK와 폴, 척추의 스플라인, 조준과 제약, 함수와 반복, 조립한 팔이다. UE가 정한 입력으로 여러 프레임을 돌린 뒤의 모든 요소의 전역 변환을 함께 담고, Rocks가 임포트하고 컴파일해 같은 입력으로 돌린 값과 견준다. 허용 오차는 노드의 장이 적은 차이를 따른다.

### 27.15 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| CTRD64 | 낡은 노드는 UE 안에서 새 노드로 올려 내보낸다 | 낡은 구조 187개를 Rocks가 알 필요가 없다. 핀이 어디로 갔는지는 UE가 안다 |
| CTRD65 | 핀이 아니라 식을 옮기고, 구조는 칸마다 값 하나로 펼친다 | 상수, 연결, 일부만 연결된 것을 한 방법으로 다룬다. 구조를 버리면 제약의 부모 목록과 상자가 모두 빠진다 |
| CTRD66 | 읽는 때가 다른 값은 숨은 변수에 담는다 | 값은 맞는데 때가 달라 틀린 자세는 컴파일러도 사람도 찾기 어렵다 |
| CTRD67 | 노드의 대응은 코드가 아니라 짧은 글의 표로 적는다 | 노드가 600개를 넘는다. 표는 UE의 목록과 기계로 견줄 수 있어 빠진 핀을 시험이 찾는다 |
| CTRD68 | 닿는 노드 하나라도 옮기지 못하면 이벤트를 끊고 나머지는 모두 남긴다 | 그 노드만 건너뛰면 틀린 자세가 말없이 나가고, 컴파일 오류로 두면 프로젝트의 쿠킹이 막힌다 |
