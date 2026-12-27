# 4. 나머지 step

4.1절과 4.2절의 앞 다섯은 UE의 코드를 읽고 자세히 썼다(RTG2a). 나머지는 UE의 설정과 기본값만 옮겨 적었다. 그 단계를 시작할 때 코드를 읽어 계산을 자세히 쓰고 고칠 것을 1.5절에 더한다.

## 4.1 IK step — `IkRetargetStep`(RTG2a)

대상의 `IkRig`를 돌려 손과 발을 원본의 자리에 맞는 곳으로 끈다. 사슬 step 뒤에 둔다. 사슬 step만으로는 다리의 비율이 다른 캐릭터의 발이 바닥에서 미끄러지거나 뜬다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `rig` | 대상 rig | 솔버와 목표를 가져올 `IkRig`. 사슬은 언제나 대상 rig의 것이고, 사슬에 적은 목표의 이름을 이 rig에서 찾는다. 그래서 솔버만 다른 rig로 바꿔도 사슬의 짝은 그대로다 |
| `chains[]` | — | 사슬마다의 설정. 적지 않은 사슬은 아래의 기본값이다 |
| `chains[].isEnabled` | 참 | 거짓이면 그 목표가 없는 것처럼 푼다 |
| `chains[].positionAlpha`, `rotationAlpha` | 1, 1 | 대상 본의 자리에서 기본 목표로 가는 비율 |
| `chains[].overridesGoalAlpha` | 거짓 | 참이면 풀 때 목표가 당기는 세기를 아래 둘로 정한다 |
| `chains[].goalPositionAlpha`, `goalRotationAlpha` | 1, 1 | 목표 step이 모두 고친 뒤의 목표로 가는 비율 |
| `goalSteps[]` | 없음 | 4.2절. 적은 차례대로 돈다. 저마다 `lodLimit`이 있다 |

목표를 만드는 사슬은 짝이 있고, 목표의 이름을 적었고, 그 목표가 `rig`에 있으며, 목표의 본이 메시에 있는 것이다. 목표의 이름을 적었는데 `rig`나 메시에 없으면 알린다. 목표의 본이 사슬의 끝 본이 아니면 돌기는 하지만 알린다.

한 프레임:

1. `rig`의 모든 목표를 지금 대상의 본에 놓는다(위치, 회전). 세기는 1이다. 어느 사슬에도 없는 목표는 끝까지 여기에 남아, 전신 솔버가 그 본을 붙들어 둔다.
2. 사슬마다 기본 목표를 구해 `positionAlpha`, `rotationAlpha`로 섞는다.
3. 목표 step을 적은 차례대로 돌린다. 앞의 것이 고친 목표를 뒤의 것이 받는다.
4. `overridesGoalAlpha`인 사슬의 세기를 바꾼다.
5. rig를 푼다. 솔버의 기억은 `deltaSeconds`가 0이면 바꾸지 않는다.
6. 목표 step의 뒤처리(`Finish`)를 부른다. 지금은 발끝을 바닥에 맞추는 일뿐이다(RTG2b).

기본 목표(UE `FRunIKRigChain::Run`)는 원본의 사슬이 얼마나 펴졌는지를 대상의 사슬 길이로 옮긴 것이다. `시작`과 `끝`은 사슬의 첫 본과 끝 본이다.

- `v = (S끝 − S시작) / |S0끝 − S0시작|`
- `뿌리 = T시작 − 골반이 고친 거리 · (1 − ikFollow)`(3.1절, 축마다)
- `자리 = 뿌리 + v · |T0끝 − T0시작|`
- `회전 = S끝회전 · S0끝회전⁻¹ · T0끝회전`

골반을 설정으로 20cm 내려도 `affectIkVertical`이 0이면 발은 바닥에 남고 무릎이 굽는다.

길이는 두 끝의 직선 거리다. 원본의 본이 하나이거나 어느 쪽이든 길이가 1e-4cm 이하면 기본 목표를 만들 수 없다. 그 사슬을 알리고 목표는 본의 자리에 둔다. 원본의 끝 본만 보는 목표 step(섞기, 옮기기)은 이런 사슬에도 듣는다.

IK step이 둘이면 목표도 솔버의 기억도 따로다.

### 풀이

