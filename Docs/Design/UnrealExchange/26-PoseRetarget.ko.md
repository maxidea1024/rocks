## 26. 포즈 리타깃(UE IK Retargeter)

UE의 `UIKRetargeter`를 Rocks `PoseRetarget`으로 옮긴다([PoseRetarget](../PoseRetarget/README.ko.md) RTG9). UE 경로는 `Engine/Plugins/Animation/IKRig/Source/` 아래다. rig는 25장이 옮긴다.

### 26.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| RTG9a | 변환과 임포터 `unreal_ik_retargeter`(26.4절–26.6절) | IK7b, RTG6d |
| RTG9b | 추출(UE 플러그인, 26.3절) | IK7a |
| IK7c | golden 묶음 `GoldenRetarget.rxbundle`(25.7절, 26.7절) | RTG9a, RTG9b |

### 26.2 클래스와 의존

- 교환 클래스 `IKRetargeter`를 더한다. 우클릭 메뉴에도 더한다.
- 리타기터는 rig를 hard로 가리킨다. 원본 rig, 대상 rig와, op이 따로 가진 rig다. 임포트는 rig를 먼저 들이고, 묶음과 프로젝트에 rig가 없으면 리타기터는 실패한다(`MissingDependency`). rig 없이는 사슬도 골반도 알 수 없다.
- **rig를 가리키는 의존은 리타기터에서만 순서와 누락 판정에 쓴다.** 다른 클래스의 애니메이션 노드 설정이 가리킨 rig는 옮기지 않으므로 전과 같이 무시한다(25.2절).
- 리타기터를 가리키는 의존은 쓰지 않는다. 옮기는 클래스가 없다.
- 미리 보기 메시 둘은 약한 참조다. 없으면 비우고 경고한다.

### 26.3 추출

`FRocksIkRetargeterExtractor`가 쓴다. op 목록, 프로필, 오버라이드, 변수는 `FInstancedStruct`와 `FInstancedPropertyBag`이라 UPROPERTY 덤프에 내용이 나오지 않는다. 그래서 `data`에 쓴다.

```json
{
  "sourcePoses": [ { "name": "Default Pose", "RootTranslationOffset": { "X": 0, "Y": 0, "Z": 0 },
                     "bones": [ { "name": "upperarm_l", "rotation": { "X": 0, "Y": 0, "Z": 0, "W": 1 } } ] } ],
  "targetPoses": [],
  "sourcePose": "Default Pose",
  "targetPose": "Default Pose",
  "ops": [
    { "type": "/Script/IKRig.IKRetargetRunIKRigOp",
      "properties": { "Name": "Run IK Rig", "ParentOpName": "None", "ChainMapping": {}, "Settings": { "bEnabled": true } },
      "goals": [ { "chain": "LeftArm", "PositionAlpha": 1, "RotationAlpha": 1 } ] }
  ],
  "profiles": [
    { "name": "Crouch", "bApplyTargetRetargetPose": false, "TargetRetargetPoseName": "None",
      "bApplySourceRetargetPose": false, "SourceRetargetPoseName": "None",
      "ops": [ { "op": "None", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings": {} } ] }
  ],
  "currentProfile": "None",
  "overrideSets": [
    { "Name": "Armed", "ParentName": "None", "bActiveByDefault": false,
      "ops": [ { "op": "FK Chains",
                 "changes": [ { "path": [ { "name": "ChainsToRetarget", "index": 1 }, { "name": "RotationAlpha" } ],
                                "value": 0.5, "curve": "None", "variable": "Speed" } ] } ] }
  ],
  "variables": [ { "name": "Speed", "type": "Float", "struct": "", "value": 0.5 } ]
}
```

