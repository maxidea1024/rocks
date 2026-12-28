## 25. IK Rig(UE IK Rig)

UE의 `UIKRigDefinition`을 Rocks `IkRig`로 옮긴다([IkRig](../IkRig/README.ko.md) IK7). UE 경로는 `Engine/Plugins/Animation/IKRig/Source/` 아래다.

### 25.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| IK7a | 추출(UE 플러그인, 25.3절) | IK3 |
| IK7b | 설정 읽기 도구, 변환과 임포터 `unreal_ik_rig`(25.4절–25.6절) | IK3 |
| IK7c | golden 묶음(25.7절). 리타깃(26장)과 함께 만든다 | IK7a, IK7b |

### 25.2 클래스

- 교환 클래스 `IKRigDefinition`을 더한다. 우클릭 메뉴에도 더한다.
- 플러그인 RocksExport가 UE의 `IKRig` 플러그인에 기댄다. UE에서 기본으로 켜진 플러그인이다. 프로젝트에서 껐으면 RocksExport를 켤 때 함께 켜진다.
- Rocks로 옮기는 참조는 미리 보기 메시 하나이고 약한 참조다. rig는 스켈레톤을 가리키지 않는다. 본은 이름으로만 적는다.
- UE는 rig의 스켈레톤 사본(`Skeleton.SkeletalMesh`)에도 메시를 적는다. 그래서 묶음의 `dependencies`에는 메시가 hard로 남고, 닫힘 내보내기는 메시를 함께 담는다. 임포트는 메시를 먼저 들이지만, 묶음과 프로젝트에 메시가 없어도 rig를 들인다(경고 `MissingUnrealDependency`). 묶음에 있는 메시의 임포트가 실패하면 rig도 실패한다(9.3절).
- rig를 가리키는 의존은 리타기터에서만 순서와 누락 판정에 쓴다(26.2절). rig를 참조로 옮기는 것이 리타기터뿐이다. 다른 클래스에서는 애니메이션의 클래스(`AnimMontage` 등)를 가리키는 의존과 같이 무시한다(9.3절). 애니메이션 노드의 설정이 가리킨 rig는 어느 임포터도 옮기지 않는다.

### 25.3 추출

`FRocksIkRigExtractor`가 쓴다. 솔버 목록은 `FInstancedStruct`라 UPROPERTY 덤프에 내용이 나오지 않는다. 그래서 `data`에 쓴다.

```json
{
  "goals": [ { "GoalName": "hand_l", "BoneName": "hand_l", "PositionAlpha": 1, "RotationAlpha": 1 } ],
  "solvers": [
    { "type": "/Script/IKRig.IKRigLimbSolver",
      "properties": { "bIsEnabled": true, "Settings": { "StartBone": "upperarm_l", "GoalName": "hand_l" } } }
  ],
  "excludedBones": ["thigh_twist_01_l"],
  "pelvisBone": "pelvis",
  "rootBone": "root",
  "chains": [ { "ChainName": "LeftArm", "StartBone": { "BoneName": "upperarm_l" }, "EndBone": { "BoneName": "hand_l" },
                "IKGoalName": "hand_l" } ]
}
```

- `goals`, `solvers[i].properties`, `chains`의 원소는 UE 구조의 덤프다(11.5절). 키는 UE 이름이다.
- `settings`의 덤프에서 `Skeleton`, `Goals`, `SolverStack`, `RetargetDefinition`은 뺀다. 목표의 `CurrentTransform`과 `InitialTransform`도 뺀다. 편집기가 끌어 놓은 자리와 미리 보기 메시에서 다시 구하는 값이다.
- 솔버의 `type`은 UE 구조의 경로다. 플러그인이 더한 솔버도 같은 모양으로 쓴다.
- UE 5.6 전에 만든 에셋의 솔버(`Solvers_DEPRECATED`)는 로드할 때 UE가 새 목록으로 바꾼다. 추출은 그 결과를 읽는다.

### 25.4 설정 읽기 도구

지금까지의 번역(10.6절 8번)은 덤프를 Rocks 리플렉션 JSON으로 바꾼 뒤 읽는다. IK와 리타깃의 설정은 구조가 스무 가지가 넘고, UE의 납작한 칸 여섯이 Rocks의 벡터 둘이 되는 것처럼 모양이 다른 칸이 많다. 그래서 칸을 바로 읽는 도구 `ExchangeFieldReader`를 둔다.

```cpp
const ExchangeField fields[] = {
    {"StartBone", settings.startBone},
    {"ReachPrecision", settings.options.reachPrecision, AtLeast(0.0)},
    {"HingeRotationAxis", settings.options.hingeAxis, AxisNames},
    ExchangeField::Ignored("BoneName"),
};
auto read = reader.Read(object, fields);
```