- `rig`는 메시의 기준 pose에 연결한다(UE와 같다). 솔버가 연결할 때 보는 뼈대의 모양(늘이는 IK의 기준 길이)은 리타깃 pose와 상관없다.
- 대상의 `IkPose` 위에서 바로 푼다. pose를 복사하지 않도록 `IkRig` 모듈에서 목표의 값과 솔버의 기억을 `IkRigSolveState`로 떼어 낸다([IK Rig 5.1절](../IkRig/05-AssetGame.ko.md)).
- rig가 메시에 연결되면서 쉬게 된 솔버와 빠진 목표는 `RetargetBindIssue`에 옮겨 적는다(`Kind::IkRig`, IK Rig의 까닭과 솔버 번호).
- 연결된 목표가 하나도 없으면 step 전체가 쉰다.
- 결과를 버린 솔버가 있으면 이 step의 번호를 결과에 적는다(2.4절).

### LOD와 IK 끄기

- step의 `lodLimit`에 걸리면 목표 step까지 모두 쉬고 기억을 지운다. 목표 step의 `lodLimit`에 걸리면 그것만 쉰다.
- 목표의 본이나 사슬의 시작 본을 계산하지 않으면 그 목표만 끈다.
- 꺼진 목표는 목표 step이 건드리지 않는다. 사슬의 설정으로 끈 것도 같다. 그래서 켜진 목표의 본과 그 사슬의 시작 본은 늘 계산되어 있다.
- `RetargetInput::isIkEnabled`가 거짓이면 IK step을 풀지 않는다. 노드의 `ikLodLimit`(5.3절)이 쓴다. 이때도 목표 step의 본 옮기기(`MoveBones`)는 한다. 무기의 크기처럼 IK와 상관없는 것이 LOD에 따라 바뀌면 눈에 띄기 때문이다. UE도 이때 무기 op은 돌린다. 그 밖의 기억은 매 프레임 지우므로, `MoveBones`는 기억을 쓰지 않는다.

## 4.2 목표 step — `RetargetGoalStep`

```cpp
class RetargetGoalStep {
public:
    virtual Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept = 0;
    // 거짓이면 쉰다. 까닭은 context에 적는다.
    virtual Result<bool> Bind(RetargetGoalBindContext& context) noexcept = 0;
    virtual Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept;
    // 1 앞에서 부른다. IK와 상관없이 본을 옮긴다. 옮기지 못하면 거짓이다.
    virtual bool MoveBones(RetargetFrame& frame, RetargetStepWork& work) const noexcept;
    // 목표를 고친다.
    virtual void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept;
};
```

`RetargetGoalBindContext`는 4.1절의 사슬 목록(`RetargetGoalChain`: 원본 사슬, 대상 사슬, 목표의 번호)과 목표의 본을 준다. `RetargetGoalFrame`은 원본과 대상의 pose, 골반의 값, 목표마다의 위치·회전·세기·켜짐을 준다.

사슬마다의 설정을 가진 step은 적지 않은 사슬에 기본값을 쓴다. 기본값이 아무것도 하지 않는 step이 많아, 그때는 그 사슬을 건너뛴다. 목표를 만들지 않는 사슬의 설정을 적으면 알린다. 같은 사슬을 두 번 적으면 앞의 것이다. 유한하지 않은 값이 있는 사슬은 알리고 건너뛴다. IK step의 사슬 설정이 그러면 그 목표를 끈다. 할 일이 남지 않은 step은 쉰다.

UE의 op은 모두 전체 세기 `alpha`(1)가 있다. 0이면 아무것도 하지 않는다. 세기는 0–1이다.

| step | UE | 하는 일 | 단계 |
|---|---|---|---|
| `ChainGoalStep` | `IKChainsOp` | 기본 목표를 다시 만들며 원본의 자리와 섞고 옮긴다 | RTG2a |
| `BlendToSourceGoalStep` | `BlendToSourceOp` | 원본 끝 본의 자리로 섞는다 | RTG2a |
| `OffsetGoalStep` | `OffsetGoalsOp` | 메시의 축과 목표의 축으로 옮기고 돌린다 | RTG2a |
| `ScaleGoalStep` | `ScaleGoalsOp` | 수직, 수평, 사슬 방향으로 곱한다 | RTG2a |
| `WeaponGoalStep` | `WeaponGoalsOp` | 두 손의 목표를 무기에 딸린 IK 본에 맞춘다 | RTG2a |
| `StrideWarpGoalStep` | `StrideWarpingOp` | 보폭을 넓히고, 발 사이를 벌리고, 벌린 만큼 발을 돌린다 | RTG2b |
| `SpeedPlantGoalStep` | `SpeedPlantingOp` | 원본의 발 속도 커브가 느리면 발을 제자리에 고정한다 | RTG2b |
| `FloorGoalStep` | `FloorConstraintOp` | 바닥에 가까운 발을 원본의 높이에 맞춘다. 발바닥과 발끝이 바닥을 뚫지 않게 돌린다 | RTG2b |

