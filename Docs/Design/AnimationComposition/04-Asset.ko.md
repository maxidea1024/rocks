# 4. 에셋

`AnimationComposition`은 `AnimationAsset`을 상속하고 스켈레톤 하나를 가리킨다.

## 4.1 구조

```cpp
struct AnimationCompositionSegment {
    uint32 clip = 0;                 // AnimationComposition::clips의 번호
    float clipStartTime = 0.0f;      // 클립에서 쓸 시작(초)
    float clipEndTime = 0.0f;        // 클립에서 쓸 끝(초)
    float playRate = 1.0f;           // 음수면 역재생
    uint32 loopCount = 1;
};

struct AnimationCompositionSlotTrack {
    Name slot;
    Array<AnimationCompositionSegment> segments;   // 앞에서부터 빈틈없이 이어진다
};

struct AnimationCompositionSection {
    Name name;
    float startTime = 0.0f;          // 타임라인 기준(초)
    Name nextSection;                // 비어 있으면 여기서 끝난다
};

struct AnimationCompositionBlend {
    float time = 0.25f;              // 초
    BlendEasing easing = BlendEasing::Hermite;
    ObjectRef<FloatCurveAsset> customCurve;   // easing이 Custom일 때
};
```

`AnimationComposition`의 필드는 다음과 같다.

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `clips` | 비어 있음 | 세그먼트가 쓰는 클립 목록. 같은 클립은 한 번만 넣는다 |
| `slotTracks` | `DefaultSlot` 트랙 하나 | 슬롯 트랙. 첫 트랙이 root motion을 낸다 |
| `sections` | `Default` 섹션 하나, 0초 | 시작 시간 순서 |
| `events` | 비어 있음 | 컴포지션 자체의 `ClipEvent` 목록 |
| `curves` | 비어 있음 | 컴포지션 자체의 `ClipCurve` 목록 |
| `blendIn`, `blendOut` | 0.25초, Hermite | 블렌드 설정 |
| `blendOutTriggerTime` | −1초 | 음수면 블렌드 아웃이 컴포지션 끝과 함께 끝난다. 0 이상이면 끝에서 이만큼 앞에서 시작한다 |
| `autoBlendOut` | 참 | 거짓이면 끝 pose를 유지하며 정지 요청을 기다린다 |
| `rateScale` | 1 | 재생 배율에 곱한다 |

`BlendEasing`은 UE의 곡선 15가지를 모두 갖는다: Linear, Cubic, Hermite, Sinusoidal, 2~5차 InOut, Circular In/Out/InOut, Exponential In/Out/InOut, Custom.

**클립을 목록으로 따로 두는 이유.** 참조를 가진 구조체의 배열 안에는 참조 배열을 다시 둘 수 없다([리플렉션](../ReflectionFoundations.ko.md) 4.3절). 세그먼트가 클립을 직접 가리키면 트랙 배열 안의 세그먼트 배열을 만들 수 없으므로, 참조는 에셋의 `clips`에 모으고 세그먼트는 그 번호를 갖는다. 클립마다 한 번만 만드는 재생 자료(4.5절)도 이 번호를 그대로 쓴다. `AddAnimationCompositionClip`이 이미 있는 클립이면 그 번호를, 없으면 끝에 더하고 새 번호를 돌려준다.

**기본값을 채우는 때.** 이름을 만들려면 `NamePool`이 필요하고 할당도 실패할 수 있어 생성자는 기본 트랙과 섹션을 만들지 못한다. 새 에셋을 만드는 쪽이 `InitializeAnimationComposition`을 부른다. 부르지 않은 빈 에셋은 4.3절 검증이 거부한다.

## 4.2 길이와 시간

- 세그먼트 길이 = `loopCount` × (`clipEndTime` − `clipStartTime`) ÷ |클립 `rateScale` × `playRate`|.
- 세그먼트의 타임라인 시작은 저장하지 않고 앞 세그먼트의 길이를 더해 구한다. UE는 저장한 뒤 빈틈을 접는다. 저장하지 않으면 빈틈이나 겹침이 생길 수 없다.
- 컴포지션 길이는 가장 긴 슬롯 트랙의 길이다. 짧은 트랙은 끝난 뒤 마지막 pose를 유지한다. UE와 같다.
- 두 세그먼트가 만나는 시간에는 뒤 세그먼트를 쓴다. 단, 재생이 바로 그 시간에서 끝에 닿아 머물러 있으면 앞 세그먼트를 쓴다.
- 섹션의 범위는 자기 시작부터 다음에 놓인 섹션의 시작까지다. 마지막 섹션은 컴포지션 끝까지다.

## 4.3 검증

쿠킹과 로드에서 같은 함수(`ValidateAnimationComposition`)로 검사하고, 어기면 어느 항목인지 알리며 실패한다. 저장은 막지 않는다. UE처럼 만들다 만 에셋도 저장할 수 있어야 작업을 잃지 않는다. 편집기는 저장할 때 같은 함수로 검사해 문제를 보인다(ACM10).

