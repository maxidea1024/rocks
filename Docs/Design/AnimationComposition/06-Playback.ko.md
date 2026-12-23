# 6. 재생

## 6.1 게임 API

`SkeletalMeshComponent`의 함수다. 조작 함수는 핸들을 받는다. 끝난 재생의 핸들을 넣으면 아무것도 바꾸지 않고 오류를 돌려준다.

```cpp
struct AnimationCompositionBlendOverride {
    float time = 0.25f;              // 초
    BlendEasing easing = BlendEasing::Hermite;
    SoftObjectRef<FloatCurveAsset> customCurve;   // Custom이면 이미 로드돼 있어야 한다
};

enum class AnimationCompositionBlendPhase : uint8 { In, AutoOut, Stopped };

// 이미 진행 중인 재생을 이어받을 때 쓴다(네트워크의 늦은 접속).
struct AnimationCompositionResume {
    bool paused = false;
    AnimationCompositionBlendPhase phase = AnimationCompositionBlendPhase::In;
    AnimationCompositionBlendOverride blend;      // 마지막으로 시작한 블렌드
    float blendFrom = 0.0f;                       // 그 블렌드를 시작한 가중
    double blendElapsed = 0.0;                    // 그 블렌드를 시작하고 지난 시간(초)
    Span<const AnimationCompositionLink> linkOverrides;
};

struct AnimationCompositionPlayOptions {
    float playRate = 1.0f;
    Name startSection;                            // 비어 있으면 startPosition이 있는 섹션
    Optional<float> startPosition;                // 초. 없으면 섹션의 시작
    bool stopOthersInGroup = true;
    Optional<AnimationCompositionBlendOverride> blendIn;   // 없으면 에셋 값
    Optional<AnimationCompositionResume> resume;           // 있으면 blendIn은 비워야 한다
};

Result<AnimationCompositionHandle> PlayAnimationComposition(
    const SoftObjectRef<AnimationComposition>& composition,
    const AnimationCompositionPlayOptions& options = {});
Result<AnimationCompositionHandle> PlayClipInSlot(
    const SoftObjectRef<AnimationClip>& clip, Name slot, const ClipInSlotOptions& options = {});

Result<void> StopAnimationComposition(
    AnimationCompositionHandle handle, Optional<AnimationCompositionBlendOverride> blendOut = {});
Result<void> StopAnimationCompositionsInGroup(
    Name slotGroup, Optional<AnimationCompositionBlendOverride> blendOut = {});
Result<void> StopAllAnimationCompositions(
    Optional<AnimationCompositionBlendOverride> blendOut = {});

Result<void> JumpToAnimationCompositionSection(AnimationCompositionHandle handle, Name section);
Result<void> SetNextAnimationCompositionSection(
    AnimationCompositionHandle handle, Name section, Name next);
Result<void> SetAnimationCompositionPosition(
    AnimationCompositionHandle handle, float seconds, bool fireEvents);
Result<void> SetAnimationCompositionPlayRate(AnimationCompositionHandle handle, float rate);
Result<void> SetAnimationCompositionPaused(AnimationCompositionHandle handle, bool paused);

Optional<AnimationCompositionStatus> FindAnimationComposition(
    AnimationCompositionHandle handle) const;
Result<void> CopyAnimationCompositionLinkOverrides(
    AnimationCompositionHandle handle, Array<AnimationCompositionLink>& out) const;
AnimationCompositionHandle ActiveAnimationComposition(Name slotGroup) const;
```