- op과 설정은 UE 구조의 덤프다(11.5절). 키는 UE 이름이다. 플러그인이 더한 op도 같은 모양으로 쓴다.
- `settings`의 덤프에서 `data`로 옮긴 것(`RetargetOps`, `Profiles`, `CurrentProfile`, `OverrideSets`, `Variables`, pose 목록과 고른 pose)은 뺀다.
- pose의 본은 이름 차례다. UE의 `TMap`은 차례가 정해지지 않는다.
- `goals`는 IK op에만 있다. 그 op의 rig에서 사슬마다의 목표가 가진 세기다. Rocks rig는 세기를 옮기지 않으므로(25.5절) 여기서 넘긴다. 언제 쓰이는지는 26.4절에 있다.
- 프로필 항목의 `op`이 `None`이면 같은 종류의 op 모두를 바꾼다.
- UE 5.6 전의 프로필은 값을 op이 아니라 프로필의 칸(`RootSettings`, `ChainSettings`, `GlobalSettings`)에 가진다. UE는 로드할 때 옮기지 않고 프로필을 켤 때 합친다. 추출은 그 값이 닿는 op의 에셋 설정을 담고 UE의 함수(`FRetargetProfile::MergeWithOtherProfile`)로 합친 것을 `ops`에 쓴다. pose의 네 값은 프로필의 것 그대로다.
- 오버라이드의 경로는 op의 **설정**에서 시작한다. UE의 글자(`ChainsToRetarget[1]->RotationAlpha`)를 마디로 나눠 쓴다.
- 오버라이드의 `value`는 UE가 글자로 적은 값을 그 칸의 타입으로 읽어 덤프한 것이다. UE의 설정에 그 칸이 없거나 글자를 읽을 수 없으면 `value`를 쓰지 않는다.
- 변수의 `type`은 `EPropertyBagPropertyType`의 이름이고, `Struct`면 `struct`에 구조의 경로가 있다.
- 옛 에셋의 op 값은 로드할 때 UE가 op으로 바꾼다. 추출은 그 결과를 읽는다.

### 26.4 변환

**에셋의 값.**

| UE | Rocks | 비고 |
|---|---|---|
| `SourceIKRigAsset`, `TargetIKRigAsset` | `sourceRig`, `targetRig` | |
| `SourcePreviewMesh`, `TargetPreviewMesh` | `sourcePreviewMesh`, `targetPreviewMesh` | 편집기 전용. 비우면 그쪽 rig의 메시다 |
| `sourcePoses`, `targetPoses` | `sourcePoses`, `targetPoses` | `RootTranslationOffset` → `pelvisOffset` |
| 고른 pose | `sourcePose`, `targetPose` | pose op이 있으면 그것이 고른 것이다 |
| op의 `ChainMapping` | `chainMap` | 아래 |
| 미리 보기의 자리·크기·색·보이기 | `preview` | 편집기 전용([포즈 리타깃 7.2절](../PoseRetarget/07-Editor.ko.md)). `BoneDrawSize`는 사용자 설정이라 버린다 |

**op.** 차례를 지킨다. 칸의 이름은 코드의 표(`ExchangeRetargetOp.h`)가 정본이다. 표 하나로 읽기와 프로필(26.5절)을 함께 한다.

| UE 구조(`IKRetarget…`) | Rocks | 비고 |
|---|---|---|
| `PelvisMotionOp` | `PelvisRetargetStepDefinition` | |
| `FKChainsOp` | `ChainRetargetStepDefinition` | |
| `RunIKRigOp` | `IkRetargetStepDefinition` | rig가 대상 rig와 다를 때만 `rig`를 적는다 |
| `StretchChainOp` | `StretchChainStepDefinition` | |
| `AlignPoleVectorOp` | `AlignPoleStepDefinition` | |
| `PinBoneOp` | `PinBoneStepDefinition` | `GlobalOffset`의 크기는 1이 아니면 경고 |
| `CopyBasePoseOp` | `CopySourcePoseStepDefinition` | `bCopyBasePose`가 거짓이면 끈다 |
| `FilterBoneOp` | `FilterBoneStepDefinition` | `bResetPlayback`은 버린다. Rocks는 다시 틀면 늘 지운다 |
| `AdditivePoseOp` | `AdditivePoseStepDefinition` | |
| `RootMotionOp` | `RootMotionStepDefinition` | `GlobalOffset`의 크기는 1이 아니면 경고 |
| `IKChainsOp` | `ChainGoalStepDefinition` | `EnableIK`는 아래 |
| `BlendToSourceOp` | `BlendToSourceGoalStepDefinition` | |
| `OffsetGoalsOp` | `OffsetGoalStepDefinition` | |
| `ScaleGoalsOp` | `ScaleGoalStepDefinition` | |
| `WeaponGoalOp` | `WeaponGoalStepDefinition` | |
| `StrideWarpingOp` | `StrideWarpGoalStepDefinition` | 앞이 `Z`, `NegZ`면 기본값을 두고 경고 |
| `SpeedPlantingOp` | `SpeedPlantGoalStepDefinition` | 초를 ms로. `Stiffness`는 UE도 쓰지 않는다 |
| `FloorConstraintOp` | `FloorGoalStepDefinition` | 발과 발가락은 아래 |
| `ScaleSourceOp` | `sourceScale` | 꺼진 op이면 기본값 |
| `CurveRemapOp` | `curves` | 여럿이면 켜진 것을 차례대로 합친다 |
| `PoseOp` | `sourcePose`, `targetPose` | |

