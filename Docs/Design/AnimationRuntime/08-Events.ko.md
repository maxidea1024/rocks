# 8. AR5 — 이벤트와 동기 마커

재생 구간에서 클립 이벤트(UE notify)를 뽑고, 인스턴스가 거르고, 구간 이벤트(UE notify state)의 시작·끝·진행을 판정한다. 동기 마커 질의는 AR5d다. 이벤트 처리기 호출(UE `UAnimNotify::Notify`)은 게임플레이 단계(이벤트 `type` → 처리기)이고, 이 장은 무엇이 언제 일어났는지만 낸다.

하위 단계: AR5a 뽑기, AR5b 거르기(+ 클립 이벤트 필드 셋), AR5c 구간 이벤트 상태, AR5d 동기 마커.

## 8.1 AR5a — 재생 구간의 이벤트 뽑기

```cpp
struct ClipEventHit { uint32 eventIndex = 0; bool reachedEnd = false; };   // UE FAnimNotifyEventReference + FAnimNotifyEndDataContext
Result<void> ExtractClipEvents(Span<const ClipEvent> events, float playLength, float startTime,
                               float deltaTime, bool loop, Array<ClipEventHit>& out) noexcept;
```

UE `UAnimSequenceBase::GetAnimNotifies`(`E/Private/Animation/AnimSequenceBase.cpp:383–428`)와 `GetAnimNotifiesFromDeltaPositions`(`:430–495`)다. out 뒤에 덧붙인다(UE `ActiveNotifies.Emplace` — 여러 플레이어가 한 목록에 모은다).

- 이벤트가 없거나 playLength ≤ 0이면 아무것도 하지 않는다(UE `IsNotifyAvailable`). 구간 이벤트는 `duration > 0`이다(MA 7.3절 — UE `NotifyStateClass` 있음). UE는 duration 0인 구간 이벤트도 가능하지만 Rocks는 일반 이벤트로 본다(교환 임포트가 이 대응을 따른다).
- 발생 시간(UE `GetTriggerTime`·`GetEndTriggerTime`): 시작 = time + 오프셋(time), 끝 = 구간 이벤트면 시작 + duration + 오프셋(time + duration), 아니면 시작이다. 오프셋(t)은 t = 0이면 +1e-4, t = playLength면 −1e-4, 아니면 0이다(UE `CalculateOffsetForNotify`·`GetTriggerTimeOffsetForType` — `NOTIFY_TRIGGER_OFFSET` = `UE_KINDA_SMALL_NUMBER`, 같음 비교는 정확 비교). UE는 이 오프셋을 에디터가 이벤트를 놓을 때 저장하지만(`SAnimNotifyPanel.cpp:1649–1652`) 값은 시간만으로 정해지므로 Rocks는 저장하지 않고 뽑을 때 계산한다.
- 구간 나누기(UE `GetAnimNotifies`): 최대 반복 = |delta| > playLength일 때 앞으로면 clamp(⌊delta / playLength⌋, 2, 1000), 역재생이면 1000(아래), 아니면 2. 반복마다:
  1. 반복 없는 `AdvanceTime`(UE `FAnimationRuntime::AdvanceTime(false, …)`): 새 = 현재 + 남은 이동. 새 < 0이거나 새 > playLength면 현재 = clamp(새, 0, playLength)이고 끝남, 아니면 현재 = 새.
  2. [이전, 현재] 구간 뽑기(아래).
  3. 끝났고 `loop`면 남은 이동 −= (현재 − 이전), 이전 = 현재 = 역재생이면 playLength 아니면 0으로 다시 돈다. 아니면 멈춘다.
