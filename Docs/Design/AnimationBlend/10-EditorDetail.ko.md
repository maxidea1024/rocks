# 10. 편집기 세부(AB8)

[목차](README.ko.md)

## 10.1 범위와 단계

`AnimationBlend` 에셋을 Strata에서 만들고, 표본을 놓고, 캐릭터로 미리 보는 화면이다. UE의 Blend Space 편집기에 대응한다. 배치와 조작은 UE 5.8을 따르고, 다르게 하는 것은 10.9절에 모은다.

창, 미리 보기 장면, 재생 막대, 저장의 규칙은 애니메이션 편집기가 함께 쓴다. 여기서 "21장"은 [애니메이션 그래프의 편집기 세부](../AnimationGraph/21-EditorDetail.ko.md), "컴포지션 13장"은 [컴포지션의 편집기 세부](../AnimationComposition/13-EditorDetail.ko.md)다.

| 단계 | 내용 | 먼저 있어야 할 것 |
|---|---|---|
| AB8a | 편집 계산(`AnimationBlendDraft`), 문제 모으기, 편집기 전용 필드와 임포트(10.3절) | AB7 |
| AB8b | 클립 분석(10.4절) | AB8a |
| AB8c | 가산 블렌드의 미리 보기 바탕, 완화 다시 시작하기(10.7절) | AB6 |
| AB8d | 격자 화면(10.5절) | AB8a, AG9b(`EditorAnimation` 모듈) |
| AB8e | 창과 배치, 새로 만들기, Details, 끌어 놓기, 저장(10.2·10.6절) | AB8d |
| AB8f | 미리 보기와 재생 조작(10.7절), 그래프 노드 안의 작은 그림 | AB8c, AB8e, AG9c(`AnimationPreview`) |

AB8a부터 AB8c까지는 지금 트렁크에서 만들고 시험할 수 있다. 나머지는 Strata의 묶음이 트렁크에 들어온 뒤에 한다.

## 10.2 새로 만들기와 창의 배치

**새로 만들기.** Asset Browser의 `Animation` 묶음에 "Animation Blend 1D"와 "Animation Blend"가 있다. 스켈레톤을 먼저 묻고, 고르지 않으면 만들지 않는다. `InitializeAnimationBlend`가 축 하나나 둘을 넣는다. UE의 네 종류 가운데 Aim Offset 둘은 없다. 조준용인지는 처음 놓는 클립의 가산 종류가 정한다(ABD3). 축의 수는 만든 뒤에 바꾸지 않는다(UE와 같다).

**배치.** 컴포지션 13.3절과 같은 창이고 다른 것은 셋이다.

| 자리 | 내용 |
|---|---|
| 가운데 아래 | 타임라인 대신 격자 화면. 탭 줄을 숨긴다. 그 아래에 재생 막대가 있다 |
| 왼쪽의 Asset Details | 축, 분석, 표본, 보간, 완화(10.6절). 표본도 여기서 고친다 |
| 오른쪽 아래 | Asset Browser만 있다. 스켈레톤이 같은 클립을 보이고, 표본이 하나라도 있으면 가산 종류가 같은 것만 보인다. 거르기는 끌 수 있다 |

툴바는 Save, Browse, Preview Mesh와 상태 아이콘이다. 컴파일이 없는 것은 컴포지션과 같다.

## 10.3 편집 계산(AB8a)

### 10.3.1 초안

`AnimationTools`에 `AnimationBlendDraft`를 둔다. 에셋에서 값을 떠 와서 고치고, 화면이 결과를 한 트랜잭션으로 에셋에 쓴다. 까닭과 모양은 컴포지션의 초안(컴포지션 13.4.1절)과 같다: 화면 없이 시험하고, 실패하면 그대로이고, 끄는 동안에는 처음 값에서 다시 만든다.

