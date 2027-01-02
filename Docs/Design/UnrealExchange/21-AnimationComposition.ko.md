## 21. 애니메이션 컴포지션(UE AnimMontage)

UE `UAnimMontage`를 Rocks `AnimationComposition`으로 옮긴다([AnimationComposition](../AnimationComposition/README.ko.md) ACM9). 스켈레톤의 슬롯 그룹과 블렌드 곡선에 쓰는 `UCurveFloat`도 함께 옮긴다. UE 경로는 `Engine/Source/Runtime/Engine/` 아래다.

### 21.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| ACM9a | 스켈레톤 슬롯 그룹 임포트(21.2절). UE 플러그인은 이미 `settings.SlotGroups`로 내보낸다 | ACM1 |
| ACM9b | `CurveFloat` 추출과 임포트(21.3절) | 없음 |
| ACM9c | AnimMontage 추출(UE 플러그인, 21.4절) | 없음 |
| ACM9d | 컴포지션 임포트 서비스와 교환 임포터(21.5절, 21.6절), golden 묶음 | ACM9a–c |
| ACM11a3 | 본별 블렌드 프로필과 관성 블렌드 임포트(21.8절) | ACM9d, ACM11a2 |
| ACM11d4 | 파생 AnimMontage(Child Montage) 임포트(21.9절) | ACM9d, ACM11d1 |

### 21.2 스켈레톤 슬롯 그룹

- 설정 표의 `SlotGroups`를 "Rocks 필드 없음"에서 "명세로 옮김"으로 바꾼다. 원소는 `GroupName`과 `SlotNames`다(`Classes/Animation/Skeleton.h:219`).
- `SkeletonImportSpec`에 `slotGroups`(그룹 이름과 슬롯 이름 목록)를 더한다. 새로 만들 때는 명세 값을 쓴다.
- 재임포트에서 `replaceOnReimport`면 명세의 그룹과 슬롯을 더하고, Rocks에서 더한 그룹과 슬롯은 남긴다. 슬롯 하나가 양쪽에서 다른 그룹에 있으면 명세를 따른다. 지우지 않는 이유는 다른 컴포지션이 그 슬롯을 쓰고 있을 수 있기 때문이다. `replaceOnReimport`가 아니면 그대로 둔다.
- 명세 안에서 그룹 이름이나 슬롯이 겹치면 `InvalidSetting`(detail = 그룹 번호)이다. 재임포트의 병합이 겹침을 말없이 지우지 않게, 병합하기 전에 본다.
- 이름이 `None`인 그룹이나 슬롯은 빼고 `SlotGroups` 행의 경고 하나를 낸다. UE는 슬롯 이름이 비었는지 보지 않고 등록하므로(`AnimMontage.cpp:573`) 슬롯 이름을 정하지 않은 AnimMontage 하나가 스켈레톤에 `None`을 남긴다. 그것 때문에 스켈레톤 전체가 실패하면 안 된다.
- `DefaultGroup`의 `DefaultSlot`은 스켈레톤에 없어도 있는 것으로 보므로(AnimationComposition 4.3절) 명세에 있을 때만 적는다.
- UE는 AnimMontage를 로드할 때 스켈레톤에 없는 슬롯을 메모리에서 등록한다(`Private/Animation/AnimMontage.cpp:573`). 저장되지 않은 이 슬롯까지 담으려면 스켈레톤을 추출하기 전에 묶음의 AnimMontage를 모두 로드해야 한다. 내보내기는 에셋 본문을 쓰기 전에 고른 AnimMontage를 먼저 로드한다. 그래야 추출 순서와 관계없이 bytes가 같다.

### 21.3 `CurveFloat`