- 구간 뽑기(UE `GetAnimNotifiesFromDeltaPositions`): 역재생(현재 < 이전)이면 시작 < 이전이고 끝 ≥ 현재인 이벤트, reachedEnd = 현재 ≤ max(시작, 0). 아니면 시작 ≤ 현재이고 끝 > 이전인 이벤트, reachedEnd = 현재 ≥ 끝. 이벤트 번호 순이다. 이동이 0이면(현재 = 이전) 구간 이벤트만 걸린다(UE와 같다).
- 역재생 최대 반복: UE는 `uint32(DesiredDeltaMove / PlayLength)`(음수 → 부호 없는 정수 — C++로는 정의되지 않은 동작)로 구한다. 실제 동작은 x64(MSVC·clang — 64bit 변환 뒤 하위 32bit라 큰 값 → clamp 1000, 남은 이동을 다 돈다)와 ARM64(`fcvtzu`가 0으로 포화 → clamp 2)가 다르다. Rocks는 주 플랫폼 x64 결과(1000)를 모든 플랫폼에서 쓴다(결정 — 남은 이동의 이벤트를 빠뜨리지 않는다).
- 할당 실패면 그 오류이고 out 내용은 정하지 않는다(덧붙이던 중일 수 있다).

**지나간 구간을 받는 형태.** 이동량 대신 `ClipTravel{startSeconds, endSeconds, loops}`를 받는 `ExtractClipEvents`가 있다(Rocks 추가 — [AnimationBlend 6.1절](../AnimationBlend/06-Playback.ko.md)). 구간 뽑기는 위와 같고, 구간을 나누는 방법만 다르다. `loops`가 0이면 [시작, 끝] 하나다. 양수면 [시작, playLength], [0, playLength]를 `loops` − 1번, [0, 끝]이고, 음수면 방향이 반대다. 클립 하나를 진행한 구간은 `MoveClipTime(seconds, moveSeconds, length, loop)`이 만든다. 끝에 딱 닿으면 넘어가지 않고, 바퀴 수는 `MaxClipTravelLoops`(1000)에서 자른다.

- 이동량을 받는 형태는 `시작 + 이동량`으로 끝을 구한다. 부르는 쪽이 따로 구한 다음 시작과 반올림만큼 다를 수 있어서, 바퀴를 넘은 프레임의 끝에 딱 놓인 이벤트를 잃거나 두 번 낸다. 끝 시간을 그대로 받으면 두 구간의 경계가 같은 값이다.
- 이동량을 받는 형태는 앞으로 두 바퀴 이상 돌면 최대 반복 때문에 마지막 조각을 뽑지 않는다(UE와 같다). 이 형태는 `loops`를 모두 센다. 상한은 부르는 쪽이 둔다.

## 8.2 AR5b — 인스턴스 거르기

### 8.2.1 클립 이벤트 필드 셋(MA 7.3절 개정)

`ClipEvent`에 UE `FAnimNotifyEvent`의 거르기 필드를 더한다(편집 가능, 쿠킹 저장).

| 필드 | 기본값 | UE |
|---|---|---|
| `triggerWeightThreshold` (float) | 1e-5 | `TriggerWeightThreshold`(기본 `ZERO_ANIMWEIGHT_THRESH`) |
| `filterType` (`ClipEventFilterType` — `NoFiltering`·`Lod`) | `NoFiltering` | `NotifyFilterType` |
| `filterLod` (int32) | 0 | `NotifyFilterLOD` |

- 검증(`ValidateAnimationClip`): `triggerWeightThreshold` 유한, `filterLod` ≥ 0(위반 issue `EventFilter`).
- UE `bCanBeFilteredViaRequest`(이벤트 거르기 범위 요청 — `IAnimEventsFilterContext`)는 그래프 단계에서 그 구조와 함께 더한다.
- 구현에서 정한 점: 기본값은 상수 `ClipEventDefaultTriggerWeightThreshold`, 검증 issue는 `ClipIssue::EventFilter`(MeshAnimationAssets 개정 31). 임포트 명세 `ClipImportEvent`도 세 필드를 갖고(위치 초기화를 깨지 않게 `droppedProperties` 뒤) `AnimationClipImport`가 옮긴다. 교환(UE 내보내기 덤프·JSON 읽기)도 싣는다(UnrealExchange 7.2절 3 — 세 필드 이전 묶음은 기본값 + 경고 로그).
- 파일: `ClipEventFilterContext.h`·`QueuedClipEvent.h`·`ClipEventQueue.h`·`Private/ClipEventQueue.cpp`, 시험 `ClipEventQueueTests.cpp`(조건 하나씩, 확률 — 0·1·0.5 고정 seed 10000번 ±500, 구간 이벤트는 확률 무시, 난수를 뽑지 않는 경우, 구간 이벤트 중복·다른 source·덧붙이기·할당 실패).