```cpp
// 블렌드의 축과 표본을 고치는 초안이다. 에셋은 건드리지 않는다.
//
// 사용 예:
//   AnimationBlendDraft draft(allocator);
//   if (auto read = draft.Read(input); !read) { return read; }
//   auto added = draft.AddSample(clip, Vec2(300.0f, 0.0f));
//   if (!added) { return Result<void>::Failure(added.Error()); }
//   if (auto done = draft.Finish(); !done) { return done; }
//   ... draft.Axes(), draft.Samples(), draft.Clips()를 에셋에 쓴다
class AnimationBlendDraft final {
public:
    Result<void> Read(const AnimationBlendDraftInput& input) noexcept;

    // position이 범위를 넘으면 축을 넓힌다. 오류: 다른 표본과 같은 위치 AlreadyExists.
    Result<uint32> AddSample(const AnimationBlendDraftClip& clip, Vec2 position) noexcept;
    Result<void> MoveSample(uint32 sample, Vec2 position) noexcept;
    // 위치와 배율은 그대로 두고 클립만 바꾼다.
    Result<void> ReplaceClip(uint32 sample, const AnimationBlendDraftClip& clip) noexcept;
    Result<void> SetSample(uint32 sample, const AnimationBlendSample& value) noexcept;
    Result<void> RemoveSamples(Span<const uint32> samples) noexcept;
    Result<void> SetAxis(uint32 axis, const AnimationBlendAxis& value) noexcept;

    Result<void> Finish() noexcept;
};
```

`Finish`는 표본을 눈금에 붙이고(10.3.3절), 어느 표본도 쓰지 않는 클립을 `clips`에서 빼고 번호를 맞춘다. 표본의 순서는 바꾸지 않는다. 재생은 순서와 상관없이 같은 결과를 내고(4장), 화면의 번호가 그대로 남는다.

### 10.3.2 표본의 규칙

- **같은 위치.** 3.2절과 같은 함수로 본다. 같은 위치로는 넣거나 옮길 수 없다. 끄는 동안 다른 표본 위를 지나면 마지막으로 옮길 수 있던 자리에 머문다(UE와 같다).
- **범위 밖.** 화면에서 끌 때는 범위로 자른다. 숫자로 넣거나 분석한 값이 범위를 넘으면 축을 눈금 한 칸씩 넓히고 `gridDivisions`를 그만큼 더한다(UE와 같다). 범위가 넓어져도 눈금의 간격이 지켜진다. 눈금이 64칸을 넘으면(`useGrid`) 넓히지 않고 까닭을 알린다. 한 번에 1,000칸 넘게 넓혀야 하는 값도 거절한다. UE는 끝까지 한 칸씩 더하므로 잘못 넣은 큰 값에 멈춘다.
- **클립의 조건.** 스켈레톤이 같고, 이미 있는 표본과 가산 종류가 같다. 표본이 하나뿐이고 그것을 바꾸는 것이면 가산 종류를 보지 않는다.
- **감싸는 축.** `min`과 `max`는 같은 입력이다. 두 끝에 같은 클립을 놓는 것이 보통이므로 막지 않는다. 화면은 한쪽 끝에만 표본이 있으면 문제가 아니라 안내로 알린다: "Wrapped axis has a sample at only one end".

### 10.3.3 축을 바꿀 때

표본의 위치는 축 값이다. 범위를 바꿔도 비율로 옮기지 않는다(UE와 같다).

- `snapToGrid`인 축의 `gridDivisions`를 바꾸면 표본을 새 눈금에 붙인다.
- `snapToGrid`인 축의 `min`이나 `max`를 바꾸면 눈금의 간격을 지킨다. 간격으로 나눈 수를 올려 `gridDivisions`로 하고, 바꾼 끝을 눈금에 맞춘다.
- 새 범위 밖에 남은 표본은 그대로 두고 문제로 보인다. 화면에는 가장자리에 붙여 무효 색으로 그리므로 고르고 끌 수 있다.
- `min`이 `max`와 같거나 크게 되는 값은 칸이 받지 않는다.

**눈금에 붙이기.** 축 둘이 모두 `snapToGrid`면 눈금의 점과 표본이 서로 가장 가까운 짝일 때만 붙인다. 거리는 눈금의 간격으로 나눈 값으로 잰다. 축 하나만이면 그 축의 가장 가까운 눈금으로 옮기되, 다른 표본과 같은 위치가 되면 옮기지 않는다. UE와 같다. 그래서 눈금보다 표본이 많으면 붙지 않은 것이 남는다. 문제는 아니다.