- 교환 클래스 `CurveFloat`를 더한다. `data`는 `{ "curve": 커브 객체 }`이고 커브 객체는 7.1절 2번의 형식이다. `UCurveFloat::FloatCurve`를 쓴다.
- 임포트 결과는 `FloatCurveAsset`이고 임포터는 `unreal_curve_float`다. 설정은 `bIsEventCurve` → `eventCurve`뿐이다. 덤프에 없는 설정은 재임포트에서도 기본값으로 되돌린다.
- 커브 객체의 형식 위반은 클립과 AnimMontage의 커브와 같이 `CorruptBundle`이다. 덤프가 아니라 추출기가 만든 `data`이기 때문이다. `defaultValue`가 유한하지 않은 것도 형식 위반이다(클립 커브에도 적용된다).
- 묶음과 프로젝트에 없는 커브를 Hard로 가리키는 에셋은 실패하지 않고 `MissingUnrealDependency` 경고를 낸다(9.3절).
- 곡선 하나를 읽는 코드는 애니메이션 클립 임포터와 함께 쓴다.

AnimMontage만을 위한 것이 아니다. UE 콘텐츠의 곡선 에셋을 옮기는 첫 단계다.

### 21.4 AnimMontage 추출

`FRocksAnimMontageExtractor`가 쓴다. 파생한 값은 `data`에 두고, `settings`는 UPROPERTY 덤프다. 덤프에서 `SlotAnimTracks`, `CompositeSections`, `Notifies`, `AnimNotifyTracks`, `RawCurveData`, 데이터 모델은 뺀다. `data`에 있는 값을 두 곳에 두지 않기 위해서다.

```json
{
  "slotTracks": [{ "slot": "DefaultSlot", "segments": [
    { "clip": { "objectPath": "/Game/A.A" }, "class": "AnimSequence",
      "clipStartTime": 0, "clipEndTime": 0.75, "playRate": 1, "loopCount": 2 }] }],
  "sections": [{ "name": "Default", "startTime": 0, "nextSection": null, "metadataCount": 0,
    "linkMethod": "Absolute", "linkSlot": "DefaultSlot" }],
  "events": [], "eventTracks": [], "curves": []
}
```

- **트랙과 세그먼트:** `FAnimSegment`의 값이다(`Classes/Animation/AnimCompositeBase.h`). 세그먼트는 UE 배열 순서다. UE가 저장한 시작 위치와 AnimMontage 길이는 적지 않는다. UE는 AnimMontage를 로드할 때 세그먼트를 빈틈없이 다시 붙이고 범위를 클립 길이로 자르므로(`FAnimTrack::ValidateSegmentTimes`) 둘 다 앞 세그먼트들의 길이에서 나온다.
- **세그먼트의 클립:** UE는 `UAnimSequence`와 `UAnimComposite`를 받는다. `class`에 교환 클래스 이름을 적는다. composite는 범위 밖이라 임포터가 거부한다(21.6절).
- **배율 0:** UE는 클립 `RateScale`과 `AnimPlayRate`의 곱이 0에 가까우면 배율 1로 재생한다(`GetValidPlayRate`). 추출은 `AnimPlayRate`만 0에 가까우면 `1 ÷ RateScale`을 적고 warning `SegmentPlayRateReplaced`를 단다. 화면에 보이는 속도가 같아진다. 클립 `RateScale`이 0에 가까우면 같은 속도를 낼 배율이 없으므로 `AnimPlayRate`를 그대로 적고 warning `SegmentClipRateZero`로 클립을 고치라고 알린다. Rocks는 배율이 0인 클립을 쓰는 컴포지션을 검증에서 거부한다.
- **섹션:** 시작 시간은 `GetTime()`이 준 타임라인 기준 초다. 시작 시간 순으로 적는다. 연결 방법은 아래와 같이 함께 적는다.
- **이벤트:** 클립의 이벤트(7절)와 같은 키에 `immediate`를 더한다. 값은 `FAnimNotifyEvent::IsBranchingPoint()`다. 연결 방법도 적는다. `MontageTickType`이 `BranchingPoint`인 것뿐 아니라 늘 branching point인 notify 클래스도 참이다. 시간은 `GetTriggerTime()`이다.
- **연결 방법(ACM10a):** 섹션과 이벤트에 `linkMethod`(`Absolute`, `Relative`, `Proportional`)와 `linkSlot`(`SlotIndex`의 트랙이 쓰는 슬롯 이름, 번호가 범위 밖이면 null)을 적는다. 시간은 방법과 상관없이 타임라인 기준 초이므로 뜻이 바뀌지 않는다. 편집기 전용 값이라 재생에는 쓰이지 않는다(AnimationComposition 13.4.3절). 키가 없는 묶음은 `Absolute`와 첫 트랙이다. 구간 이벤트의 끝은 UE가 방법을 시작과 같게 맞추고 슬롯만 따로 둔다. 끝의 슬롯이 시작과 다르면 warning `EventEndLinkSlot`으로 알리고 시작의 것을 적는다. UE는 저장한 `SlotIndex`를 로드할 때 0으로 되돌린다(`UAnimMontage::PostLoad`가 `Link`를 슬롯 없이 부른다). 그래서 디스크에서 연 에셋의 `linkSlot`은 늘 첫 슬롯이다. 다른 슬롯과 이 경고는 UE 편집기에서 고친 뒤 다시 열지 않은 에셋에서만 나온다.
- **커브:** 클립의 float 커브(7절)와 같다. AnimMontage의 transform 커브는 UE에서도 쓰지 않으므로 개수가 0이 아니면 info `MontageTransformCurves`로만 알린다.