### 8.2.2 거르기

```cpp
struct ClipEventFilterContext { bool sourceIsLeader = true; bool dedicatedServer = false;
                                float instanceWeight = 1.0f; int32 predictedLod = -1; };
struct QueuedClipEvent { const void* source = nullptr; uint32 eventIndex = 0; bool reachedEnd = false; bool isState = false; };
Result<void> QueueClipEvents(Span<const ClipEvent> events, const void* source, Span<const ClipEventHit> hits,
                             const ClipEventFilterContext& context, RandomStream& random,
                             Array<QueuedClipEvent>& queue) noexcept;
```

UE `FAnimNotifyQueue::AddAnimNotifiesToDest`(`E/Private/Animation/AnimNotifyQueue.cpp:53–78`). hits 순서로:

- 들어가는 조건: (sourceIsLeader 또는 `triggerOnFollower`), (`triggerOnDedicatedServer` 또는 전용 서버 아님), `triggerWeightThreshold` ≤ instanceWeight, 거르기 통과(`NoFiltering`이면 통과, `Lod`면 `filterLod` > predictedLod — UE `PassesFiltering`), 확률 통과(구간 이벤트는 늘 통과, 아니면 `random.NextFloat01()` < `triggerChance` — UE `PassesChanceOfTriggering`. 조건을 앞에서부터 보므로 앞 조건이 거짓이면 난수를 뽑지 않는다(UE `&&` 순서와 같다)).
- 구간 이벤트는 같은 것(source·eventIndex)이 queue에 이미 있으면 넣지 않는다(UE `AddUnique` — reachedEnd는 먼저 들어간 값). 아닌 이벤트는 늘 넣는다.
- `predictedLod` 기본 −1은 UE `FAnimNotifyQueue::Reset`의 컴포넌트 없음 값이다(`filterLod` 0인 `Lod` 이벤트도 통과). 컴포넌트는 예측 LOD를 채운다.
- `isState`는 그 이벤트가 구간 이벤트인지다(AR5c가 쓴다).
- `source`는 이벤트 배열의 주인(클립 에셋 등)을 가리키는 식별자다. 같은 이벤트의 같음 판정(UE `FAnimNotifyEvent::operator==` — 같은 notify 객체)을 source·eventIndex로 한다.
- 난수: UE는 `FRandomStream`(인스턴스마다)이고 Rocks는 Core `RandomStream`이다. 알고리즘이 달라 같은 seed라도 수열은 다르다(확률 분포는 같다).
- 할당 실패면 그 오류이고 queue 내용은 정하지 않는다.

## 8.3 AR5c — 구간 이벤트 상태

```cpp
struct DispatchedClipEvent { QueuedClipEvent event; uint64 instanceId = 0; };            // 구간 이벤트는 instanceId로 시작·진행·끝을 짝짓는다
struct ClipEventDispatch { explicit ClipEventDispatch(Allocator&); void Clear();
                           Array<DispatchedClipEvent> triggered, began, ended, ticked; }; // 한 프레임 결과
class ClipEventStateTracker {                                                         // 인스턴스마다 하나(UE ActiveAnimNotifyState)
    explicit ClipEventStateTracker(Allocator& allocator) noexcept;
    Result<void> Update(Span<const QueuedClipEvent> queue, ClipEventDispatch& out) noexcept;
    Result<void> EndAll(ClipEventDispatch& out) noexcept;
    void Reset() noexcept;
    Span<const DispatchedClipEvent> Active() const noexcept;
};
```

UE `UAnimInstance::TriggerAnimNotifies`(`E/Private/Animation/AnimInstance.cpp`)의 순서와 판정이다. 입력은 이번 프레임 queue(AR5b)다.

