# 10. 편집기 세부(AB8)

[목차](README.ko.md)

## 10.1 범위와 단계

`AnimationBlend` 에셋을 Strata에서 만들고, 표본을 놓고, 캐릭터로 미리 보는 화면이다. UE의 Blend Space 편집기에 대응한다. 배치와 조작은 UE 5.8을 따르고, 다르게 하는 것은 10.9절에 모은다.

창, 미리 보기 장면, 재생 막대, 저장의 규칙은 애니메이션 편집기가 함께 쓴다. 여기서 "21장"은 [애니메이션 그래프의 편집기 세부](../AnimationGraph/21-EditorDetail.ko.md), "컴포지션 13장"은 [컴포지션의 편집기 세부](../AnimationComposition/13-EditorDetail.ko.md)다.

| 단계 | 내용 | 먼저 있어야 할 것 |
|---|---|---|
| AB8a | 편집 계산(`AnimationBlendDraft`), 문제 모으기, 편집기 전용 필드와 임포트(10.3절) | AB7 |
| AB8b | 클립 분석(10.4절) | AB8a |
| AB8c | 가산 블렌드의 미리 보기 바탕, 섞인 길이와 바퀴 수(10.7절) | AB6 |
| AB8d | `EditorAnimation` 모듈, 격자 화면(10.5절) | AB8a |
| AB8e1 | 에셋을 읽고 고치는 편집 클래스, 문제의 글, 표본의 복사(10.6.1절) | AB8d |
| AB8e2 | 메뉴, 단축키, 끌어 놓기(10.5.2·10.5.4절) | AB8e1 |
| AB8e3 | 창과 배치, 새로 만들기, Details, 저장(10.2·10.6절) | AB8e2, Strata의 다음 묶음 |
| AB8f | 미리 보기와 재생 조작(10.7절), 그래프 노드 안의 작은 그림 | AB8c, AB8e3, AG9c(`AnimationPreview`) |

AB8a부터 AB8e2까지는 지금 트렁크에서 만들고 시험할 수 있다. AB8d는 셸에 등록할 것이 없는 위젯이라 모듈의 뼈대만 있으면 된다. 나머지 가운데 `GraphView`와 편집 적용의 공용 코드를 고치는 부분은 Strata의 묶음이 트렁크에 들어온 뒤에 한다.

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
//   AnimationBlendSample sample;
//   sample.position = Vec2(300.0f, 0.0f);
//   auto added = draft.AddSample(sample, clip);
//   if (!added) { return Result<void>::Failure(added.Error()); }
//   if (auto done = draft.Finish(); !done) { return done; }
//   ... draft.Axes(), draft.Samples(), draft.Clips()를 에셋에 쓴다
class AnimationBlendDraft final {
public:
    Result<void> Read(const AnimationBlendDraftInput& input) noexcept;

    // 다음 함수에 함께 드는 오류: 없는 번호나 유한하지 않은 값 InvalidArgument, 다른 표본과 같은
    // 위치 AlreadyExists, 넓히기의 상한을 넘는 위치나 표본 수의 상한 CapacityExceeded, 폭이 잘못된
    // 축에 놓기 NotReady, 할당 실패.
    //
    // position이 범위를 넘으면 축을 넓힌다. 감싸는 축이면 넓히지 않고 범위 안으로 감싼다.
    Result<uint32> AddSample(const AnimationBlendSample& value, const AnimationBlendDraftClip& clip) noexcept;
    // 여럿을 한꺼번에 옮긴다. 겹치는지는 모두 옮긴 뒤의 자리로 본다.
    Result<void> MoveSamples(Span<const AnimationBlendSampleMove> moves) noexcept;
    // 위치와 배율은 그대로 두고 클립만 바꾼다. 한 장의 시간이 새 클립을 넘으면 끝으로 자른다.
    Result<void> ReplaceClip(uint32 sample, const AnimationBlendDraftClip& clip) noexcept;
    // 배율, 한 장, 분석 포함 여부를 바꾼다. value의 clip과 position은 보지 않는다.
    Result<void> SetSample(uint32 sample, const AnimationBlendSample& value) noexcept;
    Result<void> RemoveSamples(Span<const uint32> samples) noexcept;
    Result<void> SetAxis(uint32 axis, const AnimationBlendAxis& value) noexcept;