- 시작 섹션과 시작 위치를 함께 주면 위치가 그 섹션 안에 있어야 한다. 아니면 오류다.
- 블렌드 곡선을 `Custom`으로 바꿔 넘겼는데 커브가 로드돼 있지 않으면 오류다. 다른 곡선으로 바꿔 쓰지 않는다.
- `resume`으로 이어받은 재생은 `Started`를 내지만, 이미 지나간 `BlendedIn`과 `BlendingOut`은 내지 않는다. 블렌드 아웃 중인 재생을 이어받으면 활성이 아니므로 다른 재생을 끊지 않는다.
- 재생 배율에 에셋의 `rateScale`을 곱한 값은 유한해야 한다. 둘이 각각 유한해도 곱이 넘칠 수 있으므로 재생할 때와 배율을 바꿀 때 곱한 값을 검사하고, 넘치면 오류다.
- 핸들은 프로세스 전체에서 겹치지 않는 64비트 번호를 담는다. 다른 컴포넌트의 핸들을 넣으면 오류가 나고, 옛 재생의 통지가 새 재생과 섞이지 않는다.

`PlayClipInSlot`은 에셋을 만들지 않고 클립 하나를 슬롯에 재생한다. UE의 Play Slot Animation as Dynamic Montage에 대응한다.

| `ClipInSlotOptions` 필드 | 기본값 | 뜻 |
|---|---|---|
| `blendIn`, `blendOut` | 0.25초, Hermite | 블렌드 설정 |
| `playRate` | 1 | 재생 배율 |
| `loopCount` | 1 | 반복 횟수. 소수를 쓸 수 있고, 정수 부분과 나머지를 세그먼트 둘로 나눈다 |
| `blendOutTriggerTime` | −1초 | 4.1절과 같다 |
| `startPosition` | 0초 | 시작 위치 |

## 6.2 로드

기존 단일 클립 재생처럼 `SoftObjectRef`를 받는다. 이미 로드된 컴포지션은 바로 시작한다. 아직이면 핸들을 돌려주고 `Loading` 상태로 기다렸다가 준비된 프레임에 시작한다.

- 기존 재생은 새 재생이 실제로 시작할 때 끊는다. 로드를 기다리는 동안 pose가 비지 않는다.
- 로드 중에 정지하면 시작하지 않는다.
- 로드 중에 바꾼 배율과 일시정지는 시작할 때 적용한다. 섹션과 위치는 아직 확인할 수 없으므로 바꾸려 하면 오류다.
- 같은 그룹에 로드 중인 재생이 있을 때 새로 재생하면 먼저 온 요청을 취소한다. `stopOthersInGroup`이 거짓이면 취소하지 않는다.
- 취소되거나 로드에 실패하면 `NotStarted` 통지를 이유와 함께 낸다. 로드 실패는 Error 로그도 남긴다.
- 지연이 곤란한 컴포지션은 미리 로드해 둔다.

## 6.3 동시에 활성인 재생

1. 새 재생이 시작하면 같은 슬롯 그룹의 모든 재생을 끊는다. 끊긴 재생은 **새 재생의 블렌드 인** 시간과 곡선으로 0까지 내려간다.
2. 슬롯 그룹이 다르면 서로 끊지 않는다. 단, root motion이 있는 재생은 그룹과 상관없이 하나만 활성이다. root motion이 있는 재생을 새로 시작하면 앞의 것을 끊는다.
3. `stopOthersInGroup`이 거짓이면 1번을 하지 않는다. 이때 `ActiveAnimationComposition`은 가장 나중에 시작한 재생을 준다.

세 규칙 모두 UE와 같다. root motion이 있는 컴포지션은 어느 슬롯 트랙에든 `rootMotion.enable`이 켜진 클립이 있는 컴포지션이다. 움직임은 첫 트랙에서만 뽑는다(8.3절).

## 6.4 정지와 블렌드 아웃

