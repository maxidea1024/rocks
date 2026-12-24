# 5. 타임라인 계산

이 장의 함수는 상태와 부작용이 없다. 같은 입력이면 어느 기기에서 몇 번을 나눠 불러도 같은 섹션과 위치를 낸다. 나눠 부를 때의 차이는 부동소수점 반올림뿐이다.

**시간의 기준.** 이 문서의 경과 시간은 컴포넌트의 애니메이션 시간이다. 프레임 시간에 `globalAnimRateScale`을 곱해 쌓은 값이고 `pauseAnims`이면 흐르지 않는다. 재생마다의 배율은 들어 있지 않다.

## 5.1 위치 구하기

```cpp
struct AnimationCompositionLink {
    Name section;
    Name nextSection;                // 비어 있으면 연결을 끊는다
};

struct AnimationCompositionStart {
    uint32 section = 0;
    float position = 0.0f;           // 타임라인 위치(초)
    float rate = 1.0f;               // 재생 배율 × rateScale. 음수면 역재생
    // 시간 늘이기(5.5절). 비어 있으면 모든 구간의 빠르기가 같다
    const AnimationCompositionStretch* stretch = nullptr;
};

struct AnimationCompositionPosition {
    uint32 section = 0;
    float position = 0.0f;
    bool reachedEnd = false;         // 이어질 섹션이 없는 끝에 닿았다
    double endedAt = 0.0;            // reachedEnd일 때 끝에 닿은 경과 시간(초)
};

AnimationCompositionPosition LocateAnimationComposition(
    const AnimationCompositionTimeline& timeline, const AnimationCompositionStart& start,
    double elapsed) noexcept;
```

- `AnimationCompositionTimeline`은 재생 자료의 섹션 연결에 `AnimationCompositionLink` 목록을 덮어써 만든다(`BuildAnimationCompositionTimeline`). 재생 중에 연결을 바꾸면(`SetLink`) 그 재생에만 적용되고 에셋은 바뀌지 않는다. 같은 섹션을 여러 번 덮어쓰면 마지막 것을 쓴다.
- 정방향은 섹션 끝에서 `nextSection`의 시작으로 간다. 역방향은 섹션 시작에서 이전 섹션의 끝으로 간다.
- 이전 섹션은 자신을 `nextSection`으로 가리키는 섹션이다. 둘 이상이면 뒤에 놓인 섹션을 고른다. 연결을 바꾼 순서는 영향을 주지 않는다.
- 섹션이 끝나는 순간에는 이미 다음 섹션에 들어간 것으로 본다. 이어질 섹션이 없으면 끝 위치에 머문다.
- 섹션 이름은 겹치지 않아야 한다. 연결을 이름으로 찾기 때문이다. 겹치면 타임라인을 만들지 못한다.
- 배율이 0이면 위치가 그대로이고 끝에 닿지 않는다. 일시정지는 위치 계산에서 배율 0과 같다.
- 배율, 위치, 섹션 연결을 바꾸면 그 순간의 섹션과 위치를 새 `AnimationCompositionStart`로 삼는다. 배율의 부호가 바뀌어도 같다.
- 섹션을 따라가다 반복에 들어가면 한 바퀴 길이로 나눈 나머지만 계산한다. 반복이 아무리 많아도 섹션 수에 비례하는 만큼만 걷는다.
- 섹션을 떠나는 경과 시간은 시작부터 움직인 거리 ÷ |배율|로 구하고, 경과 시간끼리 비교한다. 시간 늘이기가 있으면 거리는 고른 위치에서 잰다(5.5절). 반복한 바퀴는 "한 바퀴 길이 × 바퀴 수"로 더한다. 위치, 시간 범위, 끝나는 시간이 모두 이 값을 쓰므로 서로 어긋나지 않는다. 예를 들어 `endedAt`을 다시 넣으면 반드시 `reachedEnd`가 참이다.

## 5.2 지나간 시간 범위

```cpp
struct AnimationCompositionRange {
    uint32 section = 0;
    float begin = 0.0f, end = 0.0f;  // 타임라인 위치. 역재생이면 begin > end
    double elapsedAtBegin = 0.0;     // begin에 있던 경과 시간
    // 아래 셋은 섹션을 지나는 동안 바뀌지 않는다. 어떻게 나눠 불러도 같다.
    double enteredAt = 0.0;          // 이 섹션에 들어온 경과 시간. 시작점의 섹션이면 0
    float enteredPosition = 0.0f;    // 그때의 위치
    double leavesAt = 0.0;           // 이 섹션을 떠나는 경과 시간
};

// 모두 담았으면 참, maxRanges에서 잘렸으면 거짓이다.
Result<bool> CollectAnimationCompositionRanges(
    const AnimationCompositionTimeline& timeline, const AnimationCompositionStart& start,
    double from, double to, uint32 maxRanges, Array<AnimationCompositionRange>& out) noexcept;

// range 안의 위치에 닿는 경과 시간이다.
double FindAnimationCompositionElapsed(const AnimationCompositionRange& range,
                                       const AnimationCompositionStart& start,
                                       float position) noexcept;
```