    Result<void> Finish() noexcept;
};
```

- `AnimationBlendDraftInput`은 축, 표본, `useGrid`, 클립마다의 `AnimationBlendDraftClip`(에셋 id, 길이, `rateScale`, 가산 종류)이다. 클립의 스켈레톤과 기준 클립은 화면이 초안에 넘기기 전에 본다. 가산 종류는 초안이 본다(다르면 `TypeMismatch`).
- `Read`는 규칙을 어긴 에셋도 받는다. 임포트가 그런 에셋을 저장할 수 있고, 고치려고 여는 것이기 때문이다. `min`이 `max`보다 작지 않거나 유한하지 않거나 `gridDivisions`가 0인 축에서는 눈금에 붙이기, 넓히기, 간격 지키기를 하지 않는다. `SetAxis`로 고치면 그때부터 한다.
- `Finish`는 표본을 눈금에 붙이고(10.3.3절), 어느 표본도 쓰지 않는 클립을 `clips`에서 빼고 번호를 맞춘다. 표본의 순서는 바꾸지 않는다. 가중이 같을 때 어느 표본이 이끌고 이벤트를 내는지를 번호가 정하기 때문이다(4장, 5장). 지우면 뒤의 번호가 당겨지고, 화면은 고른 번호를 함께 맞춘다.

### 10.3.2 표본의 규칙

- **같은 위치.** 3.2절과 같은 함수로 본다. 같은 위치로는 넣거나 옮길 수 없다. 끄는 동안 다른 표본 위를 지나면 마지막으로 옮길 수 있던 자리에 머문다(UE와 같다). 초안은 처음 값에서 다시 만드므로 그 자리는 화면이 기억해 다시 넣는다. 임포트한 에셋에 처음부터 겹쳐 있던 짝은 세지 않는다. 그래야 하나씩 떼어 놓을 수 있다.
- **범위 밖.** 화면에서 끌 때와 숫자 칸은 범위로 자른다(UE와 같다). 분석한 값과 붙여 넣은 값은 자르지 않고 축을 넓힌다. 자르면 잰 속도가 조용히 바뀐다. 눈금 한 칸씩 넓히고 `gridDivisions`를 그만큼 더하므로 눈금의 간격이 지켜진다(UE와 같다).
- **한 축만 옮기기.** 숫자 칸 하나를 고치거나 한 축만 분석하면 그 축만 옮긴다(`AnimationBlendSampleMove::movesX`, `movesY`). 옮기지 않는 축은 값이 범위 밖이어도 그대로 두고 넓히지 않는다. 범위를 줄여 밖에 남은 표본의 다른 축을 고칠 때 줄인 범위가 되돌아가지 않게 한다. 둘 다 유한하지 않은 자리도 이렇게 하나씩 고친다.
- **한 장의 시간.** 한 장을 쓰지 않으면 유한한지만 본다. 켤 때 남아 있던 시간이 클립 밖이면 클립 안으로 자른다. 화면이 숨기던 칸이기 때문이다.
- **넓히기의 상한.** 넓힌 뒤의 `gridDivisions`는 1,000을 넘을 수 없고, `useGrid`면 64를 넘을 수 없다. 넘으면 넣지 않고 까닭을 알린다. UE는 상한 없이 한 칸씩 더하므로 분석한 값이 아주 크면 멈춘다. 0칸인 축은 간격이 없어 넓힐 수 없다(`NotReady`). 범위 안에는 놓을 수 있다.
- **감싸는 축**은 넓히지 않는다. 폭이 곧 한 바퀴이므로 넓히면 모든 입력의 뜻이 바뀐다. 범위 안의 같은 입력으로 감싼다(200도는 −160도). UE는 넓힌다. `min`과 `max`는 같은 입력이지만 두 끝에 같은 클립을 놓는 것이 보통이므로 막지 않는다. 한쪽 끝에만 표본이 있으면 문제가 아니라 안내로 알린다: "Wrapped axis has a sample at only one end".
- **클립의 조건.** 스켈레톤이 같고, 이미 있는 표본과 가산 종류가 같고, `rateScale`이 0이 아니다. 프레임이 하나뿐인 클립도 받는다. 가산 종류는 검증처럼 표본이 쓰는 클립 가운데 앞 번호와 비교한다. 가산이면 기준 클립도 3.2절의 규칙에 맞아야 한다. 표본이 하나뿐이고 그것을 바꾸는 것이면 가산 종류를 보지 않는다. UE는 그때도 막는다.

### 10.3.3 축을 바꿀 때

표본의 위치는 축 값이다. 범위를 바꿔도 비율로 옮기지 않는다(UE와 같다).

- `snapToGrid`인 축에서 `min`이나 `max` 하나만 바꾸면 눈금의 간격을 지킨다. 폭을 간격으로 나눈 수를 반올림해(적어도 1) `gridDivisions`로 하고, 바꾼 끝을 그 눈금에 맞춘다(UE와 같다). 간격이 100일 때 `max`에 610을 넣으면 600이 된다. 칸 수가 위의 상한을 넘으면 받지 않는다.
- 그 밖에는(둘 이상을 함께 바꿈, 앞의 간격이 잘못됨) 준 값을 그대로 쓴다.
- `snapToGrid`를 켜거나 눈금이 바뀌면 `Finish`가 표본을 새 눈금에 붙인다.
- 새 범위 밖에 남은 표본은 그대로 두고 문제로 보인다. 범위를 크게 넓혀 두 표본의 차이가 범위의 0.00001 이하가 된 것도 그렇다(3.2절의 겹침). 화면에는 가장자리에 붙여 무효 색으로 그리므로 고르고 끌 수 있다.
- `min`이 `max`와 같거나 크게 되는 값은 받지 않는다(`InvalidArgument`). 0칸과 쓸 수 없는 완화 값도 같다. 상한을 넘는 눈금 수를 직접 넣으면 `CapacityExceeded`다.
- 바꾼 칸만 본다. 문제가 있는 에셋을 한 칸씩 고치기 때문이다. 두 끝이 모두 유한하지 않으면 하나를 고칠 때 순서를 보지 않는다. `SetSample`도 같다.

**눈금에 붙이기.** 범위 안의 표본만 붙인다. 밖에 있는 것까지 붙이면 범위를 줄였을 때 표본이 말없이 다른 속도로 끌려온다. 밖의 것은 가장 가까운 표본을 고를 때도 세지 않는다. 안의 것이 붙는 것을 막지 않기 위해서다.

- 축 둘이 모두 `snapToGrid`면 눈금의 점과 표본이 서로 가장 가까운 짝일 때만 붙인다. 거리는 눈금의 간격으로 나눈 값으로 재고, 거리가 같으면 앞 번호가 먼저다. 표본 하나가 옮겨 가면 다른 표본의 짝이 새로 생길 수 있으므로 바뀌는 것이 없을 때까지 되풀이한다. 붙은 표본은 다시 움직이지 않아 표본 수 안에 끝난다.
- 축 하나만이면 그 축의 가장 가까운 눈금(0번에서 `gridDivisions`번)으로 옮기되, 다른 표본과 같은 위치가 되면 옮기지 않는다. 두 눈금의 가운데면 앞의 눈금이다(UE는 뒤의 것).
- 눈금의 값은 `min + 번호 × 폭 ÷ 칸 수`다. 한 칸의 폭을 먼저 구해 곱하면 끝 눈금이 범위를 조금 벗어날 수 있다.
- 눈금보다 표본이 많으면 붙지 않은 것이 남는다. 문제는 아니다.

### 10.3.4 편집기 전용 필드

`EditorOnly`이고 쿠킹한 패키지에 없다. 참조는 약하고, 편집기 패키지에는 `EditorOnly` 의존으로 적힌다.

| 타입 | 필드 | 뜻 | UE |
|---|---|---|---|
| `AnimationBlend` | `previewMesh` | 미리 보기 메시(21.5.1절) | `PreviewSkeletalMesh` |
| `AnimationBlend` | `previewBaseClip` | 가산 블렌드를 더해 보일 바탕 클립. 비어 있으면 표본의 순서로 처음 나오는 기준 클립(`AnimationClipBaseClip`), 하나도 없으면 참조 pose | `PreviewBasePose` |
| `AnimationBlend` | `analysis` | 축마다 분석 설정 하나(`AnimationBlendAnalysis`). 비어 있거나 축보다 적으면 나머지는 `None`이다 | `AnalysisProperties` |
| `AnimationBlendSample` | `includeInAnalyzeAll` | "Analyze All"에 드는지. 기본은 참 | `bIncludeInAnalyseAll` |

UE는 표본을 더하거나 지울 때마다 `PreviewBasePose`를 다시 정한다. 여기서는 사용자가 고른 것만 저장하고 비었을 때의 값은 그때 구한다. UE에서 가져올 때는 UE가 스스로 정한 값과 다를 때만 옮긴다. 다른지는 UE 플러그인이 내보낼 때 본다(교환 23.3절). UE는 기준 pose로 쓰지 않는 `RefPoseSeq`도 세므로, 그런 클립에서는 비었을 때의 바탕이 UE와 다르다. 일부러 비운 값은 옮기지 않는다.

임포트는 네 필드를 옮긴다(교환 23.5, 23.6절). UE의 분석 설정이 엔진의 것이 아니면(플러그인이 더한 함수) `None`으로 두고 경고한다.

### 10.3.5 문제

`ValidateAnimationBlend`는 첫 문제 하나를 돌려준다. 모두를 모으는 함수를 같은 규칙으로 만들고 지금 함수는 그 첫째를 돌려주게 한다. 이름은 `CollectAnimationBlendIssues`다. 앞의 문제 때문에 뜻이 없는 검사는 건너뛴다.

| 문제 | 건너뛰는 것 |
|---|---|
| 스켈레톤이 없음 | 클립과 기준 클립의 스켈레톤 비교, 블렌드 프로필 |
| 축의 수가 틀림 | 표본의 위치와 겹침, `rateAxis`가 가리키는 축 |
| 축의 범위가 틀림 | 그 축에서 표본이 범위 안인지. 유한한지는 본다. 겹침은 범위로 나누지 않은 값으로만 본다 |
| 클립이 비었거나 풀리지 않음 | 그 클립의 배율과 가산 종류, 표본의 시간이 길이 안인지 |
| 클립이 앞의 것과 같음 | 그 클립의 나머지와 쓰지 않음. 그것만 쓰면 앞의 클립을 쓴 것으로 본다 |
| 클립의 스켈레톤이 다름 | 그 클립의 기준 클립 |
| 표본이 없거나 256개를 넘음 | 표본 하나하나와 쓰지 않는 클립 |
| 표본의 위치가 틀림 | 그 표본이 앞의 것과 겹치는지 |

가산 종류는 읽은 클립 가운데 첫째와 비교한다. 본별 속도 한 항목에는 문제를 하나만 붙인다.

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

`AnimationBlendAnalysis`의 필드다. 한 구조체에 모두 두고 함수가 쓰지 않는 칸은 Details에서 숨긴다. 함수를 바꿔도 앞의 값이 남는다. UE는 함수마다 다른 객체를 만들고 앞의 객체를 따로 기억한다. 기본값은 UE와 같다.

| 필드 | 기본값 | 쓰는 함수 |
|---|---|---|
| `function` | `None` | |
| `axis` | `PlusX` | 위치와 빠르기를 재는 넷 |
| `angle` | `Pitch` | 방향을 재는 셋 |
| `bone`, `socket` | 비어 있음 | 모두. 잴 자리. `socket`이 있으면 그것을 쓴다 |
| `space`, `spaceBone`, `spaceSocket` | `Component`, 비어 있음 | 모두. 기준 자리 |
| `startFraction`, `endFraction` | 0, 1 | 모두. 클립에서 잴 구간 |
| `boneForward`, `boneRight` | `PlusX`, `PlusY` | 방향을 재는 셋 |
| `characterForward`, `characterUp` | `PlusY`, `PlusZ` | 방향을 재는 셋 |
| `yawFrom` | `AimDirection` | 방향을 재는 셋. Yaw를 본의 오른쪽 축에서(`AimDirection`), 앞 축에서(`PointDirection`) 구한다 |

구간의 처음과 끝은 비율에 프레임 수를 곱해 내림한 프레임이다. 끝이 처음보다 앞이면 처음과 같다. 빠르기를 재는 함수에서는 처음과 끝 모두 마지막에서 하나 앞까지다. UE는 처음을 자르지 않아서 구간이 클립의 끝에서 시작하면 마지막 프레임과 첫 프레임의 차이를 잰다.

각은 이웃한 프레임에서 가까운 쪽으로 잇는다(ABD20). 방향의 평균은 이은 각을 평균한 뒤 ±180도로 되돌리고, `DeltaOrientation`은 ±180도 안의 차이다. 각속도도 두 회전 사이의 짧은 쪽으로 잰다.

| 공간 | 뜻 |
|---|---|
| `Component` | 캐릭터의 원점(UE World) |
| `Fixed` | 기준 본의 구간 첫 프레임 자리 |
| `Changing` | 기준 본의 그 프레임 자리. 빠르기를 구할 때는 그 자리가 움직이지 않는 것으로 본다 |
| `Moving` | 기준 본의 그 프레임 자리. 기준이 움직인 만큼도 빠르기에 든다 |

UE의 `World`는 캐릭터 원점 기준인데 이름이 World 좌표로 읽히므로 `Component`라고 한다.

```cpp
// 클립에서 축 하나의 값을 잰다(UE BlendSpaceAnalysis — Docs/Design/AnimationBlend 10.4절).
//
// 오류: 함수가 None이거나, 프레임이 하나뿐인데 Position과 Orientation이 아님 NotReady, 본이나
// 소켓이 스켈레톤에 없음 NotFound,
// 구간이나 배율이 유한하지 않거나 방향을 재는 두 축이 나란함 InvalidArgument, 기준 자리의 크기가
// 0이거나 결과가 유한하지 않음 CorruptData, 할당 실패.
Result<float> AnalyzeAnimationClip(const AnimationClipAnalysisInput& input,
                                   const AnimationBlendAnalysis& analysis) noexcept;

