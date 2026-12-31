# 8. 이벤트와 root motion

## 8.1 이벤트

```cpp
Result<void> ExtractAnimationCompositionEvents(
    const AnimationCompositionData& composition, const AnimationCompositionStart& start,
    Span<const AnimationCompositionRange> ranges,
    Array<AnimationCompositionEventHit>& out) noexcept;
```

컴포지션 자체의 이벤트와 모든 슬롯 트랙의 클립 이벤트를 함께 뽑는다. `start`는 `ranges`를 구할 때 쓴 시작점이다. 결과에는 이벤트가 어디서 왔는지(자체 또는 트랙·세그먼트·반복·클립), 타임라인 위치, 일어난 경과 시간이 들어간다. 즉시 이벤트도 함께 나오므로 부르는 쪽이 `ClipEvent::immediate`로 가린다.

**언제 나는가**

- 이벤트의 시간을 타임라인 위치로 바꾼 뒤 지나간 범위와 비교한다. 일반 이벤트는 범위의 `begin`에 있으면 나지 않고 `end`에 있으면 난다. 이어지는 두 범위는 같은 위치에서 만나므로, 어떻게 나눠도 한 번씩만 난다. 구간 이벤트는 범위와 겹치면 난다.
- 경계에 놓인 이벤트는 그 위치의 "바로 앞"이나 "바로 뒤"에 있는 것으로 본다. 0초의 이벤트는 바로 뒤, 끝(컴포지션 또는 클립의 길이)과 섹션 시작의 이벤트는 바로 앞이다. UE는 같은 일을 0.0001초 옮겨서 한다. 시간을 옮기지 않으므로 세그먼트 배율과 무관하다.
- 클립 이벤트는 세그먼트의 시작, 배율, 반복을 적용한다. 반복마다 `ExtractClipEvents`와 같은 규칙으로 뽑는다. 클립이 거꾸로 움직이면(타임라인과 세그먼트 중 하나만 역방향) 바로 앞과 바로 뒤도 뒤집힌다. 세그먼트가 쓰는 범위 밖의 일반 이벤트는 나지 않는다. 클립 끝의 이벤트는 `clipEndTime`이 클립 길이보다 허용 오차(4.3절) 안에서 짧아도 난다.
- 클립 이벤트의 위치는 float로 반올림한다. 섹션 시작이 float이기 때문이다. 반올림하지 않으면 세그먼트가 바뀌는 자리에서 시작하는 섹션으로 바로 이동할 때 앞 세그먼트의 끝 이벤트가 날 수 있다. 반올림 때문에 이벤트가 경계에 닿으면 원래 있던 쪽에 둔다. 세그먼트 안의 이벤트는 경계의 안쪽이고, 쓰는 범위 밖의 이벤트는 바깥쪽이라 나지 않는다.
- 섹션 시작과 같은 시간에 놓인 자체 이벤트는 바로 앞에 놓인 섹션에 속한다. 그 섹션으로 바로 이동하면 나지 않는다. 역재생에서도 같다. 0초의 이벤트는 첫 섹션에 속한다. UE와 같다. 섹션 시작의 이벤트를 "바로 앞"으로 보면 정방향과 역방향 모두 이렇게 된다. 역재생으로 섹션 끝에서 들어가면 그 자리의 이벤트가 바로 난다.
- 자체 이벤트의 시간이 컴포지션 길이를 허용 오차(4.3절) 안에서 넘으면 길이로 맞춘다. 재생 위치는 길이에서 멈추므로 맞추지 않으면 그 이벤트가 나지 않는다.
- 자체 구간 이벤트의 끝은 시작 + 길이로 구하므로 반올림 때문에 섹션 시작을 조금 넘을 수 있다. 섹션 시작과의 차이가 허용 오차 안이면 섹션 시작에서 끝나는 것으로 본다. 그러지 않으면 그 섹션으로 바로 이동했을 때 앞 섹션의 구간이 한 번 켜진다.
- 일어난 경과 시간은 `FindAnimationCompositionElapsed`로 구한다(5.2절).
- 움직이지 않은 프레임에는 범위가 없다. 그 자리에서 진행 중인 구간 이벤트가 끊기지 않게 하려면 `begin`과 `end`가 같은 범위 하나를 준다. 그러면 구간 이벤트만 나온다. UE도 시간이 멈춘 프레임에 이렇게 한다. 멈춘 범위에는 방향이 없어 정방향으로 본다. 그래서 역재생이 구간의 끝 위치에 정확히 닿은 채로 멈추면 그 구간은 진행 중이 아니다. UE도 같다.
- 끊긴 재생은 새 이벤트를 내지 않는다. 이미 시작한 구간 이벤트의 끝은 낸다. 스스로 블렌드 아웃 중인 재생은 이벤트를 계속 낸다.

**어떤 순서로 부르는가**

- 확률, 가중, LOD, 전용 서버로 거르는 일은 기존 `QueueClipEvents`가 한다. 가중은 그 프레임에 지나온 값 중 가장 큰 것을 쓴다. 한 프레임에 블렌드 인부터 블렌드 아웃까지 모두 지나가면 앞뒤 가중이 모두 0이므로, 앞뒤 값만 보면 이벤트가 전부 걸러진다.
- 재생마다 `ClipEventStateTracker`를 하나씩 둔다. 같은 클립을 두 재생이 쓰면 이벤트도 따로 난다. 한 재생의 두 트랙이 같은 클립을 쓰면 구간 이벤트는 하나로 합친다.
- 한 재생 안에서는 기존 순서대로 일반 이벤트, 구간 이벤트의 끝, 시작, 진행 순으로 부른다. 일반 이벤트끼리는 일어난 시간 순서다. 같은 위치면 바로 앞에 놓인 것이 먼저고(역재생이면 바로 뒤에 놓인 것), 그다음은 자체 이벤트, 트랙, 세그먼트, 반복, 이벤트 번호 순이다. 앞 섹션에서 난 이벤트는 다음 섹션의 이벤트보다 늘 먼저다. 그래서 시간을 어떻게 나눠도 순서가 같다.
- 게임 코드는 기존 `clipEvent`로 받는다. `SkeletalMeshClipEvent`에 핸들을 더하고, 단일 클립 재생에서는 빈 핸들이다.