### 10.3.4 편집기 전용 필드

`EditorOnly`이고 쿠킹한 패키지에 없다. 참조는 의존으로 세지 않는다.

| 타입 | 필드 | 뜻 | UE |
|---|---|---|---|
| `AnimationBlend` | `previewMesh` | 미리 보기 메시(21.5.1절) | `PreviewSkeletalMesh` |
| `AnimationBlend` | `previewBaseClip` | 가산 블렌드를 더해 보일 바탕 클립. 비어 있으면 첫 가산 표본의 기준 클립, 그것도 없으면 참조 pose | `PreviewBasePose` |
| `AnimationBlend` | `analysis` | 축마다 분석 설정 하나(`AnimationBlendAnalysis`). 비어 있거나 축보다 적으면 나머지는 `None`이다 | `AnalysisProperties` |
| `AnimationBlendSample` | `includeInAnalyzeAll` | "Analyze All"에 드는지. 기본은 참 | `bIncludeInAnalyseAll` |

UE는 표본이 바뀔 때마다 `PreviewBasePose`를 다시 정한다. 여기서는 사용자가 고른 것만 저장하고 비었을 때의 값은 그때 구한다. UE에서 가져올 때는 첫 가산 표본의 기준 클립과 다를 때만 옮긴다.

임포트는 네 필드를 옮긴다. UE의 분석 설정이 엔진의 것이 아니면(플러그인이 더한 함수) `None`으로 두고 경고한다.

### 10.3.5 문제

`ValidateAnimationBlend`는 첫 문제 하나를 돌려준다. 모두를 모으는 함수를 같은 규칙으로 만들고 지금 함수는 그 첫째를 돌려주게 한다. 규칙마다 같은 번호를 계속 검사하되, 앞의 문제 때문에 뜻이 없는 검사(범위가 잘못된 축의 표본 위치)는 건너뛴다.

## 10.4 클립 분석(AB8b)

클립에서 걷는 속도나 조준한 각도를 재어 표본의 축 값을 정한다. 속도 블렌드를 만들 때 클립마다 속도를 손으로 재지 않아도 된다. UE의 Analysis와 같은 함수를 같은 식으로 둔다.

| 함수 | 잰 것 | 고르는 축 |
|---|---|---|
| `None` | 재지 않는다 | |
| `Position` | 구간의 평균 위치(cm) | ±X, ±Y, ±Z |
| `DeltaPosition` | 구간의 처음에서 끝까지 간 거리(cm) | 위와 같음 |
| `Velocity` | 구간의 평균 속도(cm/s) | 위와 같음 |
| `AngularVelocity` | 구간의 평균 각속도(도/s) | 위와 같음 |
| `Orientation` | 구간의 평균 방향(도) | Roll, Pitch, Yaw |
| `DeltaOrientation` | 구간의 처음과 끝의 방향 차이(도) | 위와 같음 |
| `OrientationRate` | 방향이 바뀌는 평균 빠르기(도/s) | 위와 같음 |

빠르기를 재는 함수는 이웃한 두 프레임의 차이를 구간에서 평균한다. `DeltaPosition`은 두 자세를 모두 구간 첫 프레임의 기준으로 재고, `DeltaOrientation`은 `Changing`과 `Moving`이면 각 프레임의 기준으로 잰다. 둘이 다른 것은 UE와 같다.

`AnimationBlendAnalysis`는 함수, 잴 본이나 소켓, 잴 공간과 그 기준 본이나 소켓, 축, 구간의 시작과 끝(0–1)을 갖는다. 방향을 재는 함수에는 본의 앞과 오른쪽 축, 캐릭터의 앞과 위 축, Yaw를 구하는 방법(`AimDirection`, `PointDirection`)이 더 있다. 한 구조체에 모두 두고 함수가 쓰지 않는 칸은 Details에서 숨긴다. 함수를 바꿔도 앞의 값이 남는다. UE는 함수마다 다른 객체를 만들고 앞의 객체를 따로 기억한다.