// 분석할 재생 자료를 원본에서 만든다.
Result<void> BuildClipAnalysisPlayback(const ClipSource& source, const Skeleton& skeleton,
                                       ClipInterpolation interpolation,
                                       ClipPlayback& out) noexcept;
```

- `AnimationClipAnalysisInput`은 스켈레톤, 클립의 재생 자료(`ClipPlayback`)와 보간 방식과 `retargetSource`, 클립의 `rateScale`과 표본의 `rateScale`이다. 빠르기를 재는 함수는 두 배율을 곱한다.
- **자료는 원본에서 만든다.** 편집기가 연 클립에는 쿠킹한 재생 자료가 없다. `BuildClipAnalysisPlayback`이 `source`를 `BuildClipPlayback`에 원본의 frame rate로 넣어 만든다. 커브는 넣지 않는다. 쿠킹을 기다리지 않으므로 막 가져온 클립을 끌어 놓아도 바로 잴 수 있고, UE처럼 원본 프레임을 잰다. 창이 클립마다 하나씩 갖고 있다가 클립이 바뀌거나 창이 닫히면 버린다.
- 자세는 프레임마다 스켈레톤의 비율로 구한다. 메시 없이 스켈레톤만으로 만든 `PoseSkeleton`([AnimationRuntime](../AnimationRuntime/03-PoseSkeleton.ko.md) 3.3절)을 쓴다. 식과 프레임을 고르는 규칙은 UE를 따르고 golden으로 비교한다(10.10절). `None`이나 없는 본에서 0을 돌려주지 않는다. 0은 뜻 있는 값이다.
- 프레임이 둘인 클립도 그 사이의 빠르기를 잰다. UE는 0으로 둔다.
- root는 고정하지 않는다. root motion을 켰거나 `forceRootLock`이 참이어도 실제로 간 거리가 나와야 하기 때문이다(UE `bIncorporateRootMotionIntoPose`). 평가의 문맥(`ClipPoseContext`)에 둘 다 거짓으로 준다. `AnimationTools`가 `AnimationRuntime`에 의존하게 된다.
- 한 장 표본이 하나라도 있으면 분석을 쓸 수 없다. Details가 함수를 고르는 줄 대신 까닭을 보인다(UE와 같다).
- 가산 클립은 차이가 아니라 원본의 자세 그대로 잰다. UE는 기준 자세를 뺀 차이를 만든 뒤 같은 기준 자세에 다시 더한다(`bRetrieveAdditiveAsFullPose`). 결과가 원본의 자세이므로 기준 클립이 없어도 된다.

**쓰는 곳.**

| 때 | 동작 |
|---|---|
| 클립을 끌어 놓음 | 분석이 있는 축은 잰 값에, 없는 축은 놓은 자리에 둔다(10.5.4절) |
| Details의 "Analyze {N} Samples" | `includeInAnalyzeAll`인 표본을 모두 잰 값으로 한꺼번에 옮긴다. N은 그 표본의 수다. 옮긴 뒤 같은 위치가 되는 표본이 있으면 그 가운데 앞 번호만 옮기고 나머지는 제자리에 두며 그 수를 알린다. 제자리에 둔 것과 겹치게 된 표본도 제자리에 둔다. 바뀌는 것이 없으면 실행 취소 단계를 만들지 않는다. 두 번 눌러도 결과가 같다. UE는 하나씩 옮기므로 앞 표본이 뒤 표본의 옛 자리에 막힌다 |
| 표본의 Details | 축마다 잰 값과 "Set"(그 축만), "Move"(모두), "Duplicate"(잰 값에 같은 표본을 하나 더). 겹치면 꺼지고 까닭을 보인다 |

붙여넣기에는 분석을 쓰지 않는다. 사용자가 고른 자리이기 때문이다. 잰 값은 클립, 배율, 설정이 바뀔 때만 다시 구한다. 화면 스레드에서 바로 재되, 잴 본에서 root까지만 계산하므로 클립이 길어도 짧게 끝난다. 재지 못하면(없는 본 등) 끌어 놓을 때는 놓은 자리를 쓰고 까닭을 알림으로 보인다. Details에서는 값 대신 까닭을 보인다.

## 10.5 격자 화면(AB8d)

`EditorAnimation`의 `AnimationBlendGrid`다. 에셋을 모르고 축, 표본, 삼각형, 표본마다의 가중, 미리 보기 점을 받는다. 그래프의 재생 노드 안에 작게 그릴 때(21.7.3절)도 같은 위젯을 읽기 전용으로 쓴다.

### 10.5.1 보이는 것

```
[삼각형][이름][맞춤]  Speed [ 300.0 ]  Direction [ 0.0 ]
  180 ┌───────────┬───────────┬───────────┐
      │           │           │           │
 Dir. ├───────────◆ Walk_L ───┼───────────┤
      │         ╱ │ ╲         │           │
 -180 └───────────┴───────────┴───────────┘
      0               Speed              600