1. out 목록을 비운다. 새 활성 목록을 만든다.
2. queue 순서로: 구간 이벤트가 아니면 `triggered`에 넣는다(instanceId 0). 구간 이벤트면 활성 목록에서 같은 것(source·eventIndex)을 찾아, 있으면 그 instanceId를 이어받고 활성 목록에서 swap 제거(UE `RemoveAtSwap`·`SetNotifyInstanceID`), 없으면 새 instanceId(tracker의 단조 증가 수, 1부터 — UE `GetNextNotifyInstanceID`)로 `began`에 넣는다. 어느 쪽이든 이번 queue 항목(새 reachedEnd)과 그 instanceId로 새 활성 목록에 넣는다.
3. 남은 활성 목록(이번에 안 걸린 것)을 그 순서대로 `ended`에 넣는다.
4. 활성 목록 = 새 활성 목록, 그 순서대로 `ticked`에 넣는다.

- 처리 순서는 UE와 같다: 일반 이벤트(queue 순, 2단계에서 바로 — UE `TriggerSingleAnimNotify`), 끝(3), 시작(2단계에서 모은 순), 진행(4). 부르는 쪽이 이 순서로 처리기를 부른다.
- UE `NoMergeOnConcurrentPlay`(같은 이벤트를 여러 플레이어가 동시에 재생할 때 플레이어별로 따로)·montage/그래프만 처리 방식·출처 갱신 정책은 그래프 단계와 [애니메이션 컴포지션](../AnimationComposition/08-EventsRootMotion.ko.md) 8.1절에서 정한다. 지금은 같은 source·eventIndex를 하나로 합친다(UE 기본).
- UE와 다른 점: UE `GetNextNotifyInstanceID`는 프로세스 전역 static 수(int32 끝에서 0으로)라 모든 인스턴스에서 유일하다. Rocks는 tracker마다 1부터 센다(결정 — 전역 상태·스레드 경쟁 없이 결정적, uint64라 돌지 않는다). 여러 인스턴스에 걸친 상태(처리기·전역 서비스)의 키는 (인스턴스, instanceId)다.
- `Reset()`: 활성 목록을 비운다(끝을 내지 않는다 — 부르는 쪽이 필요하면 `EndAll`로 받는다).
- `EndAll(out)`: 활성 목록 전부를 `ended`로 내고 비운다(UE `EndNotifyStates` — 인스턴스 정리). out의 다른 목록은 비운다.
- 할당 실패면 그 오류이고 활성 목록·instanceId는 그대로다(남은 목록 사본·새 목록을 다 만든 뒤 바꾼다 — 세 buffer를 돌려 써 프레임마다 새로 할당하지 않는다). out 내용은 정하지 않는다.
- 파일: `DispatchedClipEvent.h`·`ClipEventDispatch.h`·`ClipEventStateTracker.h`·`Private/ClipEventStateTracker.cpp`, 시험 `ClipEventStateTrackerTests.cpp`(수명 — 시작·진행·끝·재시작·다른 source, swap 끝 순서·queue 순 ticked, `EndAll`·`Reset`, queue에 같은 구간 이벤트 둘(UE처럼 시작 둘), `Update`·`EndAll`의 모든 할당 실패 위치).

## 8.4 AR5d — 동기 마커 질의

클립의 동기 마커(`ClipSyncMarker` — 이름·시간, 시간 순·[0, 길이] 안·이름 None 아님은 `ValidateAnimationClip`이 보장)를 marker 공간 위치로 바꾸고 되돌리는 질의다. UE `UAnimSequence`(`E/Private/Animation/AnimSequence.cpp:4138–4505`)와 같은 식이다. 동기 그룹(leader 진행 `AdvanceMarkerPhaseAsLeader`·follower 진행 `AdvanceMarkerPhaseAsFollower`·공통 이름 교집합)은 이 질의를 쓴다. 한 블렌드 안에서 클립을 맞추는 일은 8.5절의 마커 좌표로 한다([애니메이션 블렌드](../AnimationBlend/06-Playback.ko.md) 6.2절). 여러 재생을 맞추는 그룹은 그래프 단계에서 만든다. mirror 표(`MarkerOrMirroredName`)는 mirror 단계에서 이름 대응 인자로 더한다.