| 공간 | 뜻 |
|---|---|
| `Component` | 캐릭터의 원점(UE World) |
| `Fixed` | 기준 본의 구간 첫 프레임 자리 |
| `Changing` | 기준 본의 그 프레임 자리. 빠르기를 구할 때는 그 자리가 움직이지 않는 것으로 본다 |
| `Moving` | 기준 본의 그 프레임 자리. 기준이 움직인 만큼도 빠르기에 든다 |

UE의 `World`는 캐릭터 원점 기준인데 이름이 World 좌표로 읽히므로 `Component`라고 한다.

```cpp
// clip에서 축 하나의 값을 잰다(UE BlendSpaceAnalysis — Docs/Design/AnimationBlend 10.4절).
// rateScale은 표본의 것이다. 빠르기를 재는 함수는 클립과 표본의 배율을 곱한다.
//
// 오류: 함수가 None이거나 클립의 프레임이 하나뿐 NotReady, 본이나 소켓이 스켈레톤에 없음
// NotFound, 유한하지 않은 결과 InvalidData, 할당 실패.
Result<float> AnalyzeAnimationClip(const AnimationClipData& clip, const Skeleton& skeleton,
                                   const AnimationBlendAnalysis& analysis,
                                   float rateScale) noexcept;
```

- 자세는 재생 자료(`ClipPlayback`)의 프레임마다 스켈레톤의 비율로 구한다. 식과 프레임을 고르는 규칙은 UE를 따르고 golden으로 비교한다(10.10절). `None`이나 없는 본에서 0을 돌려주지 않는다. 0은 뜻 있는 값이다.
- 프레임이 둘인 클립도 그 사이의 빠르기를 잰다. UE는 0으로 둔다.
- root는 고정하지 않는다. root motion을 켰거나 `forceRootLock`이 참이어도 실제로 간 거리가 나와야 하기 때문이다(UE `bIncorporateRootMotionIntoPose`). 지금 평가 함수에는 root를 고정하지 않는 길이 없으므로 `AnimationRuntime`에 더한다. `AnimationTools`는 이 모듈에 의존하게 된다.
- 한 장 표본(`useSingleFrame`)도 UE처럼 구간 전체를 잰다. 그래서 한 장 표본에는 값이 맞지 않을 수 있다. Details가 UE와 같은 경고를 보인다.
- 가산 클립은 차이만이 아니라 기준 자세에 더한 전체 자세로 잰다(UE `bRetrieveAdditiveAsFullPose`). 조준 각도는 바탕이 있어야 뜻이 있다. 기준 자세의 클립을 찾지 못하면 `NotFound`다.

**쓰는 곳.**

| 때 | 동작 |
|---|---|
| 클립을 끌어 놓음 | 분석이 있는 축은 잰 값에, 없는 축은 놓은 자리에 둔다. 여럿을 놓을 때는 한 클립씩 한다 |
| Details의 "Analyze {N} Samples" | `includeInAnalyzeAll`인 표본을 모두 잰 값으로 옮긴다. 한 트랜잭션이다. 같은 위치가 되는 표본은 옮기지 않고 그 수를 알린다 |
| 표본의 Details | 축마다 잰 값과 "Set"(그 축만), "Move"(모두), "Duplicate"(잰 값에 하나 더) |

붙여넣기에는 분석을 쓰지 않는다. 사용자가 고른 자리이기 때문이다. 잰 값은 클립, 배율, 설정이 바뀔 때만 다시 구한다. 화면 스레드에서 바로 재되, 잴 본에서 root까지만 계산하므로 클립이 길어도 짧게 끝난다. 재지 못하면(없는 본 등) 그 축은 놓은 자리를 쓰고 까닭을 알린다.

## 10.5 격자 화면(AB8d)

`EditorAnimation`의 `AnimationBlendGrid`다. 에셋을 모르고 축, 표본, 삼각형, 미리 보기 점을 받는다. 그래프의 재생 노드 안에 작게 그릴 때(21.7.3절)도 같은 위젯을 읽기 전용으로 쓴다.

### 10.5.1 보이는 것

```
[삼각형][이름][맞춤]                    Speed [ 300.0 ]  Direction [ 0.0 ]
  180 ┌───────────┬───────────┬───────────┐
      │           │           │           │
 Dir. ├───────────◆ Walk_L ───┼───────────┤
      │         ╱ │ ╲         │           │
 -180 └───────────┴───────────┴───────────┘
      0               Speed              600
```

