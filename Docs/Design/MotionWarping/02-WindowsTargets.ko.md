# 2. 구간과 목표

## 2.1 구간 이벤트

구간은 길이가 있는 `ClipEvent`(AnimationRuntime 7.3절)이고, 설정 값에 `MotionWarpEventSettings`가 들어 있다. 이벤트의 `type`은 보지 않는다.

이벤트의 설정은 AnimationComposition 8.8절에 있다. `ClipEvent::settings`는 `InstancedStruct<ClipEventSettings>`이고, 기능을 가진 모듈이 바탕 struct에서 파생한 타입을 싣는다.

- 값은 재생 자료에도 그대로 들어가고, 이벤트 처리기가 받는 `ClipEvent`에서 읽을 수 있다. Motion Warping 말고 다른 이벤트도 쓴다.
- `InstancedStruct`는 강한 참조를 담지 못한다. 에셋이 필요하면 `SoftObjectRef`를 쓴다.
- `InstancedStruct`는 이동 전용이고 깊은 복사(`TryClone`)는 할당한다. 이벤트를 복사하는 곳(재생 자료 만들기, 임포트)이 모두 바뀐다. 처리기에는 복사하지 않고 참조를 넘긴다.
- 모르는 형식의 설정이 든 이벤트를 읽으면 클립이나 컴포지션의 로드가 실패한다. 설정을 버리고 재생하면 목표에 닿지 않는 애니메이션이 조용히 나온다.

```cpp
ROCKS_STRUCT()
struct MotionWarpEventSettings : ClipEventSettings { /* 아래 표 */ };

// 구간의 이동에 축마다 배율을 곱한다(3.5절 — UE URootMotionModifier_Scale).
ROCKS_STRUCT()
struct RootMotionScaleEventSettings : ClipEventSettings {
    Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
};
```

| 필드 | 기본값 | 뜻 | UE |
|---|---|---|---|
| `target` | None | 목표의 이름 | `WarpTargetName` |
| `pointSource` | `None` | 애니메이션 안의 기준점을 정하는 방법. `None`은 root, `Fixed`는 `pointTransform`, `Bone`은 `pointBone` | `WarpPointAnimProvider` |
| `pointTransform` | 항등 | 기준점(root 트랙과 같은 공간) | `WarpPointAnimTransform` |
| `pointBone` | None | 기준점으로 쓸 본 | `WarpPointAnimBoneName` |
| `warpTranslation` | 참 | 이동을 맞춘다 | `bWarpTranslation` |
| `ignoreHeight` | 참 | 높이는 애니메이션 그대로 둔다 | `bIgnoreZAxis` |
| `alignFeet` | 참 | 참이면 발(메시의 원점)을, 거짓이면 Actor의 높이를 목표에 맞춘다 | `bWarpToFeetLocation` |
| `translationPace` | `Automatic`, `Hermite`, 0–1 | 이동의 오차를 고치는 빠르기(3.8절). `Automatic`은 애니메이션의 움직임을 따라가고, 따라갈 수 없으면(3.3절) `easing`의 곡선을 쓴다. `Custom`이면 설정에 담은 `TangentCurve`의 값을 0과 1 사이로 잘라 쓴다 | `AddTranslationEasingFunc`, `AddTranslationEasingCurve`, `TranslationWarpingCurve` |
| `separatesSideways`, `sidewaysPace` | 거짓, 위와 같음 | 옆 방향의 빠르기를 따로 정한다(3.8절) | `bSeparateTranslationCurves`, `TranslationWarpingCurve_OutOfMovementDirection` |
| `maxSpeedRatio` | 0 | 원래 이동 속도의 몇 배까지 허용하는지. 0은 제한 없음 | `MaxSpeedClampRatio` |
| `warpRotation` | 참 | 방향을 맞춘다 | `bWarpRotation` |
| `rotationType` | `Target` | `Target`은 목표의 방향, `Facing`은 목표를 바라보는 방향 | `RotationType` |
| `rotationMethod` | `Slerp` | 3.4절 | `RotationMethod` |
| `rotationPace` | `Easing`, `Linear`, 0–1 | 회전의 오차를 고치는 빠르기(3.8절). `endRatio`는 맞추기 시작한 자리부터 구간의 끝까지에서 회전을 마칠 비율이다. `Slerp`와 `ClampedSlerp`만 쓴다 | `WarpRotationTimeMultiplier`, `RotationWarpingCurve` |
| `maxRotationRate` | 0 | 회전 속도의 상한(도/초, 애니메이션 시간) | `WarpMaxRotationRate` |
| `rotationOffset` | 0 | 목표 방향에 더하는 회전(World의 축) | `AdditionalRotationOffset` |
| `ignoresTilt` | 거짓 | Actor가 끝에서 볼 방향에서 기울기를 뺀다(3.8절) | `bForceTargetTransformUpright` |
| `turnsTowardMovement`, `turnSmoothingMs`, `maxTurnAngle` | 거짓, 100, 135 | 고친 이동이 가는 쪽으로 몸을 돌린다(3.8절) | `bEnableSteering`, `SmoothStiffness`·`SmoothDamping`, `AngleThreshold` |
| `arriveAtAnimationEnd` | 거짓 | 구간의 끝이 아니라 애니메이션의 움직임이 끝나는 자리에서 목표에 닿게 한다(2.3절) | `bSubtractRemainingRootMotion` |

