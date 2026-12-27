# 5. 에셋과 게임

각 단계를 시작할 때 이 장의 해당 절을 자세히 고쳐 쓴다.

## 5.1 에셋(RTG4a, RTG4b)

```
IkRig (더하는 필드)
  pelvisBone, rootBone
  chains[]          이름, 시작 본, 끝 본, 목표 이름

PoseRetarget
  sourceRig, targetRig      IkRig 참조(RTD15)
  sourcePoses[], targetPoses[]   이름, 골반 이동, 본마다의 회전
  sourcePose, targetPose    쓸 pose의 이름. 비우면 메시의 기준 pose
  chainMap[]                대상 사슬 → 원본 사슬
  steps[]                   RetargetStepDefinition 하위 객체. 적은 차례대로 돈다
  sourceScale, curves       4.4절
  sourcePreviewMesh, targetPreviewMesh   편집기가 보일 메시(편집기 전용). 비우면 rig의 것(RTD50)
  profiles[]                5.2절
```

### step 정의

모두 `name`(편집기와 프로필이 부르는 이름), `isEnabled`(참), `lodLimit`(−1 — 2.7절)이 있고, 설정은 `settings`에 담는다.

| 정의 | 만드는 step |
|---|---|
| `PelvisRetargetStepDefinition` | 골반(3.1절) |
| `ChainRetargetStepDefinition` | 사슬(3.2절) |
| `IkRetargetStepDefinition` | IK(4.1절). `rig`(비우면 대상 rig)와 `goalSteps[]`가 더 있다 |
| `StretchChainStepDefinition`, `AlignPoleStepDefinition`, `PinBoneStepDefinition`, `CopySourcePoseStepDefinition`, `FilterBoneStepDefinition`, `AdditivePoseStepDefinition` | 본 step(4.3절) |
| `RootMotionStepDefinition` | 루트 모션(4.4절) |

IK step의 `goalSteps[]`에는 `RetargetGoalStepDefinition`을 상속한 것을 넣는다: `ChainGoalStepDefinition`, `BlendToSourceGoalStepDefinition`, `OffsetGoalStepDefinition`, `ScaleGoalStepDefinition`, `WeaponGoalStepDefinition`, `StrideWarpGoalStepDefinition`, `SpeedPlantGoalStepDefinition`, `FloorGoalStepDefinition`(4.2절). 이것들에도 `name`, `isEnabled`, `lodLimit`이 있다.

다른 모듈이 step을 더하려면 정의를 상속해 두 함수를 만든다.

```cpp
Result<UniquePtr<RetargetStep>> CreateStep(RetargetStepCreateContext& context) const noexcept override;
void Validate(RetargetValidateContext& context) const noexcept override {
    context.Check("settings", settings);   // 칸의 값과, 목록의 항목에 적은 chain
    context.NeedBone("settings.tailBone", settings.tailBone);
    if (settings.links < 2) {
        context.AddProblem("settings.links", "a tail needs two or more links");
    }
}
```

`Check`는 수, 벡터, 회전의 값과 목록의 항목에 있는 `chain`(대상 rig의 사슬)만 본다. 원본의 사슬, 비우면 rig의 골반이나 루트를 쓰는 본, 리타깃 pose, 에셋 참조는 정의가 따로 본다. 목표 step을 담는 정의(`GoalSteps()`)는 그것을 스스로 만들어야 한다. 엔진에는 IK step뿐이다.

`RetargetStepCreateContext`는 만드는 데 필요한 에셋을 준다: rig의 실행 사본(같은 rig는 한 번만 만든다), 대상 rig, 대상의 리타깃 pose(이름으로), 에셋 Registry.

### 실행 사본 — `BuildRetargetTemplate`

에셋마다 하나인 불변 `RetargetTemplate`(2.1절)을 만든다. 잘못은 모두 경고로 알리고 쓸 수 없는 것만 뺀다(IK Rig 5.1절과 같다).

- 두 rig의 실행 사본(`IkRigTemplate`)에서 쓸 수 있는 사슬과 골반, 루트를 옮긴다. rig가 비었거나 읽지 못하면 오류다. 옮길 뼈대가 없다.
- 없는 이름의 리타깃 pose는 기준 pose로 바꾼다. 같은 이름의 pose가 둘이면 앞의 것이다.
- 꺼졌거나 비었거나 만들지 못한 step은 뺀다. 칸을 덜 채운 step은 남고 메시에 연결할 때 쉰다. 번호는 에셋의 목록에서의 번호다. 목표 step도 같다.
- `AdditivePose`의 pose가 없으면 그 step을 뺀다.

### 검사 — `ValidatePoseRetarget`

잘못을 모두 모은다. 항목은 까닭, step과 목표 step의 번호, 칸의 경로다. 경로는 step이 있으면 그 정의에서, 없으면 에셋에서 시작한다.

| 까닭 | 칸 |
|---|---|
| 비었거나 읽지 못하는 rig | `sourceRig`, `targetRig`, IK step의 `rig`(읽지 못할 때만) |
| 이름이 없거나 앞과 겹친 pose, 이름이 없는 본의 회전, 앞에서 이미 돌린 본(뒤의 것을 쓴다) | `sourcePoses[1].name`, `targetPoses[0].rotations[3].bone` |
| 없는 pose | `sourcePose`, `targetPose`, `AdditivePose`의 `settings.pose` |
| 짝에 적은 대상 사슬이 비었거나 앞과 겹쳤거나 대상 rig에 없음, 원본 사슬이 원본 rig에 없음 | `chainMap[2].targetChain` |
| 비었거나 읽지 못하는 step | 번호만 |
| 이름이 앞의 step이나 목표 step과 겹침 | `name`. 이름이 없는 것은 잘못이 아니지만 프로필이 부르지 못한다 |
| 설정에 적은 사슬이 비었거나 대상 rig에 없음, 한 목록에서 앞과 겹침 | `settings.chains[1].chain` |
| 있어야 하는 본을 비움(핀의 두 본, 거르는 본, 복사에서 뺄 본, 발가락) | `settings.pins[0].to` |
| 비우면 rig의 골반이나 루트를 쓰는 칸인데 rig에도 없음(골반 step의 두 본, 루트 step이 쓰는 본, 본을 중심으로 삼는 `sourceScale`) | `settings.targetBone`, `sourceScale.pivotBone` |
| 손의 IK 본이나 무기를 옮길 IK 본을 적고 손 본을 비운 무기 step | `settings.leftHandBone` |
| step이 스스로 찾은 잘못. 설명도 step이 적는다: 목록에 없는 사슬의 발가락, 원본의 크기만 복사하는 핀 | `settings.toes[0].chain`, `settings.copiesScale` |
| 유한하지 않은 값, 길이가 0인 회전 | 모든 칸 |
| 커브 짝의 빈 이름, 앞과 겹친 `target` | `curves.maps[1].target` |

- 이름은 rig에 적힌 것과 견준다. 메시에 본이 있는지는 연결할 때 본다(2.1절).
- 꺼진 step의 칸은 검사하지 않는다. 이름이 겹친 것은 본다. 꺼진 IK step 안의 목표 step도 같다.
- 원본의 짝이나 목표가 없어서 쉬는 사슬은 연결할 때 알린다(2.1절). 범위를 벗어난 값은 알리지 않고 가까운 끝값으로 맞춘다. 범위는 칸의 설명에 있고 편집기는 그 밖의 값을 받지 않는다.
- rig가 비었거나 읽지 못하면 그 rig의 사슬과 골반, 루트는 견주지 않는다. 비운 것만 알린다.
- rig 자신의 잘못은 rig의 검사가 알린다. 실행 사본을 만들 때는 rig마다 한 번 경고로 나온다.
- `IkRig`의 검사에 사슬을 더한다: 빈 이름, 앞과 겹친 이름, 비운 본, 목록에 없는 목표, 앞의 쓸 수 있는 사슬과 같은 목표. 이름과 두 본이 있고 이름이 겹치지 않은 사슬만 `IkRigTemplate::Chains()`에 담는다. 골반과 루트는 비워도 된다.