- 아이콘 단추 셋: Show Triangulation(`useGrid`면 "Show Sample Connections"), Show Sample Names, Stretch Grid to Fit(꺼져 있으면 두 축의 눈금 한 칸이 정사각형에 가깝게 가장 긴 축에 맞춘다). 상태는 창이 기억한다.
- 오른쪽 위에 고른 표본의 축 값 칸이 있다. 고르지 않으면 없다.
- 축에는 이름, 화살표, 양 끝의 값이 있다. 이름이 비면 "None"이 아니라 "Horizontal"과 "Vertical"이다.
- 축이 하나면 가로선 하나에 표본이 놓인다. 화면의 높이는 그대로다.
- 비어 있으면 "Drag and drop animations from the Asset Browser to place samples"가 보인다. 아래쪽에는 늘 "Hold Ctrl to move the preview point"가 흐리게 있다.

| 그림 | 뜻 |
|---|---|
| 작은 마름모(11 px) | 표본. 색은 보통, 마우스 아래, 고름, 끄는 중, 무효 |
| 큰 점(21 px), 초록 | 미리 보기의 입력 |
| 흐린 큰 점 | 완화한 뒤의 입력. 완화가 없거나 같은 자리면 그리지 않는다 |
| 옅은 선 | 눈금 |
| 진한 선 | 삼각형의 변. `useGrid`면 격자점과 그 점이 쓰는 표본을 잇는 선 |
| 채운 원의 크기 | 미리 보는 동안 표본의 가중. 표본 뒤에 옅게 그린다 |

표본과 점은 SVG다. 그라데이션을 쓰지 않는다. 삼각형은 재생이 쓰는 `BuildAnimationBlendLayout`의 결과를 그대로 그린다. 화면이 따로 나누지 않으므로 보이는 것과 재생이 어긋날 수 없다. 문제가 있어 나눌 수 없으면 삼각형 없이 표본만 그린다.

### 10.5.2 조작

| 조작 | 동작 |
|---|---|
| 누르기 | 표본에서 12 px 안이면 가장 가까운 것을 고른다. 빈 곳이면 고르기를 푼다. 하나만 고를 수 있다 |
| 끌기 | 3 px 넘게 움직이면 표본을 옮긴다. `Shift`를 누르고 있거나 축이 `snapToGrid`면 눈금에 붙는다. 여러 움직임이 실행 취소 한 단계다. `Esc`면 처음 자리로 돌아간다 |
| `Ctrl`을 누르고 움직이기 | 미리 보기 점이 포인터를 따라온다. 놓으면 그 자리에 머문다. 미리 보기 점을 직접 끌어도 된다 |
| `Alt`를 누르고 있기 | 미리 보기 점의 툴팁에 표본마다의 가중이 나온다 |
| 두 번 누르기 | 표본의 클립을 연다 |
| `Delete`, `Ctrl+C`·`X`·`V` | 고른 표본을 지우고, 복사하고, 자르고, 포인터의 자리에 붙인다. 그 자리에 표본이 있으면 붙이지 않고 까닭을 알린다 |
| 표본의 오른쪽 메뉴 | 표본의 Details(10.6절)가 메뉴 안에 있다. 그 아래에 Cut, Copy, Delete, Open Asset, Browse to Asset |
| 빈 곳의 오른쪽 메뉴 | Paste, View Options(단추 셋과 같은 것) |

- 툴팁: 이름, 축마다의 값, 한 장이면 그 프레임. 무효인 표본은 까닭이 먼저 나온다. `useGrid`인데 표본이 눈금 위에 있지 않아 그 자리에서도 가중이 1이 되지 않으면 알린다(UE와 같다): "Sample is not fully weighted at its own position".
- 화면의 아래쪽 상태 줄에 지금 할 수 있는 조작을 한 줄로 알린다.
- 읽기 전용이면 미리 보기 점과 표본만 그리고 아무것도 고를 수 없다.

### 10.5.3 끌어 놓기

