# 1. 범위와 단계

## 1.1 하는 일

- 애니메이션 컴포지션(UE montage)에 구간을 놓고 목표 이름을 적는다. 게임은 재생하기 전이나 재생 중에 그 이름의 목표를 준다.
- 구간을 지나는 동안의 root motion을 고쳐, 구간이 끝날 때 캐릭터가 목표의 자리와 방향에 있게 한다.
- 목표는 고정된 자리이거나 움직이는 컴포넌트, 본, 소켓이다.
- 캐릭터가 아닌 Actor에서도 된다. 스켈레탈 메시가 Actor를 직접 움직이는 경로(AnimationComposition 8.3.3절)에도 같은 접점을 둔다. UE가 기본으로 주는 것은 Character와 Mover이고, 다른 Actor는 `UMotionWarpingBaseAdapter`를 상속해 만든다.

하지 않는 일:

- pose를 고치지 않는다. 손과 발을 목표에 붙이는 것은 IK의 일이다(CR41).
- 단일 클립과 애니메이션 그래프에서 나온 움직임은 고치지 않는다. 구간은 컴포지션의 이벤트이거나 컴포지션이 쓰는 클립의 이벤트다. UE도 컴포지션 재생만 본다.
- 역재생하는 부분은 고치지 않는다. UE의 식도 역재생을 다루지 않는다.

## 1.2 UE 이름 대응

| UE | Rocks |
|---|---|
| `UMotionWarpingComponent` | `MotionWarpingComponent` |
| `UAnimNotifyState_MotionWarping` | `MotionWarpEventSettings`를 실은 구간 이벤트(2.1절) |
| `URootMotionModifier_Warp`, `URootMotionModifier_SkewWarp`의 설정 | `MotionWarpEventSettings` |
| `URootMotionModifier_Scale` | `RootMotionScaleEventSettings`(3.5절) |
| 같은 클래스의 실행 상태 | `MotionWarpWindowState` |
| `FMotionWarpingTarget` | `MotionWarpTarget` |
| 목표의 `bWarpingPaused`, `bRootMotionPaused` | `MotionWarpTargetMode`(2.2절) |
| `EWarpPointAnimProvider` | `MotionWarpPointSource` |
| `EMotionWarpRotationType`, `EMotionWarpRotationMethod` | `MotionWarpRotationType`, `MotionWarpRotationMethod` |
| `EWarpTargetLocationOffsetDirection` | `MotionWarpOffsetSpace` |
| `ERootMotionModifierState` | `MotionWarpWindowPhase` |
| `UMotionWarpingBaseAdapter`, `UMotionWarpingCharacterAdapter`, `ProcessRootMotionPreConvertToWorld` | `IRootMotionModifier`(4.1절) |
| `FMotionWarpingUpdateContext` | `AnimationCompositionRootMotionSource`(4.2절) |
| `UAttributeBasedRootMotionComponent` | `SkeletalMeshComponent::AttributeRootMotion`(4.6절, MWD16) |
| `UMotionWarpingUtilities::GetMotionWarpingWindowsFromAnimation` | `CollectMotionWarpWindows` |

넣지 않는 것:

| UE | 까닭 |
|---|---|
| `RootMotionModifier_SimpleWarp` | UE에서 폐기됐다 |
| `EMotionWarpRotationType::OppositeDefault`, `OppositeFacing` | UE에서 폐기됐다. `rotationOffset`에 180도를 넣는다 |
| 알림 클래스를 상속해 수정자를 바꿔 만드는 `AddRootMotionModifier` | 설정이 값이라 바꿔 만들 객체가 없다. `beforeUpdate`에서 목표를 고치거나 `AddWindow`로 구간을 더한다 |

UE의 실험 기능은 MW9에서 다룬다(1.3절). `MotionWarpingSwitchOffCondition` 네 종류는 목표의 규칙(MW9a), `RootMotionModifier_PrecomputedWarp`는 MW9b, 이동 경로 예측(`BeginTrajectoryPredictions`)은 MW9c다. `RootMotionModifier_Blueprintable`은 넣지 않는다. 움직임을 직접 고치는 게임은 `IRootMotionModifier`(4.1절)를 구현한다. `RootMotionModifier_AdjustmentBlendWarp`는 UE 편집기에서도 숨겨져 있어 넣지 않는다.