```cpp
inline constexpr int32 ClipMarkerBoundary = -1;       // UE MarkerIndexSpecialValues::AnimationBoundary(= INDEX_NONE)
inline constexpr int32 ClipMarkerUninitialized = -2;  // UE MarkerIndexSpecialValues::Uninitialized
struct ClipMarkerPair { int32 markerIndex = ClipMarkerUninitialized; float timeToMarker = 0.0f; };  // UE FMarkerPair
struct MarkerSyncPosition { Name previousMarker; Name nextMarker; float positionBetweenMarkers = 0.0f; }; // UE FMarkerSyncAnimPosition

Result<void> CollectUniqueMarkerNames(Span<const ClipSyncMarker> markers, Array<Name>& out) noexcept;
void FindMarkersForTime(Span<const ClipSyncMarker> markers, float playLength, float time, bool loop,
                        Span<const Name> validNames, ClipMarkerPair& previous, ClipMarkerPair& next) noexcept;
MarkerSyncPosition MakeMarkerSyncPosition(Span<const ClipSyncMarker> markers, float playLength,
                                          int32 previousIndex, int32 nextIndex, float time) noexcept;
float TimeFromMarkers(Span<const ClipSyncMarker> markers, float playLength, ClipMarkerPair& previous,
                      ClipMarkerPair& next, float position) noexcept;
void FindMarkersForPosition(Span<const ClipSyncMarker> markers, float playLength, const MarkerSyncPosition& position,
                            bool loop, ClipMarkerPair& previous, ClipMarkerPair& next, float& time) noexcept;
float FirstMatchingTime(Span<const ClipSyncMarker> markers, const MarkerSyncPosition& position) noexcept;
float NextMatchingTime(Span<const ClipSyncMarker> markers, const MarkerSyncPosition& position, float start) noexcept;
float PreviousMatchingTime(Span<const ClipSyncMarker> markers, const MarkerSyncPosition& position, float start) noexcept;
```

1. `CollectUniqueMarkerNames`(UE `RefreshSyncMarkerDataFromAuthored`의 `UniqueMarkerNames`): out을 비우고 처음 나온 순서로 같은 이름을 한 번씩 넣는다.
2. `FindMarkersForTime`(UE `GetMarkerIndicesForTime`): 처음에 previous = (Boundary, −time), next = (Boundary, length − time). 반복이면 바퀴 −1, 0, 1, 아니면 0만 본다. 바퀴마다 validNames에 있는 marker를 순서대로 보고 시간 + 바퀴 × length가 time보다 작으면 previous, 크거나 같으면 next로 하고 그 바퀴를 멈춘다. next를 찾은 바퀴에서 끝낸다.
3. `MakeMarkerSyncPosition`(UE `GetMarkerSyncPositionFromMarkerIndicies`): 앞·뒤 시간은 marker 시간(Boundary면 0·length), 이름은 marker 이름(Boundary면 None). 앞 > 뒤(반복 넘김)면 앞 > time일 때 앞 −= length, 뒤 < time일 때 뒤 += length. 아니고 앞 > time이면 time += length. 앞 = 뒤면 앞 −= length. 위치 = (time − 앞) / (뒤 − 앞).
4. `TimeFromMarkers`(UE `GetCurrentTimeFromMarkers`): 앞 ≥ 뒤면 앞 −= length. 시간 = 앞 + position × (뒤 − 앞), timeToMarker는 앞 − 시간·뒤 − 시간. 시간 < 0이면 += length, [0, length]로 clamp.
5. `FindMarkersForPosition`(UE `GetMarkerIndicesForPosition`): 시작할 때 previous·next를 Uninitialized로 둔다(UE 호출자가 `Reset`한 상태). time은 입력이자 출력이다.
   - 반복이 아니거나 두 이름이 다 None이면: 둘 다 Boundary로 두고, marker를 순서대로 보며 time > 시간이고 이름 = 앞 이름이면 previous(timeToMarker 포함), 아니고 time < 시간이고 이름 = 뒤 이름이면 next로 하고 멈춘다. time은 그대로다.
   - 앞 이름이 None이면 previous = Boundary, 뒤 이름의 첫 marker를 next로 하고 time = `TimeFromMarkers`.
   - 뒤 이름이 None이면 next = Boundary, 앞 이름의 마지막 marker를 previous로 하고 time = `TimeFromMarkers`.
   - 그 밖(반복): 앞 이름 marker마다 그 뒤(반복이라 한 바퀴 돌아)에서 뒤 이름의 첫 marker를 찾는다. 뒤 시간 < 앞 시간이면 += length(돌았음). 후보 시간 = 앞 + position × (뒤 − 앞). 입력 time과의 거리가 지금까지 최소보다 작으면 그 짝을 고르고 time = `TimeFromMarkers`. 아니고 돌았으면 후보 − length로 한 번 더 본다. 앞 이름 marker 뒤에 뒤 이름이 없고 아직 아무것도 못 골랐으면 UE의 "가장 가까운 앞 marker" 처리(:4391–4405)를 그대로 따른다.
   - 이름을 못 찾으면(UE `checkf`) 계약 위반이다(assert). 동기 그룹은 모든 참가 클립에 있는 이름만 쓴다.
