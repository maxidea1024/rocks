# 3. 에셋

`AnimationBlend`는 `AnimationAsset`을 상속하고 스켈레톤 하나를 가리킨다.

## 3.1 구조

```cpp
struct AnimationBlendAxis {
    Name name;                      // 편집기에 보이는 이름("Speed"). 비어 있어도 된다
    float min = 0.0f;
    float max = 100.0f;
    uint32 gridDivisions = 4;       // 편집기 눈금. useGrid면 재생도 쓴다
    bool snapToGrid = false;        // 편집기 전용
    bool wrapInput = false;         // 범위를 넘으면 반대쪽에서 이어진다(각도)
    AnimationBlendSmoothing smoothing = AnimationBlendSmoothing::Spring;
    float smoothingTime = 0.0f;     // 초. 0이면 완화하지 않는다
    float dampingRatio = 1.0f;      // Spring만
    float maxSpeed = 0.0f;          // 초당 축 값. 0이면 제한하지 않는다. Exponential과 Spring만
};

struct AnimationBlendSample {
    uint32 clip = 0;                // AnimationBlend::clips의 번호
    Vec2 position;                  // 축 값. 축이 하나면 y는 0
    float rateScale = 1.0f;
    bool useSingleFrame = false;    // 참이면 singleFrameTime의 한 장만 쓴다(조준 pose)
    float singleFrameTime = 0.0f;   // 초
};

struct AnimationBlendBoneSpeed {
    Name bone;
    float speed = 6.0f;             // 1초에 바뀌는 가중. 0이면 바로 바꾼다
};
```

| 필드 | 기본값 | 뜻 | UE |
|---|---|---|---|
| `clips` | 비어 있음 | 표본이 쓰는 클립 목록. 같은 클립은 한 번만 넣는다 | 표본의 `Animation` |
| `axes` | 비어 있음 | 축 1개나 2개. 새 에셋은 `InitializeAnimationBlend`가 채운다 | `BlendParameters`, `InterpolationParam` |
| `samples` | 비어 있음 | 표본 | `SampleData` |
| `useGrid` | 거짓 | 삼각형 대신 격자로 보간한다(4.4절) | `bInterpolateUsingGrid` |
| `diagonal` | `Tangential` | 직사각형을 나누는 대각선의 방향(4.2절) | `PreferredTriangulationDirection` |
| `weightSpeed` | 0 | 표본 가중이 1초에 바뀌는 양. 0이면 바로 바꾼다 | `TargetWeightInterpolationSpeedPerSec` |
| `weightEaseInOut` | 참 | 가중을 부드럽게 시작하고 끝낸다 | `bTargetWeightInterpolationEaseInOut` |
| `boneWeightSpeeds` | 비어 있음 | 본과 그 자손의 가중 속도(`AnimationBlendBoneSpeed`). `weightSpeed`를 대신한다 | `ManualPerBoneOverrides` |
| `boneProfile`, `boneProfileSpeed` | 비어 있음, 0 | 스켈레톤의 본별 블렌드 프로필로 속도를 정한다 | `PerBoneBlendProfile` |
| `meshSpaceBoneBlend` | 거짓 | 본별 완화가 있을 때 메시 공간에서 섞는다 | `bAllowMeshSpaceBlending` |
| `rateAxis` | `None` | 입력이 범위를 넘거나 완화로 늦을 때 재생 속도를 맞출 축(5.3절). `None`, `First`, `Second` | `AxisToScaleAnimation`, 1D는 `bScaleAnimation` |
| `loop` | 참 | 그래프 노드가 쓸 기본값. 단일 재생은 `PlayAnimation`의 인자와 `initialLooping`을 쓴다 | `bLoop` |
| `markerSync` | 참 | 표본을 동기 마커로 맞춘다 | `bAllowMarkerBasedSync` |
| `matchMarkerPhases` | 거짓 | 마커를 지난 횟수까지 맞춘다 | `bShouldMatchSyncPhases` |
| `eventMode` | `HighestWeight` | 이벤트를 낼 표본: `AllSamples`, `HighestWeight`, `None` | `NotifyTriggerMode` |