```

- 아이콘 단추 셋: Show Triangulation(처음에 켜짐), Show Sample Names(꺼짐), Stretch Grid to Fit(켜짐. 끄면 격자 전체를 정사각형으로 그린다). `useGrid`면 삼각형 단추가, 축이 하나면 삼각형과 맞춤 단추가 없다(UE와 같다). 상태는 창이 기억한다.
- 단추 옆에 고른 표본의 축 값 칸이 있다. 고르지 않았거나 끄는 동안에는 없다. 끄는 동안에는 끄는 표본이나 점의 바로 위에 축마다의 값이 보인다.
- 축에는 이름, 화살표, 양 끝의 값이 있다. 이름이 비면 "None"이 아니라 "Horizontal"과 "Vertical"이다.
- 축이 하나면 가로선 하나에 표본이 놓인다. 화면의 높이는 그대로다.
- 비어 있으면 "Drag and drop animations from the Asset Browser to place samples"가 보인다. 아래쪽에는 상태 줄이 있다(10.5.2절).

| 그림 | 뜻 |
|---|---|
| 작은 마름모(11 px) | 표본. 색은 보통, 마우스 아래, 고름, 끄는 중, 무효 |
| 큰 점(21 px), 초록 | 미리 보기의 입력 |
| 흐린 큰 점 | 완화한 뒤의 입력. 완화가 없거나 같은 자리면 그리지 않는다 |
| 옅은 선 | 눈금 |
| 진한 선 | 삼각형의 변. 표본이 한 직선 위에 있으면 이웃한 표본을 잇는 선. `useGrid`면 없다 |
| 붉은 삼각형 | 너무 얇거나 작은 삼각형. 입력이 조금만 바뀌어도 자세가 크게 바뀐다. 기준은 UE와 같다 |
| 표본 뒤의 붉은 원 | `useGrid`에서 그 표본의 자리에 가도 가중이 낮은 표본. 낮을수록 진하다 |
| 표본 뒤의 채운 원의 크기 | 미리 보기 입력에서 표본의 가중 |
| 칠한 삼각형 | `Alt`를 누르는 동안 미리 보기 입력이 든 삼각형. 두 표본 사이면 그 선, `useGrid`면 입력이 든 격자 칸 |

표본과 점은 SVG다. 그라데이션을 쓰지 않는다. 삼각형은 재생이 쓰는 `BuildAnimationBlendLayout`의 결과를 그대로 그린다. 화면이 따로 나누지 않으므로 보이는 것과 재생이 어긋날 수 없다.

- 이 함수는 배치가 맞는 값만 받는다(어기면 assert). 그래서 화면은 먼저 문제 가운데 배치에 관한 것(`AxisCount`, `AxisRange`, `AxisGrid`, `NoSamples`, `TooManySamples`, `SamplePosition`, `DuplicatePosition`)이 있는지 보고, 있으면 부르지 않고 삼각형과 가중 없이 표본만 그린다. 클립만의 문제면 그대로 나눈다.
- 가중은 미리 보기의 재생기에서 읽지 않고 그린 배치에 `FindAnimationBlendWeights`를 불러 구한다. 미리 보기는 끄는 동안이나 문제가 있는 동안 앞의 블렌드를 재생하므로 번호가 다를 수 있다. 입력은 완화한 것이다. 보이는 자세의 가중이기 때문이다. 표본 가중의 완화(`weightSpeed`)까지는 보이지 않는다(UE와 같다).
- 끄는 동안에도 움직일 때마다 다시 나눈다. 표본 256개에서 걸리는 시간을 재고, 한 프레임을 넘으면 놓은 뒤에 나눈다.

### 10.5.2 조작

| 조작 | 동작 |
|---|---|
| 누르기 | 표본에서 12 px 안이면 가장 가까운 것을 고른다. 빈 곳이면 고르기를 푼다. 하나만 고를 수 있다 |
| 끌기 | 3 px 넘게 움직이면 표본을 옮긴다. `Shift`를 누르고 있거나 축이 `snapToGrid`면 눈금에 붙는다. 여러 움직임이 실행 취소 한 단계다. `Esc`면 처음 자리로 돌아간다. 창이 포커스를 잃으면 그 자리에 놓은 것으로 한다 |
| `Ctrl`을 누르고 움직이기 | 미리 보기 점이 포인터를 따라온다. 놓으면 그 자리에 머문다. 미리 보기 점을 직접 끌어도 된다 |
| `Alt`를 누르고 있기 | 표본마다의 가중을 숫자로 보이고 입력이 든 삼각형을 칠한다 |
| `Esc` | 끌지 않을 때는 고르기를 푼다 |
| 두 번 누르기 | 표본의 클립을 연다 |
| `Delete`, `Ctrl+C`·`X`·`V` | 고른 표본을 지우고, 복사하고, 자르고, 포인터의 자리에 붙인다. 표본의 값을 모두 가져온다. 그 자리에 표본이 있거나 클립을 놓을 수 없으면 붙이지 않고 까닭을 알린다 |
| 표본의 오른쪽 메뉴 | Cut, Copy, Delete, Open Asset, Browse to Asset, 표본의 Details(10.6절), View Options |
| 빈 곳의 오른쪽 메뉴 | Paste, View Options(단추 셋과 같은 것) |

- 툴팁: 번호와 이름, 축마다의 값, 한 장이면 그 프레임. 무효인 표본은 까닭이 먼저 나온다. 이름 표시에도 번호가 붙는다. `useGrid`에서 표본의 자리에 가도 가중이 1이 되지 않으면 그 값을 알린다: "Self weight is zero", "Self weight is low: 0.08", "Self weight: 0.85"(UE와 같다).
- 화면의 아래쪽 상태 줄에 지금 할 수 있는 조작을 한 줄로 알린다. 보통은 "Hold Ctrl to move the preview point, and Alt to show weight details", 표본 위에서는 "Drag to move the sample, with Shift to snap to the grid", 끄는 동안에는 "Hold Shift to snap to the grid. Press Esc to cancel"이다.
- `Ctrl`은 누르는 순간이 아니라 누른 채 움직일 때 점을 옮긴다. 누르는 순간 옮기면 `Ctrl+C`를 칠 때마다 점이 뛴다.
- `Ctrl`을 누르고 있어도 포인터의 자리가 바뀐 때만 점을 옮긴다. 창은 다시 그릴 때마다 움직이지 않은 포인터의 이동 사건도 만들기 때문이다. 점을 눌렀다가 움직이지 않고 놓으면 그대로다.
- `Esc`로 끌기를 취소하면 단추를 놓을 때까지 그 포인터의 움직임은 아무 일도 하지 않는다.
- 축 값 칸에서 화살표 키는 `snapToGrid`인 축이면 눈금 한 줄, 아니면 스핀 상자의 단계만큼 옮긴다. 칸에 글을 치는 동안 고른 표본이나 그 값이 밖에서 바뀌면 치던 글은 버린다.
- 칸을 끄는 동안 고른 표본이 바뀌면 끌기를 취소하고 칸이 쥔 포인터도 놓는다. 새 표본은 움직이지 않는다.
- 표본과 미리 보기 점이 겹치면 표본을 잡는다. 점은 `Ctrl`로 옮길 수 있다.
- 읽기 전용이면 그림은 그대로이고 단추와 안내가 없으며 아무것도 고를 수 없다.

### 10.5.3 코드

`Engine/Source/Editor/EditorAnimation/Private/Blend/`에 둔다. 좌표 계산은 요소 없이 시험할 수 있게 따로 둔다.

| 클래스 | 하는 일 |
|---|---|
| `AnimationBlendGridSource` | 화면이 읽고 고치는 자료의 인터페이스. 에셋은 AB8e의 편집기가 잇는다 |
| `AnimationBlendGridTransform` | 축 값과 화면 자리의 변환, 눈금에 붙이기 |
| `AnimationBlendGridView` | 그리기, 고르기, 끌기 |
| `AnimationBlendGridFields` | 고른 표본의 축 값 칸 |
| `AnimationBlendGrid` | 단추 셋, 축 값 칸, 화면, 상태 줄을 묶은 위젯 |

```cpp
class AnimationBlendGridSource {
public:
    // 아래 값 가운데 하나라도 바뀌면 달라진다. 화면이 프레임마다 확인한다.
    virtual uint64 Revision() noexcept = 0;
    virtual Span<const AnimationBlendAxis> Axes() const noexcept = 0;
    virtual Span<const AnimationBlendSample> Samples() const noexcept = 0;
    virtual bool UsesGrid() const noexcept = 0;
    virtual AnimationBlendDiagonal Diagonal() const noexcept = 0;
    // 배치에 관한 문제가 있으면 참이다. 참인 동안 화면은 삼각형과 가중을 그리지 않는다.
    virtual bool HasPlacementIssue() const noexcept = 0;
    virtual Text AxisName(uint32 axis) const noexcept = 0;
    virtual Text SampleName(uint32 sample) const noexcept = 0;
    // 무효인 까닭이다. 문제가 없으면 비어 있다.
    virtual Text SampleIssue(uint32 sample) const noexcept = 0;
    // 한 장의 프레임 번호다. 한 장이 아니면 비어 있다.
    virtual Optional<int32> SampleFrame(uint32 sample) const noexcept = 0;

