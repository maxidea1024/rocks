# 2. 구간과 목표

## 2.1 구간 이벤트

구간은 길이가 있는 `ClipEvent`(AnimationRuntime 7.3절)이고, 설정 값에 `MotionWarpEventSettings`가 들어 있다. 이벤트의 `type`은 보지 않는다.

지금 `ClipEvent`에는 이름과 종류만 있고 값을 실을 자리가 없다. MW2에서 다음 필드를 더한다.

```cpp
// Animation/ClipEventSettings.h: 이벤트가 싣는 설정의 바탕이다(UE UAnimNotify·UAnimNotifyState의 속성).
ROCKS_STRUCT()
struct ClipEventSettings { ROCKS_GENERATED_BODY() };

// ClipEvent에 더하는 필드. 비어 있으면 설정이 없는 이벤트다.
ROCKS_PROPERTY(Edit, Category = "Anim Notify Event")
InstancedStruct<ClipEventSettings> settings;
```

- 값은 재생 자료에도 그대로 들어가고, 이벤트 처리기가 받는 `ClipEvent`에서 읽을 수 있다. Motion Warping 말고 다른 이벤트도 쓴다.
- `InstancedStruct`는 강한 참조를 담지 못한다. 에셋이 필요하면 `SoftObjectRef`를 쓴다.
- 모르는 형식의 설정이 든 이벤트를 읽으면 클립이나 컴포지션의 로드가 실패한다. 설정을 버리고 재생하면 목표에 닿지 않는 애니메이션이 조용히 나온다.