## 1.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MW1(구현) | 계산(3장). World를 모르는 순수 함수와 상태, 상태와 알림의 전이. 설정은 리플렉션이 없는 struct다 | — |
| MW2(구현) | 구간 이벤트의 설정(2.1절): MW1의 설정 struct 둘을 `ClipEventSettings`에서 상속한 리플렉션 형식으로 바꾸고, 검증과 구간 모으기를 더한다 | AnimationComposition 세션이 `ClipEvent::settings`를 더함 |
| MW3(구현) | 접점(4.1절, 4.2절): `IRootMotionModifier`, 캐릭터 이동과 메시가 스스로 옮기는 경로, 재생의 읽기 API | AnimationComposition 세션이 읽기 API를 더함 |
| MW4(구현) | `MotionWarpingComponent`: 목표, 구간 찾기, 시작·진행·끝 알림, Sparks | MW1–MW3 |
| MW5(구현, 비용은 재기 전) | 디버그 표시와 CVar(4.5절), 비용 재기(3.7절) | MW4 |
| MW6 | 네트워크(4.4절): 예측 스텝에서 계산하고 되감기 | MW4, 네트워킹 NW7·NW20 |
| MW7 | 편집기: 구간의 설정 편집, 미리 보기에 구간의 경로와 목표 그리기 | 컴포지션 편집기(ACM10) |
| MW8(구현) | 자세의 속성으로 움직이기(4.6절) | MW3, AnimationRuntime AR7 |
| MW9a | 목표의 규칙(2.4절) | MW4 |
| MW9b | 오차를 고치는 빠르기와 가는 쪽으로 몸 돌리기(3.8절, UE `PrecomputedWarp`) | MW9a |
| MW9c | 이동 경로 예측 | 경로를 쓰는 기능(모션 매칭)이 생긴 뒤 |

## 1.4 결정