    // 이미 열린 묶음이 있으면 거짓이다.
    virtual bool BeginEdit(const Text& label) noexcept = 0;
    virtual Result<void> MoveSample(const AnimationBlendSampleMove& move) noexcept = 0;
    virtual void EndEdit(bool apply) noexcept = 0;
};
```

- **편집 묶음은 소스가 연다.** `MoveSample`은 늘 `BeginEdit` 때의 값에서 옮긴다. 앞의 움직임에 이어서 옮기지 않으므로 끄는 동안의 자리가 쌓이지 않는다. 실패하면 소스는 앞의 자리 그대로다. 그래서 다른 표본 위를 지날 때 마지막으로 옮길 수 있던 자리에 머문다. `EndEdit(false)`는 소스를 `BeginEdit` 때로 되돌린다. 화면이 처음 자리를 다시 넣어 되돌리지 않는다. 처음 자리가 범위 밖이면 다시 넣을 때 축이 넓어지기 때문이다.
- 묶음은 한 번에 하나다. 두 손가락으로 칸과 표본을 함께 끌면 먼저 연 쪽만 옮기고, `BeginEdit`가 거짓인 쪽은 끌기를 시작하지 않는다.
- 소스를 다시 읽으면 바로 앞 배치의 크기와 여백으로 자리를 다시 구한다. 다음 배치를 기다리면 칸의 확정과 표본 누르기가 한 사건에서 이어질 때 옛 자리에서 표본을 찾는다.
- 제자리에 놓으면 `EndEdit(false)`다. 실행 취소에 빈 단계가 남지 않는다.
- 쓸 수 없는 범위(`AxisRange`)의 축은 그 축의 자리를 가운데로 그리고, 끌어도 그 축은 옮기지 않는다.
- 끌 때는 누른 자리와 표본의 가운데의 차이를 지킨다. 표본이 포인터로 뛰지 않는다.
- 끄는 동안 소스가 밖에서 바뀌어 그 표본이 없어지면 끌기를 끝낸다.
- 가중은 표본마다 자기 자리에 보인다. 재생은 같은 한 장을 쓰는 표본들을 하나로 합치지만(4장), 합쳐서 보이면 점이 있는 표본이 아니라 다른 표본의 원이 커진다. 화면은 자기 배치의 `mergedSamples`를 저마다의 번호로 바꾼 뒤 가중을 구한다.
- 눈금의 간격이 4 px보다 좁으면 몇 칸마다 하나만 그린다. 붙는 자리는 그대로다.
- 축의 이름과 화살표는 양 끝의 값 사이에 들어갈 때만 그린다.
- 입력, 그리기, 글자 도우미(`ElementInput.h`, `EditPaint.h`, `LabelPool`)는 `ToolElements`의 것을 쓴다. `Private`에 있던 셋을 공개 헤더로 옮긴다([UiToolkit 53.12.3절](../UiToolkit/53-Ut6Completion/53.12-Uh7Design.ko.md)).

메뉴와 단축키, 끌어 놓기는 AB8e2가 더한다. 화면은 오른쪽 클릭과 두 번 누르기를 알리고, 자리 찾기(`FindSample`, `FindValue`)와 놓을 자리 표시(`SetDropMark`)를 준다.

### 10.5.4 끌어 놓기

| 놓는 자리 | 동작 | 끄는 동안의 안내 |
|---|---|---|
| 표본의 위 | 클립을 바꾼다. 하나만 끌 때만 된다 | "Replace {A} with {B}" |
| 그 밖 | 표본을 더한다 | "Add {Clip} at {X}, {Y}" |
| 놓을 수 없음 | 아무 일도 없다 | 까닭: 클립이 아님, 10.3.2절의 조건, 표본 256개, 빈 자리 없음 |

- **표본의 위인지**는 포인터에서 12 px 안에 표본이 있거나, 눈금에 붙인 자리가 표본과 같은 위치인지로 정한다. 둘이 다른 표본이면 붙인 자리의 것이다.
- **자리.** 분석이 있는 축은 잰 값, 없는 축은 놓은 자리이고 끌 때와 같이 눈금에 붙는다. 그 자리가 이미 차 있으면(있는 표본, 함께 놓은 앞의 클립) 가까운 빈 눈금에 놓는다. 다만 두 축을 모두 쟀으면(축이 하나면 그 축) 잰 값에서 벗어나지 않고 "놓을 수 없음"이다. 잰 속도와 다른 자리에 놓으면 분석한 뜻이 없다. 까닭에 겹친 표본의 이름을 보인다.
- **가까운 빈 눈금**은 분석이 없는 축에서만 찾는다. 거리는 칸 수로 재고, 같으면 가로, 세로 순으로 작은 값이 먼저다.
- 여럿 가운데 하나라도 놓을 수 없으면 모두 넣지 않는다. UE는 분석이 없으면 여럿을 모두 같은 자리에 놓으려다 첫째만 넣는다.

## 10.6 Details, 저장(AB8e3)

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

### 10.6.1 편집 클래스(AB8e1)

`AnimationBlendEdits`가 열린 에셋 하나를 읽고 고친다. 격자 화면의 소스(`AnimationBlendGridSource`)이고, 메뉴와 끌어 놓기와 Details도 이것으로 고친다.

```cpp
AnimationBlendEdits edits(allocator);
edits.Start({.document = document, .packages = &packages, .blend = blend, .onFailed = notify});
auto clip = edits.ReadClip(walk);          // 놓을 수 있는 클립인지 본다
(void)edits.Edit("Add Sample", BlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
    return draft.AddSample(sample, clip.Value()) ? ... ;
}));                                       // 실행 취소 한 단계
```

- **읽기.** 값은 떠 온 초안이다. `Revision()`이 블렌드, 스켈레톤, 클립, 기준 클립의 변경 표지(`MutationStamp`)와 에셋 색인의 번호를 보고, 하나라도 달라졌으면 다시 읽는다. 문서의 번호만 보면 다른 창에서 고친 클립의 길이나 가산 종류, 바뀐 에셋 이름을 놓친다. Registry가 바쁘면 그대로 두고 다음에 다시 본다.
- **쓰기.** 편집 하나가 `EditRecorded` 한 번이다. `clips`와 `samples`는 편집 필드가 아니어서 필드 명령으로는 고칠 수 없다. 초안을 `Finish`로 마무리한 값이 에셋과 같으면 쓰지 않는다. 실패하면 에셋은 그대로이고 까닭을 알린다.
- **끄는 동안에는 에셋을 고치지 않는다.** `MoveSample`은 묶음을 열 때의 초안에서 새 초안을 만들고, `EndEdit(true)`가 한 번 쓴다. 그래서 미리 보기도 놓은 뒤에만 바뀐다. 끄는 동안 에셋이 밖에서 바뀌면 새 값에서 이어 간다. 이미 옮긴 자리는 버려지고 다음 움직임에서 다시 옮겨진다. 그대로 놓으면 쓰지 않는다. 묶음이 열린 동안 다른 편집은 `Busy`다.
- **배치의 문제**는 끄는 동안 묶음을 열 때의 답을 쓴다. 옮기기는 새 문제를 만들지 않으므로 있던 문제가 풀린 것만 늦게 보인다.
- **표본의 문제**는 그 표본의 것과 그 표본이 쓰는 클립의 것이다. 여럿이면 앞의 것을 보인다.
- **놓을 수 있는 클립**(`ReadClip`): 열린 패키지의 클립이고, 스켈레톤이 같고, 기준 클립의 스켈레톤도 같고, 배율이 0이 아니다. 가산 종류는 초안이 본다. 까닭마다 글이 있다.
- **복사한 글**은 `rocksAnimationBlendSample` 판 번호로 시작하는 JSON이다. 클립의 id, 배율, 한 장과 그 시간, `includeInAnalyzeAll`이 들어 있다. 자리는 붙이는 곳이 정하므로 넣지 않는다. 다른 프로젝트에 붙이면 클립이 없다고 알린다. 붙일 때 클립이 닫혀 있으면 연다.
- 글이 우리 것인지 시작만 보고 아는 `StartsWithJsonKey`는 메시 편집기의 것을 `ToolElements/Editing/JsonMarker.h`로 옮겨 함께 쓴다.

## 10.7 미리 보기

- 미리 보기 캐릭터는 `PlayAnimation`으로 블렌드를 재생하고, 프레임마다 `SetAnimationBlendInput`에 미리 보기 점을 준다. 완화한 점은 `SmoothedAnimationBlendInput`에서 읽는다. 게임과 같은 코드다.
- 미리 보기 점은 범위 밖에도 둘 수 있다. 속도 맞추기(`rateAxis`)와 감싸는 축이 범위 밖에서 어떻게 되는지 볼 수 있어야 한다. 화면에서 점은 격자 바깥 여백의 끝까지 간다.
- 처음에는 범위의 가운데다. 창을 닫을 때까지 기억한다. 범위가 바뀌어도 값은 그대로다.
- **재생 막대**는 컴포지션 13.7.2절의 것에서 사슬만 뺀 것이다: 처음, 뒤로 한 프레임, 역재생, 재생, 앞으로 한 프레임, 끝, 반복, 빠르기. 눈금은 비율(0–1)이고, 옆에 지금 표본으로 섞인 길이를 초로 보인다. 섞인 길이는 입력에 따라 바뀌기 때문이다. 한 프레임은 1/30초를 섞인 길이로 나눈 비율이다.
- 섞인 길이는 `AnimationBlendLength()`(초, double)다. 6.1절의 블렌드의 길이이고, 재생 배율과 `rateAxis`의 배율은 넣지 않는다. 마커로 맞추면 이끄는 표본의 길이다. `matchMarkerPhases`가 켜져 있으면 위치가 가중 평균으로 가므로 길이도 가중 평균이다. 블렌드를 재생하지 않으면 0이고, 모두 한 장이어도 0이다. 그때는 재생 막대를 끄고 "All samples use a single frame"이라고 알린다.
- **멈춤**은 `Stop()`이고, 그동안에도 `AdvanceInEditor`를 실제 시간으로 부른다. 입력과 가중의 완화는 멈춘 동안에도 진행하므로(6.6절) 점을 옮기면 자세가 따라간다. UE와 같다. 역재생은 재생 배율의 부호로 한다.
- **편집한 뒤.** 미리 보기 에셋의 새 판은 로드가 끝난 새 판을 받는 길로 컴포넌트에 들어온다. 이 길은 위치, 입력, 배율, 멈춤을 지키고 완화만 다시 시작한다. `PlayAnimation`을 다시 부르면 모두 처음으로 돌아가므로 부르지 않는다.
- **Root Motion**은 Ignore, Loop, Loop and Reset(기본)이다. 이름과 바닥의 규칙은 컴포지션 13.7.3절과 같다. Ignore는 `Discard`, 나머지는 `Everything`으로 재생한다. `None`이면 root의 움직임이 자세에 남는다. root motion을 켠 클립이 없으면 고를 수 없고 Ignore와 같다.
- 한 바퀴를 돌았는지는 위치를 비교하지 않고 컴포넌트가 센 수로 안다. `AnimationBlendLoops()`는 시작한 뒤 돈 바퀴 수이고 거꾸로 돌면 줄어든다. `SetAnimation`과 단일 재생의 시작이 0으로 되돌린다. 새 판을 받거나 위치를 옮겨도 그대로다. 바퀴 수가 바뀐 프레임에는 캐릭터를 시작 자리에 놓는다. 그 프레임에서 처음을 지난 뒤의 짧은 움직임은 버린다. 몇 바퀴를 돌았든 같다. 마커의 순서가 클립마다 어긋나 있으면 이끄는 표본이 바뀔 때 위치가 뛰므로(6.2절) 그 프레임의 한 바퀴를 세지 않거나 한 번 더 셀 수 있다. 미리 보기의 캐릭터가 한 번 늦게, 또는 한 번 더 돌아올 뿐이라 따로 막지 않는다.
- 긁거나 한 프레임씩 갈 때는 캐릭터를 시작 자리에 둔다. 블렌드의 움직임은 지나온 입력에 따라 다르므로 자리만으로 다시 구할 수 없다.
- 이벤트는 이름만 잠깐 보인다.

**가산 블렌드의 바탕(AB8c).** 단일 재생은 가산 블렌드를 참조 pose에 더한다(6.6절). 조준 블렌드를 제대로 보려면 총을 든 자세에 더해야 한다. 컴포넌트에 편집기용 함수를 더한다(`ROCKS_WITH_EDITOR_DATA`).

```cpp
// 단일 재생이 가산 블렌드이면 참조 pose 대신 clip의 자세에 더해 보인다(UE PreviewBasePose). 비어
// 있는 참조를 주면 참조 pose로 돌아간다. 단일 재생의 에셋을 바꿔도 남고, 가산 블렌드가 아니면 쓰지
// 않는다. 저장하지 않는다. 로드하는 동안에는 전의 바탕을 그대로 쓴다.
//
// 오류: 잘못된 soft 참조 InvalidArgument, 할당 실패(지금 바탕 그대로). 참조를 받은 뒤에 로드를 요청하지
// 못하면 오류가 아니라 상태가 Failed다. 같은 클립을 다시 주면 다시 해 본다.
Result<void> SetPreviewBaseClip(const SoftObjectRef<AnimationClip>& clip) noexcept;