- **목표 op**은 `ParentOpName`이 가리키는 IK op의 목표 step이 된다. 부모가 없으면 UE에서도 아무 일도 하지 않는다. 빼고 경고한다.
- **모르는 op**은 빼고 경고한다. 나머지는 옮긴다.
- `ScaleSourceOp`과 `PoseOp`이 둘 이상이면 앞의 것만 옮기고 경고한다. Rocks에는 에셋에 하나다. 뺀 op을 바꾸는 프로필도 옮기지 않는다.
- **rig가 없는 `RunIKRigOp`**은 UE에서 돌지 않는다. 끈 step으로 옮기고 경고한다. 프로필이 다시 켜지도 못한다. 다른 op은 `IKRigAsset`이 비면 대상 rig의 사슬을 쓴다(`GetResolvedBoneChains`). 그대로 옮긴다.
- 대상 rig가 아닌 rig의 사슬을 읽는 op은 IK step만 같은 뜻으로 옮길 수 있다. 다른 op은 대상 rig의 사슬을 쓰고 경고한다.
- **사슬의 짝.** UE는 op마다 짝을 가진다. Rocks는 에셋에 하나다. `FKChainsOp`의 것을 쓰고, 없으면 앞의 op의 것을 쓴다. 다른 op의 짝이 이것과 다르면 경고한다. 짝이 없는 사슬은 적지 않는다.
- **`IKChainsOp`의 `EnableIK`.** UE에서는 그 사슬의 목표를 끈다. Rocks의 `ChainGoalSettings::isEnabled`는 목표를 다시 만들지 않는다는 뜻뿐이다([PoseRetarget 1.5절](../PoseRetarget/01-Scope.ko.md)). 그래서 IK step의 그 사슬 줄을 끈다. 줄이 없으면 만든다. 꺼진 `IKChainsOp`은 아무것도 끄지 않는다.
- **IK 줄의 세기.** UE의 `IKChainsOp`은 목표를 정하면서 세기를 1로 쓴다(`IKChainsOp.cpp`). 그래서 rig의 세기는 그 IK op을 부모로 두고 그 사슬의 목표를 정하는 켜진 `IKChainsOp`이 없을 때만 쓰인다. 그때 `goals`의 세기가 1이 아니면 그 사슬의 줄에 `overridesGoalAlpha`로 적는다. IK op이 이미 덮었으면 op의 값이 이긴다.
- **바닥의 발과 발가락.** UE는 `bUseToes`만 켜도 발을 쓴다. `usesFoot`는 `bUseFoot`와 `bUseToes`의 어느 하나고, `toeAlpha`는 `bUseToes`가 꺼지면 0이다. 줄마다 있던 발가락은 step의 목록 하나에 사슬의 이름과 함께 모인다.
- 화면에 그리는 값은 버린다. 범위를 벗어난 값, 모르는 칸은 25.4절과 같다.
- 쓴 뒤 `ValidatePoseRetarget`을 부르고, 잘못마다 경고를 로그에 남긴다. 실패로 보지 않는다.
- 같은 값이라도 결과가 UE와 다른 곳은 [PoseRetarget 1.5절](../PoseRetarget/01-Scope.ko.md)에 있다. 가져올 때 알리지 않는다.

### 26.5 프로필과 오버라이드 묶음

UE에는 op의 설정 전체를 바꾸는 **프로필**과 칸 하나씩 바꾸는 **오버라이드 묶음**이 있다. 둘 다 `RetargetProfile`이 된다. 프로필이 먼저고 오버라이드 묶음이 뒤다. 각각 UE의 차례다.

**프로필.**