경과 시간 `from`부터 `to`까지 지나간 부분을 섹션 경계에서 나눠 순서대로 낸다. 이벤트와 root motion은 모두 이 목록에서 뽑는다. 범위가 `maxRanges`보다 많으면 앞에서부터 그만큼만 담고 거짓을 돌려준다.

`from`은 넣고 `to`는 뺀다. `to`에 섹션이 끝나면 다음 섹션의 범위는 다음 호출에서 나온다. 그래서 섹션에 들어가는 순간은 어떻게 나눠 불러도 한 번만 나온다. 배율이 0이거나 이미 끝에 닿았으면 범위가 없다. 이것은 섹션에 들어가는 순간의 규칙이다. 이벤트가 범위의 양 끝에 놓였을 때의 규칙은 8.1절에 따로 있다.

`begin`은 나눈 자리에서 float로 반올림한 위치라서, 여기서부터 시간을 재면 나눈 방법에 따라 결과가 달라진다. 그래서 위치에 닿는 시간은 `FindAnimationCompositionElapsed`로만 구한다. 섹션에 들어온 시간과 위치에서 재고 `leavesAt`을 넘지 않게 하므로, 나눈 방법과 무관하고 섹션 끝의 이벤트가 다음 섹션보다 늦어지지 않는다. `elapsedAtBegin`이 `enteredAt`과 같으면 그 섹션에 막 들어온 것이다. 같은 섹션을 되풀이할 때도 이것으로 구분한다.

## 5.3 끝나는 시간과 자동 블렌드 아웃

끝에 닿는 시간 E는 섹션을 따라가면 바로 나온다(`FindAnimationCompositionEnd`). 반복에 들어가거나 배율이 0이면 끝이 없고, 자동 블렌드 아웃도 없다. B는 블렌드 아웃 시간, L은 마지막 섹션(이어질 섹션이 없는 섹션)에 들어간 시간이다.

| 설정 | 시작하는 시간 | 걸리는 시간 |
|---|---|---|
| `blendOutTriggerTime` < 0 | E − B와 L 중 늦은 쪽 | E까지 남은 시간 |
| `blendOutTriggerTime` = T ≥ 0 | E − T와 L 중 늦은 쪽 | B |

표의 계산은 `FindAnimationCompositionBlendOut`이 한다. 마지막 섹션에 들어가기 전에는 게임이 연결을 바꿀 수 있으므로 블렌드 아웃을 시작하지 않는다. UE와 같다. 연결, 위치, 배율을 바꾸면 그 시점부터 다시 구한다. 이미 시작한 블렌드 아웃은 배율을 바꿔도 처음 정한 시간대로 간다.

## 5.4 재생 가중

```cpp
struct AnimationCompositionWeightSpan {
    double startTime = 0.0;          // 이 변화가 시작한 경과 시간
    float from = 0.0f, to = 1.0f;
    double blendTime = 0.0;          // 초
    BlendEasing easing = BlendEasing::Hermite;
    const TangentCurve* customCurve = nullptr;   // 재생 자료가 소유한다
};
float EvaluateAnimationCompositionWeight(const AnimationCompositionWeightSpan& span,
                                         double time) noexcept;
```

가중은 from + (to − from) × 곡선(지난 시간 ÷ 블렌드 시간)이다. 블렌드 시간이 0이면 바로 `to`다. `Custom`이면 지난 시간의 비율을 커브의 첫 키부터 마지막 키까지에 맞춰 읽고 0~1로 자른다. UE와 같다. 가중은 재생 배율과 일시정지의 영향을 받지 않는다. UE와 같다.

블렌드 인 도중에 정지하면 그 순간의 가중에서 0으로 가는 새 변화를 만든다. 가중을 다시 구하려면 블렌드 인이 시작한 시각과 그때의 가중, 정지한 시각이 필요하다. 네트워크 기록도 이 값을 담아야 한다(8.5절).

## 5.5 시간 늘이기

재생 배율을 바꾸면 보통 모든 구간이 똑같이 빨라지거나 느려진다. 공격 동작을 2배로 빠르게 하면 타격 순간까지 짧아져 알아보기 어렵다. 시간 늘이기는 전체 시간을 배율대로 두고, 어느 구간이 그 변화를 더 많이 맡을지 커브로 정한다. UE의 Time Stretch Curve에 대응한다.

**커브.** `timeStretchCurve`가 가리키는 자체 커브의 값이 그 위치의 세기다. 가장 큰 값을 1로 맞춘다. 세기가 0인 구간은 원래 빠르기에 가깝게 남고, 1인 구간이 가장 많이 변한다. 위의 예에서는 타격 구간을 0, 준비와 마무리를 1로 둔다.