| 놓는 자리 | 동작 | 끄는 동안의 안내 |
|---|---|---|
| 빈 자리 | 표본을 더한다. 여럿이면 분석이 있을 때 잰 값에 하나씩 놓는다. 분석이 없으면 첫째는 놓은 자리에, 나머지는 가까운 빈 눈금에 차례로 놓는다. 빈 눈금이 모자라면 놓을 수 없다 | "Add {Clip} at {X}, {Y}" |
| 표본의 위 | 클립을 바꾼다. 하나만 끌 때만 된다 | "Replace {A} with {B}" |
| 놓을 수 없음 | 아무 일도 없다 | 까닭: 클립이 아님, 스켈레톤이 다름, 가산 종류가 다름, 길이가 0 |

여럿 가운데 하나라도 안 되면 모두 넣지 않는다. 놓은 자리가 눈금에 붙는 규칙은 끌 때와 같다. UE는 분석이 없으면 여럿을 모두 같은 자리에 놓으려다 첫째만 넣는다.

## 10.6 Details, 저장(AB8e)

왼쪽 Asset Details의 순서는 UE와 같다.

| 묶음 | 내용 |
|---|---|
| Axis Settings | Horizontal Axis, Vertical Axis(축이 둘일 때). 이름, 범위, 눈금, `snapToGrid`, `wrapInput`, 완화 |
| Analysis | 축마다 함수와 그 설정, "Analyze {N} Samples" 단추(함수가 하나라도 있을 때) |
| Blend Samples | "{N} Samples"와 모두 지우는 단추, 표본마다 접히는 줄. 줄을 누르면 격자에서 고른다 |
| Input Interpolation | `useGrid`, `diagonal`, `rateAxis`. 축이 하나면 `diagonal`을 숨기고 `rateAxis`는 켜고 끄는 칸 하나로 보인다 |
| Sample Smoothing, Animation, Animation Events | 나머지 필드. `boneProfile`과 `rateAxis`는 고를 수 있는 것의 목록이다 |
| Preview | `previewBaseClip`(표본이 가산일 때) |

표본의 Details는 줄 안과 오른쪽 메뉴 안에서 같은 위젯이다: 클립, 축마다의 값, `rateScale`, 한 장과 그 시간(프레임 번호로도 넣는다), `includeInAnalyzeAll`, 잰 값과 단추. 0인 배율은 칸이 받지 않는다.

메뉴 안에서 고치는 동안 메뉴가 닫히지 않는다. 클립을 고르는 목록처럼 메뉴에서 여는 창이 닫혀도 바깥 메뉴는 남는다.

**편집과 저장.** 컴포지션 13.6절과 같다. 고치면 다음 프레임에 검사하고, 문제가 없으면 미리 보기 에셋을 맞춘다. 문제가 있어도 저장하고, 재생할 수 없다고 알린다. 무효인 표본이 있는 동안 미리 보기는 마지막으로 문제가 없던 것을 계속 재생한다. 빈 블렌드(`NoSamples`)는 문제로 붉게 보이지 않고 화면의 안내로 충분하다. 저장할 때만 알린다.

끄는 동안에는 삼각형과 표본만 새로 그리고 미리 보기 에셋은 놓은 뒤에 맞춘다. 재생 중인 위치와 미리 보기 점은 그대로다.

## 10.7 미리 보기

