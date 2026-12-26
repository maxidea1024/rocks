# 4. 연결

## 4.1 접점

`World` 모듈에 interface 하나를 더한다. `IRootMotionProvider`와 짝이다.

```cpp
// World/Movement/IRootMotionModifier.h
struct RootMotionModifierContext {
    ObjectHandle provider;          // 움직임을 준 컴포넌트
    double deltaSeconds = 0.0;
    double translationScale = 1.0;  // Character::RootMotionTranslationScale
    Vec3d up;                       // 높이의 방향(World, 단위 벡터)
};

ROCKS_INTERFACE(NativeOnly)
class IRootMotionModifier {
public:
    // motion은 provider가 준 component 공간의 움직임이다. 고친 움직임을 돌려준다.
    virtual Transform3f ModifyRootMotion(const RootMotionModifierContext& context,
                                         const Transform3f& motion) noexcept = 0;
};

// World/Movement/RootMotionMove.h: Actor의 컴포넌트 목록에서 가장 앞의 IRootMotionModifier에 맡긴다.
// 없으면 motion에 translationScale만 적용한다.
Transform3f ModifyRootMotion(World& world, ObjectHandle actor,
                             const RootMotionModifierContext& context,
                             const Transform3f& motion) noexcept;
```

부르는 곳은 둘이다.

1. `CharacterMovementComponent::PrepareRootMotion`: `AdvanceRootMotion`이 움직임을 준 뒤, World 공간으로 바꾸기 전이다. UE `ProcessRootMotionPreConvertToWorld`와 같은 자리다.
2. `SkeletalMeshComponent::ApplyOwnRootMotion`: 메시가 Actor를 직접 옮기기 전이다(AnimationComposition 8.3.3절).

- 움직임을 버리는 경우(`DiscardRootMotion`)에는 부르지 않는다. 다음에 움직임을 쓸 때 재생 위치가 구간 안이면 그 자리에서 시작한다.
- `translationScale`은 구간 밖의 이동에만 곱한다. 구간 안에서는 목표까지의 거리가 이동을 정한다. UE도 구간 안에서는 애니메이션에서 다시 뽑은 값을 쓰므로 배율이 들어가지 않는다.
- 안에서 게임의 처리기를 부르므로(4.3절) 돌아온 뒤에 이동 컴포넌트와 Actor가 남아 있는지 다시 본다. `PrepareRootMotion`은 지금도 `AdvanceRootMotion` 뒤에 `HasValidData`를 본다.

## 4.2 재생에서 읽는 것

`MotionWarpingComponent`는 움직임이 어느 재생의 어느 범위에서 나왔는지 알아야 한다. 스켈레탈 메시 컴포넌트에 읽기 함수를 더한다. 이 API는 AnimationComposition 세션이 더한다.

```cpp
// AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h
struct AnimationCompositionRootMotionSource {
    AnimationCompositionHandle handle;
    const AnimationCompositionData* data = nullptr;
    const AnimationCompositionBinding* binding = nullptr;
    Span<const AnimationCompositionRange> ranges;   // 지나간 순서
    Transform3f motion;                             // 이 재생의 움직임(component 공간, 가중을 곱하지 않음)
};

// SkeletalMeshComponent: 마지막 AdvanceRootMotion이 돌려준 움직임에 든 재생들이다(시작한 순서).
Span<const AnimationCompositionRootMotionSource> RootMotionSources() const noexcept;
```

