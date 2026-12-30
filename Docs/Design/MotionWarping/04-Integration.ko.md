# 4. 연결

## 4.1 접점

`World` 모듈에 interface 하나를 더한다. `IRootMotionProvider`와 짝이다.

```cpp
// World/Movement/RootMotionModifierContext.h
struct RootMotionModifierContext {
    ObjectHandle provider;          // 움직임을 준 컴포넌트
    double deltaSeconds = 0.0;
    double translationScale = 1.0;  // Character::RootMotionTranslationScale
    Vec3d up;                       // 높이의 방향(World, 단위 벡터)
    bool appliesHeight = true;      // 거짓이면 이 이동은 높이 방향의 움직임을 쓰지 않는다
};

// World/Movement/IRootMotionModifier.h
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

- 움직임이 없으면(재생이 끊기거나 블렌드 아웃을 시작함) 부르지 않는다. 움직임을 버리는 경우(`DiscardRootMotion`)와 서버가 옮기는 메시(`IsMovedByServer`), 옮길 수 없는(`Movable`이 아닌) root, 물리가 움직이는 root에서도 부르지 않는다. 구간의 끝은 컴포넌트의 Tick이 알아챈다(4.3절). 버리던 움직임을 다시 쓸 때 재생 위치가 같은 구간 안이면 이어 간다.
- 등록되지 않았거나 꺼진 수정자는 건너뛰고 목록의 다음 것을 찾는다.
- `translationScale`은 이동을 목표에 맞춘 조각에만 곱하지 않는다. 그 조각에서는 목표까지의 거리가 이동을 정한다. 회전만 맞추는 구간, 목표가 없는 구간, 구간 밖의 이동에는 곱한다. UE도 그렇다.
- 안에서 게임의 처리기를 부르므로(4.3절) 돌아온 뒤에 이동 컴포넌트와 Actor가 남아 있는지 다시 본다. `PrepareRootMotion`은 지금도 `AdvanceRootMotion` 뒤에 `HasValidData`를 본다. 메시가 스스로 옮기는 경로는 `HasWorld`와 `IsRegistered`, 파괴하는 중인지를 다시 보고, Actor의 root를 다시 찾아 옮겨도 되는지 확인한다. 수정자를 찾을 때는 Actor를 빌리지만 부를 때는 놓는다.
- 처리기가 이동을 멈추게 하면(모드를 `None`으로 바꿈, 물리가 root를 움직이게 함) 그 움직임을 버린다. `AdvanceRootMotion`이 부른 처리기도 같다.

**이동 모드.** 고친 움직임을 이동 컴포넌트가 다 쓰는 것은 아니다.

| 경로 | 수평 이동과 회전 | 높이 |
|---|---|---|
| 걷기(`Walking`, `NavWalking`) | 쓴다 | 버린다. 바닥을 따라간다 |
| 떨어짐(`Falling`) | 쓴다 | 버린다. 중력 방향의 속도를 지킨다 |
| 날기, 헤엄(`Flying`, `Swimming`) | 쓴다 | 쓴다 |
| 게임이 정한 모드(`Custom`) | 쓴다 | 쓴다. 속도에 넣어 준다 |
| 메시가 스스로 옮김 | 쓴다 | 쓴다 |

담 넘기처럼 높이를 맞추는 동작은 재생하는 동안 `Flying`으로 바꾼다(UE와 같다). 모드는 재생하기 전에 바꾼다. `appliesHeight`는 수정자를 부르기 전의 모드로 정하므로 `beforeUpdate`에서 바꾸면 높이는 다음 진행부터 맞는다. `appliesHeight`가 거짓이면 계산은 모든 구간을 `ignoreHeight`로 다룬다. 맞춰도 버려지는 높이가 이동을 나누는 비율에 섞이지 않게 하기 위해서다. `ignoreHeight`가 거짓인 구간을 이런 이동으로 끝까지 지났고 `MotionWarpStep::goal`의 높이와 메시의 높이가 1cm 넘게 다르면 구간마다 한 번 Warning을 낸다.

## 4.2 재생에서 읽는 것

`MotionWarpingComponent`는 움직임이 어느 재생의 어느 범위에서 나왔는지 알아야 한다. 스켈레탈 메시 컴포넌트에 읽기 함수를 더한다. 이 API는 AnimationComposition 세션이 더한다(AnimationComposition 8.6–8.8절, ACM12).

```cpp
// AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h
struct AnimationCompositionRootMotionSource {
    AnimationCompositionHandle handle;
    SharedRef<const AnimationCompositionData> data;         // 소유 참조
    SharedRef<const AnimationCompositionBinding> binding;
    Span<const AnimationCompositionRange> ranges;   // 지나간 순서
    bool isActive = true;                           // 거짓이면 블렌드 아웃 중이다
    Transform3f motion;                             // 이 재생의 움직임(component 공간, 가중을 곱하지 않음)
};