이벤트와 커브를 쓰는 코드는 `FRocksAnimSequenceExtractor`에서 빼내 함께 쓴다. 클립 묶음의 bytes는 바뀌지 않아야 한다.

교환 클래스 `AnimMontage`를 2절 목록에, `UAnimMontage`를 우클릭 메뉴에 더한다. 닫힘(9.3절)은 클립, 스켈레톤, 블렌드 곡선을 따라간다.

### 21.5 임포트 서비스

`AnimationTools`의 `ImportAnimationComposition(context, output, spec, issue)`이다. `ImportAnimationClip`과 같은 틀이고, 파일 형식을 모른다. 이벤트·커브·이름을 만드는 코드는 두 서비스가 함께 쓴다.

```cpp
struct AnimationCompositionImportSpec {
    AssetId skeleton{};
    Span<const CompositionImportTrack> tracks{};       // 슬롯 이름, 세그먼트(클립 AssetId와 시간·배율·반복)
    Span<const CompositionImportSection> sections{};
    Span<const ClipImportEvent> events{};              // immediate를 더한다
    Span<const StringView> eventTracks{};
    Span<const ClipImportCurve> curves{};
    CompositionImportBlend blendIn, blendOut;          // 시간, 곡선, 곡선 에셋 AssetId, 방식, 프로필 이름
    float blendOutTriggerTime = -1.0f;
    bool autoBlendOut = true;
    float rateScale = 1.0f;
    StringView timeStretchCurve{};                     // 비어 있으면 쓰지 않는다
    bool replaceSettingsOnReimport = false;
};
```

- 같은 클립은 `clips`에 한 번만 넣고 세그먼트는 번호로 가리킨다. 순서는 처음 나온 순서다.
- 이벤트는 (시간, 트랙), 섹션은 시작 시간 순으로 정렬한다.
- **재임포트:** 트랙, 세그먼트, 섹션, 커브는 명세 값으로 바꾼다. 이벤트와 블렌드 설정, 배율, 시간 늘이기 커브의 이름, 동기 그룹과 슬롯은 `replaceSettingsOnReimport`가 거짓이면 보존한다. 클립 임포트와 같은 규칙이다.
- 쓴 뒤 `ValidateAnimationComposition`을 부른다. 위반은 실패가 아니라 경고 `AnimationCompositionNotPlayable`(detail = 진단 번호)이고, 어긴 규칙의 이름은 로그와 `issue`에 남는다. 만들다 만 에셋도 저장할 수 있어야 하고(ACD8), UE에도 클립이 짧아져 어긋난 AnimMontage가 있다. 쿠킹과 로드는 그대로 거부한다. 트랙이나 섹션이 하나도 없는 명세처럼 에셋을 만들 수 없는 것만 `InvalidSetting`으로 실패한다. 스켈레톤이나 클립 id가 빈 명세도 여기에 든다.
- 슬롯이 스켈레톤에 없으면 그 검증이 알린다. 임포트가 스켈레톤을 고치지 않는다. 스켈레톤을 함께 옮기면 21.2절 때문에 생기지 않는다.

