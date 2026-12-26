# 1. 범위와 단계

## 1.1 하는 일

- 애니메이션 컴포지션(UE montage)에 구간을 놓고 목표 이름을 적는다. 게임은 재생하기 전이나 재생 중에 그 이름의 목표를 준다.
- 구간을 지나는 동안의 root motion을 고쳐, 구간이 끝날 때 캐릭터가 목표의 자리와 방향에 있게 한다.
- 목표는 고정된 자리이거나 움직이는 컴포넌트, 본, 소켓이다.
- 캐릭터가 아닌 Actor에서도 된다. 스켈레탈 메시가 Actor를 직접 움직이는 경로(AnimationComposition 8.3.3절)에도 같은 접점을 둔다. UE는 Character와 Mover만 지원한다.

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
| 같은 클래스의 실행 상태 | `MotionWarpWindowState` |
| `FMotionWarpingTarget` | `MotionWarpTarget` |
| `EWarpPointAnimProvider` | `MotionWarpPointSource` |
| `EMotionWarpRotationType`, `EMotionWarpRotationMethod` | `MotionWarpRotationType`, `MotionWarpRotationMethod` |
| `EWarpTargetLocationOffsetDirection` | `MotionWarpOffsetSpace` |
| `ERootMotionModifierState` | `MotionWarpWindowPhase` |
| `UMotionWarpingBaseAdapter`, `UMotionWarpingCharacterAdapter`, `ProcessRootMotionPreConvertToWorld` | `IRootMotionModifier`(4.1절) |
| `FMotionWarpingUpdateContext` | `AnimationCompositionRootMotionSource`(4.2절) |
| `UAttributeBasedRootMotionComponent` | `AttributeBasedRootMotionComponent` |
| `UMotionWarpingUtilities::GetMotionWarpingWindowsFromAnimation` | `CollectMotionWarpWindows` |

넣지 않는 것:

| UE | 까닭 |
|---|---|
| `RootMotionModifier_SimpleWarp` | UE에서 폐기됐다 |
| `EMotionWarpRotationType::OppositeDefault`, `OppositeFacing` | UE에서 폐기됐다. `rotationOffset`에 180도를 넣는다 |

나중으로 미루는 것(UE의 실험 기능, 1.3절의 MW9): `RootMotionModifier_PrecomputedWarp`, `RootMotionModifier_AdjustmentBlendWarp`(UE 편집기에서도 숨겨져 있다), `MotionWarpingSwitchOffCondition` 네 종류, 이동 경로 예측(`BeginTrajectoryPredictions`).

## 1.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MW1 | 계산(3장). World를 모르는 순수 함수와 상태 | — |
| MW2 | 구간 이벤트의 설정(2.1절): `ClipEvent`에 설정 값을 싣고 저장, 쿠킹, 검증 | 이벤트를 가진 `Animation` 모듈의 개정 |
| MW3 | 접점(4.1절, 4.2절): `IRootMotionModifier`, 캐릭터 이동과 메시가 스스로 옮기는 경로, 재생의 읽기 API | AnimationComposition 세션이 읽기 API를 더함 |
| MW4 | `MotionWarpingComponent`: 목표, 구간 찾기, 시작·진행·끝 알림, Sparks | MW1–MW3 |
| MW5 | 디버그 표시와 CVar(4.5절) | MW4 |
| MW6 | 네트워크(4.4절): 목표 복제, 예측에서 되감기 | MW4, 네트워킹 NW7·NW20 |
| MW7 | 편집기: 구간의 설정 편집, 미리 보기에 구간의 경로와 목표 그리기 | 컴포지션 편집기(ACM10) |
| MW8 | `AttributeBasedRootMotionComponent`(4.6절) | 애니메이션 그래프의 속성 |
| MW9 | 미룬 실험 기능(1.2절) | MW4. 착수할 때 UE 소스를 다시 본다 |

## 1.4 결정

| 번호 | 정한 것 | 까닭 |
|---|---|---|
| MWD1 | 별도 모듈 `MotionWarping`에 둔다. `Gameplay`와 `World`는 `IRootMotionModifier`만 안다 | 쓰지 않는 게임에 싣지 않는다. UE도 플러그인이다 |
| MWD2 | 구간은 이벤트에 실은 설정이다. 컴포지션에 구간 목록을 따로 두지 않는다 | 이벤트의 시간, 트랙, 섹션, 클립 반복 규칙을 그대로 쓴다. 앞으로 다른 이벤트도 자기 설정을 실을 수 있다 |
| MWD3 | 수정자를 클래스로 나누지 않고 설정 하나와 순수 함수로 둔다 | UE의 정식 수정자는 SkewWarp 하나다. 상태가 값이면 네트워크 예측이 복사해 되감을 수 있다. 실험 기능을 넣을 때 종류 필드를 더한다 |
| MWD4 | 이전 위치와 지금 위치 두 값이 아니라 지나간 범위의 목록으로 계산한다 | 섹션을 건너뛰면 범위가 여럿이다. 구간의 시작과 끝에서 조각을 나누면 프레임 길이가 달라도 결과가 거의 같다(3.1절) |
| MWD5 | 이동의 계산은 3.3절의 선형식이다 | UE의 배율과 기울임 행렬을 곱한 것과 같고, 목표가 직각 방향일 때 `tan`이 커지지 않는다 |
| MWD6 | 접점은 컴포넌트 interface다. 이동 컴포넌트의 delegate에 묶지 않는다 | `IRootMotionProvider`와 같은 방식이다. 컴포넌트를 등록하는 차례와 상관없고 끊어야 할 연결이 없다 |
| MWD7 | 회전 속도 제한은 가장 짧은 회전축으로 자른다 | UE는 yaw만 돌리고, 애니메이션에 회전이 있으면 그만큼 어긋난다(3.4절) |
