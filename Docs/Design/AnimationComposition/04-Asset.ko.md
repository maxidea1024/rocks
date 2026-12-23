# 4. 에셋

`AnimationComposition`은 `AnimationAsset`을 상속하고 스켈레톤 하나를 가리킨다.

## 4.1 구조

```cpp
struct AnimationCompositionSegment {
    ObjectRef<AnimationClip> clip;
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
| `slotTracks` | `DefaultSlot` 트랙 하나 | 슬롯 트랙. 첫 트랙이 root motion을 낸다 |
| `sections` | `Default` 섹션 하나, 0초 | 시작 시간 순서 |
| `events` | 비어 있음 | 컴포지션 자체의 `ClipEvent` 목록 |
| `curves` | 비어 있음 | 컴포지션 자체의 `ClipCurve` 목록 |
| `blendIn`, `blendOut` | 0.25초, Hermite | 블렌드 설정 |
| `blendOutTriggerTime` | −1초 | 음수면 블렌드 아웃이 컴포지션 끝과 함께 끝난다. 0 이상이면 끝에서 이만큼 앞에서 시작한다 |
| `autoBlendOut` | 참 | 거짓이면 끝 pose를 유지하며 정지 요청을 기다린다 |
| `rateScale` | 1 | 재생 배율에 곱한다 |

`BlendEasing`은 UE의 곡선 15가지를 모두 갖는다: Linear, Cubic, Hermite, Sinusoidal, 2~5차 InOut, Circular In/Out/InOut, Exponential In/Out/InOut, Custom.

## 4.2 길이와 시간

- 세그먼트 길이 = `loopCount` × (`clipEndTime` − `clipStartTime`) ÷ |클립 `rateScale` × `playRate`|.
- 세그먼트의 타임라인 시작은 저장하지 않고 앞 세그먼트의 길이를 더해 구한다. UE는 저장한 뒤 빈틈을 접는다. 저장하지 않으면 빈틈이나 겹침이 생길 수 없다.
- 컴포지션 길이는 가장 긴 슬롯 트랙의 길이다. 짧은 트랙은 끝난 뒤 마지막 pose를 유지한다. UE와 같다.
- 두 세그먼트가 만나는 시간에는 뒤 세그먼트를 쓴다. 단, 재생이 바로 그 시간에서 끝에 닿아 머물러 있으면 앞 세그먼트를 쓴다.
- 섹션의 범위는 자기 시작부터 다음에 놓인 섹션의 시작까지다. 마지막 섹션은 컴포지션 끝까지다.

## 4.3 검증

저장, 쿠킹, 로드에서 같은 함수로 검사하고, 어기면 어느 항목인지 알리며 실패한다.

- 슬롯 트랙이 하나 이상이고 컴포지션 길이가 0보다 크다.
- 슬롯은 스켈레톤에 있고, 한 컴포지션 안에서 겹치지 않으며, 모두 같은 슬롯 그룹에 속한다. `DefaultGroup`의 `DefaultSlot`은 스켈레톤에 적혀 있지 않아도 항상 있다.
- 클립의 스켈레톤이 컴포지션과 같다. 지금 단일 클립 재생과 같은 규칙이다.
- 한 슬롯 트랙의 세그먼트는 가산 종류(`AdditiveType`)가 모두 같다.
- 세그먼트는 0 ≤ `clipStartTime` < `clipEndTime` ≤ 클립 길이, 배율은 유한하고 0이 아니며, 반복은 1 이상이다.
- 첫 섹션은 0초에 시작한다. 섹션 이름은 겹치지 않는다. 시작 시간은 서로 다르고 컴포지션 길이보다 작다.
- `nextSection`은 비어 있거나 있는 섹션을 가리킨다.
- 즉시 이벤트는 컴포지션의 `events`에서만 쓴다. 클립의 이벤트에 있으면 클립 검증이 거부한다.

## 4.4 섹션과 이벤트의 기준

섹션과 자체 이벤트의 시간은 타임라인 기준 초가 정본이다. UE의 Link Method(Absolute, Relative, Proportional)는 세그먼트를 옮길 때 시간을 어떻게 고칠지 정하는 편집 기능이므로 편집기 전용 필드로 둔다. 런타임은 읽지 않는다.

## 4.5 재생 자료

에셋은 클립을 `ObjectRef`로 가리키고, 이것을 푸는 일은 에셋을 소유한 스레드에서만 할 수 있다. 재생과 네트워크 예측은 그럴 수 없으므로 로드가 끝날 때 바뀌지 않는 값을 만들어 여러 컴포넌트가 나눠 읽는다.

| 타입 | 내용 | 만드는 때 |
|---|---|---|
| `AnimationCompositionData` | 섹션, 세그먼트, 자체 이벤트와 커브, 푼 블렌드 곡선, 클립마다 재생 데이터·이벤트·가산 정보 | 로드가 끝날 때 한 번 |
| `AnimationCompositionBinding` | 클립마다 메시 스켈레톤과의 본 연결(`ClipBinding`), 가산 클립의 기준 pose | 메시마다 한 번 |

클립 하나의 자료는 지금 `WorldIntegration`의 `AnimationClipShared`가 갖고 있다. 이 가운데 재생에 필요한 부분을 `AnimationRuntime`의 `AnimationClipData`로 내려 단일 클립 재생과 함께 쓴다. 가산 클립은 기준 클립까지 로드한다.
