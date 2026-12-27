# 4. 나머지 step

UE의 설정과 기본값을 옮겨 적었다. RTG2와 RTG3을 시작할 때 코드를 읽어 계산을 자세히 쓰고 고칠 것을 1.5절에 더한다.

## 4.1 IK step — `IkRetargetStep`(RTG2)

대상의 `IkRig`를 돌려 손과 발을 원본의 자리에 맞는 곳으로 끈다. 사슬 step 뒤에 둔다.

한 프레임:

1. 목표가 있는 사슬마다 기본 목표를 만든다(아래). 나머지 목표는 대상의 본의 자리다.
2. 목표 step(4.2절)을 적은 차례대로 돌린다. 앞의 것이 고친 목표를 뒤의 것이 받는다.
3. `IkRigRunner`로 푼다. rig의 솔버와 설정은 에셋 그대로다.
4. 목표 step의 뒤처리를 부른다. 지금은 발끝 고정뿐이다.

기본 목표(UE `FRunIKRigChain::Run`): 원본의 사슬이 얼마나 펴졌는지를 대상의 사슬 길이로 옮긴다.

- `v = (S끝 − S시작) / |S0끝 − S0시작|`
- `자리 = 대상 사슬의 시작 본 − 골반이 고친 거리 · (1 − affectIk) + v · |T0끝 − T0시작|`
- `회전 = S끝회전 · S0끝회전⁻¹ · T0끝회전`

길이는 두 끝의 직선 거리다. 어느 쪽이든 1e-4cm 이하면 그 사슬만 쉰다. 사슬의 목표가 끝 본에 있지 않으면 돌기는 하지만 알린다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `rig` | 대상 rig | 다른 rig를 쓰고 싶을 때 |
| `chains[]` | 목표가 있는 사슬 모두 | 사슬마다 `isEnabled`, `positionAlpha` 1, `rotationAlpha` 1 |
| `chains[].overridesGoalAlpha` | 거짓 | 참이면 목표의 비율을 `goalPositionAlpha`, `goalRotationAlpha`로 바꾼다 |
| `goalSteps[]` | 없음 | 4.2절 |

IK step이 둘이면 목표는 따로다.

## 4.2 목표 step — `RetargetGoalStep`(RTG2)

| step | UE | 하는 일 | 주요 설정(기본) |
|---|---|---|---|
| `ChainGoalStep` | `IKChainsOp` | 기본 목표를 다시 만들며 원본의 자리와 섞고 옮긴다 | `blendToSource` 0, 위치 1, 회전 0, 축마다 1, `scaleVertical` 1, `extension` 1, 이동과 회전 offset |
| `BlendToSourceGoalStep` | `BlendToSourceOp` | 원본 끝 본의 자리와 회전으로 섞는다 | `blend` 0, 위치 1, 회전 0, `appliesPelvisOffset` 0 |
| `OffsetGoalStep` | `OffsetGoalsOp` | 메시의 축과 본의 축으로 옮기고 돌린다 | 모두 0, 세기 1 |
| `ScaleGoalStep` | `ScaleGoalsOp` | 수직, 수평, 사슬 방향으로 곱한다 | 모두 1 |
| `StrideWarpGoalStep` | `StrideWarpingOp` | 보폭을 넓히고, 발 사이를 벌리고, 벌린 만큼 발을 돌린다 | 방향: 목표들, 사슬, 루트 본 |
| `SpeedPlantGoalStep` | `SpeedPlantingOp` | 원본의 발 속도 커브가 느리면 발을 제자리에 고정한다 | `speedThreshold` 15cm/s, 스프링 세기 250 |
| `FloorGoalStep` | `FloorConstraintOp` | 바닥에 가까운 발을 원본의 높이에 맞춘다. 발바닥과 발끝이 바닥을 뚫지 않게 돌린다 | 8cm 위에서부터 20cm에 걸쳐 줄인다 |
| `WeaponGoalStep` | `WeaponGoalsOp` | 두 손의 목표를 무기의 본에 맞춘다 | 손과 무기의 본 이름 |

발 고정과 바닥 맞추기는 앞 프레임의 값을 기억한다. 기억은 `RetargetRunner`에 있고 `Forget()`이 지운다.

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