구간 이벤트가 한 프레임 안에 끝났다가 다시 시작하면 끊기지 않고 이어진 것으로 본다. 단일 클립의 반복 재생과 같고 UE와도 같다. 매번 정확히 구분해야 하는 판정은 일반 이벤트나 즉시 이벤트를 쓴다.

## 8.2 즉시 이벤트

즉시 이벤트는 콤보처럼 "이 시점까지 입력이 있으면 다음 섹션으로"를 판단할 때 쓴다. 처리기가 섹션을 옮기면 그 프레임의 남은 시간이 새 섹션에서 흐른다.

- 처리기를 부르기 전에 이벤트가 속한 섹션과 이벤트의 위치를 새 시작점으로 삼는다. 섹션 끝의 이벤트도 같다. `LocateAnimationComposition`은 섹션이 끝나는 순간에 이미 다음 섹션을 주므로, 그 결과를 시작점으로 쓰면 처리기가 바꾼 연결이 무시된다.
- 같은 시간에 여럿이면 8.1절의 순서로 모두 부른다. 그 위치의 바로 앞에 놓인 것을 먼저, 바로 뒤에 놓인 것을 이어서 부른다. 세그먼트나 반복이 구간 이벤트의 중간에서 끝나거나 시작하는 것은 그 사이다. 앞 처리기가 위치를 옮기거나 재생을 정지하면 나머지는 부르지 않는다.
- 구간 이벤트도 즉시 이벤트로 쓸 수 있다. 시작과 끝을 닿는 순간에 부르고, 진행은 프레임마다 한 번 부른다. 진행 중에 재생이 끊기면 끝을 바로 부른다. 일반 구간 이벤트와 달리 끝났다가 다시 시작하면 끝과 시작을 모두 부른다. 겹친 두 트랙이 같은 클립을 쓸 때만 하나로 합친다. 세그먼트나 반복이 구간의 중간에서 끝나면 그 자리에서 끝을 부르고 `reachedEnd`는 거짓이다. 다음 반복이 같은 구간의 중간에서 시작하면 끊지 않고 이어 간다.
- 일시정지는 진행 중인 구간 이벤트를 끝내지 않는다. 시작을 부른 자리에서 바로 멈춰도 같다.
- 진행 중인 즉시 구간 이벤트를 벗어난 자리로 옮기면 그 끝을 먼저 부르고, 이어서 새 자리에 놓인 즉시 이벤트를 부른다.
- 순수 함수는 처리기를 부를 수 없으므로 네트워크 예측은 처리기가 바꾼 시점을 새 시작으로 삼아 다시 계산한다.

## 8.3 root motion

```cpp
Transform3f ExtractAnimationCompositionRootMotion(
    const AnimationCompositionData& composition, const AnimationCompositionBinding& binding,
    Span<const AnimationCompositionRange> ranges) noexcept;
```

첫 슬롯 트랙의 세그먼트에서만 뽑는다. 클립의 `rootMotion.enable`이 꺼진 세그먼트는 움직임이 없다. 범위를 세그먼트와 그 반복의 경계에서 조각으로 나누고, 조각마다 `ExtractRootMotionFromRange`로 구한 움직임을 지나간 순서대로 이어 붙인다. 섹션을 건너뛸 때의 위치 차이는 움직임이 아니다. 가산 클립이면 기준 pose를 함께 넘긴다. 시간을 다르게 나누면 조각의 수만 달라지므로 결과는 반올림 오차 안에서 같다. 컴포넌트의 `rootMotionMode`가 쓰는 방식을 정한다.

| 값 | 뜻 | UE |
|---|---|---|
| `None` | 뽑지 않는다. root 본의 움직임이 pose에 남는다 | `NoRootMotionExtraction` |
| `Discard` | pose에서 빼고 버린다 | `IgnoreRootMotion` |
| `Everything` | 단일 클립과 컴포지션에서 뽑아 가중대로 블렌드한다 | `RootMotionFromEverything` |
| `AnimationCompositionsOnly`(기본) | 컴포지션에서만 뽑고 가중을 곱하지 않는다 | `RootMotionFromMontagesOnly` |

`AnimationCompositionsOnly`에서는 활성인 재생만 캐릭터를 움직인다. 6.3절 규칙 때문에 그런 재생은 많아야 하나다. 블렌드 아웃을 시작하면, 스스로 시작한 것이든 끊긴 것이든, 바로 움직임을 멈춘다. 가중이 없으므로 시간을 어떻게 나눠도 결과가 같다(반올림 오차는 있다).

`Everything`은 가중이 시간에 따라 변해서 프레임 길이에 따라 결과가 조금 달라진다. 같은 결과가 필요하면 고정 tick마다 한 번씩 뽑는다. 네트워크 예측이 이렇게 한다.

**root 고정.** 움직임을 뽑은 클립의 root를 pose에서 고정하지 않으면 같은 움직임이 두 번 보인다. `None`이 아니면 `rootMotion.enable`을 켠 클립의 root를 고정한다. 단일 클립은 `AnimationCompositionsOnly`에서 움직임을 쓰지 않아도 root를 고정한다. UE의 단일 노드 재생과 같다. UE의 단일 노드는 `NoRootMotionExtraction`에서도 고정하지만 Rocks의 `None`은 단일 클립의 root도 풀어 준다.