```cpp
ROCKS_STRUCT()
struct MotionWarpEventSettings : ClipEventSettings { /* 아래 표 */ };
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
| `addedTranslationEasing`, `addedTranslationCurve` | `Hermite`, 비어 있음 | 이동이 없는 애니메이션에 이동을 더할 때의 곡선 | `AddTranslationEasingFunc`, `AddTranslationEasingCurve` |
| `maxSpeedRatio` | 0 | 원래 이동 속도의 몇 배까지 허용하는지. 0은 제한 없음 | `MaxSpeedClampRatio` |
| `warpRotation` | 참 | 방향을 맞춘다 | `bWarpRotation` |
| `rotationType` | `Target` | `Target`은 목표의 방향, `Facing`은 목표를 바라보는 방향 | `RotationType` |
| `rotationMethod` | `Slerp` | 3.4절 | `RotationMethod` |
| `rotationTimeRatio` | 1 | 구간의 이 비율 안에 회전을 마친다. (0, 1] | `WarpRotationTimeMultiplier` |
| `maxRotationRate` | 0 | 회전 속도의 상한(도/초, 애니메이션 시간) | `WarpMaxRotationRate` |
| `rotationOffset` | 0 | 목표 방향에 더하는 회전 | `AdditionalRotationOffset` |
| `arriveAtAnimationEnd` | 거짓 | 구간의 끝이 아니라 애니메이션의 끝에서 목표에 닿게 한다 | `bSubtractRemainingRootMotion` |

기본 곡선 `Hermite`는 UE의 기본값(`UE::Anim::DefaultBlendOption` = `HermiteCubic`)과 같다.

**검증.** 다음은 편집기의 저장과 쿠킹에서 오류다: `target`이 비어 있음, `pointSource`가 `Bone`인데 `pointBone`이 비었거나 스켈레톤에 없음, `rotationTimeRatio`가 (0, 1] 밖, 음수이거나 유한하지 않은 값, `ConstantRate`나 `ClampedSlerp`인데 `maxRotationRate`가 0, 길이가 0인 이벤트. UE는 이름이 없을 때 편집기에 경고만 남기고, 실행하면 그 구간은 아무 일도 하지 않는다.

**클립 안의 구간.** 컴포지션이 쓰는 클립의 이벤트에도 구간을 둘 수 있다. 세그먼트의 시작, 배율, 반복을 적용한 자리가 구간이다. UE는 `bSearchForWindowsInAnimsWithinMontages`를 켜야 찾고 세그먼트의 배율과 반복을 넣지 않는다. Rocks는 `MotionWarpingComponent::usesClipWindows`(기본 거짓, UE와 같음)로 켜고, 위치는 이벤트를 뽑는 규칙(AnimationComposition 8.1절)과 같게 구한다. 첫 슬롯 트랙의 클립만 본다. root motion이 그 트랙에서만 나오기 때문이다.

## 2.2 목표

```cpp
ROCKS_STRUCT()
struct MotionWarpTarget {
    Name name;
    Vec3d location;            // World 공간(cm)
    Rotator<double> rotation;
    // 아래는 컴포넌트에서 만든 목표에만 쓴다.
    WeakObjectRef<SceneComponent> component;
    Name bone;                 // 본이나 소켓. 비어 있으면 컴포넌트의 자리
    bool follows = false;      // 참이면 쓸 때마다 컴포넌트의 지금 자리를 읽는다
    MotionWarpOffsetSpace offsetSpace = MotionWarpOffsetSpace::Target;
    Vec3d locationOffset;
    Rotator<double> rotationOffset;
};
```

목표는 이름으로 구별한다. 같은 이름을 다시 주면 바꾼다. 목표의 수는 32개까지다. 넘으면 `CapacityExceeded`다. 복제하는 배열이라 한도를 둔다.

`offsetSpace`가 위치 차이의 방향을 정한다.

| 값 | `locationOffset`의 축 | UE |
|---|---|---|
| `Target` | 목표(본이나 컴포넌트)의 축 | `TargetsForwardVector` |
| `TowardOwner` | x는 목표에서 주인 Actor를 향하는 방향, z는 위, y는 오른쪽 | `VectorFromTargetToOwner` |
| `World` | World의 축 | `WorldSpace` |

- `TowardOwner`의 방향은 목표를 만들 때 한 번 정하고 그대로 쓴다. 워핑하는 동안 주인이 목표로 다가가면 방향이 뒤집힐 수 있기 때문이다. UE는 y나 z 차이가 양수로 함께 있을 때만 앞 방향을 기억하고, x만 있으면 매번 다시 구한다. 음수 차이는 이 판정에서 빠진다.
- `TowardOwner`에서 주인이 목표와 수평으로 같은 자리면 방향이 없다. 목표의 앞 방향을 쓰고 Warning을 낸다.
- UE는 `WorldSpace`와 `VectorFromTargetToOwner`의 차이를 컴포넌트의 역변환으로 옮긴 뒤 본의 변환에 곱한다. 본의 방향이 컴포넌트와 다르면 차이가 엉뚱한 쪽을 향한다. Rocks는 World의 차이를 목표의 자리에 바로 더한다.
- 목표의 scale은 쓰지 않는다.

`follows`인 목표의 컴포넌트가 사라지면 마지막으로 읽은 자리를 쓴다. UE는 목표를 만들 때의 자리로 돌아간다. 구간 도중에 목표가 처음 자리로 튀지 않게 하기 위해서다. 없는 본이나 소켓이면 한 번 Warning을 내고 컴포넌트의 자리를 쓴다(UE와 같다).

움직이는 목표는 이번 프레임에 먼저 옮겨져 있어야 맞는다. `follows`인 목표가 있는 구간이 시작되면 목표의 컴포넌트가 이동 컴포넌트보다 먼저 Tick하도록 간선을 건다. 그 간선이 순환을 만들면 걸지 않고 한 번 Warning을 낸다(한 프레임 늦은 자리를 쓴다). UE는 사용자가 직접 걸어야 한다.

## 2.3 목표의 자리

구간의 끝에서 메시의 root가 있어야 할 자리 `G`를 구한다.

1. 목표의 자리 `T`를 읽는다(2.2절).
2. 기준점이 있으면, 구간 끝의 애니메이션에서 기준점에 대한 root의 상대 변환을 `T`에 적용한다. 예: 오른손이 손잡이에 닿아야 하면 `pointBone`이 오른손이고, 그 순간 손에서 root까지의 거리만큼 물러난 자리가 `G`다. 상대 변환은 구간을 시작할 때 한 번 구한다. 메시의 World scale을 곱한다. UE는 CVar(`a.MotionWarping.UseMeshScale`, 기본 꺼짐)를 켜야 곱한다.
3. `arriveAtAnimationEnd`면 구간이 끝난 뒤 남은 움직임을 빼, 그 움직임까지 마쳤을 때 2의 자리에 있게 한다. 회전도 함께 푼다. UE는 위치에서 지금 방향 기준의 이동만 빼므로 남은 움직임에 회전이 있으면 어긋난다. "애니메이션의 끝"은 구간이 있는 섹션에서 지금 연결을 따라간 끝이 아니라 컴포지션의 길이다(UE와 같다).

목표가 없으면 그 구간은 `Disabled`가 되고 애니메이션 그대로 움직인다. 구간 도중에 목표를 주면 그때부터 맞춘다. UE는 한 번 꺼진 구간을 다시 켜지 않는다.
