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
2. 슬롯 그룹이 다르면 서로 끊지 않는다. 단, root motion이 있는 재생은 그룹과 상관없이 하나만 활성이다. root motion이 있는 재생을 새로 시작하면 앞의 것을 끊는다. 스스로 블렌드 아웃 중인 것도 끊으므로 나중에 되돌아와 둘이 되는 일이 없다.
3. `stopOthersInGroup`이 거짓이면 1번을 하지 않는다. 이때 `ActiveAnimationComposition`은 가장 나중에 시작한 재생을 준다.

스스로 블렌드 아웃 중인 재생까지 끊는 것만 UE와 다르고 나머지는 같다. root motion이 있는 컴포지션은 어느 슬롯 트랙에든 `rootMotion.enable`이 켜진 클립이 있는 컴포지션이다. 움직임은 첫 트랙에서만 뽑는다(8.3절).

## 6.4 정지와 블렌드 아웃

- 현재 가중에서 0으로 내려가고, 0이 되면 재생이 끝난다. 블렌드 시간이 0이면 가중은 바로 0이고, `Ended`는 다음에 시간을 진행할 때(시간이 0이어도) 낸다. 끝났는지는 가중이 아니라 블렌드 시간이 다 지났는지로 판단한다. 곡선에 따라 가중이 먼저 0이 되거나 끝까지 0이 아닐 수 있기 때문이다.
- 정지 요청과 다른 재생에 의한 중단은 모두 끊김이다. 끝까지 가서 스스로 블렌드 아웃하는 것은 끊김이 아니다.
- 이미 블렌드 아웃 중인 재생을 끊으면 끊김으로 표시한다. 새 블렌드가 남은 시간보다 빨리 끝날 때만 지금 가중에서 새 블렌드를 시작한다. 아니면 하던 블렌드를 그대로 이어 간다.
- 한번 끊긴 재생은 되돌릴 수 없다. 섹션 이동, 연결 변경, 위치 지정은 오류다.
- 스스로 블렌드 아웃 중일 때 섹션을 옮기거나 연결을 바꾸면 Warning을 내고 그 순간의 가중에서 다시 블렌드 인한다.
- `autoBlendOut`이 거짓이면 끝 위치에서 가중을 유지한다. 정지 요청을 받아 가중이 0이 되어야 끝난다.
- 블렌드가 끝난 시각 뒤로는 진행하지 않는다. 한 프레임 안에서 끝나면 그 시각까지의 이벤트만 난다.
- 일시정지 중에도 정지할 수 있고 가중은 계속 내려간다.

## 6.5 위치 옮기기

- `JumpToAnimationCompositionSection`은 섹션의 시작으로 간다. 역재생이면 섹션의 끝으로 간다.
- `SetAnimationCompositionPosition`은 위치에 맞는 섹션으로 옮긴다. `fireEvents`가 참이면 타임라인에서 두 위치 사이에 있는 일반 이벤트를 낸다. 섹션 연결은 따라가지 않는다. 이 이벤트는 다음 이벤트 단계(6.6절의 5)에서 나온다.
- 어느 쪽이든 건너뛴 부분의 즉시 이벤트와 root motion은 나오지 않는다.
- 섹션 이동은 `SectionChanged`를 내고 위치 지정은 내지 않는다. UE와 같다.
- 새 위치에 걸친 구간 이벤트는 시작부터 내고, 벗어난 구간 이벤트는 끝을 낸다.

## 6.6 한 프레임의 순서

1. 시간을 진행해 지나간 범위를 구한다. 즉시 이벤트를 만나면 **모든 재생을** 그 시각까지만 진행하고 처리기를 부른 뒤, 바뀐 상태로 남은 시간을 이어 간다. 그래서 처리기가 다른 재생을 끊거나 새로 시작해도 정확히 그 시각부터 적용된다.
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

한 프레임에 여러 개면 `BlendingOut`, `BlendedIn`, `SectionChanged`, `Ended` 순서로 낸다. 같은 종류끼리는 일어난 순서다. 프레임 밖에서 부른 함수가 만든 통지는 그 함수 안에서 바로 낸다. 받은 핸들마다 마지막 통지는 `Ended`나 `NotStarted` 중 정확히 하나다. 컴포넌트가 사라질 때도 같다. 끝나는 재생의 구간 이벤트는 `Ended`보다 먼저 끝을 낸다. 모든 재생이 끝나면 `allAnimationCompositionsEnded`를 따로 낸다.