메시의 설정 `attributeRootMotion`을 켜면, 활성 컴포지션이 root motion을 재생하지 않는 동안 자세에 든 속성의 움직임이 여기서 정한 움직임을 대신한다([MotionWarping 4.6절](../MotionWarping/04-Integration.ko.md)).

이 장의 "단일 클립"은 단일 재생이 쓰는 클립이나 [애니메이션 블렌드](../AnimationBlend/06-Playback.ko.md)다. 블렌드의 움직임은 표본의 움직임을 가중대로 합친 것이다.

**`Everything`의 가중.** 화면에 보이는 비율대로 섞는다.

- 온몸 레이어를 지나면 앞 결과의 몫은 그 슬롯의 바탕 가중(7.1절)만큼 남고, 재생의 몫은 그 슬롯에서의 가중이다. 가산 재생의 몫도 더한다.
- 가지 레이어는 root 본의 마스크 가중 `r`만큼만 슬롯의 결과를 쓰고 앞 결과를 `1 - r`만큼 남긴다. 상체 레이어는 root 본이 가지에 없어 움직임에 영향을 주지 않는다. UE의 `bBlendRootMotionBasedOnRootBone`(기본값 참)과 같다.
- 가중은 시간을 모두 진행한 뒤의 값이다. 컴포지션의 움직임은 첫 슬롯 트랙의 것이므로 그 슬롯을 덮는 레이어가 없으면 움직이지 않는다.
- 가중의 합이 1보다 작으면 나머지는 움직이지 않은 것으로 채운다(`MakeUpToFullWeight`).

### 8.3.1 누가 움직이는가

Actor 하나는 컴포넌트 하나의 root motion으로만 움직인다. root motion을 재생 중인 컴포넌트 가운데 Actor의 컴포넌트 목록에서 가장 앞에 있는 것이다. `World` 모듈의 interface로 찾으므로 `Gameplay`는 스켈레탈 메시를 몰라도 된다.

```cpp
// World/Movement/IRootMotionProvider.h
class IRootMotionProvider {
public:
    // 지금 root motion을 재생하는지(UE IsPlayingRootMotion).
    virtual bool IsPlayingRootMotion() const noexcept = 0;
    // 애니메이션 시간을 deltaSeconds만큼 진행하고 그동안의 움직임(component 공간)을 준다.
    // 움직인 재생이 없으면 비어 있다.
    virtual Optional<Transform3f> AdvanceRootMotion(double deltaSeconds) noexcept = 0;
};

// World/Movement/RootMotionMove.h
struct RootMotionMove { Vec3d translation; Quatd rotation; };   // World 공간
// before가 있으면 목록에서 그 컴포넌트보다 앞만 본다.
ObjectHandle FindRootMotionProvider(World& world, ObjectHandle actor,
                                    ObjectHandle before = {}) noexcept;
// provider가 IRootMotionProvider가 아니면 비어 있다.
Optional<Transform3f> AdvanceRootMotion(World& world, ObjectHandle provider,
                                        double deltaSeconds) noexcept;
RootMotionMove ConvertRootMotionToWorld(const Transform& component, const Transform& actor,
                                        const Transform3f& motion) noexcept;
```

- `AnimationCompositionsOnly`에서는 root motion이 있는 활성 재생이 있으면 재생 중이다. 일시정지했거나 끝에 머문 재생도 재생 중이다. `Everything`이면 늘 재생 중이다. `None`과 `Discard`, leader의 pose를 따르는 컴포넌트, 시간을 진행하지 않는 컴포넌트(6.9절)는 아니다.
- `AdvanceRootMotion`의 결과는 위치가 움직인 재생이 있을 때만 있다. 일시정지했거나 배율이 0이거나 섹션이나 단일 클립의 끝에 머물면 비어 있고, 그동안 캐릭터는 입력으로 움직인다. UE와 같다.
- 애니메이션 이벤트의 처리기 안에서 `AdvanceRootMotion`을 부르면 시간을 진행하지 않고 Warning과 함께 빈 값을 준다. 같은 시간을 겹쳐 진행하지 않기 위해서다.
- `Everything`에서 진행하는 동안 끝난 재생은 그 진행의 몫이 없다. 끝난 재생은 가중이 0이다. `AnimationCompositionsOnly`에서는 활성인 동안의 움직임까지 쓴다.
- World 공간으로 바꿀 때는 컴포넌트가 움직인 만큼 Actor가 함께 움직인 것으로 본다. 메시가 캡슐에서 떨어져 있거나 돌아가 있어도 맞는다(UE `ConvertLocalRootMotionToWorld`). 컴포넌트의 World scale이 이동에 곱해진다.

### 8.3.2 캐릭터

`CharacterMovement`가 이동 직전에 `AdvanceRootMotion`을 부르고, 받은 움직임을 속도로 바꿔 그 이동에 쓴다. 이동 쪽 규칙은 EngineRuntime 35.16절에 있다.