발 고정과 바닥 맞추기는 앞 프레임의 값을 기억한다. 기억은 `RetargetRunner`에 있고 `Forget()`이 지운다.

### 사슬에서 목표 만들기 — `ChainGoalStep`

앞의 목표를 버리고 처음부터 다시 구한다. 목표의 켜짐과 세기는 그대로 둔다.

| 설정(사슬마다) | 기본 | 뜻 |
|---|---|---|
| `isEnabled` | 참 | 거짓이면 이 사슬의 목표를 건드리지 않는다 |
| `blendToSource` | 0 | 원본으로 섞는 세기. 아래 둘과 곱한다 |
| `blendToSourceTranslation`, `blendToSourceRotation` | 1, 0 | |
| `blendToSourceWeights` | 1,1,1 | 위치를 축마다 |
| `appliesPelvisOffset` | 거짓 | 원본의 자리에 `골반이 고친 거리 · ikFollow`를 더한다 |
| `offset`, `localOffset` | 0 | 메시의 축, 목표의 축(cm) |
| `rotationOffset` | 0 | 목표의 축 |
| `scaleVertical` | 1 | 높이에 곱한다 |
| `extension` | 1 | 뿌리(4.1절)에서 목표까지의 거리에 곱한다 |

회전: 기본 목표의 회전 → 원본 끝 본의 지금 회전으로 `blendToSource · blendToSourceRotation`만큼 섞기 → `· rotationOffset`. 여기의 원본 회전은 리타깃 pose로 고치지 않은 것이다. 두 뼈대의 발 본의 축이 같을 때만 쓴다.

위치: 기본 목표의 자리 → 원본 끝 본의 자리로 섞기 → `+ offset` → `+ 목표의 회전 · localOffset` → 높이에 `scaleVertical` → `뿌리 + (자리 − 뿌리) · extension`.

기본 목표를 만들 수 없는 사슬(4.1절)은 건너뛴다.

### 원본으로 섞기 — `BlendToSourceGoalStep`

| 설정 | 기본 | 뜻 |
|---|---|---|
| `alpha` | 1 | 전체 세기 |
| 사슬마다 `blendToSource` | 0 | 이 사슬의 세기 |
| `translationAlpha`, `rotationAlpha` | 1, 0 | |
| `translationWeights` | 1,1,1 | 위치를 축마다 |
| `pelvisOffsetAlpha` | 0 | 원본의 자리에 `골반이 고친 거리 · ikFollow`를 이만큼 더한다 |

- 위치: `목표 → 원본 끝 본의 자리`를 `alpha · blendToSource · translationAlpha · translationWeights`로 섞는다.
- 회전: `목표 → 기본 목표의 회전`(4.1절)을 `alpha · blendToSource · rotationAlpha`로 섞는다. 위의 `ChainGoalStep`과 달리 두 리타깃 pose의 차이를 고친 회전이다.

### 옮기기 — `OffsetGoalStep`

전체에 `alpha`, `translationAlpha`, `rotationAlpha`(모두 1), 사슬마다 `alpha`(1), `globalOffset`, `localOffset`, `globalRotationOffset`, `localRotationOffset`(모두 0)이 있다.

1. `R' = globalRotationOffset · R · localRotationOffset`. `R`과 `전체 alpha · 사슬 alpha · rotationAlpha`로 섞는다.
2. `P' = P + globalOffset + R(1의 결과) · localOffset`. `P`와 `전체 alpha · 사슬 alpha · translationAlpha`로 섞는다.

### 곱하기 — `ScaleGoalStep`

전체에 `alpha`(1), 사슬마다 `scaleVertical`, `scaleHorizontal`, `scaleAlongChain`(모두 1, 0 이상)이 있다.

1. 목표의 자리에 `(scaleHorizontal, scaleHorizontal, scaleVertical)`을 곱한다. 메시의 원점이 중심이다.
2. `T시작 + (자리 − T시작) · scaleAlongChain`. 여기의 시작은 뿌리(4.1절)가 아니라 지금 대상의 시작 본이다.
3. 처음 자리와 `alpha`로 섞는다.

### 무기 — `WeaponGoalStep`

두 손으로 드는 무기의 애니메이션은 흔히 손의 자리를 따로 담은 IK 본을 쓴다. `ik_hand_gun`이 무기를 쥔 손에 있고, 그 아래의 `ik_hand_l`, `ik_hand_r`가 무기에 대한 두 손의 자리다. 팔의 비율이 다른 캐릭터에서도 두 손이 무기에서 떨어지지 않게, 손의 목표를 이 본들에 맞춘다. 모두 대상의 본이다.