기본 곡선 `Hermite`는 UE의 기본값(`UE::Anim::DefaultBlendOption` = `HermiteCubic`)과 같다. 커브는 에셋을 가리키지 않고 값으로 담는다. 재생하기 전에 누가 로드할지 정할 일이 없다. UE는 커브 에셋을 가리키고, `Custom`인데 비어 있으면 말없이 Linear를 쓴다.

이벤트의 발동 확률(`triggerChance`), LOD, 전용 서버 거르기는 구간에 쓰지 않는다. 서버와 클라이언트가 다르게 움직이게 되기 때문이다(UE와 같다).

**검증.** 다음은 오류다.

| 규칙 | 보는 때 |
|---|---|
| `target`이 비어 있음 | 늘 |
| 길이가 0인 이벤트 | 늘 |
| `pointSource`가 `Bone`인데 `pointBone`이 비어 있음 | 늘 |
| `pointSource`가 `Bone`인데 `pointBone`이 스켈레톤의 본과 가상 본에 없음 | 스켈레톤을 알 때 |
| `pointSource`가 `Fixed`인데 `pointTransform`이 유한하지 않거나 회전이 정규화되지 않음 | 늘 |
| 빠르기의 비율이 `0 ≤ startRatio ≤ endRatio ≤ 1`이 아님, 쓸 수 없는 빠르기의 조합(3.8절의 검증), `maxSpeedRatio`나 `maxRotationRate`가 음수이거나 유한하지 않음, `rotationOffset`이나 배율 구간의 `scale`이 유한하지 않음 | 늘 |
| `ConstantRate`나 `ClampedSlerp`인데 `maxRotationRate`가 0 | 방향을 맞출 때 |
| 빠르기의 `easing`이 `Custom`인데 커브에 키가 없거나 마지막 키의 값이 1이 아님(0.0001까지 받는다). 첫 키의 값이 1 이상임(구간에 들어서는 순간 거리를 다 옮긴다) | 그 빠르기를 쓸 때 |
| 열거형 필드의 값이 정해진 것이 아님 | 늘 |

- 규칙은 `RegisterClipEventSettingsRule`(AnimationComposition 8.8절)로 넣는다. 모듈이 시작할 때 넣고 끝날 때 뺀다. 에셋 도구가 이 모듈을 올리도록 `AssetTypeModules`에 넣었다.
- 컴포지션은 쿠킹과 로드가, 클립은 임포트와 쿠킹이 본다. 클립의 임포트는 본을 보지 않고, 쿠킹은 클립의 스켈레톤으로 본까지 본다. 저장은 막지 않는다. 만들다 만 에셋도 저장해야 하기 때문이다. 어긴 규칙의 문장은 쿠킹의 로그에 나온다. 리타깃한 클립과 컴포지션의 본이 새 스켈레톤에 없을 때도 그 자리에서 경고한다. 컴포지션 편집기의 문제 목록(ACM10)은 진단의 `settingsIssue`를 보여 준다.
- 배율 구간의 `scale`은 음수여도 된다. 그 축의 이동이 뒤집힌다(UE와 같다).
- UE는 이름이 없을 때 편집기에 경고만 남기고, 실행하면 그 구간은 아무 일도 하지 않는다.

