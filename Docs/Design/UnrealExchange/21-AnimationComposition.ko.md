## 21. 애니메이션 컴포지션(UE montage)

UE `UAnimMontage`를 Rocks `AnimationComposition`으로 옮긴다([AnimationComposition](../AnimationComposition/README.ko.md) ACM9). 스켈레톤의 슬롯 그룹과 블렌드 곡선에 쓰는 `UCurveFloat`도 함께 옮긴다. UE 경로는 `Engine/Source/Runtime/Engine/` 아래다.

### 21.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| ACM9a | 스켈레톤 슬롯 그룹 임포트(21.2절). UE 플러그인은 이미 `settings.SlotGroups`로 내보낸다 | ACM1 |
| ACM9b | `CurveFloat` 추출과 임포트(21.3절) | 없음 |
| ACM9c | montage 추출(UE 플러그인, 21.4절) | 없음 |
| ACM9d | 컴포지션 임포트 서비스와 교환 임포터(21.5절, 21.6절), golden 묶음 | ACM9a–c |

### 21.2 스켈레톤 슬롯 그룹

- 설정 표의 `SlotGroups`를 "Rocks 필드 없음"에서 "명세로 옮김"으로 바꾼다. 원소는 `GroupName`과 `SlotNames`다(`Classes/Animation/Skeleton.h:219`).
- `SkeletonImportSpec`에 `slotGroups`(그룹 이름과 슬롯 이름 목록)를 더한다. 새로 만들 때는 명세 값을 쓴다.
- 재임포트에서 `replaceOnReimport`면 명세의 그룹과 슬롯을 더하고, Rocks에서 더한 그룹과 슬롯은 남긴다. 슬롯 하나가 양쪽에서 다른 그룹에 있으면 명세를 따른다. 지우지 않는 이유는 다른 컴포지션이 그 슬롯을 쓰고 있을 수 있기 때문이다. `replaceOnReimport`가 아니면 그대로 둔다.
- 명세 안에서 그룹 이름이나 슬롯이 겹치면 `InvalidSetting`(detail = 그룹 번호)이다. 재임포트의 병합이 겹침을 말없이 지우지 않게, 병합하기 전에 본다.
- `DefaultGroup`의 `DefaultSlot`은 스켈레톤에 없어도 있는 것으로 보므로(AnimationComposition 4.3절) 명세에 있을 때만 적는다.
- UE는 montage를 로드할 때 스켈레톤에 없는 슬롯을 메모리에서 등록한다(`Private/Animation/AnimMontage.cpp:573`). 저장되지 않은 이 슬롯까지 담으려면 스켈레톤을 추출하기 전에 묶음의 montage를 모두 로드해야 한다. 내보내기는 에셋 본문을 쓰기 전에 고른 montage를 먼저 로드한다. 그래야 추출 순서와 관계없이 bytes가 같다.

### 21.3 `CurveFloat`

- 교환 클래스 `CurveFloat`를 더한다. `data`는 `{ "curve": 커브 객체 }`이고 커브 객체는 7.1절 2번의 형식이다. `UCurveFloat::FloatCurve`를 쓴다.
- 임포트 결과는 `FloatCurveAsset`이다. 설정은 `bIsEventCurve`(참이면 `UnsupportedSetting` 경고)뿐이다.
- 곡선 하나를 읽는 코드는 애니메이션 클립 임포터와 함께 쓴다.

montage만을 위한 것이 아니다. UE 콘텐츠의 곡선 에셋을 옮기는 첫 단계다.

### 21.4 montage 추출

`FRocksAnimMontageExtractor`가 쓴다. 파생한 값은 `data`에 두고, `settings`는 UPROPERTY 덤프다. 덤프에서 `SlotAnimTracks`, `CompositeSections`, `Notifies`, 데이터 모델은 뺀다. `data`에 있는 값을 두 곳에 두지 않기 위해서다.

```json
{
  "length": 1.5,
  "slotTracks": [{ "slot": "DefaultSlot", "segments": [
    { "clip": { "objectPath": "/Game/A.A" }, "class": "AnimSequence",
      "position": 0, "clipStartTime": 0, "clipEndTime": 0.75, "playRate": 1, "loopCount": 2 }] }],
  "sections": [{ "name": "Default", "startTime": 0, "nextSection": null, "metadataCount": 0 }],
  "events": [], "eventTracks": [], "curves": []
}
```