**굽기.** 재생 자료를 만들 때 커브를 표식 목록으로 바꾼다.

```cpp
struct AnimationCompositionStretchMarker {
    double position = 0.0;           // 이 세기가 시작하는 타임라인 위치
    float strength = 0.0f;           // 0–1. 다음 표식까지 같다
};

Result<void> BakeAnimationCompositionStretch(
    const TangentCurve& curve, float length,
    Array<AnimationCompositionStretchMarker>& out) noexcept;
```

- 0초부터 1초에 60번 값을 재고, 각 값을 다음 표본까지 쓴다. 마지막 표본은 끝까지 쓴다. 길이가 1/60초의 배수가 아니면 간격을 조금 늘려 표본을 고르게 놓는다. 길이와 표본 시간은 반올림 때문에 조금 어긋날 수 있으므로 표본 수를 셀 때 0.0001초를 더하고, 값은 표본보다 0.0001초 뒤를 읽는다.
- 음수와 NaN은 0이다. 가장 큰 값으로 나눈다. 가장 큰 값이 0.0001보다 작으면 시간 늘이기가 없는 것과 같다.
- 바로 앞에 남긴 표식과 0.01 이내로 비슷한 표본은 합친다. 표식이 하나만 남으면 고르게 재생하는 것과 같으므로 비운다.

**구간의 빠르기.** 표식 i의 길이 비율을 wᵢ, 세기를 Cᵢ, 배율을 r이라 하면, 모든 구간이 함께 쓰는 값 S를 다음 식이 맞도록 정한다.

- Σ wᵢ ÷ (1 + S × Cᵢ) = 1 ÷ |r|
- 구간 i의 빠르기는 1 + S × Cᵢ다. 세기가 0이면 원래 빠르기다.

S는 −0.99에서 100까지다. UE가 표식을 미리 구해 두는 두 끝과 같은 값이다. 배율이 이 범위로 맞출 수 없을 만큼 크거나 작으면 S를 끝 값으로 두고, 남은 몫은 모든 구간의 빠르기에 같은 값을 곱해 맞춘다. 그래서 전체 시간은 어떤 배율에서도 길이 ÷ |r|이다.

예: 길이 2초의 앞 절반이 세기 0, 뒤 절반이 1이다.

| 배율 | S | 앞 1초 구간에 걸리는 시간 | 뒤 1초 구간에 걸리는 시간 | 전체 |
|---|---|---|---|---|
| 4/3 | 1 | 1초 | 0.5초 | 1.5초 |
| 0.5 | −2/3 | 1초 | 3초 | 4초 |
| 2 | 100(한계) | 0.990초 | 0.010초 | 1초 |

**위치 계산에 쓰기.** `AnimationCompositionStretch`가 배율 하나에서 타임라인 위치와 "고른 위치"를 서로 바꾼다. 고른 위치는 재생하는 동안 |r|로 일정하게 움직이고, 타임라인과 똑같이 0에서 시작해 길이에서 끝난다. 5.1–5.3절의 함수는 거리와 바퀴 길이를 고른 위치에서 재고, 결과를 낼 때만 타임라인 위치로 되돌린다. 나눠 불러도 같은 결과가 나오는 성질은 그대로다.

```cpp
class AnimationCompositionStretch {
public:
    // 배율이 바뀔 때마다 부른다. 첫 성공 뒤에는 같은 재생 자료로 다시 할당하지 않는다
    Result<void> Update(Span<const AnimationCompositionStretchMarker> markers, float length,
                        float rate) noexcept;
    bool IsUniform() const noexcept;
    double ToEven(double position) const noexcept;
    double ToPosition(double even) const noexcept;
};
```

- 빠르기는 컴포지션 전체를 기준으로 정한다. 한 섹션만 재생하면 그 섹션에 걸리는 시간은 섹션 길이 ÷ |r|과 다를 수 있다. UE와 같다.
- 역재생도 구간의 빠르기가 같다. 배율의 크기만 쓴다.
- 배율의 크기가 1이면 모든 구간이 원래 빠르기다. 배율이 0이거나 일시정지했으면 움직이지 않는다. 일시정지했다가 이어도 구간의 빠르기는 그대로다.
- 재생기는 재생마다 이 값을 하나 갖고, 재생을 시작할 때와 배율을 바꿀 때 새로 정한다. 배율을 바꾸면 5.1절처럼 그 순간의 위치에서 이어진다.
- 이벤트, root motion, 자동 블렌드 아웃은 5.2절과 5.3절의 결과를 쓰므로 바뀐 빠르기를 그대로 따른다. `blendOutTriggerTime`은 실제로 흐르는 시간이다. 가중과 블렌드 시간은 영향을 받지 않는다.
- 클립의 `rateScale`과 세그먼트의 `playRate`는 타임라인의 길이에 이미 들어 있어 시간 늘이기와 섞이지 않는다.