`eventTracks`는 `AnimationComposition`의 편집기 전용 필드다(ACM9d에서 더함). 비어 있지 않으면 이벤트의 트랙 번호는 그 범위 안이어야 한다(클립과 같은 규칙). 편집기(ACM10)가 트랙 이름을 보인다.

### 21.6 교환 임포터 `unreal_anim_montage`

- **세그먼트:** `class`가 `AnimSequence`가 아니면 `UnsupportedAsset` / `Unsupported`다. 명령은 그 AnimMontage를 건너뛴 것으로 센다(10.5절 8번). 일부 세그먼트를 빼면 뒤의 시간이 모두 밀리므로 빼고 진행하지 않는다. 클립이 빈 세그먼트도 같은 이유로 `InvalidSource`다. 진단의 detail은 모든 트랙을 이어 센 세그먼트 번호다. 음수 `loopCount`는 `CorruptBundle`이다(0은 형식에 맞는 값이라 21.5절의 검증이 알린다).
- **AnimMontage를 가리키는 의존:** 순서와 누락 판정에 쓰지 않는다(9.3절). `ParentAsset`이 가리키는 부모만 쓴다(21.9절).
- **섹션:** `nextSection`이 null이면 비운다. 없는 섹션을 가리키면 UE는 거기서 끝나므로(이름은 대소문자를 가리지 않는다) 비우고 경고를 낸다. `metadataCount`가 0이 아니어도 경고를 낸다. 둘 다 `UnsupportedSetting`이고 detail은 설정 표의 `CompositeSections` 행 번호다. 그 행은 덤프에 없는 자리 표시다.
- **설정 표:**

| UE | Rocks | 비고 |
|---|---|---|
| `BlendIn`, `BlendOut` | `blendIn`, `blendOut` | `BlendTime`, `BlendOption`(EnumMap 15가지), `CustomCurve`(참조) |
| `BlendOutTriggerTime` | `blendOutTriggerTime` | |
| `bEnableAutoBlendOut` | `autoBlendOut` | |
| `RateScale` | `rateScale` | |
| `Skeleton` | `skeleton` | 필수 |
| `BlendModeIn`, `BlendModeOut` | `blendIn.mode`, `blendOut.mode` | `Inertialization` → `Inertial`(EnumMap) |
| `BlendProfileIn`, `BlendProfileOut` | `blendIn.boneProfile`, `blendOut.boneProfile` | 코드가 본다(21.8절) |
| `SyncGroup` | `syncGroup` | `None`이면 `syncSlot`도 비운다 |
| `SyncSlotIndex` | `syncSlot` | 번호의 트랙이 쓰는 슬롯 이름. `SyncGroup`이 있는데 범위 밖이면 경고하고 비운다(첫 트랙). UE는 그런 AnimMontage를 그룹에 넣지 않는다. 다시 가져올 때 보존한 값의 슬롯이 새 트랙에 없으면 이벤트나 `timeStretchCurve`가 맞지 않을 때와 같이 값을 두고 알린다(`AnimationCompositionNotPlayable`) |
| `TimeStretchCurveName` | `timeStretchCurve` | 그 이름의 커브가 `data.curves`에 있을 때만 옮긴다(이름은 대소문자를 가리지 않고, 커브의 이름을 쓴다). 커브가 없으면 UE도 쓰지 않으므로 비운다 |
| `TimeStretchCurve` | 없음 | 구운 표식은 버린다. 커브를 옮기는데 `SamplingRate`가 60이 아니거나 `CurveValueMinPrecision`이 0.01이 아니면 경고한다(Rocks는 기본값으로만 굽는다) |
| `ParentAsset`, `AssetMappingTable` | `parent`, `substitutions` | 코드가 본다(21.9절) |
| `MetaData` | 없음 | 비어 있지 않으면 경고 |
| `bEnableRootMotionTranslation`, `bEnableRootMotionRotation`, `RootMotionRootLock` | 없음 | UE 4.5에서 없어진 설정. 앞의 둘 가운데 하나라도 켜졌으면 경고. UE가 로드할 때 클립에 옮겨 적는다 |
| `bLoop`, `MarkerData`, `BranchingPointMarkers`, `BranchingPointStateNotifyIndices`, `CommonTargetFrameRate`, `SequenceLength`, `PreviewBasePose`, `PreviewPoseAsset`, `PreviewSkeletalMesh`, `AssetUserData`, `ThumbnailInfo` | 버림 | 파생 값이거나 편집기 값, AnimMontage가 쓰지 않는 값 |