- 미리 보기 캐릭터는 `PlayAnimation`으로 블렌드를 재생하고, 프레임마다 `SetAnimationBlendInput`에 미리 보기 점을 준다. 완화한 점은 `SmoothedAnimationBlendInput`에서 읽는다. 게임과 같은 코드다.
- 미리 보기 점은 범위 밖에도 둘 수 있다. 속도 맞추기(`rateAxis`)와 감싸는 축이 범위 밖에서 어떻게 되는지 볼 수 있어야 한다. 화면에서 점은 격자 바깥 여백의 끝까지 간다.
- 처음에는 범위의 가운데다. 창을 닫을 때까지 기억한다. 범위가 바뀌어도 값은 그대로다.
- **재생 막대**는 컴포지션 13.7.2절의 것에서 사슬만 뺀 것이다: 처음, 뒤로 한 프레임, 역재생, 재생, 앞으로 한 프레임, 끝, 반복, 빠르기. 눈금은 비율(0–1)이고, 옆에 지금 표본으로 섞인 길이를 초로 보인다. 섞인 길이는 입력에 따라 바뀌기 때문이다. 한 프레임은 지금 섞인 길이에서 1/30초만큼의 비율이다.
- 멈춘 동안 점을 옮기면 자세가 바로 바뀐다. 시간이 흐르지 않으면 완화가 따라오지 않으므로, 멈춘 동안에는 입력과 가중의 완화를 새 입력에서 다시 시작한다. 재생 위치는 그대로다. 다시 재생하면 그 입력에서 이어 간다. 컴포넌트의 편집기용 함수 `RestartAnimationBlendSmoothing()`(AB8c)이 이 일을 한다.
- Root Motion은 Ignore, Loop, Loop and Reset이고 뜻은 컴포지션 13.7.3절과 같다. 긁을 때 되돌려 구하지 않고 캐릭터를 시작 자리에 둔다. 블렌드의 움직임은 지나온 입력에 따라 다르므로 자리만으로 다시 구할 수 없다.
- 이벤트는 이름만 잠깐 보인다.

**가산 블렌드의 바탕(AB8c).** 단일 재생은 가산 블렌드를 참조 pose에 더한다(6.6절). 조준 블렌드를 제대로 보려면 총을 든 자세에 더해야 한다. 컴포넌트에 편집기용 함수를 더한다(`ROCKS_WITH_EDITOR_DATA`).

```cpp
// 단일 재생이 가산이면 참조 pose 대신 clip의 자세에 더해 보인다(UE PreviewBasePose). 바탕은 자기
// 시간으로 반복하며 재생과 함께 진행하고, 재생을 멈추면 함께 멈춘다. 저장하지 않는다. 비어 있는
// 참조를 주면 참조 pose로 돌아간다. 로드하는 동안에는 전의 바탕을 그대로 쓴다.
//
// 오류: 잘못된 soft 참조 InvalidArgument, 할당 실패(지금 바탕 그대로).
Result<void> SetPreviewBaseClip(const SoftObjectRef<AnimationClip>& clip) noexcept;
```

- 로드한 클립의 스켈레톤이 다르거나 가산이면 쓰지 않고 `Warning`을 낸다. 창은 고르는 목록에서 미리 거른다.
- 바탕의 이벤트와 root motion은 내지 않는다. 커브는 블렌드의 것만 쓴다.
- 이 상태는 `ROCKS_WITH_EDITOR_DATA`가 아니면 아예 없다. 게임의 단일 재생은 전과 같다.

## 10.8 실행 취소와 단축키

- 끌기 하나, 메뉴 명령 하나, "Analyze" 한 번이 한 단계다. 축을 바꿔 붙은 표본의 이동도 그 단계에 든다.
- 실행 취소 뒤에 고른 표본이 없어졌으면 고르기를 푼다.
- 미리 보기 점, 화면의 단추, 재생은 실행 취소에 들지 않는다.
- 단축키: `Space` 재생과 일시정지, `←`·`→` 한 프레임, `Delete`, `Ctrl+C`·`X`·`V`, `Esc`. 글자를 치는 칸에서는 듣지 않는다.

## 10.9 UE와 다른 점

