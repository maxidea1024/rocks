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
    CompositionBlendMode mode = CompositionBlendMode::Standard;   // Inertial이면 관성 블렌드(7.4절)
    Name boneProfile;                // 스켈레톤의 본별 블렌드 프로필(7.3절). 비어 있으면 쓰지 않는다
};
```

`AnimationComposition`의 필드는 다음과 같다.

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `clips` | 비어 있음 | 세그먼트가 쓰는 클립 목록. 같은 클립은 한 번만 넣는다 |
| `slotTracks` | `DefaultSlot` 트랙 하나 | 슬롯 트랙. 첫 트랙이 root motion을 낸다 |
| `sections` | `Default` 섹션 하나, 0초 | 시작 시간 순서 |
| `events` | 비어 있음 | 컴포지션 자체의 `ClipEvent` 목록 |
| `eventTracks` | 비어 있음 | 편집기 전용. 이벤트 트랙 이름이다. 비어 있지 않으면 이벤트의 `track`은 이 배열의 번호여야 한다 |
| `curves` | 비어 있음 | 컴포지션 자체의 `ClipCurve` 목록 |
| `blendIn`, `blendOut` | 0.25초, Hermite | 블렌드 설정 |
| `blendOutTriggerTime` | −1초 | 음수면 블렌드 아웃이 컴포지션 끝과 함께 끝난다. 0 이상이면 끝에서 이만큼 앞에서 시작한다 |
| `autoBlendOut` | 참 | 거짓이면 끝 pose를 유지하며 정지 요청을 기다린다 |
| `rateScale` | 1 | 재생 배율에 곱한다 |
| `timeStretchCurve` | 비어 있음 | 시간 늘이기에 쓸 자체 커브의 이름(5.5절). 비어 있으면 쓰지 않는다 |
| `syncGroup` | 비어 있음 | 블렌드 아웃하는 동안 이끌 동기 그룹의 이름([애니메이션 그래프](../AnimationGraph/18-SyncDetail.ko.md) 18.9절). 비어 있으면 이끌지 않는다 |
| `syncSlot` | 비어 있음 | 동기 마커를 뽑을 트랙의 슬롯. 비어 있으면 첫 트랙 |

`BlendEasing`은 UE의 곡선 15가지를 모두 갖는다: Linear, Cubic, Hermite, Sinusoidal, 2~5차 InOut, Circular In/Out/InOut, Exponential In/Out/InOut, Custom.

**클립을 목록으로 따로 두는 이유.** 참조를 가진 구조체의 배열 안에는 참조 배열을 다시 둘 수 없다([리플렉션](../ReflectionFoundations.ko.md) 4.3절). 세그먼트가 클립을 직접 가리키면 트랙 배열 안의 세그먼트 배열을 만들 수 없으므로, 참조는 에셋의 `clips`에 모으고 세그먼트는 그 번호를 갖는다. 클립마다 한 번만 만드는 재생 자료(4.5절)도 이 번호를 그대로 쓴다. `AddAnimationCompositionClip`이 이미 있는 클립이면 그 번호를, 없으면 끝에 더하고 새 번호를 돌려준다.

**기본값을 채우는 때.** 이름을 만들려면 `NamePool`이 필요하고 할당도 실패할 수 있어 생성자는 기본 트랙과 섹션을 만들지 못한다. 새 에셋을 만드는 쪽이 `InitializeAnimationComposition`을 부른다. 부르지 않은 빈 에셋은 4.3절 검증이 거부한다.

## 4.2 길이와 시간

- 세그먼트 길이 = `loopCount` × (`clipEndTime` − `clipStartTime`) ÷ |클립 `rateScale` × `playRate`|.
- 세그먼트의 타임라인 시작은 저장하지 않고 앞 세그먼트의 길이를 더해 구한다. UE는 저장한 뒤 빈틈을 접는다. 저장하지 않으면 빈틈이나 겹침이 생길 수 없다.
- 컴포지션 길이는 가장 긴 슬롯 트랙의 길이다. 짧은 트랙은 끝난 뒤 마지막 pose를 유지한다. 반복하는 세그먼트로 끝나는 트랙만 UE와 다르다(9장).
- 두 세그먼트가 만나는 시간에는 뒤 세그먼트를 쓴다. 단, 재생이 바로 그 시간에서 끝에 닿아 머물러 있으면 앞 세그먼트를 쓴다.
- 섹션의 범위는 자기 시작부터 다음에 놓인 섹션의 시작까지다. 마지막 섹션은 컴포지션 끝까지다.

## 4.3 검증

쿠킹과 로드에서 같은 함수(`ValidateAnimationComposition`)로 검사하고, 어기면 어느 항목인지 알리며 실패한다. 저장은 막지 않는다. UE처럼 만들다 만 에셋도 저장할 수 있어야 작업을 잃지 않는다. 편집기는 저장할 때 같은 함수로 검사해 문제를 보인다(ACM10). 임포트도 같은 함수로 검사하고, 어기면 만들되 경고 `AnimationCompositionNotPlayable`을 낸다. 쿠킹과 로드의 오류는 `InvalidAnimationComposition`이다. 오류 코드는 경고로 낼 수 없어 둘로 나눈다.

- 슬롯 트랙이 하나 이상이고 컴포지션 길이가 0보다 크다.
- 슬롯은 스켈레톤에 있고, 한 컴포지션 안에서 겹치지 않으며, 모두 같은 슬롯 그룹에 속한다. `DefaultGroup`의 `DefaultSlot`은 스켈레톤에 적혀 있지 않아도 항상 있다.
- `clips`에는 빈 참조와 같은 클립이 없고, 모든 클립을 세그먼트 하나 이상이 쓴다. 쓰지 않는 클립이 남으면 쿠킹 결과에 따라 들어가기 때문이다.
- 세그먼트의 `clip`은 `clips` 범위 안이다.
- 클립의 스켈레톤이 컴포지션과 같다. 지금 단일 클립 재생과 같은 규칙이다.
- 한 슬롯 트랙의 세그먼트는 가산 종류(`AdditiveType`)가 모두 같다.
- 가산 클립의 기준 클립(`Scaled`, `Frame`)도 스켈레톤이 컴포지션과 같다. 기준 클립이 비어 있는 것은 막지 않는다. 그런 가산 클립은 UE처럼 pose를 바꾸지 않고, 평가가 유효하지 않다고 알린다([애니메이션 런타임](../AnimationRuntime/README.ko.md) 7.6절).
- 세그먼트는 0 ≤ `clipStartTime` < `clipEndTime` ≤ 클립 길이이고 `clipStartTime` < 클립 길이다. 배율은 유한하고 0이 아니며, 반복은 1 이상이다.
- 컴포지션의 길이와 트랙 길이는 float로 나타낼 수 있다. 컴포지션 길이는 float로 바꾼 뒤에도 0보다 크다.
- 섹션이 하나 이상 있고 첫 섹션은 0초에 시작한다. 섹션 이름은 비어 있지 않고 겹치지 않는다. 시작 시간은 서로 다르고 컴포지션 길이보다 작다. 재생은 길이를 float로 쓰므로 float로 바꾼 길이와 비교한다. 그러지 않으면 내림 때문에 길이가 0인 마지막 섹션이 생길 수 있다.
- `nextSection`은 비어 있거나 있는 섹션을 가리킨다.
- 자체 이벤트와 커브는 클립과 같은 규칙을 지킨다: 시간과 끝이 길이 안, (시간, 트랙) 순서, 확률 0~1, 커브 이름이 비지 않고 겹치지 않음.
- 블렌드 시간은 유한하고 0 이상이다. `mode`는 열거 안의 값이다. `Inertial`이어도 곡선 규칙은 그대로 검사한다. 곡선이 Custom이면 `customCurve`가 있어야 하고 그 커브에 키가 하나 이상 있어야 한다. UE는 커브가 없으면 말없이 Linear를 쓴다. `blendOutTriggerTime`과 `rateScale`은 유한하다.
- `boneProfile`은 비어 있거나 스켈레톤에 있는 프로필이다. `mode`는 정해진 값이다. `Inertial`이면 `easing`과 `customCurve`를 읽지 않지만, 값은 같은 규칙으로 검사한다.
- `timeStretchCurve`는 비어 있거나 `curves`에 있는 이름이다. 커브의 값은 검사하지 않는다. 음수는 0으로 본다(5.5절).
- `syncGroup`이 있으면 `syncSlot`은 비어 있거나 `slotTracks`에 있는 슬롯이다. `syncGroup`이 비어 있으면 `syncSlot`을 보지 않는다.
- 즉시 이벤트는 컴포지션의 `events`에서만 쓴다. 클립의 이벤트에 있으면 클립 검증이 거부한다(`ClipIssue::ImmediateEvent`).

**길이와 비교할 때의 허용 오차.** 저장하는 시간은 float이고 길이는 double로 계산한다. 클립을 다른 frame rate로 쿠킹하면 같은 길이라도 마지막 자리가 달라질 수 있다. 그래서 "길이 이하"는 0.0001초(`AnimationCompositionTimeTolerance`)까지 넘는 것을 받는다. 평가는 클립 끝을 넘지 않게 자른다. 세그먼트의 시작에는 허용 오차를 주지 않는다. 시작이 클립 끝에 있으면 자른 뒤 남는 구간이 없기 때문이다.

**다시 쿠킹하는 때.** 검증이 읽는 에셋을 Build 의존으로 선언한다. 클립(길이, 배율, 가산 종류), 스켈레톤(슬롯 그룹, 블렌드 프로필), 곡선이 Custom인 블렌드의 커브(키 수)다. 가산 클립의 기준 클립(스켈레톤)은 그 클립이 자기 Build 의존으로 선언한다. 다시 쿠킹하는 판단은 Build 의존을 따라 이어지므로 기준 클립이 바뀌면 컴포지션도 다시 쿠킹된다. 컴포지션이 직접 선언하면, 클립의 기준을 바꿔 클립만 저장했을 때 컴포지션에 옛 기준이 남는다. 클립이 짧아지면 컴포지션을 다시 쿠킹할 때 바로 드러난다.

## 4.4 섹션과 이벤트의 기준

섹션과 자체 이벤트의 시간은 타임라인 기준 초가 정본이다. UE의 Link Method(Absolute, Relative, Proportional)는 세그먼트를 옮길 때 시간을 어떻게 고칠지 정하는 편집 기능이므로 편집기 전용 필드로 둔다. 런타임은 읽지 않는다. 필드와 계산은 [13.4.3절](13-EditorDetail/13.04-EditDraft.ko.md)에 있다.

## 4.5 재생 자료

에셋은 클립을 `ObjectRef`로 가리키고, 이것을 푸는 일은 에셋을 소유한 스레드에서만 할 수 있다. 재생과 네트워크 예측은 그럴 수 없으므로 로드가 끝날 때 바뀌지 않는 값을 만들어 여러 컴포넌트가 나눠 읽는다.

| 타입 | 내용 | 만드는 때 |
|---|---|---|
| `AnimationClipData` | 클립 하나의 재생 데이터, 이벤트, 배율, root motion·가산 설정, 본 연결에 쓰는 스켈레톤 기준 pose | 로드가 끝날 때 한 번 |
| `AnimationCompositionData` | 섹션, 슬롯 그룹, 트랙과 세그먼트, 자체 이벤트와 커브, 푼 블렌드 곡선, 클립마다 `AnimationClipData` | 로드가 끝날 때 한 번 |
| `AnimationCompositionBinding` | 클립마다 메시 스켈레톤과의 본 연결(`ClipBinding`), 가산 클립의 기준 pose | 메시마다 한 번 |

`AnimationClipData`는 단일 클립 재생과 함께 쓴다. `WorldIntegration`의 `AnimationClipShared`는 이것에 공유 값의 기반만 더한 타입이다.

재생 자료의 클립 목록은 `AnimationClipData`를 공유 포인터로 갖는다. 클립 하나를 슬롯에 재생할 때(6.10절) 재생마다 자료를 새로 만들어도 클립의 재생 데이터를 복사하지 않기 위해서다.

`ReadAnimationCompositionData`가 에셋에서 `AnimationCompositionData`를 만든다. 규칙은 다음과 같다.

- 먼저 4.3절 검증을 한다. 쿠킹을 거치지 않은 내용이나 어긋난 참조가 재생까지 가지 않는다.
- `clips`는 에셋의 순서 그대로라 세그먼트의 번호를 그대로 쓴다. 가산 클립의 기준 클립은 그 뒤에 덧붙이고, 가산 클립이 번호로 가리킨다. 기준 클립이 이미 목록에 있으면 그것을 쓴다.
- 세그먼트마다 타임라인 시작, 길이, 부호 있는 배율(클립 `rateScale` × `playRate`)을 double로 미리 구한다. 프레임마다 앞 세그먼트를 더하지 않는다.
- 컴포지션 길이를 넘은 이벤트의 시간과 끝은 길이로 맞춘다(8.1절). 맞춘 뒤 시간과 구간의 합이 반올림 때문에 길이를 넘으면 구간을 한 단계 줄인다.
- Custom 블렌드 곡선은 커브 에셋의 사본을 갖는다.
- `timeStretchCurve`가 있으면 그 커브를 표식 목록(`stretchMarkers`)으로 굽는다(5.5절).
- `syncGroup`이 있으면 `syncSlot`의 트랙에서 동기 마커를 타임라인 시간으로 뽑는다(`syncMarkers`). 하나도 없거나, 4096개를 넘거나, 스스로 블렌드 아웃하는 동안 남은 마커가 없으면 경고한다. 재생에는 지장이 없고 동기 그룹만 이끌지 않는다([애니메이션 그래프](../AnimationGraph/18-SyncDetail.ko.md) 18.9절).

`BuildAnimationCompositionBinding`은 재생 자료의 모든 클립을 메시 하나와 연결한다. 부르는 쪽은 메시의 스켈레톤이 `AnimationCompositionData::skeleton`과 같은지 먼저 본다(단일 클립 재생과 같은 규칙).
