## 23. 애니메이션 블렌드(UE Blend Space)

UE의 Blend Space 네 클래스를 Rocks `AnimationBlend`로 옮긴다([AnimationBlend](../AnimationBlend/README.ko.md) AB7). UE 경로는 `Engine/Source/Runtime/Engine/` 아래다.

### 23.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| AB7a | Blend Space 추출(UE 플러그인, 23.3절) | AB6 |
| AB7b | 임포트 서비스 `ImportAnimationBlend`(23.5절) | AB1 |
| AB7c | 교환 임포터 `unreal_blend_space`(23.6절) | AB7b |
| AB7d | golden 묶음과 UE 재생 비교(23.7절) | AB7a, AB7c |

### 23.2 클래스

- 교환 클래스 넷을 더한다: `BlendSpace`, `BlendSpace1D`, `AimOffsetBlendSpace`, `AimOffsetBlendSpace1D`. 임포터는 하나다. Rocks에서는 축 수만 다르고, 가산인지는 표본의 클립이 정한다.
- 닫힘(9.3절)은 스켈레톤과 표본의 클립을 따라간다. 우클릭 메뉴에도 네 클래스를 더한다.
- Blend Space를 가리키는 의존은 AnimMontage처럼 순서와 누락 판정에 쓰지 않는다. 어떤 임포터도 Blend Space를 참조로 옮기지 않는다.
- 애니메이션 블루프린트 안에 들어 있는 Blend Space(그래프 노드가 가진 것)는 에셋이 아니라서 옮기지 않는다.

### 23.3 추출

`FRocksBlendSpaceExtractor`가 쓴다. 표본은 `data`에, 나머지는 `settings`의 UPROPERTY 덤프에 둔다. 덤프에서 `SampleData`와, UE가 표본에서 계산해 저장하는 `GridSamples`, `BlendSpaceData`, `DimensionIndices`, `SampleIndexWithMarkers`, `AnimLength`, `bContainsRotationOffsetMeshSpaceSamples`, 편집기의 `AnalysisProperties`(아래 `analysis`가 정본)는 뺀다.

```json
{
  "axisCount": 2,
  "samples": [
    { "clip": { "objectPath": "/Game/A.A" }, "position": [0, 150], "rateScale": 1,
      "singleFrameTime": null, "mirror": false, "valid": true, "includeInAnalyzeAll": true }
  ],
  "previewBaseClip": null,
  "analysis": [
    null,
    { "function": "Velocity", "bone": "foot_l", "space": "World", "spaceBone": "None",
      "startFraction": 0, "endFraction": 0.5, "axis": "MinusX" }
  ]
}
```

- **표본의 순서**는 UE 배열 순서다. UE는 에셋을 로드할 때 표본을 눈금에 붙이고, 위치가 같은 뒤 표본을 지운다(`ValidateSampleData`). 추출은 그 결과를 읽는다. 에셋을 고치는 함수는 부르지 않는다.
- **`position`:** 원소 수는 `axisCount`다. 쓰지 않는 축의 값이 0이 아니면 버리고 warning `BlendSampleAxisDropped`를 단다. UE 편집기로는 만들 수 없는 값이다.
- **`singleFrameTime`:** 한 장만 쓰는 표본(`bUseSingleFrameForBlending`)의 클립 시간(초)이고, 아니면 null이다. UE가 재생할 때와 같이 `GetTimeAtFrame(FrameIndexToSample)`로 구한다. 클립이 없거나 번호가 범위 밖이면 0이다.
- **`valid`:** UE의 `bIsValid`다. 저장하지 않는 값이라 덤프에 나오지 않는다. UE는 표본을 다시 계산할 때(`ResampleData`) 거짓인 표본을 뺀다. 마지막 계산 뒤에 거짓이 된 표본은 다시 계산할 때까지 재생에 남지만, 임포터는 다시 계산한 결과를 따른다. 클립이 없거나, 위치가 범위 밖이거나, 한 장의 번호가 클립 밖이면 거짓이다.