- 참조를 가진 구조체의 배열 안에는 참조를 둘 수 없으므로 클립은 `clips`에 모으고 표본은 번호를 갖는다. [컴포지션](../AnimationComposition/04-Asset.ko.md)과 같다.
- 한 장의 자리는 프레임 번호가 아니라 시간으로 적는다. 쿠킹이 플랫폼마다 다른 frame rate로 다시 샘플링하므로 번호는 다른 자세를 가리킬 수 있다.
- 삼각 분할 결과는 저장하지 않고 재생 자료를 만들 때 계산한다(3.3절). 저장한 결과와 표본이 어긋날 수 없다.
- 편집기만 쓰는 필드(`previewMesh`, `previewBaseClip`, `analysis`, 표본의 `includeInAnalyzeAll`)는 [10.3.4절](10-EditorDetail/10.03-EditDraft.ko.md)에 있다. 쿠킹한 패키지에 없다.
- UE는 1D, 2D, 조준용을 클래스 넷으로 나눈다. Rocks는 에셋 하나다. 축 수는 `axes`가, 조준용인지는 클립의 가산 종류가 정한다.

## 3.2 검증

`ValidateAnimationBlend`를 임포트, 쿠킹, 로드, 편집기가 함께 쓴다. 저장은 막지 않는다. 쿠킹과 로드는 오류 `InvalidAnimationBlend`, 임포트는 경고 `AnimationBlendNotPlayable`이다. 컴포지션과 같은 방식이다.

- 축은 1개나 2개다. `min`과 `max`는 유한하고 `min` < `max`이며, 폭도 float로 유한하다. `gridDivisions`는 1 이상이다. 완화 값은 유한하고 0 이상이다.
- `useGrid`면 `gridDivisions`는 축마다 64 이하다. 격자점을 모두 미리 계산하기 때문이다.
- `rateAxis`는 있는 축을 가리키고, 그 축은 `wrapInput`이 아니다. 감싸는 축의 값은 속도가 아니다.
- 표본이 하나 이상 있다. 위치는 유한하고 축의 범위 안이다. 축이 하나면 `y`가 0이다.
- 두 표본의 위치가 같지 않다. 모든 축에서 값의 차이가 0.0001 이하이거나(UE `IsSameSamplePoint`), 범위로 나눈 차이가 0.00001 이하면 같은 위치로 본다.
- `clips`에는 빈 참조와 같은 클립이 없고, 모든 클립을 표본 하나 이상이 쓴다. 표본의 `clip`은 범위 안이다.
- 클립의 스켈레톤이 블렌드와 같다. 표본의 가산 종류(`AdditiveType`)는 모두 같다.
- 가산 표본의 기준 클립은 컴포지션과 같은 규칙으로 본다(`CheckBaseClip`).
- 표본과 클립의 `rateScale`은 유한하고 0이 아니다.
- `useSingleFrame`이면 `singleFrameTime`이 0에서 클립 길이까지다. 저장한 시간은 `float`이므로 0.0001초까지 넘는 것은 받고, 재생 자료를 만들 때 끝으로 자른다. 쿠킹은 클립의 길이를 바꾸지 않는다.
- `weightSpeed`와 `boneProfileSpeed`는 유한하고 0 이상이다. `boneProfile`이 비었는데 `boneProfileSpeed`가 0이 아니면 거부한다.
- 본별 속도의 본은 비어 있지 않고 겹치지 않는다. 속도는 유한하고 0 이상이다. `boneWeightSpeeds`와 `boneProfile`을 함께 쓰지 않는다. 프로필은 스켈레톤에 있어야 한다.
- 표본 수는 256개를 넘지 않는다. 삼각 분할 비용의 상한이다.

## 3.3 재생 자료

`ReadAnimationBlendData`가 로드 통지 안에서 `AnimationBlendData`를 만든다. 클립 데이터(공유 포인터), 축, 표본, 삼각형이나 선분이나 격자, 본별 속도 항목, 마커를 맞출 수 있는지를 갖는다. `boneProfile`은 여기서 본마다의 속도로 푼다(5.2절). 만든 뒤에는 바꾸지 않으므로 여러 컴포넌트와 스레드가 함께 읽는다.

본 연결(`ClipBinding`)은 메시마다 다르므로 여기에 넣지 않는다. 컴포넌트가 메시와 표본의 클립마다 하나씩 만든다. 같은 클립을 쓰는 표본은 하나를 함께 쓴다.

스켈레톤과 클립은 Build 의존이다. 기준 클립은 그것을 가리키는 클립의 의존이고, build key가 그 의존을 따라 이어진다. 쿠킹은 클립의 재생 bulk를 따로 담지 않고 참조만 둔다.