### 편집 함수(RTG4b)

에셋을 고치는 함수다(`PoseRetargetEdit.h`). 편집기와 commandlet이 쓰고 실행 중에는 부르지 않는다. 에셋은 읽을 때 스스로 고쳐지지 않는다. rig를 바꾸거나 rig의 사슬을 고친 쪽이 아래 함수를 부른다. 부르지 않으면 검사가 없는 사슬을 알린다.

| 함수 | 하는 일 | UE |
|---|---|---|
| `MapRetargetChains(…, match, rows)` | 사슬의 짝을 정한다 | `AutoMapChains` |
| `FillRetargetStep(…, step)` | step이나 목표 step 하나의 목록을 rig에 맞춘다. 더한 직후에 부른다 | `OnAddedToStack` |
| `FillRetargetSteps(…)` | 모든 step과 목표 step의 목록을 맞춘다. 짝을 바꾼 뒤에 부른다 | `OnAssignIKRig`의 목록 맞추기 |
| `RenameRetargetChain(…, side, from, to)` | rig에서 사슬의 이름을 바꾼 뒤에 부른다. 짝과 모든 step이 새 이름을 쓴다 | `OnTargetChainRenamed` |
| `UniqueRetargetStepName(…, base, ignoredStep)` | 다른 step과 겹치지 않는 이름. 겹치면 `IK_1`, `IK_2`로 센다. 이름을 바꾸는 step은 `ignoredStep`에 준다 | `GetUniqueOpName` |
| `RenameRetargetStep(…, step, to)` | step의 이름을 바꾸고 프로필이 새 이름을 쓰게 한다(5.2절) | `SetOpName` |
| `RemoveRetargetStepOverrides(…, step)` | step을 목록에서 지우기 직전에 부른다. 프로필에서 그 step의 값을 지운다(5.2절) | `RemoveRetargetOp`의 정리 |
| `AddDefaultRetargetSteps(…)` | 골반, 사슬, IK, 루트 모션 step을 끝에 더하고 채운다. 짝은 만들지 않는다 | `AddDefaultOps`(짝도 만든다) |

부르는 차례:

- 두 rig를 처음 고름: `MapRetargetChains` → `AddDefaultRetargetSteps`.
- rig를 바꾸거나 rig의 사슬을 더하고 지움: `MapRetargetChains` → `FillRetargetSteps`. 거꾸로 부르면 새 사슬에 아직 짝이 없어서, 짝이 있어야 하는 목록에 들어가지 않는다.
- 짝만 바꿈: `FillRetargetSteps`.
- rig에서 사슬의 이름을 바꿈: `RenameRetargetChain`.
- step을 지움: `RemoveRetargetStepOverrides` → 목록에서 빼기.

여러 step을 고치는 함수가 실패하면 앞의 step은 이미 바뀌었을 수 있다. 편집기는 트랜잭션으로 되돌린다. 목록 하나는 다 만든 뒤에 바꾼다. 에셋이나 step을 저장하느라 읽는 중이면 고치지 않고 `Busy`다.

옛 이름의 줄이 있는 목록에 새 이름의 줄도 있으면 새 이름의 줄을 지운다. 전에 rig에서 지운 사슬이 남긴 줄이다. 두면 앞의 줄이 이겨서 이름을 바꾼 사슬의 설정이 쓰이지 않는다. 프로필의 값은 짝과 모든 프로필을 함께 본다. 어디든 옛 이름이 있으면 모든 프로필에서 새 이름의 값을 지운다.

#### 사슬의 짝

`MapRetargetChains`는 먼저 `chainMap`을 대상 rig에 맞춘다: 대상 사슬마다 한 줄, 차례는 rig의 차례, rig에 없는 사슬과 겹친 줄은 지운다(앞의 것이 남는다), 원본 rig에 없는 원본 사슬은 비운다. 그다음 줄마다 짝을 찾는다. `rows`가 `Unmapped`면 짝이 없는 줄만, `All`이면 모든 줄이다.

| `match` | 짝 | 찾지 못한 줄 |
|---|---|---|
| `SameName` | 이름이 같은 원본 사슬(이름은 대소문자를 가리지 않는다) | 비운다 |
| `SimilarName` | `1 − 편집 거리 / 두 이름의 길이의 합`이 가장 높은 원본 사슬. 0.2 이하는 짝이 아니고, 같으면 앞의 것이다. 대소문자를 가리지 않는다 | 원래의 짝을 둔다(RTD19) |
| `None` | 비운다 | — |

`None`과 `Unmapped`를 함께 주면 줄만 맞춘다. 두 rig 가운데 하나라도 비었거나 읽지 못하면 오류이고 아무것도 바꾸지 않는다.

#### step의 목록

정의는 자기 목록과 사슬 이름을 `EditChains` 하나에 적는다(RTD18). 채우기와 이름 바꾸기가 같은 함수를 부른다. 게임이 더한 step도 이것만 만들면 편집기의 채우기와 이름 바꾸기에 함께 들어간다.

```cpp
Result<void> EditChains(RetargetChainEdit& edit) noexcept override {
    edit.Chain(settings.leadChain);                                  // 채울 때는 그대로 둔다
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);  // 항목에 chain이 있는 목록
}
```

채울 때 `Rows`는 필요한 사슬 가운데 없는 것을 기본값으로 끝에 더하고(rig의 차례), 필요 없는 사슬과 겹친 줄은 지운다. 있던 줄의 차례와 값은 지킨다. 필요한 사슬이 하나도 없으면 목록을 그대로 둔다. rig를 잠시 비웠다가 다시 정해도 설정이 남는다(UE와 같다). 사슬 하나의 짝만 비우고 채우면 `MappedWithGoal` 목록에서 그 줄이 값과 함께 지워진다(이것도 UE와 같다).

| 필요한 사슬 | step |
|---|---|
| `All` — 대상 rig의 모든 사슬 | 사슬, 늘이기, 무릎 방향 |
| `WithGoal` — 목표가 있는 것 | IK, 섞기, 옮기기, 곱하기, 바닥 |
| `MappedWithGoal` — 목표와 원본의 짝이 있는 것 | 사슬 목표, 보폭, 발 고정 |

- 목표가 있는 사슬은 사슬에 적은 목표가 IK step의 `rig`(비우면 대상 rig)에 있는 것이다(4.1절). UE는 이름을 적었는지만 본다.
- 원본 rig에 없는 사슬과 지은 짝은 짝으로 세지 않는다. 원본 rig가 비었거나 읽지 못하면 적힌 대로 믿는다.
- `WithGoal`에는 짝이 없는 사슬도 든다. 그 줄은 쓰이지 않고 연결할 때 `ChainWithoutGoal`로 알린다(UE와 같다).
- 바닥 step의 발가락은 자동으로 만들지 않는다. 목록에서 지운 사슬의 발가락은 남고 검사가 알린다.
- 무기 step은 더한 직후에(`FillRetargetStep`) 본을 하나도 적지 않았으면 UE 마네킹의 이름으로 채운다. 나중에 비운 본은 다시 채우지 않는다(`weapon_l`, `weapon_r`, `hand_attach_l`, `hand_attach_r`, `hand_l`, `hand_r`, `ik_hand_l`, `ik_hand_r`, `ik_hand_gun`).
- 꺼진 step도 채운다.
- 골반과 루트의 본은 채우지 않는다. 비우면 rig의 것을 쓴다(3.1절, 4.4절).