다음은 틀린 설정이 아니어서 쿠킹이 막지 않는다. `FindMotionWarpWindowProblem`이 찾고, 컴포넌트가 재생의 움직임을 처음 볼 때 한 번 Warning을 낸다.

- 구간을 지나는 첫 트랙의 클립에 root motion이 켜져 있지 않다. 움직임을 옮길 것이 없어 아무 일도 하지 않는다.
- 움직임이 끝난 뒤에 구간이 끝난다. 목표에 닿지 않는다. 움직임이 끝나는 자리는 `FindMotionWarpMotionEnd`가 구한다. 자동 블렌드 아웃이 시작하는 타임라인 위치이고, 블렌드 아웃을 끄면 컴포지션의 길이다. 블렌드 시간은 실제 시간이라 재생 배율이 크면 앞당겨진다. 그래서 에셋만 보고 정할 수 없다. 섹션의 연결과 시간 늘이기는 보지 않는다.

**섹션의 경계.** 구간의 시작과 끝은 이벤트를 뽑는 규칙(AnimationComposition 8.1절)과 같은 허용 오차로 섹션의 시작에 맞춘다. 시작 + 길이의 반올림이 다음 섹션의 시작을 조금 넘으면, 그대로 두었을 때 끝에 닿지 못한 채 벗어난 것이 된다. 구간을 모을 때(`CollectMotionWarpWindows`) 한 번 맞춘다. 허용 오차보다 짧아서 두 끝이 같은 자리가 되는 구간은 맞추지 않는다. 컴포지션의 길이를 넘는 끝은 길이로 자른다. 넘은 채로 두면 끝에 닿지 않는다.

**클립 안의 구간.** 컴포지션이 쓰는 클립의 이벤트에도 구간을 둘 수 있다. 세그먼트의 시작, 배율, 반복을 적용한 자리가 구간이다. UE는 `bSearchForWindowsInAnimsWithinMontages`를 켜야 찾고 세그먼트의 배율과 반복을 넣지 않는다. Rocks는 `MotionWarpingComponent::usesClipWindows`(기본 거짓, UE와 같음)로 켜고, 위치는 이벤트를 뽑는 규칙(AnimationComposition 8.1절)과 같게 구한다. 첫 슬롯 트랙의 클립만 본다. root motion이 그 트랙에서만 나오기 때문이다. UE는 모든 슬롯 트랙의 클립을 훑는다. 세그먼트가 쓰는 범위 밖의 부분은 잘리고, 거꾸로 재생하는 세그먼트에서는 이벤트의 끝이 구간의 시작이 된다. 반복마다 구간이 하나씩 생긴다. 클립 시간이 놓이는 자리는 `FindAnimationCompositionSegmentPosition`이 이벤트를 뽑을 때와 같은 계산으로 구한다. 쓰는 범위에서 잘리고 남은 길이가 허용 오차 이하면 없는 구간이다. 범위의 바로 밖에서 끝나는 이벤트가 반올림 때문에 남으면, 그 짧은 동안 목표까지의 거리를 다 옮기기 때문이다.

## 2.2 목표

```cpp
// MotionWarpingWorld/MotionWarpTarget.h
struct MotionWarpTarget {
    Name name;
    Vec3d location;            // World 공간(cm)
    Rotator<double> rotation;  // Actor가 향할 방향
    MotionWarpTargetMode mode = MotionWarpTargetMode::Warp;
    // 아래는 컴포넌트에서 만든 목표에만 쓴다.
    WeakObjectRef<SceneComponent> component;
    Name bone;                 // 본이나 소켓. 비어 있으면 컴포넌트의 자리
    bool follows = false;      // 참이면 쓸 때마다 컴포넌트의 지금 자리를 읽는다
    MotionWarpOffsetSpace offsetSpace = MotionWarpOffsetSpace::Target;
    Vec3d locationOffset;
    Rotator<double> rotationOffset;
};
```

목표는 이름으로 구별한다. 같은 이름을 다시 주면 바꾼다.

방향은 메시가 아니라 Actor의 방향이다. 캐릭터의 메시가 캡슐에 대해 −90도 돌아 있어도 게임은 "벽을 보는 방향"을 그대로 준다.