- `BlendOption`이 `Custom`인데 `CustomCurve`가 null이면 UE는 말없이 Linear로 재생한다. Rocks는 그런 에셋을 거부하므로 `Linear`로 옮기고 경고를 낸다. 보이는 결과는 같다. 곡선을 가리키지만 묶음에서 옮겨지지 않았으면 `Custom`으로 두고 21.5절의 검증이 알린다.
- 버린 이벤트 속성은 클립과 같이 `EventPropertiesDropped`로 센다.

### 21.7 시험

- **ACM9a:** 슬롯 그룹 새 임포트, 재임포트 병합(더하기, 남기기, 그룹이 바뀐 슬롯), 잘못된 형식 거부.
- **ACM9b:** 키 모드와 외삽 전부의 왕복, 재임포트, 형식 거부.
- **ACM9c:** 자기 시험이 AnimMontage를 만들어 트랙 둘, 반복, 역재생, 즉시 이벤트, 섹션 연결을 담고 두 번 내보낸 bytes를 비교한다. 클립 golden 묶음의 bytes가 그대로인지도 본다.
- **순서:** 클립과 AnimMontage가 서로 가리키는 묶음, AnimMontage끼리 서로 가리키는 묶음이 모두 임포트된다. 없는 AnimMontage와 없는 커브를 가리키는 에셋도 임포트된다.
- **명령:** AnimMontage 묶음의 새 임포트와 재임포트, 묶음에 없는 블렌드 곡선, `UAnimComposite`를 쓰는 AnimMontage의 건너뜀.
- **ACM9d:** 서비스는 명세 값 하나하나와 재임포트의 보존·교체, 변환은 표의 모든 행과 경고, 블렌드 곡선 열다섯 가지, 거부. golden AnimMontage를 옮겨 쿠킹한 뒤 재생 자료를 만들고, UE에서 잰 시간별 위치(`GetAnimationData`)와 세그먼트·클립 시간을 비교한다.

### 21.8 본별 블렌드 프로필과 관성 블렌드

UE `USkeleton::BlendProfiles`를 `Skeleton::blendProfiles`로 옮기고, AnimMontage의 `BlendModeIn`·`BlendModeOut`·`BlendProfileIn`·`BlendProfileOut`을 블렌드의 `mode`와 `boneProfile`로 옮긴다(AnimationComposition 7.3절, 7.4절). UE 플러그인은 바꾸지 않는다. `BlendProfiles`는 하위 객체 덤프로, AnimMontage의 프로필은 `"/Game/A/Sk.Sk:이름"` 참조로 이미 나온다.

**스켈레톤.**

