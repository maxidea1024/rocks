# 1. 범위

## 1.1 하는 일

- `PoseRetarget` 에셋: 원본 rig와 대상 rig, 두 뼈대를 맞추는 리타깃 pose, 차례대로 도는 step의 목록을 담는다.
- 매 프레임: 원본 메시의 pose를 받아 대상 메시의 pose를 만든다. 애니메이션 그래프의 노드로 쓴다.
- 편집: 클립 여러 개를 대상 뼈대의 새 클립으로 만든다.

하지 않는 일:

- 뼈대의 모양이 같고 비율만 다른 메시는 이 기능이 필요 없다. 본마다의 이동 리타깃 방식(`BoneTranslationRetarget`)이 클립을 평가할 때 바로 처리하고 훨씬 싸다([AnimationRuntime 5장](../AnimationRuntime/05-ClipEvaluation.ko.md)).
- 본 이름이 같은 다른 스켈레톤의 클립을 그대로 재생하는 것(`compatibleSkeletons`)은 AnimationRuntime의 다음 단계가 정한다. 본 이름을 잇는 일이라 여기의 사슬과 겹치지 않는다.
- 얼굴과 커브로만 움직이는 부분은 커브 step(4.4절)이 이름을 바꿔 넘기는 것까지다.

## 1.2 UE 이름 대응

| UE | Rocks |
|---|---|
| `UIKRetargeter` | `PoseRetarget`(에셋) |
| `FIKRetargetProcessor` | `RetargetTemplate`(에셋마다), `RetargetBinding`(메시 짝마다), `RetargetRunner`(캐릭터마다) |
| `FIKRetargetPose` | `RetargetPose` |
| `FBoneChain`, `FRetargetDefinition` | `IkRigChain`, `IkRig::chains`와 `pelvisBone`과 `rootBone` |
| `FRetargetChainMapping` | `RetargetChainMap` |
| `FIKRetargetOpBase`와 설정 | `RetargetStep`(실행), `RetargetStepDefinition`(에셋에 적은 설정) |
| `FIKRetargetPelvisMotionOp` | `PelvisRetargetStep` |
| `FIKRetargetFKChainsOp` | `ChainRetargetStep` |
| `FIKRetargetRunIKRigOp` | `IkRetargetStep` |
| `RunIKRigOp`의 하위 op 여덟 | `RetargetGoalStep`(4.1절) |
| `FRetargetProfile`, `FRetargetOverrideSet` | `RetargetProfile` |
| `FAnimNode_RetargetPoseFromMesh` | 그래프 노드 `PoseRetarget` |
| `UIKRetargetBatchOperation` | `RetargetClips`(편집기 함수와 commandlet) |
| `UIKRetargeterController` | 편집기의 에셋 편집 함수(5장) |

## 1.3 결정