// SkeletalMeshComponent: 마지막 AdvanceRootMotion이 돌려준 움직임에 든 재생들이다. 진행한 차례이고,
// 한 진행 안에서는 시작한 차례다.
Span<const AnimationCompositionRootMotionSource> RootMotionSources() const noexcept;
```

- 같은 목록을 두 번 반영하지 않도록 메시가 번호를 준다. `RootMotionSourcesSerial()`은 목록을 내놓을 때마다 바뀌고, `HasPendingRootMotion()`은 스스로 진행한 움직임을 이동이 아직 가져가지 않았는지다(AnimationComposition 8.6절).
- 목록과 `ranges`는 이 컴포넌트의 다음 진행까지만 유효하다. 재생을 멈추거나 새로 시작하는 것으로는 바뀌지 않는다. 자료와 연결은 소유 참조라 재생이 지워져도 남는다. `MotionWarpingComponent`는 처리기를 부르기 전에 목록을 자기 버퍼로 옮긴다.
- 한 번의 진행이 조각 여럿으로 나뉘어도 범위를 모두 담는다. 블렌드 아웃을 시작한 뒤의 범위처럼 움직임을 내지 않은 부분은 뺀다. `ranges`에서 다시 뽑은 움직임이 `motion`과 같아야 한다.
- 컴포넌트가 스스로 진행해 갖고 있던 움직임(8.3.2절의 `keptRootMotion_`)을 돌려줄 때는 그 진행의 항목이 앞에 온다. 그래서 같은 재생이 두 번 나올 수 있다. 재생이 둘이면 앞 진행의 A와 B, 이번 진행의 A와 B 차례다. 구간의 상태는 항목이 아니라 `handle`로 잇고, 항목은 목록의 차례대로 고친다. 재생마다 합치면 이어 붙이는 차례가 바뀌어 회전이 있을 때 결과가 달라진다.
- 이번 진행의 이동이 0이어도 root motion이 켜진 재생이면 항목이 있다. 구간이 제자리 동작에서 끝날 때 남은 거리를 그 범위에서 옮긴다.
- `rootMotionMode`가 `AnimationCompositionsOnly`면 재생들의 움직임을 이어 붙인 것이 전체 움직임이다. 재생마다 고쳐서 다시 이어 붙인다.
- `Everything`이면 여러 움직임을 가중으로 섞은 값이다. 구간을 지나는 활성 재생이 있으면 그 재생을 고친 움직임이 전체를 대신하고, 없으면 섞은 값을 그대로 쓴다. 그 구간이 움직임을 바꾸지 않으면(목표가 없음, 목표의 모드가 `KeepAnimation`) 이때도 섞은 값을 그대로 쓴다. 목표를 주지 않은 구간이 블렌딩을 없애면 안 되기 때문이다. 그런 재생이 여럿이면 가장 늦게 시작한 것을 쓴다. 레이어가 root를 덮지 않아 몫이 0인 재생도 구간을 지나면 쓴다. 다만 메시가 내놓은 움직임이 있어야 한다. 섞을 움직임이 하나도 없으면 메시는 아무것도 내놓지 않고 구간도 지나지 않는다. 구간을 둔 것은 그 움직임으로 목표에 닿으라는 뜻이고, UE도 슬롯을 보지 않는다. 블렌드 아웃 중인 재생은 보지 않는다. UE도 멈춘 montage는 보지 않는다. 애니메이션 그래프를 지나 나온 움직임도 이 경로다. 블렌드 인 중에 구간을 지나면 섞은 값에서 갑자기 바뀔 수 있으므로, 구간은 블렌드 인이 끝난 뒤에 두는 것이 좋다.
- `AnimationCompositionsOnly`에서 재생이 둘 이상이면, 뒤의 재생은 앞의 재생이 옮긴 만큼을 더한 자리에서 계산한다. 이 자리는 충돌을 모른다.
- 계산이 보는 애니메이션은 `MotionWarpCompositionAnimation`(`MotionWarping` 모듈)이 재생 자료와 연결에서 만든다. `World`를 모르므로 예측 이동도 쓴다. `rootMotion.forceRootLock`인 클립은 자세의 root가 고정되어 있고, 가산 클립은 움직임에 기준 자세의 root가 들어 있지 않다. 이런 클립은 본을 root에서 본 자리로 바꿔 움직인 root에 다시 놓는다.
- 메시를 바꾼 프레임처럼 연결의 본 수가 지금 메시와 다르면 그 재생은 고치지 않는다.
- 기준점이 본이면(2.3절) 타임라인의 한 순간에서 본 하나의 변환이 필요하다. `ExtractAnimationCompositionBoneTransform`(AnimationComposition 8.7절)이 재생 자료, 연결, 타임라인 위치, 본 번호를 받아 첫 트랙의 클립에서 본과 조상만 계산한다. 작업 버퍼(`AnimationCompositionBoneScratch`)는 컴포넌트가 하나를 계속 쓴다. 겹친 레이어와 단일 클립은 넣지 않는다(UE도 첫 트랙만 본다). 구간의 끝에서 읽으므로 `atSectionEnd`에 참을 준다. 시간이 섹션이나 세그먼트의 경계면 그 바로 앞의 자세가 나온다. root를 고정하지 않은 자세이고, 기준 자세의 root 회전이 들어 있다. 계산에 넘기는 `RootTransform`은 메시가 따라가는 변환이라 기준 자세의 root 회전을 뺀다(`애니메이션의 root × 기준 자세의 root⁻¹`). 둘을 섞으면 root 본이 돌아 있는 스켈레톤에서 기준점이 엉뚱한 쪽에 놓인다.

## 4.3 컴포넌트

```cpp
// MotionWarpingWorld/MotionWarpingComponent.h
ROCKS_CLASS()
class MotionWarpingComponent : public Component, public IRootMotionModifier;
```

| 하는 일 | 함수 | UE |
|---|---|---|
| 목표를 주거나 바꾼다 | `SetTarget(MotionWarpTarget)`, `SetTargetTransform(name, location, rotation)`, `SetTargetComponent(name, component, bone)` | `AddOrUpdateWarpTarget…` 다섯 |
| 목표를 없앤다 | `RemoveTarget(name)`, `RemoveAllTargets()` | `RemoveWarpTarget`, `RemoveAllWarpTargets` |
| 목표를 찾는다 | `FindTarget(name)`, `Targets()` | `FindWarpTarget`, `GetWarpTargets` |
| 목표의 규칙을 더하거나 없앤다(2.4절) | `AddTargetRule(target, effect, conditions)`, `RemoveTargetRules(target)` | `AddSwitchOffCondition`, `RemoveSwitchOffConditions` |
| 지나는 구간을 본다 | `CopyActiveWindows(out)`, `IsInWindow(name)` | `GetModifiers` |
| 지나는 구간을 끈다. 벗어날 때까지 다시 켜지지 않는다 | `DisableActiveWindows()` | `DisableAllRootMotionModifiers` |
| 코드로 구간을 더한다 | `AddWindow(handle, start, end, settings)` | `AddModifier`, `AddRootMotionModifierSkewWarp`, `AddRootMotionModifierScale` |

```cpp
// 사용 예: 담을 넘는다.
(void)warping.SetTargetTransform(ledgeName, ledge, facingWall);
auto vault = mesh.PlayAnimationComposition(vaultAsset);
```

- 이름이 비었거나 자리가 유한하지 않으면 `InvalidArgument`다. 없는 이름을 없애면 `NotFound`다.
- `SetTargetComponent`는 따라가는 목표를 준다. 고정된 자리나 떨어진 자리는 `SetTarget`으로 준다. 등록되지 않은 컴포넌트를 주면 `InvalidArgument`다.
- 목표가 있는 채로 레벨을 다시 만들면(액터 재생성) 새 컴포넌트를 가리키게 바꾼다. 목표는 저장하지 않는다.
- `CopyActiveWindows`는 목록을 넘겨받은 배열 뒤에 덧붙인다. 처리기가 구간을 바꿔도 읽던 목록이 바뀌지 않는다. 끈 구간도 `Disabled`로 들어간다.
- 컴포넌트를 끄면(`SetEnabled(false)`) 지나던 구간은 재생이 끊긴 것으로 끝나고, 코드로 더한 구간은 없어진다. 다시 켜면 남은 구간에서 맞춘다.
- `AddWindow`로 더한 구간은 그 재생이 끝나면 없어진다. 재생이 없으면 `StaleHandle`이다. 시간이 `0 <= start < end`가 아니거나 설정이 규칙(2.1절)을 어기거나 컴포넌트가 꺼져 있으면 `InvalidArgument`다. 로드를 기다리는 재생에도 더할 수 있고, 언제 더해도 에셋의 구간 뒤에 적용한다.
- 컴포넌트 하나가 Actor의 모든 재생을 본다. 둘을 붙이면 목록의 앞 하나만 일하고, 뒤의 것은 등록할 때 Warning을 낸다.

**Sparks.** `MotionWarpTarget`(이름이 문자열이다), `SetTarget`, `RemoveTarget`, `HasTarget`, `RemoveAllTargets`, `AddTargetRule`(조건은 `Array<MotionWarpCondition>`), `RemoveTargetRules`, `IsInWindow`, `DisableActiveWindows`와 이벤트 `WindowBegan(window, target)`, `WindowEnded(window, target, reason)`를 쓴다. 목표와 조건의 컴포넌트는 `TargetComponent`다(`Component`는 예약된 이름이다). 구간의 목록과 `AddWindow`는 없다. 구간의 설정이 스크립트 형식이 아니고, 스크립트가 알아야 하는 것은 어느 목표의 구간인지다. `beforeUpdate`도 없다. Sparks의 처리기는 다음 스크립트 단계에 돌아서 이번 진행의 목표를 정할 수 없다. 찾기만 하는 함수는 이름을 이름 pool에 넣지 않는다.

알림은 셋이다. C++는 `Event`로 받는다.

| 알림 | 언제 | UE |
|---|---|---|
| `beforeUpdate` | 이번 진행이 지나는 구간을 찾은 뒤, 목표를 읽고 계산하기 전. 지나는 구간은 `CopyActiveWindows`로 보고, 이번에 들어서는 구간은 `isStarting`이 참이다. 지나는 구간이 없으면 내지 않는다 | `OnPreUpdate`(구간이 없어도 낸다) |
| `windowBegan` | 구간이 시작됨. 구간의 단계는 이번 진행의 목표로 정한 값이다 | `OnWarpBegin` |
| `windowEnded` | 구간이 끝남. 까닭(끝에 닿음, 벗어남, 재생이 끊김, 게임이 끔)을 함께 준다 | `OnWarpEnd` |

한 번의 진행은 이 차례다.

1. `RootMotionSources`를 자기 버퍼로 옮기고, 지나는 구간을 찾는다.
2. `beforeUpdate`를 부른다. 이번 진행의 목표를 정할 마지막 기회다. 처리기가 재생을 멈추거나 옮기거나 새로 시작해도 된다. 이미 지나간 시간의 움직임은 옮겨 둔 값으로 계산하고, 바뀐 재생은 다음 진행부터 본다.
3. 컴포넌트와 Actor가 남아 있는지 다시 보고, 목표의 규칙을 적용한 뒤(2.4절) 목표를 읽어 계산한다.
4. `windowBegan`과 `windowEnded`를 차례대로 부른다.

고친 재생이 하나도 없으면 받은 움직임을 비트까지 그대로 돌려준다. `beforeUpdate`에서 끈 구간이 이번에 들어서는 것이면 시작과 끝을 알리지 않는다. 구간이 프레임 가운데에서 시작해도 그렇고, 들어섰다가 벗어날 때까지 꺼져 있다. 처리기가 컴포넌트를 없애도 시작을 알린 구간은 끝을 알린다. 이번 진행에서 끝에 닿았으면 "끝에 닿음"이고, 아니면 프레임이 끝날 때 "재생이 끊김"이다. 알림의 처리기가 구간을 더 끝내면 그 알림은 앞의 알림이 모두 나간 뒤에 나온다.

처리기 안에서 이 컴포넌트의 움직임을 또 고치려 하면 고치지 않고 Warning을 낸다. UE의 `OnWarpUpdate`는 두지 않는다. 매 프레임 할 일은 `beforeUpdate`에서 한다.

UE의 `OnWarpBegin`은 목표를 찾기 전에 불려서 그 안에서 준 목표를 같은 프레임에 쓴다. 여기서 `windowBegan`은 계산이 끝난 뒤라 한 진행 늦다. 시작할 때 목표를 정하는 게임은 `beforeUpdate`의 "이번에 시작함"을 본다.

**끊긴 재생.** 움직임을 준 재생이 남아 있는 동안 컴포넌트가 Tick한다. 메시와 이동 컴포넌트 뒤에 Tick하도록 간선을 건다. Tick에서는 구간의 재생이 아직 활성인지와 위치가 구간 안인지를 본다. 맞아서 재생이 끊긴 프레임에 바로 `windowEnded`(재생이 끊김)가 나온다. 없앤 메시는 프레임이 끝날 때까지 등록되어 있지만 사라진 것으로 본다. 블렌드 아웃 중인 재생은 메시에서 없어질 때까지 기록을 남긴다. 기록을 지우면 `Everything`에서 프레임마다 다시 만들고 경고도 되풀이한다. 움직임을 버리는 동안 구간을 벗어난 것은 그 진행의 범위로 같은 규칙(3.1절)에 따라 끝난다. 메시가 가진 움직임을 이동이 두 Tick 동안 가져가지 않으면(이동 컴포넌트의 Tick을 끔) 더 기다리지 않고 재생의 위치로 본다. 이때 구간을 지나 있으면 "벗어남"이다. 늘 이 컴포넌트보다 늦게 Tick하는 이동이 버리던 움직임을 다시 쓰기 시작한 프레임에 구간의 끝을 넘으면, "벗어남" 뒤에 시작과 "끝에 닿음"이 한 번 더 나온다. 움직임을 버린 것과 메시가 새 움직임으로 바꾼 것을 가릴 수 없기 때문이다. 그런 재생이 모두 없어지면 Tick을 끈다.

## 4.4 네트워크

- 예측 이동의 `NetStep`은 재생 기록과 로드 때 만든 불변 값에서 움직임을 바로 뽑는다(네트워킹 9.15절). 컴포넌트를 부르는 접점(4.1절)이 아니라 3장의 함수를 부른다. 그래서 3장은 World를 모르게 만든다.
- 조종하는 클라이언트와 서버가 저마다 목표를 준다. 다르게 주면 위치가 어긋나 교정이 일어난다. 게임이 같은 입력에서 같은 목표를 주어야 한다.
- 관찰 클라이언트에는 목표가 필요 없다. root motion을 이동에 쓰지 않고 보간한 위치를 따르기 때문이다(MWD10). UE는 관찰 쪽도 root motion을 재생하므로 목표를 복제한다(`COND_SimulatedOnly`).
- 되감아 다시 계산할 때는 그 스텝의 범위, 목표, 구간 상태가 필요하다. `MotionWarpWindowState`와 목표의 자리를 예측 스텝의 상태에 넣는다. UE는 저장한 이동에서 재생 위치만 되돌리고 목표와 수정자의 상태는 지금 값을 쓴다.
- `follows`인 목표는 되감는 스텝에서 그때의 자리를 알 수 없다. 스텝마다 읽은 자리를 상태에 적어 두고 다시 쓴다.
- 규칙(2.4절)도 저장한다: 규칙의 목록, 조건의 컴포넌트에서 읽은 자리, 앞 스텝에 맞았는지(`margin`이 본다). `StopFollowing`으로 고정한 목표는 고정한 자리와 `follows`가 목표의 상태에 들어 있다.
- 이 절은 예측 이동(네트워킹 NW7)과 재생 동기화(NW20)의 구조가 정해진 뒤 MW6에서 확정한다.

## 4.5 디버그

| CVar | 뜻 | UE |
|---|---|---|
| `motion_warping.enabled`(bool, 기본 참) | 거짓이면 움직임을 고치지 않는다 | `a.MotionWarping.Disable` |
| `motion_warping.debug_draw`(bool, 기본 거짓) | 모든 컴포넌트를 그린다 | `a.MotionWarping.Debug` 2, `…Debug.Target` 2 |
| `motion_warping.debug_draw_ms`(기본 1000, 0–60000) | 경로를 남겨 두는 시간(게임 시간의 밀리초) | `a.MotionWarping.DrawDebugLifeTime` |

`motion_warping.enabled`는 치트 변수라 출시 빌드에 없다. 서버와 클라이언트가 같아야 하므로 서버의 값을 복제한다. 끄면 이미 지나던 구간은 벗어날 때 평소처럼 끝나고, 새 구간은 시작하지 않는다. `beforeUpdate`도 내지 않는다. 구간 안에서 다시 켜면 남은 부분에서 맞춘다.

Actor 하나만 보려면 컴포넌트의 `Draw Warps`를 켠다(MWD15). 그리는 것은 다음과 같다. 메시에 가려지지 않게 앞에 그린다.

- **경로.** 구간을 지나는 동안의 진행마다 선을 하나씩 남긴다. 빨간 선은 애니메이션을 그대로 따라갔을 때의 길이고, 구간에 들어선 자리에서 시작한다. 초록 선은 메시가 실제로 있던 자리에서 고친 움직임이 가려던 자리까지다. 벽에 막히면 초록 선이 끊겨 보인다.
- **목표.** 지나는 구간의 목표마다 축과, 메시에서 메시가 가야 할 자리(2.3절의 `G`)까지의 선을 그린다. 글자는 목표의 이름과 남은 거리다(`Ledge: 35.2 cm left`). 맞추지 않는 상태면 거리 대신 까닭을 적는다(`Ledge: not warping`). 규칙이 멈췄으면 `Ledge: paused by a rule`이다. 돌기만 하는 구간은 `Ledge: turning`이다. 한 방향의 빠르기가 `None`이면(3.8절) 남은 거리가 0이 되지 않는다. 높이를 맞추지 않는 구간은 남은 거리에서 높이를 뺀다. `Everything`이면 이번에 전체를 대신한 재생의 목표만 그린다.
- **목표가 없는 구간.** Actor의 자리에 빨간 글자로 이름을 적는다(`Warp windows without a target: Ledge`). 이름을 잘못 쓴 구간은 애니메이션 그대로 움직여서 화면만 보고는 알기 어렵다.

목표와 글자는 구간을 벗어나거나 끄면 바로 사라지고, 경로는 `debug_draw_ms` 뒤에 사라진다. World가 멈추면 남아 있다. 그리는 것이 없으면 기록하지 않는다. UE의 로그 출력(`a.MotionWarping.Debug` 1)은 두지 않는다. 그리는 코드는 출시 빌드에 없다.

## 4.6 자세의 속성으로 움직이기

자세에 든 root의 움직임(뿌리 본의 `Transform` 속성 `RootMotionDelta`)으로 Actor를 옮긴다. UE의 `AttributeBasedRootMotionComponent`에 해당한다. 자세를 계산하는 쪽이 움직임을 스스로 정하는 게임에 쓴다. 예: Control Rig가 발이 미끄러지지 않는 몸의 움직임을 계산해 `Set Animation Attribute`로 적으면, 캡슐이 그 움직임을 따라간다.

컴포넌트를 따로 두지 않고 `SkeletalMeshComponent`의 설정으로 둔다(MWD16).

```cpp
// Animation/AttributeRootMotion.h
ROCKS_ENUM()
enum class AttributeRootMotion : uint8 { Off, Delta, Velocity };