- 슬롯 트랙이 하나 이상이고 컴포지션 길이가 0보다 크다.
- 슬롯은 스켈레톤에 있고, 한 컴포지션 안에서 겹치지 않으며, 모두 같은 슬롯 그룹에 속한다. `DefaultGroup`의 `DefaultSlot`은 스켈레톤에 적혀 있지 않아도 항상 있다.
- `clips`에는 빈 참조와 같은 클립이 없고, 모든 클립을 세그먼트 하나 이상이 쓴다. 쓰지 않는 클립이 남으면 쿠킹 결과에 따라 들어가기 때문이다.
- 세그먼트의 `clip`은 `clips` 범위 안이다.
- 클립의 스켈레톤이 컴포지션과 같다. 지금 단일 클립 재생과 같은 규칙이다.
- 한 슬롯 트랙의 세그먼트는 가산 종류(`AdditiveType`)가 모두 같다.
- 세그먼트는 0 ≤ `clipStartTime` < `clipEndTime` ≤ 클립 길이이고 `clipStartTime` < 클립 길이다. 배율은 유한하고 0이 아니며, 반복은 1 이상이다.
- 컴포지션의 길이와 트랙 길이는 float로 나타낼 수 있다. 컴포지션 길이는 float로 바꾼 뒤에도 0보다 크다.
- 섹션이 하나 이상 있고 첫 섹션은 0초에 시작한다. 섹션 이름은 비어 있지 않고 겹치지 않는다. 시작 시간은 서로 다르고 컴포지션 길이보다 작다. 재생은 길이를 float로 쓰므로 float로 바꾼 길이와 비교한다. 그러지 않으면 내림 때문에 길이가 0인 마지막 섹션이 생길 수 있다.
- `nextSection`은 비어 있거나 있는 섹션을 가리킨다.
- 자체 이벤트와 커브는 클립과 같은 규칙을 지킨다: 시간과 끝이 길이 안, (시간, 트랙) 순서, 확률 0~1, 커브 이름이 비지 않고 겹치지 않음.
- 블렌드 시간은 유한하고 0 이상이다. 곡선이 Custom이면 `customCurve`가 있어야 한다. UE는 커브가 없으면 말없이 Linear를 쓴다. `blendOutTriggerTime`과 `rateScale`은 유한하다.
- 즉시 이벤트는 컴포지션의 `events`에서만 쓴다. 클립의 이벤트에 있으면 클립 검증이 거부한다(`ClipIssue::ImmediateEvent`).

**길이와 비교할 때의 허용 오차.** 저장하는 시간은 float이고 길이는 double로 계산한다. 클립을 다른 frame rate로 쿠킹하면 같은 길이라도 마지막 자리가 달라질 수 있다. 그래서 "길이 이하"는 0.0001초(`AnimationCompositionTimeTolerance`)까지 넘는 것을 받는다. 평가는 클립 끝을 넘지 않게 자른다. 세그먼트의 시작에는 허용 오차를 주지 않는다. 시작이 클립 끝에 있으면 자른 뒤 남는 구간이 없기 때문이다.

**다시 쿠킹하는 때.** 검증이 클립의 길이, 배율, 가산 종류와 스켈레톤의 슬롯 그룹을 읽으므로 클립과 스켈레톤을 Build 의존으로 선언한다. 클립이 짧아지면 컴포지션을 다시 쿠킹할 때 바로 드러난다.

## 4.4 섹션과 이벤트의 기준

섹션과 자체 이벤트의 시간은 타임라인 기준 초가 정본이다. UE의 Link Method(Absolute, Relative, Proportional)는 세그먼트를 옮길 때 시간을 어떻게 고칠지 정하는 편집 기능이므로 편집기 전용 필드로 둔다. 런타임은 읽지 않는다.

## 4.5 재생 자료

에셋은 클립을 `ObjectRef`로 가리키고, 이것을 푸는 일은 에셋을 소유한 스레드에서만 할 수 있다. 재생과 네트워크 예측은 그럴 수 없으므로 로드가 끝날 때 바뀌지 않는 값을 만들어 여러 컴포넌트가 나눠 읽는다.

| 타입 | 내용 | 만드는 때 |
|---|---|---|
| `AnimationCompositionData` | 섹션, 세그먼트, 자체 이벤트와 커브, 푼 블렌드 곡선, 클립마다 재생 데이터·이벤트·가산 정보 | 로드가 끝날 때 한 번 |
| `AnimationCompositionBinding` | 클립마다 메시 스켈레톤과의 본 연결(`ClipBinding`), 가산 클립의 기준 pose | 메시마다 한 번 |

클립 하나의 자료는 지금 `WorldIntegration`의 `AnimationClipShared`가 갖고 있다. 이 가운데 재생에 필요한 부분을 `AnimationRuntime`의 `AnimationClipData`로 내려 단일 클립 재생과 함께 쓴다. 가산 클립은 기준 클립까지 로드한다.