`mode`는 구간을 지나는 동안 잠시 멈추는 데 쓴다.

| 값 | 뜻 | UE |
|---|---|---|
| `Warp` | 목표에 맞춘다 | 둘 다 거짓 |
| `KeepAnimation` | 애니메이션 그대로 움직인다. `Warp`로 돌리면 남은 구간에서 맞춘다 | `bWarpingPaused` |
| `Hold` | 구간이 맞추는 성분(이동, 회전)을 움직이지 않는다. 애니메이션은 계속 재생된다 | `bRootMotionPaused` |

`offsetSpace`가 위치 차이의 방향을 정한다.

| 값 | `locationOffset`의 축 | UE |
|---|---|---|
| `Target` | 목표(본이나 컴포넌트)의 축. `rotationOffset`도 언제나 이 축이다 | `TargetsForwardVector` |
| `TowardOwner` | x는 목표에서 주인 Actor의 자리를 향하는 방향(높이 차이도 넣는다), y는 위와 x에 직각, z는 x와 y에 직각 | `VectorFromTargetToOwner` |
| `World` | World의 축 | `WorldSpace` |

- `TowardOwner`의 방향은 목표를 줄 때 한 번 정하고 그대로 쓴다. 워핑하는 동안 주인이 목표로 다가가면 방향이 뒤집힐 수 있기 때문이다. 이 방향과 마지막으로 읽은 자리는 목표 struct가 아니라 컴포넌트가 따로 갖는다. UE는 y나 z 차이가 양수로 함께 있을 때만 앞 방향을 기억하고, x만 있으면 매번 다시 구한다. 음수 차이는 이 판정에서 빠진다.
- `TowardOwner`에서 주인이 목표와 수평으로 같은 자리면 y를 정할 수 없다. 목표의 축을 쓰고 Warning을 낸다. 0.01cm보다 가까우면 같은 자리로 본다.
- UE는 `WorldSpace`와 `VectorFromTargetToOwner`의 차이를 컴포넌트의 역변환으로 옮긴 뒤 본의 변환에 곱한다. 본의 방향이 컴포넌트와 다르면 차이가 엉뚱한 쪽을 향한다. Rocks는 World의 차이를 목표의 자리에 바로 더한다.
- 목표의 scale은 쓰지 않는다.

`follows`인 목표의 컴포넌트가 사라지면 마지막으로 읽은 자리를 쓴다. UE는 목표를 만들 때의 자리로 돌아간다. 구간 도중에 목표가 처음 자리로 튀지 않게 하기 위해서다. 없는 본이나 소켓이면 Warning을 내고 컴포넌트의 자리를 쓴다. UE는 읽을 때마다 경고하고, 여기서는 목표마다 한 번이다.

움직이는 목표는 이번 프레임에 먼저 옮겨져 있어야 맞는다. 그래서 `follows`인 목표를 줄 때, 목표를 옮기는 것이 이 Actor를 옮기는 것보다 먼저 Tick하도록 간선을 건다. 목표를 바꾸거나 없앨 때 뗀다. 목표를 다른 것에 옮겨 붙였을 수 있으므로 구간에 들어설 때도 다시 맞춘다. 새로 건 간선은 다음 Tick 단계부터 맞는다.