| 번호 | 정한 것 | 까닭 |
|---|---|---|
| RTD1 | 계산은 World도 에셋도 모르는 클래스다. 원본 pose를 주면 대상 pose를 돌려준다 | 화면 없이 시험한다. 게임, 편집기 미리 보기, 클립 만들기가 같은 것을 쓴다(IKD1과 같다) |
| RTD2 | 대상 pose는 `IkPose`로 다룬다. 본을 옮기면 자손이 늘 따라온다 | UE는 전체 pose를 배열로 두고 사슬 사이의 본, 사슬에 없는 자손을 따로 기억해 되맞춘다. 빠뜨리면 목이나 손가락이 떨어진다 |
| RTD3 | 층은 에셋마다, 메시 짝마다, 캐릭터마다 셋이다. 앞의 둘은 불변이고 함께 쓴다 | UE는 캐릭터마다 op을 모두 복사하고 매 프레임 설정을 다시 덮어쓴다 |
| RTD4 | 매 프레임 할당하지 않는다. 작업 메모리는 연결할 때 잡는다 | UE는 사슬마다, 프레임마다 배열을 만든다 |
| RTD5 | 못 쓰는 step과 사슬만 쉬고 까닭을 한 번 알린다 | IKD5와 같다 |
| RTD6 | 본 사슬, 골반, 루트는 `IkRig` 에셋에 적는다. 리타깃 pose는 `PoseRetarget`에 적는다 | UE와 같다. 사슬은 뼈대의 성질이라 rig 하나를 여러 리타깃이 쓰고, 맞추는 pose는 짝마다 다르다 |
| RTD7 | IK step은 자기 안에 목표를 고치는 step의 목록을 가진다 | UE는 평평한 목록에 부모 이름을 적어 부모가 없는 하위 op이 생길 수 있다. 목록으로 가지면 그런 상태가 없다 |
| RTD8 | 원본의 사슬을 대상의 부모에 옮겨 붙인 것은 회전과 뼈의 방향에만 쓴다. 자리를 쓰는 방식은 원본의 실제 자리를 쓴다 | 1.5절. UE는 옮겨 붙인 자리에 다시 비율을 곱한다 |
| RTD9 | 설정을 덮어쓰는 길은 프로필 하나다. 칸마다 덮어쓰고, 커브와 게임 값에 잇는 것도 프로필의 칸이다 | UE에는 통째로 바꾸는 profile과 칸마다 바꾸는 override set이 따로 있고 둘의 차례를 외워야 한다 |
| RTD10 | step의 값은 UE와 같은 뜻과 기본값을 쓴다 | UE에서 옮긴 리타깃이 같은 모습이어야 한다. 1.5절의 흠만 고친다 |
| RTD11 | 사슬의 짝은 에셋에 하나만 둔다. step은 짝마다의 설정만 가진다. 다른 짝이 필요한 step만 따로 적는다 | UE는 step마다 짝을 따로 가져, 하나를 고치면 다른 step을 잊는다 |

## 1.4 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| RTG1 | 모듈 `PoseRetarget`. 뼈대 짝, 리타깃 pose, 사슬, step의 틀, 골반(3.1절), 사슬(3.2–3.4절). World와 에셋 없이 시험한다 | IK3 |
| RTG2a | IK step과 목표를 만들고 섞고 옮기고 곱하는 step, 무기 step(4.1절, 4.2절) | RTG1 |
| RTG2b | 보폭, 발 고정, 바닥 step(4.2절) | RTG2a |
| RTG3 | 나머지 step(4.3절, 4.4절) | RTG1 |
| RTG4 | 에셋, `IkRig`의 사슬 필드, 검사, 사슬 짝 자동 맞추기, 프로필(5.1절, 5.2절) | RTG2, RTG3 |
| RTG5 | 그래프 노드, 원본 메시의 pose 받기, Sparks, 디버그 표시(5.3절) | RTG4, IK4 |
| RTG6 | 클립 만들기(5.4절) | RTG4 |
| RTG7 | 성능 측정(5.7절) | RTG5 |
| RTG8 | 편집기: 두 메시를 나란히 보고 pose 맞추기, 사슬과 rig 자동 만들기(5.5절) | RTG6, IK6 |
| RTG9 | UE `UIKRetargeter` 가져오기 | RTG4, IK7 |

## 1.5 UE에서 고친 것

읽으면서 찾은 것이다. 시험에 하나씩 넣는다. 4장의 step은 그 단계에서 코드를 읽으며 더한다.