- 칸은 UE 키, 값을 둘 곳, 범위로 적는다. 종류는 `bool`, `int32`, `float`, `Name`, `Vec3`, 본 참조(`FBoneReference` — `ExchangeField::Bone`), 열거(이름 표)다. UE의 `double`은 `float`로 읽는다. 회전(`FRotator`, `FQuat`)은 `Quatd`로 읽는다. 뜻이 뒤집힌 `bool`, 1이어야 하는 크기, 구조 안의 칸을 모은 묶음도 있다(26장).
- 칸에 Rocks의 경로(`At`)를 적으면 프로필의 줄을 만들 때 같은 표를 쓴다(26.5절). 읽었지만 값을 바꾸지 않은 칸의 수는 `KeptCount`가 센다. 프로필은 그런 칸을 줄로 만들지 않는다.
- 없는 키는 값을 그대로 둔다(Rocks 기본값은 UE와 같다). 종류가 다르거나, 열거의 표에 없는 이름이거나, 이름으로 쓸 수 없는 글자면 `CorruptBundle`이다.
- 유한하지 않은 수는 값을 그대로 두고 경고한다.
- 범위를 벗어난 값은 자르고 경고 `UnsupportedSetting`을 낸다. UE 편집기가 막지 않는 칸이 있다.
- 목록에 없는 키가 있으면 경고 `UnsupportedSetting`을 낸다. UE가 새 칸을 더했을 때 말없이 빠지지 않게 한다. 뜻을 알고 버리는 키는 `Ignored`로 적는다. 벡터, 본 참조처럼 값 하나로 읽는 UE 구조의 안에서도 같다.
- 경고의 `detail`은 25.6절 표의 행 번호이고, 어느 솔버의 어느 키인지는 로그에 남는다.

### 25.5 변환

**목표와 사슬.**

| UE | Rocks | 비고 |
|---|---|---|
| `GoalName`, `BoneName` | `goals[i].name`, `bone` | |
| `PositionAlpha`, `RotationAlpha` | 버림 | UE의 노드와 컴포넌트가 준 비율이 이긴다. 에셋의 값은 편집기 미리 보기만 쓴다([IKD12](../IkRig/01-Scope.ko.md)) |
| `PreviewMode`, `SizeMultiplier`, `ThicknessMultiplier`, `bExposePosition`, `bExposeRotation` | 버림 | 편집기 값 |
| `ChainName`, `StartBone`, `EndBone`, `IKGoalName` | `chains[i]`의 `name`, `startBone`, `endBone`, `goal` | |
| `excludedBones`, `pelvisBone`, `rootBone` | 같은 이름 | |

**솔버.** `bIsEnabled`는 `isEnabled`다. 꺼진 솔버도 옮긴다.

| UE 구조 | Rocks | 칸 |
|---|---|---|
| `IKRigLimbSolver` | `LimbIkSolverDefinition` | `GoalName` → `goal`, `bEnableLimit` → `limitsRotation`, `bAveragePull` → `averagesPull`, `bEnableTwistCorrection` → `correctsTwist`, `EndBoneForwardAxis` → `endForwardAxis`, 나머지는 같은 이름 |
| `IKRigStretchLimbSolver` | `StretchLimbIkSolverDefinition` | `Goal` → `goal`, `bEnableStretching` → `allowsStretching`, `MaximumStretchDistance` → `maxStretchDistance`, `RotationMode` → `orientsToGoal`(`OrientToGoal`이면 참), `RotateEndBoneWithGoal` → `endRotationAlpha`, `AllBoneSettings` → `bones` |
| `IKRigPoleSolver` | `PoleIkSolverDefinition` | `AimAtGoal` → `goal` |
| `IKRigBodyMoverSolver` | `BodyMoverIkSolverDefinition` | `StartBone` → `bodyBone`, `PositionPositiveX` 등 여섯 → `positionPositive`, `positionNegative`, `RotateXAlpha` 등 셋 → `rotationAxisAlpha`, `AllGoalSettings`의 `InfluenceMultiplier` → `influence` |
| `IKRigSetTransform` | `SetTransformIkSolverDefinition` | `BoneToAffect` → `bone`, `bPropagateToChildren` → `movesChildren` |
| `IKRigFullBodyIKSolver` | `FullBodyIkSolverDefinition` | `GlobalPullChainAlpha` → `pullChainAlpha`, `PrePullRootSettings` → `rootPrePull`, `AllGoalSettings` → `goals`, `AllBoneSettings` → `bones`(축마다 `X`, `MinX`, `MaxX` → `limitX`) |