- 이동이 시간을 진행시킨 프레임에 컴포넌트의 Tick은 시간을 다시 진행하지 않는다. pose를 계산하고 남은 이벤트와 통지를 낸다. 즉시 이벤트는 시간을 진행하는 동안 나온다.
- 컴포넌트의 Tick은 이동 뒤에 온다. 이동이 처음 움직임을 가져갈 때 Tick 간선을 건다. UE는 `PostInitializeComponents`에서 미리 건다. 캡슐은 Tick하지 않으므로 메시를 캡슐에 붙여도 순서가 정해지지 않는다.
- 간선이 걸리기 전이라 컴포넌트가 그 프레임에 먼저 Tick했으면, `AdvanceRootMotion`은 시간을 다시 진행하지 않는다. 그 프레임의 첫 호출만 그 Tick의 움직임을 받고 다음 호출은 비어 있다.
- `AdvanceRootMotion`은 World의 Tick 안에서만 부른다. 컴포넌트가 먼저 Tick했는지를 World의 지금 프레임으로 알기 때문이다.
- 컴포넌트가 아직 Tick하지 않은 프레임에는 `AdvanceRootMotion`을 여러 번 불러도 된다. 고정 tick으로 이동하는 네트워크 예측이 그렇다. 다시 부르면 앞 번에 남은 이벤트와 통지를 먼저 낸다.
- 이동이 진행시키지 않은 프레임에는 컴포넌트가 스스로 진행한다. 이때 나온 움직임은 한 번만 갖고 있다가 다음 `AdvanceRootMotion`의 앞에 이어 붙인다. 이벤트 처리기가 프레임 도중에 재생을 시작해도 첫 움직임이 빠지지 않게 하기 위해서다. 그 사이에 스스로 다시 진행하면 앞의 것은 버린다.
- 이동할 수 없는 상태(이동 모드 `None`, 물리 시뮬레이션)여도 시간은 진행하고 움직임은 버린다.
- 스스로 진행한 움직임을 갖고 있는 동안 재생을 멈추거나 `pauseAnims`를 켜면 그 움직임은 버린다. 앞선 다른 컴포넌트가 Actor를 움직이는 동안에는 갖고 있지 않는다. 앞선 컴포넌트의 재생이 끝나거나 블렌드 아웃을 시작한 프레임은 예외다. 뒤의 컴포넌트가 이어받으면서 그 프레임의 움직임까지 함께 쓰므로, 두 메시가 동시에 root motion을 재생하지 않게 한다.
- 이동이 시간을 진행한 뒤 컴포넌트가 Tick하기 전에 leader를 따르거나 애니메이션을 꺼도, 남은 이벤트와 통지는 그 프레임의 Tick이 낸다.
- 이동과 Tick 사이에 이벤트 처리기 밖에서 조작 함수를 부르면 컴포지션의 남은 이벤트가 그 함수 안에서 나온다(6.9절). 단일 클립의 이벤트는 그대로 Tick에서 나온다.
- 이동 컴포넌트에만 Tick 간격을 두면 안 된다. 이동은 간격만큼의 시간을 한 번에 진행하고 메시도 사이의 프레임마다 스스로 진행하므로 애니메이션이 빨라진다. 메시에도 같은 간격을 둔다. UE도 같다.
- `pauseAnims`인 컴포넌트는 재생 중이 아니다. 그래서 Controller도 `runPhysicsWithNoController`도 없는 캐릭터는 그동안 이동을 실행하지 않고 중력도 받지 않는다. UE는 `bPauseAnims`를 보지 않고 이동을 계속한다.
- 한 프레임에 여러 번 진행하다가 재생이 끝나면 `IsPlayingRootMotion()`이 거짓이 된다. 그 프레임의 남은 호출은 시간을 진행하지 않는다. 블렌드 아웃은 다음 프레임부터 이어진다.

### 8.3.3 그 밖의 Actor

컴포넌트가 자기 Tick에서 시간을 진행한 뒤 Actor의 root 컴포넌트를 옮기고 돌린다. pose를 계산하고 일반 이벤트를 내기 전이다. UE는 Character가 아니면 뽑은 움직임을 쓰지 않는다.

- 충돌을 검사하지 않고 옮긴다. 막혀야 하는 Actor는 Character를 쓰거나, `Discard`로 두고 직접 움직인다.
- root 컴포넌트가 물리 시뮬레이션 중이면 옮기지 않는다. 옮길 수 없는(`Movable`이 아닌) root면 한 번 Warning을 낸다.
- 옮기기 전에 `IRootMotionModifier`가 있으면 움직임을 고친다(MotionWarping 4.1절). 옮기지 않는 프레임에는 부르지 않는다.
- `Actor::ConsumesRootMotion()`이 참이면 옮기지 않는다. 이동 컴포넌트가 있는 `Character`가 참을 돌려준다. 직접 움직임을 가져가는 Actor도 이 함수를 재정의하고 `AdvanceRootMotion`을 부른다.

## 8.4 전용 서버

시간만 진행하면 섹션, 이벤트, root motion, 통지가 모두 나온다. 전용 서버는 화면을 그리지 않으므로 pose를 계산하지 않고 이 방식으로 돌 수 있다.

**전용 서버인지 아는 방법.** `World::IsDedicatedServer()`다. `GameInstance`가 World를 만들 때 `NetMode`에 맞춰 `WorldCreateDesc::isDedicatedServer`로 넘긴다(권한과 스트리밍 방식을 넘기는 자리와 같다). 그래서 `WorldSubsystem`의 `Initialize`도 안다. 기본은 거짓이다. 에디터와 미리 보기 World는 정하지 않는다.

**보이는지.** 전용 서버의 메시는 항상 "보이지 않음"이다. 그 밖의 World는 최근에 그렸는지를 렌더러(RS12)가 아직 알려 주지 않으므로 항상 "보임"으로 본다. 렌더러가 알려 주게 되면 `SkinnedMeshComponent::IsPoseVisible()` 한 곳만 바꾼다.

**보이지 않을 때 하는 일**은 컴포넌트의 `visibilityBasedPoseTick`이 정한다. 전용 서버라고 해서 다른 값으로 바꾸지 않는다. 보이면 값과 상관없이 모두 한다.

| 값 | 컴포지션 시간 | 단일 클립 시간 | pose |
|---|---|---|---|
| `AlwaysTickPoseAndRefreshBones` | 진행 | 진행 | 계산 |
| `AlwaysTickPose` | 진행 | 진행 | 그대로 둠 |
| `OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying` | 진행 | 컴포지션을 재생할 때만 진행 | 컴포지션을 재생할 때만 계산 |
| `OnlyTickAnimationCompositionsWhenNotRendered` | 진행 | 멈춤 | 그대로 둠 |
| `OnlyTickPoseWhenRendered` | 멈춤 | 멈춤 | 그대로 둠 |