## 6.8 재생기

6.3–6.7절의 규칙은 `AnimationCompositionPlayer`(`AnimationRuntime`)가 구현한다. 컴포넌트, World, 에셋 로드를 모른다. `SkeletalMeshComponent`가 하나를 갖고, 로드가 끝난 재생 자료를 넘긴다.

**부르는 쪽이 꺼내 간다.** 재생기는 게임 처리기를 부르지 않는다. 낼 것이 있으면 부르는 쪽이 하나씩 꺼내서 처리기를 부르고 돌아온다. 꺼내는 사이에는 재생기의 상태가 완전하므로, 처리기가 재생기의 어떤 함수를 불러도 된다. 컴포넌트가 파괴됐으면 꺼내기를 멈추고 `EndAll`을 부른다.

```cpp
if (auto begun = player.BeginFrame(delta, rootMotionScope); !begun) { ... }
AnimationCompositionEvent event;
while (player.NextImmediateEvent(event)) { /* 처리기 */ }      // 6.6절의 1
if (auto ended = player.EndFrame(filter, random); !ended) { ... }   // 2, 3
// player.CollectSlot(slot, ...)과 EvaluateAnimationSlot으로 pose를 평가한다(4)
while (player.NextEvent(event)) { /* 처리기 */ }               // 5
AnimationCompositionNotice notice;
while (player.NextNotice(notice)) { /* 처리기 */ }             // 6
```

- **시각:** 재생기는 진행한 시간을 모두 더한 시각 하나를 갖는다. 재생마다 시작점(5.1절)과 그때의 시각을 갖고, 경과 시간은 둘의 차이다. 일시정지, 배율, 위치, 연결을 바꾸면 그 순간을 새 시작점으로 삼는다.
- **섹션이 끝나는 순간에 바꾸기:** 프레임이 섹션 끝에서 정확히 끝났으면 위치는 이미 다음 섹션이다. 이때 배율이나 연결을 바꿔도 아직 내지 않은 `SectionChanged`는 다음 프레임에 나온다.
- **즉시 이벤트의 시각을 고르는 순서:** 모든 재생에서 가장 이른 것부터다. 같으면 먼저 시작한 재생이 먼저다. 자동 블렌드 아웃이 같은 시각이면 블렌드 아웃이 먼저다. UE와 같다.
- **즉시 구간 이벤트:** 진행 중인 것을 재생마다 기억한다. 위치를 옮겨 벗어나면 그 자리에서 끝을 먼저 낸다. 끊기면 다음 `NextImmediateEvent`가 끝부터 준다. 프레임 밖에서 정지했을 때도 부르는 쪽이 바로 꺼내 간다.
- **움직이지 않은 프레임:** 일시정지했거나 끝에 머물러 있으면 멈춘 범위(8.1절)로 진행 중인 구간 이벤트를 유지한다. 끊긴 재생은 하지 않는다.
- **구간 이벤트의 `reachedEnd`:** 한 프레임의 여러 범위에 걸리면 마지막 범위의 값을 쓴다. 섹션을 넘는 구간은 앞 범위에서 늘 거짓이기 때문이다.
- **root motion 범위:** `None`, `ActiveOnly`, `All` 가운데 하나를 `BeginFrame`에 준다. `ActiveOnly`는 활성인 동안의 움직임만, `All`은 블렌드 아웃 중의 움직임까지 재생마다 모은다. 컴포넌트의 `RootMotionMode`(8.3절)와 잇는 일과 가중을 곱하는 일은 ACM7이다.
- **할당 실패:** 조작 함수는 상태를 바꾸기 전에 필요한 자리를 모두 잡는다. `BeginFrame`이 실패하면 시간이 흐르지 않는다. 프레임 도중의 실패는 그 재생의 남은 이벤트와 root motion을 버리고 위치와 블렌드는 정확한 시각으로 옮긴다. `EndFrame`이 그 오류를 돌려준다. `Ended`의 자리는 재생을 시작할 때 잡으므로 빠지지 않는다.
- **끝난 재생:** 핸들은 끝난 순간부터 무효다. 자료는 이벤트와 통지를 모두 꺼내 갈 때까지 살아 있다.
- **로드 중인 재생:** 재생기에는 없다. 핸들은 `AnimationCompositionHandle::Create()`로 먼저 만들고, 로드가 끝나면 그 핸들로 `Play`를 부른다. 대기와 취소(6.2절), `NotStarted`는 ACM6의 컴포넌트가 맡는다.