- 프로필의 이름은 하위 객체 이름이다. `Mode`는 `TimeFactor`, `WeightFactor`, `BlendMask`이고, 없으면 UE 기본값 `WeightFactor`다. `ProfileEntries`의 `BoneReference.BoneName`과 `BlendScale`이 본과 `scale`이 된다. `OwningSkeleton`은 버린다.
- `BlendMask`도 옮긴다(개정 76 — 전에는 빼고 경고했다). UE Blend Space의 본별 속도가 이 방식만 고르기 때문이다(23.4절). 모르는 `Mode`는 `CorruptBundle`이다.
- 쓸 수 없는 항목은 UE가 보이는 결과에 맞추고 프로필마다 경고 하나를 낸다. 항목 하나 때문에 스켈레톤 전체가 실패하면 안 된다.
  - 음수 `BlendScale`은 음의 무한대까지 0으로 바꾼다. UE도 0으로 자르거나, 0일 때와 같은 최소 가중을 쓴다.
  - 이름이 `None`인 본과, NaN이나 양의 무한대인 `BlendScale`은 뺀다.
  - 같은 본이 다시 나오면 마지막 것을 쓴다. UE의 보통 블렌드(`FillBoneScalesArray`)가 그렇다. UE의 관성 블렌드는 항목마다 거듭 곱하거나 나누므로 같지 않다. UE 편집기는 본마다 항목 하나만 만든다.
- 경고는 모두 `UnsupportedSetting`이고 detail은 `BlendProfiles` 행, key는 프로필 이름이다. 진단에는 이름이 나오지 않으므로 스켈레톤의 경로, 프로필 이름, 이유를 로그에도 남긴다.
- 새 임포트는 명세 값을 쓴다. 재임포트에서 `replaceOnReimport`면 이름이 같은 프로필은 명세 값으로 통째로 바꾸고, 없는 것은 더하고, Rocks에만 있는 것은 남긴다. 슬롯 그룹처럼 다른 컴포지션이 쓰고 있을 수 있기 때문이다. `replaceOnReimport`가 아니면 그대로 둔다.
- 명세 안에서 프로필 이름이 겹치면 `InvalidSetting`(detail = 프로필 번호)이다. 병합이 겹침을 말없이 지우지 않게 한다. 본이 겹치거나 `scale`이 잘못된 명세는 `ValidateSkeleton`이 거부한다.

**AnimMontage.**

- 프로필은 이름만 옮긴다. 그 이름이 스켈레톤에 없으면(스켈레톤을 함께 옮기지 않았거나 빠진 프로필) 21.5절의 검증이 알린다. 임포트가 스켈레톤을 고치지 않는다.
- AnimMontage의 스켈레톤이 아닌 다른 스켈레톤의 프로필이면 비우고 그 행의 경고를 낸다. UE는 본을 이름으로 다시 맞춰 쓰지만 Rocks의 블렌드는 제 스켈레톤의 프로필만 고른다. 이름이 같은 다른 프로필을 말없이 쓰지 않게 한다. 경로는 UE처럼 대소문자를 가리지 않고 비교한다.
- 재임포트에서 `mode`와 `boneProfile`은 다른 블렌드 설정과 같은 규칙이다. `replaceSettingsOnReimport`가 거짓이면 보존한다. 교환 임포터는 참이므로 편집기에서 고친 값은 UE 값으로 돌아간다.

두 임포터의 출력이 바뀌므로 `unreal_skeleton`과 `unreal_anim_montage`의 버전을 올린다.

**시험.** 스켈레톤 변환은 방식 셋, 고친 항목마다의 경고와 형식 거부를 본다. 서비스는 새 임포트, 재임포트의 바꾸기·더하기·남기기, 겹친 이름을 본다. AnimMontage 변환은 방식과 프로필, 다른 스켈레톤의 프로필, 형식 거부를, 서비스는 필드와 재임포트, 스켈레톤에 없는 프로필의 경고를 본다. UE 자기 시험은 프로필이 있는 스켈레톤의 덤프 모양과 AnimMontage의 참조 경로를 본다. golden의 스켈레톤과 AnimMontage에도 프로필과 관성 블렌드를 넣고, 스켈레톤 임포트 → AnimMontage 임포트 → 검증을 이어서 본다.

### 21.9 파생 AnimMontage

UE Child Montage를 파생 컴포지션으로 옮긴다([AnimationComposition 14장](../AnimationComposition/14-ChildComposition.ko.md)). UE 플러그인은 바꾸지 않는다. `ParentAsset`은 참조로, `AssetMappingTable`은 하위 객체 덤프로 이미 나온다.

