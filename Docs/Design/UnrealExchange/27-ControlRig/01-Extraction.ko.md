## 27. Control Rig — 추출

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
      "overrides": [ { "name": "Settings", "type": "FArmSettings", "typeObject": "/Game/Rigs/ArmSettings.ArmSettings",
                       "isArray": false, "isPublic": true, "paths": [ "Settings->Length" ],
                       "value": { "Length": 2, "Width": 1 } } ],
      "bindings": [ { "variable": "Blend", "type": "double", "typeObject": "", "isArray": false, "isPublic": true,
                      "source": "Spine/Blend" } ] }
  ],
  "connections": [ { "connector": { "type": "Connector", "name": "Arm/Root" }, "isPostConstruction": false, "targets": [ { "type": "Bone", "name": "clavicle_l" } ] } ],
  "types": [
    { "path": "/Script/ControlRig.RigElementKey", "kind": "Struct",
      "fields": [ { "name": "Type", "type": "ERigElementType", "typeObject": "/Script/ControlRig.ERigElementType", "isArray": false } ] },
    { "path": "/Script/ControlRig.ERigElementType", "kind": "Enum", "values": [ { "name": "Bone", "value": 1 } ] }
  ]
}
```

- `rigType`은 `IndependentRig`, `RigModule`, `ModularRig`다. `modules`와 `connections`는 조립 rig에만 내용이 있다. 모듈의 순서는 UE의 차례다.
- 모듈의 `overrides`는 덮어쓴 값이 있는 변수마다 하나다. `value`는 덮어쓴 뒤의 변수 전체의 값이고, `paths`는 UE가 덮어쓴 자리다. 추출은 모듈 rig의 인스턴스를 만들고 UE와 같은 차례로 덮어쓴 뒤 읽는다. 그래야 배열의 원소 하나만 덮어쓴 것도 온전한 값이 된다. 덮어쓴 값과 이음에는 변수의 타입과 공개 여부가 있다. 조립 rig의 문서만으로 구조를 칸으로 펼치기 위한 것이다.
- 연결의 `isPostConstruction`은 그 커넥터가 만들고 난 뒤에 잇는 것인지다. 모듈 rig에 있는 설정이다.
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
- `types`는 변수와 핀과 모듈에 나온 구조와 열거형의 표다. 구조의 칸이 다시 구조나 열거형이면 그것도 있다. 경로의 차례다. 값의 덤프에는 칸의 타입과 열거자의 수가 없어, 이것이 없으면 구조를 칸으로 펼치지 못한다(27.4절). 클래스는 없다.
- `settings`에는 `PreviewSkeletalMesh`, `SourceHierarchyImport`, `SourceCurveImport`, `ShapeLibraries`, `RigModuleSettings`만 적는다. 두 에셋 클래스에 같은 이름으로 있는 것이다.

| 진단 | 수준 | 때 |
|---|---|---|
| `RigUpgradeFailed` | 경고 | 그래프를 복제하지 못했거나 낡은 노드 하나를 올리지 못했다. 그 뿌리 그래프를 올리지 않은 채 적는다 |
| `RigLinkLost` | 경고 | 올리면서 핀이 없어진 연결, 없는 핀에 닿는 연결 |
| `UnreadableRigValue` | 경고 | 값을 읽지 못했다. `value`가 없다. 모듈의 덮어쓰기와 이음은 항목이 빠지고, 커넥터의 규칙은 경로만 남는다 |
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