| UE | 생기는 일 | Rocks |
|---|---|---|
| `MatchScaledChain`이 원본 사슬을 대상 길이에 맞출 때 원본/대상을 곱한다(대상/원본이어야 한다) | 길이가 다를수록 더 어긋난다. 두 배 긴 원본은 네 배가 된다 | 대상/원본을 곱한다 |
| `OneToOneReversed`에서 대상의 남는 앞쪽 본이 메시 기준 회전을 그대로 지킨다 | 골반이 돌아도 허리의 첫 본들은 앞을 본다 | 부모를 따라간다(리타깃 pose의 local) |
| 회전 방식 `None`이 대상의 부모가 아니라 원본의 부모를 따라 돈다 | 대상의 부모를 덜 돌렸으면 사슬이 부모와 어긋난다 | 대상의 부모를 따라간다 |
| 위치 방식 `GloballyScaled`와 `Absolute`가 대상의 부모에 옮겨 붙인 원본의 자리를 쓴다 | `GloballyScaled`는 움직인 거리에 비율이 두 번 곱해진다. `Absolute`는 원본의 자리가 아니다 | 원본의 실제 자리를 쓴다(RTD8) |
| 회전 방식이 `None`이면 위의 두 방식이 모든 본에 사슬 첫 본의 자리를 준다 | 사슬이 한 점에 모인다 | 사슬의 같은 비율에서 구한다 |
| 위치 방식 `OrientAndScale`의 방향 보정이 지금 회전을 곱했다가 바로 지워서, 언제나 기준 pose에서 잰 값이다 | 사슬이 돌면 뼈의 방향이 틀어진다 | 본이 돈 만큼 보정도 돌린다(3.3절) |
| `OrientAndScale`이 옮겨 붙이지 않은 원본의 방향에 대상의 부모를 더한다 | 두 부모가 다른 쪽을 보면 뼈가 옆으로 벌어진다 | 옮겨 붙인 방향을 쓴다 |
| pose에서 크기를 떼고 푼 뒤 local로 바꾼 다음 기준 크기를 다시 넣는다 | 기준 pose에 크기가 있는 본 아래에서, component 자리로 정한 본(골반과, 원본의 자리를 쓰는 위치 방식)에 크기가 두 번 곱해진다. 사슬의 길이와 비율은 크기 없이 잰다 | 크기를 가진 채로 자리를 맞추고 길이를 잰다(2.6절) |
| 길이가 0인 사슬은 모든 본의 비율이 0이다 | 원본의 첫 본만 본다 | 고르게 나눈다 |
| 비율로 원본의 본을 찾을 때, 길이가 0인 뼈(비틀림 본)는 앞뒤 본과 비율이 같아 뒤의 본을 본다 | 같은 뼈대끼리 옮겨도 그 본의 회전이 옆 본의 것이 된다 | 두 사슬의 비율이 모두 같으면 같은 번째 본을 본다. 가장 가까운 본을 찾을 때(`CopyLocal`, 늘이기)도 같다 |
| `OneToOneReversed`에서 남는 앞쪽 본의 `Absolute`와 `GloballyScaled` 자리는 원본의 리타깃 pose에 있는 첫 본의 자리다 | 움직이는 캐릭터의 본이 제자리에 남는다 | 리타깃 pose의 offset으로 부모를 따라간다 |
| `StretchNonUniformly`는 본이 하나인 대상 사슬의 본도 늘인다 | 사슬 밖의 뼈(부모에서 시작 본까지)가 늘어난다 | 시작 본은 늘이지 않는다 |
| `StretchNonUniformly`에서 원본 사슬의 끝에 길이가 0인 뼈가 있으면 그 뼈를 잰다 | 비율이 언제나 1이라 대상의 끝 뼈가 늘지 않는다 | 비율이 같은 본 가운데 앞의 것, 곧 길이가 있는 뼈를 잰다 |
| 골반의 높이가 0이면 1cm로 본다 | 비율이 수십 배가 되어 대상이 멀리 날아간다 | 비율 없이 움직인 거리만 옮기고 알린다(3.1절) |
| `IKChainsOp`이 목표를 새로 만들어 넣어, 부모 op이 사슬마다 적은 켜짐과 세기를 지운다 | IK를 끈 사슬이 다시 켜진다 | 목표의 켜짐과 세기는 그대로 둔다(4.2절) |
| 무기 op이 본의 크기를 정한 값으로 바꾼다 | 기준 pose에 크기가 있는 본은 그 크기를 잃는다. 무기 본이 `hand_attach` 아래에 있으면 크기가 두 번 곱해진다 | 기준 크기에 곱하고 부모부터 한다 |
| 무기 op의 세기를 0으로 내려도 `ik_hand_gun`이 왼손으로 간다 | 끄는 동안 무기의 IK 본이 다른 손으로 옮겨 간다 | 지금 자리와 세기로 섞는다 |
| 바닥 맞추기의 설명은 골반이 기준보다 높을 때도 다룬다고 하지만 코드는 낮을 때만 한다 | 설명대로 움직이지 않는다 | 코드대로 한다. 설명을 그렇게 적는다 |
| step의 설정을 바꾸면 매 프레임 통째로 복사하고, 다시 준비해야 하는 칸이면 프레임 도중에 다시 준비한다 | 끊기고, 발 고정 같은 기억이 사라진다 | 프로필마다 불변 사본을 만들어 둔다(5.2절) |
