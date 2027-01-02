# 6. 재생

## 6.1 게임 API

`SkeletalMeshComponent`의 함수다. 조작 함수는 핸들을 받는다. 끝난 재생의 핸들을 넣으면 아무것도 바꾸지 않고 오류를 돌려준다.

```cpp
struct AnimationCompositionBlendOverride {
    float time = 0.25f;              // 초
    BlendEasing easing = BlendEasing::Hermite;
    AssetId customCurve;             // Custom이면 이미 로드된 FloatCurveAsset이어야 한다
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    Name boneProfile;                // 스켈레톤에 없으면 InvalidArgument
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
    Optional<bool> autoBlendOut;                  // 재생할 때 덮어쓴 값. 없으면 에셋 값
};

struct AnimationCompositionPlayOptions {
    float playRate = 1.0f;
    Name startSection;                            // 비어 있으면 startPosition이 있는 섹션
    Optional<float> startPosition;                // 초. 없으면 섹션의 시작
    bool stopOthersInGroup = true;
    Optional<AnimationCompositionBlendOverride> blendIn;   // 없으면 에셋 값
    Optional<bool> autoBlendOut;                           // 없으면 에셋 값
    Optional<AnimationCompositionResume> resume;           // 있으면 앞의 둘은 비워야 한다
};

// 재생기의 상태(6.8절 AnimationCompositionPlayStatus)에 로드 대기를 더한 값이다.
struct AnimationCompositionStatus : AnimationCompositionPlayStatus {
    bool loading = false;                         // 참이면 asset, playRate, paused만 뜻이 있다
};

Result<AnimationCompositionHandle> PlayAnimationComposition(
    const SoftObjectRef<AnimationComposition>& composition,
    const AnimationCompositionPlayOptions& options = {});
Result<void> PreloadAnimationComposition(const SoftObjectRef<AnimationComposition>& composition);
Result<AnimationCompositionHandle> PlayClipInSlot(
    const SoftObjectRef<AnimationClip>& clip, Name slot, const ClipInSlotOptions& options = {});
Result<void> PreloadSlotClip(const SoftObjectRef<AnimationClip>& clip);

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
- 블렌드 곡선을 `Custom`으로 바꿔 넘겼는데 커브가 로드돼 있지 않으면 `NotReady` 오류다. 다른 곡선으로 바꿔 쓰지 않는다. 커브는 부른 순간에 사본을 만들므로 그 뒤에는 놓아도 된다. `SoftObjectRef` 대신 `AssetId`로 받는 까닭은 설정 값이 할당기 없이 만들어지고 복사돼야 하기 때문이다.
- `resume`의 블렌드가 `Custom`인데 커브가 비어 있으면 에셋의 같은 방향 블렌드에 있는 커브를 쓴다. 다른 블렌드에서 커브가 비어 있으면 오류다.
- `resume`으로 이어받은 재생은 `Started`를 내지만, 이미 지나간 `BlendedIn`과 `BlendingOut`은 내지 않는다. 블렌드 아웃 중인 재생을 이어받으면 활성이 아니므로 다른 재생을 끊지 않는다.
- 재생 배율에 에셋의 `rateScale`을 곱한 값은 유한해야 한다. 둘이 각각 유한해도 곱이 넘칠 수 있으므로 재생할 때와 배율을 바꿀 때 곱한 값을 검사하고, 넘치면 오류다.
- 핸들은 프로세스 전체에서 겹치지 않는 64비트 번호를 담는다. 다른 컴포넌트의 핸들을 넣으면 오류가 나고, 옛 재생의 통지가 새 재생과 섞이지 않는다.

`PlayClipInSlot`은 에셋을 만들지 않고 클립 하나를 슬롯에 재생한다. UE의 Play Slot Animation as Dynamic Montage에 대응한다.

세부 규칙은 6.10절이다.

| `ClipInSlotOptions` 필드 | 기본값 | 뜻 |
|---|---|---|
| `blendIn`, `blendOut` | 0.25초, Hermite | 블렌드 설정 |
| `playRate` | 1 | 재생 배율 |
| `loopCount` | 1 | 반복 횟수. 0보다 크고 유한하다. 소수를 쓸 수 있고, 정수 부분과 나머지를 세그먼트 둘로 나눈다 |
| `blendOutTriggerTime` | −1초 | 4.1절과 같다. `startPosition`과 달리 배율로 나눈 실제 재생 시간이다 |
| `startPosition` | 0초 | 반복까지 펼친 타임라인의 시작 위치. 역재생이면 끝 쪽 위치를 준다 |

## 6.2 로드

기존 단일 클립 재생처럼 `SoftObjectRef`를 받는다. 이미 로드된 컴포지션은 바로 시작한다. 아직이면 핸들을 돌려주고 `Loading` 상태로 기다렸다가 준비된 프레임에 시작한다.

- 기존 재생은 새 재생이 실제로 시작할 때 끊는다. 로드를 기다리는 동안 pose가 비지 않는다.
- 로드 중에 정지하면 시작하지 않는다.
- 로드 중에 바꾼 배율과 일시정지는 시작할 때 적용한다. 섹션과 위치는 아직 확인할 수 없으므로 바꾸려 하면 오류다.
- 같은 그룹에서 로드를 기다리는 재생보다 나중에 요청한 재생이 있으면 먼저 온 요청을 취소한다. 나중 요청의 `stopOthersInGroup`이 거짓이면 취소하지 않는다. 그룹은 로드해야 알 수 있으므로 판단하는 때는 6.9절에 있다.
- 취소되거나 로드에 실패하면 `NotStarted` 통지를 이유와 함께 낸다. 로드 실패는 Error 로그도 남긴다.
- 지연이 곤란한 컴포지션은 미리 로드해 둔다.

## 6.3 동시에 활성인 재생

1. 새 재생이 시작하면 같은 슬롯 그룹의 모든 재생을 끊는다. 끊긴 재생은 **새 재생의 블렌드 인** 시간, 곡선, 프로필로 0까지 내려간다. 이미 내려가던 재생은 6.4절을 따른다.
2. 슬롯 그룹이 다르면 서로 끊지 않는다. 단, root motion이 있는 재생은 그룹과 상관없이 하나만 활성이다. root motion이 있는 재생을 새로 시작하면 앞의 것을 끊는다. 스스로 블렌드 아웃 중인 것도 끊으므로 나중에 되돌아와 둘이 되는 일이 없다.
3. `stopOthersInGroup`이 거짓이면 1번을 하지 않는다. 이때 `ActiveAnimationComposition`은 가장 나중에 시작한 재생을 준다.
4. 새 재생이 끊는 것은 자기보다 먼저 요청한 재생뿐이다. 로드를 기다리느라 늦게 시작한 재생이 더 나중에 요청한 재생을 끊으면 로드에 걸린 시간에 따라 결과가 달라진다.

스스로 블렌드 아웃 중인 재생까지 끊는 것만 UE와 다르고 나머지는 같다. root motion이 있는 컴포지션은 어느 슬롯 트랙에든 `rootMotion.enable`이 켜진 클립이 있는 컴포지션이다. 움직임은 첫 트랙에서만 뽑는다(8.3절).

## 6.4 정지와 블렌드 아웃

- 현재 가중에서 0으로 내려가고, 0이 되면 재생이 끝난다. 블렌드 시간이 0이면 가중은 바로 0이고, `Ended`는 다음에 시간을 진행할 때(시간이 0이어도) 낸다. 끝났는지는 가중이 아니라 블렌드 시간이 다 지났는지로 판단한다. 곡선에 따라 가중이 먼저 0이 되거나 끝까지 0이 아닐 수 있기 때문이다.
- 정지 요청과 다른 재생에 의한 중단은 모두 끊김이다. 끝까지 가서 스스로 블렌드 아웃하는 것은 끊김이 아니다.
- 이미 블렌드 아웃 중인 재생을 끊으면 끊김으로 표시한다. 새 블렌드가 남은 시간보다 빨리 끝날 때만 지금 가중에서 새로 내려간다. 이때 새 블렌드에서는 시간만 가져오고 곡선과 프로필은 하던 블렌드의 것을 쓴다(UE와 같다). 아니면 하던 블렌드를 그대로 이어 간다.
- 한번 끊긴 재생은 되돌릴 수 없다. 섹션 이동, 연결 변경, 위치 지정은 오류다.
- 스스로 블렌드 아웃 중일 때 섹션을 옮기거나 연결을 바꾸면 Warning을 내고 그 순간의 가중에서 다시 블렌드 인한다.
- `autoBlendOut`이 거짓이면 끝 위치에서 가중을 유지한다. 정지 요청을 받아 가중이 0이 되어야 끝난다. 재생할 때 옵션이 에셋의 값을 덮을 수 있다. 상태의 `autoBlendOut`은 실제로 쓰는 값이고, 이어받는 쪽에 그대로 넘기면 된다.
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

처리기 안에서 재생, 정지, 이동을 불러도 된다. 비정상으로 긴 프레임이나 잘못 만든 처리기에 대비한 한도는 셋이다.

- **시간 범위는 재생마다 1024개까지.** 넘으면 위치는 정확한 값으로 옮기고, 넘친 범위의 이벤트와 root motion은 버리며 Warning을 낸다.
- **즉시 이벤트가 일으키는 이동은 재생마다 8번까지.** 넘으면 그 프레임의 남은 시간을 버리고 Error를 낸다.
- **시간이 흐르지 않은 채 이어지는 즉시 이벤트 처리는 재생기마다 256번까지.** 같은 시각의 이벤트를 부르고 나서 다시 찾는 것을 한 번으로 센다. 처리기가 구간 이벤트의 양 끝에서 배율을 뒤집거나 0초의 이벤트에서 같은 컴포지션을 다시 재생하면, 이동 없이도 같은 시각에서 끝없이 되풀이된다. 넘으면 모든 재생이 그 프레임의 남은 시간을 버리고 Error를 낸다.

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
- **섹션이 끝나는 순간에 바꾸기:** 프레임이 섹션 끝에서 정확히 끝났으면 위치는 이미 다음 섹션이다. 이때 배율이나 연결을 바꿔도 아직 내지 않은 `SectionChanged`는 다음 프레임에 나온다. 다른 곳으로 옮기면 아직 내지 않은 것을 먼저 내고 옮긴다. 섹션 끝의 즉시 이벤트를 처리하는 동안만 앞 섹션에 있는 것으로 본다(8.2절). 처리기가 돌아온 뒤에는 다음 섹션이다.
- **즉시 이벤트의 시각을 고르는 순서:** 모든 재생에서 가장 이른 것부터다. 같으면 먼저 시작한 재생이 먼저다. UE는 재생마다 프레임을 끝까지 진행하므로 재생 사이의 순서가 다르다(9장). 한 재생에서 자동 블렌드 아웃이 이벤트와 같은 시각이면 블렌드 아웃이 먼저다. 이것은 UE와 같다.
- **시각의 반올림:** 위치는 float, 시각은 double이라 위치로는 이벤트에 닿았는데 이벤트의 시각은 프레임 끝보다 아주 조금 늦을 수 있다. 닿았는지는 위치로만 정하고, 시각은 그 순간을 넘지 않게 맞춘다. 다른 재생의 이벤트에 맞춰 멈출 때도 같다. 그래서 이벤트가 프레임 사이로 빠지지 않는다.
- **즉시 구간 이벤트:** 진행 중인 것을 재생마다 기억한다. 위치를 옮겨 벗어나면 그 자리에서 끝을 먼저 낸다. 끊기면 다음 `NextImmediateEvent`가 끝부터 준다. 프레임 밖에서 정지했을 때도 부르는 쪽이 바로 꺼내 간다.
- **움직이지 않은 프레임:** 일시정지했거나 끝에 머물러 있으면 멈춘 범위(8.1절)로 진행 중인 구간 이벤트를 유지한다. 끊긴 재생은 하지 않는다.
- **구간 이벤트의 `reachedEnd`:** 한 프레임의 여러 범위에 걸리면 마지막 범위의 값을 쓴다. 섹션을 넘는 구간은 앞 범위에서 늘 거짓이기 때문이다.
- **root motion 범위:** `None`, `ActiveOnly`, `All` 가운데 하나를 `BeginFrame`에 준다. `ActiveOnly`는 활성인 동안의 움직임만, `All`은 블렌드 아웃 중의 움직임까지 재생마다 모은다. 컴포넌트의 `RootMotionMode`(8.3절)와 잇는 일과 가중을 곱하는 일은 ACM7이다.
- **할당 실패:** 조작 함수는 상태를 바꾸기 전에 필요한 자리를 모두 잡는다. `BeginFrame`이 실패하면 시간이 흐르지 않는다. 프레임 도중의 실패는 그 재생의 남은 이벤트와 root motion을 버리고 위치와 블렌드는 정확한 시각으로 옮긴다. `EndFrame`이 그 오류를 돌려준다. 통지를 넣지 못한 것도 같다. `Ended`의 자리는 재생을 시작할 때, 구간 이벤트의 끝을 낼 자리는 그 이벤트를 시작할 때 잡으므로 빠지지 않는다.
- **끝난 재생:** 핸들은 끝난 순간부터 무효다. 자료는 이벤트와 통지를 모두 꺼내 갈 때까지 살아 있다.
- **로드 중인 재생:** 재생기에는 없다. 핸들은 `AnimationCompositionHandle::Create()`로 먼저 만들고, 로드가 끝나면 그 핸들로 `Play`를 부른다. 대기와 취소(6.2절), `NotStarted`는 컴포넌트가 맡는다(6.9절).

## 6.9 컴포넌트 연결

`SkeletalMeshComponent`가 6.1절의 API를 재생기에 잇는다. 상태는 비공개 클래스 `SkeletalMeshAnimationCompositions` 하나에 모으고 처음 재생할 때 만든다. 컴포지션을 쓰지 않는 컴포넌트는 포인터 하나만 갖는다.

**자료를 갖고 있는 방식**

- 컴포넌트는 에셋마다 항목 하나를 갖는다. 항목에는 lease, 재생 자료(여러 컴포넌트가 나눠 읽는다), 이 메시와의 연결이 있다. 같은 에셋을 여러 번 재생해도 항목은 하나다.
- 재생이 끝나도 항목을 놓지 않는다. 연속 공격처럼 같은 컴포지션을 되풀이할 때 다시 읽지 않고 바로 시작하기 위해서다.
- 항목은 32개까지다. 가득 차면 기다리는 재생이 없는 것 가운데 가장 오래전에 쓴 것을 놓는다. 새 항목을 만든 뒤에 놓으므로, 없는 에셋을 재생하거나 할당에 실패해도 미리 로드한 것이 사라지지 않는다. 그래서 로드 자리는 하나 더 많은 33개다(`ComponentAnimationCompositionSlotCount`). 진행 중인 재생은 재생 자료를 스스로 쥐고 있으므로 항목을 놓아도 이어진다. 모두 기다리는 중이면 재생은 `CapacityExceeded` 오류다.
- 항목이 없어도 에셋이 이미 상주해 있으면(다른 컴포넌트나 게임이 lease를 쥐고 있으면) 그 호출 안에서 시작한다. `ComponentAssetLoader`에 상주 에셋을 바로 얻는 함수 `AcquireResident`를 더한다.
- `PreloadAnimationComposition(composition)`은 재생하지 않고 항목만 만든다.

**언제 시작하는가**

- 컴포지션과 메시가 모두 로드돼야 시작한다. 메시를 기다리는 동안도 `Loading`이다.
- 컴포지션의 스켈레톤이 메시와 다르면 시작하지 않는다. 바로 알 수 있으면 오류를 돌려주고, 기다린 뒤면 `NotStarted`다. 섹션이나 위치가 잘못된 경우도 같다.
- `enableAnimation`이 꺼져 있거나 등록되지 않았거나 다른 컴포넌트의 pose를 따르는 중이면 재생은 `Unsupported` 오류다. 이런 컴포넌트는 애니메이션 시간을 진행하지 않으므로, 받아들이면 재생이 조용히 멈춰 있게 된다. 기다리는 동안 이런 상태가 됐으면 시작하고 멈춰 있는다. 이미 진행 중이던 재생과 같다. 로드에 걸린 시간에 따라 결과가 달라지지 않게 하기 위해서다.
- 메시 참조가 비어 있거나 메시를 로드하지 못한 컴포넌트에서 재생하면 `NotReady` 오류다. 기다리는 동안 메시 로드가 실패하면 `NotStarted`(`LoadFailed`)다. 오지 않을 메시를 끝없이 기다리지 않는다.
- 파괴를 기다리는 컴포넌트에서 재생하면 `Unsupported` 오류다. 이미 기다리던 재생은 로드가 끝나도 시작하지 않고, 등록을 해제할 때 `NotStarted`(`ComponentReset`)로 끝난다. 시작하면 `Started`는 내지 못하고 `Ended`만 내게 된다.
- `animationMode`와는 상관없다. 단일 클립이 있으면 그 위에, 없으면 참조 pose 위에 재생한다.

| `NotStarted`의 이유 | 뜻 |
|---|---|
| `Stopped` | 기다리는 동안 정지했다 |
| `Replaced` | 같은 그룹의 새 재생이 대신했다 |
| `LoadFailed` | 컴포지션이나 메시를 로드하거나 읽지 못했다. 시작할 때 메모리가 모자란 것도 포함한다 |
| `SkeletonMismatch` | 메시와 스켈레톤이 다르다 |
| `InvalidOptions` | 로드하고 보니 섹션, 위치, 블렌드가 잘못됐다 |
| `ComponentReset` | 메시를 바꿨거나 컴포넌트를 해제했다 |

슬롯 그룹은 로드해야 알 수 있다. 그래서 "같은 그룹"은 두 재생의 그룹을 모두 알 때 판단한다. 기다리던 재생이 시작할 수 있게 됐을 때 같은 그룹에 더 나중에 요청한 재생이 있으면 `Replaced`로 끝낸다. 나중 요청이 `stopOthersInGroup`을 끈 것이면 세지 않는다. 나중 요청이 먼저 시작했으면 그 재생이 이미 끝났어도 센다. root motion은 그룹과 상관없이 같은 규칙이다. 기다리던 재생과 나중에 요청한 재생에 모두 root motion이 있으면 기다리던 쪽이 `Replaced`다. 블렌드 아웃 중인 상태를 이어받은 재생은 다른 재생을 끊지 않으므로 세지 않는다. 기다리다가 정지한 재생도 세지 않는다.

- `StopAnimationCompositionsInGroup`은 기다리는 재생에도 걸린다. 그룹을 이미 알면 바로 취소하고, 모르면 적어 두었다가 그룹이 같다고 밝혀지면 시작하지 않고 `Stopped`로 끝낸다.
- 메시가 준비돼 여러 재생이 한꺼번에 시작할 수 있게 되면 요청한 순서로 시작한다.

**진행**

- 단일 클립과 같은 자리에서, 같은 조건으로 진행한다. `pauseAnims`, `noSkeletonUpdate`, `enableAnimation` 끔, 다른 pose를 따르는 중이면 진행하지 않는다. UE도 같지만 `bFollowerShouldTickPose`를 켜면 따르는 중에도 진행한다. Rocks에는 이 설정이 없다. 시간에는 `globalAnimRateScale`을 곱한다.
- `suppressNotifyEventDispatch`면 이벤트를 꺼내서 버린다. 통지는 낸다. 즉시 이벤트도 버리므로 섹션을 바꾸는 처리기는 불리지 않는다.
- 메시 사본이 바뀌어 생긴 이벤트와 통지는 물리 상태까지 새 메시로 바꾼 뒤에 낸다. 처리기가 새 메시와 옛 물리 body를 함께 보지 않는다. 사본만 지웠을 때도 그 함수 안에서 낸다. 진행이 멈춘 컴포넌트에는 다음 프레임의 처리가 없기 때문이다.
- 단일 클립의 이벤트를 먼저 부르고 컴포지션의 이벤트와 통지를 부른다.

**처리기를 부르는 규칙**

- 이벤트는 `clipEvent`로 낸다. `SkeletalMeshClipEvent`에 재생 핸들을 더한다. 단일 클립이면 빈 핸들이다.
- 한 프레임의 처리는 시간을 진행할 때 시작해 통지를 모두 낼 때 끝난다. 그 사이에 단일 클립의 처리기가 조작 함수를 불러도 결과는 컴포지션의 차례에 나온다.
- 꺼내 가는 반복문은 한 번에 하나만 돈다. 처리기 안에서 부른 조작 함수가 만든 것은 바깥 반복문이 이어서 낸다. 처리기 밖에서 부른 조작 함수는 그 안에서 모두 낸다.
- `Started`와 `NotStarted`는 재생기를 거치지 않고 컴포넌트가 바로 낸다. 처리기 안에서도 그렇다. `Started`는 그 재생의 첫 통지이고, 새 재생에 끊긴 재생의 `BlendingOut`보다 먼저다. `Started`를 받는 쪽이 여럿이면 모두에게 낸 뒤에 다음 것을 낸다.
- 한 번에 내는 통지는 1024개까지다. `SectionChanged` 처리기가 늘 섹션을 옮기면 끝나지 않기 때문이다. 넘으면 Error를 내고 나머지는 다음 프레임에 낸다. 버리지 않는다.
- `allAnimationCompositionsEnded`는 마지막 재생의 `Ended`를 낸 뒤, 진행 중인 재생이 하나도 없으면 낸다. 기다리는 재생은 시작하지 않았으므로 세지 않는다. UE와 같다.
- 처리기가 컴포넌트를 파괴했으면 구간 이벤트의 끝과 `Ended`, `NotStarted`만 낸다.

**끝내기**

- 다른 메시로 바꾸거나 등록을 해제하면 모든 재생을 바로 끝내고 기다리던 것을 취소한다. UE도 메시를 바꾸면 애니메이션 인스턴스를 새로 만들거나 다시 초기화하면서 AnimMontage를 끝낸다(`bReinitPose`가 기본값일 때).
- 이때 `Ended`나 `NotStarted` 처리기가 새로 요청한 재생은 취소하지 않는다. 새 메시가 오면 시작한다. 등록을 해제하는 중이면 재생은 `Unsupported` 오류다.
- World가 철거되는 중이면 처리기를 부르지 않는다. 단일 클립의 이벤트와 같다.
- 같은 메시의 사본만 새로 온 경우(다시 로드)에도 연결이 옛 사본의 것이므로 진행 중인 재생을 끝낸다. 기다리던 재생은 새 사본으로 이어서 기다린다.
- `enableAnimation`을 끄면 멈춘 채로 있다가 다시 켜면 이어진다.

## 6.10 클립 하나를 슬롯에 재생하기

`PlayClipInSlot`은 클립 하나로 재생 자료를 만들어 6.8절 재생기에 넘긴다. 에셋이 없을 뿐 컴포지션 재생과 같으므로 핸들, 조작 함수, 통지, 로드 대기, 그룹 규칙이 모두 그대로다. 같은 그룹의 앞 재생은 늘 끊는다. UE도 그렇다.

**만드는 자료**

- 섹션은 0초의 `Default` 하나이고 다음 섹션은 없다. 트랙은 `slot` 하나다. 끝없이 반복하려면 `SetNextAnimationCompositionSection(handle, "Default", "Default")`를 부른다.
- `loopCount`의 정수 부분은 클립 전체를 그만큼 반복하는 세그먼트 하나가 되고, 나머지가 있으면 그 비율만큼 재생하는 세그먼트를 뒤에 붙인다. 1보다 작으면 뒤의 것만 있다. 정수면 나머지 세그먼트를 만들지 않는다.
- 나머지 세그먼트는 앞의 반복에 이어지는 부분이다. 클립의 `rateScale`이 음수면 클립을 끝에서부터 거꾸로 재생하므로 클립의 뒤쪽 범위를 쓴다. UE는 이때도 앞쪽 범위를 써서 이어지는 곳에서 pose가 튄다(9장).
- 클립의 `rateScale`은 세그먼트 배율에, `playRate`는 재생 배율에 들어간다.
- root motion과 가산 설정은 클립의 것이다. root motion이 켜진 클립이면 6.3절의 2번도 적용한다.
- 통지와 상태의 에셋(`AnimationCompositionChange::composition`, `AnimationCompositionStatus::asset`)은 클립의 id다.

**오류를 알리는 때**

- 부른 즉시 `InvalidArgument`: 슬롯 이름이 비었음, `playRate`나 `blendOutTriggerTime`이 유한하지 않음, `loopCount`가 0 이하이거나 유한하지 않거나 정수 부분이 32비트를 넘음, 블렌드 시간이 음수이거나 유한하지 않음, `startPosition`이 음수이거나 유한하지 않음. `Custom` 커브의 규칙은 6.1절과 같다.
- 로드해야 아는 것: 스켈레톤에 없는 슬롯은 `NotFound`, 길이를 넘은 `startPosition`과 float로 나타낼 수 없는 길이는 `InvalidArgument`다. 기다린 뒤에 알게 되면 `NotStarted`(`InvalidOptions`)다. UE는 없는 슬롯을 스켈레톤에 등록하지만 여기서는 컴포지션 에셋과 같이 거부한다(9장).
- 클립의 `rateScale`이 0이거나 유한하지 않은 것, 길이가 0인 것, 가산 기준 클립의 스켈레톤이 다른 것은 클립을 읽을 때의 오류다. 기다린 뒤면 `LoadFailed`다.
- 스켈레톤에 있는 슬롯이라도 컴포넌트에 그 슬롯의 레이어가 없으면 7.2절과 같이 Warning을 낸다.

**자료를 나눠 쓰는 방식**

- 클립도 6.9절의 항목 하나를 쓴다. 32개 한도와 놓는 순서를 컴포지션과 함께 센다. 슬롯이나 설정을 바꿔 재생해도 항목은 하나이고 메시와의 연결도 하나다.
- 항목이 갖는 것은 `AnimationSlotClipData`다. 재생 데이터를 읽은 클립(가산이면 기준 클립도), 스켈레톤의 슬롯과 그룹 이름이 있다. 여러 컴포넌트가 나눠 읽는다.
- 재생마다 새로 만드는 것은 섹션, 트랙, 세그먼트, 블렌드뿐이다. 클립의 재생 데이터는 복사하지 않고 함께 쥔다. 그래서 `SharedAnimationClip`은 `AnimationClipData`를 값이 아니라 공유 포인터로 갖는다(4.5절).
- 한 에셋 id를 컴포지션과 클립으로 함께 재생하려 하면 `TypeMismatch`다.
- `PreloadSlotClip(clip)`은 재생하지 않고 항목만 만든다.

UE의 `StopSlotAnimation`과 `IsPlayingSlotAnimation`은 핸들로 `StopAnimationComposition`과 `FindAnimationComposition`을 부르면 된다.

## 6.11 Sparks 노출

Sparks에서 컴포지션을 재생하고, 조작하고, 이벤트와 통지를 받는다. UE Blueprint의 `Montage_*` 노드와 `UAnimInstance`의 델리게이트에 대응한다.

Sparks에는 `Name` 타입이 없고 엔진 구조체를 만들 수도 없다([SparksBinding](../SparksBinding.ko.md) B4, 5절). 그래서 C++ 함수 가운데 이름이나 옵션 구조체를 받는 것은 스크립트용 함수를 따로 둔다. C++ 이름은 `Script`로 시작하고 private이다. Sparks 이름은 C++ 함수와 같다.

| Sparks 함수(`SkeletalMeshComponent`) | 돌려주는 값 |
|---|---|
| `PlayAnimationComposition(composition, playRate, startSection: string)` | `Result<AnimationCompositionHandle>` |
| `PlayAnimationCompositionFrom(composition, playRate, startPosition, stopOthersInGroup, blendInTime: float32?)` | 위와 같음 |
| `PlayClipInSlot(clip, slot: string, blendInTime, blendOutTime, playRate, loopCount, blendOutTriggerTime, startPosition)` | 위와 같음 |
| `PreloadAnimationComposition(composition)`, `PreloadSlotClip(clip)` | `Result<void>` |
| `StopAnimationComposition(handle, blendOutTime: float32?)` | `Result<void>` |
| `StopAnimationCompositionsInGroup(slotGroup: string, blendOutTime: float32?)` | `Result<void>` |
| `StopAllAnimationCompositions(blendOutTime: float32?)` | `Result<void>` |
| `JumpToAnimationCompositionSection(handle, section: string)` | `Result<void>` |
| `SetNextAnimationCompositionSection(handle, section: string, next: string)` | `Result<void>` |
| `SetAnimationCompositionPosition(handle, seconds, fireEvents)`, `SetAnimationCompositionPlayRate(handle, rate)`, `SetAnimationCompositionPaused(handle, paused)` | `Result<void>` |
| `FindAnimationComposition(handle)` | `AnimationCompositionStatus?` |
| `ActiveAnimationComposition(slotGroup: string)` | `AnimationCompositionHandle?` |

- 오류와 규칙은 C++ 함수와 같다. 빈 문자열은 빈 이름이다. `startSection`이 비면 첫 섹션이고, `next`가 비면 연결을 끊는다.
- 문자열은 World의 이름 pool에 넣어 이름으로 바꾼다. `ActiveAnimationComposition`은 찾기만 하고 넣지 않는다. World에 없는 컴포넌트거나 World에 이름 pool이 없으면 `Unsupported`다. 게임의 World에는 엔진의 pool이 늘 있다.
- 핸들은 `Id`를 읽을 수 있는 값이다. 스크립트가 필드에 담아 두고 이벤트의 핸들과 `Id`로 비교한다. 리플렉션 타입이어야 하므로 `Animation` 모듈로 옮긴다(`<Animation/Composition/AnimationCompositionHandle.h>`).
- `AnimationCompositionStatus`는 C++ `AnimationCompositionScriptStatus`다. `Loading`, `Section`(문자열), `Position`, `PlayRate`, `Paused`, `ReachedEnd`, `Weight`, `BlendingOut`이 있다. 문자열을 할당하지 못하면 Warning을 내고 값이 없다.
- 에셋은 `Soft<AnimationComposition>?`와 `Soft<AnimationClip>?`로 받는다. 두 에셋 타입을 스크립트에 노출한다.
- 블렌드 곡선과 커브, `resume`은 받지 않는다. 시간만 준 블렌드의 곡선은 `Hermite`다. 엔진 구조체를 스크립트에서 만들 수 있게 되면 옵션 구조체를 그대로 받는다.

| Sparks 이벤트 | 인자 |
|---|---|
| `AnimationCompositionChanged` | `change: AnimationCompositionChange, section: string` |
| `ClipEvent` | `name: string, type: string, clipEvent: SkeletalMeshClipEvent` |
| `AllAnimationCompositionsEnded` | `mesh: SkeletalMeshComponent?` |

- **처리기가 도는 때.** Sparks 처리기는 이벤트를 내는 순간에 돌지 않는다. 다음 스크립트 단계에 낸 순서대로 돈다(Sparks 언어 5.4절). 대개 같은 프레임이고 늦으면 다음 프레임이다. 그 사이에 시간이 더 흘렀거나 재생이 끝났을 수 있으므로 조작 함수의 오류를 볼 수 있다.
- 스크립트가 직접 부른 재생의 `Started`는 그 코드가 끝난 뒤에 온다. 돌려받은 핸들을 필드에 담은 다음에 받게 된다.
- `Ended`를 받고 하던 일을 정리할 때는 `Id`를 비교한다. C++의 `Ended` 처리기가 새 재생을 시작하면 새 재생의 `Started`가 옛 재생의 `Ended`보다 먼저 온다.
- 앞의 둘은 이름을 문자열로 넘기는 스크립트용 이벤트다. C++ 이벤트를 낸 바로 뒤에 낸다. 연결된 처리기가 없으면 문자열을 만들지 않는다. C++ 처리기가 컴포넌트를 파괴했으면 6.9절의 규칙을 다시 본다.
- 문자열을 할당하지 못하면 Warning을 내고 그 이벤트를 스크립트에 내지 않는다. 빈 이름으로 내면 다른 이벤트로 잘못 처리할 수 있다.
- `ClipEvent`는 단일 클립의 이벤트도 받는다. 이때 `clipEvent.Composition.Id`는 0이다. 이벤트의 시간은 `EventTime`이다(`Time`은 Sparks의 예약 이름이다). 즉시 이벤트도 다음 스크립트 단계에 받는다. 그래서 처리기에서 섹션을 바로 옮기면 C++과 달리 그 프레임의 남은 시간은 옛 섹션에서 흐른다. 정확한 자리에서 갈라져야 하면 섹션이 끝나기 전에 `SetNextAnimationCompositionSection`으로 다음 섹션을 정한다. 섹션의 끝은 재생기가 정확히 처리한다. 아래 예가 그렇게 한다.

```
class Fighter : Actor {
    @edit var Body: SkeletalMeshComponent?;
    @edit var Attack: Soft<AnimationComposition>?;
    var ComboQueued: bool = false;