6. `FirstMatchingTime`·`NextMatchingTime`·`PreviousMatchingTime`(UE `Get{First,Next,Prev}MatchingPosFromMarkerSyncPos`): 이웃 marker 짝(i, i + 1)의 이름이 위치의 두 이름과 같은 곳에서 lerp(앞, 뒤, position). First는 첫 짝(없거나 이름이 None이면 0). Next는 뒤 시간 ≥ start이고 결과 ≥ start인 첫 짝(없으면 start). Previous는 끝에서부터 앞 시간 ≤ start이고 결과 ≤ start인 첫 짝(marker가 둘 미만이거나 없으면 start).

- 계약: playLength > 0, markers는 검증된 클립의 것. `MakeMarkerSyncPosition`의 번호는 Boundary이거나 범위 안이어야 하고(UE `ensureAlways` 뒤 Boundary로 대체 — Rocks는 대체하지 않고 assert), 결과 뒤 > 앞(UE `check`)이다.
- 비반복 위치 찾기의 time은 [0, length] 안이어야 한다(UE `ensureMsgf` — Rocks assert).
- 시험(`SyncMarkerQueryTests.cpp`): marker L 0.2·R 0.6·L 0.9, 길이 1.2로 손 계산 — 반복·비반복·validNames 거르기·marker와 같은 시간(next), 반복 경계(time 0·길이, 시간 0의 marker), 반복 넘김 위치(L→L), Boundary 양쪽, `TimeFromMarkers`의 역재생 넘김(음수 → +length), 위치 찾기 네 경우(비반복·앞 None·뒤 None·반복 최근접 — 넘김 짝이 더 가까운 경우 포함, 뒤 이름 없음의 UE 대체), matching 셋(없음·None·경계), 같은 이름 모으기.
- 파일: `ClipMarkerPair.h`·`MarkerSyncPosition.h`·`SyncMarkerQuery.h`·`Private/SyncMarkerQuery.cpp`.

## 8.5 마커 좌표

클립의 시간을 마커 번호로 잰 값이다. 마커 순서가 같은 두 클립은 좌표가 같은 만큼 가면 같은 마커를 지나 같은 지점에 닿는다. UE는 지난 마커를 이름으로 하나씩 따라간다(`AdvanceMarkerPhaseAsLeader`, `AdvanceMarkerPhaseAsFollower`). 순서가 맞는지 먼저 확인했으면 좌표의 덧셈으로 같은 결과가 나오고, 목록과 할당이 필요 없다.

```cpp
struct SyncMarkerTimes { Span<const double> seconds; double playLength = 0.0; bool loop = true; };
double SyncMarkerCoordinate(const SyncMarkerTimes& times, double seconds) noexcept;
double SyncMarkerSeconds(const SyncMarkerTimes& times, double coordinate) noexcept;
```

- 마커 i와 i + 1 사이를 0에서 1로 나눈 비율을 i에 더한다. 폭이 0인 구간의 비율은 0이다.
- 반복이면 마지막 마커와 다음 바퀴의 첫 마커 사이가 한 구간이다. 클립의 끝은 처음보다 마커 수만큼 크다. `SyncMarkerSeconds`는 바퀴를 풀어 낸다. 다음 바퀴의 시간은 길이보다 크다.
- 반복이 아니면 처음이 −1, 끝이 마커 수다. 마커가 처음이나 끝에 놓여 있으면 그 마커의 번호다. `SyncMarkerSeconds`는 클립 안으로 자른다.
- 계약: 마커가 하나 이상이고 시간 순서다. 길이는 0보다 크다. 시간은 클립 안이다.
- 파일: `SyncMarkerCoordinate.h`, `Private/SyncMarkerCoordinate.cpp`.