```json
"ParentAsset": { "objectPath": "/Game/A/AM_Base.AM_Base" },
"AssetMappingTable": { "subobject": "AssetMappingTable_0", "class": "/Script/Engine.AssetMappingTable",
  "properties": { "MappedAssets": [
    { "SourceAsset": { "objectPath": "/Game/A/Swing.Swing" }, "TargetAsset": { "objectPath": "/Game/A/Heavy.Heavy" } }] } }
```

- **명세:** `AnimationCompositionImportSpec`에 `parent`(AssetId)와 `substitutions`(`source`, `target`)를 더한다. `parent`가 있으면 서비스는 스켈레톤, 부모, 바꾸기만 쓴다. 합쳐서 얻는 필드는 비운다(14.1절). 트랙과 섹션이 없어도 된다.
- **변환:** 부모가 있으면 `data`의 트랙, 섹션, 이벤트를 읽지 않는다. UE가 부모에서 복사해 둔 사본이다. 읽으면 부모가 낸 경고를 자식이 다시 낸다.
- **바꾸기 항목:** UE처럼 같은 `SourceAsset`은 처음 것만 쓴다. `TargetAsset`이 null이거나 `SourceAsset`과 같으면 뺀다. 옮겨지지 않은 클립을 가리키는 항목은 빼고 `AssetMappingTable` 행의 경고를 낸다.
- **순서:** 부모를 자식보다 먼저 임포트한다. 에셋의 `ParentAsset`이 가리키는 의존만 순서와 누락 판정에 넣는다(`IsExchangeReference`). UE의 부모는 한 단계이고 클립은 AnimMontage를 참조로 옮기지 않으므로 순환이 생기지 않는다. 손상된 묶음의 순환은 `UnsupportedCycle`이다.
- **부모가 없을 때:** 묶음에도 프로젝트에도 없거나 건너뛴 부모는 `MissingUnrealDependency` 경고다. 자식은 UE가 복사해 둔 내용으로 독립 컴포지션이 된다. 보이는 결과는 같고 부모와의 연결만 잃는다. 부모의 임포트가 실패했으면 자식도 실패한다(9.3절).
- **재임포트:** 부모와 바꾸기는 트랙처럼 늘 명세 값이다. 자식이 독립 AnimMontage로 바뀌었으면 부모와 바꾸기를 비우고, 비어 있던 이벤트와 재생 설정은 `replaceSettingsOnReimport`와 상관없이 명세 값으로 채운다.
- **검증:** 부모와 합친 내용을 검증한다. 부모를 쓸 수 없거나 규칙을 어긴 바꾸기도 `AnimationCompositionNotPlayable` 경고다.

**UE가 복사하지 않는 설정.** UE의 자식은 `BlendModeIn`, `BlendModeOut`, `BlendProfileIn`, `BlendProfileOut`, `bEnableAutoBlendOut`, `TimeStretchCurveName`을 부모에서 받지 않고 자신의 값으로 재생한다. 새로 만든 자식은 이 값이 기본값이다. Rocks의 자식은 부모의 값을 쓴다(14.2절). 값이 다르면 결과가 달라지므로 설정마다 그 행의 `UnsupportedSetting` 경고를 낸다. 비교하는 값은 임포트한 뒤의 Rocks 부모다. Rocks에서 부모를 고쳤거나 부모가 묶음에 없어도 실제로 재생할 값과 비교한다.

**시험.** 변환은 부모와 항목의 대응, UE의 겹친 항목 규칙, 부모가 없을 때, 거부를 본다. 서비스는 새 임포트, 독립 컴포지션과 자식이 서로 바뀌는 재임포트, 합친 내용의 검증, 거부를 본다. 순서는 부모가 먼저 오는지, notify가 가리키는 AnimMontage는 그대로 빠지는지, 없는 부모, 순환을 본다. 명령은 자식이 부모보다 이름이 앞서는 묶음의 새 임포트와 재임포트, 복사되지 않는 설정의 경고, 부모가 빠진 묶음을 본다. UE 자기 시험은 덤프의 모양을 본다.