| 항목 | UE 5.8 | Rocks | 까닭 |
|---|---|---|---|
| 새 에셋의 종류 | 넷(1D, 2D, Aim Offset 둘) | 둘(1D, 2D) | 조준용인지는 클립이 정한다(ABD3) |
| 미리 보기 점을 옮기기 | `Ctrl`만 | `Ctrl`과 직접 끌기 | 보이는 점은 끌 수 있어야 한다 |
| 여럿을 한자리에 놓기 | 분석이 없으면 첫째만 들어간다 | 가까운 빈 눈금에 차례로 | 끌어 온 클립이 말없이 사라지지 않는다 |
| 범위 밖의 큰 값 | 한 칸씩 끝없이 넓힌다 | 상한을 넘으면 거절한다 | 잘못 넣은 값에 편집기가 멈춘다 |
| 범위 밖에 남은 표본 | 저장할 때 무효로 알린다 | 가장자리에 무효로 그리고 문제로 보인다 | 화면에서 잡을 수 있어야 고친다 |
| 표본의 가중 | `Alt` 툴팁의 숫자 | 숫자와 원의 크기 | 움직이는 동안 바로 보인다 |
| 멈춘 동안의 입력 완화 | 점이 따라오지 않는다 | 완화하지 않은 자세를 보인다 | 멈춰 놓고 자리마다의 자세를 본다 |
| 분석의 `World` 공간 | `World` | `Component` | 캐릭터 원점 기준이다 |
| 분석 함수를 더하기 | 플러그인이 더할 수 있다 | 엔진의 것만 | 쓰는 곳이 생기면 더한다. 가져올 때 경고한다 |
| 표본의 그래프(그래프 안의 블렌드) | 있다 | 없다 | 그래프에 붙박이 블렌드가 생길 때 정한다 |

## 10.10 시험

**AB8a(EngineTests).**

- 초안: 넣기, 옮기기, 바꾸기, 지우기마다 클립 배열과 번호. 같은 위치, 범위 밖(양쪽, 두 축), 넓히기의 상한, 축 하나일 때의 `y`.
- 축: 눈금 수, `min`, `max`를 `snapToGrid`를 켜고 끈 채 바꿈. 서로 가장 가까운 짝, 표본이 눈금보다 많을 때, 한 축만 붙일 때 겹치는 것, 눈금 간격이 축마다 다를 때.
- `Finish`를 두 번 불러도 같다. 할당 실패마다 초안이 그대로다. 무작위 편집 1,000번 뒤 범위 밖에 남은 표본을 빼면 문제가 없다.
- 문제 모으기: 첫째가 지금 함수의 결과와 같다. 3.2절의 규칙마다 하나, 둘 이상이 함께 있는 것.
- 편집기 전용 필드의 저장과 읽기, 쿠킹한 패키지에 없음, UE에서 가져오기.

**AB8b(EngineTests).** 손으로 만든 클립(일정한 속도, 일정한 회전, 원을 도는 본, 뿌리가 움직이는 클립)에서 함수 일곱과 공간 넷의 값. 구간의 처음과 끝, 두 프레임 클립, 배율(음수 포함), 소켓, 없는 본, 가산 클립. UE에서 같은 클립을 잰 값과의 golden 비교.

**AB8c(EngineTests).** 가산 블렌드의 자세가 바탕에 더한 것과 같다. 바탕이 없을 때 전과 bit까지 같다. 바탕의 반복, 가산이 아닌 블렌드에 준 바탕, 잘못된 바탕, 재생 중에 바꾸기. 멈춘 동안 완화를 다시 시작했을 때의 자세가 처음부터 그 입력으로 재생한 자세와 같고 위치가 그대로다.

**AB8d–AB8f(EditorTests).**

- 격자 화면: 자리와 값의 변환(두 맞춤 방식, 배율 125%), 고르기의 거리, 끌기와 `Shift`, 겹치는 자리, 취소, `Ctrl`과 직접 끄는 미리 보기 점, 읽기 전용, 축 하나.
- 메뉴와 단축키의 명령마다 실행 취소와 다시 실행 뒤 에셋이 처음과 같다.
- 끌어 놓기: 되는 것과 안 되는 까닭마다 하나. 분석이 있을 때와 없을 때 여럿.
- 미리 보기: 완화된 점, 멈춘 동안의 자세, 편집한 뒤 위치와 점이 그대로, 가산 블렌드의 바탕, 마지막으로 문제가 없던 것.
- 창을 닫으면 미리 보기 에셋과 World가 남지 않는다.

**self-test.** 편집기를 실제로 띄워 2축 블렌드를 만들고, 클립 셋을 끌어 놓고, 하나를 옮기고, 미리 보기 점을 움직여 자세가 바뀌는 것을 보고, 저장하고 다시 연다.

**화면 확인.** 빈 것, 축 하나에 표본 셋, 축 둘에 표본 아홉, 격자 보간, 범위 밖의 표본, 좁은 창, 125%와 150% 배율. UE의 같은 화면과 나란히 놓고 비교한다.