- `AnimationCompositionsOnly`에서 root motion이 있는 재생이 있으면 `OnlyTickPoseWhenRendered`에서도 컴포지션과 단일 클립의 시간을 진행한다. 서버의 캐릭터가 제자리에 서 있으면 안 되기 때문이다. pose는 계산하지 않는다. 블렌드 아웃 중에도 진행하므로 `Ended`까지 나온다. UE는 블렌드 아웃을 시작하면 멈춘다(9장).
- 시간이 진행하면 그 이벤트와 통지도 나온다. 멈추면 나오지 않는다. `OnlyTickPoseWhenRendered`에서는 root motion이 없는 재생은 시작해도 끝나지 않으므로, 서버에서 컴포지션을 쓰는 컴포넌트에는 맞지 않는다.
- "컴포지션을 재생할 때"는 Tick을 시작할 때 진행 중인 재생이 있는지로 정한다. 그래서 마지막 재생이 끝난 프레임에도 pose를 계산해, 끝난 재생의 pose가 남지 않는다. 재생이 끝난 뒤 관성 블렌드가 남아 있는 동안(7.4절)도 재생 중과 같게 한다. UE는 진행한 뒤에 다시 보므로 끝나기 직전의 pose가 남는다.
- 셋째 값에서 단일 클립도 진행하는 것은 UE와 같다. UE의 주석은 그래프를 갱신하지 않는다고 하지만, 코드(`AnimInstance.cpp:709`)는 재생 중이면 그래프까지 갱신한다.
- 넷째 값에서 컴포지션이 진행하는 동안 단일 클립의 진행 중인 구간 이벤트는 끝난다(UE `ClearQueuedAnimEvents`와 같다). 다시 보이면 새로 시작한다.
- pose를 그대로 두면 소켓에 붙은 자식과 물리 body도 마지막 pose를 따른다. 컴포넌트를 옮기면 함께 옮겨진다. 물리로 섞은 pose를 애니메이션 pose로 되돌린 Tick에는 pose를 계산하지 않아도 kinematic body를 그 pose로 옮긴다. 그러지 않으면 래그돌을 끈 뒤에 body가 쓰러진 자리에 남는다. UE는 pose를 계산할 때만 옮기므로 남는다(9장).
- leader를 따르는 컴포넌트는 값과 상관없이 매 Tick leader의 pose를 복사한다. 그래야 본과 소켓을 물었을 때 leader와 같은 값이 나온다(UE는 물을 때 leader를 읽는다). 렌더러에 넘길 skinning은 보이거나 첫째 값일 때만 만든다.
- `OverrideAnimationData`처럼 pose를 바로 바꾸는 함수는 값과 상관없이 그 자리에서 계산한다. `SetPosition`은 시간만 바꾸므로 pose를 계산하지 않는 컴포넌트에서는 본에 나타나지 않는다. UE도 같다.
- delta가 0인 Tick은 넷째 값에서도 단일 클립의 구간 이벤트를 끝내지 않는다. 시간이 흐르지 않았기 때문이다.
- `PoseableMeshComponent`는 바뀐 본이 있을 때만 다시 만들므로 이 값을 쓰지 않는다.
- `SkeletalMeshActor`의 기본값은 `AlwaysTickPose`다(UE와 같다). 그러므로 전용 서버에서는 pose가 갱신되지 않는다. 서버의 판정이 본을 쓰면 첫째 값으로 바꾸거나 아래 함수를 쓴다.

**이벤트 거르기.** 컴포지션과 단일 클립 모두 `ClipEventFilterContext::dedicatedServer`에 `World::IsDedicatedServer()`를 넣는다. `triggerOnDedicatedServer`가 거짓인 이벤트는 전용 서버에서 나오지 않는다. 즉시 이벤트는 이 설정으로 거르지 않는다(8.2절, UE의 Branching Point와 같다).

**필요한 본만 계산하기.** 무기 판정처럼 특정 본의 위치가 필요하면 `SkeletalMeshComponent::EvaluateAnimationBones`를 부른다. UE에는 없는 함수다.

```cpp
// 결과는 component 공간이다. World 공간은 WorldTransform을 곱한다.
const uint16 bones[] = {static_cast<uint16>(mesh.BoneIndex(handName))};
Transform3f transforms[1];
if (auto done = mesh.EvaluateAnimationBones(bones, transforms); !done) { return done; }
```

- 지금 시간의 pose다. 단일 클립 위에 컴포지션을 레이어 순서로 덮은 값이고, 보이는 컴포넌트의 Tick이 계산하는 값과 같다. 다만 지금 LOD에서 뺀 본도 계산한다(Tick은 참조 pose로 둔다). 물리로 섞은 결과는 넣지 않는다.
- 그 본과 조상만 계산한다. 가상 본이면 그 본이 가리키는 본도 계산한다. 숨긴 본도 계산한다.
- 컴포넌트의 pose, 시간, 이벤트, 커브를 바꾸지 않는다. 이벤트 처리기 안에서 불러도 된다.
- 같은 본 목록으로 다시 부르면 할당하지 않는다. 목록이나 메시가 바뀌면 계산할 본을 다시 고른다.
- 오류: 두 span의 길이가 다르거나 본 번호가 범위 밖이면 `InvalidArgument`, 메시를 로드하지 않았으면 `NotReady`, `enableAnimation`이 꺼졌거나 leader를 따르는 컴포넌트면 `Unsupported`(따르는 pose는 leader에 묻는다), 할당 실패. 실패하면 결과 배열을 바꾸지 않는다. `forceRefPose`면 참조 pose를 준다.