- **트랙과 세그먼트:** `FAnimSegment`의 값이다(`Classes/Animation/AnimCompositeBase.h`). `position`은 UE가 저장한 시작 위치로, 확인용이다. 세그먼트는 UE 배열 순서다.
- **세그먼트의 클립:** UE는 `UAnimSequence`와 `UAnimComposite`를 받는다. `class`에 교환 클래스 이름을 적는다. composite는 범위 밖이라 임포터가 거부한다(21.6절).
- **배율 0:** UE는 클립 `RateScale`과 `AnimPlayRate`의 곱이 0에 가까우면 배율 1로 재생한다(`GetValidPlayRate`). 추출은 `AnimPlayRate`만 0에 가까우면 `1 ÷ RateScale`을 적고 warning `SegmentPlayRateReplaced`를 단다. 화면에 보이는 속도가 같아진다.
- **섹션:** 시작 시간은 `GetTime()`이 준 타임라인 기준 초다. 시작 시간 순으로 적는다. UE의 연결 방식(Link Method)은 버린다. Rocks에도 편집기 필드가 생기면(ACM10) 다시 본다.
- **이벤트:** 클립의 이벤트(7절)와 같은 키에 `immediate`를 더한다. `MontageTickType`이 `BranchingPoint`이면 참이다. 시간은 `GetTriggerTime()`이다.
- **커브:** 클립의 float 커브(7절)와 같다. montage의 transform 커브는 UE에서도 쓰지 않으므로 개수가 0이 아니면 info로만 알린다.

이벤트와 커브를 쓰는 코드는 `FRocksAnimSequenceExtractor`에서 빼내 함께 쓴다. 클립 묶음의 bytes는 바뀌지 않아야 한다.

교환 클래스 `AnimMontage`를 2절 목록에, `UAnimMontage`를 우클릭 메뉴에 더한다. 닫힘(9.3절)은 클립, 스켈레톤, 블렌드 곡선을 따라간다.

### 21.5 임포트 서비스

`AnimationTools`의 `ImportAnimationComposition(context, output, spec, failure)`이다. `ImportAnimationClip`과 같은 틀이고, 파일 형식을 모른다.

```cpp
struct AnimationCompositionImportSpec {
    AssetId skeleton{};
    Span<const CompositionImportTrack> tracks{};       // 슬롯 이름, 세그먼트(클립 AssetId와 시간·배율·반복)
    Span<const CompositionImportSection> sections{};
    Span<const ClipImportEvent> events{};              // immediate를 더한다
    Span<const StringView> eventTracks{};
    Span<const ClipImportCurve> curves{};
    CompositionImportBlend blendIn, blendOut;          // 시간, 곡선, 곡선 에셋 AssetId
    float blendOutTriggerTime = -1.0f;
    bool autoBlendOut = true;
    float rateScale = 1.0f;
    bool replaceSettingsOnReimport = false;
};
```

- 같은 클립은 `clips`에 한 번만 넣고 세그먼트는 번호로 가리킨다. 순서는 처음 나온 순서다.
- 이벤트는 (시간, 트랙), 섹션은 시작 시간 순으로 정렬한다.
- **재임포트:** 트랙, 세그먼트, 섹션, 커브는 명세 값으로 바꾼다. 이벤트와 블렌드 설정, 배율은 `replaceSettingsOnReimport`가 거짓이면 보존한다. 클립 임포트와 같은 규칙이다.
- 쓴 뒤 `ValidateAnimationComposition`을 부른다. 위반은 실패가 아니라 경고다. 만들다 만 에셋도 저장할 수 있어야 하고(ACD8), UE에도 클립이 짧아져 어긋난 montage가 있다. 쿠킹과 로드는 그대로 거부한다. 트랙이나 섹션이 하나도 없는 명세처럼 에셋을 만들 수 없는 것만 `InvalidSetting`으로 실패한다.
- 슬롯이 스켈레톤에 없으면 그 검증이 알린다. 임포트가 스켈레톤을 고치지 않는다. 스켈레톤을 함께 옮기면 21.2절 때문에 생기지 않는다.