- 목표를 옮기는 것: 목표 컴포넌트에서 부착 부모로 올라가며, 그 컴포넌트를 `updatedComponent`로 갖는 `MovementComponent`를 찾는다. 목표가 본이면 스켈레탈 메시도 넣는다. 캡슐이나 정적 메시는 스스로 Tick하지 않으므로 직접 걸 수 없다. 그 컴포넌트가 Actor의 root면 root를 스스로 옮길 수 있는 스켈레탈 메시도 넣는다. 캐릭터처럼 이동 컴포넌트가 root motion을 가져가는 Actor(`ConsumesRootMotion`)는 이동 컴포넌트만 넣는다. 옮기는 것이 없으면(문, 고정된 소품) 간선도 없다.
- 이 Actor를 옮기는 것: 이동 컴포넌트, 없으면 스스로 옮기는 메시다.
- 순서는 다음 단계 경계부터 반영된다. 그래서 구간이 시작될 때가 아니라 목표를 줄 때 건다. 같은 프레임에 준 목표는 한 프레임 늦은 자리를 쓸 수 있다.
- 같은 Actor의 컴포넌트를 목표로 하거나 목표가 이 Actor에 붙어 있으면 걸지 않는다. 그 순서는 이동과 메시가 정한다. 목표를 옮기는 것이 이 Actor보다 뒤의 Tick 단계에 있어도 걸지 않는다. 걸면 이 Actor의 이동이 그 단계로 밀린다.
- 간선의 출처는 `TickEdgeSource::Target`이다(EngineRuntime 15.3절). 목표를 바꿀 때 프레임워크가 건 같은 간선을 떼지 않게 나눴다.
- 두 캐릭터가 서로를 목표로 하면 순환이라 뒤에 건 간선이 걸리지 않는다. 그쪽은 한 프레임 늦은 자리를 쓴다. 마지막 조각에서 어긋나는 것은 상대가 한 프레임에 움직인 만큼이다.

UE는 사용자가 직접 걸어야 한다.

## 2.3 목표의 자리

구간의 끝에서 메시 컴포넌트가 있어야 할 World 자리 `G`를 구한다. 기호는 3.2절에 있다.

```
P = (구간 끝의 root)⁻¹ × (구간 끝의 기준점)      root에서 본 기준점
M = 구간이 끝난 뒤 남은 움직임
E = 구간의 끝에서 메시가 있게 될 방향            A = E × M의 회전
G = 목표의 자리 − A(scale · P의 자리) − E(scale · M의 이동)
```

`E`는 목표의 방향이 아니라 **메시가 실제로 있게 될 방향**이다. 방향을 맞추지 않는 구간, 목표를 바라보는 구간, `rotationOffset`이 있는 구간, 속도 제한 때문에 다 돌지 못하는 구간에서도 기준점이 목표에 놓인다. 구하는 법은 3.4절에 있다. UE는 언제나 목표의 방향으로 물러날 자리를 구해서, 이런 구간에서는 기준점의 거리만큼까지 어긋난다.

1. 기준점이 없으면 `P`는 항등이고 root가 목표에 놓인다.
2. 기준점이 있으면 `P`만큼 물러난다. 예: 오른손이 손잡이에 닿아야 하면 `pointBone`이 오른손이고, 그 순간 root에서 손까지의 거리만큼 떨어진 자리가 `G`다. 기준점이 메시의 앞(보통 y) 60cm이고 목표의 yaw가 0이면 Actor는 목표의 60cm 뒤(−x)에 선다. `P`는 구간을 시작할 때 한 번 구한다. 메시의 World scale은 메시의 축에서 곱하므로 축마다 다른 scale에서도 맞다. UE는 CVar(`a.MotionWarping.UseMeshScale`, 기본 꺼짐)를 켜야 곱한다.
3. `arriveAtAnimationEnd`가 아니면 `M`은 항등이다. 켜면 구간 뒤의 움직임까지 마쳤을 때 목표에 있게 한다. 기준점은 구간의 끝의 자세에서 잰 것이고, 움직임까지 마친 방향 `A`로 놓는다. 구간 뒤의 이동에는 이동 배율(`translationScale`)도 곱해지므로 `M`에도 곱한다. "움직임의 끝"은 컴포지션의 길이가 아니라 자동 블렌드 아웃이 시작하는 자리다. 블렌드 아웃을 시작하면 그 재생의 root motion은 쓰이지 않기 때문이다. 섹션의 연결은 보지 않는다. UE는 컴포지션의 길이까지 빼고, 실제로는 블렌드 아웃에서 움직임이 멈추므로 그만큼 어긋난다. 축마다 다른 scale에서는 도는 움직임의 길이가 프레임을 나눈 수에 따라 달라지므로 구간 뒤에서 조금 어긋난다.

`alignFeet`가 거짓이면 `A`의 방향으로 섰을 때 메시와 Actor의 높이 차이를 `G`의 높이에 더한다.

계산은 마지막으로 구한 `G`와 `E`를 `MotionWarpStep::goal`에 적는다. 높이를 맞추지 않는 구간에서도 높이가 들어 있다. 컴포넌트가 경고(4.1절)와 디버그 표시(4.5절)에 쓴다.