- 모르는 구조의 솔버는 빼고 경고한다. 나머지는 옮긴다. UE의 다른 플러그인이 더한 솔버가 그렇다.
- UE의 솔버는 목표의 본을 스스로 한 벌 더 적고(`BoneName`), Rocks는 rig의 목표에서 찾는다. 두 이름이 다르면 경고한다. UE 편집기로는 만들 수 없다.
- 늘이는 팔다리(`IKRigStretchLimbSolver`)는 끝 본을 스스로 적고, Rocks도 솔버의 끝 본을 쓴다. UE 5.8 편집기에서 목표를 다른 본으로 옮기면 끝 본이 아니라 **시작 본**이 바뀐다(`FIKRigStretchLimbSolver::OnGoalMovedToDifferentBone`). 그런 에셋은 UE에서도 팔다리가 엉뚱하게 움직인다. 끝 본이 rig의 목표가 있는 본과 다르면 경고하고, 값은 UE와 같게 그대로 옮긴다.
- 0–1을 벗어난 정도는 25.4절에 따라 잘린다. 몸통 옮기기의 정도는 UE 편집기가 끌기만 막아 1보다 크게 적힌 에셋이 있을 수 있다.
- 같은 값이라도 결과가 UE와 다른 곳은 [IkRig 1.5절](../IkRig/01-Scope.ko.md)에 있다. 가져올 때 알리지 않는다.
- 쓴 뒤 `ValidateIkRig`를 부르고, 잘못마다 경고를 로그에 남긴다. 실패로 보지 않는다. 읽을 때도 못 쓰는 솔버만 쉰다.

### 25.6 임포터 `unreal_ik_rig`

| 행 | UE | Rocks | 비고 |
|---|---|---|---|
| 0 | `PreviewSkeletalMesh` | `previewMesh` | 편집기 전용. `references`에 없으면 비우고 경고 `MissingUnrealDependency`(23.6절과 같다) |
| 1 | `BoneSize`, `DrawGoals`, `GoalSize`, `GoalThickness` | 버림 | 편집기 값 |
| 2 | `data.goals` | `goals` | |
| 3 | `data.solvers` | `solvers` | |
| 4 | `data.chains` | `chains` | |
| 5 | `data.excludedBones`, `pelvisBone`, `rootBone` | 같은 이름 | 모르는 `data` 키의 경고도 이 번호다 |

- 모르는 `settings` 키는 경고하고 번호는 `ExchangeUnknownSettingDetail`이다.

- 값을 모두 읽은 뒤에 출력에 쓴다. 읽다가 실패하면 출력은 바뀌지 않는다.
- **재임포트:** 모든 값을 바꾼다. 솔버는 같은 자리에 같은 종류가 있으면 그 객체에 값을 쓰고, 아니면 새로 만든다. 남은 옛 객체는 지운다. 목록에 없이 rig 안에 남아 있던 솔버도 지운다. 그래서 바뀌지 않은 rig를 다시 임포트하면 파일도 같다.
- 솔버 객체의 이름은 `Limb`, `StretchLimb`, `Pole`, `BodyMover`, `SetTransform`, `FullBody`이고, 겹치면 `_1`부터 번호를 붙인다.

### 25.7 시험

- **읽기 도구:** 종류마다의 값, 없는 키, 종류가 다른 값, 범위, 열거의 모르는 이름, 모르는 키와 버리는 키, 할당 실패.
- **변환:** 표의 모든 칸(솔버마다 기본값과 다른 값), 솔버 여섯의 UE 기본값, 꺼진 솔버, 모르는 솔버, 본이 다른 목표, 형식 거부, 읽기와 쓰기의 할당 실패.
- **명령:** 새 임포트, 재임포트(솔버의 종류가 바뀐 것, 줄어든 것, 그대로인 것), 없는 미리 보기 메시. 그대로인 rig는 파일의 bytes까지 같다. 계획 시험은 rig가 메시 뒤에 오는지와 메시가 없을 때 경고뿐인지를 본다.
- **UE 자기 시험:** 여섯 솔버와 사슬을 가진 rig를 만들어 두 번 내보낸 bytes를 비교하고, `data`의 칸을 본다.
- **golden:** 묶음 `GoldenRetarget.rxbundle`(26장)에 여섯 솔버를 모두 가진 rig와 그 메시를 넣는다. 미리 보기 메시가 이어지는 것, 메시를 건너뛰거나 실패한 것, `--only`는 메시가 있어야 하므로 여기서 본다. 시험은 임포트한 값을 보고 메시에 연결해 쉬는 솔버가 없는지 본다. 솔버마다 UE와 같은 자세가 나오는지도 본다(26.7절).