- 에셋의 값과 다른 칸만 `overrides`가 된다. UE의 프로필은 저장할 때의 값 전체를 갖지만, 같은 칸까지 줄로 만들면 사람이 읽을 수 없다. 에셋의 값을 나중에 고치면 UE에서는 프로필이 옛값을 지키고, Rocks에서는 적지 않은 칸이 새 값을 따른다.
- **항목은 op의 설정 전체를 바꾼다.** 그래서 op마다 항목 하나만 남는다. UE는 이름이 같은 앞의 항목을 뒤의 것으로 바꾸고(이름이 없는 것끼리도 같다), 이름이 없는 항목을 맨 뒤에 쓴다. 종류는 비교하지 않으므로 종류가 다른 뒤의 항목도 앞의 것을 없애고 아무 일도 하지 않는다. 쓰이지 않는 항목은 경고한다.
- **빠진 줄은 멈춘 사슬이다.** UE의 op은 설정에 줄이 없는 사슬을 다루지 않는다. 에셋에 있고 프로필의 설정에 없는 사슬은 그 step이 아무 일도 하지 않는 값으로 적는다. `isEnabled`가 있는 줄은 끄고, 세기만 있는 줄은 0, 크기만 있는 줄은 1이다. IK 줄은 끄지 않고 `positionAlpha`와 `rotationAlpha`를 0으로 한다. UE의 `RunIKRigOp`은 줄이 없는 목표도 대상 본의 자리에 두고 풀기 때문이다.
- `FKChainsOp`의 `ChainMapping`에서 짝을 없앤 사슬도 멈춘다. 짝을 다른 사슬로 바꾼 것은 옮기지 않고 경고한다(Rocks의 짝은 에셋에 하나다). `RunIKRigOp`의 `IKRigAsset`을 비운 프로필은 step을 끈다. 다른 rig로 바꾼 것은 경고한다.
- 설정의 덤프에 없는 칸은 에셋의 값으로 본다. 추출은 모든 칸을 쓴다.
- `currentProfile`은 `isActiveByDefault`다.
- **pose.** 프로필이 고른 pose를 첫 `PoseOp`이 다시 덮는다. op이 켜졌는지는 보지 않고, 프로필이 바꾼 뒤의 설정을 본다. 이름이 `None`이면 고르지 않은 것이다. 그 결과가 에셋과 다르거나, 프로필이 고른 이름이 그대로 쓰이면 `changesSourcePose`, `changesTargetPose`로 적는다. 에셋과 같은 이름도 적는 것은 다른 프로필 위에 켤 수 있어서다.
- `bForceAllIKOff`는 버린다. UE도 프로필을 합칠 때 옮기지 않는다.
- op에 없는 사슬의 줄, 길이가 다른 목록(고정할 본, 빼는 본, 거르는 본, 발가락)은 옮기지 않고 경고한다. Rocks의 프로필은 칸만 바꾼다.

**오버라이드 묶음.**

- `ParentName`은 `parent`, `bActiveByDefault`는 `isActiveByDefault`다.
- 여러 칸이 정하는 값과 pose는 부모가 바꾼 뒤의 값에서 시작한다. UE가 부모부터 차례로 덮기 때문이다. 부모가 목록의 뒤에 있어도 같다. 돌고 도는 부모는 처음 만난 묶음에서 멈춘다.
- 경로의 줄 번호는 사슬의 이름으로 바꾼다. 사슬마다의 줄이 아니면(고정할 본 등) 번호를 그대로 쓴다.
- 벡터와 회전은 성분마다 한 줄이다.
- 커브와 변수에 이은 칸은 그대로 잇는다. UE처럼 커브가 변수를 이긴다. 커브를 수나 참·거짓이 아닌 칸에 잇거나 변수를 크기가 다른 칸에 이으면 UE는 아무것도 쓰지 않는다. 저장한 값도 쓰지 않는다. 그래서 줄을 만들지 않고 경고한다.
- 변수에 이은 칸의 저장한 값은 변수의 기본값이다. 게임이 값을 주지 않은 동안 UE가 그 값을 쓴다.
- Rocks가 매 프레임 바꾸지 않는 칸([PoseRetarget 5장](../PoseRetarget/05-AssetGame.ko.md))과 단위가 다른 칸(초를 ms로)은 이을 수 없다. 커브면 저장한 값, 변수면 그 기본값만 쓰고 경고한다.
- 변수는 `Bool`, `Int32`, `Float`, `Double`, `FVector`, `FRotator`, `FQuat`만 `gameValues`가 된다. 다른 종류는 빼고 경고한다.

**함께 지키는 것.**