- **`previewBaseClip`:** 편집기가 가산 블렌드를 더해 보일 바탕 클립(`PreviewBasePose`)이다. UE는 표본을 고칠 때마다 이 값을 첫 `RefPoseSeq`로 다시 정한다(`UpdatePreviewBasePose`). 그 값과 같으면 null이고, 사용자가 따로 고른 것만 쓴다. Rocks는 비어 있을 때 표본의 기준 클립에서 구한다([블렌드 10.3.4절](../AnimationBlend/10-EditorDetail/10.03-EditDraft.ko.md) — 기준 pose로 쓰지 않는 `RefPoseSeq`는 세지 않는다). UE에서 일부러 비운 것은 구별하지 않는다.
- **`analysis`:** 축마다의 분석 설정(`UBlendSpace::AnalysisProperties`)이고 원소 수는 `axisCount`다. 설정이 없거나 함수가 `None`이면 null이다. `ULinearAnalysisProperties`는 `axis`를, `UEulerAnalysisProperties`는 `angle`, `boneForward`, `boneRight`, `characterForward`, `characterUp`, `yawFrom`을 더 쓴다. 자리는 고른 쪽만 `bone`이나 `socket`으로 쓴다(`spaceBone`과 `spaceSocket`도 같다). 열거 값은 UE 이름이다. 그 밖의 클래스(플러그인이 더한 설정)는 `function`만 쓴다.
- 이 셋(`includeInAnalyzeAll`, `previewBaseClip`, `analysis`)은 뒤에 더한 값이다(개정 85). 없는 묶음도 읽는다.

### 23.4 본별 프로필

UE Blend Space의 본별 속도는 `BlendMask` 방식의 프로필만 고를 수 있다(`BlendSpace.h`의 `UseAsBlendMask`). 그래서 스켈레톤 임포트가 `BlendMask` 프로필도 옮긴다(21.8절). 스켈레톤을 이 규칙보다 먼저 옮겼다면 다시 임포트해야 프로필이 생긴다. 없는 프로필을 가리키는 블렌드는 23.5절의 검증이 알린다.

### 23.5 임포트 서비스

`AnimationTools`의 `ImportAnimationBlend(context, output, spec, issue)`다. `ImportAnimationComposition`(21.5절)과 같은 틀이고 파일 형식을 모른다.

```cpp
struct BlendImportSample {
    AssetId clip{};
    Vec2 position;
    float rateScale = 1.0f;
    Optional<float> singleFrameTime;
    bool includeInAnalyzeAll = true;
};

struct AnimationBlendImportSpec {
    AssetId skeleton{};
    Span<const BlendImportAxis> axes{};                 // 1개나 2개. AnimationBlendAxis의 값과 이름(StringView)
    Span<const BlendImportSample> samples{};
    bool useGrid = false;
    AnimationBlendDiagonal diagonal = AnimationBlendDiagonal::Tangential;
    AnimationBlendRateAxis rateAxis = AnimationBlendRateAxis::None;
    float weightSpeed = 0.0f;
    bool weightEaseInOut = true;
    Span<const BlendImportBoneSpeed> boneWeightSpeeds{};
    StringView boneProfile{};
    float boneProfileSpeed = 0.0f;
    bool meshSpaceBoneBlend = false;
    bool loop = true;
    bool markerSync = true;
    bool matchMarkerPhases = false;
    AnimationBlendEventMode eventMode = AnimationBlendEventMode::HighestWeight;
    AssetId previewMesh{};                              // 편집기 전용 셋
    AssetId previewBaseClip{};
    Span<const BlendImportAnalysis> analysis{};         // 축마다 하나. AnimationBlendAnalysis의 값과 이름(StringView)
    bool replaceSettingsOnReimport = false;
};
```