    on Body.ClipEvent(name: string, _: string, clipEvent: SkeletalMeshClipEvent) {
        if (name == "ComboWindow" && ComboQueued) {
            if (let mesh = Body) {
                _ = mesh.SetNextAnimationCompositionSection(clipEvent.Composition, "Swing1", "Swing2");
            }
        }
    }
}
```

## 6.12 컴포지션끼리 맞추기

재생 하나가 다른 재생의 시간을 그대로 따르게 한다. 두 캐릭터가 함께 하는 동작(잡기, 처치, 악수)이나 몸과 무기가 따로 재생하는 컴포지션을 한 박자로 움직일 때 쓴다. UE의 `MontageSync_Follow`에 대응한다. 이끄는 재생을 leader, 따르는 재생을 follower라고 부른다.

```cpp
// SkeletalMeshComponent
Result<void> FollowAnimationComposition(
    AnimationCompositionHandle handle, ObjectHandle leaderMesh, AnimationCompositionHandle leader);
Result<void> StopFollowingAnimationComposition(AnimationCompositionHandle handle);

// AnimationCompositionPlayStatus에 더하는 필드
AnimationCompositionHandle leader;   // 따르는 재생. 없으면 null
```

```cpp
// 사용 예: 처치 동작. 섹션과 시간이 같은 컴포지션 둘을 함께 재생한다.
auto attack = attackerMesh.PlayAnimationComposition(attackerComposition);
auto hit = victimMesh.PlayAnimationComposition(victimComposition);
if (attack && hit) {
    (void)victimMesh.FollowAnimationComposition(hit.Value(), attackerMesh.Handle(), attack.Value());
}
```

- leader는 같은 World의 아무 `SkeletalMeshComponent`의 재생이다. 자기 컴포넌트의 다른 재생도 된다.
- follower의 leader는 하나다. 이미 따르고 있으면 새 leader로 바뀐다. leader 하나를 여럿이 따를 수 있고, follower가 다른 재생의 leader여도 된다.
- 따르기 시작하면 follower는 그 자리에서 leader의 위치로 간다. 건너뛴 구간의 이벤트와 움직임은 없다.
- 로드를 기다리는 재생도 leader나 follower로 쓸 수 있다. leader가 시작할 때까지 follower는 제자리에 머문다. leader가 시작하지 못하면 관계가 풀린다. 관계는 맺을 때만 검사하므로, follower가 로드를 마쳤을 때 leader가 블렌드 아웃 중이어도 따른다.
- 따르지 않는 재생에 `StopFollowingAnimationComposition`을 부르면 아무 일도 하지 않고 성공이다.

| 오류(실패하면 앞의 관계가 그대로다) | 언제 |
|---|---|
| `StaleHandle` | 어느 쪽이든 끝난 재생이거나, `leaderMesh`가 이 World의 `SkeletalMeshComponent`가 아니다 |
| `Unsupported` | 어느 쪽이든 끊겼거나 블렌드 아웃 중이다 |
| `InvalidArgument` | 자기 자신을 따르려 한다 |
| `CycleDetected` | 따르는 관계가 고리가 된다 |

### 6.12.1 맞추는 것

| 값 | 따르는 동안 |
|---|---|
| 위치와 섹션 | leader와 같은 위치(초)다. 섹션은 이름으로 짝짓는다. 이름이 같은 섹션이 없거나 그 섹션에 이 위치가 없으면 이 위치가 놓인 섹션이다. 길이를 넘는 위치는 끝으로 자른다 |
| 빠르기 | 자기 시간으로 가지 않고 leader가 지나간 만큼 간다. 에셋의 `rateScale`, `globalAnimRateScale`, 시간 늘이기(5.5절)가 서로 달라도 같다 |
| 일시정지 | leader가 멈추면 follower의 위치도 멈춘다. leader가 시간을 진행하지 않는 동안(`pauseAnims`, 8.4절의 보이지 않는 메시)도 같다 |
| `playRate` | leader의 값을 옮겨 적는다. 상태에서 읽히고, 풀린 뒤에도 남는다 |
| 섹션의 연결 | 이름이 같은 섹션마다 leader의 다음 섹션으로 바꾼다. 그 이름이 follower에 없으면 연결을 끊는다. 지나갈 길은 leader가 정하므로, 이 연결은 블렌드 아웃을 언제 시작할지 구할 때와 풀린 뒤에 쓴다 |
| 자동 블렌드 아웃의 취소 | leader에서 섹션을 옮기거나 연결을 바꾸면(6.5절) 스스로 블렌드 아웃하던 follower도 다시 블렌드 인한다 |

- **블렌드와 정지는 맞추지 않는다.** 가중은 각자의 설정과 시간으로 흐른다. leader를 정지하거나 leader가 끝나도 follower는 정지하지 않는다.
- **자동 블렌드 아웃.** 시작하는 때는 follower의 설정과 leader의 빠르기로 구한다. 따르는 재생은 프레임이 끝날 때 시작하므로 혼자 재생할 때보다 한 프레임까지 늦다. 그만큼 짧게 내려가므로 끝나는 시각은 같다.
- **직접 조작.** 따르는 동안 follower의 섹션, 위치, 연결, 배율, 일시정지를 바꾸는 함수는 `Unsupported`다. 받아들여도 다음 프레임에 leader의 값으로 돌아가기 때문이다. 정지는 된다.
- **이벤트.** follower는 자기 에셋의 이벤트를 낸다. leader에 `fireEvents`로 위치를 옮겨도 follower는 그 이벤트를 내지 않는다.
- **풀리는 때.** leader나 follower가 끝나거나, 어느 쪽의 컴포넌트가 사라지거나, `StopFollowingAnimationComposition`을 부르면 풀린다. 어느 쪽이 블렌드 아웃하거나 끊겨도 끝날 때까지는 이어진다. 풀린 follower는 그 자리에서 마지막 `playRate`와 자기 에셋의 `rateScale`로 재생한다.
- 두 컴포지션은 섹션의 이름과 시간이 같게 만든다. leader가 지나간 구간이 follower의 한 섹션에 들어맞지 않으면 그 구간의 끝으로 옮기기만 한다. 그 사이의 이벤트와 움직임은 나오지 않는다.

### 6.12.2 지나간 구간

재생은 지나간 구간을 순서대로 기억한다. 구간은 섹션, 시작 위치, 끝 위치다. 섹션이나 위치를 옮기면 길이가 0인 구간을 적는다. follower는 자기 시간으로 나아가지 않고 이 구간을 그대로 지나간다. 그래서 두 재생의 위치는 값까지 같고, follower의 이벤트와 root motion은 빠지거나 되풀이되지 않는다.

follower의 한 프레임은 다음 순서다.

1. 지난번 뒤에 쌓인 leader의 구간을 가져온다. 배율, 연결, 블렌드 아웃의 취소도 옮겨 적는다.
2. 구간을 하나씩 지나가며 자기 이벤트와 root motion을 모은다. 즉시 이벤트를 만나면 거기서 멈춰 처리기를 부르고 나머지를 잇는다. leader가 섹션에 들어갔으면 follower도 `SectionChanged`를 낸다.
3. 자기 시간만큼 블렌드를 진행하고, 끝날 때가 됐으면 끝난다.

- 구간이 없으면 위치는 그대로다. 블렌드는 흐른다.
- **흘러 들어간 길이 0인 구간.** 섹션에 들어간 뒤 남은 시간이 위치를 바꾸지 못할 만큼 짧으면 leader의 구간은 길이가 0이다. 시간이 흘러 지나간 구간에는 표시를 남긴다. follower는 이 구간을 옮긴 것으로 보지 않고 leader와 같이 일반 이벤트를 모은다. 즉시 이벤트는 다음에 움직일 때 본다. 그러지 않으면 이어지던 구간 이벤트가 한 번 끝나고, 즉시 이벤트가 한 프레임 일찍 나온다.
- **구간의 확정.** 재생은 `EndFrame`에서, 그리고 메시가 pose를 계산하기 바로 전에 구간을 확정한다. 다른 메시의 follower는 확정된 구간만 가져간다. 그래서 leader가 pose를 계산한 뒤에 섹션을 옮겨도, 화면의 두 자세는 같은 위치다. 옮긴 것은 다음 프레임에 함께 보인다.
- **기억하는 양.** 재생마다 최근 구간 64개다. follower의 Tick 간격이 길어 밀린 구간이 이보다 많거나, 한 프레임에 이보다 많이 지나갔으면 follower는 leader의 위치로 바로 옮기고 Warning을 낸다.
- **진행하지 않은 follower.** follower의 컴포넌트가 Tick했지만 시간을 진행하지 않았으면(`pauseAnims`, 보이지 않음) 그동안 다른 메시의 leader가 지나간 구간을 버린다. 버린 것이 있으면 다시 진행할 때 leader의 위치로 옮긴다. 밀린 이벤트와 움직임이 한꺼번에 나오지 않는다. 둘이 함께 멈췄으면 버릴 것이 없어 이벤트가 빠지지 않는다.
- **같은 컴포넌트.** 한 프레임을 둘로 나눈다. 따르지 않는 재생을 프레임 끝까지 진행한 뒤, follower를 관계의 순서대로 진행한다. 그래서 follower의 즉시 이벤트 처리기가 보는 다른 재생은 이미 프레임의 끝에 있다. 6.6절의 "모든 재생이 같은 시각에 있다"의 예외다.
- leader가 프레임 도중에 끝나면 follower는 leader의 마지막 구간까지 지나가고, 다음 프레임부터 스스로 간다.

### 6.12.3 Tick 순서

follower가 leader보다 먼저 진행하면 앞 프레임의 구간을 지나간다. 빠지거나 되풀이되는 것은 없지만 늘 한 프레임 늦다. 그래서 컴포넌트가 순서를 저절로 정한다.

- 따르는 동안 follower의 메시는 leader의 메시보다 나중에 Tick한다.
- follower의 Actor가 움직임을 스스로 가져가고(`ConsumesRootMotion`) 메시가 root motion을 재생 중이면, 그 Actor를 옮기는 이동 컴포넌트도 leader의 메시보다 나중에 Tick한다. 이때 애니메이션의 시간은 이동 컴포넌트의 Tick에서 진행하기 때문이다(8.3.2절). 이동 컴포넌트가 leader의 메시보다 이른 단계에서 Tick하면 걸지 않는다.
- 간선의 출처는 `TickEdgeSource::Timing`이다(EngineRuntime 15장). leader pose와 그래프의 입력은 `Framework`, Motion Warping의 목표는 `Target`을 쓴다. 출처가 다르므로 한쪽을 풀어도 다른 쪽의 간선이 남는다.
- 관계가 풀리면 간선을 뗀다.
- 간선이 순환하면 World가 Warning을 내고 걸지 않는다. 그동안 follower는 한 프레임 늦는다. 막던 간선이 없어지면 World가 건다. 흔한 경우는 둘이다.
  - leader가 follower에 붙어 있다.
  - Motion Warping이 leader를 follower 쪽으로 맞춘다(먼저 걸린 간선이 남는다). 따르기를 먼저 부르면 메시의 순서가 지켜지고, 목표의 자리가 한 프레임 늦는다.

### 6.12.4 Sparks

| Sparks 함수(`SkeletalMeshComponent`) | 돌려주는 값 |
|---|---|
| `FollowAnimationComposition(handle, leaderMesh: SkeletalMeshComponent?, leader)` | `Result<void>` |
| `StopFollowingAnimationComposition(handle)` | `Result<void>` |

### 6.12.5 재생기

계산은 `AnimationRuntime`에 둔다. World 없이 시험할 수 있다. 컴포넌트는 관계와 간선을 들고, 다른 메시의 leader를 찾아 넘긴다.

```cpp
// AnimationCompositionPlayer
// handle이 leader를 따르게 하고 leader의 지금 위치로 옮긴다. leaderPlayer는 이 재생기여도 된다.
// 블렌드 아웃 중인 재생도 된다. 막는 것은 컴포넌트다.
Result<void> Follow(AnimationCompositionHandle handle,
                    const AnimationCompositionPlayer& leaderPlayer,
                    AnimationCompositionHandle leader);
// 다른 재생기의 leader가 지나간 구간을 가져온다. BeginFrame 바로 앞에 부른다. leader가 이 재생기에
// 있으면 프레임 안에서 저절로 가져온다.
Result<void> TakeLeaderPath(AnimationCompositionHandle handle,
                            const AnimationCompositionPlayer& leaderPlayer);
// leader를 기다리는 동안 제자리에 머물게 한다.
Result<void> HoldForLeader(AnimationCompositionHandle handle, AnimationCompositionHandle leader);
// 따르기를 그만두고 스스로 진행한다.
Result<void> StopFollowing(AnimationCompositionHandle handle);
// 시간을 진행하지 않은 프레임에 TakeLeaderPath 다음에 부른다. 가져온 구간을 버린다.
void ForgetLeaderPaths();
// 지금까지 지나간 구간을 확정한다. EndFrame도 부른다.
void SealPaths();
```
