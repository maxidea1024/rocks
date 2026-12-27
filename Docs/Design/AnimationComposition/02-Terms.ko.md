# 2. 용어

이 장의 이름을 문서, 코드, 화면 문구에 쓴다. UE 이름은 대응을 밝힐 때만 쓴다.

## 2.1 개념과 이름

| 용어 | Rocks 이름 | 뜻 | UE 5.8 |
|---|---|---|---|
| 애니메이션 컴포지션 | `AnimationComposition` | 에셋 | `UAnimMontage` |
| 컴포지션 재생 | `AnimationCompositionHandle`로 가리킴 | 에셋을 한 번 재생한 것. 같은 에셋을 두 번 재생하면 컴포지션 재생도 둘이다 | `FAnimMontageInstance`, `InstanceID` |
| 컴포지션 재생기 | `AnimationCompositionPlayer` | 한 캐릭터의 컴포지션 재생을 모두 관리하는 객체 | `UAnimInstance`의 AnimMontage 부분 |
| 재생 자료 | `AnimationCompositionData` | 에셋과 클립에서 로드할 때 만들고 그 뒤로 바꾸지 않는 값 | 없음(에셋을 바로 읽음) |
| 타임라인 | `AnimationCompositionTimeline` | 섹션의 시작 시간과 연결만 뽑은 읽기 전용 자료 | `FMontageSubStepper`가 읽는 자료 |
| 컴포지션 섹션 | `AnimationCompositionSection` | 타임라인을 나눈 이름 있는 부분. 다음 섹션을 가리킨다 | `FCompositeSection` |
| 섹션 연결 | `nextSection` | 섹션이 끝나면 갈 곳. 자기 자신이면 반복이다 | `NextSectionName` |
| 슬롯 트랙 | `AnimationCompositionSlotTrack` | 슬롯 하나에 들어갈 세그먼트 목록 | `FSlotAnimationTrack` |
| 세그먼트 | `AnimationCompositionSegment` | 슬롯 트랙 위에 놓인 클립 하나 | `FAnimSegment` |
| 애니메이션 슬롯 | `Name` | 컴포지션의 pose가 들어가는 이름 있는 자리. 스켈레톤이 정의한다 | Slot |
| 슬롯 그룹 | `AnimationSlotGroup` | 슬롯을 묶는 단위. 새 재생이 기존 재생을 끊는 범위다 | `FAnimSlotGroup` |
| 슬롯 레이어 | `AnimationSlotLayer` | 그래프 없이 슬롯을 덮는 순서와 가지 마스크 | 없음(AnimGraph의 Slot 노드 배치) |
| 블렌드 인, 블렌드 아웃 | `AnimationCompositionBlend` | 재생 가중이 오르고 내리는 시간과 곡선 | `FAlphaBlendArgs` |
| 재생 가중 | `weight` | 컴포지션 재생 하나가 결과에 들어가는 비율, 0~1 | `Blend.GetBlendedValue()` |
| 즉시 이벤트 | `ClipEvent::immediate` | 닿는 순간 처리하는 이벤트. 처리기가 섹션을 바꾸면 그 프레임에 적용된다 | Branching Point |
| 통지 | `animationCompositionChanged` | 컴포지션 재생의 시작, 끝 등을 게임 코드에 알리는 것 | `OnMontageStarted`, `OnMontageEnded` 등 |

## 2.2 재생 상태를 가리키는 말

| 말 | 뜻 |
|---|---|
| 정지 | 재생을 끝내라는 요청(`Stop…`). 블렌드 아웃한 뒤 끝난다 |
| 일시정지 | 위치만 그대로 두는 것(`…Paused`). 재생은 살아 있다 |
| 활성 | 시작했고 아직 블렌드 아웃을 시작하지 않은 상태 |
| 끊김 | 끝까지 가지 못하고 정지 요청이나 다른 재생 때문에 블렌드 아웃하는 것 |
| 끝남 | 가중이 0이 되어 재생이 사라진 것. 끊겼든 끝까지 갔든 마지막은 "끝남"이다 |