## 5.2 프로필(RTG4c1, RTG4c2, RTG4d)

같은 에셋을 상황에 따라 조금 다르게 쓴다. 예: 무기를 든 동안 손의 IK 끄기, 앉을 때만 바닥 맞추기. UE의 `FRetargetOverrideSet`이다. RTG4c1은 에셋의 모양과 적은 값, RTG4c2는 실행 중에 프로필을 바꾸는 일, RTG4d는 커브와 게임이 매 프레임 주는 값을 만든다.

### 에셋의 모양(RTG4c1)

`profiles[]`의 `RetargetProfile`:

| 칸 | 기본 | 뜻 |
|---|---|---|
| `name` | — | 게임이 부르는 이름 |
| `parent` | 없음 | 이 프로필보다 먼저 켤 프로필 |
| `isActiveByDefault` | 거짓 | 게임이 프로필을 고르지 않으면 켠다 |
| `changesSourcePose`, `sourcePose` | 거짓 | 참이면 원본의 리타깃 pose를 바꾼다. 비운 이름은 메시의 기준 pose다 |
| `changesTargetPose`, `targetPose` | 거짓 | 대상도 같다 |
| `overrides[]` | 없음 | 바꿀 칸 |

`overrides[]`의 `RetargetOverride`:

| 칸 | 뜻 | 예 |
|---|---|---|
| `step` | step이나 목표 step의 이름 | `Legs IK` |
| `chain` | 적으면 `field`는 그 사슬의 줄에 있는 칸이다(`settings.chains`) | `leg_l` |
| `field` | 칸의 경로. `chain`을 비우면 정의에서 시작한다 | `positionAlpha`, `settings.alpha`, `isEnabled` |
| `value` | 값. 명령줄과 같은 표기다(`asset-set`) | `0.5`, `off`, `CopyLocal` |
| `curve`, `gameValue` | 매 프레임 값을 주는 커브나 게임 값(RTG4d). 비우면 `value`를 쓴다 | `hand_ik`, `Aim` |

- UE는 사슬의 줄을 번호로 적어서(`Chains[0]`) 줄이 바뀌면 다른 사슬의 값이 바뀐다. 우리는 이름으로 적는다(RTD20).
- 켤 프로필을 적은 차례대로 덮는다. 프로필마다 `parent`를 거슬러 올라가 먼 것부터 켠다. 이미 켠 프로필은 다시 켜지 않는다. 같은 칸은 뒤의 것이 이긴다. 이름이 같은 step이 여럿이면 모두 바꾼다.
- 켤 프로필은 `BuildRetargetTemplate`의 `RetargetBuildOptions`에 이름으로 준다(`usesDefaultProfiles = false`, `profiles`). 주지 않으면 `isActiveByDefault`인 것을 목록의 차례대로 켠다. 빈 목록을 주면 아무것도 켜지 않는다. 없는 이름은 경고하고 건너뛴다. 같은 에셋을 프로필만 바꿔 다시 만들 때는 `warnsIssues = false`로 검사를 건너뛴다. 만들면서 드러나는 것(없는 프로필, 만들지 못한 step, rig의 잘못)은 그래도 알린다.
- 값은 정의의 사본에 써 넣고, 그 사본으로 실행용 step을 만든다(RTD21). 사본은 공개하지 않은 객체이고 만들자마자 버린다. 에셋은 바뀌지 않는다. 다른 모듈의 step도 따로 할 일이 없다. 다만 사본에는 저장되는 칸만 옮긴다. 저장하지 않는 칸이나 리플렉션에 없는 멤버를 `CreateStep`이나 `Validate`가 읽으면 안 된다.
- 꺼진 step도 `isEnabled`를 덮으면 켜진다. `lodLimit`도 바꿀 수 있다.
- 바꿀 수 있는 칸은 수, 참·거짓, 이름, 글자, 열거형이다. 벡터와 회전은 성분마다 적는다(`settings.localOffset.x`). UE는 벡터와 회전을 통째로 덮는다. 회전은 사원수라 `x`, `y`, `z`, `w` 네 줄을 모두 적는다. 길이는 step이 1로 맞춘다. 편집기(RTG8)는 칸 하나로 보여 주고 네 줄을 함께 쓴다.
- 바꿀 수 없는 칸: 프로필이 step과 줄을 찾는 열쇠(`name`, 줄의 `chain`), 에셋 참조와 하위 객체의 목록, 목록과 구조체 통째, 읽기 전용 칸, 화면에 보일 문구(`Text`). 저장하지 않는 칸과 `InstancedStruct`의 안은 없는 칸으로 본다.
- 구조체의 검증 hook이 거절한 값은 읽지 못하는 값과 같다. 그 값만 건너뛴다.
- 지운 객체를 가리키는 step은 사본을 만들 수 없다. 알리고 에셋의 값으로 만든다.
- 쓸 수 없는 것(없는 step, 없는 사슬의 줄, 없는 칸, 읽지 못하는 값)은 경고로 알리고 그것만 건너뛴다.

`ValidatePoseRetarget`이 프로필에서 더 찾는 것이다. 경로는 에셋에서 시작한다.

| 까닭 | 칸 |
|---|---|
| 이름이 없거나 앞과 겹친 프로필 | `profiles[1].name` |
| 없는 `parent`, 자신에게 돌아오는 `parent` | `profiles[1].parent` |
| 바꿀 pose가 없음. 그 프로필은 pose를 바꾸지 않는다 | `profiles[1].targetPose` |
| 없는 step, 없는 사슬의 줄 | `profiles[1].overrides[2].step`, `.chain` |
| 없는 칸이나 바꿀 수 없는 칸 | `profiles[1].overrides[2].field` |
| 읽지 못하는 값 | `profiles[1].overrides[2].value` |
| 프로필(과 그 `parent`)을 켰을 때 step에 새로 생기는 잘못(예: 무기 step의 손 본을 비움) | step의 자리와 설명 + 프로필의 번호 |
| 사본을 만들 수 없는 step | 위와 같다 |

프로필마다 그 값을 쓰기 전과 쓴 뒤의 step을 견주어 새로 생긴 것만 적는다. 이름이 같은 step이 여럿이어도 값 하나의 같은 잘못은 한 번만 적는다. 켜지 않은 프로필도 모두 보므로, 사본을 (프로필 × 값을 적은 step)만큼 만든다. `parent`가 만든 잘못은 `parent`에만 적는다. step을 켜거나 끄는 프로필이면 그 안의 목표 step도 다시 본다. 함께 켜는 다른 프로필과의 조합은 보지 않는다.

편집 함수도 프로필을 고친다. `UniqueRetargetStepName`은 프로필을 보지 않는다.

- `RenameRetargetChain`은 `chain`을 바꾼다. `value`에 글자로 적은 사슬과 본의 이름은 그대로다. 없는 사슬이면 검사가 알린다.
- `RenameRetargetStep(…, step, to)`은 step 정의의 이름과 `overrides[].step`을 함께 바꾼다. 다른 step이 쓰는 이름은 거절한다. 전에 지운 step이 남긴 새 이름의 값은 모든 프로필에서 지운다. 이름이 겹친 step의 이름을 바꾸면 프로필은 남은 step의 것이다.
- `RemoveRetargetStepOverrides(…, step)`은 step과 그 안의 목표 step에 적은 값을 지운다. 이름이 같은 다른 step이 남으면 그 값은 둔다.

### 실행 중에 바꾸기(RTG4c2)

켠 프로필의 조합마다 실행 사본과 연결을 하나씩 만들어 두고, 캐릭터는 가리키는 연결을 바꾼다. 처음 쓰는 조합만 만드는 값이 든다.