- 유효한 동안은 이 컴포넌트의 다음 진행이나 조작 함수까지다. 처리기를 부르기 전에 계산을 마친다.
- 컴포넌트가 스스로 진행해 갖고 있던 움직임(8.3.2절의 `keptRootMotion_`)을 돌려줄 때는 그 진행의 범위가 앞에 온다. 범위를 함께 갖고 있어야 한다.
- `rootMotionMode`가 `AnimationCompositionsOnly`면 재생들의 움직임을 이어 붙인 것이 전체 움직임이다. 재생마다 고쳐서 다시 이어 붙인다.
- `Everything`이면 여러 움직임을 가중으로 섞은 값이다. 구간을 지나는 재생이 있으면 그 재생을 고친 움직임이 전체를 대신하고, 없으면 섞은 값을 그대로 쓴다. UE와 같다. 애니메이션 그래프를 지나 나온 움직임도 이 경로다. 블렌드 인 중에 구간을 지나면 섞은 값에서 갑자기 바뀔 수 있으므로, 구간은 블렌드 인이 끝난 뒤에 두는 것이 좋다.
- 기준점이 본이면(2.3절) 타임라인의 한 순간에서 본 하나의 변환이 필요하다. 재생 자료, 연결, 타임라인 위치, 본 번호를 받아 첫 트랙의 클립에서 본과 조상만 계산하는 순수 함수가 필요하다. 겹친 레이어와 단일 클립은 넣지 않는다(UE도 첫 트랙만 본다).

## 4.3 컴포넌트

```cpp
// MotionWarping/MotionWarpingComponent.h
ROCKS_CLASS(ScriptType)
class MotionWarpingComponent : public Component, public IRootMotionModifier;
```

| 하는 일 | 함수 | UE |
|---|---|---|
| 목표를 주거나 바꾼다 | `SetTarget(MotionWarpTarget)`, `SetTargetTransform(name, location, rotation)`, `SetTargetComponent(name, component, options)` | `AddOrUpdateWarpTarget…` 다섯 |
| 목표를 없앤다 | `RemoveTarget(name)`, `RemoveAllTargets()` | `RemoveWarpTarget`, `RemoveAllWarpTargets` |
| 목표를 찾는다 | `FindTarget(name)`, `Targets()` | `FindWarpTarget`, `GetWarpTargets` |
| 지나는 구간을 본다 | `ActiveWindows()` | `GetModifiers` |
| 지나는 구간을 끈다 | `DisableActiveWindows()` | `DisableAllRootMotionModifiers` |
| 코드로 구간을 더한다 | `AddWindow(handle, start, end, settings)` | `AddModifier`, `AddRootMotionModifierSkewWarp` |

```cpp
// 사용 예: 담을 넘는다.
(void)warping.SetTargetTransform(ledgeName, ledge, facingWall);
auto vault = mesh.PlayAnimationComposition(vaultAsset);
```

- 이름이 비었거나 자리가 유한하지 않으면 `InvalidArgument`다. 없는 이름을 없애면 `NotFound`다.
- `SetTargetComponent`에 등록되지 않은 컴포넌트를 주면 `InvalidArgument`다.
- `AddWindow`로 더한 구간은 그 재생이 끝나면 없어진다. 재생이 없으면 `StaleHandle`이다.
- 컴포넌트 하나가 Actor의 모든 재생을 본다. 둘을 붙이면 목록의 앞 하나만 일하고, 뒤의 것은 등록할 때 Warning을 낸다.

알림은 셋이다. C++는 `Event`, Sparks는 같은 뜻의 이벤트로 받는다.

| 알림 | 언제 | UE |
|---|---|---|
| `beforeUpdate` | 구간을 찾기 전. 목표를 이번 진행에 맞춰 고칠 마지막 기회다. 지나가는 구간이 있는 진행에서만 낸다 | `OnPreUpdate` |
| `windowBegan` | 구간이 시작됨 | `OnWarpBegin` |
| `windowEnded` | 구간이 끝나거나 꺼짐. 까닭(끝에 닿음, 벗어남, 목표 없음, 게임이 끔)을 함께 준다 | `OnWarpEnd` |

`windowBegan`과 `windowEnded`는 계산을 마친 뒤에 한꺼번에 부른다. UE의 `OnWarpUpdate`는 두지 않는다. 매 프레임 할 일은 `beforeUpdate`에서 한다.

## 4.4 네트워크