| 번호 | 정한 것 | 까닭 |
|---|---|---|
| MWD1 | 별도 모듈 `MotionWarping`과 `MotionWarpingWorld`(MWD14)에 둔다. `Gameplay`와 `World`는 `IRootMotionModifier`만 안다 | 쓰지 않는 게임에 싣지 않는다. UE도 플러그인이다 |
| MWD2 | 구간은 이벤트에 실은 설정이다. 컴포지션에 구간 목록을 따로 두지 않는다 | 이벤트의 시간, 트랙, 섹션, 클립 반복 규칙을 그대로 쓴다. 앞으로 다른 이벤트도 자기 설정을 실을 수 있다 |
| MWD3 | 수정자를 클래스로 나누지 않고 설정 하나와 순수 함수로 둔다 | UE의 정식 수정자 가운데 목표에 맞추는 것은 SkewWarp 하나이고, 다른 하나(Scale)는 곱셈뿐이라 설정 형식을 따로 둔다. 상태가 값이면 네트워크 예측이 복사해 되감을 수 있다 |
| MWD4 | 이전 위치와 지금 위치 두 값이 아니라 지나간 범위의 목록으로 계산한다 | 섹션을 건너뛰면 범위가 여럿이다. 구간의 시작과 끝에서 조각을 나누면 프레임 길이가 달라도 결과가 거의 같다(3.1절) |
| MWD5 | 이동은 남은 오차의 일부를 조각마다 고친다(3.3절) | 보통의 구간에서 UE의 배율과 기울임 행렬을 곱한 것과 같다. 비율을 0과 1 사이로 자르므로 어떤 애니메이션과 목표에서도 오차가 커지지 않고, 마지막 조각에서 닿는다 |
| MWD6 | 접점은 컴포넌트 interface다. 이동 컴포넌트의 delegate에 묶지 않는다 | `IRootMotionProvider`와 같은 방식이다. 컴포넌트를 등록하는 차례와 상관없고 끊어야 할 연결이 없다 |
| MWD7 | 회전 속도 제한은 가장 짧은 회전축으로 자른다 | UE는 yaw만 돌리고, 애니메이션에 회전이 있으면 그만큼 어긋난다(3.4절) |
| MWD8 | 목표의 방향은 Actor의 방향이다. 메시의 상대 회전은 계산이 넣는다 | 게임은 캐릭터가 볼 방향을 안다. 메시가 캡슐에 대해 −90도 돌아 있는 것은 에셋의 사정이다(UE와 같다) |
| MWD9 | 재생이 끊긴 것은 컴포넌트의 Tick이 알아챈다 | 움직임이 없으면 접점이 불리지 않는다. 재생의 알림에 묶으면 처리기 안에서 다시 들어오는 경우를 따로 다뤄야 한다(4.3절) |
| MWD10 | 목표를 복제하지 않는다 | 관찰 클라이언트는 root motion을 이동에 쓰지 않고 보간한 위치를 따른다(네트워킹 9.15절). UE는 관찰 쪽도 root motion을 재생해서 복제한다 |
| MWD11 | 물러날 자리는 목표의 방향이 아니라 메시가 있게 될 방향으로 구한다 | 방향을 맞추지 않거나 다 돌지 못하는 구간에서도 손이 손잡이에 닿아야 한다. UE의 식은 기준점의 거리만큼까지 어긋난다(2.3절) |
| MWD12 | `Facing`은 목표가 아니라 설 자리를 바라본다 | 기준점이 옆에 있을 때 목표를 바라보면 다가갈수록 방향이 계속 돈다. 설 자리를 보면 곧게 간다(3.4절, UE도 설 자리를 본다) |
| MWD13 | 설정의 규칙은 이벤트의 검증이 보는 표에 등록한다. 어기면 쿠킹과 컴포지션의 로드가 실패하고, 저장은 된다 | `Animation`은 설정의 바탕만 알아 규칙을 직접 볼 수 없다. 만들다 만 에셋도 저장해야 한다(AnimationComposition ACD8) |
| MWD14 | 컴포넌트는 `MotionWarping`이 아니라 `MotionWarpingWorld` 모듈에 둔다 | `MotionWarping`이 `World`를 모르게 지켜야 예측 이동(4.4절)과 에셋 도구가 계산과 설정만 가져다 쓴다 |
| MWD15 | 고른 Actor만 그리는 단계를 CVar에 두지 않고 컴포넌트의 `Draw Warps`로 한다 | 게임의 World는 편집기에서 고른 Actor를 모른다. IK Rig의 `Draw Goals`와 같은 방식이다 |
| MWD16 | 속성으로 움직이는 기능은 컴포넌트가 아니라 `SkeletalMeshComponent`의 설정이다 | 메시가 이미 root motion을 준다. 컴포넌트로 두면 기준 공간, 새 자세인지, 어느 메시인지, 누가 이기는지를 따로 물어야 하고, 캐릭터가 아닌 Actor는 움직이지 못한다. UE의 컴포넌트와 이름이 다르다(4.6절) |
| MWD17 | 목표의 규칙은 객체가 아니라 값의 목록이다. 규칙 안은 AND, 규칙끼리는 OR다 | Sparks가 같은 값을 쓰고, 예측 이동이 같은 입력에서 같은 답을 낸다. 조건 객체를 겹치지 않아도 AND와 OR를 모두 쓴다 |
| MWD18 | 규칙의 `DisableWindow`는 목표를 없애지 않고 지나는 구간을 끈다 | 목표를 없애면 게임이 매 프레임 목표를 다시 줄 때 규칙도 없이 바로 다시 맞춘다. 구간을 끄면 UE처럼 그 구간은 끝까지 꺼져 있고 끝도 알린다(2.4절) |
| MWD19 | UE `PrecomputedWarp`를 새 구간 형식으로 두지 않고, 있던 구간의 빠르기(`MotionWarpPace`)로 넣는다 | 경로를 저장하지 않으므로 목표가 움직이거나 막혀도 바로잡고, 되감을 상태가 작다. 앞의 `addedTranslationEasing`, `addedTranslationCurve`, `rotationTimeRatio`는 이 빠르기의 특별한 경우라 없앤다(3.8절) |