- `ScaleSourceOp`과 `CurveRemapOp`의 값은 에셋의 값이라 프로필이 바꾸지 못한다. 경고한다. 이 두 op의 `LODThreshold`는 UE도 보지 않으므로 알리지 않는다.
- UE의 칸 여럿이 정하는 Rocks 칸은 한 op의 바꿈을 차례대로 모아 그때마다의 값으로 적는다. 하나의 칸만으로 정해질 때만 커브나 변수에 이을 수 있다.
- 사슬의 IK가 켜지는지는 `RunIKRigOp`의 `bEnableIK`와 `IKChainsOp`의 `bEnabled`, `EnableIK`가 함께 정한다. 프로필은 셋을 모두 바꾼 뒤의 값을, 오버라이드 묶음은 바꿀 때마다의 값을 IK step의 줄에 적는다. 꺼진 `IKChainsOp`의 `EnableIK`는 아무것도 바꾸지 않는다.
- rig의 세기를 쓰는지(26.4절)는 에셋을 읽을 때의 상태로 남는다. `IKChainsOp`을 프로필로 켜거나 꺼도 바뀌지 않는다.
- **함께 켤 때의 한계.** 줄은 에셋과 다른 칸만 적으므로, UE에서 프로필의 값이 에셋과 같은 칸은 먼저 켠 프로필의 값을 되돌리지 않는다. 오버라이드 묶음이 여러 칸으로 정하는 값도 에셋(과 부모)에서 시작한다. UE는 프로필을 하나만 켜므로 오버라이드 묶음과 함께 켤 때만 다를 수 있다.
- 프로필이 IK 줄의 세기를 덮지 않으면 에셋이 쓰는 rig의 세기가 그대로 남는다. 다른 칸을 바꾼 프로필이 세기를 1로 되돌리지 않는다.
- UE는 에셋을 로드할 때마다 `SpeedPlantingOp`의 `SpringStrength`를 옛 `Stiffness`에서 다시 구한다. 프로필의 값은 구하지 않는다. 그래서 손대지 않은 프로필도 이 칸이 에셋과 다를 수 있고, 그 차이를 옮긴다. UE가 프로필을 켤 때 쓰는 값이기 때문이다.
- UE는 프로필과 오버라이드 묶음의 이름을 따로 센다. 겹치면 프로필의 이름 뒤에 ` Settings`를 붙이고 경고한다. 그것도 있으면 번호를 더 붙인다. 게임이 부르는 이름은 오버라이드 묶음 쪽을 지킨다. UE 5.8이 프로필을 옛 방식으로 보기 때문이다.

### 26.6 임포터 `unreal_ik_retargeter`

| 행 | UE | Rocks | 비고 |
|---|---|---|---|
| 0 | `SourceIKRigAsset`, `TargetIKRigAsset` | `sourceRig`, `targetRig` | rig를 열 수 없으면 실패 `MissingDependency`, rig가 아니면 `TypeMismatch` |
| 1 | `SourcePreviewMesh`, `TargetPreviewMesh` | 같은 이름 | 편집기 전용. `references`에 없으면 비우고 경고 `MissingUnrealDependency` |
| 2 | 미리 보기 값 | `preview` | `TargetMeshScale`은 0.0001 이상으로 자른다. `BoneDrawSize`는 버린다 |
| 3 | `data.sourcePoses`, `targetPoses` | 같은 이름 | |
| 4 | `data.ops` | `steps`, `sourceScale`, `curves` | |
| 5 | op의 `ChainMapping` | `chainMap` | |
| 6 | `data.profiles` | `profiles` | |
| 7 | `data.overrideSets` | `profiles` | |
| 8 | `data.variables` | `gameValues` | |
| 9 | `data.sourcePose`, `targetPose`, `currentProfile` | `sourcePose`, `targetPose`, `isActiveByDefault` | 모르는 `data` 키의 경고도 이 번호다 |

- 모르는 `settings` 키는 경고하고 번호는 `ExchangeUnknownSettingDetail`이다. 어느 op의 어느 칸인지는 로그에 남는다.
- 값을 모두 읽은 뒤에 출력에 쓴다. 읽다가 실패하면 출력은 바뀌지 않는다.
- **재임포트:** 모든 값을 바꾼다. step과 목표 step은 25.6절의 솔버와 같은 규칙으로 옛 객체를 쓴다. 바뀌지 않은 리타기터를 다시 임포트하면 파일도 같다.
- step 객체의 이름은 `Pelvis`, `Chains`, `Ik`처럼 종류의 이름이고, 겹치면 `_1`부터 번호를 붙인다. 사람이 보는 이름은 UE op의 이름 그대로다. 프로필이 이 이름으로 step을 찾는다.

### 26.7 시험