- 같은 클립은 `clips`에 한 번만 넣고 표본이 번호로 가리킨다. 순서는 처음 나온 순서다. 표본의 순서는 바꾸지 않는다. 가중이 같을 때의 결과가 번호를 따르기 때문이다.
- **재임포트:** 스켈레톤, 클립, 표본, 축은 명세 값으로 바꾼다. 나머지 설정은 `replaceSettingsOnReimport`가 거짓이면 보존한다. 축의 완화 설정도 보존하는데, 축 수가 그대로일 때만 할 수 있다. 축 수가 바뀌면 명세 값을 쓴다. 보존한 `rateAxis`가 없어진 축이나 입력을 감싸게 된 축을 가리키면 `None`으로 바꾼다. 보존한 `useGrid`가 새 격자 칸 수와 맞지 않으면 값을 고치지 않고 검증이 경고한다. 편집기 전용 값도 재생 설정처럼 보존하고, 없어진 축의 분석 설정은 지운다. 표본의 `includeInAnalyzeAll`은 표본과 함께 바꾼다.
- **편집기 전용 값:** `previewMesh`와 `previewBaseClip`은 약한 참조라 열지 않고 적기만 한다. 편집기 데이터가 없는 빌드는 셋을 버린다. 분석 설정이 축보다 많으면 `InvalidSetting`이다.
- 쓴 뒤 `ValidateAnimationBlend`를 부른다. 위반은 실패가 아니라 경고 `AnimationBlendNotPlayable`(detail = 진단 번호)이고, 규칙의 이름은 로그와 `issue`에 남는다. 쿠킹과 로드는 거부한다. 표본이 하나도 없는 블렌드도 여기에 든다. UE에서 막 만든 에셋이 그렇다.
- 스켈레톤 id가 비었거나, 축이 없거나 셋 이상이거나, 클립 id가 빈 표본이 있으면 `InvalidSetting`으로 실패한다.

### 23.6 교환 임포터 `unreal_blend_space`

**표본.**

- `valid`가 거짓이거나 클립이 null인 표본은 빼고, 표본마다 경고 `UnsupportedSetting`(detail = 설정 표의 `SampleData` 행, key = 클립 경로)을 낸다. UE의 재생 결과와 같아진다. 표본 번호는 로그에 남는다. AnimMontage의 세그먼트와 달리, 하나를 빼도 나머지의 뜻이 바뀌지 않는다.
- 묶음과 프로젝트에 없는 클립을 가리키는 표본은 `MissingDependency`로 실패한다. UE에는 있는 자세가 말없이 빠지면 안 된다.
- `mirror`가 참이고 `MirrorDataTable`이 있으면 `MirrorDataTable` 행의 경고를 한 번 내고 반전 없이 옮긴다. 표가 없으면 UE도 반전하지 않으므로 알리지 않는다.
- `position`의 원소 수가 `axisCount`와 다르거나 `axisCount`가 1이나 2가 아니면 `CorruptBundle`이다. `axisCount`는 교환 클래스와도 맞아야 한다.

**설정 표.**