```cpp
RetargetVariants variants(assets, asset, allocator);        // 에셋마다. 에셋의 스레드에서 쓴다
RetargetBindingSet bindings(allocator);                     // 메시 짝마다

auto made = variants.Find(access, activeProfiles);          // 프로필이 바뀔 때만
auto binding = bindings.Find(made.Value(), {source, target});
runner.SwitchProfiles(binding.Value());                     // 캐릭터마다. 고정한 발이 그대로 있다
```

| 클래스 | 하는 일 |
|---|---|
| `RetargetVariants` | 조합마다의 `RetargetTemplate`. 프로필을 주지 않는 `Find(access)`는 `isActiveByDefault`인 것을 켠다 |
| `RetargetBindingSet` | 그 사본마다의 `RetargetBinding`. 한 메시 짝에만 쓴다. 다른 메시를 주면 `InvalidArgument`다 |
| `RetargetRunner::SwitchProfiles` | 연결을 바꾸고 step의 기억을 잇는다. `Bind`는 기억을 지운다 |

**조합의 수**

- 조합은 `parent`까지 모두 푼 프로필의 번호와 차례로 가른다. 이름을 다르게 적어도 켜지는 것이 같으면 같은 사본이다. 차례가 다르면 결과가 다를 수 있으므로 다른 조합이다.
- 두 클래스는 저마다 마지막으로 찾은 열여섯을 둔다(`MaxKept`). 넘으면 가장 오래 찾지 않은 것을 놓는다(RTD22). 쓰는 캐릭터가 있으면 그 사본은 캐릭터가 놓을 때까지 남는다. 놓은 조합을 다시 찾으면 다시 만든다.
- `RetargetVariants`는 처음 놓을 때 경고한다. 조합이 그만큼 많으면 바꿀 때마다 다시 만들어 끊길 수 있기 때문이다.
- 한 프레임에 만드는 값을 피하려면 쓸 조합을 미리 `Find`로 찾아 둔다.
- 에셋의 검사는 처음 한 번만 한다. 없는 프로필의 이름도 이름마다 한 번만 알린다. rig의 실행 사본은 조합이 함께 쓰므로 rig의 경고도 한 번이다. 만들지 못한 step의 경고는 조합마다 나온다. 프로필에 따라 다르기 때문이다.
- 편집기에서 에셋이나 rig를 고치면 두 클래스의 `Reset`을 부른다. 스스로 알아채지 않는다.

**이어지는 기억**

- 앞뒤 연결에서 에셋의 번호와 종류가 같은 step끼리 잇는다. 목표 step도 IK step 안에서 같다.
- 무엇을 잇는지는 step이 정한다(RTD23). 기억이 있는 step은 `MemoryKind`로 자기 종류를 알리고 `CarryMemory`에서 옮긴다. 다른 모듈의 step도 같다. 둘을 만들지 않은 step은 새로 시작한다.

| step | 잇는 단위 |
|---|---|
| `FilterBoneStep` | 본 |
| `SpeedPlantGoalStep` | 대상 사슬 |
| `FloorGoalStep` | 발가락의 줄(본도 같을 때). 한 본을 여러 줄에 적을 수 있다 |
| `IkRetargetStep` | 솔버 전체. 두 연결이 같은 `IkRigBinding`을 쓸 때만이다. 목표 step의 기억은 저마다 잇는다 |

- 그래서 프로필이 한 발의 고정만 꺼도 다른 발은 고정한 자리에 그대로 있다.
- 새 연결에 없는 step과 사슬의 기억은 버린다. 다시 켜면 새로 시작한다. 쉬는 동안의 움직임을 보지 못했기 때문이다(2.7절).
- `RetargetBindingSet`이 연결할 때 이미 있는 연결의 `IkRigBinding`을 함께 쓰게 한다. rig의 실행 사본이 같고 메시의 뼈대와 기준 pose가 같은 것만이다. 놓은 조합의 캐릭터만 갖고 있던 것은 찾지 못하므로, 그때는 솔버가 새로 시작한다.
- 두 연결의 메시가 다르면(본의 이름이나 부모) 잇지 않는다. `Bind`와 같다.
- 메모리가 모자라 바꾸지 못하면 앞의 연결과 기억이 남는다.
- 리타깃 pose나 비율이 다른 프로필로 바꾸면 pose가 한 프레임에 바뀐다. UE와 같다. 부드럽게 바꾸려면 그래프에서 섞는다.

### 매 프레임 바뀌는 값(RTG4d)

프로필의 칸을 커브나 게임 값에 잇는다. 예: 재장전 클립의 커브로 왼손의 IK를 서서히 끄기, 조준 정도에 따라 무기 쪽 손의 세기 바꾸기. UE `FRetargetOpPropertyOverride`의 `BoundCurveName`과 `BoundVariableName`이다.

```
PoseRetarget
  gameValues[]      이름, 종류(Number, Bool, Vector, Rotation)
  profiles[].overrides[]
    step, chain, field, value       앞과 같다
    curve           원본의 커브 이름(`RetargetInput::curves`)
    gameValue       gameValues[]에 적은 이름
```

```cpp
RetargetInput input;
input.curves = curves;
const RetargetGameValue values[] = {RetargetGameValue::Number(names.aim, aimAmount),
                                    RetargetGameValue::Vector(names.recoil, recoil)};
input.gameValues = values;
runner.Run(input, targetLocal);
```

**무엇을 쓰는가**

- 매 프레임 커브, 게임 값, `value`의 차례로 찾아 처음 있는 것을 쓴다. `value`도 비웠으면 앞의 프로필이나 에셋에 적힌 값이다(RTD25). UE는 커브가 없는 프레임에 마지막 값을 계속 쓰고, 한 번도 없었으면 0을 쓴다. 그러면 어느 클립을 먼저 틀었는지에 따라 결과가 달라진다.
- 없는 것: 목록에 없는 이름, 유한하지 않은 값, 길이가 0인 회전, 적은 종류와 다른 종류로 준 게임 값.
- 같은 이름이 둘이면 앞의 것이다. 앞의 것이 유한하지 않으면 없는 것이다(2.8절과 같다).
- 게임이 주지 않은 첫 게임 값의 이름은 결과의 `missingGameValue`에 적는다. 없는 커브는 적지 않는다. 커브가 없는 클립이 흔하고, 그때 쓸 값이 있기 때문이다.
- 커브는 수와 참·거짓 칸에 잇는다. 참·거짓은 0.5보다 크면 참이고, 정수는 반올림한다.
- 게임 값은 종류가 같은 칸에 잇는다. `Vector`와 `Rotation`은 벡터와 회전 칸 전체(`settings.localOffset`)에, `Number`는 수 칸이나 벡터의 성분(`settings.localOffset.z`)에 잇는다. 회전의 성분에는 잇지 않는다.
- 값은 연결할 때와 같은 범위로 맞춘다. 여러 값을 함께 쓴 설정이 쓸 수 없는 것이 되면(예: 최대보다 커진 최소) 그 step의 이어진 칸은 모두 그 프레임에 `value`를 쓴다.
- 매 프레임 처음 값에서 다시 시작한다. 범위를 맞추며 바뀐 다른 칸도 되돌린다. 그래서 결과는 앞 프레임에 준 값에 달려 있지 않다.
- 칸에 들어가지 않는 값(예: `float`보다 큰 수)은 성분마다 없는 것으로 본다. 벡터의 다른 성분은 그대로 쓴다.
- 뒤에 켠 프로필이 이긴다. 뒤의 것이 같은 칸에 값만 적었으면 앞의 이음은 사라진다. 벡터를 통째로 이은 뒤에 한 성분만 다시 적으면 그 성분만 바뀐다. 회전은 한 값이라, 한 성분만 다시 적어도 회전 전체의 이음이 사라진다.
- 줄 하나에 잘못이 있으면 그 줄 전체를 쓰지 않는다. `value`만 쓰는 일은 없다.
- 벡터와 회전을 통째로 이은 줄은 `value`를 비운다. 글자로는 성분마다 적기 때문이다. 주지 않은 프레임에 쓸 값은 성분마다 다른 줄에 먼저 적는다.