## 2.3 헷갈리기 쉬운 말

| 말 | 겹치는 곳 | 이 문서의 규칙 |
|---|---|---|
| 컴포지션 | UE의 **Animation Composite**(`UAnimComposite`) | 이름은 비슷하지만 다른 에셋이다. `AnimationComposition`은 Montage에 대응한다. 여러 클립을 클립 하나처럼 쓰는 Animation Composite는 애니메이션 그래프 스펙에서 정한다 |
| 컴포지션 | 프리팹 구성(`PrefabComposition`), 글자 입력의 조합(`BeginComposition`) | 처음 나올 때 "애니메이션 컴포지션"이라 쓴다. 타입, 함수, 통지 이름은 줄이지 않고 `AnimationComposition…`으로 쓴다 |
| 합성 | 렌더링과 오디오의 합성 | 컴포지션을 "합성"으로 옮기지 않는다 |
| 섹션 | 같은 컴포넌트의 메시 섹션, 천 섹션 | API 이름에 `AnimationCompositionSection`을 넣는다. 메시 섹션이 함께 나오면 "컴포지션 섹션"으로 쓴다 |
| 구간 | 구간 이벤트(지속 시간이 있는 클립 이벤트) | 이 문서에서 "구간"은 구간 이벤트에만 쓴다. 섹션은 구간이라 부르지 않는다 |
| 이벤트 | 클립 이벤트와 재생 시작, 끝 알림 | "이벤트"는 클립 이벤트, 재생 상태를 알리는 것은 "통지"다 |
| 슬롯 | 머티리얼, 저장, UI 슬롯 | 이 문서의 슬롯은 모두 애니메이션 슬롯이다. 타입은 `AnimationSlot…`이다 |
| 재생(playback) | `ClipPlayback`은 쿠킹 데이터다 | `AnimationCompositionPlayback`으로 시작하는 이름을 만들지 않는다. 재생기 안의 재생 하나는 `AnimationCompositionInstance`(비공개), 재생할 때 넘기는 값은 `AnimationCompositionPlaySettings`, 그 안의 블렌드는 `AnimationCompositionPlayBlend`다(에셋의 `AnimationCompositionBlend`와 다르게 커브의 사본을 쥔다) |
| 가지, 분기 | 본 가지 마스크(`BranchFilter`), 행동 트리 분기 | Branching Point를 "분기점"으로 옮기지 않고 "즉시 이벤트"라 한다 |
| 블렌드 | [애니메이션 블렌드](../AnimationBlend/README.ko.md) 에셋의 이름이 `AnimationBlend`다(UE Blend Space) | 컴포지션의 타입에 `AnimationBlend…`로 시작하는 이름을 쓰지 않는다. 하나 남은 `AnimationBlendMode`는 바꾼다(2.4절). 곡선 종류는 `BlendEasing`이다 |

## 2.4 고칠 기존 이름

| 지금 이름 | 바꿀 이름 | 때 |
|---|---|---|
| `AnimSlotGroup` | `AnimationSlotGroup` | ACM1 |
| `VisibilityBasedPoseTick::OnlyTickMontagesWhenNotRendered` | `OnlyTickAnimationCompositionsWhenNotRendered` | ACM6a |
| `VisibilityBasedPoseTick::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages` | `OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying` | ACM6a |
| `AnimationBlendMode` | `CompositionBlendMode` | 애니메이션 블렌드 AB1 |

- `Animation` 모듈에서 `Anim`으로 줄인 공개 타입은 `AnimSlotGroup`뿐이다.
- 이름을 바꿀 때 리플렉션 ID(타입과 필드)의 이름과 `Engine/Content/Localization`의 문맥 이름을 함께 고친다. ID와 열거형의 숫자 값은 그대로다.
- 코드 주석의 "슬롯 묶음"은 ACM1에서 "슬롯 그룹"으로 바꾼다. 문서는 이미 바꿨다. `ObjectSlotHold`를 가리키는 "슬롯 묶음"은 다른 것이므로 그대로 둔다.