- 현재 가중에서 0으로 내려가고, 0이 되면 재생이 끝난다. 블렌드 시간이 0이면 바로 끝난다. 끝났는지는 가중이 아니라 블렌드 시간이 다 지났는지로 판단한다. 곡선에 따라 가중이 먼저 0이 되거나 끝까지 0이 아닐 수 있기 때문이다.
- 정지 요청과 다른 재생에 의한 중단은 모두 끊김이다. 끝까지 가서 스스로 블렌드 아웃하는 것은 끊김이 아니다.
- 이미 블렌드 아웃 중인 재생을 끊으면 끊김으로 표시한다. 새 블렌드가 남은 시간보다 빨리 끝날 때만 지금 가중에서 새 블렌드를 시작한다. 아니면 하던 블렌드를 그대로 이어 간다.
- 한번 끊긴 재생은 되돌릴 수 없다. 섹션 이동, 연결 변경, 위치 지정은 오류다.
- 스스로 블렌드 아웃 중일 때 섹션을 옮기거나 연결을 바꾸면 Warning을 내고 그 순간의 가중에서 다시 블렌드 인한다.
- `autoBlendOut`이 거짓이면 끝 위치에서 가중을 유지한다. 정지 요청을 받아 가중이 0이 되어야 끝난다.
- 일시정지 중에도 정지할 수 있고 가중은 계속 내려간다.

## 6.5 위치 옮기기

- `JumpToAnimationCompositionSection`은 섹션의 시작으로 간다. 역재생이면 섹션의 끝으로 간다.
- `SetAnimationCompositionPosition`은 위치에 맞는 섹션으로 옮긴다. `fireEvents`가 참이면 타임라인에서 두 위치 사이에 있는 일반 이벤트를 낸다. 섹션 연결은 따라가지 않는다.
- 어느 쪽이든 건너뛴 부분의 즉시 이벤트와 root motion은 나오지 않는다.
- 새 위치에 걸친 구간 이벤트는 시작부터 내고, 벗어난 구간 이벤트는 끝을 낸다.

## 6.6 한 프레임의 순서

1. 재생마다 시간을 진행해 지나간 범위를 구한다. 즉시 이벤트를 만나면 거기까지만 진행하고 처리기를 부른 뒤, 바뀐 상태로 남은 시간을 이어 간다.
2. 재생마다 가중을 구한다. 즉시 이벤트가 정지나 섹션 이동을 일으켰으면 그 결과로 구한다.
3. root motion과 일반 이벤트를 모은다.
4. pose를 평가하고 슬롯을 블렌드한다.
5. 이벤트를 부른다.
6. 통지를 부른다. 이벤트 처리가 끝난 뒤이므로 끝남 통지에서 상태를 정리해도 이벤트가 빠지지 않는다.

처리기 안에서 재생, 정지, 이동을 불러도 된다. 비정상으로 긴 프레임이나 잘못 만든 처리기에 대비한 한도는 둘이다.

- **시간 범위는 재생마다 1024개까지.** 넘으면 위치는 정확한 값으로 옮기고, 넘친 범위의 이벤트와 root motion은 버리며 Warning을 낸다.
- **즉시 이벤트가 일으키는 이동은 재생마다 8번까지.** 넘으면 그 프레임의 남은 시간을 버리고 Error를 낸다.

## 6.7 통지

`animationCompositionChanged` 하나로 낸다. 내용은 핸들, 컴포지션, 종류, 섹션 이름, 끊김 여부, 시작하지 못한 이유다.

| 종류 | 언제 | UE |
|---|---|---|
| `Started` | 재생이 실제로 시작했다. 시작한 호출 안에서 바로 낸다 | `OnMontageStarted` |
| `BlendingOut` | 블렌드 아웃을 시작했다 | `OnMontageBlendingOut` |
| `BlendedIn` | 블렌드 인이 끝났다 | `OnMontageBlendedIn` |
| `SectionChanged` | 다른 섹션으로 갔거나 같은 섹션을 다시 시작했다 | `OnMontageSectionChanged` |
| `Ended` | 재생이 끝났다. 끊김 여부가 함께 온다 | `OnMontageEnded` |
| `NotStarted` | 시작하기 전에 취소됐거나 로드하지 못했다 | 없음 |

한 프레임에 여러 개면 테이블 순서로 낸다. 받은 핸들마다 마지막 통지는 `Ended`나 `NotStarted` 중 정확히 하나다. 컴포넌트가 사라질 때도 같다. 끝나는 재생의 구간 이벤트는 `Ended`보다 먼저 끝을 낸다. 모든 재생이 끝나면 `allAnimationCompositionsEnded`를 따로 낸다.