**이을 수 있는 칸**

모든 step과 목표 step의 `isEnabled`와, 정의가 `DrivenFields()`에 적은 칸이다. 끄면 LOD로 쉬는 것과 같다: 기억을 지우고, 다시 켜면 새로 시작한다. 연결할 때 이미 쓰인 칸은 매 프레임 바꿀 수 없다.

골반 step을 이은 값으로 꺼도 전체 비율(3.1절)은 남는다. 비율은 연결할 때 정하고, 루트 모션과 `GloballyScaled` 사슬이 함께 쓰기 때문이다. 프로필에 거짓으로 적으면 그 step이 아예 없으므로 비율은 1이다. 골반 step이 둘이면 어느 것이 도는지와 상관없이 뒤의 것의 비율이다.

| step | 이을 수 있는 칸 | 이을 수 없는 수와 참·거짓 |
|---|---|---|
| 골반 | 아래를 뺀 모든 수, 벡터, 회전, `usesGroundFalloff` | `scaleHorizontal`, `scaleVertical` — 전체 비율은 연결할 때 정한다(3.1절) |
| 사슬 | 줄의 `isEnabled`, `rotationAlpha`, `translationAlpha` | — |
| IK | 줄의 모든 수와 참·거짓 | — |
| 늘이기, 무릎 방향 | 줄과 step의 모든 수와 참·거짓 | — |
| 핀 | 네 offset, `scaleOffset`, `movesChildren` | `copiesTranslation`, `copiesRotation`, `copiesScale` — 연결할 때 떨어진 자리를 잰다 |
| 본 필터, pose 더하기 | 모든 수 | — |
| 루트 모션 | `turnsWithPelvis`, `keepsPelvisOffset`, 두 offset | `movesOtherChildren` — 제자리에 둘 본을 연결할 때 찾는다 |
| 사슬 목표, 섞기, 옮기기, 곱하기, 보폭 | 줄과 step의 모든 수, 벡터, 회전, 참·거짓 | — |
| 무기 | 네 세기와 `weaponScale` | `scalesWeapon`, `snapsIkHandGun`, `reportsMissingBones` — 본을 연결할 때 찾는다 |
| 발 고정 | step의 모든 수, 줄의 `alpha` | — |
| 바닥 | step의 모든 수, 줄에서 `foot`을 뺀 모든 수와 참·거짓 | `foot.*`, `toes[]`의 모든 수 — 발의 모양은 연결할 때 잰다 |

- 이름, 열거형, 글자, `lodLimit`에는 이을 수 없다.
- 다른 모듈의 step은 정의가 `DrivenFields()`에 칸을 적고, 실행용 step이 `CreateDrivenSettings`를 만든다. 둘을 만들지 않으면 `isEnabled`만 이을 수 있다.

**어디에 두는가**(RTD24)

- 연결한 step은 캐릭터가 함께 쓰므로 고치지 않는다. 이어진 칸이 있는 step만 캐릭터의 `RetargetStepWork`에 설정의 사본(`RetargetDrivenSettings`)을 둔다. 실행기가 step을 돌리기 전에 값을 쓰고 범위를 맞춘다. `Run`은 사본이 있으면 그것을, 없으면 함께 쓰는 설정을 읽는다. 이은 칸이 없으면 드는 것이 없다.
- 이어진 칸이 있는 step은 지금 값으로 할 일이 없어도 연결할 때 쉬지 않고 사슬도 빼지 않는다. 언제 켜질지 모르기 때문이다. 연결 문맥의 `IsDriven()`이 알린다. 할 일이 없는지는 `Run`이 본다. 늘이기의 `matchSourceLength`를 이은 줄은 짝지은 원본 사슬이 없어도 남기고 알린다. 원본에 맞추지 않는 프레임에는 `lengthScale`로 늘이고, 맞추는 프레임에는 줄 전체가 쉰다.
- 꺼 둔 step도 `isEnabled`가 이어져 있으면 만든다.
- 프로필을 바꾸면 새 연결의 사본을 새로 만든다. 사본은 이어지는 기억이 아니다. 발 고정과 필터의 기억은 앞과 같이 잇는다.
- 발 고정, 본 필터, 바닥 step의 발가락은 세기가 0인 동안에도 기억을 바꾼다. 세기가 올라갈 때 튀지 않는다. 세기를 0으로 적은 프로필로 바꾸면 step이 쉬므로 기억을 버린다.

**검사가 더 찾는 것**

| 까닭 | 칸 |
|---|---|
| 이름이 없거나 앞과 겹친 게임 값 | `gameValues[1].name` |
| `gameValues[]`에 없는 게임 값 | `profiles[1].overrides[2].gameValue` |
| 매 프레임 바꿀 수 없는 칸 | `profiles[1].overrides[2].field` |
| 칸이 받지 않는 종류의 커브나 게임 값 | `profiles[1].overrides[2].curve`, `.gameValue` |

`isEnabled`를 이은 step은 꺼져 있어도 칸을 검사한다. 커브의 이름이 맞는지는 볼 수 없다. 클립마다 다르기 때문이다.

## 5.3 그래프 노드(RTG5)

모듈은 `PoseRetargetAnimation`이다. `PoseRetarget`과 `AnimationGraph`, `WorldIntegration`을 잇는다. `IkRigAnimation`과 같은 모양이다.

### 노드(RTG5a)

| 속성 | 기본 | 뜻 |
|---|---|---|
| `retarget` | — | 에셋. 고르지 않으면 컴파일 오류다 |
| `sourceMode` | `ParentMesh` | `ParentMesh`는 붙은 부모 메시, `GivenMesh`는 컴포넌트가 정한 메시(RTG5b), `InputPose`는 입력 핀의 pose |
| `gameValues[]` | 없음 | 핀으로 줄 게임 값의 이름과 종류. 종류가 에셋과 다르거나 에셋에 없으면 연결할 때 경고하고 그 핀을 쓰지 않는다 |
| `groundedPin` | 거짓 | 참이면 `Grounded` 핀이 생긴다. 거짓이면 언제나 땅에 있는 것이다 |
| `maxLod`, `ikMaxLod` | −1, −1 | 앞의 것보다 먼 LOD에서는 옮기지 않는다. 뒤의 것은 IK만 끈다(`RetargetInput::isIkEnabled` — 4.1절) |

- 게임 값의 핀은 `Value.이름`이고 종류마다 `Float`, `Bool`, `Vec3`이다. 회전은 `Vec3`이고 각도(도)다(X가 roll, Y가 pitch, Z가 yaw — IK Rig 노드와 같다). 에셋에는 있으나 `gameValues[]`에 적지 않은 값은 주지 않은 값이다(5.2절).
- `InputPose`는 원본과 대상이 같은 메시다. 자기 애니메이션의 보폭이나 골반을 고칠 때 쓴다. 이때만 입력 핀이 있고, 원본의 커브는 입력 pose의 커브다.
- 노드는 에셋에서 `isActiveByDefault`인 프로필을 켠다. 실행 자료는 에셋마다 하나이므로 노드마다 다른 프로필을 고르는 칸은 두지 않는다. 다른 프로필을 켜려면 컴포넌트를 쓴다(RTG5b).

**원본의 pose.**