| UE | Rocks | 비고 |
|---|---|---|
| `Skeleton` | `skeleton` | 필수 |
| `BlendParameters` | `axes[i]`의 `name`, `min`, `max`, `gridDivisions`, `snapToGrid`, `wrapInput` | 앞에서부터 `axisCount`개만 본다. `DisplayName`이 `None`이면 비운다. `GridNum`이 1보다 작으면 1로 바꾸고 경고 |
| `InterpolationParam` | `axes[i]`의 `smoothing`, `smoothingTime`, `dampingRatio`, `maxSpeed` | 위와 같다. `ExponentialDecay` → `Exponential`, `SpringDamper` → `Spring`(EnumMap) |
| `AxisToScaleAnimation` | `rateAxis` | 2차원만. 1차원은 UE도 이 값을 보지 않는다 |
| `bScaleAnimation` | `rateAxis` = `First` | 1차원만 있다 |
| `TargetWeightInterpolationSpeedPerSec` | `weightSpeed` | |
| `bTargetWeightInterpolationEaseInOut` | `weightEaseInOut` | |
| `bAllowMeshSpaceBlending` | `meshSpaceBoneBlend` | |
| `PerBoneBlendMode` | 없음 | 아래 둘 가운데 무엇을 쓸지 고른다. 쓰지 않는 쪽은 버린다 |
| `ManualPerBoneOverrides` | `boneWeightSpeeds` | `ManualPerBoneOverride`일 때만. 이름이 `None`인 본과 앞에 나온 본은 빼고 경고 하나. 겹친 본에서 UE가 쓰는 항목은 정해져 있지 않다(순서를 지키지 않는 정렬 뒤의 첫 항목). 0보다 작은 속도는 UE가 0처럼 다루므로 0으로 옮긴다 |
| `PerBoneBlendProfile` | `boneProfile`, `boneProfileSpeed` | `BlendProfile`일 때만. 다른 스켈레톤의 프로필이면 비우고 경고(21.8절과 같다). 프로필이 없으면 속도도 0이다 |
| `bInterpolateUsingGrid` | `useGrid` | |
| `PreferredTriangulationDirection` | `diagonal` | |
| `NotifyTriggerMode` | `eventMode` | `AllAnimations` → `AllSamples`, `HighestWeightedAnimation` → `HighestWeight`(EnumMap) |
| `bLoop`, `bAllowMarkerBasedSync`, `bShouldMatchSyncPhases` | `loop`, `markerSync`, `matchMarkerPhases` | |
| `bUseLegacySamplePointAnimationLengthCalculations` | 없음 | 켜져 있으면 경고 |
| `MetaData`, `ParentAsset`, `AssetMappingTable` | 없음 | 비어 있지 않으면 경고 |
| `SampleData` | 없음 | 덤프에 없는 자리 표시. 표본의 경고가 이 행을 쓴다 |
| `MirrorDataTable` | 없음 | 반전하는 표본이 있을 때만 경고 |
| `PreviewSkeletalMesh` | `previewMesh` | 편집기 전용. `references`에 없으면 비우고 경고 `MissingUnrealDependency`(detail = 행 번호). 약한 의존이라 묶음 안의 순서를 정하지 않는다. 메시가 뒤에 임포트되면 다시 임포트해야 이어진다(머티리얼의 `PreviewMesh`와 같다) |
| `PreviewBasePose` | `previewBaseClip` | 편집기 전용. `data.previewBaseClip`에서 읽는다. 없을 때는 위와 같다. UE에서는 강한 의존이므로 보통은 순서를 정할 때 먼저 걸린다 |
| `AnalysisProperties` | `analysis` | 편집기 전용. 덤프에 없는 자리 표시이고 `data.analysis`에서 읽는다. 엔진에 없는 함수는 `None`으로 두고 경고(key = 함수 이름). 재는 축이 하나도 없으면 비운다 |
| `PreviewPoseAsset`, `AssetUserData`, `ThumbnailInfo` | 버림 | 편집기 값 |

- **재생 속도를 맞추는 축이 감싸는 축일 때:** Rocks의 검증이 거부하는 조합이다. `rateAxis`를 `None`으로 바꾸고 그 행의 경고를 낸다. 에셋 전체를 못 쓰게 하는 것보다 낫다.
- 범위나 완화 값이 유한하지 않거나 음수인 것처럼 UE 편집기가 막는 값은(본별 속도의 음수는 편집기가 막지 않으므로 위 표를 따른다) 고치지 않고 23.5절의 검증이 알린다.
- 교환 임포터는 `replaceSettingsOnReimport`를 참으로 준다.

### 23.7 시험

- **서비스:** 명세 값 하나하나, 클립의 중복, 재임포트의 보존과 교체, 축 수가 바뀌는 재임포트, 규칙을 어긴 명세의 경고, 실패하는 명세, 할당 실패.
- **변환:** 표의 모든 행과 경고, 네 클래스, 뺀 표본, 한 장 표본, 본별 속도의 두 방식, 다른 스켈레톤의 프로필, 형식 거부.
- **명령:** 새 임포트와 재임포트, 묶음에 없는 클립.
- **UE 자기 시험:** 1차원과 2차원, 조준 블렌드를 만들어 두 번 내보낸 bytes를 비교한다. 유효하지 않은 표본, 한 장 표본의 시간, 배열로 덤프된 축 설정, 의존 목록을 본다.
- **golden:** 따로 만든 묶음 `GoldenBlend.rxbundle`에 스켈레톤, 길이가 다른 클립 셋, 1차원과 2차원 블렌드, 격자로 보간하는 2차원 블렌드를 넣는다(12.3절). `Golden.rxbundle`은 다시 만들지 않는다. UE에서 세 블렌드를 고정 60 Hz로 진행하며 입력을 바꾸고 재생 위치와 표본 가중을 로그로 남긴다. 시험은 묶음을 임포트하고 쿠킹해 로드한 뒤 같은 입력으로 `AnimationBlendPlayer`를 진행해 비교한다. AnimationBlend 7장에서 다르게 하기로 한 경우는 넣지 않는다.