- **칸 표:** UE의 모든 칸에 기본값과 다른 값을 넣어 두 번 본다. 한 번은 op의 설정으로 넣어 Rocks의 칸을 보고, 한 번은 오버라이드로 넣어 줄의 자리와 값을 본다.
- **구조:** op의 차례, 목표 op의 부모, 에셋의 값이 되는 op, IK 줄, rig가 다르거나 없는 op, 사슬의 짝, 빈 문서, 경고, 형식 거부, 쓰기, 다시 쓰기(그대로인 것, 바뀐 것, 줄어든 것), 읽기와 쓰기의 할당 실패.
- **프로필:** 다른 칸만 옮기기, 남는 항목 하나, 이름 없는 항목, 빠진 줄(op의 종류마다), 짝과 rig를 바꾼 것, pose와 `PoseOp`, IK를 함께 정하는 세 칸, 오버라이드 묶음의 부모(차례가 뒤인 것, 도는 것)와 켜짐, 여럿이 정하는 칸, 커브와 변수(종류마다), 이을 수 없는 칸, 깨진 값, 없는 op과 칸, 이름 겹침. 쓴 에셋에 잘못이 없는지 `ValidatePoseRetarget`으로 본다.
- **계획:** 묶음의 rig 뒤에 온다. 없는 rig는 실패다. 리타기터를 가리키는 의존은 무시한다.
- **명령:** 새 임포트, 고친 값을 되돌리는 재임포트, 파일의 bytes, 깨진 문서.
- **UE 자기 시험:** op 스물하나, 프로필, 오버라이드, 변수를 가진 리타기터를 만들어 두 번 내보낸 bytes를 비교하고 `data`의 칸을 본다. 5.6 전의 프로필도 만들어 합친 값을 본다.
- **golden 임포트:** `GoldenRetarget.rxbundle`(12.3절)에 rig 둘, 메시 둘과 스켈레톤, 리타기터를 넣는다. 시험 `UnrealExchangeRetargetGoldenImport_`는 임포트한 값과 연결, 메시를 건너뛰거나 메시가 실패한 것, 실제 뼈대에 연결해 쉬는 step이 없는지를 본다.
- **golden 자세:** 시험 `UnrealExchangeRetargetGolden_MatchesUnreal`이 같은 움직임을 UE와 Rocks로 옮겨 본마다의 자리와 회전, 목표를 비교한다. UE의 답은 `Tests/Golden/GoldenRetargetPoses.txt`에 있다. 원본은 12프레임이고 여섯째와 열두째를 비교한다. 프레임을 이어서 돌리므로 앞 프레임을 기억하는 op(속도로 발 붙이기, 본 거르기)도 본다.

자세 시험은 op을 하나씩 더해 가며 돌고(`run` 줄), rig의 솔버도 하나씩 켠다. 허용 차이는 0.005cm와 0.01도다. 프로필 `Crouch`, `Stiff`와 오버라이드 묶음 `Armed`, `Aim`도 하나씩 켜고 돌린다. 묶음에는 게임의 값(커브 `ArmCurve`, 변수 `Armor`)도 준다. Rocks가 일부러 UE와 다르게 푸는 셋은 그 본과 자손만 더 벌어질 수 있다. 차이가 사라져도 시험이 실패해 이 표를 고치게 한다.

| run | 다른 본 | 다른 정도 | 까닭 | 까닭을 뺀 run |
|---|---|---|---|---|
| `Pole` | `thigh_l` | 11.7cm, 78도 | UE가 원본과 대상에서 다른 축을 고른다([PoseRetarget 1.5절](../PoseRetarget/01-Scope.ko.md)) | 없다. 같은 축을 고르면 UE의 식이 Rocks의 답과 같은지는 손으로 확인했다 |
| `Solver0`(팔다리) | `upperarm_l` | 1.0cm, 14도 | 비틀기를 자리에도 쓴다([IkRig 1.5절](../IkRig/01-Scope.ko.md)) | `Twistless` |
| `Solver5`(전신) | `pelvis` | 0.1cm, 0.5도 | 하나만 잠근 축도 막는다(IkRig 1.5절) | `Unlocked` |

묶음의 설정으로는 하는 일이 없는 계산은 따로 run을 둔다. `Aim`은 무릎 방향 솔버가 움직이는 목표를 보게 하고, `Bend`는 손을 어깨 쪽으로 눌러 전신 솔버의 선호 각도가 쓰이게 한다. Rocks는 목표의 끄는 힘을 굽는 정도에도 곱하므로(IkRig 1.5절) 시험은 Rocks의 선호 각도를 그 힘으로 나누어 둔다.