- `SkeletalMeshComponent::PoseView()`가 메시의 사본, component 공간의 pose, 값이 있는 본, 커브를 한 번에 준다. 화면에 보이는 pose다. 다른 메시를 따라가는 메시(leader pose)이면 받아 온 pose와 leader의 커브다.
- 부모 메시는 스킨 메시 컴포넌트가 스스로 준다. `UsesInputs()`인 그래프를 평가하기 직전에 부착 부모를 거슬러 올라가 처음 만나는 `SkeletalMeshComponent`의 `PoseView`를 `ParentMeshPoseInput`(`WorldIntegration`)으로 넣는다. 컴포넌트를 더할 필요가 없다. 매번 찾으므로 붙이는 메시를 바꾸면 바로 듣는다. UE는 한 번 찾은 뒤 바뀐 부모를 모른다.
- 원본의 pose는 이번 프레임의 것이다. 대상 메시의 Tick에 원본 메시의 Tick을 선행으로 건다(`TickEdgeSource::Framework`). 부착 관계의 선행만으로는 모자란다. 사이에 낀 컴포넌트가 Tick하지 않으면 끊기기 때문이다. 컴포넌트의 값을 쓰는 그래프를 처음 평가할 때 걸므로 첫 프레임에는 앞 프레임의 것일 수 있다. 순환이 되면 World가 경고하고 걸지 않으며, 그때는 앞 프레임의 pose를 쓴다. UE는 순서를 사용자에게 맡겨서 한 프레임 늦는 일이 흔하다.
- 평가는 게임 스레드의 Tick 안에서 끝난다. 그래서 pose를 복사하지 않고 원본의 버퍼를 바로 읽는다. 러너가 읽으면서 배정밀도로 옮겨 담는 것이 유일한 복사다.
- 순환 때문에 걸지 못한 선행은 World가 기억했다가 막던 것이 없어지면 건다([EngineRuntime 15.3절](../EngineRuntime/15-TickDependencies.ko.md) ERD254). 떼거나 값을 읽는 그래프를 멈추면 푼다. 본 자리의 질의는 순서를 바꾸지 않는다.
- 다른 메시를 따라가는 원본은 leader가 이번 LOD에서 계산한 본만 값이 있다고 답한다.
- 질의도 원본이 마지막으로 계산한 pose를 읽는다. 원본이 보이지 않아 pose를 계산하지 않으면 화면의 대상도 질의의 답도 멈춘다. 보이지 않는 몸에 보이는 메시를 붙일 때는 몸의 `visibilityBasedPoseTick`을 기본값 `AlwaysTickPoseAndRefreshBones`로 둔다. UE도 같다.
- 물리와 섞인 pose를 받으려면 대상 메시의 Tick을 `PostPhysics`로 늦춘다. 보통은 원본의 애니메이션 pose다.

**연결.** 원본의 뼈대는 평가할 때 처음 안다. 대상 메시와 그래프의 공유 자료(`Shared`)가 원본 메시의 사본마다 `RetargetBinding` 하나를 만들어 두고 캐릭터들이 나눠 쓴다. 갖고 있는 수는 `RetargetBindingSet`과 같다. 새 원본을 처음 만난 프레임에만 만들고 할당한다. 원본 메시의 사본을 함께 쥐므로 주소가 다시 쓰여도 헷갈리지 않는다. 만들다가 실패하면 그 원본은 다시 시도하지 않고 한 번 알린다.

**시간과 움직임.**

- `deltaSeconds`는 갱신할 때마다 더해 두었다가 평가할 때 준다. 여러 번 갱신하고 한 번 평가해도 맞다.
- `componentMotion`은 노드가 앞 평가의 `componentToWorld`에서 구한다. `Grounded`가 거짓이거나, 처음이거나, 오래 쉬었다 다시 도는 노드이거나, 순간 이동 거리(`teleportDistance`)보다 멀리 갔으면 움직이지 않은 것이다. 뒤의 셋은 러너의 기억도 지운다.
- 질의 평가(`isQuery`)는 시간을 0으로 두어 기억을 바꾸지 않는다. 시간이 0이면 쉬는 step도 기억을 지우지 않는다(2.8절). 사슬과 IK가 다른 본을 읽으므로 본 몇 개만 물어도 모든 본을 계산한다([AnimationGraph 22.2절](../AnimationGraph/22-ExtensionDetail.ko.md)의 `needsEveryBone`).

**커브.** 목록의 앞은 대상 그래프의 커브, 뒤는 원본의 커브다(2.8절). 대상 그래프의 커브는 `InputPose`에서는 입력 pose의 것이고, 다른 방식에서는 없다. 대상의 커브로 내보내는 것은 `RetargetCurveOutput`(4.4절)이 정하고, 그 함수에는 원본의 커브만 준다. `InputPose`에서는 입력의 커브를 그대로 두고 그 위에 쓴다. 커브가 발 고정을 켜고 끄므로 질의에서도 커브를 구한다(서술의 `readsCurves`). 대상 메시의 `allowAnimCurveEvaluation`을 끄면 화면과 질의 모두 대상 그래프의 커브(`InputPose`의 입력)가 없는 것이다. 원본의 커브는 원본 메시의 설정을 따른다.

**쓸 수 없을 때.** 원본 메시가 없거나, 아직 읽는 중이거나, 연결하지 못했거나, `maxLod`보다 멀면 대상의 기준 pose를 낸다. `InputPose`에서는 입력 pose를 그대로 낸다. 원본 메시가 없는 것은 노드마다 한 번, 연결하지 못한 것은 원본과 에셋의 짝마다 한 번 경고한다. 그래프를 시작하며 평가할 때는 아직 붙이기 전일 수 있으므로 시간이 흐른 뒤에 알린다. 쉬는 동안의 시간은 버린다. 메시를 읽는 중인 것은 잘못이 아니므로 알리지 않는다. UE는 `InputPose`에서도 기준 pose를 내서, 먼 LOD의 캐릭터가 팔을 벌리고 선다.

### 컴포넌트(RTG5b)

`PoseRetargetComponent`는 원본을 정하거나, 실행 중에 에셋과 프로필을 바꾸거나, 그래프를 거치지 않고 게임 값을 줄 때 더한다. 부모 메시에서 옮기기만 하는 캐릭터에는 필요 없다. UE에서는 노드의 핀 `SourceMeshComponent`, `IKRetargeterAsset`, `CustomRetargetProfile`에 해당한다.

```cpp
retarget.SetSourceMesh(bodyMesh);                       // 다른 Actor의 메시여도 된다
retarget.SetRetarget(assets.heroToGoblin);              // 노드의 에셋 대신 쓴다. 비우면 노드의 것
(void)retarget.SetProfiles(crouchedProfiles);           // SetRetarget으로 준 에셋에만 쓴다
(void)retarget.SetGameValue(RetargetGameValue::Number(names.aim, 0.5));
retarget.SetGround(elevator);                           // 타고 있는 발판. 비우면 땅
```

