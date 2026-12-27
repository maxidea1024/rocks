# 4. 나머지 step

4.1절에서 4.4절은 UE의 코드를 읽고 자세히 썼다. 나머지는 UE의 설정과 기본값만 옮겨 적었다. 그 단계를 시작할 때 코드를 읽어 계산을 자세히 쓰고 고칠 것을 1.5절에 더한다.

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
6. 목표 step의 뒤처리(`Finish`)를 적은 차례대로 부른다. 지금은 발가락을 바닥에 맞추는 일뿐이다. IK를 풀지 않은 프레임에는 부르지 않는다.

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
    // 6에서 부른다. IK가 끝난 pose를 고친다. 옮기지 못하면 거짓이다.
    virtual bool Finish(RetargetFrame& frame, Span<const RetargetGoal> goals,
                        RetargetStepWork& work) const noexcept;
};
```

`RetargetGoalBindContext`는 4.1절의 사슬 목록(`RetargetGoalChain`: 원본 사슬, 대상 사슬, 목표의 번호)과 목표의 본을 준다. `RetargetGoalFrame`은 원본과 대상의 pose, 골반의 값, 목표마다의 위치·회전·세기·켜짐을 준다.

사슬마다의 설정을 가진 step은 적지 않은 사슬에 기본값을 쓴다. 기본값이 아무것도 하지 않는 step이 많아, 그때는 그 사슬을 건너뛴다. 목표를 만들지 않는 사슬의 설정을 적으면 알린다. 같은 사슬을 두 번 적으면 앞의 것이다. 유한하지 않은 값이 있는 사슬은 알리고 건너뛴다. IK step의 사슬 설정이 그러면 그 목표를 끈다. 할 일이 남지 않은 step은 쉰다.

사슬마다 기억이 있는 step은 그 사슬의 목표가 꺼진 프레임에 그 사슬의 기억을 지운다. 발이 LOD로 빠졌다가 돌아왔을 때 오래전에 고정한 자리로 끌려가지 않게 한다. step은 계속 돌고 있으므로 IK step이 대신 지워 줄 수 없다.

UE의 op은 모두 전체 세기 `alpha`(1)가 있다. 0이면 아무것도 하지 않는다. 세기는 0–1이다.

| step | UE | 하는 일 | 단계 |
|---|---|---|---|
| `ChainGoalStep` | `IKChainsOp` | 기본 목표를 다시 만들며 원본의 자리와 섞고 옮긴다 | RTG2a |
| `BlendToSourceGoalStep` | `BlendToSourceOp` | 원본 끝 본의 자리로 섞는다 | RTG2a |
| `OffsetGoalStep` | `OffsetGoalsOp` | 메시의 축과 목표의 축으로 옮기고 돌린다 | RTG2a |
| `ScaleGoalStep` | `ScaleGoalsOp` | 수직, 수평, 사슬 방향으로 곱한다 | RTG2a |
| `WeaponGoalStep` | `WeaponGoalsOp` | 두 손의 목표를 무기에 딸린 IK 본에 맞춘다 | RTG2a |
| `StrideWarpGoalStep` | `StrideWarpingOp` | 보폭을 늘이거나 줄이고, 발을 옆으로 밀고, 목표끼리 벌린다 | RTG2b |
| `SpeedPlantGoalStep` | `SpeedPlantingOp` | 원본의 발 속도 커브가 느리면 발을 제자리에 고정한다 | RTG2b |
| `FloorGoalStep` | `FloorConstraintOp` | 바닥에 가까운 발을 원본의 높이에 맞춘다. 발바닥이 바닥을 뚫지 않게 올리고, IK 뒤에 발가락을 굽힌다 | RTG2b |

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
| `scaleVertical` | 1 | 높이에 곱한다(0 이상) |
| `extension` | 1 | 뿌리(4.1절)에서 목표까지의 거리에 곱한다(0–5) |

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

### 앞 방향 — `RetargetForwardAxis`

보폭과 바닥 step은 메시의 앞을 알아야 한다. `PositiveX`, `PositiveY`(기본), `NegativeX`, `NegativeY` 가운데 하나다. UE의 사람 메시는 +Y를 본다. 옆은 `앞 × 위`다. 앞이 +Y이면 옆은 +X다.

### 보폭 — `StrideWarpGoalStep`

걷기 클립의 보폭을 캐릭터의 속도에 맞출 때 쓴다. 예: 초속 200cm로 걷는 클립을 초속 260cm로 움직이는 캐릭터에 쓰면 `warpForwards`를 1.3으로 둔다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `alpha` | 1 | 전체 세기 |
| `directionSource` | `Goals` | 지금의 앞 방향을 무엇에서 구할지: `Goals`, `Chain`, `RootBone` |
| `forwardAxis` | `PositiveY` | 리타깃 pose에서 메시의 앞 |
| `directionChain` | — | `Chain`일 때 볼 대상 사슬. 보통 척추다. 짝이 없어도 된다 |
| `warpForwards` | 1 | 앞뒤로 늘이는 비율(0 이상) |
| `sidewaysOffset` | 0 | 옆으로 미는 거리(cm). 양수면 바깥으로 |
| `warpSplay` | 1 | 가운데에서 벌리는 비율(0 이상) |
| `chains[].isEnabled`, `alpha` | 참, 1 | 적지 않은 사슬도 기본값으로 듣는다. 손을 빼려면 팔의 사슬을 적고 끈다. 세기가 0인 사슬도 방향을 구할 때는 본다 |

지금 몸이 도는 각(`yaw`)과 몸의 가운데를 리타깃 pose(0)와 지금에서 구한다. 모두 수평만 본다.

- `Goals`: 이 step이 고치는 켜진 목표들의 자리. 0은 리타깃 pose에서 목표의 본이다. 가운데는 평균이다. 가운데에서 본 단위 방향 `p`(0), `q`(지금)로 `yaw = atan2(Σ (p × q).z, Σ p · q)`다. 목표가 하나면 0이다. UE는 같은 값을 되풀이해서 구한다.
- `Chain`: 가운데는 사슬의 본들의 평균이고, 각은 첫 본에서 끝 본으로 가는 방향이 돈 것이다. 본이 하나면 그 본이 돈 회전으로 앞을 돌려 구한다. LOD로 끝 본들이 빠졌으면 남은 본만 양쪽에서 본다.
- `RootBone`: 뼈대의 첫 본의 자리와, 그 본이 돈 회전. 루트 본은 저절로 옮겨지지 않는다. 사슬이나 `RootMotionStep`이 IK step보다 앞에서 루트를 돌려 두어야 한다.
- 방향이 수직이거나 길이가 1e-4cm 이하면 돌지 않은 것으로 본다. `Chain`의 사슬이 없으면 알리고 쉰다.

두 발의 목표만으로는 `Goals`로 방향을 알 수 없다. 두 점을 잇는 선이 언제나 옆으로 보여 보폭이 바뀌지 않는다. 손의 목표도 함께 쓰거나 다른 방식을 고른다.

목표마다:

1. `앞 = yaw · forwardAxis`, `옆 = 앞 × 위`.
2. 처음 자리를 몸과 함께 옮긴다: `기준 = 가운데 + yaw · (목표0 − 가운데0)`.
3. `자리 += 앞 · ((자리 − 기준) · 앞) · (warpForwards − 1)`.
4. `자리 += 옆 · sidewaysOffset · 쪽`. 쪽은 리타깃 pose에서 목표가 메시의 원점의 어느 옆에 있는지다(±1). 가운데에서 1cm 안이면 0이다(머리, 꼬리).
5. 수평으로 `자리 = 가운데 + (자리 − 가운데) · warpSplay`.
6. 처음 자리와 `alpha · 사슬의 alpha`로 섞는다.

세 값이 모두 기본이면 쉰다.

### 발 고정 — `SpeedPlantGoalStep`

원본의 발이 땅을 딛고 있는 동안 대상의 발을 그 자리에 붙들어 미끄러지지 않게 한다. 딛고 있는지는 원본 클립의 커브(발의 속도, cm/s)로 안다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `alpha` | 1 | 전체 세기 |
| `speedThreshold` | 15 | 커브가 이보다 작으면 고정한다(cm/s) |
| `unplantDistance` | 35 | 고정한 자리에서 목표가 이보다 멀어지면 푼다(cm). 0이면 보지 않는다 |
| `unplantAngle` | 45 | 고정한 뒤로 목표가 위에서 보아 이보다 많이 돌면 푼다(도). 0이면 보지 않는다 |
| `blendMethod` | `Spring` | 풀 때 따라잡는 방식: `Spring`, `MoveTowards` |
| `springStrength` | 3 | `Spring`의 빠르기(Hz, 0.1 이상). 클수록 빨리 따라잡는다 |
| `maxBlendSpeed` | 900 | `MoveTowards`가 낼 수 있는 가장 빠른 속도(cm/s, 0 이상) |
| `timeToMaxSpeedMs` | 200 | 그 속도까지 걸리는 시간(ms, 1 이상) |
| `arrivalSpeedGain` | 10 | 가까워지면 속도를 줄이는 정도(0.001 이상). 1은 부드럽고 20은 날카롭다 |
| `chains[].speedCurve` | — | 원본의 커브. 비우면 이 사슬은 건드리지 않는다 |
| `chains[].alpha` | 1 | |

기억(사슬마다): 지금 자리, 고정한 자리와 그때 목표의 회전, 앞 프레임의 목표, 발의 속도, 고정했는지, 멀어져서 놓았는지, 목표에 붙어 있는지, 가속한 시간, 효과의 세기.

고정한 동안은 땅에서 계산한다. 지금 자리와 고정한 자리를 매 프레임 `componentMotion`으로 옮긴다(2.8절). 놓은 동안은 component 공간에서 계산하고 옮기지 않는다. 목표가 몸에 붙어 있어, 캐릭터의 속도만큼 뒤처지지 않게 하려는 것이다. 둘 사이를 오갈 때는 스프링의 속도에 땅이 움직이는 속도를 빼거나 더해 발의 속도를 잇는다.

1. 기억이 없으면 모든 자리를 지금 목표로 두고 시작한다. 커브가 없거나 음수면 시작하지 않는다.
2. 커브가 `speedThreshold`보다 작으면 고정이다. 이제 막 고정했으면 고정한 자리는 지금 목표다. 이제 막 풀었으면 목표에서 떨어진 것으로 둔다.
   - 고정한 자리와 목표가 `unplantDistance`보다 멀거나 목표의 yaw가 `unplantAngle`보다 많이 돌았으면, 커브가 작아도 푼다. 서 있는 클립인데 몸만 움직이거나 제자리에서 돌 때다. 그 뒤로 발이 목표에서 `unplantDistance`의 0.35배 안에 들어오면 다시 고정한다. 그 전에 커브가 커졌다가 작아져도 고정한다.
3. 갈 곳은 고정했으면 고정한 자리, 아니면 목표다.
4. `Spring`: 갈 곳으로 임계 감쇠 스프링을 한 걸음 푼다. `ω = 2π · springStrength`, `e = 자리 − 갈 곳`, `c = 속도 + ω · e`이면 `자리 = 갈 곳 + (e + c · dt) · exp(−ω · dt)`, `속도 = (속도 − c · ω · dt) · exp(−ω · dt)`. 고정하지 않은 발도 스프링으로 따라가므로 빠른 발은 늘 조금 늦는다.
5. `MoveTowards`: 목표에 붙어 있으면 갈 곳에 그대로 둔다. 떨어져 있으면 `목표의 속도 + 갈 곳의 방향 · 더하는 속도`로 옮긴다. 더하는 속도는 `min((가속한 시간 / timeToMaxSpeed)² · max(0, maxBlendSpeed − 목표의 속도), 남은 거리 · arrivalSpeedGain)`이다. 한 걸음이 남은 거리보다 길거나 0.1cm보다 가까우면 다시 붙는다. 고정한 동안 목표의 속도는 0이다.
6. 커브가 없거나 음수면 고정을 풀고 효과의 세기를 0.2초에 걸쳐 0으로 줄인다. 0이 되면 기억을 지운다. 커브가 돌아오면 같은 빠르기로 되돌린다.
7. 목표를 지금 자리로 `alpha · 사슬의 alpha · 효과의 세기`만큼 섞는다. 회전은 바꾸지 않는다.

프로필이 도는 중에 `blendMethod`를 바꿔도(5.2절) 발이 튀지 않게, 두 방식은 서로의 기억을 맞추어 둔다. `MoveTowards`는 발이 실제로 움직인 속도를 남겨 스프링이 거기서 잇는다. `Spring`으로 도는 동안은 목표에 붙어 있지 않은 것으로 두어, `MoveTowards`가 따라잡은 뒤에 붙는다. UE는 방식을 바꾸면 전에 쓰던 스프링의 속도가 되살아나고, 뒤처진 발이 한 번에 목표로 간다.

`deltaSeconds`가 0이면 기억을 바꾸지 않고 지금 자리로만 섞는다. 커브는 편집기의 도구가 클립에서 만든다(RTG8).

### 바닥 — `FloorGoalStep`

바닥은 메시의 `Z = 0`이다. 비탈과 계단은 다루지 않는다. 그것은 IK Rig와 게임의 몫이다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `alpha` | 1 | 전체 세기 |
| `forwardAxis` | `PositiveY` | 리타깃 pose에서 발끝이 향하는 쪽 |
| `heightFalloffOffset` | 8 | 원본의 발이 이보다 낮으면 그 높이를 그대로 쓴다(cm, 0 이상) |
| `heightFalloffDistance` | 20 | 그 위로 이만큼에 걸쳐 원래 목표로 돌아간다(cm, 0 이상) |
| `chains[].isEnabled` | 거짓 | |
| `chains[].alpha` | 1 | |
| `chains[].maintainHeightOffset` | 0 | 리타깃 pose에서 두 발의 높이 차이를 지키는 정도(0–1) |
| `chains[].usesFoot` | 거짓 | 발바닥을 본다 |
| `chains[].foot` | 안쪽·바깥쪽·뒤·앞 10, 높이 0 | 발목을 바닥에 내린 자리에서 발바닥 네 꼭짓점까지의 거리(cm, 0 이상). 높이는 발바닥 메시에 맞춘다 |
| `chains[].toeAlpha` | 1 | 발가락의 세기 |
| `chains[].toeCutoffFrequency`, `toeResponsiveness`, `toeVelocityCutoffFrequency` | 8, 0.02, 1 | 발가락 각도의 필터(0 이상) |
| `toes[]` | 없음 | 사슬, 본, 길이(4cm, 0 이상), 옆으로 돌린 각(0도), 끝의 높이(0cm). 사슬은 `chains`에서 켜 두어야 한다. `chains`에 없으면 알린다 |

목표(`Run`):

1. `높이 = max(0, 원본 끝 본의 z)`. 무게는 `높이 ≤ heightFalloffOffset`이면 1, 거기에서 `heightFalloffDistance`만큼 위에서 0, 사이는 직선이다.
2. `목표.z`를 `높이 + (T0목표.z − S0끝.z) · maintainHeightOffset`으로 `무게 · alpha · 사슬의 alpha`만큼 섞는다. `T0목표`는 목표의 본의 리타깃 pose다.
3. `usesFoot`이면 발바닥 네 꼭짓점을 목표의 자리와 회전에 붙여 본다. 가장 낮은 것이 바닥 아래면 그만큼 `alpha · 사슬의 alpha`를 곱해 목표를 올린다. 안쪽은 발목에서 메시의 가운데 선을 보는 쪽이다.

발가락(`Finish`, IK 뒤): 발가락마다 끝의 자리와 굽히는 축을 리타깃 pose에서 재어 발가락 본에 붙여 둔다. 끝이 바닥 아래(1e-4cm보다 아래)면 끝이 바닥에 놓이는 각을 구해 위로 굽힌다. 끝은 축 둘레로 원을 그리므로 높이는 `A cosθ + B sinθ + C`이고, 답 둘 가운데 0 이상의 작은 것을 쓴다. 닿지 않으면 가장 높이 올라가는 각이다. 둘 다 음수면 굽히지 않는다. 발이 옆으로 누워 축이 서면 굽혀도 끝이 거의 올라가지 않으므로, 올라갈 수 있는 높이(`√(A² + B²)`)를 발가락의 길이로 나눈 값이 0.2에서 0.05로 작아지는 동안 각을 0까지 줄인다. 각은 One-Euro 필터로 부드럽게 한 뒤 `alpha · 사슬의 alpha · toeAlpha`를 곱한다. `deltaSeconds`가 0이면 필터를 돌리지 않고 앞의 각을 쓴다. 목표가 꺼진 사슬의 발가락은 건드리지 않는다.

One-Euro 필터(UE `FOneEuroScalarFilter`): `dt`를 1/240–1/15초로 맞추고, 진동수는 `0.5 / dt`를 넘지 않게 한다. `저역(앞, 지금, f) = 앞 + (지금 − 앞) · w / (1 + w)`, `w = 2π · f · dt`. 값의 속도를 `toeVelocityCutoffFrequency`로 거른 뒤, 값을 `toeCutoffFrequency + toeResponsiveness · |속도|`로 거른다. 본 필터(4.3절)와 함께 쓴다.

## 4.3 본 step(RTG3a)

| step | UE | 하는 일 |
|---|---|---|
| `StretchChainStep` | `StretchChainOp` | 사슬의 길이를 원본에 맞추거나 곱한다 |
| `AlignPoleStep` | `AlignPoleVectorOp` | 무릎과 팔꿈치가 향하는 쪽을 원본에 맞춘다 |
| `PinBoneStep` | `PinBoneOp` | 한 본을 다른 본(대상이나 원본)에 맞춘다 |
| `CopySourcePoseStep` | `CopyBasePoseOp` | 이름이 같은 본에 원본의 pose를 그대로 복사한다 |
| `FilterBoneStep` | `FilterBoneOp` | 떨리는 본의 회전을 부드럽게 한다 |
| `AdditivePoseStep` | `AdditivePoseOp` | 적어 둔 pose의 차이를 결과에 더한다 |

모두 앞 step까지의 결과를 고친다. LOD로 빠진 본은 건너뛴다. 메시에 없는 본이나 짝이 없는 사슬은 그것만 쉬고 알린다. 할 일이 하나도 남지 않으면 step이 쉰다.

### 늘이기 — `StretchChainStep`

| 설정(사슬마다) | 기본 | 뜻 |
|---|---|---|
| `isEnabled` | 거짓 | |
| `matchSourceLength` | 0 | 0이면 지금 길이, 1이면 원본 사슬의 지금 길이(0–1) |
| `lengthScale` | 1 | 그 뒤에 곱한다(0 이상) |

`배율 = lerp(T길이, S길이, matchSourceLength) / T길이 · lengthScale`. 길이는 지금 pose에서 본 사이의 거리를 더한 것이다. 시작 본은 제자리에 두고, 뒤의 본마다 앞 본에서 온 거리에 배율을 곱한다. 회전은 그대로다. 사슬에 없는 자손은 따라간다. T길이가 1e-4cm 이하면 쉰다.

`matchSourceLength`가 0보다 크면 원본 사슬과 짝지어 있어야 한다. 본이 하나인 사슬은 늘일 뼈가 없어 알린다. LOD로 끝 본이 빠지면 그 뼈의 길이는 `리타깃 pose의 길이 · (남은 뼈의 지금 길이 / 남은 뼈의 리타깃 pose의 길이)`로 본다. 앞의 step이 사슬을 고르게 늘였으면 남은 본의 결과가 LOD마다 같다. `matchSourceLength`가 0이고 `lengthScale`이 1인 사슬은 할 일이 없어 뺀다.

### 무릎의 방향 — `AlignPoleStep`

사슬의 시작 본에서 끝 본으로 그은 선(사슬 축)을 중심으로 사슬을 돌려, 무릎이나 팔꿈치가 원본과 같은 쪽을 보게 한다. 팔다리가 곧게 펴져도 튀지 않게, 매 프레임의 굽은 쪽이 아니라 시작 본에 붙여 둔 축(극)으로 방향을 잰다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `alpha` | 1 | 전체 세기(0–1) |
| `chains[].isEnabled` | 거짓 | |
| `chains[].alpha` | 1 | 원본에 맞추는 세기(0–1). `angleOffset`에는 듣지 않는다 |
| `chains[].angleOffset` | 0 | 더 돌릴 각(도, −180–180). 사슬 축 둘레의 오른손 방향이다 |
| `chains[].keepsOffset` | 거짓 | 리타깃 pose에서 두 시작 본의 축이 어긋난 각을 지킨다 |

연결할 때 리타깃 pose에서 두 가지를 구한다.

- 극: 무릎이 굽는 축이다. 시작 본에서 가운데 본까지의 벡터와 사슬 축의 외적을 더한 것이고, 그 길이를 사슬의 시작과 끝 사이의 거리로 나눈 값이 굽은 정도다. 두 사슬 가운데 더 굽은 쪽의 것을 쓴다. 둘 다 0.01보다 덜 굽었으면 아래에서 고른 대상의 축을 사슬 축에 수직인 면에 내려 쓴다. 이 한 방향을 두 시작 본의 회전에 저마다 붙여 둔다. 무릎이 굽을 때 시작 본은 극 둘레로 돌므로, 굽힘은 극을 움직이지 않는다.
- 어긋난 각: 대상 시작 본의 세 축 가운데 사슬 축과 가장 수직인 것을 고르고, 원본 시작 본에서는 여섯 방향(±세 축) 가운데 그 축과 가장 가까운 것을 고른다. 대상의 것에서 원본의 것까지의 각이다. 본의 축을 짓는 법이 같은 두 뼈대에서 몸을 비튼 만큼이 나온다. 축을 짓는 법이 다르면 55도까지의 뜻 없는 각이 나오므로 `keepsOffset`을 켠다.

매 프레임:

1. 원본의 사슬 축을 대상의 사슬 축으로 돌리는 짧은 회전을 원본의 극에 준다. 두 극을 대상의 사슬 축에 수직인 면에 내린다.
2. 대상의 극에서 원본의 극까지의 부호 있는 각 `θ`를 잰다. 리타깃 pose에서는 0이다. `keepsOffset`이 거짓이면 어긋난 각을 더한다. −180–180도로 맞춘다.
3. 시작 본을 지나는 사슬 축 둘레로 `(θ · 사슬의 alpha + angleOffset) · alpha`만큼 사슬의 본들을 돌린다. 끝 본은 축 위에 있으므로 자리가 그대로다. 끝 본의 회전과 그 자손도 그대로 둔다. 그래서 손과 발이 IK가 놓은 대로 남는다.

사슬 축이나 내린 극의 길이가 1e-4 이하면 그 프레임은 돌리지 않는다. 끝 본이 LOD로 빠지면 축을 알 수 없어 쉰다. 본이 둘 이상이고 원본과 짝지은 사슬이어야 한다.

### 본 고정 — `PinBoneStep`

IK 본(`ik_hand_l` 같은 것)이나 소품 본을 다른 본에 붙인다. 적은 차례대로 하고, 뒤의 짝은 앞의 짝이 옮긴 결과를 본다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `pins[].from`, `pins[].to` | — | 볼 본과 옮길 본. `to`는 늘 대상의 본이다. 원본의 가상 본은 볼 수 있다. 대상의 가상 본은 pose가 끝난 뒤에 정해지므로 보지 못하고 알린다 |
| `fromSide` | `Target` | `from`을 찾을 쪽 |
| `copiesTranslation`, `translationMode` | 참, `Position` | 아래 |
| `copiesRotation`, `rotationMode` | 참, `Rotation` | 아래 |
| `copiesScale` | 참 | component 크기를 복사한다. 원본에는 크기가 없으므로(2.6절) `fromSide`가 `Target`일 때만 한다. 원본에서 크기만 복사하게 적으면 알리고 쉰다 |
| `movesChildren` | 거짓 | 거짓이면 자손은 component 공간에서 제자리에 남는다 |
| `localOffset`, `localRotationOffset` | 0 | 복사할 회전(`rotationMode`)의 축으로 더한다. `copiesRotation`이 꺼져 있어도 이 축이다 |
| `globalOffset`, `globalRotationOffset` | 0 | 메시의 원점을 중심으로 돌린 뒤 옮긴다 |
| `scaleOffset` | 1 | 복사한 크기에 곱한다 |

| `translationMode` | UE | 자리 |
|---|---|---|
| `Position` | `CopyGlobalPosition` | `from`의 자리 |
| `PositionWithOffset` | `CopyGlobalPositionAndMaintainOffset` | 리타깃 pose에서 `from`에서 본 `to`의 자리를, 지금 `from`에 붙인 것 |
| `BoneVector` | `CopyLocalPosition` | `to`의 부모 자리 + `v` |
| `BoneVectorAddLength` | `CopyLocalPositionRelativeOffset` | `to`의 부모 자리 + `v`의 방향 · (`v`의 길이 + `to`의 기준 길이 − `from`의 기준 길이) |
| `BoneVectorScaleLength` | `CopyLocalPositionRelativeScaled` | `to`의 부모 자리 + `v`의 방향 · (`to`의 기준 길이 · `v`의 길이 / `from`의 기준 길이) |

`v`는 component 공간에서 `from`의 부모에서 `from`까지의 벡터다. 기준 길이는 리타깃 pose에서의 그 길이다. 루트의 부모는 원점이다. `from`의 기준 길이가 1e-4cm 이하면 마지막 방식은 비율을 1로 본다.

| `rotationMode` | UE | 회전 |
|---|---|---|
| `Rotation` | `CopyGlobalRotation` | `from`의 회전 |
| `RotationWithOffset` | `MaintainOffsetFromBoneToCopyFrom` | `from`의 회전 · `from0`의 회전⁻¹ · `to0`의 회전 |

`결과 = localOffset 다음 새 변환 다음 globalOffset`이다. 그 뒤에 끈 항목(이동, 회전, 크기)을 `to`의 지금 값으로 되돌린다. 그래서 끈 항목에는 offset도 듣지 않는다.

### 원본의 pose 복사 — `CopySourcePoseStep`

두 메시의 뼈대에서 본 이름과 축이 같은 부분(예: 같은 몸에 머리만 다른 캐릭터)은 옮길 것 없이 복사하는 편이 정확하다. 보통 목록의 맨 앞에 두고, 다른 부분만 사슬로 옮긴다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `startBone` | 빈 이름 | 이 대상 본과 그 자손에 복사한다. 비면 모든 본이다 |
| `excludedBones` | 없음 | 이 본들과 자손은 복사하지 않는다 |

이름이 같은 원본 본이 있는 대상 본마다, 이름이 같은 본이 원본에 있는 가장 가까운 대상 조상(기준)을 찾고, 원본에서 그 기준에서 본 회전과 이동을 대상의 기준에 붙인다. 한쪽에만 있는 비틀림 본이나 척추 본이 사이에 있어도 어긋나지 않는다. 그런 조상이 없으면 두 메시의 원점에서 잰다. 크기는 대상의 것을 지킨다. 원본에 없는 본과 뺀 본은 지금 local로 부모를 따라간다. 부모부터 차례로 하므로 할당하지 않는다.

UE의 이름은 Copy Base Pose이지만 들어온 대상 pose가 아니라 원본의 pose를 복사하므로 이름을 바꿨다.

### 필터 — `FilterBoneStep`

| 설정 | 기본 | 뜻 |
|---|---|---|
| `bones` | 없음 | 대상의 본 |
| `alpha` | 1 | 거른 회전으로 섞는 정도(0–1) |
| `cutoffFrequency` | 1.5 | 멈춰 있을 때의 진동수(Hz, 0 이상). 낮을수록 부드럽고 늦다 |
| `responsiveness` | 0.5 | 빨리 돌 때 덜 거르는 정도(0 이상) |
| `velocityCutoffFrequency` | 20 | 속도를 거르는 진동수(Hz, 0 이상) |

회전의 One-Euro 필터다(UE `FOneEuroQuatFilter`). `dt`와 진동수의 범위와 `저역`은 바닥 step의 것과 같다(4.2절). 회전의 차이는 짧은 쪽의 로그(축 · 각의 절반)로 다룬다.

1. 기억이 없으면 지금 회전에서 시작하고 바꾸지 않는다.
2. `속도 = 저역(앞의 속도, log(지금 · 앞의 입력⁻¹) / dt, velocityCutoffFrequency)`.
3. `진동수 = min(cutoffFrequency, 0.5 / dt) + responsiveness · 2|속도|`. `2|속도|`는 각속도(라디안/초)다.
4. `결과 = exp(log(지금 · 앞의 결과⁻¹) · w / (1 + w)) · 앞의 결과`, `w = 2π · 진동수 · dt`.
5. 본의 회전을 결과로 `alpha`만큼 섞는다. 자손은 따라간다.

component 공간에서 거르므로, 메시 안에서 몸 전체가 도는 것도 늦춘다. 부모부터 차례로 하고, 자손의 입력은 거른 부모를 따라간 것이다. 같은 본을 두 번 적으면 한 번만 거른다. `deltaSeconds`가 0이면 기억을 바꾸지 않고 앞의 결과로 섞는다.

### pose 더하기 — `AdditivePoseStep`

어깨를 조금 내리거나 손가락을 오므리는 것처럼, 모든 클립에 같은 고침을 준다. 고침은 `PoseRetarget`에 적은 대상의 리타깃 pose 하나다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `pose` | 빈 이름 | 대상의 리타깃 pose 가운데 하나. 비면 쉰다. 에셋에 없으면 검사가 알린다(RTG4) |
| `alpha` | 1 | 세기(0–1) |

골반에 `pelvisOffset · alpha`를 더한 뒤, 적은 본마다 `local 회전 = 지금 local 회전 · 적은 회전^alpha`로 바꾼다. 세기는 UE처럼 정규화한 선형 보간으로 섞는다. 부모부터 한다. 자손은 따라간다. 메시에 없는 본의 회전은 알리지 않는다(2.2절).

## 4.4 전체에 듣는 것(RTG3b)

### 루트 모션 — `RootMotionStep`

대상의 루트 본을 정한다. 골반과 사슬은 이미 component 공간에서 맞춰졌으므로 제자리에 둔다. 보통 목록의 마지막이다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `sourceRoot`, `targetRoot`, `targetPelvis` | 빈 이름 | 비면 rig의 `rootBone`, `pelvisBone` |
| `motion` | `CopySourceRoot` | `CopySourceRoot`: 원본의 루트를 비율로 옮긴다. `FollowTargetPelvis`: 대상의 골반 아래에 만든다. 루트가 움직이지 않는 클립에 쓴다 |
| `height` | `CopySource` | `CopySource`: 원본의 루트 높이가 변한 만큼. `Ground`: 0 |
| `turnsWithPelvis` | 거짓 | `FollowTargetPelvis`에서 골반이 돈 만큼 루트도 돌린다 |
| `keepsPelvisOffset` | 참 | `FollowTargetPelvis`에서 리타깃 pose의 골반과 루트 사이의 거리를 지킨다 |
| `movesOtherChildren` | 참 | 골반과 사슬이 아닌 자손(IK 본, 카메라 본)을 루트와 함께 옮긴다 |
| `globalOffset`, `globalRotationOffset` | 0 | 메시의 원점을 중심으로 돌린 뒤 옮긴다 |

`k`는 전체 비율(3.1절)이고, `D = P회전 · P0회전⁻¹`은 골반이 돈 것이다. `P`는 대상의 골반이다.

- `CopySourceRoot`: `회전 = S회전 · S0회전⁻¹ · T0회전`, `자리 = T0자리 + (S자리 − S0자리) · k`.
- `FollowTargetPelvis`: `회전 = T0회전`(`turnsWithPelvis`면 `D · T0회전`), `자리 = P자리 + (T0자리 − P0자리)`(`turnsWithPelvis`면 괄호를 `D`로 돌리고, `keepsPelvisOffset`이 거짓이면 더하지 않는다).
- 높이: 두 방식 모두 `CopySource`면 `T0자리.z + (S자리.z − S0자리.z) · k.z`, `Ground`면 0이다.
- 마지막에 `globalRotationOffset`과 `globalOffset`을 준다.

제자리에 두는 본은 루트의 자손 가운데 `targetPelvis`, 골반 step이 놓은 본(3.1절), 짝지은 사슬의 본이다. 부모가 제자리에 있으면 따라서 제자리에 있으므로, 그런 조상이 없는 것만 되돌린다. 루트에 사슬이 있거나 루트를 지나가는 사슬이 있어도 그 아래의 본은 제자리다. 어디에도 들지 않는 자손은 루트를 따라간다. `movesOtherChildren`이 거짓이면 모든 자손이 제자리에 남는다.

### 커브 — `RetargetCurveOutput`

커브는 pose를 바꾸지 않으므로 step이 아니라 `PoseRetarget`의 설정이다(RTD14).

| 설정 | 기본 | 뜻 |
|---|---|---|
| `copiesSource` | 거짓 | 원본의 커브를 모두 같은 이름으로 넘긴다 |
| `maps[].source`, `maps[].target` | — | 원본의 커브를 다른 이름으로 넘긴다. `copiesSource`로 넘긴 같은 이름의 커브보다 이긴다 |

`MapRetargetCurves(output, source, out)`가 넘길 목록을 만든다. 노드(5.3절)와 클립 만들기(5.4절)가 부른다. `source`에는 원본의 커브만 준다. `RetargetInput::curves`에는 대상의 커브가 앞에 섞여 있어, 그것을 주면 대상의 값이 원본의 값인 것처럼 넘어간다. 같은 이름이 둘이면 앞의 것이다. 원본에 없는 커브의 줄과 유한하지 않은 값은 넘기지 않는다. 같은 `target`을 두 번 적으면 앞의 것을 쓴다. 앞 줄의 커브가 이번 프레임에 없어도 뒤의 줄로 바꾸지 않는다. 값의 출처가 프레임마다 바뀌면 튀기 때문이다. `copiesSource`일 때 그 `target`과 이름이 같은 원본의 커브가 있으면 그것은 넘어간다(UE와 같다). 같은 원본을 여러 이름으로 넘겨도 된다. `out`의 자리는 다시 쓰므로 커브가 늘지 않으면 할당하지 않는다.

### 원본의 크기 — `RetargetSourceScale`

원본을 키우거나 줄여 놓고 리타깃한다. 단위가 다르게 가져온 뼈대나, 큰 캐릭터의 움직임을 작은 원본으로 다룰 때 쓴다. 모든 step보다 먼저 듣고 차례가 없으므로 step이 아니라 `PoseRetarget`의 설정이다(RTD14).

| 설정 | 기본 | 뜻 |
|---|---|---|
| `scale` | 1 | 0.01–10000 |
| `pivot` | `Origin` | `Origin`, `Bone` |
| `pivotBone` | 빈 이름 | `Bone`일 때 중심으로 삼는 원본의 본. 비면 rig의 `rootBone` |
| `isPivotOnFloor` | 거짓 | 중심의 높이를 0으로 본다 |

원본의 모든 본의 자리를 `중심 + (자리 − 중심) · scale`로 바꾼다. 중심이 본이면 이번 프레임의 그 본이다. 원본의 리타깃 pose는 리타깃 pose에서의 그 본을 중심으로 한 번 바꿔 둔다. 회전은 그대로다. 유한하지 않거나 메시에 없는 본이면 크기를 바꾸지 않고 알린다.

UE의 `RetargetPoseOp`(리타깃 pose를 바꿔 끼우는 op)은 만들지 않는다. 프로필(5.2절)이 같은 일을 한다.