- 목표의 목록을 서버가 다른 클라이언트의 화면용 캐릭터에 복제한다(UE `COND_SimulatedOnly`). 조종하는 클라이언트는 자기 목표를 스스로 준다. 서버와 다르게 주면 위치가 어긋나 교정이 일어난다. 게임이 같은 입력에서 같은 목표를 주어야 한다.
- 되감아 다시 계산할 때는 그 스텝의 범위, 목표, 구간 상태가 필요하다. `MotionWarpWindowState`와 목표의 자리를 예측 스텝의 상태에 넣는다. UE는 저장한 이동에서 재생 위치만 되돌리고 목표와 수정자의 상태는 지금 값을 쓴다.
- `follows`인 목표는 되감는 스텝에서 그때의 자리를 알 수 없다. 스텝마다 읽은 자리를 상태에 적어 두고 다시 쓴다.
- 이 절은 예측 이동(네트워킹 NW7)과 재생 동기화(NW20)의 구조가 정해진 뒤 MW6에서 확정한다.

## 4.5 디버그

| CVar | 뜻 | UE |
|---|---|---|
| `motion_warping.enabled` | 0이면 고치지 않는다 | `a.MotionWarping.Disable` |
| `motion_warping.debug_draw` | 1이면 고른 Actor, 2면 모두. 목표의 축과 이름, 원래 경로(빨강)와 고친 경로(초록), 남은 거리 | `a.MotionWarping.Debug`, `…Debug.Target` |
| `motion_warping.debug_draw_ms` | 경로를 남겨 두는 시간 | `a.MotionWarping.DrawDebugLifeTime` |

`motion_warping.enabled`는 서버와 클라이언트가 같아야 한다. 개발 빌드에만 있다.

## 4.6 AttributeBasedRootMotionComponent

애니메이션 그래프가 계산한 root의 움직임(본 0의 변환 속성 `RootMotionDelta`)을 캐릭터의 root motion으로 쓴다(UE 같은 이름). 그래프가 속도를 스스로 만드는 게임(motion matching 같은)에 쓴다.

- 메시가 pose를 계산한 뒤 속성을 읽고, 다음 이동에 넘긴다.
- `ApplyDelta`는 이동량을 그대로, `ApplyVelocity`는 속도로 바꿔 다음 프레임의 길이만큼 쓴다. 프레임 길이가 들쭉날쭉하면 `ApplyVelocity`가 매끄럽다.
- `ApplyDelta`는 다음 프레임의 시간에 앞 프레임의 이동량을 쓰는 것이다.
- `IRootMotionProvider`를 구현한다. 같은 Actor의 메시도 움직임을 주면 컴포넌트 목록의 앞이 이긴다.

애니메이션 그래프에 본 속성이 생긴 뒤 MW8에서 정한다.

## 4.7 시험

- 계산(MW1, World 없이): 이동과 회전이 구간의 끝에서 목표에 닿는지를 무작위 애니메이션, 무작위 자리, 여러 프레임 길이로 본다. 한 번에 지나기, 구간의 시작과 끝에 걸친 진행, 섹션 건너뛰기, 구간 안에서 자리 옮기기, 역재생, 반복. 목표가 직각이거나 뒤에 있는 경우, 이동이 0인 구간, 갔다가 돌아오는 구간, 회전 방법 넷과 속도 제한, 크기를 바꾼 메시, 기울어진 중력.
- 상태: 진행 도중의 상태를 복사해 되감고 다시 계산하면 비트까지 같다.
- UE 비교: `WarpTranslation`과 `WarpRotation`을 옮긴 시험용 함수와 견준다. 의도적으로 다르게 한 입력(3장)은 따로 적은 기대값을 쓴다.
- 접점(MW3): 구현이 없을 때 결과가 지금과 비트까지 같다. 수정자가 캐릭터를 없애거나 재생을 멈추는 경우.
- 컴포넌트(MW4): 캐릭터가 담 위, 문 앞, 움직이는 상대 앞에 닿는다. 벽에 막혔을 때 남은 거리를 나눠 움직인다. 움직이는 목표의 Tick 간선, 목표가 사라짐, 알림의 차례, Sparks 예제.
- 검증(MW2): 잘못된 설정마다 저장과 쿠킹이 거부된다. 모르는 설정 형식의 로드가 실패한다.