목표가 없으면 그 구간은 `NoTarget`이 되고 애니메이션 그대로 움직인다. 구간 도중에 목표를 주면 그때부터 맞춘다. UE는 한 번 꺼진 구간을 다시 켜지 않는다.

## 2.4 목표의 규칙

게임이 정한 조건이 맞으면 목표를 그만 따라가거나, 구간을 끄거나, 잠시 멈춘다(MW9a, UE의 `MotionWarpingSwitchOffCondition`). 예: 잡기 동작의 상대가 3m 넘게 달아나면 따라가지 않는다. C++ 게임은 `beforeUpdate`에서 스스로 재고 목표를 고쳐도 된다. Sparks에는 그 알림이 없으므로(4.3절) 규칙이 필요하다.

```cpp
// MotionWarpingWorld/MotionWarpCondition.h
struct MotionWarpCondition {
    MotionWarpMeasure measure = MotionWarpMeasure::Distance;
    MotionWarpComparison comparison = MotionWarpComparison::Greater;
    double value = 0.0;                      // cm 또는 도
    double margin = 0.0;                     // 풀릴 때 더 지나야 하는 양
    bool measuresComponent = false;          // 거짓이면 목표의 자리를 잰다
    WeakObjectRef<SceneComponent> component;
};

// 사용 예: 상대가 3m 넘게 달아나면 그 자리까지만 간다.
MotionWarpCondition far;
far.measuresComponent = true;
far.component = opponentRoot;
far.value = 300.0;
warping.RemoveTargetRules(names.opponent);   // 앞 상대에게 단 규칙
auto added = warping.AddTargetRule(names.opponent, MotionWarpRuleEffect::StopFollowing,
                                   Span<const MotionWarpCondition>(&far, 1));
```

| `measure` | 재는 것 |
|---|---|
| `Distance`, `HorizontalDistance`, `Height` | Actor의 자리에서 재는 자리까지의 거리. 위의 방향은 `RootMotionModifierContext::up`이다. `Height`는 절댓값이다 |
| `Angle`, `HorizontalAngle` | Actor의 앞 방향과 재는 자리를 향하는 방향 사이의 각(0–180도). 수평이면 두 방향에서 위의 성분을 뺀다. 거리(수평이면 수평 거리)가 1cm보다 짧거나 앞 방향이 바로 위면 맞지 않은 것으로 본다 |

Actor의 자리는 root의 자리다. 캐릭터는 캡슐의 중심이라 바닥의 목표와는 캡슐의 절반만큼 높이가 다르다. 바닥의 목표에는 `HorizontalDistance`를 쓴다. 목표의 자리는 `locationOffset`을 더한 것이다. 상대와의 거리를 재려면 예처럼 상대의 컴포넌트를 준다. `value`와 같으면 맞지 않은 것이다.

| `effect` | 맞으면 | UE |
|---|---|---|
| `StopFollowing` | 따라가는 목표를 이번에 읽은 자리에 고정한다(`follows`를 끈다). 게임이 목표를 다시 줄 때까지 그대로다 | `CancelFollow` |
| `DisableWindow` | 그 목표를 쓰는 지나는 구간을 끈다. 구간을 벗어날 때까지 다시 켜지지 않고 `windowEnded`(게임이 끔)가 나온다. 목표와 규칙은 남아서 다음 구간에도 쓴다 | `CancelWarping`(목표와 규칙을 없앤다) |
| `KeepAnimation`, `Hold` | 맞는 동안 목표의 `mode`가 그 값인 것처럼 계산한다(2.2절) | `PauseWarping`, `PauseRootMotion` |