| 설정 | 기본 |
|---|---|
| `leftHandBone`, `rightHandBone` | `hand_l`, `hand_r`. 이 본에 놓인 목표를 쓴다 |
| `ikHandGunBone`, `leftIkHandBone`, `rightIkHandBone` | `ik_hand_gun`, `ik_hand_l`, `ik_hand_r` |
| `leftWeaponBone`, `rightWeaponBone`, `leftHandAttachBone`, `rightHandAttachBone` | `weapon_l`, `weapon_r`, `hand_attach_l`, `hand_attach_r` |
| `alpha` | 1 |
| `scalesWeapon`, `weaponScale` | 참, 1(0.01 이상) |
| `snapsIkHandGun`, `gunHandAlpha` | 참, 1. 0이면 왼손, 1이면 오른손 |
| `leftHandAlpha`, `rightHandAlpha` | 1, 1 |

본 옮기기(`MoveBones`):

1. `scalesWeapon`이면 무기 본 넷과 `ikHandGunBone`의 component 크기를 `기준 크기 · Lerp(1, weaponScale, alpha)`로 둔다. 기준 크기는 리타깃 pose의 component 크기다. 부모부터 하므로 서로 부모와 자식이어도 두 번 커지지 않는다.
2. `snapsIkHandGun`이면 `ikHandGunBone`의 자리를 `Lerp(왼손, 오른손, gunHandAlpha)`로 옮긴다. 지금 자리와 `alpha`로 섞는다. 아래의 두 IK 본이 함께 옮겨 간다. 손의 자리는 IK로 옮기기 전의 것이다. 세 본 가운데 없는 것이 있으면 하지 않는다.

목표(`Run`): 왼손의 목표를 `leftIkHandBone`의 자리와 회전으로 `alpha · leftHandAlpha`만큼 섞는다. 오른손도 같다.

표의 이름은 에셋에 step을 더할 때 채우는 것이다(RTG4). 본의 이름을 비우면 그 본은 쓰지 않는다. 적은 본이 메시에 없거나 손에 놓인 목표가 없으면 알린다. 무기가 없는 메시에서 매번 알리지 않도록 `reportsMissingBones`(참)로 본의 알림을 끌 수 있다. 쓸 것이 하나도 없으면 쉰다.

## 4.3 본 step(RTG3)

| step | UE | 하는 일 |
|---|---|---|
| `CopyBasePoseStep` | `CopyBasePoseOp` | 들어온 대상 pose(그래프의 입력)를 고른 본 아래에 복사한다. 리타깃으로 만들지 않는 부분을 살릴 때 쓴다 |
| `PinBoneStep` | `PinBoneOp` | 한 본을 다른 본(대상이나 원본)에 맞춘다. 위치 방식 다섯, 회전 방식 둘, 크기, offset, 자손에게 전하기 |
| `FilterBoneStep` | `FilterBoneOp` | 떨리는 본을 One-Euro 필터로 부드럽게 한다 |
| `StretchChainStep` | `StretchChainOp` | 사슬의 길이를 원본에 맞추거나 곱한다 |
| `AlignPoleStep` | `AlignPoleVectorOp` | 무릎과 팔꿈치의 방향을 원본에 맞춘다 |
| `AdditivePoseStep` | `AdditivePoseOp` | 리타깃 pose로 적어 둔 차이를 결과에 더한다 |

## 4.4 전체에 듣는 step(RTG3)

| step | UE | 하는 일 |
|---|---|---|
| `RootMotionStep` | `RootMotionGeneratorOp` | 대상의 루트 본을 원본의 루트에서 비율로 옮기거나, 대상의 골반 아래 바닥에 만든다 |
| `CurveRemapStep` | `CurveRemapOp` | 커브의 이름을 바꿔 넘긴다. 나머지 커브를 넘길지 고른다 |
| `ScaleSourceStep` | `ScaleSourceOp` | 원본의 pose를 원점이나 본을 중심으로 키운다. 목록의 어디에 적어도 가장 먼저 한다 |

UE의 `RetargetPoseOp`(리타깃 pose를 바꿔 끼우는 op)은 만들지 않는다. 프로필(5.2절)이 같은 일을 한다.

`ScaleSourceStep`은 앞뒤 step과 상관없이 원본을 바꾸므로 목록에 두면 차례를 오해하기 쉽다. RTG3에서 에셋의 설정(`sourceScale`)으로 옮길지 정한다.