// SkeletalMeshComponent
rocks::AttributeRootMotion AttributeRootMotion() const noexcept;
void SetAttributeRootMotion(rocks::AttributeRootMotion mode) noexcept;   // 기본 Off
```

속성의 값은 앞 평가 뒤로 root가 움직인 양이고 component 공간이다. 평가할 때마다 새로 계산해 적는 쪽만 쓸 수 있다. 지금은 Control Rig다. 클립에 구워 둔 `RootMotionDelta`는 쓸 수 없다. 클립의 속성은 그 시각의 키를 읽은 값이라, 30fps로 구운 것을 60fps로 재생하면 두 배로 간다.

**모으기.** 메시가 자세를 계산할 때마다 그 자세의 이동량을 모아 둔다. 보간하는 동안 보이는 자세의 속성은 섞은 값이라 쓰지 않는다.

- 이동량이 덮는 시간은 그 사이에 주 재생이나 후처리 그래프를 실제로 갱신한 시간이다. `globalAnimRateScale`은 곱하지 않는다. 멈춘 메시도 자세를 다시 계산하지만 갱신한 시간이 없으므로 모으지 않는다. Tick 밖에서 다시 계산한 자세도 같다. 받은 자세를 보이는 동안은 후처리가 돌아도 세지 않는다.
- 갱신을 건너뛰어 모인 시간이 0.5초를 넘으면 마지막 갱신의 시간만 센다. rig도 그렇게 한다(ControlRig의 CTRD31). 화면 밖에 있다가 돌아온 프레임에 한 프레임의 이동량을 긴 시간으로 나누지 않는다.
- 계산에 실패한 자세는 보지 않는다. 속성이 없거나, 참조 자세로 돌아갔거나, 값을 쓸 수 없으면(유한하지 않거나 회전의 길이가 0) 멈춘다. 쓸 수 없는 값은 한 번 Warning을 낸다. 회전은 정규화해서 쓰고 크기(scale)는 보지 않는다.

**쓰기.** 애니메이션 시간을 진행할 때 움직임을 낸다. 이동 컴포넌트가 있으면 이동이 가져가고(`AdvanceRootMotion`), 없으면 메시가 Actor를 옮긴다. 시간을 먼저 진행하고 자세를 계산하므로 한 프레임 앞의 자세가 정한 움직임이다. UE도 한 프레임 늦다.

| 값 | 내는 것 |
|---|---|
| `Delta` | 모아 둔 이동량 모두. 없으면 제자리다. 옮긴 양의 합이 자세가 적은 것과 같다. 자세를 건너뛰는 메시에서는 속도가 0과 큰 값을 오간다 |
| `Velocity` | 마지막 이동량을 덮는 시간으로 나눈 속도로, 진행하는 시간만큼. 회전은 가장 짧은 회전축으로 나눈다. 프레임 길이가 들쭉날쭉하거나 자세를 건너뛰어도 매끄럽다 |

자세를 건너뛸 수 있는 메시(갱신 빈도 줄이기, 애니메이션 예산)에는 `Velocity`를 쓴다.

**움직임을 내지 않는 때.** 다음이면 `IsPlayingRootMotion`이 거짓이고, 이동은 평소의 입력과 속도로 돌아간다. 속성이 있는 동안은 참이다.

- `rootMotionMode`가 `None`이나 `Discard`다.
- 메시가 root motion을 내지 않는 상태다: 다른 메시를 따름, 받은 자세를 보임, `pauseAnims`, `noSkeletonUpdate`, 애니메이션을 끔.
- 마지막 자세에 속성이 없다. UE의 `ApplyVelocity`는 마지막 속도로 계속 간다.
- 새 자세의 움직임을 낸 뒤로 0.5초 넘게 다음 자세가 오지 않았다. UE는 끝없이 간다. 그래서 화면 밖에서도 움직여야 하는 캐릭터와 전용 서버의 캐릭터는 `visibilityBasedPoseTick`을 `AlwaysTickPoseAndRefreshBones`로 둔다.

**다른 움직임과 함께.** 활성 컴포지션이 root motion을 재생하는 동안은 `rootMotionMode`의 규칙을 그대로 따르고(구간도 맞춘다) 속성의 이동량은 버린다. 블렌드 아웃을 시작하는 진행까지가 그 동안이다. 그래야 컴포지션이 낸 마지막 조각을 구간이 받는다. 그 밖에는 속성의 움직임이 `Everything`의 움직임을 대신한다. UE는 montage의 움직임을 속성의 움직임 위에 더한다. 두 움직임이 같은 몸의 걸음을 두 번 세게 되므로 따르지 않는다. 속성의 움직임에는 구간을 맞추지 않는다. 어느 재생에서 나왔는지 알 수 없기 때문이다. `Character::RootMotionTranslationScale`은 다른 root motion처럼 곱한다.

**root를 고정한다.** 이 설정을 켜면 그래프의 클립은 `Everything`처럼 root를 고정한 자세를 낸다. 고정하지 않으면 자세의 root와 캡슐이 함께 가서 몸이 두 번 움직인다. 클립의 root가 움직인 양이 필요한 게임은 속성 없이 `Everything`을 쓴다.

**네트워크.** 예측 이동(4.4절)은 재생 기록에서 움직임을 다시 뽑는데, 이 움직임은 자세를 계산해야 나온다. 그래서 예측 이동에는 쓰지 않는다. MW6에서 예측 이동이 root motion을 다룰 때 이 설정을 켠 메시를 어떻게 막을지 정한다.

UE의 Animation Warping 플러그인은 root motion을 켠 클립을 평가할 때마다 그 프레임의 움직임을 이 속성에 넣고, 보폭이나 방향을 바꾸는 그래프 노드가 그것을 고친다. 그런 노드가 아직 없으므로 클립은 넣지 않는다. 고치는 노드가 없으면 `Everything`과 같다. 노드를 만들 때 함께 정한다.

## 4.7 시험

- 계산(MW1, World 없이): 이동만 맞추면 어떤 입력에서도 경로가 애니메이션의 경로에서 처음 오차보다 멀리 벗어나지 않고, 한 조각의 이동이 `|d| + 처음 오차`를 넘지 않는다. 회전도 맞추면 3.3절의 상한을 넘지 않는다. 기준점은 회전 방법, 바라보는 방식, 속도 제한, `rotationOffset`, `arriveAtAnimationEnd`를 무작위로 섞어도 목표에 놓인다. 끝점만 보면 도중에 멀리 갔다가 돌아오는 결함을 놓친다. 이동과 회전이 구간의 끝에서 목표에 닿는지를 무작위 애니메이션, 무작위 자리, 여러 프레임 길이로 본다. 한 번에 지나기, 구간의 시작과 끝에 걸친 진행, 섹션 건너뛰기, 구간 안에서 자리 옮기기, 역재생, 반복. 목표가 직각이거나 뒤에 있는 경우, 이동이 0인 구간, 갔다가 돌아오는 구간, 위로만 뛰는 애니메이션과 `ignoreHeight`, 먼저 멈추는 애니메이션과 움직이는 목표, 회전 방법 넷과 속도 제한, 늦게 준 목표와 회전의 `endRatio`, −90도 돌아 있는 메시와 `Target`·`Facing`·기준점, 크기를 바꾼 메시(축마다 다른 scale 포함), 기울어진 중력.
- 빠르기와 몸 돌리기(MW9b): 빠르기 다섯과 비율의 경계(같은 비율, 0에서 마침, 끝보다 앞에서 마침), 무작위 설정에서도 끝에서 목표에 닿음, 프레임 길이가 달라도 같은 길. 옆 방향만 먼저 마침, 맞추지 않는 방향, 높이. 마치기 전과 뒤에 막혔다가 풀림. 몸 돌리기: 끝에서 목표의 방향, 부드럽게 따라옴, 너무 크게 꺾임, 다른 구간이 이동이나 회전을 가져감, 멈춤과 되감기. 기울어진 목표와 기준점의 `ignoresTilt`. 검증 규칙마다 어긴 값.
- 상태: 끊김, 벗어남, 다시 들어옴, 구간 안에서 뒤로 옮김, 게임이 끈 구간에 목표를 줌. 진행 도중의 상태를 복사해 되감고 다시 계산하면 비트까지 같다.
- UE 비교: `WarpTranslation`과 `WarpRotation`(네 방법)을 옮긴 시험용 함수와 견준다. 의도적으로 다르게 한 입력(3장)은 따로 적은 기대값을 쓴다.
- 접점(MW3): 수정자가 없을 때 결과가 앞서와 비트까지 같다. 목록의 앞 하나만 부른다. 넘기는 값(배율을 곱하지 않은 움직임, 높이의 방향, 이동 모드마다 `appliesHeight`). 부르지 않는 경우들. 수정자가 캐릭터나 메시를 없애거나, 재생을 멈추거나 다시 시작하거나, root를 바꾸거나 옮길 수 없게 하거나, 이동을 멈추게 하는 경우. 꺼졌거나 등록되지 않은 수정자는 건너뛴다. 먼저 Tick한 프레임과 갖고 있던 움직임은 옮기는 쪽이 한 번 부른다.
- 컴포넌트(MW4): 이동 모드 넷에서 캐릭터가 담 위(`Flying`), 문 앞, 움직이는 상대 앞에 닿는다. 벽에 막혔을 때 남은 거리를 나눠 움직인다. 움직이는 목표의 Tick 간선, 서로를 목표로 한 두 캐릭터, 목표가 사라짐, 재생이 끊긴 프레임의 `windowEnded`, 블렌드 아웃과 버리는 동안의 끝, `beforeUpdate`에서 재생을 멈추거나 옮기거나 컴포넌트를 없앰, 회전만 맞추는 구간과 이동 배율, 목표의 모드 셋, 알림의 차례, Sparks 예제. 목표가 없으면 컴포넌트가 없을 때와 비트까지 같다. 재생 자료에서 읽은 root와 본이 뽑은 움직임과 맞는다(고정한 root, 반복의 경계).
- 목표의 규칙(MW9a): 다섯 가지 재기와 두 비교의 경계, 1cm 안과 바로 위, 기울어진 위쪽, 정면과 정반대, `margin`. 효과 넷과 목표의 `mode` 셋. 끈 구간에 목표를 매 프레임 다시 줌, 다음 구간에서 다시 적용함, 이번에 들어서는 구간, 자리를 옮겨 같은 구간에 다시 들어섬, 반복하는 섹션. 고정한 목표가 다시 시작하지 않음과 다시 주면 따라감. 문턱에서 떨리는 멈춤, 규칙을 보지 않은 진행 뒤의 `margin`. 여러 구간과 재생, `Everything`, 구간 밖. `beforeUpdate`에서 바꾼 규칙. 조건의 컴포넌트가 사라짐과 다시 만들어짐. 오류와 할당 실패, Sparks, 캡슐 캐릭터와 바닥의 목표.
- 디버그(MW5): 경로의 두 길과 막힌 진행, 구간을 다시 지날 때 새로 시작하는 길, 남은 거리와 높이를 맞추지 않는 구간, 목표가 없거나 맞추지 않는 구간의 글자, 끔과 시간이 지난 뒤, World가 멈춤, CVar 셋. 구간 안에서 `motion_warping.enabled`를 껐다 켬.
- 자세의 속성(MW8): 끔과 두 방식, `rootMotionMode` 넷과 다시 켰을 때, 프레임 길이와 재생 속도, 자세를 건너뛰는 두 방식, Tick 밖에서 다시 계산한 자세, 멈춤, 속성이 사라짐, 자세가 0.5초 넘게 오지 않음과 돌아옴, 컴포지션을 재생하는 동안과 블렌드 아웃을 시작하는 진행과 끝난 뒤, 회전의 방향과 정규화, 유한하지 않은 값의 Warning 한 번, 끔·받은 자세·메시 바꿈·참조 자세·leader 뒤에 남는 것이 없음, 후처리만 도는 메시, 그래프의 root 고정, 할당 없음.
- 설정(MW2): 규칙마다 어긴 값과 지킨 값, 쓰지 않는 값은 보지 않는 것, 가상 본. 클립과 컴포지션의 쿠킹이 거부한다. 모르는 설정 형식의 로드가 실패한다. 쿠킹한 설정을 재생 자료에서 그대로 읽는다.
- 구간 모으기(MW2): 섹션의 경계, 첫 트랙만, 세그먼트의 배율과 반복과 역재생, 쓰는 범위 밖, 같은 순간의 차례, 할당 실패. 클립 시간의 자리가 이벤트를 뽑은 결과와 비트까지 같다.