- 한 규칙의 조건은 모두 맞아야 하고, 한 목표의 규칙이 여럿이면 저마다 적용한다. 그래서 AND와 OR를 모두 쓸 수 있다. UE는 조건 둘을 묶는 객체(`CompositeCondition`)를 겹쳐 쓴다.
- 이번 진행이 지나는, 끄지 않은 구간이 쓰는 목표만 본다. 때는 `beforeUpdate` 뒤 움직임을 계산하기 전이고, 재는 자리는 이번 움직임을 쓰기 전의 Actor다. 목표마다 한 번만 보므로 여러 구간이나 재생이 같은 목표를 써도 같은 답을 쓴다. 목표가 없으면 보지 않는다. `Everything`에서 전체를 대신하지 않는 재생의 구간도 보지 않는다. UE는 구간 밖의 목표에도 적용해서, 아직 시작하지 않은 구간의 목표가 없어진다.
- 멈춤이 풀리면 구간은 남은 부분에서 다시 맞추기 시작한다. 문턱에서 맞았다 풀렸다 하면 매번 다시 시작해서 움직임이 구간의 끝으로 몰린다. `margin`을 주면 맞은 규칙은 값이 `margin`만큼 되돌아간 뒤에야 풀린다. 예: `Greater`, 300, `margin` 20이면 300을 넘을 때 멈추고 280 이하에서 풀린다. `margin`은 바로 앞 진행에서 맞았을 때만 쓴다. 구간에 새로 들어서는 진행과, 규칙을 보지 않은 진행(맞추기를 끔, 다른 재생이 전체를 대신함) 바로 뒤에는 쓰지 않는다.
- 재생의 자리를 옮기거나 섹션을 반복해서 벗어난 구간에 다시 들어서면 새로 들어서는 것이다. `DisableWindow`가 맞는 동안 들어서는 구간은 시작도 끝도 알리지 않고 꺼진 채로 지난다. 한 진행에서 구간을 마치고 다시 들어서도 규칙은 한 번만 보고, 그 답을 두 번 모두 쓴다.
- `KeepAnimation`과 `Hold`가 함께 맞으면 `Hold`다. 목표의 `mode`는 바꾸지 않고 둘 가운데 더 멈추는 쪽을 쓴다. UE는 조건이 있는 목표의 멈춤 값을 매번 덮어써서 게임이 준 값이 사라진다.
- 조건의 컴포넌트가 사라졌으면 그 규칙은 맞지 않은 것으로 본다(UE와 같다). 그 컴포넌트에는 Tick 순서를 걸지 않으므로 한 프레임 늦은 자리일 수 있다. 액터를 다시 만들면 목표의 컴포넌트처럼 새 것을 가리키게 바꾼다.
- `StopFollowing`은 조건이 다른 컴포넌트를 재더라도 목표의 자리에 고정한다. UE는 목표를 그 Actor의 자리로 옮기고, 목표 자신을 잰 조건이면 목표를 만들 때의 자리로 되돌린다.
- UE는 Actor가 재는 자리에 있으면 각을 90도로 본다. 여기서는 방향을 알 수 없으므로 맞지 않은 것으로 본다. 각은 작은 각에서도 정확하게 `atan2`로 구한다.

| 함수(컴포넌트) | 하는 일 |
|---|---|
| `AddTargetRule(target, effect, conditions)` | 규칙을 더한다. 목표보다 먼저 더해도 되고, 똑같은 규칙이 이미 있으면 그대로 둔다 |
| `RemoveTargetRules(target)` | 그 목표의 규칙을 모두 없앤다. 없어도 된다 |

`AddTargetRule`은 다음이면 `InvalidArgument`이고 앞의 규칙이 남는다: 이름이나 조건이 비었다. `value`나 `margin`이 유한하지 않거나 음수이거나, 각인데 180을 넘는다. 맞은 뒤 풀릴 수 없는 `margin`이다(`Greater`는 `margin`이 0이 아니면 `value`보다 작아야 하고, 각의 `Less`는 `value + margin`이 180보다 작아야 한다). `measuresComponent`인데 컴포넌트가 없거나 등록되지 않았다. 거짓인데 컴포넌트를 줬다.

같은 이름의 목표를 다시 줘도 규칙은 남는다. 그래서 상대를 바꿀 때는 예처럼 먼저 지운다. `RemoveTarget`과 `RemoveAllTargets`는 규칙도 없앤다(UE와 같다). `RemoveTarget`은 목표와 규칙이 둘 다 없을 때만 `NotFound`다.

재기와 판정은 `MotionWarping`의 순수 함수(`MeasureMotionWarp`, `MeetsMotionWarpThreshold`, `MotionWarpRuleOutcome`)다. 예측 이동도 같은 함수를 쓴다(4.4절). UE의 `BlueprintableCondition`은 두지 않는다. 직접 재는 게임은 목표를 고치면 된다.
