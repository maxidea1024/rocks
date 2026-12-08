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
- UE `NoMergeOnConcurrentPlay`(같은 이벤트를 여러 플레이어가 동시에 재생할 때 플레이어별로 따로)·montage/그래프만 처리 방식·출처 갱신 정책은 그래프·montage 단계다. 지금은 같은 source·eventIndex를 하나로 합친다(UE 기본).
- UE와 다른 점: UE `GetNextNotifyInstanceID`는 프로세스 전역 static 수(int32 끝에서 0으로)라 모든 인스턴스에서 유일하다. Rocks는 tracker마다 1부터 센다(결정 — 전역 상태·스레드 경쟁 없이 결정적, uint64라 돌지 않는다). 여러 인스턴스에 걸친 상태(처리기·전역 서비스)의 키는 (인스턴스, instanceId)다.
- `Reset()`: 활성 목록을 비운다(끝을 내지 않는다 — 부르는 쪽이 필요하면 `EndAll`로 받는다).
- `EndAll(out)`: 활성 목록 전부를 `ended`로 내고 비운다(UE `EndNotifyStates` — 인스턴스 정리). out의 다른 목록은 비운다.
- 할당 실패면 그 오류이고 활성 목록·instanceId는 그대로다(남은 목록 사본·새 목록을 다 만든 뒤 바꾼다 — 세 buffer를 돌려 써 프레임마다 새로 할당하지 않는다). out 내용은 정하지 않는다.
- 파일: `DispatchedClipEvent.h`·`ClipEventDispatch.h`·`ClipEventStateTracker.h`·`Private/ClipEventStateTracker.cpp`, 시험 `ClipEventStateTrackerTests.cpp`(수명 — 시작·진행·끝·재시작·다른 source, swap 끝 순서·queue 순 ticked, `EndAll`·`Reset`, queue에 같은 구간 이벤트 둘(UE처럼 시작 둘), `Update`·`EndAll`의 모든 할당 실패 위치).

## 8.4 AR5d — 동기 마커(예정)

UE `UAnimSequence::GetMarkerIndicesForTime`·`GetMarkerSyncPositionFromMarkerIndicies`·`GetFirstMatchingPosFromMarkerSyncPos`·`GetNextMatchingPosFromMarkerSyncPos`·`GetPrevMatchingPosFromMarkerSyncPos`. 동기 그룹(leader·follower 진행)은 그래프 단계다.

## 8.5 시험

- AR5a: 앞·역재생 손 계산, 이동 0(구간 이벤트만), 끝 넘김(반복 끔 — 끝에서 멈춤, 반복 켬 — 두 구간), 여러 바퀴(앞 최대 반복, 1000 상한, 역재생 부분 바퀴까지), 시간 0·끝 이벤트의 오프셋(0에 놓인 이벤트는 0에서 시작하는 재생에서 이동 0이면 안 걸림, 끝 이벤트는 끝까지 가면 걸림), 0에서 시작하는 구간·끝에서 끝나는 구간(앞·역 reachedEnd 경계), 시작 위치 = 이벤트 시간 경계(앞 `≤ 현재`, 역 `< 이전`), 덧붙이기, 빈 이벤트, 길이 0.
- AR5b: 조건마다(follower·전용 서버·가중 문턱·LOD·확률 0·1), 구간 이벤트 확률 무시·중복 제거, 앞 조건이 거짓이면 난수 안 뽑음(수열 비교), 필드 검증.
- AR5c: 시작·진행·끝 순서, 계속 걸리는 구간(진행만, 같은 instanceId), 끝난 뒤 다시 시작(새 instanceId), swap 제거 순서(UE와 같은 끝 순서), 일반 이벤트, `EndAll`·`Reset`, 할당 실패(상태 그대로).