개정 18까지 이 함수의 이름은 `EvaluateAnimationCompositionBones`였다. 단일 클립까지 합친 결과이므로 바꿨다.

## 8.5 네트워킹 요구와 대응

[게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9.15절의 재생 동기화에 필요한 여덟 가지와 대응하는 절이다.

| 요구 | 이 문서 |
|---|---|
| 1. 임의 위치·섹션에서 시작, 위치·배율 변경, 이벤트 선택 | 6.1, 6.5 |
| 2. 시간으로 섹션·위치·끝 구하기 | 5.1 |
| 3. pose 없이 이벤트·root motion 뽑기 | 5.2, 8.1, 8.3 |
| 4. 재생 가중도 시간으로 구하기 | 5.4. 이어받기는 6.1 |
| 5. 전용 서버는 시간만 진행 | 8.4 |
| 6. 재생마다 다른 번호 | 6.1 |
| 7. 섹션·슬롯의 안정된 식별자 | 이름이 정본이다. 에셋을 다시 저장해도 뜻이 같다 |
| 8. 블렌드 아웃 시간을 정해 정지하기 | 6.1, 6.4 |

9.15절과 맞춘 것은 다음과 같다(게임 네트워킹 개정 21부터).

- 동시 재생 상한은 활성 재생으로 세어 4개다. 이 제한은 네트워크로 보내는 재생에만 있다.
- 재생 기록은 재생 중에 바꾼 섹션 연결을 8개까지 담는다. 이 제한도 네트워크로 보내는 재생에만 있다.
- 예측 이동은 고정 tick마다 root motion을 한 번씩 뽑는다.
- 시간 늘이기(5.5절)는 배율과 에셋만으로 정해지므로 따로 보내지 않는다. 위치를 시간으로 구하는 쪽은 받은 배율로 `AnimationCompositionStretch`를 만들어 `AnimationCompositionStart::stretch`에 넣는다. 넣지 않으면 재생기와 위치가 달라진다.
- 재생 기록은 마지막으로 시작한 블렌드의 종류(블렌드 인, 자동 블렌드 아웃, 끊김), 시작 tick, 그때의 가중, 실제로 걸리는 시간, 곡선 종류, 본별 블렌드 프로필의 이름(7.3절)을 담는다. 늦게 접속한 쪽은 이 값을 `resume`으로 넘겨 같은 가중을 얻는다. 기록에는 커브 에셋이 없으므로, 곡선이 Custom인데 커브가 비어 있으면 컴포지션 에셋의 같은 방향 블렌드에 있는 커브를 쓴다. 에셋의 곡선도 Custom일 때만이고, 아니면 오류다. 재생할 때 따로 넘긴 커브는 네트워크로 보내지 않는다. `autoBlendOut`을 덮어썼으면 그 값도 기록한다.
- 가중은 시작 가중, 지난 시간, 블렌드 시간, 곡선만으로 정해진다. 서버와 클라이언트가 같은 값을 얻도록 양쪽 모두 전송용으로 줄인 시작 가중(16비트)으로 계산한다.

## 8.6 움직임이 나온 재생 읽기

root motion을 고쳐 쓰는 쪽(Motion Warping)은 움직임의 값만으로는 부족하다. 어느 재생의 어느 범위에서 나왔는지 알아야 지나는 구간을 찾는다. 다음을 더한다.

```cpp
// AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h
struct AnimationCompositionRootMotionSource {
    AnimationCompositionHandle handle;
    SharedRef<const AnimationCompositionData> data;
    SharedRef<const AnimationCompositionBinding> binding;
    Span<const AnimationCompositionRange> ranges;   // 지나간 순서
    bool isActive = true;                           // 거짓이면 블렌드 아웃 중이다
    Transform3f motion;                             // component 공간. 가중을 곱하지 않았다
};

// SkeletalMeshComponent: 마지막으로 내놓은 움직임이 나온 재생이다.
Span<const AnimationCompositionRootMotionSource> RootMotionSources() const noexcept;
// 목록을 내놓을 때마다 바뀐다.
uint64 RootMotionSourcesSerial() const noexcept;
// 스스로 진행한 움직임을 이동이 아직 가져가지 않았다. 그 항목은 아직 보이지 않는다.
bool HasPendingRootMotion() const noexcept;
```

- "내놓은 움직임"은 `AdvanceRootMotion`이 돌려준 값이다. 메시가 스스로 옮기는 프레임(8.3.3절)에는 옮기는 데 쓰는 값이다. 서버가 옮기는 Actor나 물리로 움직이는 root처럼 옮기지 못해 버린 값도 목록에는 있다. 움직임을 내놓지 않았으면 목록도 비어 있다. 내놓은 값이 항등인 것은 다르다. root motion이 있는 재생의 위치가 움직였으면, 제자리에서 손만 뻗는 부분처럼 이동이 0이어도 항목과 `ranges`가 있다. 구간이 그런 부분에서 끝나면 남은 거리를 거기서 마저 옮겨야 하기 때문이다.
- 순서는 진행한 차례이고, 한 진행 안에서는 재생을 시작한 차례다. 컴포넌트가 스스로 진행해 갖고 있던 움직임(8.3.2절)을 함께 돌려주면 그 진행의 항목이 먼저 온다. 그래서 **같은 재생이 두 번 나올 수 있다.** 재생이 둘이면 앞 진행의 A와 B, 이번 진행의 A와 B 순서로 이어 붙인 것이 전체 움직임이다. 재생마다 하나로 합치면 이 순서가 바뀌고, 회전이 있으면 결과가 달라진다.
- `AnimationCompositionsOnly`에서는 항목의 `motion`을 순서대로 이어 붙인 값이 내놓은 움직임이다. `Everything`에서는 가중으로 섞은 값이므로 같지 않다. 슬롯을 덮는 레이어가 없거나 레이어가 root를 덮지 않는 재생은 몫이 0이어도 항목이 있다. 다만 다른 것이 움직임을 내놓은 때에만 그렇다. 모두의 몫이 0이면 내놓은 움직임이 없으므로 목록도 비어 있다.
- `ranges`에는 한 진행에서 지나간 범위를 모두 담는다. 즉시 이벤트 때문에 진행이 여러 조각으로 나뉘어도 그렇다. 움직임을 내지 않은 범위(블렌드 아웃을 시작한 뒤, 길이가 0인 범위)는 뺀다. 첫 트랙에 클립이 없거나 `rootMotion.enable`이 꺼진 부분은 남긴다. 그 부분의 움직임은 항등이다. 읽는 쪽은 범위의 `section`, `begin`, `end`만 쓴다. 경과 시간 필드(`elapsedAtBegin`, `enteredAt`, `leavesAt`)는 진행이 즉시 이벤트로 나뉘면 범위마다 기준이 다르다.
- 그래서 `ranges`에서 다시 뽑은 움직임(8.3절)은 `motion`과 반올림 오차 안에서 같다.
- `isActive`는 진행이 끝난 때의 상태다. 한 진행 도중에 블렌드 아웃을 시작했으면 거짓이고, `ranges`에는 그 전까지의 범위가 있다.
- 목록은 움직임을 내놓을 때 함께 보인다. 시간을 진행하는 동안(즉시 이벤트의 처리기 안)과, 스스로 진행한 움직임을 이동이 가져가기 전에는 비어 있다. `AdvanceRootMotion`이 움직임 없이 돌아와도 비운다. 이벤트 처리기 안이라 거절한 호출은 목록을 바꾸지 않는다.
- 진행하는 동안 처리기가 컴포넌트의 등록을 해제했으면, 그때까지의 움직임을 돌려주더라도 목록은 비어 있다. 처리기 안의 파괴는 프레임 끝으로 미뤄지므로 보통은 생기지 않는 일이고, 놓은 자료를 가리키지 않게 막아 둔 것이다.
- 목록과 `ranges`는 컴포넌트가 갖는다(`AnimationCompositionRootMotionSourceList`). 다음에 시간을 진행하거나, leader를 따르거나, 등록을 해제할 때까지 유효하다. 재생을 정지하거나 새로 시작하는 것만으로는 바뀌지 않는다. `data`와 `binding`은 소유 참조라 끝난 재생이 지워진 뒤에도 남는다.
- 범위나 항목을 담을 메모리를 얻지 못하면 그 재생은 그 진행에서 움직임을 내지 않고 Warning을 남긴다. 시간과 이벤트는 그대로 흐른다. 움직임만 내고 목록에서 빼면 고쳐야 할 움직임이 그대로 나간다.
- `RootMotionSourcesSerial`은 이미 반영한 목록인지 가리는 번호다. Motion Warping은 움직임을 고칠 때와 자기 Tick에서 목록을 두 번 볼 수 있다. 목록을 비우거나 앞선 진행을 이어받는 Tick에서는 바뀌지 않는다.
- 움직임이 없는 재생에는 비용이 없다. 버퍼는 계속 쓰므로 재생 수와 범위 수가 늘 때만 할당한다.

## 8.7 한 순간의 본 변환

Motion Warping은 "이 구간이 끝나는 순간 오른손이 root에서 얼마나 떨어져 있는가"를 묻는다. 재생 중인 자세가 아니라 앞으로 올 순간의 자세이므로 `EvaluateAnimationBones`(8.4절)로는 구할 수 없다.

```cpp
// AnimationRuntime/Composition/AnimationCompositionExtraction.h
// 타임라인 position에서 첫 트랙의 자세만 볼 때 본 bone의 component 공간 변환이다.
Result<Transform3f> ExtractAnimationCompositionBoneTransform(
    const PoseSkeleton& skeleton, const AnimationCompositionData& composition,
    const AnimationCompositionBinding& binding, float position, bool atSectionEnd, uint32 bone,
    AnimationCompositionBoneScratch& scratch) noexcept;
```

- 첫 트랙만 본다. root motion이 그 트랙에서만 나오기 때문이다. 슬롯의 가중, 겹친 레이어, 단일 클립, 다른 트랙은 넣지 않는다. UE `UMotionWarpingUtilities::ExtractLocalSpacePose`도 `SlotAnimTracks[0]`만 읽는다.
- `atSectionEnd`는 `FindAnimationCompositionClip`(7.1절)과 뜻이 같다. 두 세그먼트가 만나는 순간에 참이면 앞의 것, 거짓이면 뒤의 것이다. 구간의 끝을 읽을 때는 참을 준다. 이때 구간의 끝이 세그먼트의 경계와 마지막 자리에서 어긋나도 앞의 것을 읽는다. 트랙이 끝난 뒤에는 마지막 세그먼트의 끝 자세이고, 트랙이나 세그먼트가 없으면 기준 자세다. `position`이 0보다 작으면 0과 같고 트랙보다 길면 트랙의 끝과 같다.
- root를 고정하지 않는다. 클립의 `rootMotion.forceRootLock`이 켜져 있으면 클립의 설정대로 고정한다. 기준 자세의 root 회전도 들어 있다.
- 클립의 평가는 `EvaluateClipPose`를 그대로 쓴다. 리타깃과 가상 본이 화면의 자세와 같게 나온다. 그 본과 조상만 계산하고, 가상 본이면 가리키는 본도 계산한다. 가산 클립은 기준 자세에 얹은 자세를 준다. UE는 차이값을 자세처럼 돌려준다.
- `AnimationCompositionBoneScratch`는 자세의 작업 버퍼다. 하나를 계속 쓰면 본 수가 늘 때만 할당한다. 계산할 본의 목록은 부를 때마다 다시 만들며, 이때 작은 할당이 있다. `PoseSkeleton`에는 바뀐 것을 알릴 번호가 없어서, 목록을 남겨 두면 메시를 바꾼 뒤 앞 메시의 목록으로 계산할 수 있다. Motion Warping은 구간을 시작할 때 한 번만 부르므로 비용은 문제가 되지 않는다.
- 오류: `bone`이 범위 밖이거나 `position`이 유한하지 않으면 `InvalidArgument`, 할당 실패.

## 8.8 이벤트의 설정

지금 이벤트는 이름과 종류만 갖는다. "이 구간에서 목표 A에 맞춘다"처럼 값이 필요한 이벤트를 위해 자리를 더한다(UE에서는 notify 객체의 속성이다).

```cpp
// Animation/ClipEventSettings.h: 이벤트에 싣는 설정의 바탕이다. 파생 struct가 필드를 더한다.
ROCKS_STRUCT()
struct ClipEventSettings { ROCKS_GENERATED_BODY() };

// ClipEvent에 더하는 필드다. 비어 있으면 설정이 없는 이벤트다.
ROCKS_PROPERTY(Edit, Category = "Anim Notify Event")
InstancedStruct<ClipEventSettings> settings;
```

- 클립과 컴포지션의 이벤트에 모두 쓴다. 파생 struct는 기능을 가진 모듈에 둔다. `Animation` 모듈은 바탕만 안다.
- 담을 수 있는 필드는 `InstancedStruct`의 규칙을 따른다. 에셋은 `ObjectRef`로 담을 수 없으므로 `SoftObjectRef`를 쓴다.
- 컴포넌트의 처리기는 `SkeletalMeshClipEvent::settings`로 읽는다(`event.settings ? event.settings->Get<MotionWarpEventSettings>() : nullptr`). 재생 자료 안의 값을 가리키는 포인터이고, 설정이 없는 이벤트와 상태 기계의 알림이면 null이다. 복사하지 않으므로 처리기가 도는 동안만 유효하다. 앞 처리기가 에셋을 바꿔도 그 이벤트를 다 낼 때까지는 유효하다. 재생기의 `AnimationCompositionEvent::event`에서도 읽는다. Sparks 이벤트에는 아직 내놓지 않는다.
- **복사.** `InstancedStruct`는 이동 전용이라 `ClipEvent`도 이동 전용이 된다. 깊은 복사는 `Result<ClipEvent> CloneClipEvent(const ClipEvent&, Allocator&)`가 한다. 목록은 `CopyClipEvents`가 뒤에 덧붙이고, 새 값은 받는 배열의 할당기로 만든다. 재생 자료를 만드는 곳과 편집 초안(`AnimationEventDraft`, `AnimationCompositionDraft`)이 이것을 쓴다. 임포트와 정렬은 옮긴다. 그래서 초안의 `SetEvent`도 메모리가 모자라 실패할 수 있고, 그때 초안은 그대로다. 편집 초안의 되돌리기와 붙여넣기도 설정을 지킨다.
- **재생 자료의 수명.** 설정은 자기 타입의 등록을 붙잡는다. 설정이 든 재생 자료가 남아 있으면 그 타입을 가진 플러그인은 내릴 수 없다(`Busy`). 재생 자료는 만든 `TypeRegistry`보다 먼저 사라져야 한다. 지금도 World와 컴포넌트가 갖고 있어 이 순서를 지킨다. 재생 자료를 마지막으로 놓는 스레드가 소유 스레드가 아니어도 된다. `TypeRegistry`는 등록을 붙잡고 놓는 것을 잠금 안에서 센다.
- **모르는 타입.** 저장된 설정의 타입이 등록되어 있지 않으면 에셋의 로드가 실패한다. 설정만 버리고 재생하면 목표에 닿지 않는 애니메이션이 조용히 나온다.
- **규칙.** 설정의 값이 맞는지는 그 타입을 가진 모듈이 안다. 모듈은 시작할 때 `RegisterClipEventSettingsRule(type, rule)`로 규칙 함수를 넣고, 끝날 때 뺀다. 표는 프로세스에 하나이고 파생 타입에도 쓴다. 클립과 컴포지션의 검증이 이 표를 보며, 어기면 `ClipIssue::EventSettings`와 어긴 규칙의 영어 문장(`settingsIssue`)을 알린다. 그래서 컴포지션은 쿠킹과 로드에서, 클립은 임포트와 쿠킹에서 거부되고, 편집기의 문제 목록(13.6절)에도 문장을 보여 줄 수 있다. 저장은 막지 않는다(ACD8). 규칙 함수는 스켈레톤을 받는다. 클립의 검증은 스켈레톤 없이 하므로 본 이름은 쿠킹이 `ValidateClipEventSettings`로 더 본다. 쿠킹은 어긴 문장을 로그에 남긴다. 규칙을 바꾸면 클립과 컴포지션 쿠킹 처리기의 버전도 올린다.
- **빠른 확인.** `AnimationCompositionData`와 `AnimationClipData`는 `hasEventSettings`를 갖는다. 설정이 없는 재생에서 구간을 찾으려고 이벤트를 훑지 않게 한다. 컴포지션의 값은 자체 이벤트만 센다.
- **임포트.** UE notify의 속성은 지금처럼 버리고 `EventPropertiesDropped`로 알린다. 종류마다 옮기는 것은 그 기능의 단계에서 한다. 다시 임포트할 때 Rocks에서 넣은 설정은 이벤트의 다른 편집 값과 같은 규칙으로 지키거나 바꾼다.