// 바탕의 상태다: None(주지 않음), Loading(클립이나 메시를 기다림), Ready, Failed(참조 pose를 씀).
PreviewBaseClipState PreviewBaseState() const noexcept;
```

- 바탕은 자기 시간을 갖고 반복한다. 진행 시간에 재생 배율을 곱한 만큼 가므로 멈추면 멈추고 역재생이면 뒤로 간다. 바탕 클립의 `rateScale`은 쓰지 않는다. `SetPosition`과 긁기는 바탕을 옮기지 않는다(UE와 같다). 반복하지 않는 블렌드가 끝에 닿으면 바탕도 함께 멈춘다. UE는 블렌드가 끝난 뒤에도 바탕이 계속 돈다. 여기서는 재생이 멈췄는데 자세만 움직이지 않게 한다.
- `SetAnimation`과 단일 재생의 시작은 바탕도 처음으로 되돌린다(UE `SetAnimationAsset`). 다른 클립으로 바꾸면 새 클립의 처음에서 시작하고, 같은 클립의 새 판이면 시간을 이어 간다.
- 로드하지 못했거나, 스켈레톤이 다르거나, 가산인 클립이면 `Warning`을 내고 참조 pose를 쓴다. 이때 상태는 `Failed`다. 창은 고르는 목록에서 미리 거르고, `Failed`면 화면에도 알린다.
- 등록하기 전에 주면 기억했다가 등록할 때 로드한다. 등록을 해제해도 남는다.
- 바탕의 이벤트와 root motion은 내지 않는다. root motion을 켠 클립이어도 root의 움직임은 자세에 남는다(UE와 같다). 커브는 바탕의 것 위에 블렌드의 것을 더한다(UE와 같다).
- 메시를 바꾸면 바탕의 본 연결도 다시 만든다. 같은 스켈레톤이 아니게 되면 위와 같다.
- `ROCKS_WITH_EDITOR_DATA`가 아니면 함수가 없고 상태도 만들지 않는다. 게임의 단일 재생은 전과 같다.

## 10.8 실행 취소와 단축키

- 끌기 하나, 메뉴 명령 하나, "Analyze" 한 번이 한 단계다. 축을 바꿔 붙은 표본의 이동도 그 단계에 든다.
- 실행 취소 뒤에는 고른 표본과 같은 번호, 같은 클립의 표본이 있으면 그대로 고르고 아니면 푼다.
- 미리 보기 점, 화면의 단추, 재생은 실행 취소에 들지 않는다.
- 단축키: `Space` 재생과 일시정지, `←`·`→` 한 프레임, `Delete`, `Ctrl+C`·`X`·`V`, `Esc`. 글자를 치는 칸에서는 듣지 않는다.

## 10.9 UE와 다른 점

| 항목 | UE 5.8 | Rocks | 까닭 |
|---|---|---|---|
| 새 에셋의 종류 | 넷(1D, 2D, Aim Offset 둘) | 둘(1D, 2D) | 조준용인지는 클립이 정한다(ABD3) |
| 미리 보기 점을 옮기기 | `Ctrl`만 | `Ctrl`과 직접 끌기 | 보이는 점은 끌 수 있어야 한다 |
| 여럿을 한자리에 놓기 | 분석이 없으면 첫째만 들어간다 | 가까운 빈 눈금에 차례로 | 끌어 온 클립이 말없이 사라지지 않는다 |
| 넓힐 수 있는 크기 | 한 칸씩 끝없이 넓힌다 | 상한을 넘으면 거절한다 | 분석한 값이 아주 크면 편집기가 멈춘다 |
| 감싸는 축의 범위 밖 값 | 축을 넓힌다 | 범위 안으로 감싼다 | 폭이 한 바퀴다. 넓히면 모든 입력의 뜻이 바뀐다 |
| 범위 밖에 남은 표본 | 저장할 때 무효로 알린다. 눈금에 붙일 때 끌려오기도 한다 | 가장자리에 무효로 그리고 문제로 보인다. 붙이지 않는다 | 화면에서 잡을 수 있어야 고친다 |
| 미리 보기 점의 범위 | 축 범위로 자른다 | 밖에도 둔다 | 속도 맞추기와 감싸는 축을 본다 |
| 표본의 가중 | `Alt`를 누르는 동안의 숫자와 막대 | 늘 원의 크기, `Alt`면 숫자도 | 움직이는 동안 바로 보인다 |
| "Analyze" | 하나씩 옮긴다 | 한꺼번에 옮긴다 | 누를 때마다 결과가 달라지지 않는다 |
| 프레임이 하나뿐인 클립의 분석 | 재지 않는다 | 위치와 방향은 잰다 | 한 장짜리 조준 자세가 흔하다 |
| 프레임이 둘인 클립의 빠르기 | 0 | 두 프레임의 차이로 잰다 | 0은 멈춰 있다는 뜻이 된다 |
| ±180도를 넘는 방향의 분석 | 넘는 프레임에서 360도를 뛴 것으로 센다 | 가까운 쪽으로 잇는다 | 제자리에서 도는 클립의 빠르기가 0에 가깝게 나온다(ABD20) |
| 없는 기준 본의 분석 | 캐릭터 원점을 쓴다 | 재지 않고 알린다 | 이름을 잘못 적은 것을 알 수 없다 |
| 복사와 "Duplicate" | 클립만 가져온다 | 배율과 한 장까지 모두 | 복사한 것이 같게 재생된다 |
| 하나뿐인 표본의 클립 바꾸기 | 가산 종류가 다르면 막는다 | 받는다 | 지우고 다시 넣는 것과 같다 |
| 두 번 누르기, Open Asset | 그래프 안의 블렌드에서만 연다 | 클립을 연다 | 다른 편집기와 같은 조작이다 |
| 분석의 `World` 공간 | `World` | `Component` | 캐릭터 원점 기준이다 |
| 분석 함수를 더하기 | 플러그인이 더할 수 있다 | 엔진의 것만 | 쓰는 곳이 생기면 더한다. 가져올 때 경고한다 |
| 표본의 그래프(그래프 안의 블렌드) | 있다 | 없다 | 그래프에 붙박이 블렌드가 생길 때 정한다 |

## 10.10 시험

**AB8a(EngineTests).**

- 초안: 넣기, 옮기기, 바꾸기, 지우기마다 클립 배열과 번호. 같은 위치, 자리를 맞바꾸는 옮기기, 범위 밖(양쪽, 두 축, 감싸는 축), 넓히기의 상한 둘, 표본 256개와 257번째, 축 하나일 때의 `y`.
- 축: 눈금 수, `min`, `max`를 `snapToGrid`를 켜고 끈 채 바꿈. 반올림의 경계, 상한을 넘는 폭, 여럿을 함께 바꿈. 무효한 축(0칸, `min` ≥ `max`, NaN)을 읽고 고치기.
- 눈금에 붙이기: 표본이 눈금보다 많을 때, 한 축만 붙일 때 겹치는 것, 간격이 축마다 다를 때, 범위 밖의 표본. 칸 단위로 (0.49, 0)과 (1.4, 0.4)인 배치. 한 번만 하면 둘째가 붙지 않고 남는다.
- `Finish`를 두 번 불러도 같다. 할당 실패마다 초안이 그대로다. 무작위 편집 1,000번 뒤 범위 밖에 남은 표본을 빼면 문제가 없다.
- 문제 모으기: 첫째가 지금 함수의 결과와 같다. 3.2절의 규칙마다 하나, 둘 이상이 함께 있는 것.
- 편집기 전용 필드의 저장과 읽기, 쿠킹한 패키지에 없음, UE에서 가져오기(넷의 왕복, 플러그인 함수의 경고).

**AB8b(EngineTests).** 손으로 만든 클립(일정한 속도, 일정한 회전, 원을 도는 본, 뿌리가 움직이는 클립)에서 함수 일곱과 공간 넷의 값. 구간의 처음과 끝, 두 프레임 클립, 배율(음수 포함), 소켓, 없는 본. 끝이 처음보다 앞인 구간, Yaw를 구하는 두 방법, ±180도 근처(평균, 차이, 여러 바퀴). 쿠킹하지 않은 클립, 리타깃 방식, 가상 본. 할당 실패. UE에서 같은 클립을 잰 값과의 golden 비교.

**AB8c(EngineTests).** 가산 블렌드의 자세가 바탕에 더한 것과 같다. 바탕이 없을 때 전과 bit까지 같다. 바탕의 반복, 역재생, 멈춤, 위치 옮기기, 커브, 메시 공간 가산, 메시와 LOD 바꾸기, 가산이 아닌 블렌드에 준 바탕, 잘못된 바탕, 재생 중에 바꾸기. 섞인 길이와 바퀴 수(모두 한 장, 한 프레임에 여러 바퀴, 거꾸로).

**AB8d–AB8f(EditorTests).**

- 편집 클래스: 읽은 값, 편집마다 실행 취소와 다시 실행, 같은 값이면 기록이 없음, 실패하면 에셋이 그대로, 끄는 동안 에셋이 그대로이고 놓으면 기록 하나, 취소, 끄는 동안 밖에서 바뀜, 다른 에셋(클립, 이름)이 바뀜, 읽기 전용, 놓을 수 없는 클립의 까닭마다 하나, 표본의 문제, 복사하고 붙이기(값, 닫힌 클립, 없는 클립, 틀린 글).

- 격자 화면: 자리와 값의 변환(두 맞춤 방식, 배율 125%), 고르기의 거리, 끌기와 `Shift`, 겹치는 자리, 취소, `Ctrl`과 직접 끄는 미리 보기 점, 읽기 전용, 축 하나.
- 메뉴와 단축키의 명령마다 실행 취소와 다시 실행 뒤 에셋이 처음과 같다.
- 끌어 놓기: 되는 것과 안 되는 까닭마다 하나. 분석이 있을 때와 없을 때 여럿, 잰 값이 겹칠 때, 한 축만 분석할 때.
- 가중 원: 표본을 지운 직후, 문제가 있는 동안, 끄는 동안. "Analyze"를 두 번 눌러도 같다.
- 미리 보기: 완화된 점, 멈추고 점을 옮긴 자세, 모두 한 장인 블렌드의 재생 막대, 한 프레임에 여러 바퀴를 도는 Loop and Reset, 편집한 뒤 위치와 점이 그대로, 가산 블렌드의 바탕, 마지막으로 문제가 없던 것.
- 창을 닫으면 미리 보기 에셋과 World가 남지 않는다.

**self-test.** 편집기를 실제로 띄워 2축 블렌드를 만들고, 클립 셋을 끌어 놓고, 하나를 옮기고, 미리 보기 점을 움직여 자세가 바뀌는 것을 보고, 저장하고 다시 연다.

**화면 확인.** 빈 것, 축 하나에 표본 셋, 축 둘에 표본 아홉, 격자 보간, 범위 밖의 표본, 좁은 창, 125%와 150% 배율. UE의 같은 화면과 나란히 놓고 비교한다.