- 목표 메시는 `IkRigComponent`와 같은 규칙이다(`targetMesh`, 하나만 듣는다).
- 원본 메시는 약한 참조다. 없어지면 원본이 없는 것이다. 원본인 메시에는 아무것도 주지 않는다. 같은 Actor의 두 메시 가운데 하나를 원본으로 정하면 나머지 하나만 옮겨 받는다.
- 컴포넌트가 준 원본은 노드가 `GivenMesh`일 때만 쓴다. `ParentMesh`인 노드가 말없이 다른 메시를 따라가지 않게 한다. 에셋, 프로필, 게임 값, 발판은 어느 방식에서나 쓴다.
- 에셋(`retarget`)은 soft 참조이고 `ComponentAssetLoader`가 읽는다. 이미 올라와 있으면 그 자리에서 쓴다. 새 에셋을 읽는 동안에는 쓰던 것을 그대로 쓰고, 읽지 못하면 경고하고 노드의 것을 쓴다. 비우면 바로 노드의 것으로 돌아간다. 편집기에서 다시 저장하면 새 판으로 바꾼다.
- 프로필마다의 실행 사본은 같은 에셋을 준 컴포넌트들이 나눠 쓴다(`RetargetVariants`를 `ComponentAssetShared`로 둔다). 같은 겉모습 수백이 한 벌을 만든다. 사본은 프로필의 조합이 바뀔 때만 찾는다.
- `SetProfiles`는 적은 프로필만 켠다. `ResetProfiles`는 `isActiveByDefault`인 것으로 되돌린다. 에셋을 주지 않았으면 `NotReady`다. 에셋을 읽는 중이면 적어 두었다가 읽은 뒤에 켠다. 에셋을 바꾸면 적어 둔 것을 버린다. 저장하지 않는다. 늘 켜 둘 프로필은 에셋에 적는다.
- 노드는 같은 에셋의 다른 사본으로 바뀌면 `RetargetRunner::SwitchProfiles`로 기억을 잇는다. 노드의 에셋과 컴포넌트의 에셋이 같을 때도 고정한 발과 필터를 잇는다. 이때 IK 솔버의 기억은 새로 시작한다. 두 실행 사본의 rig가 다르기 때문이다. 다른 에셋이면 모두 처음부터 시작한다.
- 같은 이름의 게임 값은 컴포넌트가 준 것이 핀을 이긴다. IK 목표와 같다. 값은 지울 때까지 남고 저장하지 않는다.
- 발판(`SceneComponent`)을 주면 고정한 발이 발판과 함께 간다. 컴포넌트는 발판의 지금 자리만 주고, 움직인 만큼은 노드가 앞 평가의 자리에서 잰다. 그래서 여러 번 갱신하고 한 번 평가하거나, 메시마다 평가하는 때가 달라도 맞다. 발판을 바꾼 프레임에는 발판이 움직이지 않은 것이다. 순간 이동은 발판을 따라간 것을 빼고 잰다. 발판의 크기는 보지 않는다.
- 원본 메시와 발판의 Tick은 대상 메시의 선행으로 건다. 컴포넌트가 `IAnimationInputSource::ProvideTickPrerequisites`로 알리고 메시가 건다([AnimationGraph 22.2절](../AnimationGraph/22-ExtensionDetail.ko.md)). 원본을 정해 두었으면 노드가 `GivenMesh`가 아니어도 건다. 다른 컴포넌트가 먼저 주어서 쓰이지 않는 컴포넌트의 것은 걸지 않는다.
- 컴포넌트를 꺼도 값은 계속 준다. 메시 하나는 이 컴포넌트 하나만 듣는다. 둘 다 `IkRigComponent`와 같다.
- Sparks에는 `SetSourceMesh`, `SetTargetMesh`, `SetRetarget`, `SetProfiles`, `ResetProfiles`, `SetGameNumber`, `SetGameBool`, `SetGameVector`, `SetGameRotation`, `ClearGameValue`, `ClearGameValues`, `SetGround`, `SetDrawsRetarget`을 내놓는다. `Name`은 문자열로 받는다.

### 디버그 표시(RTG5c)

콘솔 변수 `animation.pose_retarget.draw`를 켜면 World의 모든 캐릭터를, 컴포넌트의 `drawsRetarget`을 켜면 그 컴포넌트가 값을 주는 메시만 그린다. 앞의 것은 컴포넌트가 없는 캐릭터도 보인다. 콘솔 변수 `animation.pose_retarget.enabled`를 끄면 기준 pose(또는 입력 pose)를 낸다.

| 보이는 것 | 모양 |
|---|---|
| 원본의 뼈대 | 회색 선. 대상의 자리에 겹친다. 크기는 원본의 것이다(`sourceScale`은 듣는다) |
| 대상의 뼈대 | 노란 선. 이번 LOD가 계산한 본만 |
| 짝지은 사슬 | 사슬의 가운데 본에 대상 사슬의 이름 |
| IK 목표 | 상자와 축, 목표의 이름. 켜진 목표는 하늘색, 꺼진 목표는 회색, 고정한 발은 빨강 |
| 글자(머리 위) | 에셋, 켠 프로필, 찾지 못한 커브와 게임 값, 계산이 유한하지 않은 step, 쉬는 step과 까닭, 옮기지 않으면 그 까닭 |

- **pose와 목표는 그리려고 따로 적지 않는다.** 그릴 때 러너의 마지막 상태를 읽는다(RTD48). 노드와 러너가 평가마다 적는 것은 쉬는 까닭과 마지막 결과뿐이다. 그래서 꺼 둔 동안 드는 비용이 거의 없고, World가 멈춰도 보이고, 켜는 순간의 pose부터 보인다. 본 자리의 질의도 같은 러너를 쓰므로, 질의가 마지막에 돌았으면 그 pose와 목표가 보일 수 있다.
- `RetargetRunner`가 `SourcePose()`, `TargetPose()`, `Describe(RetargetRunInfo&)`를 준다. `RetargetRunInfo`에는 마지막 `Run`의 결과, 이번에 쉰 step과 까닭(LOD, 이은 값이 끔, IK를 끔), IK 목표가 있다. 연결한 뒤 아직 돌지 않았으면 비어 있다.
- step은 `RetargetStep::Describe`, 목표 step은 `RetargetGoalStep::Describe`로 자기 것을 더한다. 기본은 아무것도 더하지 않는다. IK step이 목표와 쉬는 목표 step을, 발 고정 step이 고정한 목표를 적는다. IK를 푼 프레임의 목표만 준다.
- 메시 짝 때문에 늘 쉬는 step은 `RetargetBinding::Issues()`에서 읽는다. 에셋에서 꺼 둔 step은 적지 않는다.
- 켠 프로필의 이름은 실행 사본(`RetargetTemplate::profiles`)에 있다. 켠 차례다.
- 노드의 상태는 [AnimationGraph 22.6절](../AnimationGraph/22-ExtensionDetail.ko.md)의 길로 읽는다. 불린 그래프와 레이어, 후처리 그래프의 노드도 보인다. 마지막 갱신에 돌지 않은 노드는 보이지 않는다.
- 그리는 것은 World Subsystem `PoseRetargetDebugSubsystem`이다. 디버그 그리기가 있는 빌드에서만 생긴다. 컴포넌트는 등록할 때 자기를 알리고, 켰는지는 그릴 때 본다.
- 메시에 가려지지 않게 그린다(`DebugDepthGroup::Foreground`).

UE는 리타깃 편집기에서만 그린다(`FIKRetargetProcessor::DebugDrawAllOps`). 게임에서는 볼 수 없다.

## 5.4 클립 만들기(RTG6)

[6장](06-ClipTools.ko.md)에 적는다.

## 5.5 편집기(RTG8)

UE `IK Retargeter Editor`의 구성을 따른다: 두 메시를 나란히 두는 뷰포트, step 목록, 사슬 짝 표, 클립 목록, 세부.

- 리타깃 pose 편집: 본을 골라 돌리고 여러 pose를 만들고 이름을 바꾼다. 자동 맞추기 방식은 넷이다: 사슬의 방향끼리, 메시의 모양끼리, 본의 local 축, component 축. 바닥에 맞추기도 있다.
- rig 자동 만들기: 사람 뼈대의 본 이름으로 사슬과 골반을 만들고 전신 솔버를 넣는다(UE `IKRigAutoCharacterizer`, `IKRigAutoFBIK`).
- 고른 step만 켜 보기, step마다 걸린 시간.
- 프로필: 칸을 고르고 값, 커브, 게임 값을 적는다. 게임 값의 이름을 바꾸면 모든 프로필에서 함께 바꾼다. 미리 보기에서 게임 값을 손으로 준다.