`eventTracks`를 담을 필드가 `AnimationComposition`에 없으므로 ACM9d에서 편집기 전용 필드로 더한다. 편집기(ACM10)가 트랙 이름을 보인다.

### 21.6 교환 임포터 `unreal_anim_montage`

- **세그먼트:** `class`가 `AnimSequence`가 아니면 `UnsupportedAsset`으로 실패한다. 일부 세그먼트를 빼면 뒤의 시간이 모두 밀리므로 빼고 진행하지 않는다. 클립이 빈 세그먼트도 같은 이유로 `InvalidSource`다.
- **빈틈:** `position`이 앞 세그먼트들의 길이 합과 0.0001초 넘게 다르면 `UnsupportedSetting` 경고를 낸다. Rocks는 빈틈을 저장하지 않는다. 클립의 `rateScale`이 필요하므로 클립을 열어 계산한다.
- **섹션:** `nextSection`이 null이면 비운다. `metadataCount`가 0이 아니면 `UnsupportedSetting` 경고를 낸다.
- **설정 표:**

| UE | Rocks | 비고 |
|---|---|---|
| `BlendIn`, `BlendOut` | `blendIn`, `blendOut` | `BlendTime`, `BlendOption`(EnumMap 15가지), `CustomCurve`(참조) |
| `BlendOutTriggerTime` | `blendOutTriggerTime` | |
| `bEnableAutoBlendOut` | `autoBlendOut` | |
| `RateScale` | `rateScale` | |
| `Skeleton` | `skeleton` | 필수 |
| `BlendModeIn`, `BlendModeOut` | 없음 | `Standard`가 아니면 경고. ACM11에서 옮긴다 |
| `BlendProfileIn`, `BlendProfileOut` | 없음 | null이 아니면 경고. ACM11 |
| `SyncGroup` | 없음 | 비어 있지 않으면 경고. ACM11 |
| `TimeStretchCurve`, `TimeStretchCurveName` | 없음 | 그 이름의 커브가 `data.curves`에 있을 때만 경고. 커브가 없으면 UE도 쓰지 않는다 |
| `bEnableRootMotionTranslation`, `bEnableRootMotionRotation`, `RootMotionRootLock` | 없음 | UE 4.5에서 없어진 설정. 앞의 둘 가운데 하나라도 켜졌으면 경고. UE가 로드할 때 클립에 옮겨 적는다 |
| `bLoop`, `SyncSlotIndex`, `MarkerData`, `BranchingPointMarkers`, `BranchingPointStateNotifyIndices`, `PreviewBasePose`, `PreviewPoseAsset` | 버림 | 파생 값이거나 편집기 값, montage가 쓰지 않는 값 |

- `BlendOption`이 `Custom`인데 `CustomCurve`가 null이면 UE는 말없이 Linear로 재생한다. Rocks는 그런 에셋을 거부하므로 `Linear`로 옮기고 경고를 낸다. 보이는 결과는 같다.
- 버린 이벤트 속성은 클립과 같이 `EventPropertiesDropped`로 센다.

### 21.7 시험

- **ACM9a:** 슬롯 그룹 새 임포트, 재임포트 병합(더하기, 남기기, 그룹이 바뀐 슬롯), 잘못된 형식 거부.
- **ACM9b:** 키 모드와 외삽 전부의 왕복, 재임포트, 형식 거부.
- **ACM9c:** 자기 시험이 montage를 만들어 트랙 둘, 반복, 역재생, 즉시 이벤트, 섹션 연결을 담고 두 번 내보낸 bytes를 비교한다. 클립 golden 묶음의 bytes가 그대로인지도 본다.
- **ACM9d:** 서비스는 명세 값 하나하나와 재임포트의 보존·교체, 임포터는 표의 모든 행과 경고, 거부. golden montage를 옮겨 쿠킹한 뒤 재생 자료를 만들고, UE에서 잰 시간별 위치(`GetAnimationData`)와 세그먼트·클립 시간을 비교한다.