**좌표로 자리 찾기**(`SyncMarkerPlace.h`). 결과는 클립 시간, 돈 바퀴, 바퀴를 뺀 좌표다.

- `PlaceSyncMarker(times, coordinate)`: 좌표에 놓인 자리다. 좌표가 마커의 번호면 시간도 그 마커의 시간과 정확히 같다. 바퀴를 더하고 빼는 반올림을 거치지 않는다.
- `FindNearestSyncMarker(times, period, phase, near)`: `phase`에서 `period`씩 떨어진 좌표 가운데 `near`초에 가장 가까운 자리다. 반복이면 클립의 끝과 처음을 이어 잰다.

**순서 비교**(`SyncMarkerPattern.h`). 두 클립의 마커가 같은 순서의 되풀이인지 본다.

- `AppendSyncMarkers(markers, playLength, common, names, seconds)`: `common`에 있는 마커의 이름과 시간을 덧붙인다. `common`이 비었으면 모두다. 이름이 같고 시간 차이가 0.0001초 이하인 이웃은 하나로 본다. 클립의 처음과 끝에 놓인 같은 이름의 둘도 하나다.
- `FindSyncMarkerPeriod(names)`: 되풀이되는 가장 짧은 순서의 길이다. `[L, R, L, R]`이면 2다.
- `FindSyncMarkerPhase(common, names)`: `names`가 `common`의 되풀이면 첫 이름의 자리다. 아니면 비어 있다.
- `FindSyncMarkerRun(common, names, edge)`: `names`에서 `edge`와 `edge + 1`을 포함하고 `common`을 되풀이한 줄과 순서가 맞는 가장 긴 부분이다. 반복하지 않는 재생이 쓴다. 앞뒤에 다른 동작이 이어져 있어도 가운데의 걸음으로 맞출 수 있다.

한 블렌드의 표본([애니메이션 블렌드](../AnimationBlend/06-Playback.ko.md) 6.2절)과 동기 그룹의 재생([애니메이션 그래프](../AnimationGraph/18-SyncDetail.ko.md) 18.4절)이 함께 쓴다.

## 8.6 시험

- AR5a: 앞·역재생 손 계산, 이동 0(구간 이벤트만), 끝 넘김(반복 끔 — 끝에서 멈춤, 반복 켬 — 두 구간), 여러 바퀴(앞 최대 반복, 1000 상한, 역재생 부분 바퀴까지), 시간 0·끝 이벤트의 오프셋(0에 놓인 이벤트는 0에서 시작하는 재생에서 이동 0이면 안 걸림, 끝 이벤트는 끝까지 가면 걸림), 0에서 시작하는 구간·끝에서 끝나는 구간(앞·역 reachedEnd 경계), 시작 위치 = 이벤트 시간 경계(앞 `≤ 현재`, 역 `< 이전`), 덧붙이기, 빈 이벤트, 길이 0.
- AR5b: 조건마다(follower·전용 서버·가중 문턱·LOD·확률 0·1), 구간 이벤트 확률 무시·중복 제거, 앞 조건이 거짓이면 난수 안 뽑음(수열 비교), 필드 검증.
- AR5d: 8.4절 시험 목록.
- 마커 좌표: 반복과 비반복의 손 계산, 바퀴를 푼 시간, 처음과 끝에 놓인 마커, 같은 시간의 두 마커, 시간과 좌표의 왕복과 순서. 가까운 자리(이음매, 비반복의 두 끝), 이름 거르기와 겹친 마커, 되풀이와 자리, 순서가 맞는 부분.
- AR5c: 시작·진행·끝 순서, 계속 걸리는 구간(진행만, 같은 instanceId), 끝난 뒤 다시 시작(새 instanceId), swap 제거 순서(UE와 같은 끝 순서), 일반 이벤트, `EndAll`·`Reset`, 할당 실패(상태 그대로).