## 5.6 시험

- step마다 UE의 식을 옮긴 시험용 함수와 무작위 뼈대와 pose에서 같다. 1.5절에 적은 곳은 따로 기대값을 쓴다.
- 성질: 같은 뼈대끼리는 결과가 원본과 같다(모든 회전 방식). 원본이 리타깃 pose면 대상도 리타깃 pose다(모든 step의 기본값). 원본의 자리를 쓰는 `Absolute`와 `GloballyScaled`, 원본의 선에 맞추는 두 방식, 골반이 원점에서 어긋난 정도가 다른 짝(3.1절)은 빠진다. 크기가 두 배인 같은 모양의 대상은 자리가 두 배다. 메시를 통째로 돌리면 결과도 함께 돈다. 사슬의 위치 방식이 `None`이면 뼈의 길이가 지켜진다. 유한하지 않은 값이 나오지 않는다. 매 프레임 할당하지 않는다.
- 사슬: 본 하나, 본 수가 다른 짝, 길이 0, 사이에 사슬 아닌 본, 겹친 사슬, 짝이 없는 사슬, 메시에 없는 본.
- 부모와 어긋난 사슬: 부모의 세기를 0, 0.5로 두고 방식마다 확인한다. 1.5절의 흠은 대부분 여기에서 드러난다.
- 에셋: 모든 step을 넣은 에셋으로 만든 것과, 같은 설정으로 손으로 만든 것의 결과가 여러 프레임 동안 bit까지 같다. 정의마다 틀린 값과 이름을 하나씩 넣어 까닭과 자리를 확인한다. 다른 모듈(`PoseRetargetTestFixtures`)의 step과 목표 step도 같은 길로 만든다.
- 기준 pose에 크기가 있는 뼈대, 원본에 움직이는 크기가 있는 pose.
- 연결 하나를 두 캐릭터가 두 스레드에서 함께 쓴다.
- 이은 값: 정의가 적은 모든 칸에서, 커브로 준 값과 `value`에 글자로 적은 값의 결과가 bit까지 같다. 세기가 0인 채로 연결한 뒤에 올려도 같다. 리플렉션으로 모든 수와 참·거짓 칸을 돌며, 이을 수 있는지가 표와 같은지 본다. 값을 프레임마다 바꾸거나 주지 않아도, 같은 값을 적은 프로필을 오가는 것과 같다. `isEnabled`를 이어 끈 것과 LOD로 쉰 것이 같다(모든 step).
- 그래프 노드: 부모 메시와 준 메시의 결과가 `RetargetRunner`를 바로 부른 것과 bit까지 같다. 원본 메시를 나중에 만들어도, 사이에 Tick하지 않는 컴포넌트가 끼어도 이번 프레임의 pose를 받는다. 부모를 바꾸기, 원본의 메시를 바꾸기, 원본을 없애기, 읽는 중, LOD, 두 캐릭터가 연결 하나를 나눠 쓰기, 갱신 여러 번에 평가 한 번, 질의가 기억을 바꾸지 않음, 순간 이동, 후처리 그래프, 매 프레임 할당하지 않음.
- 컴포넌트: 다른 Actor의 메시도 같은 프레임에 따른다. 원본을 바꾸거나 비우거나 없애기, 대상을 고르기, 둘이 주기, 서로를 따르기(World가 순환을 한 번 알린다), 그래프를 멈추면 기다리지 않음, 사이에 낀 컴포넌트를 떼기, 기다릴 것이 여덟보다 많을 때, 발판과 함께 가기와 발판 바꾸기, 게임 값의 우선순위. 에셋은 쿠킹한 패키지를 손으로 돌리는 로더로 읽는다: 읽는 중, 이미 있는 것, 나눠 쓰기, 읽기 전후의 프로필, 읽기 실패, 새 판, World에서 빠지기. Sparks 함수는 스크립트로 부른다.
- 디버그 표시: 끄면 선과 글자가 없다. 콘솔 변수로는 컴포넌트가 없는 메시도, 컴포넌트로는 그 메시만 보인다. 두 뼈대의 선이 러너의 pose와 같은 자리에 있다. 메시를 돌리고 옮기면 함께 간다. 목표의 자리와 색(꺼짐, 고정), 쉬는 step의 까닭마다, 찾지 못한 커브와 게임 값, 프로필, 원본이 없을 때의 까닭, World가 멈춘 동안, 후처리 그래프, 메시와 컴포넌트를 없앤 뒤.
- 시간이 가지 않은 평가(본 하나를 물을 때)는 step의 기억을 지우지 않고, step은 화면과 같은 커브를 본다.
- 프로필 바꾸기: 값이 같은 두 조합 사이를 프레임마다 오가도, 바꾸지 않은 것과 결과가 bit까지 같다(모든 step). 한 발의 고정만 끄면 다른 발의 결과가 그대로다.

## 5.7 측정(RTG7)

[IkRig 5.6절](../IkRig/05-AssetGame.ko.md)의 `PoseBench`가 같은 뼈대와 같은 방법으로 잰다(RTD49). 대상은 원본과 본의 짜임이 같고 팔다리의 길이가 다르다.

- **사슬 열둘.** 척추, 목과 머리, 팔 둘, 다리 둘, 엄지와 검지와 중지 여섯이다.
- **옮길 것.** step이 없는 리타깃(pose를 읽고 쓰는 시간), 골반과 사슬, 골반과 사슬과 두 다리의 IK(목표 둘, 팔다리 솔버 둘)를 따로 잰다. 앞의 것을 빼면 step의 값이다.
- **원본 pose 복사.** 노드가 원본 메시의 pose를 자기 배열에 담는 값이다. 본 70개의 변환을 복사해 잰다.
- **연결.** 연결 한 번의 시간과, 연결과 러너가 쓰는 메모리다. 연결은 메시 짝마다 하나이고 러너는 캐릭터마다 하나다.

첫 측정(2026-12-28)이다. 재는 조건은 IK와 같다. 시간은 한 명에 드는 가장 작은 값(마이크로초)이다.

| 옮길 것 | 1명 | 100명 | 연결 한 번 | 연결의 메모리 | 러너의 메모리 |
|---|---|---|---|---|---|
| step 없음 | 2.2 | 2.2 | 24 | 31KB | 17KB |
| 골반과 사슬 열둘 | 9.5 | 8.9 | 49 | 47KB | 18KB |
| 두 다리의 IK도 | 9.3 | 9.9 | 35 | 58KB | 21KB |

- 골반과 사슬 열둘이 약 7이고 두 다리의 IK는 1 아래다. 원본 pose의 복사는 0.1이라 줄일 것이 없다.
- 100명을 모두 옮겨도 한 스레드에서 1ms다. 연결은 메시 짝마다 한 번이므로 읽는 프레임에 묻힌다.
- 연결 시간의 줄 사이 차이는 다른 빌드 때문에 생긴 흔들림이다. 자릿수만 본다.
- **UE와 견주기(2026-12-28).** golden의 리타기터([교환 12.3절](../UnrealExchange/12-Tests.ko.md))로 UE 5.8이 골반과 사슬을 옮기는 데 5.4–5.8이 든다. 그 뼈대는 본이 25개이고 사슬이 적다. Rocks의 9.5는 본 70개와 사슬 열둘의 값이므로 본 하나에 드는 시간은 Rocks가 적다. UE는 IK op을 켜면 솔버가 하나도 돌지 않아도 약 4.5가 더 든다. Rocks는 두 다리의 IK까지 풀고도 1 아래다.
